#pragma once
#include "simulation.hpp"
#include <string>
#include <iosfwd>

namespace evac {
struct Metrics {
    int evacuated{}, waiting{}, moving{}, stranded{}, active{}, employees{}, visitors{}, last{}, totalWait{};
    double mean{}, distance{};
};
struct RunResult {
    Metrics metrics;
    std::string csv;
    double cpuMs{};
};
// Время CPU охватывает только такты. При передаче потока выгружает исходные профили и время выхода.
Result<RunResult> runExperiment(const Building&, Config, Strategy, std::ostream* roster = nullptr,
                                const DynamicArray<Event>* manual = nullptr);
Metrics measure(const Simulation& s);
std::string csvHeader();
std::string csvRow(const Simulation&, double cpuMs);
} // namespace evac
