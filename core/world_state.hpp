#pragma once
#include "world.hpp"
#include <optional>

namespace evac {
enum class AgentId : int;
struct Condition {
    uint8_t smoke : 2 = 0;
    bool fire : 1 = false, closed : 1 = false, obstacle : 1 = false, exitBoardOff : 1 = false, listed : 1 = false;
    int restrictedUntil{}, smokeUntil{};
    std::optional<AgentId> occupant;
};
using Conditions = DynamicArray<Condition>;
inline bool impassable(const Condition& c) { return c.closed || c.fire || c.obstacle || c.restrictedUntil != 0; }
struct PassageState {
    // Знак задаёт направление, модуль — число участников с учётом входных резервов.
    int flow{}, drainUntil{};
};
struct WorldState {
    Conditions cells;
    DynamicArray<PassageState> passages;
    DynamicArray<VertexId> affected;
    DynamicArray<bool> darkFloors;

    [[nodiscard]] Status initialize(const Building& b) {
        if (auto s = cells.Resize(b.graph().VertexCount()); !s) return s;
        if (auto s = passages.Resize(b.passageCount()); !s) return s;
        return darkFloors.Resize(b.floors());
    }
    [[nodiscard]] Status touch(VertexId v) {
        if (!v.Fits(cells.GetSize())) return Fail(ErrorCode::OutOfRange, "Неизвестная клетка.");
        auto& cell = cells[v.Index()];
        if (cell.listed) return {};
        if (auto added = affected.Append(v); !added) return added;
        cell.listed = true;
        return {};
    }
    bool alarm{}, helicopter{};
    int alarmAt{}, passengers{};
};
} // namespace evac
