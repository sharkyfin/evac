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
struct Incident {
    EventType start, recovery;
    const char *label, *reverse;
    bool timed{true};
    bool (*accepts)(const Cell&){};
    const char* rejection{};
};
// Порядок задаёт выбор по seed. Первым всегда возникает пожар.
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
struct Event {
    int tick{};
    EventType type{};
    VertexId target;
    uint8_t waves{3};
    uint8_t strength{2};
    int duration{120};
    bool derived{};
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
    [[nodiscard]] Result<EventSchedule> fork() const;
    [[nodiscard]] std::optional<Event> takeDue(int clock);
    const DynamicArray<Event>& entries() const;
};

[[nodiscard]] Status applyHazard(const Building&, WorldState&, EventSchedule&, Event);
