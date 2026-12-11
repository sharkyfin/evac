#include "analytics.hpp"
#include <charconv>
#include <ctime>
#include <iostream>
#include <string_view>
#include <vector>

using namespace evac;

namespace {
struct Times {
    int count{};
    long long ticks{};
    void add(int tick) {
        if (tick >= 0) {
            ++count;
            ticks += tick;
        }
    }
};

Status run(const Scenario& scenario, Strategy policy, int cohort) {
    auto made = Simulation::create(scenario, policy);
    if (!made) return std::unexpected(made.error());
    auto& sim = *made;
    const auto& cfg = scenario.settings();
    std::vector<int> reached(cfg.people, -1);
    long long unproductive = 0;
    const auto start = std::clock();
    for (int horizon : {1800, 6000, 12000}) {
        while (!sim.finished() && sim.tick() < horizon) {
            if (auto step = sim.step(); !step) return step;
            if (!sim.state().alarm) continue;
            for (int i = 0; i < cfg.people; ++i) {
                const auto& agent = sim.agents()[i];
                if (reached[i] < 0) {
                    const Tile tile = sim.layout().tile(agent.motion.at);
                    if (tile == Tile::Door || tile == Tile::Stair || tile == Tile::Exit || tile == Tile::Pad)
                        reached[i] = sim.tick() - 1;
                }
                if ((agent.state == State::Exploring || agent.navigation.reason == Reason::Scan) &&
                    sim.tick() - agent.knowledge.lastProgress > 100)
                    ++unproductive;
            }
        }
        const double cpu = 1000. * (std::clock() - start) / CLOCKS_PER_SEC;
        const auto m = measure(sim);
        Times stairs, exits, goals;
        for (int i = 0; i < cfg.people; ++i) {
            const auto& knowledge = sim.agents()[i].knowledge;
            stairs.add(knowledge.firstStair);
            exits.add(knowledge.firstExit);
            goals.add(reached[i]);
        }
        std::cout << int(cfg.map) << ',' << cfg.seed << ',' << cohort << ',' << cfg.hazards << ','
                  << cfg.people << ',' << policy.name << ',' << horizon / 10 << ',' << sim.layout().topologyHash()
                  << ',' << sim.rescued() << ',' << stairs.count << ',' << stairs.ticks << ',' << exits.count
                  << ',' << exits.ticks << ',' << goals.count << ',' << goals.ticks << ',' << unproductive
                  << ',' << m.revisits << ',' << m.cycles << ',' << sim.counters().conflicts << ',' << m.memoryPages
                  << ',' << cpu << '\n';
    }
    return {};
}

// Два seed и два режима происшествий дают все четыре размера группы для каждого профиля и карты.
Status series(int selected) {
    constexpr int sizes[]{1, 20, 100, 200};
    int index = 0;
    for (auto map : {Map::Hospital, Map::Bunker, Map::Evolution})
        for (int cohort = 0; cohort < 4; ++cohort)
            for (int seed : {7, 42})
                for (bool hazards : {false, true}) {
                    if (selected >= 0 && index++ != selected) continue;
                    Config cfg;
                    cfg.seed = seed;
                    cfg.map = map;
                    cfg.limit = 12000;
                    cfg.hazards = hazards;
                    cfg.people = sizes[(int(map) + cohort + (seed == 42) + 2 * hazards) % 4];
                    cfg.employees = cohort == 0 ? 100 : cohort == 3 ? 35 : 0;
                    cfg.visitors = cohort == 1 ? 100 : cohort == 3 ? 35 : 0;
                    auto scenario = Scenario::create(cfg);
                    if (!scenario) return std::unexpected(scenario.error());
                    for (auto strategy : {reactive, frontier})
                        if (auto s = run(*scenario, strategy, cohort); !s) return s;
                }
    return {};
}
} // namespace

int main(int argc, char** argv) {
    if (argc > 2) return 1;
    int selected = -1;
    if (argc == 2) {
        const std::string_view input(argv[1]);
        const auto parsed = std::from_chars(input.begin(), input.end(), selected);
        if (parsed.ec != std::errc{} || parsed.ptr != input.end() || selected < 0 || selected >= 48) return 1;
    }
    std::cout << "map,seed,cohort,hazards,people,strategy,horizon_s,topology,evacuated,stair_count,stair_ticks,"
                 "exit_count,exit_ticks,goal_count,goal_ticks,idle_explore_ticks,revisits,cycles,conflicts,pages,cpu_ms\n";
    auto status = series(selected);
    if (!status) std::cerr << status.error().message << '\n';
    return status && std::cout.flush() ? 0 : 1;
}
