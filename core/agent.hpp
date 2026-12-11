#pragma once
#include "knowledge.hpp"
#include <optional>

namespace evac {
enum class Familiarity { Employee, Visitor, Stranger };
enum class State { Idle, Sitting, Exploring, Following, Waiting, Stumble, AtPad, Evacuated };
enum class Reason { Routine, ExitRoute, LocalStep, Frontier, Scan, Conflict, Push, Boarded, Return, Door, Stairs, Wait, Reaction, WaitForFlight, NoFrontier, Landmark, ApproachExit };
struct Traits {
    Familiarity familiarity{};
    int speed{}, selfishness{}, model{}, radius{}, angle{};
    int recognition{recognitionPercent.mean};
}; // см/с, проценты
enum class AgentId : int {};
struct Transit {
    VertexId target;
    int remaining, duration;
};
struct MotionState {
    VertexId at, previous{-1};
    int heading{}, readyAt{}, blockedTicks{}, padArrivalTick{-1}, padRetryAfter{};
    int gaze{-1}, stairDirection{};
    VertexId stairEntry{-1};
    std::optional<Transit> transit;
};
class NavigationState {
    Path route;
    int nextIndex{};
    Reason plannedReason{Reason::Routine};

public:
    Reason reason{Reason::Routine};
    int nextGoalSearch{}, nextFrontierSearch{}, replannedAt{-1};
    VertexId scanAt{-1};
    int scans{};
    VertexId recent[4]{};
    unsigned steps{};
    bool glance{};
    bool recentlyVisited(VertexId v) const {
        for (unsigned i = 0; i < steps && i < 4; ++i)
            if (recent[i] == v) return true;
        return false;
    }
    const Path& path() const { return route; }
    int cursor() const { return nextIndex; }
    Reason routeReason() const { return plannedReason; }
    VertexId target() const {
        return route.vertices.IsEmpty() ? VertexId(-1) : route.vertices[route.vertices.GetCount() - 1];
    }
    std::optional<VertexId> next() const {
        if (nextIndex < route.vertices.GetCount()) return route.vertices[nextIndex];
        return std::nullopt;
    }
    void advance() {
        if (nextIndex < route.vertices.GetCount()) ++nextIndex;
    }
    void clear() {
        route.vertices.Reset();
        route.edges.Reset();
        nextIndex = 0;
        plannedReason = Reason::Routine;
    }
    void invalidate(int tick) {
        replannedAt = nextGoalSearch = tick;
        clear();
    }
    [[nodiscard]] Status follow(Path path, Reason why) {
        if (path.vertices.GetCount() - 1 != path.edges.GetCount())
            return Fail(ErrorCode::InvalidState, "Некорректная форма маршрута.");
        route = Move(path);
        nextIndex = 1;
        reason = plannedReason = why;
        return {};
    }
    [[nodiscard]] Status followStep(VertexId from, VertexId to, EdgeId edge, Reason why = Reason::LocalStep);
};
struct AgentMetrics {
    int distance{}, waitTicks{}, revisits{}, evacuationTick{-1};
    int scanTicks{}, exploreTicks{}, cycles{}, firstGoal{-1}, stalls{};
    int goalReached{-1}, failedSearches{}, conflicts{};
    bool stalled{};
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
