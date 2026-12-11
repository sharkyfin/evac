#pragma once
#include "core/simulation.hpp"

// Контрольный BFS выполняется только при выгрузке, когда симуляция уже завершена.
// Непроходимые вершины помечены заранее, текущую занятость людьми не учитываем.
Result<DynamicArray<int>> physicalExitDistances(const Simulation& sim);
