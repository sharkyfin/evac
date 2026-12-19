#pragma once
#include "core/world.hpp"

// Размеры задаются в клетках. Ноль по любой из осей оставляет обычный размер
// для выбранного типа здания. Число этажей задаёт сам тип.
struct GenerationConfig {
    Map map{Map::Evolution};
    uint32_t seed{42};
    int width{}, height{};
};
[[nodiscard]] Result<Building> generate(Map map, uint32_t seed);

// Возвращает уже проверенное здание. Для одного набора параметров последовательность
// попыток построить связную планировку воспроизводится.
[[nodiscard]] Result<Building> generate(GenerationConfig);
