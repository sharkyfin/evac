#pragma once
#include <cstdint>
#include "core/Result.hpp"

class GraphRandom {
    uint32_t state;

public:
    explicit GraphRandom(uint32_t seed) : state(seed) {}

    uint32_t Next() noexcept {
        // Одинаковая последовательность для одного seed в нативной сборке и WASM.
        state = state * 1664525U + 1013904223U;
        return state;
    }

private:
    uint32_t Bounded(uint32_t bound) {
        const uint32_t threshold = static_cast<uint32_t>(-bound) % bound;
        uint32_t value;
        do {
            value = Next();
        } while (value < threshold);
        return value % bound;
    }

public:
    Result<int> Index(int bound) {
        if (bound <= 0)
            return Fail(ErrorCode::InvalidArgument, "Размер должен быть неотрицательным.");
        return static_cast<int>(Bounded(static_cast<uint32_t>(bound)));
    }
};
