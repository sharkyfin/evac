#include "app/reachability.hpp"
#include "app/experiment.hpp"
#include <sstream>
#include <ctime>

std::string csvHeader() {
    return "map,seed,strategy,initial_count,employees,visitors,strangers,selfish_percent,vision_m,fov_deg,"
           "events,V,E,limit_s,tick,evacuated,complete,total_evac_time_if_complete,mean_time_evacuated,wait_"
           "ticks,conflicts,push_attempts,pushes,replans,dijkstra,settled,walk_cost_m,cpu_time_ms,alarm_"
           "tick,capacity,employee_percent,visitor_percent,speed_percent,max_claims,mean_claims,model_"
           "version,actual_alarm_tick,event_script,remaining,search_cpu_ms,simulation_mode,incident_probability,incident_interval,incident_intensity,incident_scale,revisits,"
           "generation,topology,rooms,shafts,objects,scan_ticks,explore_ticks,cycles,stalls,discoveries,los_checks,memory_pages,"
           "evacuated_employees,evacuated_visitors,evacuated_strangers,bfs,expanded\n";
}
std::string rosterHeader() {
    return "strategy,agent,spawn,heading,familiarity,model,speed_cm_s,selfish_percent,radius_m,fov_deg,exit_tick,"
           "first_stair,first_exit,first_goal,scan_ticks,wait_ticks,explore_ticks,cycles,revisits,stalls,discoveries,last_progress,last_reason,"
           "recognition_percent,goal_reached,conflicts,blocked_ticks,replanned_at,final_vertex,final_state,intention,intent_vertex,intent_score,intent_since,last_outcome,replan_cause,relative_level,last_fact,branch_count,branch_bytes,loop_alerts,cognitive_searches,physical_steps_to_exit\n";
}
static std::string csvRow(const Simulation& s, double ms, const Metrics& m) {
    const auto& c = s.settings();
    const auto& g = s.layout().graph();
    auto n = s.counters();
    const char* maps[] = {"Hospital", "Bunker", "Evolution"};
    std::ostringstream o;
    o << maps[int(c.map)] << ',' << c.seed << ','
      << strategyName(c.strategy) << ',' << c.people << ',' << m.employees
      << ',' << m.visitors << ',' << c.people - m.employees - m.visitors << ',' << c.selfish << ','
      << c.vision << ',' << c.fov << ',' << c.hazards << ',' << g.VertexCount() << ',' << g.EdgeCount() << ','
      << .1 * c.limit << ',' << s.tick() << ',' << m.evacuated << ',' << !m.active << ',';
    if (!m.active)
        o << m.last * .1;
    o << ',';
    if (m.evacuated)
        o << m.mean;
    o << ',' << m.totalWait << ',' << n.conflicts << ',' << n.attempts << ',' << n.pushes << ',' << n.replans
      << ',' << n.dijkstra << ',' << n.settled << ',' << m.distance << ',' << ms << ','
      << c.alarmTick << ',' << c.capacity << ',' << c.employees << ',' << c.visitors << ',' << c.speedPercent
      << ',' << n.peakClaims << ',' << (n.claimedCells ? double(n.claims) / n.claimedCells : 0.) << ",9,";
    if (s.state().alarm)
        o << s.state().alarmAt;
    o << ',';
    for (int i = 0; i < s.script().GetSize(); ++i) {
        auto e = s.script()[i];
        if (i)
            o << '|';
        o << e.tick << ':' << int(e.type) << ':' << e.target.Index();
        if (e.waves != 3 || e.strength != 2 || e.duration != 120)
            o << ':' << int(e.waves) << ':' << int(e.strength) << ':' << e.duration;
    }
    o << ',' << m.active << ',';
    if (c.profileSearch) o << n.searchMs;
    o << ",realistic," << c.incidents.probability << ',' << c.incidents.interval << ','
      << c.incidents.intensity << ',' << c.incidents.scale << ',' << m.revisits;
    const auto& b = s.layout();
    o << ',' << b.generation() << ',' << b.topologyHash() << ',' << b.rooms().GetSize() << ',' << b.wells().GetSize()
      << ',' << b.fixtures().GetSize() << ',' << m.scanTicks << ',' << m.exploreTicks << ',' << m.cycles
      << ',' << m.stalls << ',' << m.discoveries << ',' << m.sightChecks << ',' << m.memoryPages;
    for (int count : m.evacuatedByRole) o << ',' << count;
    o << ',' << n.bfs << ',' << n.expanded << '\n';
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
                    << int(traits.familiarity) << ',' << traits.model << ',' << traits.speed << ','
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
            *roster << '\n';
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
    return Fail(ErrorCode::InvalidArgument, "Выберите один алгоритм — cognitive, frontier или reactive.");
}

Result<Strategy> readStudyStrategy(int& argc, char** argv) {
    if (argc < 3 || std::string_view(argv[argc - 2]) != "--strategy") return Config{}.strategy;
    argc -= 2;
    return parseStrategy(argv[argc + 1]);
}
