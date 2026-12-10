#include "navigation.hpp"
#include <algorithm>
#include <climits>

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
constexpr int novelty = 110, recentVisitLimit = 65, backtrackPenalty = 28;
constexpr int memoryBonus = 32, directionBonus = 8, landingBonus = 10;
constexpr int crowdWeight = 3, occupiedPenalty = 24, smokePenalty = 25;
constexpr int exitSearchInterval = 18, frontierRetryInterval = 30;

int crowdEvidence(const Exploration& input, int direction) {
    return direction >= 0 ? input.knowledge.crowd[direction] * crowdWeight : 0;
}

int scoreNeighbor(const Exploration& input, VertexId neighbor, int direction) {
    const auto memory = input.knowledge.recall(neighbor);
    const bool unvisited = memory.visited == Memory::never;
    int score = unvisited ? novelty : std::min(recentVisitLimit, input.tick - memory.visited);
    if (neighbor == input.previous) score -= backtrackPenalty;
    if (unvisited && memory.arrival) score += memoryBonus;
    if (unvisited && (memory.landing || memory.flight)) score += landingBonus;
    if (direction == input.heading) score += directionBonus;
    if (memory.freshness(input.tick) == Observation::Current) score -= memory.smoke * smokePenalty;
    if (memory.observed == input.knowledge.lastObservationTick && memory.crowded) score -= occupiedPenalty;
    return score;
}

Reason stepReason(const Exploration& input, VertexId target, int socialGain) {
    const auto here = input.knowledge.recall(input.at), next = input.knowledge.recall(target);
    if (here.flight || next.flight) return Reason::Stairs;
    if (socialGain > 0) return Reason::Crowd;
    if (next.arrival || next.visited != Memory::never) return Reason::Return;
    return Reason::LocalStep;
}
} // namespace

Result<Plan> exploreReactive(const Exploration& input) {
    auto origin = input.graph.point(input.at);
    if (!origin) return std::unexpected(origin.error());
    int bestScore = INT_MIN, independentScore = INT_MIN, bestSocialEvidence = 0;
    std::optional<LocalStep> bestStep;
    auto scan = input.graph.ForEachOutgoing(input.at, [&](VertexId neighbor, EdgeId edge) -> Status {
        auto destination = input.graph.point(neighbor);
        if (!destination) return std::unexpected(destination.error());
        const int direction = directionTo(**origin, **destination);
        const int base = scoreNeighbor(input, neighbor, direction);
        const int socialEvidence = crowdEvidence(input, direction);
        const int score = base + socialEvidence;
        independentScore = std::max(independentScore, base);
        if (score > bestScore) {
            bestScore = score;
            bestSocialEvidence = socialEvidence;
            bestStep = LocalStep{neighbor, edge};
        }
        return {};
    });
    if (!scan) return std::unexpected(scan.error());
    if (!bestStep) return Path{};
    const auto here = input.knowledge.recall(input.at);
    const auto target = input.knowledge.recall(bestStep->target);
    if (here.inspected != 15 && target.visited != Memory::never && !here.flight) return Path{};
    const int socialGain = independentScore - (bestScore - bestSocialEvidence);
    bestStep->reason = stepReason(input, bestStep->target, socialGain);
    return *bestStep;
}

Result<Plan> Exploration::nearest(bool (*goal)(const Memory&)) const {
    if (!goal) return Fail(ErrorCode::InvalidArgument, "Не задан критерий поиска.");
    ++stats.bfs;
    auto* trace = search.traceFor(id);
    if (trace) trace->begin(SearchKind::Frontier, tick);
    std::optional<VertexId> target;
    auto reached = search.measure(stats, [&] {
        return search.bfs.Search(graph, at, [&](VertexId vertex) {
            ++stats.expanded;
            if (trace) trace->visit(vertex);
            if (!graph.passable(vertex) || !goal(knowledge.recall(vertex))) return false;
            target = vertex;
            return true;
        });
    });
    if (!reached) return std::unexpected(reached.error());
    if (trace && target) trace->target = *target;
    if (!target || *target == at) return Path{};
    return search.bfs.Route(*target, graph.EdgeCount());
}

Result<Plan> exploreFrontier(const Exploration& input) {
    return input.nearest([](const Memory& memory) {
        return memory.inspected != 15 || (memory.flight && memory.visited == Memory::never);
    });
}

namespace {
bool canUseExit(const Exploration& input, VertexId vertex, int padRetryAfter) {
    const auto memory = input.knowledge.recall(vertex);
    return memory.exit && (!memory.pad || input.tick >= padRetryAfter) && input.graph.passable(vertex);
}

bool canKeepRoute(const Agent& agent, const Exploration& input, bool alarm) {
    const auto& route = agent.navigation;
    const auto& vertices = route.path().vertices;
    const int last = vertices.GetCount() - 1;
    const auto next = route.next();
    if (!next || !input.graph.passable(*next)) return false;

    if (route.routeReason() == Reason::ExitRoute) {
        if (!canUseExit(input, vertices[last], agent.motion.padRetryAfter)) return false;
    } else if (alarm && input.knowledge.exits > route.lastKnownExits) {
        return false;
    }
    if (input.knowledge.hazardsChanged)
        for (int i = route.cursor() + 1; i <= last; ++i)
            if (!input.graph.passable(vertices[i])) return false;
    return true;
}

// На марше направление задаётся уже начатым движением. Если впереди
// преграда, возврат выбирается только из доступных участков того же марша.
Status continueFlight(Agent& agent, const Exploration& input) {
    std::optional<LocalStep> step;
    auto scan = input.graph.ForEachOutgoing(input.at, [&](VertexId neighbor, EdgeId edge) -> Status {
        if (!step || step->target == input.previous) step = LocalStep{neighbor, edge};
        return {};
    });
    if (!scan) return scan;
    if (step) return agent.navigation.followStep(input.at, step->target, step->edge, Reason::Stairs);
    agent.navigation.reason = Reason::Wait;
    return {};
}

Result<Path> findExitRoute(const Exploration& input, int padRetryAfter, Counters& stats, SearchWorkspace& search) {
    ++stats.dijkstra;
    auto* trace = search.traceFor(input.id);
    if (trace) trace->begin(SearchKind::Dijkstra, input.tick);
    auto isExit = [&](VertexId vertex) {
        if (!canUseExit(input, vertex, padRetryAfter)) return false;
        if (trace) trace->target = vertex;
        return true;
    };
    auto countSettled = [&](VertexId vertex) -> Status {
        ++stats.settled;
        if (trace) trace->visit(vertex);
        return {};
    };
    return search.measure(stats, [&] {
        return search.dijkstra.Nearest(input.graph, input.at, [](int cost) { return cost; }, isExit, countSettled);
    });
}

Status applyExplorationPlan(NavigationState& route, const Exploration& input, Plan& plan) {
    auto canTraverse = [&](VertexId from, VertexId to, EdgeId edge) {
        return input.graph.connects(from, to, edge) && input.graph.passable(to);
    };
    if (auto step = std::get_if<LocalStep>(&plan)) {
        if (!canTraverse(input.at, step->target, step->edge))
            return Fail(ErrorCode::InvalidState, "Стратегия выбрала недоступный переход.");
        return route.followStep(input.at, step->target, step->edge, step->reason);
    }
    auto& path = std::get<Path>(plan);
    if (path.vertices.IsEmpty() && path.edges.IsEmpty()) return {};
    if (path.vertices.GetCount() - 1 != path.edges.GetCount() || path.edges.IsEmpty() ||
        path.vertices[0] != input.at)
        return Fail(ErrorCode::InvalidState, "Стратегия вернула некорректный маршрут.");
    for (int i = 0; i < path.edges.GetCount(); ++i)
        if (!canTraverse(path.vertices[i], path.vertices[i + 1], path.edges[i]))
            return Fail(ErrorCode::InvalidState, "В маршруте есть недоступный переход.");
    return route.follow(Move(path), Reason::Frontier);
}
} // namespace

Status planRoute(Agent& agent, Strategy strategy, bool alarm, int tick, Counters& stats, SearchWorkspace& search) {
    const Exploration input(agent, tick, stats, search);
    auto& route = agent.navigation;
    auto& knowledge = agent.knowledge;
    const auto here = knowledge.recall(input.at);
    if (canKeepRoute(agent, input, alarm)) {
        knowledge.mapChanged = knowledge.hazardsChanged = false;
        route.reason = route.routeReason();
        return {};
    }

    const bool interrupted = route.next().has_value();
    route.clear();
    route.reason = here.inspected == 15 ? Reason::Wait : Reason::Scan;
    if (interrupted) route.replannedAt = tick;
    const bool changed = knowledge.mapChanged;
    const bool availabilityChanged = knowledge.hazardsChanged;
    knowledge.mapChanged = knowledge.hazardsChanged = false;
    if (here.flight) return continueFlight(agent, input);

    const bool newExit = knowledge.exits > route.lastKnownExits;
    if (alarm && knowledge.exits && (newExit || availabilityChanged || tick >= route.nextExitSearch)) {
        route.lastKnownExits = knowledge.exits;
        route.nextExitSearch = tick + exitSearchInterval;
        ++stats.replans;
        auto path = findExitRoute(input, agent.motion.padRetryAfter, stats, search);
        if (!path) return std::unexpected(path.error());
        if (!path->edges.IsEmpty()) return route.follow(Move(*path), Reason::ExitRoute);
    }

    const bool leftFlight = here.landing && knowledge.recall(input.previous).flight;
    if (leftFlight && here.inspected != 15 && !knowledge.knowsPlan()) return {};
    const auto explore = (alarm ? strategy : reactive).explore;
    if (!explore) return Fail(ErrorCode::InvalidArgument, "Неизвестная стратегия.");
    if (explore == exploreFrontier && here.inspected != 15) return {};
    if (explore == exploreFrontier && !changed && tick < route.nextFrontierSearch) return {};
    ++stats.replans;
    auto plan = explore(input);
    if (!plan) return std::unexpected(plan.error());
    if (auto applied = applyExplorationPlan(route, input, *plan); !applied) return applied;
    if (explore == exploreFrontier && !route.next()) route.nextFrontierSearch = tick + frontierRetryInterval;
    return {};
}
} // namespace evac
