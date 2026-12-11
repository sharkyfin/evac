#pragma once

#include "agent.hpp"
#include "diagnostics.hpp"
#include "algorithms/ShortestPath.hpp"
#include "algorithms/Traversal.hpp"
#include <ctime>
#include <climits>

namespace evac {
// Маршрутизатор видит лишь подтверждённые вершины и рёбра.
class KnownGraph {
    const GridGraph& graph() const { return memory.layout->graph(); }
    const Knowledge& memory;
    int tick;
    bool stayOnFloor;

public:
    KnownGraph(const Knowledge& k, int t = 0, bool local = false) : memory(k), tick(t), stayOnFloor(local) {}
    int bearing(VertexId from, VertexId to) const {
        if (!memory.knows(from) || !memory.knows(to)) return -1;
        const auto a = graph().VertexData(from), b = graph().VertexData(to);
        return a && b ? directionTo(**a, **b) : -1;
    }
    int distanceSquared(VertexId from, VertexId to) const {
        if (!memory.knows(from) || !memory.knows(to)) return INT_MAX;
        const auto a = memory.layout->point(from), b = memory.layout->point(to);
        const int x = a.x - b.x, y = a.y - b.y;
        const auto d = int64_t(x) * x + int64_t(y) * y;
        return d > INT_MAX ? INT_MAX : int(d);
    }
    int VertexCount() const { return memory.vertexCount(); }
    int EdgeCount() const { return memory.links; }
    [[nodiscard]] Result<const int*> EdgeData(EdgeId e) const {
        if (!memory.knows(e)) return Fail(ErrorCode::NotFound, "Неизвестное ребро.");
        return graph().EdgeData(e);
    }
    bool passable(VertexId v) const { return memory.passable(v, tick); }
    bool blocked(const NavigationState& route) const {
        if (!route.next()) return false;
        if (!passable(*route.next())) return true;
        if (memory.hazardsChanged)
            for (int i = route.cursor() + 1; i < route.path().vertices.GetCount(); ++i)
                if (!passable(route.path().vertices[i])) return true;
        return false;
    }
    template <class F> [[nodiscard]] Status ForEachOutgoing(VertexId v, F&& visit) const {
        if (!v.Fits(VertexCount())) return Fail(ErrorCode::OutOfRange, "Вершина с таким ID отсутствует.");
        if (!memory.knows(v)) return {};
        return graph().ForEachOutgoing(v, [&](VertexId n, EdgeId e) -> Status {
            if (!memory.knows(e) || !passable(n)) return {};
            if (stayOnFloor && memory.recall(n).place == Place::Flight) return {};
            return visit(n, e);
        });
    }
};
struct Penalties {
    int risk{}, queue{}, stale{};
    int sum() const { return risk + queue + stale; }
};
struct PathContext {
    Penalties cost;
    int levelDelta{};
    uint8_t fork{};
    bool turnsBack{};
};
struct SearchWorkspace {
    DynamicArray<PathContext> context;
    BfsWorkspace bfs;
    DijkstraWorkspace<int> dijkstra;
    bool profile{};
    AgentTrace* observer{};

    SearchTrace* traceFor(AgentId id) const {
        return observer && observer->agent == int(id) ? &observer->search : nullptr;
    }

    template <class Search>
    auto measure(Counters& stats, Search run) {
        if (!profile) return run();
        const auto start = std::clock();
        auto result = run();
        stats.searchMs += 1000. * (std::clock() - start) / CLOCKS_PER_SEC;
        return result;
    }
};
Penalties perceivedPenalty(const Memory&, int tick, int waiting);
[[nodiscard]] Status planCognitive(Agent&, int tick, Counters&, SearchWorkspace&);
[[nodiscard]] Status continueFlight(Agent&, const KnownGraph&);
[[nodiscard]] Status planRoute(Agent&, bool alarm, int tick, Counters&, SearchWorkspace&,
                               Strategy strategy = Strategy::Cognitive);
} // namespace evac
