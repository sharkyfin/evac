#pragma once
#include "core/cognition.hpp"
#include <optional>

enum class State { Idle, Sitting, Exploring, Following, Waiting, Stumble, AtPad, Evacuated };
enum class Reason { Routine, ExitRoute, LocalStep, Explore, Scan, Conflict, Push, Boarded, Return, Door, Stairs, Wait, Reaction, WaitForFlight, ScanComplete, Landmark, ApproachExit };
struct Traits {
    int profile{}, rememberedSteps{};
    bool knowsPlan{true};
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
    bool canUseExit(const Memory& cell, int tick) const;
};
class NavigationState {
    Path route;
    int nextIndex{};
    Reason plannedReason{Reason::Routine};

public:
    Reason reason{Reason::Routine};
    int nextGoalSearch{}, replannedAt{-1};
    int scans{};
    VertexId recent[4]{};
    unsigned steps{};
    bool glance{};
    bool recentlyVisited(VertexId v) const;
    const Path& path() const;
    int cursor() const;
    Reason routeReason() const;
    VertexId target() const;
    std::optional<VertexId> next() const;
    void advance();
    void clear();
    void invalidate(int tick);
    [[nodiscard]] Status follow(Path path, Reason why);
    [[nodiscard]] Status followStep(VertexId from, VertexId to, EdgeId edge, Reason why = Reason::LocalStep);
};
struct AgentMetrics {
    int distance{}, waitTicks{}, revisits{}, evacuationTick{-1};
    int scanTicks{}, exploreTicks{}, cycles{}, firstGoal{-1}, stalls{};
    int goalReached{-1}, conflicts{};
    bool stalled{};
};
struct Agent {
    AgentId id{};
    Traits traits;
    Knowledge knowledge;
    MotionState motion;
    NavigationState navigation;
    AgentMetrics metrics;
    Cognition cognition;
    State state{State::Idle};

    bool moving() const;
    std::optional<VertexId> destination() const;
};
struct Counters {
    int peakClaims{};
    int64_t conflicts{}, attempts{}, pushes{}, replans{}, dijkstra{}, claimedCells{}, claims{};
    int64_t settled{}, bfs{}, expanded{};
    double searchMs{};
};
