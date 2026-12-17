#include "app/reachability.hpp"
#include "app/experiment.hpp"
#include <sstream>
#include <iostream>
#include <ctime>
#include <new>

Result<SharedPtr<Profiles>> readProfiles(std::istream& source) {
    SharedPtr<Profiles> profiles(new Profiles);
    std::string line;
    while (std::getline(source, line)) {
        std::istringstream row(line);
        Profile p{};
        if (!(row >> p.key) || p.key.starts_with('#')) continue;
        if (!(row >> p.share >> p.knowsPlan >> p.minSteps >> p.maxSteps >> p.pace >> p.uniform) ||
            !std::getline(row >> std::ws, p.name))
            return Fail(ErrorCode::InvalidArgument, "Проверьте формат строки профиля.");
        if (p.name.ends_with('\r')) p.name.pop_back();
        if (auto added = profiles->Append(Move(p)); !added) return std::unexpected(added.error());
    }
    if (source.bad()) return Fail(ErrorCode::Io, "Ошибка чтения профилей.");
    if (auto valid = validate(*profiles); !valid) return std::unexpected(valid.error());
    return profiles;
}

std::string csvHeader() {
    return "map,seed,strategy,initial_count,employees,visitors,strangers,selfish_percent,vision_m,fov_deg,"
           "events,V,E,limit_s,tick,evacuated,complete,total_evac_time_if_complete,mean_time_evacuated,wait_"
           "ticks,conflicts,push_attempts,pushes,replans,dijkstra,settled,walk_cost_m,cpu_time_ms,alarm_"
           "tick,capacity,employee_percent,visitor_percent,speed_percent,max_claims,mean_claims,"
           "actual_alarm_tick,event_script,remaining,search_cpu_ms,incident_probability,incident_interval,incident_intensity,incident_scale,revisits,"
           "topology,rooms,shafts,objects,scan_ticks,explore_ticks,cycles,stalls,discoveries,los_checks,memory_pages,"
           "evacuated_employees,evacuated_visitors,evacuated_strangers,bfs,expanded,profiles\n";
}
std::string rosterHeader() {
    return "strategy,agent,spawn,heading,familiarity,model,speed_cm_s,selfish_percent,radius_m,fov_deg,exit_tick,"
           "first_stair,first_exit,first_goal,scan_ticks,wait_ticks,explore_ticks,cycles,revisits,stalls,discoveries,last_progress,last_reason,"
           "recognition_percent,goal_reached,conflicts,blocked_ticks,replanned_at,final_vertex,final_state,intention,intent_vertex,intent_score,intent_since,last_outcome,replan_cause,relative_level,last_fact,branch_count,branch_bytes,loop_alerts,cognitive_searches,physical_steps_to_exit,profile_key\n";
}
static std::string csvRow(const Simulation& s, double ms, const Metrics& m) {
    const auto& c = s.settings();
    const auto& g = s.layout().graph();
    auto n = s.counters();
    // Исторические колонки CSV сохраняют смысл и при другом порядке профилей.
    struct Counts { int share{}, total{}, evacuated{}; };
    DynamicArray<Counts> groups;
    if (!groups.Resize(c.profiles->GetSize())) throw std::bad_alloc();
    for (int i = 0; i < s.agents().GetSize(); ++i) {
        const auto& a = s.agents()[i];
        auto& counts = groups[a.traits.profile];
        ++counts.total;
        counts.evacuated += a.metrics.evacuationTick >= 0;
    }
    Counts employees, visitors, strangers;
    std::ostringstream profiles;
    for (int i = 0; i < groups.GetSize(); ++i) {
        const auto& p = (*c.profiles)[i];
        auto& counts = groups[i];
        counts.share = p.share;
        if (p.key == "employees") employees = counts;
        if (p.key == "visitors") visitors = counts;
        if (p.key == "strangers") strangers = counts;
        if (i) profiles << '|';
        profiles << p.key << ':' << p.share << ':' << counts.total << ':' << counts.evacuated;
    }
    std::ostringstream o;
    o << archetypes[int(c.map)].name << ',' << c.seed << ','
      << strategyName(c.strategy) << ',' << c.people << ',' << employees.total
      << ',' << visitors.total << ',' << strangers.total << ',' << c.selfish << ','
      << c.vision << ',' << c.fov << ',' << c.hazards << ',' << g.VertexCount() << ',' << g.EdgeCount() << ','
      << .1 * c.limit << ',' << s.tick() << ',' << m.evacuated << ',' << !m.active << ',';
    if (!m.active)
        o << m.last * .1;
    o << ',';
    if (m.evacuated)
        o << m.mean;
    o << ',' << m.totalWait << ',' << n.conflicts << ',' << n.attempts << ',' << n.pushes << ',' << n.replans
      << ',' << n.dijkstra << ',' << n.settled << ',' << m.distance << ',' << ms << ','
      << c.alarmTick << ',' << c.capacity << ',' << employees.share << ',' << visitors.share << ',' << c.speedPercent
      << ',' << n.peakClaims << ',' << (n.claimedCells ? double(n.claims) / n.claimedCells : 0.) << ',';
    if (s.state().alarm)
        o << s.state().alarmAt;
    o << ',';
    bool first = true;
    for (int i = 0; i < s.script().GetSize(); ++i) {
        const auto& e = s.script()[i];
        if (e.derived) continue;
        if (!first) o << '|';
        first = false;
        o << e.tick << ':' << int(e.type) << ':' << e.target.Index();
        if (e.waves != eventDefaults.waves || e.strength != eventDefaults.strength || e.duration != eventDefaults.duration)
            o << ':' << int(e.waves) << ':' << int(e.strength) << ':' << e.duration;
    }
    o << ',' << m.active << ',';
    if (c.profileSearch) o << n.searchMs;
    o << ',' << c.incidents.probability << ',' << c.incidents.interval << ','
      << c.incidents.intensity << ',' << c.incidents.scale << ',' << m.revisits;
    const auto& b = s.layout();
    o << ',' << b.topologyHash() << ',' << b.rooms().GetSize() << ',' << b.wells().GetSize()
      << ',' << b.fixtures().GetSize() << ',' << m.scanTicks << ',' << m.exploreTicks << ',' << m.cycles
      << ',' << m.stalls << ',' << m.discoveries << ',' << m.sightChecks << ',' << m.memoryPages;
    o << ',' << employees.evacuated << ',' << visitors.evacuated << ',' << strangers.evacuated
      << ',' << n.bfs << ',' << n.expanded << ',' << profiles.str() << '\n';
    return o.str();
}
std::string csvRow(const Simulation& s, double ms) {
    return csvRow(s, ms, measure(s));
}

Status advanceTimed(Simulation& simulation, int ticks, double& cpuMs) {
    const auto begin = std::clock();
    for (int i = 0; i < ticks && !simulation.finished(); ++i)
        if (auto step = simulation.step(); !step) return step;
    cpuMs += 1000. * (std::clock() - begin) / CLOCKS_PER_SEC;
    return {};
}

Result<RunResult> runExperiment(const Scenario& scenario, std::ostream* roster) {
    auto sim = Simulation::create(scenario);
    if (!sim) return std::unexpected(sim.error());
    double ms{};
    if (auto completed = advanceTimed(*sim, sim->settings().limit, ms); !completed)
        return std::unexpected(completed.error());
    if (roster) {
        auto distance = physicalExitDistances(*sim);
        if (!distance) return std::unexpected(distance.error());
        for (int i = 0; i < sim->agents().GetSize(); ++i) {
            const auto& start = scenario.population()[i];
            const auto& traits = start.traits;
            const auto& agent = sim->agents()[i];
            const auto& m = agent.metrics;
            *roster << strategyName(sim->settings().strategy) << ',' << i << ',' << start.at.Index() << ',' << start.heading << ','
                    << traits.profile << ',' << traits.model << ',' << traits.speed << ','
                    << traits.selfishness << ',' << traits.radius << ',' << traits.angle << ',';
            if (m.evacuationTick >= 0) *roster << m.evacuationTick;
            *roster << ',' << agent.knowledge.firstStair << ',' << agent.knowledge.firstExit << ',' << m.firstGoal
                    << ',' << m.scanTicks << ',' << m.waitTicks << ',' << m.exploreTicks << ',' << m.cycles
                    << ',' << m.revisits << ',' << m.stalls << ',' << agent.knowledge.discoveries
                    << ',' << agent.knowledge.lastProgress << ',' << int(agent.navigation.reason)
                    << ',' << traits.recognition << ',' << m.goalReached << ',' << m.conflicts
                    << ',' << agent.motion.blockedTicks << ',' << agent.navigation.replannedAt
                    << ',' << agent.motion.at.Index() << ',' << int(agent.state) << ',';
            const auto& c = agent.cognition;
            *roster << int(c.intent.kind) << ',' << c.intent.key.at.Index() << ',' << c.intent.score
                    << ',' << c.intent.since << ',' << int(c.outcome) << ',' << int(c.cause)
                    << ',' << agent.knowledge.level.relative << ',' << agent.knowledge.lastFact
                    << ',' << c.branches.size() << ',' << c.branches.bytes() << ',' << c.loops << ',' << c.searches << ',';
            if (m.evacuationTick < 0) *roster << (*distance)[agent.motion.at.Index()];
            *roster << ',' << (*sim->settings().profiles)[traits.profile].key << '\n';
        }
        if (!*roster) return Fail(ErrorCode::Io, "Ошибка записи профилей.");
    }
    const auto metrics = measure(*sim);
    return RunResult{metrics, csvRow(*sim, ms, metrics), ms};
}

const char* strategyName(Strategy strategy) {
    for (const auto& option : strategies)
        if (option.id == strategy) return option.name;
    return "Unknown";
}

Result<Strategy> parseStrategy(std::string_view key) {
    for (const auto& option : strategies)
        if (key == option.key) return option.id;
    return Fail(ErrorCode::InvalidArgument, "Выберите алгоритм cognitive или reactive.");
}

int reportResult(Status result) {
    if (!result) std::cerr << result.error().message << '\n';
    else if (!std::cout.flush()) std::cerr << "Ошибка записи CSV.\n";
    else return 0;
    return 1;
}

int runStudy(int argc, char** argv, int (*command)(int, char**, Strategy), int usageError) try {
    if (argc < 3 || std::string_view(argv[argc - 2]) != "--strategy")
        return command(argc, argv, Config::defaultStrategy);
    auto strategy = parseStrategy(argv[argc - 1]);
    if (strategy) return command(argc - 2, argv, *strategy);
    std::cerr << strategy.error().message << '\n';
    return usageError;
} catch (const std::bad_alloc&) {
    std::cerr << "Недостаточно памяти.\n";
    return 1;
}
