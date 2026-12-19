#include "core/cognition.hpp"
#include <algorithm>

int BranchMemory::size() const { return used; }
int BranchMemory::bytes() const { return slots.GetSize() * sizeof(Branch); }

int BranchMemory::locate(const DynamicArray<Branch>& table, Sector key) {
    // Размер таблицы всегда равен степени двойки, поэтому для перехода по кругу
    // хватает битовой маски. Записи не удаляем, и первое пустое место завершает поиск.
    const unsigned mask = table.GetSize() - 1;
    unsigned i = (unsigned(key.at.Index()) * 2654435761u + unsigned(key.direction)) & mask;
    while (table[i].key.at != VertexId(-1) && table[i].key != key) i = (i + 1) & mask;
    return int(i);
}
int BranchMemory::index(Sector key) const {
    if (!used || key.at.Index() < 0) return -1;
    const int slot = locate(slots, key);
    return slots[slot].key == key ? slot : -1;
}
const Branch* BranchMemory::find(Sector key) const {
    const int i = index(key);
    return i < 0 ? nullptr : &slots[i];
}
Branch* BranchMemory::find(Sector key) {
    const int i = index(key);
    return i < 0 ? nullptr : &slots[i];
}
Result<Branch*> BranchMemory::edit(Sector key) {
    if (key.at.Index() < 0) return Fail(ErrorCode::OutOfRange, "Invalid branch");
    if (auto* existing = find(key)) return existing;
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
        if (auto s = history.Resize(historyLimit); !s) return s;
    // Возврат по коридору сам по себе нормален. Цикл возникает, когда агент снова
    // идёт по тому же ребру в ту же сторону и с тех пор ничего не узнал.
    if (!displaced && intent.kind != Goal::Exit) {
        for (int d = 1; d <= std::min(count, historyLimit); ++d) {
            const auto& previous = history[(count - d) % historyLimit];
            if (previous.revision != k.revision) break;
            if (previous.from == from && previous.to == at) {
                loop = true;
                ++loops;
                break;
            }
        }
    }
    history[count++ % historyLimit] = {from, at, k.revision};
    if (displaced) finish(Outcome::Displaced, k, tick);
    return {};
}

uint8_t Cognition::forkBonus(VertexId v) const {
    for (int d = 1; d <= std::min(count, historyLimit); ++d) {
        const auto& f = history[(count - d) % historyLimit];
        if (f.to == v) return historyLimit + 1 - d;
    }
    return 0;
}

void Cognition::finish(Outcome result, const Knowledge& k, int tick) {
    if (intent.kind == Goal::None) return;
    outcome = result;
    if (auto* b = branches.find(intent.key)) {
        // Засчитываем всё, что удалось узнать по дороге, даже если до самой цели не дошли.
        b->gained += k.revision - intent.startRevision;
        b->revision = k.localRevision(b->key.at);
        b->sight = k.sight;
        b->dark = k.dark;
        if (result == Outcome::Blocked || result == Outcome::Returned) b->retry = tick + 45;
        if (result == Outcome::Stale || result == Outcome::Displaced) b->retry = tick + 30;
        if (result == Outcome::Exhausted || (result == Outcome::Reached && intent.kind == Goal::Stair))
            b->retry = Branch::exhausted;
    }
    intent = {};
    enteredStair = false;
}

bool Branch::available(int tick, int localRevision) const {
    return revision != localRevision || tick >= retry;
}

int Utility::score() const { return evidence + gain + floor + novelty - travel - risk - queue - stale - failure - change; }
