#include "experiment.hpp"
#include <fstream>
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
        for (int p = 0; p < 2; ++p) {
            auto run = runExperiment(*map, config, Strategy(p));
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
        return std::unexpected("Не удалось записать результаты.");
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
} // namespace
int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "evac_series <summary.csv> > runs.csv\n";
        return 2;
    }
    std::ofstream summary(argv[1]);
    if (!summary) {
        std::cerr << "Не удалось открыть файл сводки.\n";
        return 1;
    }
    auto s = sweep(summary);
    if (!s) {
        std::cerr << s.error() << '\n';
        return 1;
    }
}
