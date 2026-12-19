#pragma once
#include "core/knowledge.hpp"

// Коды целей попадают в CSV. Значения 2 и 9 оставлены свободными для совместимости со старыми записями.
enum class Goal { None, Exit, Retreat = 3, Sign, Door, Stair, Return, Explore, Scan = 10, Wait };
enum class Outcome { None, Reached, Exhausted, Blocked, Stale, Superseded, Returned, Displaced };

// Код 8 больше не используем, чтобы старые журналы не меняли смысл.
enum class Cause { Start, Arrival, Evidence, Obstruction, Risk, Queue, Loop, Timeout, Push = 9, Shortcut };

// В одной точке можно проверить разные варианты. Например, на площадке можно
// осмотреть коридор или пойти по лестнице. У каждого варианта свой ключ.
struct Sector {
    VertexId at{-1};
    // Ноль означает цель без направления. Значения 1–15 кодируют неосмотренные стороны
    // четырьмя битами. С 16 начинаются отдельные варианты действий.
    static constexpr int sign = 16, up = 17, down = 18, doorway = 19, arrival = 20;
    int direction{};
    static constexpr Sector stairs(VertexId at, int direction) { return {at, direction > 0 ? up : down}; }
    bool operator==(const Sector&) const = default;
};

// Что дала проверка одного направления и когда её стоит повторить. Изменения
// в самой точке могут открыть направление раньше срока, даже если оно считалось исчерпанным.
struct Branch {
    Sector key;
    int gained{}, attempts{}, retry{}, revision{};
    uint8_t sight{};
    bool dark{};
    static constexpr int exhausted = Memory::never;
    bool available(int tick, int localRevision) const;
};

// Запоминаем только выбранные направления. Размер таблицы зависит от числа разных
// секторов, которые агент пытался проверить.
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

// Выгоду от новых сведений и цену пути сравниваем в одной шкале, где единица равна такту.
// Итоговый балл служит для выбора цели и не предсказывает время прибытия.
struct Utility {
    int evidence{}, gain{}, floor{}, novelty{}, travel{}, risk{}, queue{}, stale{}, failure{}, change{};
    int score() const;
};

// Вариант для текущего поиска. В одной вершине могут конкурировать несколько целей.
struct Candidate {
    Goal kind{};
    Sector key;
    Utility value;
    int age{-1}; // такты с последнего наблюдения, −1 если клетку ещё не видели
};

// Цель живёт дольше маршрута. При обходе затора сохраняем время выбора цели (since)
// и такт последнего продвижения к ней (progress), иначе застревание останется незаметным.
struct Intention {
    Goal kind{};
    Sector key;
    int score{}, since{}, progress{}, startRevision{};
};

// Учитываем направление шага и то, что агент уже знал в этот момент.
struct Footprint {
    VertexId from, to;
    int revision;
};

// Память о принятых решениях. История шагов помогает заметить цикл, а история
// попыток подсказывает, какой другой ход стоит проверить на знакомой развилке.
struct Cognition {
    static constexpr int choiceLimit = 4, historyLimit = 64;
    BranchMemory branches;
    Intention intent;
    Outcome outcome{};
    Cause cause{};
    DynamicArray<Footprint> history;
    unsigned steps{};
    int count{}, lastSearch{-1}, widening{}, loops{};
    bool loop{}, enteredStair{};
    [[nodiscard]] Status arrive(const Knowledge&, VertexId from, VertexId at, unsigned moved,
                                int tick, bool displaced);
    uint8_t forkBonus(VertexId v) const;
    void finish(Outcome, const Knowledge&, int tick);
};
