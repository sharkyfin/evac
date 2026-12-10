#pragma once
#include "simulation.hpp"

namespace evac {
struct Metrics {
    int evacuated{}, waiting{}, moving{}, stranded{}, active{}, employees{}, visitors{}, last{};
    int64_t totalWait{}, revisits{};
    double mean{}, distance{};
};
[[nodiscard]] Metrics measure(const Simulation&);
} // namespace evac
