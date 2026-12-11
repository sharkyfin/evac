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
    return direction >= 0 ? input.knowledge.crowd[direction] * crowdWeight * input.trust / 100 : 0;
}

int scoreNeighbor(const Exploration& input, VertexId neighbor, int direction) {
    const auto memory = input.knowledge.recall(neighbor);
    const bool unvisited = memory.visited == Memory::never;
    int score = unvisited ? novelty : std::min(recentVisitLimit, input.tick - memory.visited);
    if (neighbor == input.previous) score -= backtrackPenalty;
    if (input.knowledge.canApproachLandmark(neighbor, input.tick)) score += 40;
    if (input.recover && input.tick < input.memory.recoverUntil && input.memory.recentlyVisited(neighbor))
        score -= 45;
    const auto here = input.knowledge.recall(input.at);
    const int towards = input.knowledge.level.towardsStreet();
    if (memory.flight && (here.up || here.down))
        score += towards * (here.up ? 18 : -18);
    if (memory.landing && (memory.up || memory.down))
        score += towards * (memory.up ? 14 : -14);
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
    if (input.knowledge.canApproachLandmark(target, input.tick)) return Reason::Landmark;
    if (socialGain > 0) return Reason::Crowd;
    if (next.arrival || next.visited != Memory::never) return Reason::Return;
    return Reason::LocalStep;
}
} // namespace

Result<Plan> exploreReactive(const Exploration& input) {
    int bestScore = INT_MIN, independentScore = INT_MIN, bestSocialEvidence = 0;
    std::optional<LocalStep> bestStep;
    auto scan = input.graph.ForEachOutgoing(input.at, [&](VertexId neighbor, EdgeId edge) -> Status {
        const int direction = input.graph.bearing(input.at, neighbor);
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
    if (!bestStep) return input.knowledge.frontier(input.at, input.tick) ? Review::Scan : Review::Wait;
    const auto here = input.knowledge.recall(input.at);
    const auto target = input.knowledge.recall(bestStep->target);
    if (input.knowledge.frontier(input.at, input.tick) && target.visited != Memory::never && !here.flight) return Review::Scan;
    const int socialGain = independentScore - (bestScore - bestSocialEvidence);
    bestStep->reason = stepReason(input, bestStep->target, socialGain);
    return *bestStep;
}

Result<Plan> Exploration::nearestFrontier() const {
    const int direction = knowledge.level.towardsStreet();
    if (direction) {
        std::optional<LocalStep> stair;
        auto found = graph.ForEachOutgoing(at, [&](VertexId v, EdgeId edge) -> Status {
            const auto next = knowledge.recall(v), here = knowledge.recall(at);
            const auto landing = next.flight ? here : next;
            if (!stair && landing.landing && (direction > 0 ? landing.up : landing.down) &&
                next.visited == Memory::never)
                stair = LocalStep{v, edge, Reason::Stairs};
            return {};
        });
        if (!found) return std::unexpected(found.error());
        if (stair) return *stair;
    }
    if (!knowledge.unreadSigns.IsEmpty()) {
        if (knowledge.canApproachLandmark(at, tick)) return Review::Scan;
        auto approach = searchKnown(true);
        if (!approach) return std::unexpected(approach.error());
        if (!approach->edges.IsEmpty()) return LandmarkRoute{Move(*approach)};
    }
    if (knowledge.frontier(at, tick) && knowledge.recall(at).inspected != 15) return Review::Scan;
    auto route = searchKnown(false);
    if (!route) return std::unexpected(route.error());
    if (route->edges.IsEmpty()) return Review::NoFrontier;
    return Move(*route);
}

Result<Path> Exploration::searchKnown(bool signs) const {
    ++stats.bfs;
    auto* trace = search.traceFor(id);
    if (trace) trace->begin(SearchKind::Frontier, tick);
    std::optional<VertexId> target;
    auto reached = search.measure(stats, [&] {
        return search.bfs.Search(graph, at, [&](VertexId vertex) {
            ++stats.expanded;
            if (trace) trace->visit(vertex);
            if (vertex == at || !graph.passable(vertex)) return false;
            if (!(signs ? knowledge.canApproachLandmark(vertex, tick) : knowledge.frontier(vertex, tick))) return false;
            target = vertex;
            return true;
        });
    });
    if (!reached) return std::unexpected(reached.error());
    if (trace && target) trace->target = *target;
    if (!target) return Path{};
    return search.bfs.Route(*target, graph.EdgeCount());
}

Result<Plan> exploreFrontier(const Exploration& input) {
    return input.nearestFrontier();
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

    if (route.routeReason() == Reason::Landmark &&
        !input.knowledge.canApproachLandmark(vertices[last], input.tick))
        return false;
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
    if (auto review = std::get_if<Review>(&plan)) {
        route.reason = *review == Review::Scan ? Reason::Scan : *review == Review::Wait ? Reason::Wait : Reason::NoFrontier;
        return {};
    }
    auto* landmark = std::get_if<LandmarkRoute>(&plan);
    auto& path = landmark ? landmark->route : std::get<Path>(plan);
    if (path.vertices.GetCount() - 1 != path.edges.GetCount() || path.edges.IsEmpty() ||
        path.vertices[0] != input.at)
        return Fail(ErrorCode::InvalidState, "Стратегия вернула некорректный маршрут.");
    for (int i = 0; i < path.edges.GetCount(); ++i)
        if (!canTraverse(path.vertices[i], path.vertices[i + 1], path.edges[i]))
            return Fail(ErrorCode::InvalidState, "В маршруте есть недоступный переход.");
    return route.follow(Move(path), landmark ? Reason::Landmark : Reason::Frontier);
}
} // namespace

Status planRoute(Agent& agent, Strategy strategy, bool alarm, int tick, Counters& stats, SearchWorkspace& search, bool recovery) {
    const Exploration input(agent, tick, stats, search, recovery);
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
    route.reason = Reason::NoFrontier;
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
        if (!path->edges.IsEmpty()) {
            if (agent.metrics.firstGoal < 0) agent.metrics.firstGoal = tick;
            return route.follow(Move(*path), Reason::ExitRoute);
        }
    }

    const bool leftFlight = here.landing && knowledge.recall(input.previous).flight;
    if (leftFlight && knowledge.frontier(input.at, tick) && here.inspected != 15 && !knowledge.knowsPlan()) {
        route.reason = Reason::Scan;
        return {};
    }
    const auto explore = (alarm ? strategy : reactive).explore;
    if (!explore) return Fail(ErrorCode::InvalidArgument, "Неизвестная стратегия.");
    if (explore == exploreFrontier && !changed && tick < route.nextFrontierSearch) return {};
    ++stats.replans;
    auto plan = explore(input);
    if (!plan) return std::unexpected(plan.error());
    if (auto applied = applyExplorationPlan(route, input, *plan); !applied) return applied;
    if (alarm && route.next() && agent.metrics.firstGoal < 0 && (route.routeReason() == Reason::Frontier || route.routeReason() == Reason::Landmark))
        agent.metrics.firstGoal = tick;
    if (explore == exploreFrontier && route.reason == Reason::NoFrontier)
        route.nextFrontierSearch = tick + frontierRetryInterval;
    else if (route.next()) route.nextFrontierSearch = 0;
    return {};
}
} // namespace evac
