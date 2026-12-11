#include "app/experiment.hpp"
#include <fstream>
#include <ctime>
#include <string_view>
#include <iostream>
#include <initializer_list>
#include <new>

// Один уровень фактора, пять повторов. Генерация/спавн исключены из CPU-времени.
static Status series(std::ostream& summary, const char* factor, int level, Config config) {
    constexpr int repetitions = 5;
    double fractions{}, cpu{};
    int complete{};
    for (int seed = 1; seed <= repetitions; ++seed) {
        config.seed = seed;
        auto scenario = Scenario::create(config);
        if (!scenario) return std::unexpected(scenario.error());
        auto run = runExperiment(*scenario);
        if (!run) return std::unexpected(run.error());
        fractions += double(run->metrics.evacuated) / config.people;
        complete += run->metrics.active == 0;
        cpu += run->cpuMs;
        std::cout << factor << ',' << level << ',' << run->csv;
    }
    summary << factor << ',' << level << ',' << strategyName(config.strategy) << ',' << repetitions << ','
            << fractions / repetitions << ',' << complete << ',' << cpu / repetitions << '\n';
    if (!std::cout || !summary)
        return Fail(ErrorCode::Io, "Не удалось записать результаты.");
    return {};
}
static Status levels(std::ostream& summary, const Config& base, const char* factor,
              std::initializer_list<int> values, void (*configure)(Config&, int)) {
    for (int level : values) {
        auto config = base;
        configure(config, level);
        if (auto result = series(summary, factor, level, config); !result) return result;
    }
    return {};
}

static Status sweep(std::ostream& summary, Strategy strategy) {
    Config base;
    base.strategy = strategy;
    base.map = Map::Bunker;
    base.people = 20;
    base.limit = 400;
    base.alarmTick = 50;
    std::cout << "factor,level," << csvHeader();
    summary << "factor,level,strategy,seeds,mean_evacuated_fraction,completed_runs,mean_cpu_ms\n";

    if (auto result = levels(summary, base, "load", {10, 20, 50, 100, 200, 500, 1000},
                             [](Config& c, int n) { c.people = n; }); !result) return result;
    if (auto result = levels(summary, base, "employees", {0, 30, 70, 100}, [](Config& c, int n) {
            c.visitors = 0;
            c.employees = n;
        }); !result) return result;
    if (auto result = levels(summary, base, "vision", {2, 6, 10},
                             [](Config& c, int n) { c.vision = n; }); !result) return result;
    if (auto result = levels(summary, base, "hazards", {0, 1},
                             [](Config& c, int n) { c.hazards = n != 0; }); !result) return result;
    if (auto result = levels(summary, base, "map", {0, 1, 2},
                             [](Config& c, int n) { c.map = Map(n); }); !result) return result;
    return levels(summary, base, "selfish", {0, 50, 100}, [](Config& c, int n) { c.selfish = n; });
}
static Status runStress(const Building& building, Config c, unsigned selectedSeed) {
    std::cout << csvHeader();
    c.profileSearch = true;
    for (auto seed : {1u, 2u, 3u}) {
        if (selectedSeed && selectedSeed != seed) continue;
        c.seed = seed;
        auto scenario = Scenario::create(building, c);
        if (!scenario) return std::unexpected(scenario.error());
        auto result = runExperiment(*scenario);
        if (!result) return std::unexpected(result.error());
        std::cout << result->csv;
    }
    return {};
}
static Status stress(unsigned selectedSeed, Strategy strategy) {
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
    c.strategy = strategy;
    c.map = layout.map;
    c.people = 5000;
    c.limit = 40;
    c.alarmTick = 0;
    c.hazards = false;
    c.vision = 6;
    return runStress(*b, c, selectedSeed);
}

static Status towerStress(unsigned selectedSeed, Strategy strategy) {
    auto building = generate(Map::Evolution, 42);
    if (!building) return std::unexpected(building.error());
    Config c;
    c.strategy = strategy;
    c.people = 3000;
    c.limit = 240;
    c.alarmTick = 0;
    c.incidents = {100, 160, 3, 4};
    return runStress(*building, c, selectedSeed);
}

static Status searchBenchmark() {
    std::cout << "vertices,edges,bfs_ms,heap_ms\n";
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
        const auto distance = heap->distance[target.Index()];
        if (bfs->order.GetCount() != size || !distance.known || distance.value != size - 1)
            return Fail(ErrorCode::InvalidState, "Неверный результат контрольного обхода или взвешенного пути.");
        std::cout << size << ',' << graph.EdgeCount() << ',' << bfsMs << ',' << heapMs << '\n';
    }
    return {};
}
static Status run(std::string_view mode, unsigned selectedSeed, Strategy strategy) {
    if (mode == "--stress") return stress(selectedSeed, strategy);
    if (mode == "--tower-stress") return towerStress(selectedSeed, strategy);
    if (mode == "--search") return searchBenchmark();
    if (mode.starts_with("--")) return Fail(ErrorCode::InvalidArgument, "Неизвестный режим измерения.");
    std::ofstream summary{std::string(mode)};
    if (!summary) return Fail(ErrorCode::Io, "Не удалось открыть файл сводки.");
    if (auto written = sweep(summary, strategy); !written) return written;
    summary.close();
    if (!summary) return Fail(ErrorCode::Io, "Не удалось записать сводку.");
    return {};
}

int main(int argc, char** argv) try {
    auto strategy = readStudyStrategy(argc, argv);
    if (!strategy) {
        std::cerr << strategy.error().message << '\n';
        return 2;
    }
    if (argc != 2 && argc != 3) {
        std::cerr << "evac_series <summary.csv> | --stress [seed] | --tower-stress [seed] | --search\n";
        return 2;
    }
    const std::string_view mode(argv[1]);
    unsigned selectedSeed = 0;
    if (argc == 3) {
        const std::string_view seed(argv[2]);
        if ((mode != "--stress" && mode != "--tower-stress") ||
            seed.size() != 1 || seed.front() < '1' || seed.front() > '3') return 2;
        selectedSeed = seed.front() - '0';
    }
    if (auto result = run(mode, selectedSeed, *strategy); !result) {
        std::cerr << result.error().message << '\n';
        return 1;
    }
    if (!std::cout.flush()) {
        std::cerr << "Ошибка записи CSV.\n";
        return 1;
    }
} catch (const std::bad_alloc&) {
    std::cerr << "Недостаточно памяти.\n";
    return 1;
}
