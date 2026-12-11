#pragma once
#include <cstdint>
#include "graphs/core/Result.hpp"

class GraphRandom {
    uint32_t state;

public:
    explicit GraphRandom(uint32_t seed);

    uint32_t Next() noexcept;

private:
    uint32_t Bounded(uint32_t bound);

public:
    Result<int> Index(int bound);
};
