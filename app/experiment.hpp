#pragma once
#include "analytics.hpp"
#include <string>
#include <iosfwd>

namespace evac {
inline constexpr const char* navigationModel = "Cognitive";

struct RunResult {
    Metrics metrics;
    std::string csv;
    double cpuMs{};
};
[[nodiscard]] Status advanceTimed(Simulation&, int ticks, double& cpuMs);
// Время CPU охватывает только такты. При передаче потока выгружает исходные профили и время выхода.
[[nodiscard]] Result<RunResult> runExperiment(const Scenario&, std::ostream* roster = nullptr);
std::string csvHeader();
std::string rosterHeader();
std::string csvRow(const Simulation&, double cpuMs);
} // namespace evac
