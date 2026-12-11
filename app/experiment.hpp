#pragma once
#include "analytics.hpp"
#include <string>
#include <string_view>
#include <iosfwd>

namespace evac {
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

inline const char* strategyName(Strategy strategy) {
    for (const auto& option : strategies)
        if (option.id == strategy) return option.name;
    return "Unknown";
}

inline Result<Strategy> parseStrategy(std::string_view key) {
    for (const auto& option : strategies)
        if (key == option.key) return option.id;
    return Fail(ErrorCode::InvalidArgument, "Выберите один алгоритм — cognitive, frontier или reactive.");
}

// У исследовательских утилит сначала идут позиционные параметры.
inline Result<Strategy> readStudyStrategy(int& argc, char** argv) {
    if (argc < 3 || std::string_view(argv[argc - 2]) != "--strategy") return Config{}.strategy;
    argc -= 2;
    return parseStrategy(argv[argc + 1]);
}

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
