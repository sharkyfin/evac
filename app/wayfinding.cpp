#include "experiment.hpp"
#include "reachability.hpp"
#include <algorithm>
#include <array>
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

// This observer never writes to the agent.
struct Watch {
    struct Step { VertexId from, to; int discoveries; };
    std::array<Step, 64> trail{};
    int count{}, afterAlarm{}, lastNew{}, facts{}, reached{-1};
    unsigned steps{};
    const Step& previous(int distance) const { return trail[(count - distance) % trail.size()]; }
};

struct Totals {
    long long idle{}, noNews{}, queue{}, moves{}, loops{}, returns{}, activeTicks{};
    long long reversals{}, repeatedReversals{};

    void observe(const Simulation& sim, const Agent& a, Watch& w) {
        const auto& k = a.knowledge;
        const auto& n = a.navigation;
        const int tick = sim.tick() - 1;
        if (w.reached < 0) {
            const Tile tile = sim.layout().tile(a.motion.at);
            if (tile == Tile::Door || tile == Tile::Stair || tile == Tile::Exit || tile == Tile::Pad)
                w.reached = tick;
        }
        const int facts = k.discoveries + k.exits + k.readSigns.GetSize() + int(k.firstStair >= 0);
        if (w.facts != facts) {
            w.lastNew = tick;
            w.facts = facts;
        }
        if (a.metrics.evacuationTick < 0) {
            ++activeTicks;
            const bool exploring = a.state == State::Exploring || n.reason == Reason::Scan;
            idle += exploring && sim.tick() - k.lastProgress > 100;
            const bool waiting = a.state == State::AtPad || (a.state == State::Waiting && n.reason == Reason::Conflict);
            queue += waiting;
            noNews += !waiting && n.routeReason() != Reason::ExitRoute && tick - w.lastNew >= 100;
        }
        if (n.steps != w.steps) recordStep(a, w, tick > sim.state().alarmAt);
    }

    void recordStep(const Agent& a, Watch& w, bool afterAlarm) {
        const auto& n = a.navigation;
        w.steps = n.steps;
        ++moves;
        const Watch::Step step{a.motion.previous, a.motion.at, w.facts};
        // The position at alarm time is the baseline. Count completed steps, including forced moves.
        if (afterAlarm) {
            ++w.afterAlarm;
            if (w.afterAlarm >= 2 && w.previous(1).from == step.to) {
                ++reversals;
                if (w.afterAlarm >= 3 && w.previous(2).from == step.from) ++repeatedReversals;
            }
        }
        if (n.routeReason() != Reason::ExitRoute && n.reason != Reason::Push && n.reason != Reason::Conflict) {
            for (int d = 1; d <= std::min(w.count, int(w.trail.size())); ++d) {
                const auto& old = w.previous(d);
                if (old.discoveries != w.facts) break;
                if (old.from == step.from && old.to == step.to) {
                    ++returns;
                    loops += d > 4;
                    break;
                }
            }
        }
        w.trail[w.count++ % w.trail.size()] = step;
    }
};

uint64_t inputs(const Scenario& scenario) {
    uint64_t hash = scenario.layout().topologyHash();
    auto add = [&](uint64_t value) { hash = (hash ^ value) * 1099511628211ULL; };
    add(scenario.settings().seed);
    for (int i = 0; i < scenario.population().GetSize(); ++i) {
        const auto& p = scenario.population()[i];
        const auto& t = p.traits;
        for (int v : {p.at.Index(), p.heading, int(t.familiarity), t.speed, t.selfishness,
                      t.model, t.radius, t.angle, t.recognition}) add(v);
    }
    const auto& events = scenario.schedule().entries();
    for (int i = 0; i < events.GetSize(); ++i) {
        const auto& e = events[i];
        for (int v : {e.tick, int(e.type), e.target.Index(), int(e.waves), int(e.strength), e.duration}) add(v);
    }
    return hash;
}

Status remaining(const Simulation& sim) {
    if (sim.rescued() == sim.agents().GetSize()) return {};
    auto distance = physicalExitDistances(sim);
    if (!distance) return std::unexpected(distance.error());
    for (int i = 0; i < sim.agents().GetSize(); ++i) {
        const auto& a = sim.agents()[i];
        if (a.metrics.evacuationTick >= 0) continue;
        std::cerr << "remaining," << strategyName(sim.settings().strategy) << ',' << i << ',' << int(a.traits.familiarity) << ','
                  << a.motion.at.Index() << ',' << (*distance)[a.motion.at.Index()] << ',' << a.knowledge.firstExit
                  << ',' << int(a.navigation.reason) << ',' << a.metrics.conflicts << '\n';
    }
    return {};
}

Status run(const Scenario& scenario, int cohort, int trace) {
    auto made = Simulation::create(scenario);
    if (!made) return std::unexpected(made.error());
    auto& sim = *made;
    const auto& cfg = scenario.settings();
    std::vector<Watch> watches(cfg.people);
    Totals totals;
    const auto start = std::clock();
    for (int horizon : {1800, 6000, 12000}) {
        while (!sim.finished() && sim.tick() < horizon) {
            if (auto step = sim.step(); !step) return step;
            if (!sim.state().alarm) {
                for (int i = 0; i < cfg.people; ++i) watches[i].steps = sim.agents()[i].navigation.steps;
                continue;
            }
            for (int i = 0; i < cfg.people; ++i) {
                const auto& a = sim.agents()[i];
                if (i == trace && a.navigation.steps != watches[i].steps) {
                    std::cerr << "trace," << strategyName(cfg.strategy) << ',' << i << ',' << sim.tick()-1 << ','
                              << a.motion.at.Index() << ',' << int(a.navigation.reason) << ','
                              << a.navigation.target().Index() << ',' << a.knowledge.discoveries << ','
                              << a.knowledge.firstExit;
                    std::cerr << ',' << int(a.cognition.intent.kind) << ',' << int(a.cognition.cause);
                    std::cerr << '\n';
                }
                totals.observe(sim, a, watches[i]);
            }
        }
        const double cpu = 1000. * (std::clock() - start) / CLOCKS_PER_SEC;
        const auto m = measure(sim);
        const auto& n = sim.counters();
        Times stairs, exits, goals;
        std::vector<int> times;
        for (int i = 0; i < cfg.people; ++i) {
            const auto& a = sim.agents()[i];
            stairs.add(a.knowledge.firstStair);
            exits.add(a.knowledge.firstExit);
            goals.add(watches[i].reached);
            if (a.metrics.evacuationTick >= 0) times.push_back(a.metrics.evacuationTick);
        }
        std::sort(times.begin(), times.end());
        std::cout << int(cfg.map) << ',' << cfg.seed << ',' << cohort << ',' << cfg.hazards << ','
                  << cfg.people << ',' << strategyName(cfg.strategy) << ',' << horizon / 10 << ',' << sim.layout().topologyHash()
                  << ',' << sim.rescued() << ',' << stairs.count << ',' << stairs.ticks << ',' << exits.count
                  << ',' << exits.ticks << ',' << goals.count << ',' << goals.ticks << ',' << totals.idle
                  << ',' << m.revisits << ',' << m.cycles << ',' << n.conflicts << ',' << m.memoryPages
                  << ',' << cpu << ',' << inputs(scenario) << ',' << totals.moves << ',' << totals.loops
                  << ',' << totals.returns << ',' << totals.noNews << ',' << totals.queue << ',' << m.scanTicks
                  << ',' << m.totalWait << ',' << n.replans << ',' << n.dijkstra
                  << ',' << n.settled << ',' << totals.activeTicks << ',' << sim.tick() << ',';
        if (sim.rescued() == cfg.people) std::cout << times.back();
        std::cout << ',';
        if (sim.rescued()*10 >= cfg.people*9) std::cout << times[(cfg.people*9-1)/10];
        std::cout << ',' << m.distance << ',' << totals.reversals << ',' << totals.repeatedReversals << '\n';
    }
    return remaining(sim);
}

Status series(int selected, int trace, Strategy strategy) {
    constexpr int sizes[]{1, 20, 100, 200};
    constexpr unsigned holdout[]{101, 137, 211, 307, 419, 521};
    for (int index = selected < 0 ? 0 : selected; index < (selected < 0 ? 48 : selected+1); ++index) {
        const int slot = index % 48, cohort = slot / 4 % 4;
        Config cfg;
        cfg.strategy = strategy;
        cfg.map = Map(slot / 16);
        cfg.seed = index < 48 ? (slot % 4 < 2 ? 7 : 42) : holdout[(slot / 4 + 3*(slot % 2) + (slot/2)%2) % 6];
        cfg.limit = 12000;
        cfg.hazards = slot % 2;
        cfg.people = sizes[(int(cfg.map) + cohort + (slot/2)%2 + 2*cfg.hazards) % 4];
        cfg.employees = cohort == 0 ? 100 : cohort == 3 ? 35 : 0;
        cfg.visitors = cohort == 1 ? 100 : cohort == 3 ? 35 : 0;
        auto scenario = Scenario::create(cfg);
        if (!scenario) return std::unexpected(scenario.error());
        if (auto result = run(*scenario, cohort, trace); !result) return result;
    }
    return {};
}
} // namespace

int main(int argc, char** argv) try {
    auto strategy = readStudyStrategy(argc, argv);
    if (!strategy) {
        std::cerr << strategy.error().message << '\n';
        return 1;
    }
    if (argc > 3) return 1;
    int selected = -1, trace = -1;
    for (int i = 1; i < argc; ++i) {
        const std::string_view input(argv[i]);
        int& value = i == 1 ? selected : trace;
        const auto parsed = std::from_chars(input.begin(), input.end(), value);
        if (parsed.ec != std::errc{} || parsed.ptr != input.end() || value < 0 || selected >= 96) return 1;
    }
    std::cout << "map,seed,cohort,hazards,people,strategy,horizon_s,topology,evacuated,stair_count,stair_ticks,"
                 "exit_count,exit_ticks,goal_count,goal_ticks,idle_explore_ticks,revisits,cycles,conflicts,pages,cpu_ms,"
                 "inputs,steps,long_loops,repeated_edges,no_news_ticks,queue_ticks,scan_ticks,wait_ticks,replans,"
                 "searches,settled,active_ticks,end_tick,complete_tick,p90_tick,distance_m,reversals,repeated_reversals\n";
    auto status = series(selected, trace, *strategy);
    if (!status) std::cerr << status.error().message << '\n';
    return status && std::cout.flush() ? 0 : 1;
} catch (const std::bad_alloc&) {
    std::cerr << "Insufficient memory\n";
    return 1;
}
