#pragma once

#include "core/agent.hpp"
#include "core/diagnostics.hpp"
#include "libs/algorithms/ShortestPath.hpp"
#include "libs/algorithms/Traversal.hpp"
#include <climits>

// Маршрутизатор видит лишь подтверждённые вершины и рёбра.
class KnownGraph {
    const GridGraph& graph() const;
    const Knowledge& memory;
    int tick;
    bool stayOnFloor;

public:
    KnownGraph(const Knowledge& k, int t = 0, bool local = false);
    int bearing(VertexId from, VertexId to) const;
    int distanceSquared(VertexId from, VertexId to) const;
    int VertexCount() const;
    int EdgeCount() const;
    [[nodiscard]] Result<const int*> EdgeData(EdgeId e) const;
    bool passable(VertexId v) const;
    bool blocked(const NavigationState& route) const;
    template <class F> [[nodiscard]] Status ForEachOutgoing(VertexId v, F&& visit) const;
};
struct Penalties {
    int risk{}, queue{}, stale{};
    int sum() const;
};
struct PathContext {
    int levelDelta{};
    uint8_t fork{};
    bool turnsBack{};
};
struct SearchWorkspace {
    DynamicArray<PathContext> context;
    BfsWorkspace bfs;
    DijkstraWorkspace<int> dijkstra;
    bool profile{};
    AgentTrace trace;

    SearchTrace* beginSearch(AgentId id, int tick, Counters&, SearchKind kind = SearchKind::Dijkstra);

    template <class Search>
    auto measure(Counters& stats, Search run);
};
Penalties perceivedPenalty(const Memory&, int tick, int waiting);
[[nodiscard]] Status planCognitive(Agent&, int tick, Counters&, SearchWorkspace&);
[[nodiscard]] Status continueFlight(Agent&, const KnownGraph&);
[[nodiscard]] Status planRoute(Agent&, bool alarm, int tick, Counters&, SearchWorkspace&,
                               Strategy strategy = Config::defaultStrategy);

#include "core/navigation_templates.cpp"
