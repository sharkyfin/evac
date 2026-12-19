#pragma once
#include "core/movement.hpp"
#include "core/navigation.hpp"
#include "core/scenario.hpp"

// Один прогон сценария со своими часами, людьми и событиями. Такт длится 0,1 с
// модельного времени независимо от частоты кадров и скорости воспроизведения.
class Simulation {
    Building building;
    Config config;
    WorldState world;
    DynamicArray<Agent> people;
    EventSchedule events;
    DynamicArray<Intent> intents;
    int clock{}, evacuated{};
    Counters stats;
    SearchWorkspace search;
    DynamicArray<CellTelemetry> telemetry;
    int telemetryStart{-1};
    Status runStatus;
    void evacuate(Agent&);
    Status raiseAlarm();
    Status departHelicopter();
    Status applyEvent(Event);
    void serviceExit(Agent&);
    Status observeBeforeStep(Agent&);
    Status collectIntent(Agent&);
    void updateRestingState(Agent&);
    void recordWaitingTime();
    Status prepare(const Scenario&);
    Status spawnPopulation(const Scenario&);
    Status tickOnce();
    Simulation(const Building& b, Config c);

public:
    // Здание можно разделять между прогонами. Для каждого заново создаём память агентов и очередь событий.
    [[nodiscard]] static Result<Simulation> create(const Scenario&);
    [[nodiscard]] static Result<Simulation> create(const Building&, Config);
    // Выполняет один такт. После ошибки сохраняет её и больше не меняет состояние прогона.
    [[nodiscard]] Status step();
    // Учёт по клеткам начинается с момента включения, прошлые посещения не восстанавливаются.
    [[nodiscard]] Status enableTelemetry();
    // Переключает инспектор на одного агента. Значение −1 отключает сбор его следа.
    [[nodiscard]] Status watchAgent(int id);
    const DynamicArray<CellTelemetry>& cellTelemetry() const;
    const AgentTrace& agentTrace() const;
    int telemetrySince() const;
    // Добавляет событие в этот прогон. Отказ из-за неверных параметров не останавливает симуляцию.
    [[nodiscard]] Status schedule(Event);
    [[nodiscard]] const Status& status() const;
    bool finished() const;
    int tick() const;
    int rescued() const;
    const DynamicArray<Event>& script() const;
    int pendingIndex() const;
    const DynamicArray<Agent>& agents() const;
    const WorldState& state() const;
    const Counters& counters() const;
    const Building& layout() const;
    const Config& settings() const;
};
