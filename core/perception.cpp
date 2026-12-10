#include "perception.hpp"
#include <algorithm>
#include <cmath>

namespace evac {
namespace {
struct Vision {
    int heading, radius;
    double cone;
};
bool clearSightLine(const Building& building, const Conditions& world, Point from, Point to) {
    const int deltaX = to.x - from.x, deltaY = to.y - from.y;
    const int width = std::abs(deltaX), height = std::abs(deltaY);
    const int stride = building.width();
    const auto* floor = &building.cells()[building.index({0, 0, from.floor})];
    auto opaque = [&](int x, int y) {
        const auto& cell = floor[y * stride + x];
        if (solid(cell.tile)) return cell.tile != Tile::Helipad;
        const auto& condition = world[cell.vertex.Index()];
        return condition.closed || condition.obstacle || condition.smoke >= 3;
    };
    int stepX = (deltaX > 0) - (deltaX < 0), stepY = (deltaY > 0) - (deltaY < 0), stepsX = 0, stepsY = 0;
    while (stepsX < width || stepsY < height) {
        int cross = (1 + 2 * stepsX) * height - (1 + 2 * stepsY) * width;
        // На точном углу луч касается обеих боковых клеток. Даже одна стена заслоняет цель.
        if (cross == 0 && (opaque(from.x + stepX, from.y) || opaque(from.x, from.y + stepY)))
            return false;
        if (cross <= 0) {
            from.x += stepX;
            ++stepsX;
        }
        if (cross >= 0) {
            from.y += stepY;
            ++stepsY;
        }
        if (from.x == to.x && from.y == to.y)
            return true; // Саму поверхность препятствия видно.
        if (opaque(from.x, from.y))
            return false;
    }
    return true;
}

// Для кандидатов с одного этажа. Границы окна проверяются до обхода.
bool visibleOnFloor(const Building& building, const Conditions& world, Point from, Point to, const Vision& vision) {
    const int x = to.x - from.x, y = to.y - from.y;
    if (std::abs(x) > 2 * vision.radius || std::abs(y) > 2 * vision.radius) return false;
    const int squared = x * x + y * y;
    if (squared == 0) return true;
    if (squared * 36 > vision.radius * vision.radius * 100) return false;
    const int projection = x * dx[vision.heading] + y * dy[vision.heading];
    if (vision.cone >= 0. && projection < 0) return false;
    if (projection + 1e-8 < std::sqrt(squared) * vision.cone) return false;
    if (std::abs(building.climb(from, to)) > 2) return false;
    return clearSightLine(building, world, from, to);
}
} // namespace

bool visible(const Building& b, const Conditions& world, Point a, Point z, int heading, int radius, int fov) {
    if (world.GetSize() != b.graph().VertexCount()) return false;
    if (heading < 0 || heading > 3 || radius < 0 || radius > 12 || fov < 0 || fov > 360) return false;
    if (a.floor != z.floor || !b.inside(a) || !b.inside(z)) return false;
    return visibleOnFloor(b, world, a, z, {heading, radius, std::cos(fov * .00872664626)});
}
Status initializeKnowledge(const Building& b, Agent& a) {
    auto& knowledge = a.knowledge;
    if (auto initialized = knowledge.initialize(b, a.traits.familiarity == Familiarity::Employee); !initialized)
        return initialized;
    if (auto learned = knowledge.learnCell(a.motion.at); !learned) return learned;
    return knowledge.visit(a.motion.at, 0);
}
namespace {
bool recognizesExit(const Cell& tile, const Condition& condition, bool dark) {
    return !dark && condition.smoke < 2 &&
           ((tile.exitBoard && !condition.exitBoardOff) || tile.tile == Tile::Pad);
}

void countVisibleMotion(const Building& b, const DynamicArray<Agent>& people, AgentId id, Point at,
                        const Condition& cell, int (&directions)[4]) {
    if (!cell.occupant || cell.occupant == id) return;
    const int other = int(*cell.occupant);
    if (other < 0 || other >= people.GetSize()) return;
    const auto& moving = people[other];
    // Занятая бронь следующей клетки не является вторым наблюдаемым человеком.
    if (!moving.moving() || b.cell(at).vertex != moving.motion.at) return;
    const int direction = directionTo(at, b.point(*moving.destination()));
    if (direction >= 0) ++directions[direction];
}

Status recordVisibleCells(const Building& b, const Conditions& world, const DynamicArray<Agent>& people,
                          Agent& agent, Point center, int extent, int tick, bool dark, const auto& withinView) {
    auto& knowledge = agent.knowledge;
    const int xMin = std::max(0, center.x - extent), xMax = center.x + std::min(extent, b.width() - 1 - center.x);
    const int yMin = std::max(0, center.y - extent), yMax = center.y + std::min(extent, b.height() - 1 - center.y);
    int directions[4]{};
    for (int y = yMin; y <= yMax; ++y)
        for (int x = xMin; x <= xMax; ++x) {
            const Point p{x, y, center.floor};
            const auto& tile = b.cell(p);
            if (solid(tile.tile) || !withinView(p)) continue;
            const VertexId vertex = tile.vertex;
            const auto& cell = world[vertex.Index()];
            if (auto seen = knowledge.observeCell(vertex, impassable(cell), tick, cell.smoke,
                                                  cell.occupant && cell.occupant != agent.id); !seen)
                return seen;
            if (recognizesExit(tile, cell, dark))
                if (auto learned = knowledge.recognizeExit(vertex); !learned) return learned;
            if (auto shown = knowledge.visible.Append(vertex); !shown) return shown;
            countVisibleMotion(b, people, agent.id, p, cell, directions);
        }
    for (int i = 0; i < 4; ++i)
        knowledge.crowd[i] = knowledge.crowd[i] / 2 + std::min(4, directions[i]);
    return {};
}

Status observeStairNeighbors(const Building& building, const Conditions& world, Agent& agent, int tick) {
    const VertexId at = agent.motion.at;
    if (!stair(building.tile(at))) return {};
    return building.graph().ForEachOutgoing(at, [&](VertexId neighbor, EdgeId) -> Status {
        if (stair(building.tile(neighbor)))
            return agent.knowledge.learnCell(neighbor, impassable(world[neighbor.Index()]), tick);
        return {};
    });
}

uint8_t inspectedDirections(const Building& b, const Agent& agent, VertexId vertex, int tick, const auto& withinView) {
    constexpr uint8_t allDirections = 15;
    if (vertex == agent.motion.at && b.tile(vertex) == Tile::Flight) return allDirections;
    uint8_t inspected = agent.knowledge.recall(vertex).inspected;
    const Point at = b.point(vertex);
    for (int direction = 0; direction < 4 && inspected != allDirections; ++direction) {
        const auto bit = uint8_t(1u << direction);
        if (inspected & bit) continue;
        const Point neighbor{at.x + dx[direction], at.y + dy[direction], at.floor};
        const bool atThreshold = vertex == agent.motion.at && direction == agent.motion.heading;
        if (!b.inside(neighbor) || (atThreshold && !b.joinsOnFloor(at, neighbor)) ||
            (solid(b.cell(neighbor).tile) ? withinView(neighbor)
                                        : agent.knowledge.observedAt(b.cell(neighbor).vertex) == tick))
            inspected |= bit;
    }
    return inspected;
}

Status learnVisibleEdges(const Building& b, const Conditions& world, Agent& agent, VertexId vertex, int tick) {
    auto& knowledge = agent.knowledge;
    return b.graph().ForEachOutgoing(vertex, [&](VertexId neighbor, EdgeId edge) -> Status {
        // Поручень позволяет обнаружить следующий участок марша рядом с собой.
        if (vertex == agent.motion.at && stair(b.tile(vertex)) && stair(b.tile(neighbor)))
            if (auto result = knowledge.learnCell(neighbor, impassable(world[neighbor.Index()]), tick); !result)
                return result;
        if (knowledge.observedAt(neighbor) == tick) return knowledge.learn(edge);
        return {};
    });
}
} // namespace

Status observe(const Building& b, const Conditions& world, const DynamicArray<Agent>& people, Agent& a,
               int tick, const Config& cfg, bool dark) {
    if (world.GetSize() != b.graph().VertexCount())
        return Fail(ErrorCode::InvalidState, "Размер состояния мира не соответствует зданию.");
    if (!a.motion.at.Fits(world.GetSize()))
        return Fail(ErrorCode::OutOfRange, "Агент находится вне графа.");
    const int base = a.traits.radius ? a.traits.radius : cfg.vision;
    const int fov = a.traits.angle ? a.traits.angle : cfg.fov;
    if (a.motion.heading < 0 || a.motion.heading > 3 || base < 1 || base > 12 || fov < 0 || fov > 360)
        return Fail(ErrorCode::InvalidArgument, "Недопустимые параметры обзора.");
    auto& k = a.knowledge;
    const auto center = b.point(a.motion.at);
    const int smoke = world[a.motion.at.Index()].smoke;
    int radius = smoke ? std::max(1, (base + 1) / (smoke + 1)) : base;
    if (dark) radius = std::max(1, (radius + 2) / 3);
    int extent = (radius * 10 + 5) / 6;
    k.visible.Reset();
    k.lastObservationTick = tick;
    const Vision vision{a.motion.heading, radius, std::cos(fov * .00872664626)};
    auto withinView = [&](Point p) { return visibleOnFloor(b, world, center, p, vision); };
    if (auto result = recordVisibleCells(b, world, people, a, center, extent, tick, dark, withinView); !result)
        return result;
    if (k.knowsPlan()) return observeStairNeighbors(b, world, a, tick);

    for (int i = 0; i < k.visible.GetSize(); ++i) {
        const VertexId vertex = k.visible[i];
        if (impassable(world[vertex.Index()]) && vertex != a.motion.at) continue;
        if (auto result = learnVisibleEdges(b, world, a, vertex, tick); !result) return result;
        if (auto noted = k.inspect(vertex, inspectedDirections(b, a, vertex, tick, withinView)); !noted) return noted;
    }
    return {};
}
} // namespace evac
