#pragma once
#include "agent.hpp"
namespace evac {
struct WorldState {
    Conditions cells;
    bool alarm{}, helicopter{};
    int alarmAt{}, passengers{};
};
struct Intent {
    AgentId agent{};
    VertexId target;
    uint32_t priority{};
};

// Контекст одного такта. Владелец данных — Simulation. Только здесь переход
// занимает целевую клетку и освобождает исходную после полного времени пути.
struct Movement {
    const Building& building;
    const Config& config;
    WorldState& world;
    DynamicArray<Agent>& people;
    Counters& stats;
    int clock;
    void advance(Agent&);
    Status resolve(DynamicArray<Intent>& intents);

private:
    void start(Agent&, VertexId, bool push);
};
} // namespace evac
