#pragma once
#include "agent.hpp"
#include "events.hpp"
#include "algorithms/Traversal.hpp"

namespace evac {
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

    Scenario(const Building& b, Config c) : building(b), config(c) {}
    static Result<Scenario> assemble(const Building&, Config, const DynamicArray<Event>&);
    Status prepareArrivals();
    Status generatePopulation(DynamicArray<VertexId>&);
    Status generateEvents(const DynamicArray<VertexId>& places);

public:
    [[nodiscard]] static Result<Scenario> create(Config, const DynamicArray<Event>& manual = {});
    [[nodiscard]] static Result<Scenario> create(const Building&, Config,
                                                  const DynamicArray<Event>& manual = {});
    const Building& layout() const { return building; }
    const Config& settings() const { return config; }
    const auto& population() const { return roster; }
    [[nodiscard]] Status recallArrival(Agent&) const;
    const auto& schedule() const { return script; }
};
} // namespace evac
