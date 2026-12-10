#pragma once
#include "world.hpp"
#include <optional>

namespace evac {
enum class AgentId : int;
struct Condition {
    bool fire{}, smoke{}, closed{}, listed{};
    std::optional<AgentId> occupant;
};
using Conditions = DynamicArray<Condition>;
inline bool impassable(const Condition& c) { return c.closed || c.fire; }
struct PassageState {
    // Знак задаёт направление, модуль — число участников с учётом входных резервов.
    int flow{}, drainUntil{};
};
struct WorldState {
    Conditions cells;
    DynamicArray<PassageState> passages;
    DynamicArray<VertexId> affected;

    [[nodiscard]] Status initialize(const Building& b) {
        if (auto s = cells.Resize(b.graph().VertexCount()); !s) return s;
        return passages.Resize(b.passageCount());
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
