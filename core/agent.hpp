#pragma once
#include "knowledge.hpp"
#include <optional>

namespace evac {
enum class Familiarity { Employee, Visitor, Stranger };
enum class State { Idle, Sitting, Exploring, Following, Waiting, Stumble, AtPad, Evacuated };
enum class Reason { Routine, ExitRoute, LocalStep, Frontier, Scan, Conflict, Push, Boarded };
struct Traits {
    Familiarity familiarity{};
    int speed{}, selfishness{}, model{}, radius{}, angle{};
}; // см/с, проценты
enum class AgentId : int {};
struct Transit {
    VertexId target;
    int remaining, duration;
};
struct MotionState {
    VertexId at, previous{-1};
    int heading{}, readyAt{}, blockedTicks{}, padArrivalTick{-1}, padRetryAfter{};
    std::optional<Transit> transit;
};
struct NavigationState {
    Path path;
    int cursor{};
    Reason reason{Reason::Routine}, routeReason{Reason::Routine};

    void clear() {
        path.vertices.Reset();
        path.edges.Reset();
        cursor = 0;
    }
    void follow(Path route, Reason why) {
        path = Move(route);
        cursor = 1;
        reason = routeReason = why;
    }
};
struct AgentMetrics {
    int distance{}, waitTicks{}, evacuationTick{-1};
};
struct Agent {
    AgentId id{};
    Traits traits;
    Knowledge knowledge;
    MotionState motion;
    NavigationState navigation;
    AgentMetrics metrics;
    State state{State::Idle};

    bool moving() const { return motion.transit.has_value(); }
    std::optional<VertexId> destination() const {
        if (motion.transit) return motion.transit->target;
        return std::nullopt;
    }
};
struct Counters {
    int peakClaims{};
    int64_t conflicts{}, attempts{}, pushes{}, replans{}, bfs{}, dijkstra{}, claimedCells{}, claims{};
    int64_t settled{}, expanded{};
    double searchMs{};
};

} // namespace evac
