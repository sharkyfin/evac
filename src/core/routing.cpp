#include "core/navigation.hpp"
#include <tuple>

struct Step {
    VertexId target;
    EdgeId edge;
};

// До тревоги и при локальной разведке Reactive применяется одно правило шага.
static auto walkingPreference(const Agent& agent, const KnownGraph& graph, VertexId neighbor, int tick) {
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

static Status chooseNeighbor(Agent& agent, const KnownGraph& graph, int tick) {
    auto& route = agent.navigation;
    const auto& knowledge = agent.knowledge;
    const auto at = agent.motion.at;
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

static Status planRoutineWalk(Agent& agent, int tick, Counters& stats) {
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
    return chooseNeighbor(agent, graph, tick);
}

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

constexpr int retryInterval = 30;

static bool usefulStair(const Memory& m, const LevelBelief& level) {
    return m.stairDirection() && (!level.level || level.towardsStreet() == m.stairDirection());
}

static bool recentlyVisited(const Memory& m, int tick) {
    return m.visited != Memory::never && tick - m.visited <= 600;
}

// Дейкстра по длине пути до ближайшего известного выхода.
static Status routeToExit(Agent& a, const KnownGraph& graph, int tick, Counters& stats, SearchWorkspace& search) {
    ++stats.dijkstra;
    auto* trace = search.traceFor(a.id);
    if (trace) trace->begin(tick);
    auto exit = [&](VertexId v) {
        const auto m = a.knowledge.recall(v);
        return v != a.motion.at && m.exit && (!m.pad || tick >= a.motion.padRetryAfter);
    };
    auto visit = [&](VertexId v) -> Status {
        ++stats.settled;
        if (trace) trace->visit(v);
        return {};
    };
    auto path = search.measure(stats, [&] {
        return search.dijkstra.Nearest(graph, a.motion.at, [](int cost) { return cost; }, exit, visit);
    });
    if (!path) return std::unexpected(path.error());
    if (path->edges.IsEmpty()) return {};
    if (trace) trace->target = path->vertices[path->vertices.GetCount() - 1];
    return a.navigation.follow(Move(*path), Reason::ExitRoute);
}

enum class Priority { None, Boundary, Doorway, Passage, Junction, Door, Sign, Stair, Return, Approach };

struct Waypoint {
    VertexId target{-1};
    Priority priority{};
    Reason reason{Reason::Explore};
    void offer(VertexId v, Priority rank, Reason why) {
        if (rank > priority) *this = {v, rank, why};
    }
};

static Priority frontierPriority(const Memory& m) {
    if (m.place == Place::Junction) return Priority::Junction;
    if (m.circulation()) return Priority::Passage;
    return m.place == Place::Door ? Priority::Doorway : Priority::Boundary;
}

// Оба алгоритма могут идти к наблюдаемому ориентиру. Только Frontier
// выбирает удалённую границу личной карты, когда ориентиров нет.
struct Exploration {
    Agent& a;
    const Knowledge& k;
    int tick;
    bool frontier;
    KnownGraph graph;
    bool leaving, returning, approaching;
    int distance;
    Waypoint best;

    Exploration(Agent& agent, int now, Strategy strategy)
        : a(agent), k(agent.knowledge), tick(now), frontier(strategy == Strategy::Frontier),
          graph(k, now, !k.passable(k.returnTo, now)),
          leaving(k.knowsDoor && (k.recall(a.motion.at).place == Place::Room || k.recall(a.motion.at).place == Place::Unknown)),
          returning(graph.passable(k.returnTo)),
          approaching(graph.passable(k.lastExit) && k.level.relative == k.lastExitLevel &&
                      (!k.recall(k.lastExit).pad || tick >= a.motion.padRetryAfter)),
          distance(approaching ? graph.distanceSquared(a.motion.at, k.lastExit) : 0) {}

    void consider(VertexId v) {
        if (v == a.motion.at) return;
        const auto m = k.recall(v);
        if (v == k.returnTo) best.offer(v, Priority::Return, Reason::Return);
        if (usefulStair(m, k.level) && !recentlyVisited(m, tick))
            best.offer(v, Priority::Stair, Reason::Stairs);
        if (!k.unreadSigns.IsEmpty() && k.canApproachLandmark(v, tick))
            best.offer(v, Priority::Sign, Reason::Landmark);
        if (leaving && m.place == Place::Door && v != a.motion.previous)
            best.offer(v, Priority::Door, Reason::Door);
        if (!(frontier || approaching) || !k.needsScan(v, tick)) return;
        if (approaching && graph.distanceSquared(v, k.lastExit) < distance) {
            distance = graph.distanceSquared(v, k.lastExit);
            best = {v, Priority::Approach, Reason::ApproachExit};
        }
        if (frontier) best.offer(v, frontierPriority(m), Reason::Explore);
    }

    Status findWaypoint(Counters& stats, SearchWorkspace& search) {
        const bool stairs = k.firstStair >= 0 && (!k.level.level || k.level.towardsStreet());
        const bool landmarks = returning || approaching || stairs || !k.unreadSigns.IsEmpty();
        if (!frontier && !leaving && !landmarks) return {};
        ++stats.bfs;
        auto* trace = search.traceFor(a.id);
        if (trace) trace->begin(tick, SearchKind::BreadthFirst);
        int examined = 0;
        auto visit = [&](VertexId v) {
            ++stats.expanded;
            if (trace) trace->visit(v);
            consider(v);
            if (approaching || returning) return !approaching && best.priority == Priority::Return;
            if (best.priority == Priority::Stair) return true;
            if (stairs) return false;
            if (best.priority == Priority::Sign) return true;
            if (!k.unreadSigns.IsEmpty()) return false;
            if (best.priority == Priority::Door) return true;
            return !leaving && (best.priority == Priority::Junction ||
                                (best.priority != Priority::None && ++examined >= 128));
        };
        auto result = search.measure(stats, [&] { return search.bfs.Search(graph, a.motion.at, visit); });
        if (!result || best.priority == Priority::None) return result;
        if (trace) trace->target = best.target;
        auto path = search.bfs.Route(best.target, graph.EdgeCount());
        if (!path) return std::unexpected(path.error());
        return a.navigation.follow(Move(*path), best.reason);
    }
};

static Status crossThreshold(Agent& a, const KnownGraph& graph, int tick) {
    const auto& k = a.knowledge;
    const auto here = k.recall(a.motion.at);
    const auto previous = k.recall(a.motion.previous).place;
    const bool stairs = usefulStair(here, k.level) && previous != Place::Flight;
    const bool door = here.place == Place::Door && previous == Place::Room;
    if ((!stairs && !door) || graph.passable(k.returnTo)) return {};
    return graph.ForEachOutgoing(a.motion.at, [&](VertexId v, EdgeId edge) -> Status {
        if (a.navigation.next()) return {};
        const auto m = k.recall(v);
        if (stairs && m.place == Place::Flight && !recentlyVisited(m, tick))
            return a.navigation.followStep(a.motion.at, v, edge, Reason::Stairs);
        if (door && m.circulation()) return a.navigation.followStep(a.motion.at, v, edge, Reason::Door);
        return {};
    });
}

static bool keepRoute(const Agent& a, const KnownGraph& graph, int tick) {
    const auto& k = a.knowledge;
    const auto& route = a.navigation;
    if (!route.next() || graph.blocked(route)) return false;
    if (k.recall(a.motion.at).place == Place::Flight)
        return route.next() != a.motion.previous || a.motion.blockedTicks < retryInterval;
    if (route.routeReason() == Reason::ExitRoute) return k.news != Cue::Exit;
    if (k.news == Cue::Exit || (k.exits && tick >= route.nextGoalSearch)) return false;
    switch (route.routeReason()) {
    case Reason::Return: return true;
    case Reason::ApproachExit: return !k.mapChanged;
    case Reason::Stairs: return usefulStair(k.recall(route.target()), k.level);
    case Reason::Landmark: return k.news != Cue::Stair && k.canApproachLandmark(route.target(), tick);
    case Reason::Door: return k.news < Cue::Sign;
    default: return k.news == Cue::None;
    }
}

static Status planExploration(Agent& a, Strategy strategy, int tick, Counters& stats, SearchWorkspace& search) {
    auto& route = a.navigation;
    auto& k = a.knowledge;
    const KnownGraph graph(k, tick);
    if (keepRoute(a, graph, tick)) {
        route.reason = route.routeReason();
        return {};
    }
    if (route.next()) route.invalidate(tick);
    const bool arrived = route.target() == a.motion.at;
    const bool inspect = arrived && route.routeReason() == Reason::Explore && k.needsScan(a.motion.at, tick);
    const bool review = tick >= route.nextGoalSearch || k.news != Cue::None || k.hazardsChanged ||
                        (arrived && route.routeReason() != Reason::LocalStep);
    route.clear();
    if (k.recall(a.motion.at).place == Place::Flight) return continueFlight(a, graph);
    if (!review && !k.mapChanged && route.reason == Reason::Wait) return {};
    ++stats.replans;
    if (review) {
        route.nextGoalSearch = tick + retryInterval;
        if (k.exits) {
            if (auto result = routeToExit(a, graph, tick, stats, search); !result || route.next()) return result;
        }
    }
    if (auto result = crossThreshold(a, graph, tick); !result || route.next()) return result;
    if (inspect) {
        route.reason = Reason::Scan;
        return {};
    }
    if (review || strategy == Strategy::Frontier) {
        Exploration exploration(a, tick, strategy);
        if (auto result = exploration.findWaypoint(stats, search); !result || route.next()) return result;
    }
    if (strategy == Strategy::Reactive) return chooseNeighbor(a, graph, tick);
    route.reason = k.needsScan(a.motion.at, tick) ? Reason::Scan : Reason::Wait;
    return {};
}

Status planRoute(Agent& agent, bool alarm, int tick, Counters& stats, SearchWorkspace& search, Strategy strategy) {
    if (!alarm) return planRoutineWalk(agent, tick, stats);
    if (strategy == Strategy::Cognitive) return planCognitive(agent, tick, stats, search);
    auto result = planExploration(agent, strategy, tick, stats, search);
    if (!result) return result;
    agent.knowledge.acknowledge();
    const auto reason = agent.navigation.routeReason();
    if (agent.metrics.firstGoal < 0 && agent.navigation.next() && reason != Reason::Explore && reason != Reason::LocalStep)
        agent.metrics.firstGoal = tick;
    return {};
}

const GridGraph& KnownGraph::graph() const { return memory.layout->graph(); }

KnownGraph::KnownGraph(const Knowledge& k, int t, bool local) : memory(k), tick(t), stayOnFloor(local) {}

int KnownGraph::bearing(VertexId from, VertexId to) const {
    if (!memory.knows(from) || !memory.knows(to)) return -1;
    const auto a = graph().VertexData(from), b = graph().VertexData(to);
    return a && b ? directionTo(**a, **b) : -1;
}

int KnownGraph::distanceSquared(VertexId from, VertexId to) const {
    if (!memory.knows(from) || !memory.knows(to)) return INT_MAX;
    const auto a = memory.layout->point(from), b = memory.layout->point(to);
    const int x = a.x - b.x, y = a.y - b.y;
    const auto d = int64_t(x) * x + int64_t(y) * y;
    return d > INT_MAX ? INT_MAX : int(d);
}

int KnownGraph::VertexCount() const { return memory.vertexCount(); }

int KnownGraph::EdgeCount() const { return memory.links; }

Result<const int*> KnownGraph::EdgeData(EdgeId e) const {
    if (!memory.knows(e)) return Fail(ErrorCode::NotFound, "Неизвестное ребро.");
    return graph().EdgeData(e);
}

bool KnownGraph::passable(VertexId v) const { return memory.passable(v, tick); }

bool KnownGraph::blocked(const NavigationState& route) const {
    if (!route.next()) return false;
    if (!passable(*route.next())) return true;
    if (memory.hazardsChanged)
        for (int i = route.cursor() + 1; i < route.path().vertices.GetCount(); ++i)
            if (!passable(route.path().vertices[i])) return true;
    return false;
}

SearchTrace* SearchWorkspace::traceFor(AgentId id) const {
    return observer && observer->agent == int(id) ? &observer->search : nullptr;
}

int Penalties::sum() const { return risk + queue + stale; }
