#pragma once
#include "core/agent.hpp"
#include "core/diagnostics.hpp"
#include "core/world_state.hpp"

// Заявка на один шаг в соседнюю клетку. Несколько агентов могут запросить одно место,
// поэтому наличие заявки ещё не означает, что движение началось.
struct Intent {
    AgentId agent{};
    VertexId target;
    uint32_t priority{}; // старшие биты учитывают ожидание и эгоизм, младшие разрешают ничью
};

// На один такт получаем доступ к общей занятости и всем агентам. Сначала завершаем
// начатые шаги, затем разбираем новые заявки с учётом уже занятых мест.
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
    Status recordArrival(Agent&, Tile source, Tile destination);
    void startTransit(Agent&, VertexId target, bool pushed = false);
    Status validateIntent(const Intent&) const;
    Status resolveIntent(const Intent&);
    bool reserveStairEntry(VertexId from, VertexId target);
    // Пустой результат без ошибки означает, что уступить сейчас некуда и придётся ждать.
    Result<std::optional<VertexId>> findSideStep(const Agent&) const;
    bool queueStalled(const Agent& first) const;
    Status yieldPassage(Agent&, VertexId target, bool stalled = false);
    Status handleOccupiedCell(Agent&, VertexId target, Agent& occupant);
};
