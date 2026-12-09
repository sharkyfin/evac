#include "experiment.hpp"
#include <sstream>
#include <ctime>

namespace evac {
Metrics measure(const Simulation& s) {
    Metrics m;
    int sum = 0;
    for (int i = 0; i < s.agents().GetSize(); ++i) {
        const auto& a = s.agents()[i];
        m.employees += a.traits.familiarity == Familiarity::Employee;
        m.visitors += a.traits.familiarity == Familiarity::Visitor;
        m.distance += a.distance * .1;
        m.totalWait += a.waitTicks;
        if (a.released >= 0) {
            int elapsed = a.released - s.state().alarmAt;
            ++m.evacuated;
            sum += elapsed;
            if (elapsed > m.last)
                m.last = elapsed;
        } else {
            ++m.active;
            m.moving += a.moving();
            m.waiting += a.state == State::Waiting || a.state == State::AtPad;
            m.stranded += a.reason == Reason::Scan && s.state().alarm;
        }
    }
    if (m.evacuated)
        m.mean = .1 * sum / m.evacuated;
    return m;
}
std::string csvHeader() {
    return "map,seed,strategy,initial_count,employees,visitors,strangers,selfish_percent,vision_m,fov_deg,"
           "events,V,E,limit_s,tick,evacuated,complete,total_evac_time_if_complete,mean_time_evacuated,wait_"
           "ticks,conflicts,push_attempts,pushes,replans,bfs,dijkstra,settled,walk_cost_m,cpu_time_ms,alarm_"
           "tick,capacity,employee_percent,visitor_percent,speed_percent,max_claims,mean_claims,model_"
           "version,actual_alarm_tick,event_script\n";
}
std::string csvRow(const Simulation& s, double ms) {
    auto m = measure(s);
    const auto& c = s.settings();
    const auto& g = s.layout().graph;
    auto n = s.counters();
    const char* maps[] = {"Hospital", "Bunker", "Evolution"};
    std::ostringstream o;
    o << maps[int(c.map)] << ',' << c.seed << ','
      << (s.policy() == Strategy::Reactive ? "Reactive" : "Frontier") << ',' << c.people << ',' << m.employees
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
      << ',' << n.peakClaims << ',' << (n.claimedCells ? double(n.claims) / n.claimedCells : 0.) << ",3,";
    if (s.state().alarm)
        o << s.state().alarmAt;
    o << ',';
    for (int i = 0; i < s.script().GetSize(); ++i) {
        auto e = s.script()[i];
        if (i)
            o << '|';
        o << e.tick << ':' << int(e.type) << ':' << e.target.Index();
    }
    o << '\n';
    return o.str();
}
Result<RunResult> runExperiment(const Building& b, Config config, Strategy strategy, std::ostream* roster,
                                const DynamicArray<Event>* manual) {
    auto sim = Simulation::create(b, config, strategy);
    if (!sim)
        return std::unexpected(sim.error());
    if (manual)
        for (int i = 0; i < manual->GetSize(); ++i) {
            if (auto status = sim->schedule((*manual)[i]); !status)
                return std::unexpected(status.error());
        }
    auto begin = std::clock();
    while (!sim->finished())
        if (auto step = sim->step(); !step)
            return std::unexpected(step.error());
    double ms = 1000. * (std::clock() - begin) / CLOCKS_PER_SEC;
    if (roster)
        for (int i = 0; i < sim->agents().GetSize(); ++i) {
            const auto& a = sim->agents()[i];
            *roster << (strategy == Strategy::Reactive ? "Reactive" : "Frontier") << ',' << i << ','
                    << a.spawn.Index() << ',' << a.initialHeading << ',' << int(a.traits.familiarity) << ','
                    << a.traits.model << ',' << a.traits.speed << ',' << a.traits.selfishness << ','
                    << a.traits.radius << ',' << a.traits.angle << ',';
            if (a.released >= 0)
                *roster << a.released;
            *roster << '\n';
        }
    if (roster && !*roster)
        return std::unexpected("Ошибка записи профилей.");
    return RunResult{measure(*sim), csvRow(*sim, ms), ms};
}
} // namespace evac
