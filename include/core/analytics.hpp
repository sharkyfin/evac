#pragma once
#include "core/simulation.hpp"

struct Metrics {
    int evacuated{}, waiting{}, moving{}, stranded{}, active{}, employees{}, visitors{}, last{};
    int64_t totalWait{}, revisits{};
    int64_t scanTicks{}, exploreTicks{}, cycles{}, stalls{}, discoveries{}, sightChecks{}, memoryPages{};
    int evacuatedByRole[3]{};
    double mean{}, distance{};
};
[[nodiscard]] Metrics measure(const Simulation&);
