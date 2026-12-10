#pragma once
#include "analytics.hpp"
#include <string>
#include <iosfwd>

namespace evac {
struct RunResult {
    Metrics metrics;
    std::string csv;
    double cpuMs{};
};
// Время CPU охватывает только такты. При передаче потока выгружает исходные профили и время выхода.
[[nodiscard]] Result<RunResult> runExperiment(const Scenario&, Strategy, std::ostream* roster = nullptr);
std::string csvHeader();
std::string csvRow(const Simulation&, double cpuMs);
} // namespace evac
