#include "core/analytics.hpp"

Metrics measure(const Simulation& s) {
    Metrics m;
    int64_t sum = 0;
    for (int i = 0; i < s.agents().GetSize(); ++i) {
        const auto& a = s.agents()[i];
        m.distance += a.metrics.distance * .1;
        m.totalWait += a.metrics.waitTicks;
        m.revisits += a.metrics.revisits;
        m.scanTicks += a.metrics.scanTicks;
        m.exploreTicks += a.metrics.exploreTicks;
        m.cycles += a.metrics.cycles;
        m.stalls += a.metrics.stalls;
        m.discoveries += a.knowledge.discoveries;
        m.sightChecks += a.knowledge.sightChecks;
        m.memoryPages += a.knowledge.allocatedPages();
        if (a.metrics.evacuationTick >= 0) {
            int elapsed = a.metrics.evacuationTick - s.state().alarmAt;
            ++m.evacuated;
            sum += elapsed;
            if (elapsed > m.last)
                m.last = elapsed;
        }
    }
    m.active = s.agents().GetSize() - m.evacuated;
    if (m.evacuated)
        m.mean = .1 * sum / m.evacuated;
    return m;
}
