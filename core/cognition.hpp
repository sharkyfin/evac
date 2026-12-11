#pragma once
#include "knowledge.hpp"

namespace evac {
enum class Goal { None, Exit, Approach, Retreat, Sign, Door, Stair, Return, Explore, Backtrack, Scan, Wait };
enum class Outcome { None, Reached, Exhausted, Blocked, Stale, Superseded, Returned, Displaced };
// Values are persisted in CSV traces. Code 8 is retired.
enum class Cause { Start, Arrival, Evidence, Obstruction, Risk, Queue, Loop, Timeout, Push = 9, Shortcut };
enum class BranchState { Unexplored, Partial, Exhausted, Blocked, Uncertain };

struct Sector {
    VertexId at{-1};
    // 0..15: observed boundary mask, 16: label, 17/18: up/down, 19: doorway.
    int direction{};
    bool operator==(const Sector&) const = default;
};
struct Branch {
    Sector key;
    int lastProgress{}, gained{}, attempts{}, retry{}, revision{};
    uint8_t sight{};
    bool dark{};
    BranchState state{};
    Outcome result{};
    Cause cause{};
    bool available(int tick, int localRevision) const {
        if (revision != localRevision) return true;
        return state != BranchState::Exhausted && tick >= retry;
    }
};

// Only selected sectors get entries. Indexing uses observed vertex identity, never map size.
class BranchMemory {
    DynamicArray<Branch> slots;
    int used{};
    static int locate(const DynamicArray<Branch>&, Sector);
public:
    const Branch* find(Sector) const;
    [[nodiscard]] Result<Branch*> edit(Sector);
    int size() const { return used; }
    int bytes() const { return slots.GetSize() * sizeof(Branch); }
};

struct Utility {
    int evidence{}, gain{}, floor{}, novelty{}, travel{}, risk{}, queue{}, stale{}, failure{}, change{};
    int score() const { return evidence + gain + floor + novelty - travel - risk - queue - stale - failure - change; }
};
struct Candidate {
    Goal kind{};
    Sector key;
    Utility value;
    int age{-1};
};
struct Intention {
    Goal kind{};
    Sector key;
    int score{}, since{}, progress{}, revision{}, remaining{}, facts{};
};

struct Footprint {
    VertexId from, to;
    int revision;
    bool fork;
};
struct Cognition {
    BranchMemory branches;
    Intention intent;
    Outcome outcome{};
    Cause cause{};
    DynamicArray<Footprint> history;
    unsigned steps{};
    int count{}, lastDiscovery{}, lastSearch{-1}, widening{}, loops{}, searches{};
    bool loop{}, enteredStair{};
    VertexId landing{-1};
    [[nodiscard]] Status arrive(const Knowledge&, VertexId from, VertexId at, unsigned moved,
                                int tick, bool displaced);
    int forkBonus(VertexId v) const;
    [[nodiscard]] Status finish(Outcome, Cause, const Knowledge&, int tick);
};
} // namespace evac
