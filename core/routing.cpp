#include "navigation.hpp"
#include <algorithm>
#include <climits>

namespace evac {
Status NavigationState::followStep(VertexId from, VertexId to, EdgeId edge) {
    // Оба резерва проверяются до изменения формы текущего пути.
    if (auto reserved = route.vertices.Reserve(2); !reserved) return reserved;
    if (auto sized = route.edges.Resize(1); !sized) return sized;
    if (auto sized = route.vertices.Resize(2); !sized) return sized;
    route.vertices[0] = from;
    route.vertices[1] = to;
    route.edges[0] = edge;
    nextIndex = 1;
    plannedReason = reason = Reason::LocalStep;
    return {};
}

namespace {
int scoreNeighbor(const Exploration& input, VertexId neighbor, int direction) {
    const auto& knowledge = input.knowledge;
    const auto memory = knowledge.recall(neighbor);
    const bool unvisited = memory.visited == Memory::never;
    int score = unvisited ? 120 : std::min(80, input.tick - memory.visited);
    if (direction >= 0 && direction == knowledge.entryRouteHeading) score += 22;
    if (direction >= 0 && direction == knowledge.crowdHeading) score += 12;
    if (direction == input.heading) score += 7;
    if (unvisited && (memory.signDirection >= 0 || memory.landing || memory.flight)) score += 65;
    return score + int(deterministicRoll(int(input.id), input.tick, neighbor.Index()) % 7);
}
} // namespace

Result<Plan> exploreReactive(const Exploration& input) {
    auto origin = input.graph.point(input.at);
    if (!origin) return std::unexpected(origin.error());
    int bestScore = INT_MIN;
    std::optional<LocalStep> bestStep;
    auto scan = input.graph.ForEachOutgoing(input.at, [&](VertexId neighbor, EdgeId edge) -> Status {
        auto destination = input.graph.point(neighbor);
        if (!destination) return std::unexpected(destination.error());
        const int score = scoreNeighbor(input, neighbor, directionTo(**origin, **destination));
        if (score > bestScore) {
            bestScore = score;
            bestStep = LocalStep{neighbor, edge};
        }
        return {};
    });
    if (!scan) return std::unexpected(scan.error());
    if (!bestStep) return Path{};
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
    } else if (alarm && input.knowledge.exits && input.knowledge.mapChanged) {
        return false;
    }
    if (input.knowledge.hazardsChanged)
        for (int i = route.cursor() + 1; i <= last; ++i)
            if (!input.graph.passable(vertices[i])) return false;
    return true;
}

// После выхода с марша сначала осматриваем площадку, чтобы не повернуть обратно.
bool needsLandingScan(const Agent& agent, const Memory& here) {
    return here.landing && here.signDirection < 0 && here.inspected != 15 &&
           agent.knowledge.recall(agent.motion.previous).flight;
}

Result<bool> followStairsOrSign(Agent& agent, const Exploration& input, bool alarm) {
    const auto here = input.knowledge.recall(input.at);
    const bool seekingExit = alarm && !input.knowledge.exits;
    const int sign = here.freshness(input.tick) == Observation::Current ? here.signDirection : -1;
    if (seekingExit && needsLandingScan(agent, here)) return true;
    if (!here.flight && !(seekingExit && sign >= 0)) return false;

    auto origin = input.graph.point(input.at);
    if (!origin) return std::unexpected(origin.error());
    auto scan = input.graph.ForEachOutgoing(input.at, [&](VertexId neighbor, EdgeId edge) -> Status {
        auto destination = input.graph.point(neighbor);
        if (!destination) return std::unexpected(destination.error());
        const bool forward = here.flight ? neighbor != agent.motion.previous
                                         : directionTo(**origin, **destination) == sign && neighbor != agent.motion.previous;
        if (forward) return agent.navigation.followStep(input.at, neighbor, edge);
        return {};
    });
    if (!scan) return std::unexpected(scan.error());
    if (!agent.navigation.path().vertices.IsEmpty()) return true;
    // Если сосед по указателю ещё не виден, есть смысл осмотреться с места.
    return !here.flight && !(here.inspected & (1 << sign));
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
        return route.followStep(input.at, step->target, step->edge);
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
    if (canKeepRoute(agent, input, alarm)) {
        knowledge.mapChanged = knowledge.hazardsChanged = false;
        route.reason = route.routeReason();
        return {};
    }

    ++stats.replans;
    knowledge.hazardsChanged = false;
    route.clear();
    route.reason = Reason::Scan;
    auto guided = followStairsOrSign(agent, input, alarm);
    if (!guided) return std::unexpected(guided.error());
    if (*guided) return {};

    if (alarm && knowledge.exits) {
        auto path = findExitRoute(input, agent.motion.padRetryAfter, stats, search);
        if (!path) return std::unexpected(path.error());
        if (!path->vertices.IsEmpty()) {
            knowledge.mapChanged = false;
            return route.follow(Move(*path), Reason::ExitRoute);
        }
    }
    knowledge.mapChanged = false;
    const auto explore = (alarm ? strategy : reactive).explore;
    if (!explore) return Fail(ErrorCode::InvalidArgument, "Неизвестная стратегия.");
    auto plan = explore(input);
    if (!plan) return std::unexpected(plan.error());
    return applyExplorationPlan(route, input, *plan);
}
} // namespace evac
