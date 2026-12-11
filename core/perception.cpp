#include "perception.hpp"
#include <algorithm>
#include <cmath>
#include <array>

namespace evac {
namespace {
struct Vision {
    int heading, radius;
    double cone;
};
constexpr int gazeX[]{1, 1, 0, -1, -1, -1, 0, 1};
constexpr int gazeY[]{0, 1, 1, 1, 0, -1, -1, -1};
constexpr int rangeInCells(int metres) { return metres * 10 / horizontalLength; }
bool opticallyOpaque(Tile tile) {
    return tile == Tile::Wall || tile == Tile::Void || tile == Tile::Lift ||
           tile == Tile::Shaft || tile == Tile::Cabinet;
}
bool clearSightLine(const Building& building, const Conditions& world, Point from, Point to) {
    const int deltaX = to.x - from.x, deltaY = to.y - from.y;
    const int width = std::abs(deltaX), height = std::abs(deltaY);
    const int stride = building.width();
    const auto* floor = &building.cells()[building.index({0, 0, from.floor})];
    auto opaque = [&](int x, int y) {
        const auto& cell = floor[y * stride + x];
        if (solid(cell.tile)) return opticallyOpaque(cell.tile);
        const auto& condition = world[cell.vertex.Index()];
        return condition.closed || condition.obstacle || condition.smoke >= 3;
    };
    int smokeDepth = 0;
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
        if (opaque(from.x, from.y)) return false;
        const auto& cell = floor[from.y * stride + from.x];
        if (!solid(cell.tile)) {
            smokeDepth += world[cell.vertex.Index()].smoke;
            if (smokeDepth >= 9) return false;
        }
    }
    return true;
}

// Для кандидатов с одного этажа. Границы окна проверяются до обхода.
bool visibleOnFloor(const Building& building, const Conditions& world, Point from, Point to,
                    const Vision& vision, int64_t* checks = nullptr) {
    const int x = to.x - from.x, y = to.y - from.y;
    if (std::abs(x) > 2 * vision.radius || std::abs(y) > 2 * vision.radius) return false;
    const int squared = x * x + y * y;
    if (squared == 0) return true;
    if (squared * horizontalLength * horizontalLength > vision.radius * vision.radius * 100) return false;
    const double projection = (x * gazeX[vision.heading] + y * gazeY[vision.heading]) *
                              (vision.heading % 2 ? .7071067811865475 : 1.);
    if (vision.cone >= 0. && projection < 0) return false;
    if (projection + 1e-8 < std::sqrt(squared) * vision.cone) return false;
    if (std::abs(building.climb(from, to)) > 2) return false;
    if (checks) ++*checks;
    return clearSightLine(building, world, from, to);
}
} // namespace

bool visible(const Building& b, const Conditions& world, Point a, Point z, int heading, int radius, int fov) {
    if (world.GetSize() != b.graph().VertexCount()) return false;
    if (heading < 0 || heading > 3 || radius < 0 || radius > maximumVision || fov < 0 || fov > 360) return false;
    if (a.floor != z.floor || !b.inside(a) || !b.inside(z)) return false;
    return visibleOnFloor(b, world, a, z, {heading * 2, radius, std::cos(fov * .00872664626)});
}
Status initializeKnowledge(const Building& b, Agent& a) {
    auto& knowledge = a.knowledge;
    if (auto initialized = knowledge.initialize(b, a.traits.familiarity == Familiarity::Employee); !initialized)
        return initialized;
    if (knowledge.knowsPlan()) {
        knowledge.level.read(b.floor(b.point(a.motion.at).floor).number, false, LevelSource::Prior);
        for (int i = 0; i < b.landmarks().GetSize(); ++i)
            if (b.landmarks()[i].street) knowledge.level.street = b.landmarks()[i].number;
    }
    if (auto learned = knowledge.learnCell(a.motion.at); !learned) return learned;
    return knowledge.visit(a.motion.at, 0);
}
namespace {
bool withinMetres(Point from, Point to, int metres) {
    const int x = from.x - to.x, y = from.y - to.y;
    return (x * x + y * y) * horizontalLength * horizontalLength <= metres * metres * 100;
}

bool noticesSign(const Landmark& sign, Point eye, const Condition& condition, bool dark, bool generated) {
    if (dark || condition.smoke >= 2 || condition.exitBoardOff) return false;
    const int x = eye.x - sign.at.x, y = eye.y - sign.at.y;
    const int projection = x * dx[sign.facing] + y * dy[sign.facing];
    const bool twoSidedFixture = !generated && sign.kind == LandmarkKind::Exit;
    const bool front = twoSidedFixture || (x == 0 && y == 0) ||
        (projection > 0 && 4 * projection * projection >= x * x + y * y);
    return front;
}

Status readLocalFeatures(const Building& b, Agent& agent, Point eye, Point at,
                         const Cell& tile, const Condition& condition, bool dark, const Config& cfg, int tick) {
    auto& knowledge = agent.knowledge;
    if (tile.tile == Tile::Stair && withinMetres(eye, at, 5))
        if (auto s = knowledge.seeStair(tile.vertex, at.floor == b.lowerFloor(tile.passage), tick); !s) return s;
    const auto* sign = b.landmark(at);
    bool exit = false;
    if (sign && (cfg.landmarks || sign->kind == LandmarkKind::Exit) &&
        noticesSign(*sign, eye, condition, dark, b.generation() != 0)) {
        exit = sign->kind == LandmarkKind::Exit;
        if (withinMetres(eye, at, exit ? 7 : 4)) {
            if (auto s = knowledge.readLandmark(tile.landmark, *sign); !s) return s;
        } else {
            if (auto s = knowledge.noticeLandmark(tile.landmark, tile.vertex); !s) return s;
            exit = false;
        }
    }
    const bool pad = tile.tile == Tile::Pad && !dark && condition.smoke < 2 && withinMetres(eye, at, 4);
    if (exit || pad) {
        if (knowledge.firstExit < 0) knowledge.firstExit = tick;
        return knowledge.recognizeExit(tile.vertex);
    }
    return {};
}

void countVisibleMotion(const Building& b, const DynamicArray<Agent>& people, AgentId id, Point observer, Point at,
                        const Condition& cell, int (&directions)[4]) {
    if (!cell.occupant || cell.occupant == id) return;
    const int other = int(*cell.occupant);
    if (other < 0 || other >= people.GetSize()) return;
    const auto& moving = people[other];
    // Занятая бронь следующей клетки не является вторым наблюдаемым человеком.
    if (!moving.moving() || b.cell(at).vertex != moving.motion.at) return;
    const int direction = directionTo(at, b.point(*moving.destination()));
    if (direction >= 0) {
        const int distance = std::abs(at.x - observer.x) + std::abs(at.y - observer.y);
        directions[direction] += std::max(1, 4 - distance / 4);
    }
}

Status recordVisibleCells(const Building& b, const Conditions& world, const DynamicArray<Agent>& people,
                          Agent& agent, Point center, int extent, int tick, bool dark, const Config& cfg, const auto& withinView) {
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
            if (auto learned = readLocalFeatures(b, agent, center, p, tile, cell, dark, cfg, tick); !learned) return learned;
            if (auto shown = knowledge.visible.Append(vertex); !shown) return shown;
            countVisibleMotion(b, people, agent.id, center, p, cell, directions);
        }
    for (int i = 0; i < 4; ++i)
        knowledge.crowd[i] = knowledge.crowd[i] / 2 + std::min(8, directions[i]);
    return {};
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
        const bool atThreshold = vertex == agent.motion.at && direction * 2 == (agent.motion.gaze < 0 ? agent.motion.heading * 2 : agent.motion.gaze);
        if (!b.inside(neighbor) || (atThreshold && !b.joinsOnFloor(at, neighbor)) ||
            (solid(b.cell(neighbor).tile) ? withinView(neighbor)
                                        : agent.knowledge.observedAt(b.cell(neighbor).vertex) == tick))
            inspected |= bit;
    }
    return inspected;
}

Status learnVisibleEdges(const Building& b, Agent& agent, VertexId vertex, int tick) {
    auto& knowledge = agent.knowledge;
    return b.graph().ForEachOutgoing(vertex, [&](VertexId neighbor, EdgeId edge) -> Status {
        // Поручень позволяет обнаружить следующий участок марша рядом с собой.
        if (vertex == agent.motion.at && stair(b.tile(vertex)) && stair(b.tile(neighbor))) {
            if (auto result = knowledge.learnCell(neighbor, {}, tick); !result) return result;
            return knowledge.learn(edge);
        }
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
    if (a.motion.heading < 0 || a.motion.heading > 3 || a.motion.gaze > 7 || base < 1 || base > maximumVision || fov < 0 || fov > 360)
        return Fail(ErrorCode::InvalidArgument, "Недопустимые параметры обзора.");
    auto& k = a.knowledge;
    const auto center = b.point(a.motion.at);
    const int smoke = world[a.motion.at.Index()].smoke;
    int radius = smoke ? std::max(1, (base + 1) / (smoke + 1)) : base;
    if (dark) radius = std::max(1, (radius + 2) / 3);
    const int extent = rangeInCells(radius);
    k.visible.Reset();
    k.lastObservationTick = tick;
    const int gaze = a.motion.gaze < 0 ? a.motion.heading * 2 : a.motion.gaze;
    const Vision vision{gaze, radius, std::cos(fov * .00872664626)};
    constexpr int maxDiameter = 2 * rangeInCells(maximumVision) + 1;
    const int diameter = 2 * extent + 1;
    std::array<int8_t, maxDiameter * maxDiameter> sample;
    std::fill_n(sample.begin(), diameter * diameter, int8_t(-1));
    auto withinView = [&](Point p) {
        const int x = p.x - center.x, y = p.y - center.y;
        if (std::abs(x) > extent || std::abs(y) > extent) return false;
        auto& cached = sample[(y + extent) * diameter + x + extent];
        if (cached < 0) {
            cached = visibleOnFloor(b, world, center, p, vision, &k.sightChecks);
        }
        return cached != 0;
    };
    if (auto result = recordVisibleCells(b, world, people, a, center, extent, tick, dark, cfg, withinView); !result)
        return result;
    if (k.knowsPlan()) return {};

    for (int i = 0; i < k.visible.GetSize(); ++i) {
        const VertexId vertex = k.visible[i];
        if (impassable(world[vertex.Index()]) && vertex != a.motion.at) continue;
        if (auto result = learnVisibleEdges(b, a, vertex, tick); !result) return result;
        if (auto noted = k.inspect(vertex, inspectedDirections(b, a, vertex, tick, withinView)); !noted) return noted;
    }
    return {};
}
} // namespace evac
