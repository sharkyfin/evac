#pragma once
#include "world_state.hpp"

namespace evac {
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
    Departure
};
struct Event {
    int tick{};
    EventType type{};
    VertexId target;
    uint8_t waves{1}; // Используется распространением огня.
};
[[nodiscard]] Status validateTarget(EventType type, Tile tile);

// Прошедшие события сохраняются для отчёта. Вставки не меняют порядок уже
// назначенных событий того же такта, даже если они порождают новые волны.
class EventSchedule {
    DynamicArray<Event> events;
    int cursor{};

public:
    [[nodiscard]] Status prepare(const Building&, int clock, Event);
    [[nodiscard]] Status add(const Building&, int clock, Event);
    [[nodiscard]] Result<EventSchedule> fork() const;
    [[nodiscard]] std::optional<Event> takeDue(int clock);
    const auto& entries() const { return events; }
};

[[nodiscard]] Status applyHazard(const Building&, WorldState&, EventSchedule&, Event);
} // namespace evac
