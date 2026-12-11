#include "cognition.hpp"
#include <algorithm>

namespace evac {
int BranchMemory::locate(const DynamicArray<Branch>& table, Sector key) {
    const unsigned mask = table.GetSize() - 1;
    unsigned i = (unsigned(key.at.Index()) * 2654435761u + unsigned(key.direction)) & mask;
    while (table[i].key.at != VertexId(-1) && table[i].key != key) i = (i + 1) & mask;
    return int(i);
}
const Branch* BranchMemory::find(Sector key) const {
    if (!used || key.at.Index() < 0) return nullptr;
    const auto& b = slots[locate(slots, key)];
    return b.key == key ? &b : nullptr;
}
Result<Branch*> BranchMemory::edit(Sector key) {
    if (key.at.Index() < 0) return Fail(ErrorCode::OutOfRange, "Invalid branch");
    if (auto* existing = find(key)) return &slots[int(existing - &slots[0])];
    if (2 * used >= slots.GetSize()) {
        DynamicArray<Branch> grown;
        if (auto s = grown.Resize(std::max(8, slots.GetSize() * 2)); !s) return std::unexpected(s.error());
        for (int i = 0; i < slots.GetSize(); ++i)
            if (slots[i].key.at != VertexId(-1)) grown[locate(grown, slots[i].key)] = slots[i];
        slots = Move(grown);
    }
    auto& branch = slots[locate(slots, key)];
    branch.key = key;
    ++used;
    return &branch;
}

Status Cognition::arrive(const Knowledge& k, VertexId from, VertexId at, unsigned moved, int tick, bool displaced) {
    if (steps == moved) return {};
    steps = moved;
    if (history.IsEmpty())
        if (auto s = history.Resize(64); !s) return s;
    const auto place = k.recall(at).place;
    const bool fork = place == Place::Junction || place == Place::Door || place == Place::Hall;
    if (!displaced && intent.kind != Goal::Exit && intent.kind != Goal::Return) {
        for (int d = 1; d <= std::min(count, 64); ++d) {
            const auto& previous = history[(count - d) % 64];
            if (previous.revision != k.revision) break;
            if (previous.from == from && previous.to == at) {
                loop = true;
                ++loops;
                break;
            }
        }
    }
    history[count++ % 64] = {from, at, k.revision, fork};
    if (displaced) return finish(Outcome::Displaced, Cause::Push, k, tick);
    return {};
}

int Cognition::forkBonus(VertexId v) const {
    for (int d = 1; d <= std::min(count, 64); ++d) {
        const auto& f = history[(count - d) % 64];
        if (f.fork && f.to == v) return 65 - d;
    }
    return 0;
}

Status Cognition::finish(Outcome result, Cause why, const Knowledge& k, int tick) {
    if (intent.kind == Goal::None) return {};
    outcome = result;
    if (branches.find(intent.key)) {
        auto slot = branches.edit(intent.key);
        if (!slot) return std::unexpected(slot.error());
        auto& b = **slot;
        const int gained = k.revision - intent.facts;
        b.gained += gained;
        if (gained > 0) b.lastProgress = tick;
        b.revision = k.localRevision(b.key.at);
        b.sight = k.sight;
        b.dark = k.dark;
        b.result = result;
        b.cause = why;
        b.retry = 0;
        if (result == Outcome::Blocked || result == Outcome::Returned) {
            b.state = BranchState::Blocked;
            b.retry = tick + 45;
        } else if (result == Outcome::Exhausted) {
            b.state = BranchState::Exhausted;
        } else if (result == Outcome::Stale || result == Outcome::Displaced) {
            b.state = BranchState::Uncertain;
            b.retry = tick + 30;
        } else b.state = BranchState::Partial;
    }
    intent = {};
    return {};
}
} // namespace evac
