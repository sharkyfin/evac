#pragma once
#include "core/world.hpp"
#include <optional>

enum class AgentId : int;
struct Condition {
    uint8_t smoke : 2 = 0;
    bool fire : 1 = false, closed : 1 = false, obstacle : 1 = false, exitBoardOff : 1 = false, listed : 1 = false;
    int restrictedUntil{}, smokeUntil{};
    std::optional<AgentId> occupant;
};
using Conditions = DynamicArray<Condition>;
bool impassable(const Condition& c);
struct PassageState {
    // Знак задаёт направление, модуль — число участников с учётом входных резервов.
    int flow{}, drainUntil{};
};
struct WorldState {
    Conditions cells;
    DynamicArray<PassageState> passages;
    DynamicArray<VertexId> affected;
    DynamicArray<bool> darkFloors;

    [[nodiscard]] Status initialize(const Building& b);
    [[nodiscard]] Status touch(VertexId v);
    bool alarm{}, helicopter{};
    int alarmAt{}, passengers{};
};
