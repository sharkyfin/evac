#include "experiment.hpp"
#include <fstream>
#include <ctime>
#include <string_view>
#include <iostream>

using namespace evac;
namespace {
// Один уровень фактора, пять парных повторов. Генерация/спавн исключены из CPU-времени.
Status series(std::ostream& summary, const char* factor, int level, Config config) {
    constexpr int repetitions = 5;
    double fractions[2]{}, cpu[2]{};
    int complete[2]{};
    for (int seed = 1; seed <= repetitions; ++seed) {
        config.seed = seed;
        auto map = generate(config.map, seed);
        if (!map)
            return std::unexpected(map.error());
        auto scenario = Scenario::create(*map, config);
        if (!scenario) return std::unexpected(scenario.error());
        for (int p = 0; p < 2; ++p) {
            auto run = runExperiment(*scenario, p == 0 ? reactive : frontier);
            if (!run)
                return std::unexpected(run.error());
            fractions[p] += double(run->metrics.evacuated) / config.people;
            complete[p] += run->metrics.active == 0;
            cpu[p] += run->cpuMs;
            std::cout << factor << ',' << level << ',' << run->csv;
        }
    }
    for (int p = 0; p < 2; ++p)
        summary << factor << ',' << level << ',' << (p ? "Frontier" : "Reactive") << ',' << repetitions << ','
                << fractions[p] / repetitions << ',' << complete[p] << ',' << cpu[p] / repetitions << '\n';
    if (!std::cout || !summary)
        return Fail(ErrorCode::Io, "Не удалось записать результаты.");
    return {};
}
Status sweep(std::ostream& summary) {
    Config base;
    base.map = Map::Bunker;
    base.people = 20;
    base.limit = 400;
    base.alarmTick = 50;
    std::cout << "factor,level," << csvHeader();
    summary << "factor,level,strategy,seeds,mean_evacuated_fraction,completed_runs,mean_cpu_ms\n";
    for (int count : {10, 20, 50, 100, 200, 500, 1000}) {
        auto c = base;
        c.people = count;
        if (auto s = series(summary, "load", count, c); !s)
            return s;
    }
    for (int percent : {0, 30, 70, 100}) {
        auto c = base;
        c.visitors = 0;
        c.employees = percent;
        if (auto s = series(summary, "employees", percent, c); !s)
            return s;
    }
    for (int radius : {2, 6, 10}) {
        auto c = base;
        c.vision = radius;
        if (auto s = series(summary, "vision", radius, c); !s)
            return s;
    }
    for (int events : {0, 1}) {
        auto c = base;
        c.hazards = events;
        if (auto s = series(summary, "hazards", events, c); !s)
            return s;
    }
    for (int p : {0, 1, 2}) {
        auto c = base;
        c.map = Map(p);
        if (auto s = series(summary, "map", p, c); !s)
            return s;
    }
    for (int p : {0, 50, 100}) {
        auto c = base;
        c.selfish = p;
        if (auto s = series(summary, "selfish", p, c); !s)
            return s;
    }
    return {};
}
Status pairedStress(const Building& building, Config c) {
    std::cout << csvHeader();
    c.profileSearch = true;
    for (auto seed : {1u, 2u, 3u}) {
        c.seed = seed;
        auto scenario = Scenario::create(building, c);
        if (!scenario) return std::unexpected(scenario.error());
        for (auto strategy : {reactive, frontier}) {
            auto result = runExperiment(*scenario, strategy);
            if (!result) return std::unexpected(result.error());
            std::cout << result->csv;
        }
    }
    return {};
}
Status stress() {
    // Плоская сетка с несколькими выходами, чтобы измерять ядро при большой заселённости.
    Layout layout;
    layout.width = 400;
    layout.height = 250;
    layout.floors = 1;
    if (auto sized = layout.cells.Resize(layout.width * layout.height); !sized) return sized;
    for (int y = 25; y < layout.height; y += 50)
        for (int x = 25; x < layout.width; x += 50)
            layout.cells[layout.index({x, y, 0})].tile = Tile::Exit;
    auto b = materialize(layout);
    if (!b) return std::unexpected(b.error());
    Config c;
    c.map = layout.map;
    c.people = 5000;
    c.limit = 40;
    c.alarmTick = 0;
    c.hazards = false;
    return pairedStress(*b, c);
}

Status towerStress() {
    auto building = generate(Map::Evolution, 42);
    if (!building) return std::unexpected(building.error());
    Config c;
    c.people = 3000;
    c.limit = 240;
    c.alarmTick = 0;
    c.incidents = {100, 160, 3, 4};
    return pairedStress(*building, c);
}

Status searchBenchmark() {
    for (auto size : {500, 2000, 10000}) {
        DirectedGraph<int, int> graph;
        for (int i = 0; i < size; ++i)
            if (auto v = graph.AddVertex(i); !v) return std::unexpected(v.error());
        for (int i = 1; i < size; ++i) {
            if (auto e = graph.AddEdge(VertexId(i - 1), VertexId(i), 1); !e)
                return std::unexpected(e.error());
            if (i > 3)
                if (auto e = graph.AddEdge(VertexId(i - 4), VertexId(i), 5); !e)
                    return std::unexpected(e.error());
        }
        auto elapsed = [](std::clock_t start) { return 1000. * (std::clock() - start) / CLOCKS_PER_SEC; };
        const auto weight = [](int cost) { return cost; };
        const auto start = VertexId(0), target = VertexId(size - 1);
        auto begin = std::clock();
        auto bfs = BFS(graph, start);
        if (!bfs) return std::unexpected(bfs.error());
        const auto bfsMs = elapsed(begin);
        begin = std::clock();
        auto heap = DijkstraHeap(graph, start, weight);
        if (!heap) return std::unexpected(heap.error());
        const auto heapMs = elapsed(begin);
        begin = std::clock();
        auto dense = DijkstraDense(graph, start, weight);
        if (!dense) return std::unexpected(dense.error());
        const auto denseMs = elapsed(begin);
        if (heap->distance[target.Index()].value != dense->distance[target.Index()].value)
            return Fail(ErrorCode::InvalidState, "Реализации Дейкстры дали разные расстояния.");
        std::cout << size << ',' << graph.EdgeCount() << ',' << bfsMs << ',' << heapMs << ',' << denseMs << '\n';
    }
    return {};
}
} // namespace
int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "evac_series <summary.csv> | --stress | --tower-stress | --search\n";
        return 2;
    }
    const std::string_view mode(argv[1]);
    if (mode == "--stress" || mode == "--tower-stress" || mode == "--search") {
        if (mode == "--search") std::cout << "vertices,edges,bfs_ms,heap_ms,dense_ms\n";
        auto status = mode == "--stress" ? stress() : mode == "--tower-stress" ? towerStress() : searchBenchmark();
        if (!status) {
            std::cerr << status.error().message << '\n';
            return 1;
        }
        return !std::cout;
    }
    std::ofstream summary(argv[1]);
    if (!summary) {
        std::cerr << "Не удалось открыть файл сводки.\n";
        return 1;
    }
    auto s = sweep(summary);
    if (!s) {
        std::cerr << s.error().message << '\n';
        return 1;
    }
}
