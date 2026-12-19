#pragma once
#include "core/agent.hpp"
#include "core/world_state.hpp"

int sightRange(int radius, int smoke, bool dark);

// Проверяет прямую видимость на одном этаже. Направление задаётся одной из четырёх
// сторон сетки, радиус измеряется в метрах, полный угол обзора в градусах.
bool visible(const Building&, const Conditions&, Point from, Point to, int heading, int radius, int fov);
[[nodiscard]] Status initializeKnowledge(const Building&, Agent&);

// Обновляет личную карту из текущей точки. Положение таблички, её текст и путь
// к ней агент может узнать в три разных момента.
[[nodiscard]] Status observe(const Building&, const Conditions&, Agent&, int tick,
                             const Config&, bool dark = false);
