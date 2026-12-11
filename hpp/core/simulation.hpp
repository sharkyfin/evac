#pragma once
#include "core/movement.hpp"
#include "core/navigation.hpp"
#include "core/scenario.hpp"

class Simulation {
    Building building;
    Config config;
    WorldState world;
    DynamicArray<Agent> people;
    EventSchedule events;
    DynamicArray<Intent> intents;
    DynamicArray<int> claimCount;
    int clock{}, evacuated{};
    Counters stats;
    SearchWorkspace search;
    DynamicArray<CellTelemetry> telemetry;
    AgentTrace observedAgent;
    int telemetryStart{-1};
    std::optional<Error> fault;
    void evacuate(Agent&);
    Status raiseAlarm();
    void arriveHelicopter();
    Status departHelicopter();
    Status applyEvent(Event);
    Status applyEvents();
    void serviceExits();
    void serviceExit(Agent&);
    Status collectIntents();
    Status observeBeforeStep(Agent&);
    Status collectIntent(Agent&);
    void updateRestingState(Agent&);
    void recordClaims();
    void recordWaitingTime();
    Status prepare(const Scenario&);
    Status spawnPopulation(const Scenario&);
    Status tickOnce();
    Simulation(const Building& b, Config c);

public:
    // Прогон владеет дескриптором общей неизменяемой топологии.
    [[nodiscard]] static Result<Simulation> create(const Scenario&);
    [[nodiscard]] static Result<Simulation> create(const Building&, Config);
    [[nodiscard]] Status step();
    [[nodiscard]] Status enableTelemetry();
    [[nodiscard]] Status watchAgent(int id);
    const DynamicArray<CellTelemetry>& cellTelemetry() const;
    const AgentTrace& agentTrace() const;
    int telemetrySince() const;
    [[nodiscard]] Status schedule(Event);
    bool finished() const;
    int tick() const;
    int rescued() const;
    const DynamicArray<Event>& script() const;
    const DynamicArray<Agent>& agents() const;
    const WorldState& state() const;
    const Counters& counters() const;
    const Building& layout() const;
    const Config& settings() const;
};
