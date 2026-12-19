#pragma once
#include "core/world.hpp"

struct GenerationConfig {
    Map map{Map::Evolution};
    uint32_t seed{42};
    int width{}, height{};
};
[[nodiscard]] Result<Building> generate(Map map, uint32_t seed);
[[nodiscard]] Result<Building> generate(GenerationConfig);
