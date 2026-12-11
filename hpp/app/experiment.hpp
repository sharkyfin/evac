#pragma once
#include "core/analytics.hpp"
#include <string>
#include <string_view>
#include <iosfwd>

struct StrategyOption {
    Strategy id;
    const char* key;
    const char* name;
};
inline constexpr StrategyOption strategies[]{
    {Strategy::Cognitive, "cognitive", "Cognitive"},
    {Strategy::Frontier, "frontier", "Frontier"},
    {Strategy::Reactive, "reactive", "Reactive"},
};

const char* strategyName(Strategy strategy);

Result<Strategy> parseStrategy(std::string_view key);

// У исследовательских утилит сначала идут позиционные параметры.
Result<Strategy> readStudyStrategy(int& argc, char** argv);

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
