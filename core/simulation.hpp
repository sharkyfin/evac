#pragma once
#include "movement.hpp"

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
};
class Simulation {
    const Building& building;
    Config config;
    Strategy strategy;
    WorldState world;
    DynamicArray<Agent> people;
    DynamicArray<Event> events;
    DynamicArray<Intent> intents;
    DynamicArray<int> claimCount;
    int clock{}, eventCursor{}, evacuated{};
    Counters stats;
    void evacuate(Agent&);
    void apply(Event);
    Status prepare();
    Simulation(const Building& b, Config c, Strategy s) : building(b), config(c), strategy(s) {}

public:
    // Топология принадлежит вызывающей сессии и живёт дольше обоих прогонов.
    static Result<Simulation> create(const Building&, Config, Strategy);
    [[nodiscard]] Status step();
    // Для парного ввода резервируем место в обоих прогонах до фиксации события.
    [[nodiscard]] Status prepareEvent(Event);
    [[nodiscard]] Status schedule(Event);
    bool finished() const { return clock >= config.limit || evacuated == people.GetSize(); }
    int tick() const { return clock; }
    int rescued() const { return evacuated; }
    const auto& script() const { return events; }
    const auto& agents() const { return people; }
    const auto& state() const { return world; }
    const auto& counters() const { return stats; }
    const auto& layout() const { return building; }
    const auto& settings() const { return config; }
    Strategy policy() const { return strategy; }
};
} // namespace evac
