#include "experiment.hpp"
#include <sstream>
#include <ctime>

namespace evac {
std::string csvHeader() {
    return "map,seed,strategy,initial_count,employees,visitors,strangers,selfish_percent,vision_m,fov_deg,"
           "events,V,E,limit_s,tick,evacuated,complete,total_evac_time_if_complete,mean_time_evacuated,wait_"
           "ticks,conflicts,push_attempts,pushes,replans,bfs,dijkstra,settled,walk_cost_m,cpu_time_ms,alarm_"
           "tick,capacity,employee_percent,visitor_percent,speed_percent,max_claims,mean_claims,model_"
           "version,actual_alarm_tick,event_script,remaining,bfs_visited,search_cpu_ms,simulation_mode,incident_probability,incident_interval,incident_intensity,incident_scale,revisits,"
           "generation,topology,rooms,shafts,objects,scan_ticks,explore_ticks,cycles,stalls,discoveries,los_checks,memory_pages,"
           "evacuated_employees,evacuated_visitors,evacuated_strangers\n";
}
std::string rosterHeader() {
    return "strategy,agent,spawn,heading,familiarity,model,speed_cm_s,selfish_percent,radius_m,fov_deg,exit_tick,"
           "first_stair,first_exit,first_goal,scan_ticks,wait_ticks,explore_ticks,cycles,revisits,stalls,discoveries,last_progress,last_reason,"
           "recognition_percent,goal_reached,failed_searches,conflicts,blocked_ticks,replanned_at,final_vertex,final_state,physical_steps_to_exit\n";
}
static std::string csvRow(const Simulation& s, double ms, const Metrics& m) {
    const auto& c = s.settings();
    const auto& g = s.layout().graph();
    auto n = s.counters();
    const char* maps[] = {"Hospital", "Bunker", "Evolution"};
    std::ostringstream o;
    o << maps[int(c.map)] << ',' << c.seed << ','
      << s.policy().name << ',' << c.people << ',' << m.employees
      << ',' << m.visitors << ',' << c.people - m.employees - m.visitors << ',' << c.selfish << ','
      << c.vision << ',' << c.fov << ',' << c.hazards << ',' << g.VertexCount() << ',' << g.EdgeCount() << ','
      << .1 * c.limit << ',' << s.tick() << ',' << m.evacuated << ',' << !m.active << ',';
    if (!m.active)
        o << m.last * .1;
    o << ',';
    if (m.evacuated)
        o << m.mean;
    o << ',' << m.totalWait << ',' << n.conflicts << ',' << n.attempts << ',' << n.pushes << ',' << n.replans
      << ',' << n.bfs << ',' << n.dijkstra << ',' << n.settled << ',' << m.distance << ',' << ms << ','
      << c.alarmTick << ',' << c.capacity << ',' << c.employees << ',' << c.visitors << ',' << c.speedPercent
      << ',' << n.peakClaims << ',' << (n.claimedCells ? double(n.claims) / n.claimedCells : 0.) << ",8,";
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
    o << ',' << m.active << ',' << n.expanded << ',';
    if (c.profileSearch) o << n.searchMs;
    o << ",realistic," << c.incidents.probability << ',' << c.incidents.interval << ','
      << c.incidents.intensity << ',' << c.incidents.scale << ',' << m.revisits;
    const auto& b = s.layout();
    o << ',' << b.generation() << ',' << b.topologyHash() << ',' << b.rooms().GetSize() << ',' << b.wells().GetSize()
      << ',' << b.fixtures().GetSize() << ',' << m.scanTicks << ',' << m.exploreTicks << ',' << m.cycles
      << ',' << m.stalls << ',' << m.discoveries << ',' << m.sightChecks << ',' << m.memoryPages;
    for (int count : m.evacuatedByRole) o << ',' << count;
    o << '\n';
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

// Контрольный BFS выполняется только при выгрузке, когда симуляция уже завершена.
// Непроходимые вершины помечены заранее, текущую занятость людьми не учитываем.
static Result<DynamicArray<int>> physicalExitDistances(const Simulation& sim) {
    const auto& b = sim.layout();
    const auto& cells = sim.state().cells;
    auto bfs = PrepareBfs(cells.GetSize());
    if (!bfs) return std::unexpected(bfs.error());
    DynamicArray<int> steps;
    if (auto sized = steps.Resize(cells.GetSize()); !sized) return std::unexpected(sized.error());
    int count = 0;
    for (int i = 0; i < cells.GetSize(); ++i) {
        const auto tile = b.tile(VertexId(i));
        const bool exit = (tile == Tile::Exit || tile == Tile::Pad) && !impassable(cells[i]);
        steps[i] = exit ? 0 : -1;
        bfs->visited[i] = exit || impassable(cells[i]);
        if (exit) bfs->order[count++] = VertexId(i);
    }
    const int exits = count;
    if (auto result = TraverseBreadthFirst(b.graph(), *bfs, count); !result) return std::unexpected(result.error());
    for (int j = exits; j < count; ++j) {
        const int i = bfs->order[j].Index();
        steps[i] = steps[bfs->predecessor[i].vertex.Index()] + 1;
    }
    return steps;
}

Result<RunResult> runExperiment(const Scenario& scenario, Strategy strategy, std::ostream* roster) {
    auto sim = Simulation::create(scenario, strategy);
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
            *roster << strategy.name << ',' << i << ',' << start.at.Index() << ',' << start.heading << ','
                    << int(traits.familiarity) << ',' << traits.model << ',' << traits.speed << ','
                    << traits.selfishness << ',' << traits.radius << ',' << traits.angle << ',';
            if (m.evacuationTick >= 0) *roster << m.evacuationTick;
            *roster << ',' << agent.knowledge.firstStair << ',' << agent.knowledge.firstExit << ',' << m.firstGoal
                    << ',' << m.scanTicks << ',' << m.waitTicks << ',' << m.exploreTicks << ',' << m.cycles
                    << ',' << m.revisits << ',' << m.stalls << ',' << agent.knowledge.discoveries
                    << ',' << agent.knowledge.lastProgress << ',' << int(agent.navigation.reason)
                    << ',' << traits.recognition << ',' << m.goalReached << ',' << m.failedSearches << ',' << m.conflicts
                    << ',' << agent.motion.blockedTicks << ',' << agent.navigation.replannedAt
                    << ',' << agent.motion.at.Index() << ',' << int(agent.state) << ',';
            if (m.evacuationTick < 0) *roster << (*distance)[agent.motion.at.Index()];
            *roster << '\n';
        }
        if (!*roster) return Fail(ErrorCode::Io, "Ошибка записи профилей.");
    }
    const auto metrics = measure(*sim);
    return RunResult{metrics, csvRow(*sim, ms, metrics), ms};
}
} // namespace evac
