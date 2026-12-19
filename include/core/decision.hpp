#pragma once
#include "core/navigation.hpp"

// Надбавки к стоимости входа в клетку по тому, что помнит агент. Дым, очередь
// и давность наблюдений влияют на выбор пути, но не меняют физическую длину шага.
struct Penalties {
    int risk{}, queue{}, stale{};
    int sum() const { return risk + queue + stale; }
};
Penalties perceivedPenalty(const Memory&, int tick, int waiting);

// Сверяет результат прошлого действия с целью. Если путь по-прежнему годится,
// агент продолжит его без нового поиска.
[[nodiscard]] Status planCognitive(Agent&, int tick, Counters&, SearchWorkspace&);
