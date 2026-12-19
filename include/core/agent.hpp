#pragma once
#include "core/cognition.hpp"
#include <optional>

// Например, при заторе состояние сменится на ожидание, причиной будет конфликт
// за клетку, а цель маршрута останется прежней — добраться до выхода.
enum class State { Idle, Sitting, Exploring, Following, Waiting, Stumble, AtPad, Evacuated };
enum class Reason { Routine, ExitRoute, LocalStep, Explore, Scan, Conflict, Push, Boarded, Return, Door, Stairs, Wait, Reaction, WaitForFlight, ScanComplete, Landmark, ApproachExit };

// Конкретные свойства одного человека после выбора профиля. Даже в одной группе
// люди ходят с разной скоростью и замечают указатели с разного расстояния.
struct Traits {
    int profile{}, rememberedSteps{}; // индекс профиля и длина знакомого пути назад к входу в шагах
    bool knowsPlan{true};
    // Скорость в см/с, эгоизм в процентах, номер модели, дальность в метрах и угол обзора в градусах.
    int speed{}, selfishness{}, model{}, radius{}, angle{};
    int recognition{recognitionPercent.mean}; // дальность распознавания в процентах от базовой, бывает выше 100
};
enum class AgentId : int {};

// Пока длится шаг, агент занимает исходную клетку и держит за собой целевую.
// Оставшееся время и полная длительность шага измеряются в тактах по 0,1 с.
struct Transit {
    VertexId target;
    int remaining, duration;
};

// Положение и сроки, от которых зависит следующий шаг. До readyAt агент не выбирает
// новое действие, а blockedTicks растёт при неудачных попытках пройти.
struct MotionState {
    VertexId at, previous{-1}; // две последние достигнутые вершины, начиная с текущей
    // На крыше padArrivalTick задаёт место в очереди, padRetryAfter — когда в неё можно вернуться.
    int heading{}, readyAt{}, blockedTicks{}, padArrivalTick{-1}, padRetryAfter{};
    // У движения четыре направления, у взгляда восемь. При gaze = -1 агент смотрит прямо.
    int gaze{-1}, stairDirection{};
    VertexId stairEntry{-1}; // по площадке входа отличаем смену этажа от отступления
    std::optional<Transit> transit;
    bool canUseExit(const Memory& cell, int tick) const;
};

// Маршрут начинается с исходной вершины и может вести всего лишь к двери или указателю.
// Курсор сдвигается в начале шага. Если агент идёт из А в Б по пути А → Б → В,
// то destination() у агента вернёт Б, а next() у маршрута уже вернёт В.
class NavigationState {
    Path route;
    int nextIndex{};
    Reason plannedReason{Reason::Routine}; // цель маршрута сохраняется даже при временной остановке

public:
    Reason reason{Reason::Routine};
    int nextGoalSearch{}, replannedAt{-1};
    int scans{};
    VertexId recent[4]{}; // кольцевая история завершённых шагов для поиска коротких циклов
    unsigned steps{};
    bool glance{};
    bool recentlyVisited(VertexId v) const;
    const Path& path() const;
    int cursor() const;
    Reason routeReason() const;
    VertexId target() const;
    std::optional<VertexId> next() const;
    void advance();
    void clear();
    void invalidate(int tick);
    [[nodiscard]] Status follow(Path path, Reason why);
    [[nodiscard]] Status followStep(VertexId from, VertexId to, EdgeId edge, Reason why = Reason::LocalStep);
};

// Дистанция накапливается в дециметрах. Время эвакуации хранится как номер такта
// от начала прогона, а значение −1 означает, что агент ещё в здании.
struct AgentMetrics {
    int distance{}, waitTicks{}, revisits{}, evacuationTick{-1};
    int scanTicks{}, cycles{}, goalReached{-1}, conflicts{};
};

// У каждого агента своя картина здания. По ней он выбирает цель, строит путь
// и лишь затем запрашивает очередной шаг у общей системы движения.
struct Agent {
    AgentId id{};
    Traits traits;
    Knowledge knowledge;
    MotionState motion;
    NavigationState navigation;
    AgentMetrics metrics;
    Cognition cognition;
    State state{State::Idle};

    bool moving() const;
    std::optional<VertexId> destination() const;
};

// Суммарная работа за прогон по всем агентам. Время поиска собирается только при профилировании.
struct Counters {
    int64_t conflicts{}, attempts{}, pushes{}, replans{};
    int64_t dijkstra{}, settled{}, bfs{}, expanded{};
    double searchMs{};
};
