#pragma once
#include "analytics.hpp"
#include <string>
#include <iosfwd>

namespace evac {
enum class StrategySelection { Reactive, Frontier, Both };
inline constexpr Strategy comparedStrategies[]{reactive, frontier};
inline constexpr int strategyCount = sizeof(comparedStrategies) / sizeof(comparedStrategies[0]);
constexpr bool selects(StrategySelection selection, int index) {
    return selection == StrategySelection::Both || int(selection) == index;
}

struct RunResult {
    Metrics metrics;
    std::string csv;
    double cpuMs{};
};
[[nodiscard]] Status advanceTimed(Simulation&, int ticks, double& cpuMs);
// Время CPU охватывает только такты. При передаче потока выгружает исходные профили и время выхода.
[[nodiscard]] Result<RunResult> runExperiment(const Scenario&, Strategy, std::ostream* roster = nullptr);
std::string csvHeader();
std::string rosterHeader();
std::string csvRow(const Simulation&, double cpuMs);
} // namespace evac
