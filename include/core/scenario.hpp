#pragma once
#include "core/agent.hpp"
#include "core/events.hpp"
#include "graphs/algorithms/Traversal.hpp"

struct Spawn {
    VertexId at;
    int heading{};
    Traits traits;
};

// Сценарий фиксирует все случайные входы до запуска симуляции.
// Каждый прогон получает свою память наблюдений и независимые часы.
class Scenario {
    Building building;
    Config config;
    DynamicArray<Spawn> roster;
    EventSchedule script;
    DynamicArray<Predecessor> arrivalRoutes;

    Scenario(const Building& b, Config c);
    static Result<Scenario> assemble(const Building&, Config, const DynamicArray<Event>&);
    Status prepareArrivals();
    Status generatePopulation(DynamicArray<VertexId>&);
    Status generateEvents(const DynamicArray<VertexId>& places);

public:
    [[nodiscard]] static Result<Scenario> create(Config, const DynamicArray<Event>& manual = {});
    [[nodiscard]] static Result<Scenario> create(const Building&, Config,
                                                  const DynamicArray<Event>& manual = {});
    const Building& layout() const;
    const Config& settings() const;
    const DynamicArray<Spawn>& population() const;
    [[nodiscard]] Status recallArrival(Agent&) const;
    const EventSchedule& schedule() const;
};
