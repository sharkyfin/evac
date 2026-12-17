#pragma once
#include "core/analytics.hpp"
#include <string>
#include <string_view>
#include <iosfwd>
#include <climits>

// Имена совпадают с флагами CLI и полями формы в браузере.
inline void eachParameter(Config& c, auto visit) {
    visit("seed", c.seed, 0, INT_MAX, "Seed");
    visit("people", c.people, 1, INT_MAX, "Люди");
    visit("selfish", c.selfish, 0, 100, "Доля эгоистов, %");
    visit("ticks", c.limit, 1, 36000, "Лимит, такты по 0,1 с");
    visit("capacity", c.capacity, 1, INT_MAX, "Мест в вертолёте");
    visit("speed-percent", c.speedPercent, 50, 150, "Темп ходьбы, %");
    visit("vision", c.vision, 1, maximumVision, "Базовая дальность, м");
    visit("fov", c.fov, 45, 360, "Базовый угол, °");
    visit("incident-probability", c.incidents.probability, 0, 100, "Шанс следующих событий, % (0 отключает автособытия)");
    visit("incident-interval", c.incidents.interval, 40, 36000, "Интервал, такты");
    visit("incident-intensity", c.incidents.intensity, 1, 3, "Интенсивность дыма");
    visit("incident-scale", c.incidents.scale, 1, 5, "Масштаб происшествий");
}

[[nodiscard]] Result<SharedPtr<Profiles>> readProfiles(std::istream&);

inline constexpr Event eventDefaults{};

struct StrategyOption {
    Strategy id;
    const char* key;
    const char *name, *label;
};
inline constexpr StrategyOption strategies[]{
    {Strategy::Cognitive, "cognitive", "Cognitive", "Cognitive"},
    {Strategy::Reactive, "reactive", "Reactive", "Reactive Greedy"},
};

const char* strategyName(Strategy strategy);

Result<Strategy> parseStrategy(std::string_view key);

// У исследовательских утилит после позиционных параметров допускается --strategy.
int runStudy(int argc, char** argv, int (*command)(int, char**, Strategy), int usageError = 1);
int reportResult(Status result);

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
