#pragma once
#include "core/simulation.hpp"

// Сводка на текущий такт. Суммарный путь в метрах и ожидание в человеко-тактах
// учитывают всех. Для вышедших считаем среднее в секундах и самое позднее время
// выхода в тактах, оба значения отсчитываем от тревоги.
struct Metrics {
    int evacuated{}, active{}, last{};
    int64_t totalWait{}, revisits{};
    int64_t scanTicks{}, cycles{}, discoveries{}, sightChecks{}, memoryPages{};
    double mean{}, distance{};
};
[[nodiscard]] Metrics measure(const Simulation&);
