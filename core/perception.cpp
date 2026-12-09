#include "agent.hpp"
#include <cmath>

namespace evac {
bool impassable(const Condition& c) {
    return c.closed || c.fire;
}
bool visible(const Building& b, const Conditions& world, Point a, Point z, int heading, int radius, int fov) {
    if (a.floor != z.floor || !b.inside(a) || !b.inside(z))
        return false;
    if (std::abs(b.climb(a, z)) > 2)
        return false;
    int x = z.x - a.x, y = z.y - a.y, ax = std::abs(x), ay = std::abs(y);
    double length = std::sqrt(x * x + y * y);
    if (length == 0)
        return true;
    if (length * .6 > radius ||
        x * dx[heading] + y * dy[heading] + 1e-8 < length * std::cos(fov * .00872664626))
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
static void remember(Agent& a, const Building& b, VertexId v, bool blocked) {
    auto& m = a.knowledge.nodes[v.Index()];
    Tile t = b.tile(v);
    bool exit = (t == Tile::Exit || t == Tile::Pad) && !blocked;
    a.knowledge.exits += int(exit) - int(m.exit);
    a.knowledge.dirty |= !m.known || m.forbidden != blocked || m.exit != exit;
    m.known = true;
    m.arrow = b.cell(b.point(v)).arrow;
    m.landing = t == Tile::Stair;
    m.forbidden = blocked;
    m.exit = exit;
    m.flight = t == Tile::Flight;
}
Status initializeKnowledge(const Building& b, Agent& a) {
    auto& k = a.knowledge;
    if (auto s = k.nodes.Resize(b.graph.VertexCount()); !s)
        return s;
    if (auto s = k.edges.Resize((b.graph.EdgeCount() + 7) / 8); !s)
        return s;
    if (a.traits.familiarity == Familiarity::Employee) {
        for (int i = 0; i < k.nodes.GetSize(); ++i) {
            remember(a, b, VertexId(i), false);
            k.nodes[i].inspected = 15;
        }
        for (int i = 0; i < k.edges.GetSize(); ++i)
            k.edges[i] = 0xff;
    } else if (a.traits.familiarity == Familiarity::Visitor) {
        k.hint = 2; // Знакомо направление входа с западной стороны.
    }
    k.nodes[a.at.Index()].visited = 0;
    return {};
}
Status observe(const Building& b, const Conditions& world, const DynamicArray<Agent>& people, Agent& a,
               int tick, const Config& cfg) {
    auto& k = a.knowledge;
    auto center = b.point(a.at);
    int base = a.traits.radius ? a.traits.radius : cfg.vision;
    int radius = world[a.at.Index()].smoke ? (base + 1) / 2 : base;
    int extent = (radius * 10 + 5) / 6;
    if (auto s = k.visible.Resize(0); !s)
        return s;
    k.seenTick = tick;
    k.crowdHeading = -1;
    auto canSee = [&](Point p) {
        return visible(b, world, center, p, a.heading, radius, a.traits.angle ? a.traits.angle : cfg.fov);
    };
    for (int y = center.y - extent; y <= center.y + extent; ++y)
        for (int x = center.x - extent; x <= center.x + extent; ++x) {
            Point p{x, y, center.floor};
            if (!b.inside(p) || solid(b.cell(p).tile) || !canSee(p))
                continue;
            auto v = b.cell(p).vertex;
            auto c = world[v.Index()];
            remember(a, b, v, impassable(c));
            k.nodes[v.Index()].observed = tick;
            if (auto s = k.visible.Append(v); !s)
                return s;

            if (c.occupant && c.occupant != a.id && people[int(*c.occupant)].moving())
                k.crowdHeading = people[int(*c.occupant)].heading;
        }
    for (int i = 0; i < k.visible.GetSize(); ++i) {
        VertexId v = k.visible[i];
        auto& m = k.nodes[v.Index()];
        if (m.forbidden && v != a.at)
            continue;
        const Point p = b.point(v);
        for (int d = 0; d < 4; ++d) {
            Point q{p.x + dx[d], p.y + dy[d], p.floor};
            if (!b.inside(q) || (v == a.at && d == a.heading && !b.joinsOnFloor(p, q)) ||
                (solid(b.cell(q).tile) ? canSee(q) : k.nodes[b.cell(q).vertex.Index()].observed == tick))
                m.inspected |= uint8_t(1u << d);
        }
        if (v == a.at && b.tile(v) == Tile::Flight)
            m.inspected = 15;
        auto linked = b.graph.ForEachOutgoing(v, [&](VertexId n, EdgeId e) -> Status {
            // Поручень позволяет обнаружить следующий участок марша рядом с собой.
            bool landing = v == a.at && stair(b.tile(v)) && stair(b.tile(n));
            if (landing)
                remember(a, b, n, impassable(world[n.Index()]));
            if (landing || k.nodes[n.Index()].observed == tick) {
                k.dirty |= !k.knows(e);
                k.learn(e);
            }
            return {};
        });
        if (!linked)
            return linked;
    }
    return {};
}
} // namespace evac
