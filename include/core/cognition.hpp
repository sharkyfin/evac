#pragma once
#include "core/knowledge.hpp"

// Goal codes 2 and 9 are retired. Keep the remaining CSV values stable.
enum class Goal { None, Exit, Retreat = 3, Sign, Door, Stair, Return, Explore, Scan = 10, Wait };
enum class Outcome { None, Reached, Exhausted, Blocked, Stale, Superseded, Returned, Displaced };
// Values are persisted in CSV traces. Code 8 is retired.
enum class Cause { Start, Arrival, Evidence, Obstruction, Risk, Queue, Loop, Timeout, Push = 9, Shortcut };

struct Sector {
    VertexId at{-1};
    // Младшие четыре бита задают ещё не осмотренные стороны.
    static constexpr int sign = 16, up = 17, down = 18, doorway = 19, arrival = 20;
    int direction{};
    static constexpr Sector stairs(VertexId at, int direction) { return {at, direction > 0 ? up : down}; }
    bool operator==(const Sector&) const = default;
};
struct Branch {
    Sector key;
    int gained{}, attempts{}, retry{}, revision{};
    uint8_t sight{};
    bool dark{};
    static constexpr int exhausted = Memory::never;
    bool available(int tick, int localRevision) const;
};

// Only selected sectors get entries. Indexing uses observed vertex identity, never map size.
class BranchMemory {
    DynamicArray<Branch> slots;
    int used{};
    static int locate(const DynamicArray<Branch>&, Sector);
    int index(Sector) const;
public:
    const Branch* find(Sector) const;
    Branch* find(Sector);
    [[nodiscard]] Result<Branch*> edit(Sector);
    int size() const;
    int bytes() const;
};

struct Utility {
    int evidence{}, gain{}, floor{}, novelty{}, travel{}, risk{}, queue{}, stale{}, failure{}, change{};
    int score() const;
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
    int score{}, since{}, progress{}, startRevision{};
};

struct Footprint {
    VertexId from, to;
    int revision;
};
struct Cognition {
    static constexpr int choiceLimit = 4, historyLimit = 64;
    BranchMemory branches;
    Intention intent;
    Outcome outcome{};
    Cause cause{};
    DynamicArray<Footprint> history;
    unsigned steps{};
    int count{}, lastSearch{-1}, widening{}, loops{}, searches{};
    bool loop{}, enteredStair{};
    [[nodiscard]] Status arrive(const Knowledge&, VertexId from, VertexId at, unsigned moved,
                                int tick, bool displaced);
    uint8_t forkBonus(VertexId v) const;
    void finish(Outcome, const Knowledge&, int tick);
};
