#pragma once

#include "agent.hpp"
#include "diagnostics.hpp"
#include "algorithms/ShortestPath.hpp"
#include "algorithms/Traversal.hpp"
#include <ctime>
#include <climits>
#include <variant>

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
        return x * x + y * y;
    }
    int VertexCount() const { return memory.vertexCount(); }
    int EdgeCount() const { return memory.links; }
    [[nodiscard]] Result<const int*> EdgeData(EdgeId e) const {
        if (!memory.knows(e)) return Fail(ErrorCode::NotFound, "Неизвестное ребро.");
        return graph().EdgeData(e);
    }
    bool connects(VertexId from, VertexId to, EdgeId e) const {
        if (!memory.knows(e)) return false;
        const auto ends = graph().Endpoints(e);
        if (!ends) return false;
        const auto [a, b] = **ends;
        return (a == from && b == to) || (a == to && b == from);
    }
    bool passable(VertexId v) const { return memory.passable(v, tick); }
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
struct SearchWorkspace {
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
struct LocalStep {
    VertexId target;
    EdgeId edge;
    Reason reason{Reason::LocalStep};
};
enum class Review { Scan, Wait, NoFrontier };
using Plan = std::variant<Path, LocalStep, Review>;

class Exploration {
    Counters& stats;
    SearchWorkspace& search;

public:
    const KnownGraph graph;
    const Knowledge& knowledge;
    const VertexId at, previous;
    const AgentId id;
    const int heading, tick;
    const NavigationState& memory;

    Exploration(const Agent& a, int t, Counters& counters, SearchWorkspace& workspace)
        : stats(counters), search(workspace), graph(a.knowledge, t), knowledge(a.knowledge),
          at(a.motion.at), previous(a.motion.previous), id(a.id), heading(a.motion.heading), tick(t),
          memory(a.navigation) {}
    // Поиск и восстановление пути едины. Дерево предыдущего агента недоступно.
    [[nodiscard]] Result<Plan> nearestFrontier() const;
    [[nodiscard]] Result<Path> approach(Reason& reason, int padRetryAfter) const;
};

using Explore = Result<Plan> (*)(const Exploration&);
struct Strategy {
    const char* name; // Строковый литерал для подписи эксперимента.
    Explore explore;
};

[[nodiscard]] Result<Plan> exploreReactive(const Exploration&);
[[nodiscard]] Result<Plan> exploreFrontier(const Exploration&);
inline constexpr Strategy reactive{"Reactive", exploreReactive}, frontier{"Frontier", exploreFrontier};

[[nodiscard]] Status planRoute(Agent&, Strategy, bool alarm, int tick, Counters&, SearchWorkspace&);
} // namespace evac
