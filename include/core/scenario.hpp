#pragma once
#include "core/agent.hpp"
#include "core/events.hpp"
#include "libs/algorithms/Traversal.hpp"

// Старт одного человека. Здесь достаточно места, направления и личных свойств.
// Его наблюдения и решения появятся уже в конкретном прогоне.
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
    DynamicArray<Predecessor> arrivalRoutes; // от каждой вершины один шаг назад к ближайшему входу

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
    // Восстанавливает знакомый отрезок пути от текущей точки назад. Сам выход
    // знаком агенту только в том случае, если воспоминаний хватило до входа.
    [[nodiscard]] Status recallArrival(Agent&) const;
    const EventSchedule& schedule() const;
};
