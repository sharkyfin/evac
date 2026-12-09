#include "agent.hpp"
#include "algorithms/ShortestPath.hpp"
#include "algorithms/Traversal.hpp"
#include <climits>
#include <algorithm>

namespace evac {
namespace {
Status singleStep(Agent& a, VertexId next, EdgeId edge, Reason reason) {
    auto path = Path::Create(1);
    if (!path)
        return std::unexpected(path.error());
    path->vertices[0] = a.at;
    path->vertices[1] = next;
    path->edges[0] = edge;
    a.path = Move(*path);
    a.cursor = 1;
    a.routeReason = a.reason = reason;
    return {};
}
class Policy {
public:
    virtual ~Policy() = default;
    virtual Status explore(const KnownGraph&, Agent&, int, Counters&) const = 0;
};
class Reactive final : public Policy {
public:
    Status explore(const KnownGraph& g, Agent& a, int tick, Counters&) const override {
        const auto& k = a.knowledge;
        int best = INT_MIN;
        std::optional<VertexId> next;
        EdgeId edge;
        auto scan = g.ForEachOutgoing(a.at, [&](VertexId n, EdgeId e) -> Status {
            const Memory& m = k.nodes[n.Index()];
            auto p = g.point(a.at), q = g.point(n);
            int d = -1;
            for (int i = 0; i < 4; ++i)
                if (q.x - p.x == dx[i] && q.y - p.y == dy[i])
                    d = i;
            int score = m.visited == Memory::never ? 120 : std::min(80, tick - m.visited);
            score +=
                (d >= 0 && d == k.hint) * 22 + (d >= 0 && d == k.crowdHeading) * 12 + (d == a.heading) * 7;
            if ((m.arrow >= 0 || m.landing || m.flight) && m.visited == Memory::never)
                score += 65;
            score += int(ballot(int(a.id), tick, n.Index()) % 7);
            if (score > best) {
                best = score;
                next = n;
                edge = e;
            }
            return {};
        });
        if (!scan || !next)
            return scan;
        return singleStep(a, *next, edge, Reason::LocalStep);
    }
};
class Frontier final : public Policy {
public:
    Status explore(const KnownGraph& g, Agent& a, int, Counters& stats) const override {
        ++stats.bfs;
        auto reachable = BFS(g, a.at);
        if (!reachable)
            return std::unexpected(reachable.error());
        // Сначала ищем ещё не посещённую разметку на текущем этаже.
        // Обычная граница нужна, когда указателей в известной области нет.
        std::optional<VertexId> target;
        for (int i = 0; i < reachable->order.GetCount(); ++i) {
            VertexId n = reachable->order[i];
            const auto& m = a.knowledge.nodes[n.Index()];
            if (m.forbidden)
                continue;
            if ((m.arrow >= 0 || m.landing) && m.visited == Memory::never &&
                g.point(n).floor == g.point(a.at).floor) {
                target = n;
                break;
            }
            if (!target && (m.inspected != 15 || (m.flight && m.visited == Memory::never)))
                target = n;
        }
        if (!target || *target == a.at)
            return {};
        // Восстанавливаем кратчайшую по числу шагов цепочку самого BFS.
        int length = 0;
        for (auto v = *target; v != a.at; v = reachable->predecessor[v.Index()].vertex)
            ++length;
        auto path = Path::Create(length);
        if (!path)
            return std::unexpected(path.error());
        auto v = *target;
        for (int i = length; i > 0; --i) {
            const auto prev = reachable->predecessor[v.Index()];
            path->vertices[i] = v;
            path->edges[i - 1] = prev.edge;
            v = prev.vertex;
        }
        path->vertices[0] = a.at;
        a.path = Move(*path);
        a.cursor = 1;
        a.routeReason = a.reason = Reason::Frontier;
        return {};
    }
};
} // namespace
Status decide(const KnownGraph& graph, Agent& a, Strategy strategy, bool alarm, int tick, Counters& stats) {
    auto& k = a.knowledge;
    if (a.cursor < a.path.vertices.GetCount()) {
        auto next = a.path.vertices[a.cursor];
        auto target = a.path.vertices[a.path.vertices.GetCount() - 1];
        bool stale = k.nodes[next.Index()].forbidden ||
                     (a.routeReason == Reason::ExitRoute && !k.nodes[target.Index()].exit) ||
                     (a.routeReason != Reason::ExitRoute && k.exits && k.dirty && alarm);
        if (!stale) {
            a.reason = a.routeReason;
            return {};
        }
    }
    a.forgetRoute();
    a.reason = Reason::Scan;
    ++stats.replans;
    const auto& here = k.nodes[a.at.Index()];
    // На новом этаже за спиной виден только что пройденный марш.
    // Сначала осматриваем выход с площадки, иначе локальный шаг ведёт обратно.
    if (alarm && !k.exits && here.landing && here.arrow < 0 && here.inspected != 15 &&
        a.previous.Index() >= 0 && k.nodes[a.previous.Index()].flight)
        return {};
    // На марше продолжать движение вдоль поручня нужно и после тревоги,
    // и после поворота площадки. Следующий участок уже проверен на месте.
    if (here.flight || (alarm && !k.exits && here.arrow >= 0)) {
        const Point p = graph.point(a.at);
        auto s = graph.ForEachOutgoing(a.at, [&](VertexId n, EdgeId e) -> Status {
            const Point q = graph.point(n);
            bool forward =
                here.flight ? n != a.previous : p.x + dx[here.arrow] == q.x && p.y + dy[here.arrow] == q.y;
            if (forward)
                return singleStep(a, n, e, Reason::LocalStep);
            return {};
        });
        if (!s || a.path.vertices.GetCount())
            return s;
        if (!here.flight && !(here.inspected & (1 << here.arrow)))
            return {}; // Повернуться к стрелке и увидеть следующее ребро.
    }
    if (alarm && k.exits) {
        ++stats.dijkstra;
        auto path = DijkstraNearest(
            graph, a.at, [](int weight) { return weight; },
            [&](VertexId v) { return k.nodes[v.Index()].exit && !k.nodes[v.Index()].forbidden; },
            [&](VertexId) -> Status {
                ++stats.settled;
                return {};
            });
        if (!path)
            return std::unexpected(path.error());
        if (path->vertices.GetCount()) {
            k.dirty = false;
            a.path = Move(*path);
            a.cursor = 1;
            a.routeReason = a.reason = Reason::ExitRoute;
            return {};
        }
    }
    k.dirty = false;
    static const Reactive reactive;
    static const Frontier frontier;
    const Policy& policy =
        alarm && strategy == Strategy::Frontier ? static_cast<const Policy&>(frontier) : reactive;
    return policy.explore(graph, a, tick, stats);
}
} // namespace evac
