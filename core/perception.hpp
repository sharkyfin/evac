#pragma once
#include "agent.hpp"
#include "world_state.hpp"

namespace evac {
bool visible(const Building&, const Conditions&, Point from, Point to, int heading, int radius, int fov);
[[nodiscard]] Status initializeKnowledge(const Building&, Agent&, uint32_t seed = 0);
[[nodiscard]] Status observe(const Building&, const Conditions&, const DynamicArray<Agent>&, Agent&, int tick,
                             const Config&, bool dark = false);
}
