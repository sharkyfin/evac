#pragma once
#include "world.hpp"
#include <optional>

namespace evac {
enum class Familiarity { Employee, Visitor, Stranger };
enum class State { Idle, Sitting, Exploring, Following, Waiting, Stumble, AtPad, Evacuated };
enum class Reason { Routine, ExitRoute, LocalStep, Frontier, Scan, Conflict, Push, Boarded };
struct Traits {
    Familiarity familiarity{};
    int speed{}, selfishness{}, model{}, radius{}, angle{};
}; // см/с, проценты
struct Memory {
    static constexpr uint16_t never = UINT16_MAX; // Горизонт прогона — максимум 36 000 тактов.
    uint16_t observed{never}, visited{never}, avoidUntil{};
    int8_t arrow : 4 = -1;
    bool landing : 1 = false;
    uint8_t inspected : 4 = 0;
    bool known : 1 = false, forbidden : 1 = false, exit : 1 = false, flight : 1 = false;
};
static_assert(sizeof(Memory) <= 8);
struct Knowledge {
    DynamicArray<Memory> nodes;
    DynamicArray<uint8_t> edges;
    // Рёбра имеют плотные ID. Каждому подтверждённому переходу достаточно одного бита.
    bool knows(EdgeId e) const { return edges[e.Index() / 8] & (1u << (e.Index() % 8)); }
    void learn(EdgeId e) { edges[e.Index() / 8] |= 1u << (e.Index() % 8); }
    DynamicArray<VertexId> visible;
    int seenTick{-1}, exits{}, hint{-1}, crowdHeading{-1};
    bool dirty{true};
};
enum class AgentId : int {};
struct Agent {
    AgentId id{};
    Traits traits;
    VertexId at, spawn, previous{-1};
    int initialHeading{};
    int heading{}, remaining{}, duration{}, ready{}, wait{}, released{-1};
    int distance{}, waitTicks{}, padSince{-1};
    State state{State::Idle};
    Reason reason{Reason::Routine}, routeReason{Reason::Routine};
    Knowledge knowledge;
    Path path;
    int cursor{};
    std::optional<VertexId> to;
    bool moving() const { return to.has_value(); }
    void forgetRoute() {
        path = {};
        cursor = 0;
    }
};
struct Condition {
    bool fire{}, smoke{}, closed{};
    // На вершине-идентификаторе лестницы знак потока задаёт направление,
    // модуль — число участников, включая резерв первого шага.
    int8_t flow{};
    int drainUntil{};
    std::optional<AgentId> occupant;
};
using Conditions = DynamicArray<Condition>;
bool impassable(const Condition& c);
bool visible(const Building&, const Conditions&, Point from, Point to, int heading, int radius, int fov);
Status initializeKnowledge(const Building&, Agent&);
Status observe(const Building&, const Conditions&, const DynamicArray<Agent>&, Agent&, int tick,
               const Config&);
struct Counters {
    int conflicts{}, attempts{}, pushes{}, replans{}, bfs{}, dijkstra{}, peakClaims{}, claimedCells{},
        claims{};
    int64_t settled{};
};

// Только подтверждённые переходы. Поиску передаётся этот объект, сама топология закрыта.
class KnownGraph {
    const GridGraph& graph;
    const Knowledge& memory;
    int tick;

public:
    KnownGraph(const GridGraph& g, const Knowledge& k, int t = 0) : graph(g), memory(k), tick(t) {}
    Point point(VertexId v) const {
        assert(memory.nodes[v.Index()].known);
        auto p = graph.VertexData(v);
        assert(p);
        return **p;
    }
    int VertexCount() const { return graph.VertexCount(); }
    int EdgeCount() const { return graph.EdgeCount(); }
    Result<const int*> EdgeData(EdgeId e) const {
        if (!e.Fits(graph.EdgeCount()) || !memory.knows(e))
            return std::unexpected("Неизвестное ребро.");
        return graph.EdgeData(e);
    }
    template <class F> Status ForEachOutgoing(VertexId v, F&& visit) const {
        return graph.ForEachOutgoing(v, [&](VertexId n, EdgeId e) -> Status {
            if (memory.knows(e) && !memory.nodes[n.Index()].forbidden &&
                memory.nodes[n.Index()].avoidUntil <= tick)
                return visit(n, e);
            return {};
        });
    }
};
enum class Strategy { Reactive, Frontier };
// Формирует личный маршрут. Пустой путь означает осмотр или ожидание.
Status decide(const KnownGraph&, Agent&, Strategy, bool alarm, int tick, Counters&);
} // namespace evac
