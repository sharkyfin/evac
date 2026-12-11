#include "navigation.hpp"
#include <algorithm>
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
constexpr int goalRetry = 30;

bool recentlyUsed(uint16_t visited, int tick) {
    return visited != Memory::never && tick - visited <= 600;
}

bool usefulStair(const Memory& place, const LevelBelief& belief) {
    const int direction = place.stairDirection();
    return direction && (!belief.level || belief.towardsStreet() == direction);
}

// В неизвестном пространстве сначала избегаем опасности и тесноты,
// затем предпочитаем продолжение прохода и ещё не проверенные ветви.
auto scoreNeighbor(const Exploration& input, VertexId neighbor) {
    const auto memory = input.knowledge.recall(neighbor);
    const int smoke = memory.freshness(input.tick) == Observation::Current ? memory.smoke : 0;
    const bool occupied = memory.occupied && memory.observed == input.knowledge.lastObservationTick;
    const bool fresh = memory.visited == Memory::never;
    const int direction = input.graph.bearing(input.at, neighbor);
    const int age = fresh ? INT_MAX : input.tick - memory.visited;
    // В замкнутом коридоре продолжение прямо может приводить к тем же развилкам.
    const int ageWhenStalled = input.knowledge.stalled(input.tick) ? age : 0;
    return std::tuple{-smoke, !occupied, neighbor != input.previous, !input.memory.recentlyVisited(neighbor),
                      ageWhenStalled, memory.circulation(), fresh, direction == input.heading, age};
}

template<class Select>
Result<Path> breadthFirst(const Exploration& input, Counters& stats, SearchWorkspace& search, Select select, bool local = true) {
    ++stats.bfs;
    auto* trace = search.traceFor(input.id);
    if (trace) trace->begin(SearchKind::Frontier, input.tick);
    VertexId target(-1);
    KnownGraph known(input.knowledge, input.tick, local);
    auto result = search.measure(stats, [&] {
        return search.bfs.Search(known, input.at, [&](VertexId v) {
            ++stats.expanded;
            if (trace) trace->visit(v);
            return v != input.at && select(v, target);
        });
    });
    if (!result) return std::unexpected(result.error());
    if (target == VertexId(-1)) return Path{};
    if (trace) trace->target = target;
    return search.bfs.Route(target, input.graph.EdgeCount());
}
} // namespace

Result<Plan> exploreReactive(const Exploration& input) {
    std::optional<LocalStep> best;
    auto result = input.graph.ForEachOutgoing(input.at, [&](VertexId v, EdgeId edge) -> Status {
        if (input.knowledge.recall(v).place == Place::Flight) return {};
        if (!best || scoreNeighbor(input, v) > scoreNeighbor(input, best->target))
            best = LocalStep{v, edge};
        return {};
    });
    if (!result) return std::unexpected(result.error());
    if (input.knowledge.frontier(input.at, input.tick) &&
        (!best || input.knowledge.visitedAt(best->target) != Memory::never)) return Review::Scan;
    if (!best) return Review::Wait;
    return *best;
}

Result<Plan> Exploration::nearestFrontier() const {
    const bool inspectHere = knowledge.frontier(at, tick);
    if (inspectHere && (memory.scanAt == at || !knowledge.recall(at).circulation())) return Review::Scan;
    int best = 0, examined = 0;
    auto route = breadthFirst(*this, stats, search, [&](VertexId v, VertexId& target) {
        const auto m = knowledge.recall(v);
        if (knowledge.frontier(v, tick)) {
            const int rank = m.place == Place::Junction ? 4 : m.circulation() ? 3 :
                             m.place == Place::Door ? 2 : 1;
            if (rank > best) {
                best = rank;
                target = v;
            }
        }
        // Ограничиваем просмотр после первого кандидата. Порядок внутри класса задаёт BFS.
        return best == 4 || (best && ++examined >= 128);
    });
    if (!route) return std::unexpected(route.error());
    if (route->edges.IsEmpty()) return inspectHere ? Review::Scan : Review::NoFrontier;
    return Move(*route);
}

Result<Plan> exploreFrontier(const Exploration& input) {
    return input.nearestFrontier();
}

Result<Path> Exploration::approach(Reason& reason, int padRetryAfter) const {
    const auto here = knowledge.recall(at);
    // Завершаем осмотр выбранного прохода до возврата к уже знакомой двери.
    const bool inspecting = memory.scanAt == at && knowledge.frontier(at, tick);
    const bool leaving = !inspecting && knowledge.knowsDoor &&
                         (here.place == Place::Room || here.place == Place::Unknown);
    const bool stairs = knowledge.firstStair >= 0 && (!knowledge.level.level || knowledge.level.towardsStreet());
    const bool signs = !knowledge.unreadSigns.IsEmpty();
    const bool returning = graph.passable(knowledge.returnTo);
    const bool approaching = graph.passable(knowledge.lastExit) &&
        (!knowledge.recall(knowledge.lastExit).pad || tick >= padRetryAfter);
    if (!(leaving || stairs || signs || returning || approaching)) return Path{};
    int distance = approaching ? graph.distanceSquared(at, knowledge.lastExit) : 0;
    return breadthFirst(*this, stats, search, [&](VertexId v, VertexId& target) {
        const auto m = knowledge.recall(v);
        if (approaching && knowledge.frontier(v, tick)) {
            const int remaining = graph.distanceSquared(v, knowledge.lastExit);
            if (remaining < distance) {
                distance = remaining;
                target = v;
                reason = Reason::ApproachExit;
            }
        }
        if (reason == Reason::ApproachExit) return false;
        if (v == knowledge.returnTo) {
            reason = Reason::Return;
            target = v;
            return !approaching;
        }
        if (reason == Reason::Return) return false;
        if (stairs && usefulStair(m, knowledge.level) && reason != Reason::Stairs &&
            !recentlyUsed(m.visited, tick)) {
            reason = Reason::Stairs;
            target = v;
            return !returning && !approaching;
        }
        if (signs && knowledge.canApproachLandmark(v, tick) && reason != Reason::Stairs && reason != Reason::Landmark) {
            reason = Reason::Landmark;
            target = v;
            return !returning && !stairs && !approaching;
        }
        if (leaving && m.place == Place::Door && target == VertexId(-1)) {
            reason = Reason::Door;
            target = v;
            return !returning && !stairs && !signs && !approaching;
        }
        return false;
    }, !returning);
}

namespace {
bool canUseExit(const Exploration& input, VertexId vertex, int padRetryAfter) {
    const auto memory = input.knowledge.recall(vertex);
    return memory.exit && (!memory.pad || input.tick >= padRetryAfter) && input.graph.passable(vertex);
}

bool canKeepRoute(const Agent& agent, const Exploration& input, bool alarm) {
    const auto& route = agent.navigation;
    if (!route.next() || !input.graph.passable(*route.next())) return false;
    const auto& k = input.knowledge;
    if (k.hazardsChanged)
        for (int i = route.cursor() + 1; i < route.path().vertices.GetCount(); ++i)
            if (!input.graph.passable(route.path().vertices[i])) return false;
    if (!alarm) return true;
    // Застряв при отступлении, снова проверяем путь вперёд. Временная
    // преграда могла исчезнуть, пока за спиной собралась очередь.
    if (k.recall(input.at).place == Place::Flight)
        return route.next() != input.previous || agent.motion.blockedTicks < goalRetry;
    const auto reason = route.routeReason();
    if (reason == Reason::ExitRoute) return canUseExit(input, route.target(), agent.motion.padRetryAfter);
    if (k.news == Cue::Exit || (k.exits && (k.hazardsChanged || input.tick >= route.nextGoalSearch))) return false;
    if (reason == Reason::ApproachExit) return !k.mapChanged;
    if (reason == Reason::Return) return true;
    if (reason == Reason::Stairs) return usefulStair(k.recall(route.target()), k.level);
    if (k.news == Cue::Stair) return false;
    if (reason == Reason::Landmark) return k.canApproachLandmark(route.target(), input.tick);
    if (reason == Reason::Door) return k.news != Cue::Sign;
    return k.news == Cue::None;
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
    auto& path = std::get<Path>(plan);
    if (path.vertices.GetCount() - 1 != path.edges.GetCount() || path.edges.IsEmpty() ||
        path.vertices[0] != input.at)
        return Fail(ErrorCode::InvalidState, "Стратегия вернула некорректный маршрут.");
    for (int i = 0; i < path.edges.GetCount(); ++i)
        if (!canTraverse(path.vertices[i], path.vertices[i + 1], path.edges[i]))
            return Fail(ErrorCode::InvalidState, "В маршруте есть недоступный переход.");
    return route.follow(Move(path), Reason::Frontier);
}
Status chooseGoal(Agent& agent, const Exploration& input, Counters& stats, SearchWorkspace& search) {
    auto& route = agent.navigation;
    auto& k = agent.knowledge;
    const auto here = k.recall(input.at);
    const bool onStair = usefulStair(here, k.level) && k.recall(input.previous).place != Place::Flight;
    const bool leaving = here.place == Place::Door && k.recall(input.previous).place == Place::Room;
    if (!onStair && !leaving && k.news == Cue::None && !k.hazardsChanged && input.tick < route.nextGoalSearch)
        return {};
    route.nextGoalSearch = input.tick + goalRetry;
    if (k.exits) {
        ++stats.replans;
        auto path = findExitRoute(input, agent.motion.padRetryAfter, stats, search);
        if (!path) return std::unexpected(path.error());
        if (!path->edges.IsEmpty()) return route.follow(Move(*path), Reason::ExitRoute);
        ++agent.metrics.failedSearches;
    }
    if ((onStair || leaving) && !input.graph.passable(k.returnTo)) {
        auto step = input.graph.ForEachOutgoing(input.at, [&](VertexId v, EdgeId edge) -> Status {
            const auto next = k.recall(v);
            if (onStair && next.place == Place::Flight && !recentlyUsed(next.visited, input.tick))
                return route.followStep(input.at, v, edge, Reason::Stairs);
            if (leaving && next.circulation() && !route.next())
                return route.followStep(input.at, v, edge, Reason::Door);
            return {};
        });
        if (!step || route.next()) return step;
    }
    Reason reason = Reason::NoFrontier;
    auto path = input.approach(reason, agent.motion.padRetryAfter);
    if (!path) return std::unexpected(path.error());
    if (path->edges.IsEmpty()) return {};
    ++stats.replans;
    return route.follow(Move(*path), reason);
}
} // namespace

Status planRoute(Agent& agent, Strategy strategy, bool alarm, int tick, Counters& stats, SearchWorkspace& search) {
    const Exploration input(agent, tick, stats, search);
    auto& route = agent.navigation;
    auto& k = agent.knowledge;
    const bool changed = k.mapChanged;
    if (canKeepRoute(agent, input, alarm)) {
        route.reason = route.routeReason();
        k.news = Cue::None;
        k.mapChanged = k.hazardsChanged = false;
        return {};
    }

    if (route.next()) route.invalidate(tick);
    else {
        if (route.routeReason() == Reason::Return || route.routeReason() == Reason::Stairs ||
            route.routeReason() == Reason::Door) route.nextGoalSearch = tick;
        route.clear();
    }
    route.reason = Reason::NoFrontier;
    if (k.recall(input.at).place == Place::Flight) return continueFlight(agent, input);
    if (alarm) {
        if (auto result = chooseGoal(agent, input, stats, search); !result) return result;
    }
    k.news = Cue::None;
    k.mapChanged = k.hazardsChanged = false;
    if (route.next()) {
        if (agent.metrics.firstGoal < 0) agent.metrics.firstGoal = tick;
        return {};
    }

    const auto explore = (alarm ? strategy : reactive).explore;
    if (!explore) return Fail(ErrorCode::InvalidArgument, "Неизвестная стратегия.");
    if (explore == exploreFrontier && !changed && tick < route.nextFrontierSearch) return {};
    ++stats.replans;
    auto plan = explore(input);
    if (!plan) return std::unexpected(plan.error());
    if (auto applied = applyExplorationPlan(route, input, *plan); !applied) return applied;
    route.nextFrontierSearch = route.reason == Reason::NoFrontier ? tick + goalRetry : 0;
    return {};
}
} // namespace evac
