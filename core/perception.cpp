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
        if (solid(cell.tile)) return true;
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
Status initializeKnowledge(const Building& b, Agent& a, uint32_t seed) {
    auto& k = a.knowledge;
    if (auto s = k.initialize(b, a.traits.familiarity == Familiarity::Employee); !s)
        return s;
    if (auto s = k.learnCell(a.motion.at); !s) return s;
    if (auto s = k.visit(a.motion.at, 0); !s) return s;
    if (a.traits.familiarity != Familiarity::Visitor) return {};

    // Строим короткий возможный маршрут до спавна в обратном направлении.
    // На каждом шаге выбираем незнакомого соседа без цели «найти выход».
    VertexId cursor = a.motion.at;
    for (int step = 0; step < 8; ++step) {
        std::optional<VertexId> next;
        EdgeId edge;
        uint32_t priority{};
        auto scanned = b.graph().ForEachOutgoing(cursor, [&](VertexId v, EdgeId e) -> Status {
            if (k.knows(v)) return {};
            auto score = deterministicRoll(seed ^ uint32_t(a.id), step, v.Index());
            if (!next || score > priority) {
                next = v;
                edge = e;
                priority = score;
            }
            return {};
        });
        if (!scanned) return scanned;
        if (!next) break;
        if (!step) {
            k.entryRouteHeading = directionTo(b.point(cursor), b.point(*next));
        }
        if (auto s = k.learnCell(*next); !s) return s;
        if (auto s = k.learn(edge); !s) return s;
        cursor = *next;
    }
    return {};
}
namespace {
Status recordVisibleCells(const Building& b, const Conditions& world, const DynamicArray<Agent>& people,
                          Agent& agent, Point center, int extent, int tick, const auto& withinView) {
    auto& knowledge = agent.knowledge;
    const int xMin = std::max(0, center.x - extent), xMax = center.x + std::min(extent, b.width() - 1 - center.x);
    const int yMin = std::max(0, center.y - extent), yMax = center.y + std::min(extent, b.height() - 1 - center.y);
    for (int y = yMin; y <= yMax; ++y)
        for (int x = xMin; x <= xMax; ++x) {
            const Point p{x, y, center.floor};
            const auto& tile = b.cell(p);
            if (solid(tile.tile) || !withinView(p)) continue;
            const VertexId vertex = tile.vertex;
            const auto& cell = world[vertex.Index()];
            if (auto s = knowledge.learnCell(vertex, impassable(cell), tick); !s) return s;
            const int sign = tile.sign;
            if (sign >= 0 && sign <= 3)
                if (auto result = knowledge.readSign(vertex, cell.signOff || cell.smoke >= 2 ? -1 : sign); !result)
                    return result;
            if (auto s = knowledge.visible.Append(vertex); !s)
                return s;

            if (cell.occupant && cell.occupant != agent.id && people[int(*cell.occupant)].moving())
                knowledge.crowdHeading = people[int(*cell.occupant)].motion.heading;
        }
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

uint8_t inspectDirections(const Building& b, const Agent& agent, VertexId vertex, int tick, const auto& withinView) {
    if (vertex == agent.motion.at && b.tile(vertex) == Tile::Flight) return 15;

    uint8_t inspected = 0;
    const Point at = b.point(vertex);
    for (int direction = 0; direction < 4; ++direction) {
        const Point neighbor{at.x + dx[direction], at.y + dy[direction], at.floor};
        if (!b.inside(neighbor) ||
            (vertex == agent.motion.at && direction == agent.motion.heading && !b.joinsOnFloor(at, neighbor)) ||
            (solid(b.cell(neighbor).tile) ? withinView(neighbor) : agent.knowledge.observedAt(b.cell(neighbor).vertex) == tick))
            inspected |= uint8_t(1u << direction);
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
    k.crowdHeading = -1;
    const Vision vision{a.motion.heading, radius, std::cos(fov * .00872664626)};
    auto withinView = [&](Point p) { return visibleOnFloor(b, world, center, p, vision); };
    if (auto result = recordVisibleCells(b, world, people, a, center, extent, tick, withinView); !result)
        return result;
    if (k.knowsPlan()) return observeStairNeighbors(b, world, a, tick);

    for (int i = 0; i < k.visible.GetSize(); ++i) {
        const VertexId vertex = k.visible[i];
        if (impassable(world[vertex.Index()]) && vertex != a.motion.at) continue;
        if (auto result = k.inspect(vertex, inspectDirections(b, a, vertex, tick, withinView)); !result)
            return result;
        if (auto result = learnVisibleEdges(b, world, a, vertex, tick); !result) return result;
    }
    return {};
}
} // namespace evac
