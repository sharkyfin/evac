#pragma once
#include "core/navigation.hpp"

struct Penalties {
    int risk{}, queue{}, stale{};
    int sum() const { return risk + queue + stale; }
};
Penalties perceivedPenalty(const Memory&, int tick, int waiting);
[[nodiscard]] Status planCognitive(Agent&, int tick, Counters&, SearchWorkspace&);
