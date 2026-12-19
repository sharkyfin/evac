#pragma once
#include "core/world.hpp"
#include <optional>

enum class AgentId : int;

// Фактическое состояние одной вершины. Занятость проверяется отдельно от опасности,
// потому что свободного места можно дождаться, а через огонь шагнуть нельзя.
struct Condition {
    uint8_t smoke : 2 = 0;
    bool fire : 1 = false, closed : 1 = false, obstacle : 1 = false, exitBoardOff : 1 = false, listed : 1 = false;
    int restrictedUntil{}, smokeUntil{}; // такты окончания ограничения доступа и рассеивания дыма
    std::optional<AgentId> occupant; // кто стоит в клетке или уже начал шаг в неё
};
using Conditions = DynamicArray<Condition>;
bool impassable(const Condition& c);

// Оба входа на лестницу сверяются с одним счётчиком, чтобы группы не пошли навстречу друг другу.
struct PassageState {
    // Знак потока задаёт направление (+ вверх, − вниз), модуль — число людей с учётом входных резервов.
    // До drainUntil приостанавливаем новые входы. Пустой марш открывается сразу в обе стороны.
    int flow{}, drainUntil{};
};

// То, что меняется в одном прогоне. Состояние клеток индексируется по вершинам графа,
// а освещение по этажам. У двух прогонов с одинаковой планировкой эти данные независимы.
struct WorldState {
    Conditions cells;
    DynamicArray<PassageState> passages;
    DynamicArray<VertexId> affected; // все клетки, затронутые событиями с начала прогона, без повторов
    DynamicArray<bool> darkFloors;

    [[nodiscard]] Status initialize(const Building& b);
    [[nodiscard]] Status touch(VertexId v);
    bool alarm{}, helicopter{};
    int alarmAt{}, passengers{};
};
