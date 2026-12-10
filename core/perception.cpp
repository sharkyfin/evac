#include "perception.hpp"
#include <cmath>

namespace evac {
namespace {
struct Vision {
    int heading, radius;
    double cone;
};
bool canSee(const Building& b, const Conditions& world, Point a, Point z, const Vision& vision) {
    if (a.floor != z.floor || !b.inside(a) || !b.inside(z))
        return false;
    if (std::abs(b.climb(a, z)) > 2)
        return false;
    int x = z.x - a.x, y = z.y - a.y, ax = std::abs(x), ay = std::abs(y);
    if (ax > 2 * vision.radius || ay > 2 * vision.radius) return false;
    const double length = std::sqrt(x * x + y * y);
    if (length == 0) return true;
    if (length * .6 > vision.radius ||
        x * dx[vision.heading] + y * dy[vision.heading] + 1e-8 < length * vision.cone)
        return false;
    auto opaque = [&](Point p) {
        auto c = b.cell(p);
        return solid(c.tile) || world[c.vertex.Index()].closed;
    };
    int sx = (x > 0) - (x < 0), sy = (y > 0) - (y < 0), ix = 0, iy = 0;
    while (ix < ax || iy < ay) {
        int cross = (1 + 2 * ix) * ay - (1 + 2 * iy) * ax;
        // На точном углу луч касается обеих боковых клеток. Даже одна стена заслоняет цель.
        if (cross == 0 && (opaque({a.x + sx, a.y, a.floor}) || opaque({a.x, a.y + sy, a.floor})))
            return false;
        if (cross <= 0) {
            a.x += sx;
            ++ix;
        }
        if (cross >= 0) {
            a.y += sy;
            ++iy;
        }
        if (a.x == z.x && a.y == z.y)
            return true; // Саму поверхность препятствия видно.
        if (opaque(a))
            return false;
    }
    return true;
}
} // namespace

bool visible(const Building& b, const Conditions& world, Point a, Point z, int heading, int radius, int fov) {
    if (heading < 0 || heading > 3 || radius < 0 || radius > 12 || fov < 0 || fov > 360) return false;
    return canSee(b, world, a, z, {heading, radius, std::cos(fov * .00872664626)});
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
            const Point from = b.point(cursor), to = b.point(*next);
            for (int d = 0; d < 4; ++d)
                if (to.x - from.x == dx[d] && to.y - from.y == dy[d]) k.entryRouteHeading = d;
        }
        if (auto s = k.learnCell(*next); !s) return s;
        if (auto s = k.learn(edge); !s) return s;
        cursor = *next;
    }
    return {};
}
Status observe(const Building& b, const Conditions& world, const DynamicArray<Agent>& people, Agent& a,
               int tick, const Config& cfg) {
    auto& k = a.knowledge;
    auto center = b.point(a.motion.at);
    int base = a.traits.radius ? a.traits.radius : cfg.vision;
    int radius = world[a.motion.at.Index()].smoke ? (base + 1) / 2 : base;
    int extent = (radius * 10 + 5) / 6;
    k.visible.Reset();
    k.lastObservationTick = tick;
    k.crowdHeading = -1;
    const int fov = a.traits.angle ? a.traits.angle : cfg.fov;
    const Vision vision{a.motion.heading, radius, std::cos(fov * .00872664626)};
    auto withinView = [&](Point p) { return canSee(b, world, center, p, vision); };
    for (int y = center.y - extent; y <= center.y + extent; ++y)
        for (int x = center.x - extent; x <= center.x + extent; ++x) {
            Point p{x, y, center.floor};
            if (!b.inside(p) || solid(b.cell(p).tile) || !withinView(p))
                continue;
            auto v = b.cell(p).vertex;
            auto c = world[v.Index()];
            if (auto s = k.learnCell(v, impassable(c), tick); !s) return s;
            if (auto s = k.visible.Append(v); !s)
                return s;

            if (c.occupant && c.occupant != a.id && people[int(*c.occupant)].moving())
                k.crowdHeading = people[int(*c.occupant)].motion.heading;
        }
    if (k.knowsPlan()) {
        // Сотрудник уже знает все связи. Вне поля зрения меняются сведения
        // только о соседнем участке марша, который можно проверить на месте.
        if (!stair(b.tile(a.motion.at))) return {};
        return b.graph().ForEachOutgoing(a.motion.at, [&](VertexId n, EdgeId) -> Status {
            if (stair(b.tile(n))) return k.learnCell(n, impassable(world[n.Index()]), tick);
            return {};
        });
    }
    for (int i = 0; i < k.visible.GetSize(); ++i) {
        VertexId v = k.visible[i];
        if (impassable(world[v.Index()]) && v != a.motion.at) continue;
        uint8_t inspected = 0;
        const Point p = b.point(v);
        for (int d = 0; d < 4; ++d) {
            Point q{p.x + dx[d], p.y + dy[d], p.floor};
            if (!b.inside(q) || (v == a.motion.at && d == a.motion.heading && !b.joinsOnFloor(p, q)) ||
                (solid(b.cell(q).tile) ? withinView(q) : k.observedAt(b.cell(q).vertex) == tick))
                inspected |= uint8_t(1u << d);
        }
        if (v == a.motion.at && b.tile(v) == Tile::Flight)
            inspected = 15;
        if (auto s = k.inspect(v, inspected); !s) return s;
        auto linked = b.graph().ForEachOutgoing(v, [&](VertexId n, EdgeId e) -> Status {
            // Поручень позволяет обнаружить следующий участок марша рядом с собой.
            bool landing = v == a.motion.at && stair(b.tile(v)) && stair(b.tile(n));
            if (landing) {
                if (auto s = k.learnCell(n, impassable(world[n.Index()]), tick); !s) return s;
            }
            if (k.observedAt(n) == tick) return k.learn(e);
            return {};
        });
        if (!linked)
            return linked;
    }
    return {};
}
} // namespace evac
