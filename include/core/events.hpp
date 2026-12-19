#pragma once
#include "core/world_state.hpp"

enum class EventType {
    Alarm,
    Block,
    Unblock,
    CloseExit,
    OpenExit,
    Ignite,
    Spread,
    Smoke,
    Arrival,
    Departure,
    DarkenFloor,
    LightFloor,
    CloseStairs,
    OpenStairs,
    AddObstacle,
    RemoveObstacle,
    RestrictZone,
    ReopenZone,
    DisableExitBoard,
    EnableExitBoard,
    ClearSmoke,
    Extinguish,
    SmokeWave,
    FadeSmoke,
    ReleaseZone
};

// Правило для одного вида происшествия. По нему сценарий выбирает подходящую клетку,
// а при ручном запуске та же проверка объясняет, почему выбранная точка не подходит.
struct Incident {
    EventType start, recovery;
    const char *label, *reverse;
    bool timed{true}; // нужно ли при генерации сразу запланировать обратное событие
    bool (*accepts)(const Cell&){};
    const char* rejection{};
};

// При одном и том же начальном числе порядок записей определяет сценарий.
// Первая запись отведена под пожар, следующие происшествия выбираются из остальных.
inline constexpr Incident incidents[]{
    {EventType::Ignite, EventType::Extinguish, "Возгорание", "Потушить очаг", false},
    {EventType::DarkenFloor, EventType::LightFloor, "Отключить свет на этаже", "Включить свет на этаже"},
    {EventType::Block, EventType::Unblock, "Закрыть дверь", "Открыть дверь", true,
        [](const Cell& c) { return c.tile == Tile::Door; }, "Выберите дверной проём."},
    {EventType::Smoke, EventType::ClearSmoke, "Задымление", "Рассеять дым", false},
    {EventType::RestrictZone, EventType::ReopenZone, "Закрыть зону на время", "Открыть зону", false},
    {EventType::CloseStairs, EventType::OpenStairs, "Перекрыть клетку лестницы", "Открыть клетку лестницы", true,
        [](const Cell& c) { return stair(c.tile); }, "Выберите клетку лестницы."},
    {EventType::AddObstacle, EventType::RemoveObstacle, "Поставить препятствие", "Убрать препятствие"},
    {EventType::DisableExitBoard, EventType::EnableExitBoard, "Выключить табличку «ВЫХОД»", "Включить табличку «ВЫХОД»", true,
        [](const Cell& c) { return c.exitBoard; }, "В этой клетке нет таблички «ВЫХОД»."},
    {EventType::CloseExit, EventType::OpenExit, "Закрыть выход", "Открыть выход", true,
        [](const Cell& c) { return exitTile(c.tile); }, "Выберите клетку выхода."}
};
constexpr bool isGlobalEvent(EventType type) {
    return type == EventType::Alarm || type == EventType::Arrival || type == EventType::Departure;
}

// Одна запись расписания. Время задано в тактах от начала прогона.
// Для тревоги и рейсов вертолёта координаты цели не нужны.
struct Event {
    int tick{};
    EventType type{};
    VertexId target;
    uint8_t waves{3}; // число оставшихся волн дыма, для ограничения доступа это радиус зоны
    uint8_t strength{2}; // плотность дыма от 1 до 3
    int duration{120};
    bool derived{}; // событие возникло при обработке другого события
};
[[nodiscard]] Status validateTarget(EventType type, const Cell&);

// Прошедшие события сохраняются для отчёта. Вставки не меняют порядок уже
// назначенных событий того же такта, даже если они порождают новые волны.
class EventSchedule {
    DynamicArray<Event> events;
    int cursor{};

public:
    int pendingIndex() const;
    [[nodiscard]] Status add(const Building&, int clock, Event);
    // Копирует расписание с курсором в начале, чтобы каждый прогон мог добавлять свои события.
    [[nodiscard]] Result<EventSchedule> fork() const;
    [[nodiscard]] std::optional<Event> takeDue(int clock);
    const DynamicArray<Event>& entries() const;
};

[[nodiscard]] Status applyHazard(const Building&, WorldState&, EventSchedule&, Event);
