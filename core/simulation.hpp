#pragma once
#include "movement.hpp"
#include "navigation.hpp"
#include "scenario.hpp"

namespace evac {
class Simulation {
    Building building;
    Config config;
    Strategy strategy;
    WorldState world;
    DynamicArray<Agent> people;
    EventSchedule events;
    DynamicArray<Intent> intents;
    DynamicArray<int> claimCount;
    int clock{}, evacuated{};
    Counters stats;
    SearchWorkspace search;
    std::optional<Error> fault;
    void evacuate(Agent&);
    Status apply(Event);
    Status applyEvents();
    void serviceExits();
    Status collectIntents();
    void countClaims();
    Status prepare(const Scenario&);
    Status tickOnce();
    Simulation(const Building& b, Config c, Strategy s) : building(b), config(c), strategy(s) {}

public:
    // Прогон владеет дескриптором общей неизменяемой топологии.
    [[nodiscard]] static Result<Simulation> create(const Scenario&, Strategy);
    [[nodiscard]] static Result<Simulation> create(const Building&, Config, Strategy);
    [[nodiscard]] Status step();
    // Для парного ввода резервируем место в обоих прогонах до фиксации события.
    [[nodiscard]] Status prepareEvent(Event);
    [[nodiscard]] Status schedule(Event);
    bool finished() const { return clock >= config.limit || evacuated == people.GetSize(); }
    int tick() const { return clock; }
    int rescued() const { return evacuated; }
    const auto& script() const { return events.entries(); }
    const auto& agents() const { return people; }
    const auto& state() const { return world; }
    const auto& counters() const { return stats; }
    const auto& layout() const { return building; }
    const auto& settings() const { return config; }
    Strategy policy() const { return strategy; }
};
} // namespace evac
