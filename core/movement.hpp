#pragma once
#include "agent.hpp"
#include "diagnostics.hpp"
#include "world_state.hpp"
namespace evac {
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
    CellTelemetry* telemetry{};
    [[nodiscard]] Status advanceTransit(Agent&);
    [[nodiscard]] Status resolveIntents(DynamicArray<Intent>& intents);

private:
    Status cancelTransit(Agent&, VertexId target);
    Status completeTransit(Agent&, VertexId target);
    void startTransit(Agent&, VertexId target, bool pushed = false);
    Status validateIntent(const Intent&) const;
    Status resolveIntent(const Intent&);
    bool reserveStairEntry(VertexId from, VertexId target);
    Result<std::optional<VertexId>> findSideStep(VertexId from) const;
    Status yieldOnStairs(Agent&, VertexId target);
    Status handleOccupiedCell(Agent&, VertexId target, Agent& occupant);
};
} // namespace evac
