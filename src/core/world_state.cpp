#include "core/world_state.hpp"

bool impassable(const Condition& c) { return c.closed || c.fire || c.obstacle || c.restrictedUntil != 0; }

Status WorldState::initialize(const Building& b) {
    if (auto s = cells.Resize(b.graph().VertexCount()); !s) return s;
    if (auto s = passages.Resize(b.passageCount()); !s) return s;
    return darkFloors.Resize(b.floors());
}

Status WorldState::touch(VertexId v) {
    if (!v.Fits(cells.GetSize())) return Fail(ErrorCode::OutOfRange, "Неизвестная клетка.");
    auto& cell = cells[v.Index()];
    // Потушенная клетка остаётся в списке. При чтении берём её текущее состояние.
    if (cell.listed) return {};
    if (auto added = affected.Append(v); !added) return added;
    cell.listed = true;
    return {};
}
