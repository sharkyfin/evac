#include "navigation.hpp"
#include <tuple>

namespace evac {
Status NavigationState::followStep(VertexId from, VertexId to, EdgeId edge, Reason why) {
    // Оба резерва проверяются до изменения формы текущего пути.
    if (auto reserved = route.vertices.Reserve(2); !reserved) return reserved;
    if (auto sized = route.edges.Resize(1); !sized) return sized;
    if (auto sized = route.vertices.Resize(2); !sized) return sized;
    route.vertices[0] = from;
    route.vertices[1] = to;
    route.edges[0] = edge;
    nextIndex = 1;
    plannedReason = reason = why;
    return {};
}

namespace {
struct Step {
    VertexId target;
    EdgeId edge;
};

// До тревоги человек свободно перемещается по видимым проходам.
auto walkingPreference(const Agent& agent, const KnownGraph& graph, VertexId neighbor, int tick) {
    const auto memory = agent.knowledge.recall(neighbor);
    const int smoke = memory.freshness(tick) == Observation::Current ? memory.smoke : 0;
    const bool occupied = memory.occupied && memory.observed == agent.knowledge.lastObservationTick;
    const bool fresh = memory.visited == Memory::never;
    const int direction = graph.bearing(agent.motion.at, neighbor);
    const int age = fresh ? INT_MAX : tick - memory.visited;
    // В замкнутом коридоре продолжение прямо может приводить к тем же развилкам.
    const int ageWhenStalled = agent.knowledge.stalled(tick) ? age : 0;
    return std::tuple{-smoke, !occupied, neighbor != agent.motion.previous, !agent.navigation.recentlyVisited(neighbor),
                      ageWhenStalled, memory.circulation(), fresh, direction == agent.motion.heading, age};
}

Status planRoutineWalk(Agent& agent, int tick, Counters& stats) {
    auto& route = agent.navigation;
    auto& knowledge = agent.knowledge;
    const auto at = agent.motion.at;
    const KnownGraph graph(knowledge, tick);
    const auto next = route.next();
    const bool keepStep = next && graph.passable(*next);
    if (!keepStep) {
        if (next) route.invalidate(tick);
        else route.clear();
        if (knowledge.recall(at).place == Place::Flight) return continueFlight(agent, graph);
    }

    knowledge.news = Cue::None;
    knowledge.mapChanged = knowledge.hazardsChanged = false;
    if (keepStep) {
        route.reason = route.routeReason();
        return {};
    }
    ++stats.replans;
    std::optional<Step> best;
    auto result = graph.ForEachOutgoing(at, [&](VertexId v, EdgeId edge) -> Status {
        if (knowledge.recall(v).place == Place::Flight) return {};
        if (!best || walkingPreference(agent, graph, v, tick) > walkingPreference(agent, graph, best->target, tick))
            best = Step{v, edge};
        return {};
    });
    if (!result) return result;
    if (knowledge.needsScan(at, tick) && (!best || knowledge.visitedAt(best->target) != Memory::never))
        route.reason = Reason::Scan;
    else if (!best) route.reason = Reason::Wait;
    else return route.followStep(at, best->target, best->edge);
    return {};
}
} // namespace

Status continueFlight(Agent& agent, const KnownGraph& graph) {
    const auto at = agent.motion.at;
    std::optional<Step> step;
    auto scan = graph.ForEachOutgoing(at, [&](VertexId neighbor, EdgeId edge) -> Status {
        if (!step || step->target == agent.motion.previous) step = Step{neighbor, edge};
        return {};
    });
    if (!scan) return scan;
    if (step) return agent.navigation.followStep(at, step->target, step->edge, Reason::Stairs);
    agent.navigation.reason = Reason::Wait;
    return {};
}

Status planRoute(Agent& agent, bool alarm, int tick, Counters& stats, SearchWorkspace& search) {
    if (alarm) return planEvacuation(agent, tick, stats, search);
    return planRoutineWalk(agent, tick, stats);
}
} // namespace evac
