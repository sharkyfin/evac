#pragma once
#include "core/simulation.hpp"

struct Metrics {
    int evacuated{}, active{}, last{};
    int64_t totalWait{}, revisits{};
    int64_t scanTicks{}, exploreTicks{}, cycles{}, stalls{}, discoveries{}, sightChecks{}, memoryPages{};
    double mean{}, distance{};
};
[[nodiscard]] Metrics measure(const Simulation&);
