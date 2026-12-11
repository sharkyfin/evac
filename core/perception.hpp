#pragma once
#include "agent.hpp"
#include "world_state.hpp"

namespace evac {
int sightRange(int radius, int smoke, bool dark);
bool visible(const Building&, const Conditions&, Point from, Point to, int heading, int radius, int fov);
[[nodiscard]] Status initializeKnowledge(const Building&, Agent&);
[[nodiscard]] Status observe(const Building&, const Conditions&, Agent&, int tick,
                             const Config&, bool dark = false);
}
