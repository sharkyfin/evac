#include <array>
#include "experiment.hpp"
#include "perception.hpp"
#include "algorithms/ShortestPath.hpp"
#include "algorithms/Traversal.hpp"
#include <cstdio>
#include <cstdlib>
#include <string_view>

using namespace evac;
#define CHECK(test)                                                                                          \
    do {                                                                                                     \
        if (!(test)) {                                                                                       \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #test);                                  \
            std::exit(1);                                                                                    \
        }                                                                                                    \
    } while (false)

namespace {
Building fixture(int w, int h, const char* tiles, Map map = Map::Hospital) {
    Layout layout;
    layout.map = map;
    layout.width = w;
    layout.height = h;
    layout.floors = 1;
    CHECK(layout.cells.Resize(w * h));
    for (int i = 0; i < w * h; ++i) {
        Tile t = Tile::Floor;
        switch (tiles[i]) {
        case '#':
            t = Tile::Wall;
            break;
        case 'E':
            t = Tile::Exit;
            break;
        case 'D':
            t = Tile::Door;
            break;
        case '+':
            t = Tile::Sign;
            break;
        case 'H':
            t = Tile::Pad;
            break;
        }
        layout.cells[i].tile = t;
    }
    auto built = materialize(layout);
    CHECK(built);
    return Move(*built);
}
Config config(int count = 1) {
    Config c;
    c.map = Map::Hospital;
    c.people = count;
    c.alarmTick = 0;
    c.employees = 100;
    c.visitors = 0;
    c.hazards = false;
    return c;
}
void integration() {
    UndirectedGraph<int, int> graph;
    for (int i = 0; i < 4; i++)
        CHECK(graph.AddVertex(i));
    for (auto e : {std::array{0, 1, 7}, std::array{0, 2, 2}, std::array{2, 1, 1}})
        CHECK(graph.AddEdge(VertexId(e[0]), VertexId(e[1]), e[2]));
    auto weight = [](int x) { return x; };
    auto dense = DijkstraDense(graph, VertexId(0), weight), heap = DijkstraHeap(graph, VertexId(0), weight);
    CHECK(dense && heap && heap->distance[1].value == 3 && !heap->distance[3].known);
    CHECK(heap->distance[1].value == dense->distance[1].value);
    auto path = RestorePath(*heap, VertexId(1));
    CHECK(path && path->vertices.GetCount() == 3 && path->vertices[1] == VertexId(2));
    auto copy = graph.Clone();
    CHECK(copy && copy->AddEdge(VertexId(1), VertexId(3), 1));
    auto throughCopy = BFS(*copy, VertexId(3));
    auto original = BFS(graph, VertexId(3));
    CHECK(throughCopy && throughCopy->order.GetCount() == 4);
    CHECK(original && original->order.GetCount() == 1 && graph.EdgeCount() == 3);
    CHECK(!BFS(graph, VertexId(-1)));
    CHECK(!materialize({}));
}
void contracts() {
    DirectedGraph<int, int> graph;
    for (int i = 0; i < 5; ++i) CHECK(graph.AddVertex(i));
    CHECK(graph.AddEdge(VertexId(0), VertexId(1), 4));
    CHECK(graph.AddEdge(VertexId(0), VertexId(2), 1));
    CHECK(graph.AddEdge(VertexId(2), VertexId(1), 2));
    CHECK(graph.AddEdge(VertexId(2), VertexId(3), 9));
    CHECK(graph.AddEdge(VertexId(3), VertexId(3), 1));
    auto clone = graph.Clone();
    CHECK(clone);
    int edges = 0;
    CHECK(clone->ForEachOutgoing(VertexId(0), [&](VertexId, EdgeId e) -> Status {
        CHECK(e == EdgeId(edges++));
        return {};
    }));
    CHECK(edges == 2);
    CHECK(clone->ForEachOutgoing(VertexId(3), [&](VertexId neighbor, EdgeId e) -> Status {
        auto ends = clone->Endpoints(e);
        CHECK(ends && (**ends).from == neighbor && (**ends).to == neighbor);
        ++edges;
        return {};
    }));
    CHECK(edges == 3);
    const auto weight = [](int cost) { return cost; };
    BfsWorkspace bfs;
    DijkstraWorkspace<int> dijkstra;
    for (int start : {0, 4, 2, 0}) {
        auto dense = DijkstraDense(graph, VertexId(start), weight);
        auto heap = DijkstraHeap(graph, VertexId(start), weight);
        CHECK(dense && heap);
        for (int target = 0; target < graph.VertexCount(); ++target) {
            CHECK(heap->distance[target].known == dense->distance[target].known);
            CHECK(heap->distance[target].value == dense->distance[target].value);
        }
        const auto goal = [](VertexId v) { return v == VertexId(1); };
        auto route = dijkstra.Nearest(graph, VertexId(start), weight, goal, IgnoreSettledVertex{});
        CHECK(route && route->vertices.GetCount() == (start == 4 ? 0 : start == 2 ? 2 : 3));
        CHECK(bfs.Search(graph, VertexId(start), goal));
        auto hops = bfs.Route(VertexId(1), graph.EdgeCount());
        CHECK(hops && hops->vertices.GetCount() == (start == 4 ? 0 : 2));
        if (start == 0) CHECK(route->vertices[1] == VertexId(2) && hops->vertices[1] == VertexId(1));
    }
    auto pinned = dijkstra.Nearest(graph, VertexId(0), weight,
                                   [](VertexId v) { return v == VertexId(1); }, IgnoreSettledVertex{});
    DirectedGraph<int, int> empty;
    CHECK(empty.AddVertex(0));
    CHECK(bfs.Search(empty, VertexId(0), NeverStop{}));
    auto noPath = bfs.Route(VertexId(1), 0);
    CHECK(!noPath && noPath.error().code == ErrorCode::OutOfRange);
    auto shortPath = dijkstra.Nearest(empty, VertexId(0), weight,
                                      [](VertexId) { return true; }, IgnoreSettledVertex{});
    CHECK(shortPath && shortPath->vertices.GetCount() == 1 && pinned && pinned->vertices.GetCount() == 3);
    CHECK(!graph.AddEdge(VertexId(-1), VertexId(0), 1));
    CHECK(!bfs.Search(empty, VertexId(INT_MAX), NeverStop{}));

    ArraySequence<int> values;
    auto none = ArraySequence<int>::From(values);
    CHECK(none && none->IsEmpty());
    CHECK(values.Append(3) && values.Append(6));
    auto copy = ArraySequence<int>::From(values);
    CHECK(copy && copy->GetCount() == 2 && (*copy)[0] == 3 && (*copy)[1] == 6);

    Layout plan{Map::Hospital, 3, 1, 1, {}, {}};
    CHECK(plan.cells.Resize(3));
    plan.cells[2].tile = Tile::Exit;
    auto frozen = materialize(plan);
    CHECK(frozen);
    plan.cells[0].tile = Tile::Wall;
    CHECK(frozen->cell({0, 0, 0}).tile == Tile::Floor);
    plan.cells[0].tile = Tile::Flight;
    CHECK(!materialize(plan));

    const Strategy failure{"TestFailure", [](const Exploration&) -> Result<Plan> {
        return Fail(ErrorCode::InvalidState, "Ошибка тестовой стратегии.");
    }};
    auto c = config();
    c.employees = 0;
    c.visitors = 0;
    auto sim = Simulation::create(fixture(20, 1, ".DDDDDDDDDDDDDDDDDDE"), c, failure);
    CHECK(sim);
    auto stopped = sim->step();
    CHECK(!stopped && stopped.error().code == ErrorCode::InvalidState);
    const int tick = sim->tick();
    CHECK(!sim->step() && sim->tick() == tick && !sim->schedule({tick, EventType::Alarm, {}}));
}
void generation() {
    for (auto map : {Map::Hospital, Map::Bunker, Map::Evolution})
        for (uint32_t seed : {1, 42, 809}) {
            auto b = generate(map, seed), same = generate(map, seed);
            CHECK(b && same && b->graph().VertexCount() == same->graph().VertexCount());
            CHECK(b->width() == (map == Map::Hospital ? 100 : 80));
            CHECK(b->height() == (map == Map::Hospital ? 70 : map == Map::Bunker ? 60 : 80));
            CHECK(b->floors() == (map == Map::Hospital ? 3 : map == Map::Bunker ? 4 : 8));
            int scanned = 0;
            CHECK(b->graph().ForEachEdge([&](EdgeId e, VertexId v, VertexId n) -> Status {
                Point a = b->point(v), z = b->point(n);
                CHECK(std::abs(a.x - z.x) + std::abs(a.y - z.y) == 1 && std::abs(b->climb(a, z)) <= 2);
                CHECK(!solid(b->tile(v)) && !solid(b->tile(n)));
                if (a.floor != z.floor)
                    CHECK(stair(b->tile(v)) && stair(b->tile(n)) && std::abs(b->climb(a, z)) == 1);
                auto weight = b->graph().EdgeData(e);
                CHECK(weight && **weight > 0);
                ++scanned;
                return {};
            }));
            CHECK(scanned == b->graph().EdgeCount());
            for (int i = 0; i < b->cells().GetSize(); ++i)
                CHECK(b->cells()[i].tile == same->cells()[i].tile && b->cells()[i].vertex == same->cells()[i].vertex);
        }
    CHECK(!generate(Map(3), 1));
    auto b = fixture(2, 1, ".E");
    auto c = config(0);
    CHECK(!Simulation::create(b, c, reactive));
    c.people = 2;
    CHECK(!Simulation::create(b, c, reactive));
    c.people = 1;
    c.fov = -1;
    CHECK(!validate(c));
}
void stairs() {
    for (auto map : {Map::Hospital, Map::Bunker, Map::Evolution}) {
        auto building = generate(map, 42);
        CHECK(building);
        const auto& b = *building;
        CHECK(b.wells().GetSize() == 4);
        for (int i = 0; i < b.wells().GetSize(); ++i)
            for (int floor = 0; floor + 1 < b.floors(); ++floor) {
                const auto& well = b.wells()[i];
                auto low = b.cell(well.at(-1, 0, floor)).vertex,
                     high = b.cell(well.at(1, 0, floor + 1)).vertex;
                auto tree = DijkstraHeap(b.graph(), low, [](int value) { return value; });
                CHECK(tree);
                auto route = RestorePath(*tree, high);
                CHECK(route && route->edges.GetCount() == 14);
                CHECK(tree->distance[high.Index()].value == 116);
                for (int j = 1; j < route->vertices.GetCount(); ++j) {
                    Point a = b.point(route->vertices[j - 1]), z = b.point(route->vertices[j]);
                    CHECK(stair(b.cell(a).tile) && stair(b.cell(z).tile));
                    CHECK(b.climb(a, z) >= 0 && b.climb(a, z) <= 2);
                    if (b.cell(a).tile == Tile::Flight) {
                        int degree = 0;
                        CHECK(b.graph().ForEachOutgoing(route->vertices[j - 1],
                                                      [&](VertexId n, EdgeId) -> Status {
                                                          CHECK(stair(b.tile(n)));
                                                          ++degree;
                                                          return {};
                                                      }));
                        CHECK(degree == 2); // Нельзя войти в марш сбоку или перейти через ограждение.
                    }
                }
                // На верхнем этаже окно в перекрытии свободно от мебели и горизонтального пути.
                CHECK(b.cell(well.at(-1, 2, b.floors() - 1)).tile == Tile::Shaft);
                if (i || floor)
                    continue;
                for (bool descend : {false, true}) {
                    WorldState world;
                    CHECK(world.initialize(b));
                    DynamicArray<Agent> people;
                    CHECK(people.Resize(1));
                    auto& a = people[0];
                    a.motion.at = descend ? high : low;
                    a.traits.speed = 100;
                    CHECK(initializeKnowledge(b, a));
                    world.cells[a.motion.at.Index()].occupant = a.id;
                    Config c;
                    Counters stats;
                    Movement move{b, c, world, people, stats, 0};
                    for (int j = 1; j < route->vertices.GetCount(); ++j) {
                        auto target = route->vertices[descend ? route->vertices.GetCount() - 1 - j : j];
                        DynamicArray<Intent> intents;
                        CHECK(intents.Append({a.id, target, 1}));
                        CHECK(move.resolveIntents(intents));
                        CHECK(a.destination() == target && a.motion.transit->duration == b.cost(b.point(a.motion.at), b.point(target)));
                        auto source = a.motion.at;
                        while (a.destination()) {
                            CHECK(world.cells[source.Index()].occupant == a.id);
                            CHECK(move.advanceTransit(a));
                        }
                        CHECK(a.motion.at == target && !world.cells[source.Index()].occupant);
                    }
                    CHECK(a.metrics.distance == 116 && a.motion.at == (descend ? low : high));
                }
            }
    }
}
void perception() {
    auto b = fixture(6, 4,
                     "..#..E"
                     "..#..."
                     "..D..."
                     "......");
    Conditions world;
    CHECK(world.Resize(b.graph().VertexCount()));
    Point a{1, 1, 0};
    CHECK(!visible(b, world, a, {3, 1, 0}, 0, 6, 120)); // За стеной
    CHECK(!visible(b, world, a, {2, 2, 0}, 0, 6, 120)); // Касание угла
    CHECK(!visible(b, world, a, {0, 1, 0}, 0, 6, 120));
    CHECK(visible(b, world, a, {0, 1, 0}, 2, 6, 120));
    CHECK(!visible(b, world, a, {1, 1, 1}, 2, 6, 360));
    CHECK(visible(b, world, {0, 2, 0}, {4, 2, 0}, 0, 6, 120));
    CHECK(!visible(b, world, {0, 2, 0}, {4, 2, 0}, 0, 1, 120));
    auto door = b.cell({2, 2, 0}).vertex;
    world[door.Index()].closed = true;
    CHECK(!visible(b, world, {0, 2, 0}, {4, 2, 0}, 0, 6, 120));
    DynamicArray<Agent> people;
    CHECK(people.Resize(1));
    auto& agent = people[0];
    agent.traits.familiarity = Familiarity::Stranger;
    agent.motion.at = b.cell({0, 2, 0}).vertex;
    CHECK(initializeKnowledge(b, agent));
    CHECK(agent.knowledge.exits == 0);
    auto c = config();
    CHECK(observe(b, world, people, agent, 1, c));
    CHECK(agent.knowledge.recall(door).forbidden);
    world[door.Index()].closed = false;
    agent.motion.heading = 2;
    CHECK(observe(b, world, people, agent, 2, c));
    CHECK(agent.knowledge.recall(door).forbidden);
    agent.motion.heading = 0;
    CHECK(observe(b, world, people, agent, 3, c));
    CHECK(!agent.knowledge.recall(door).forbidden);
    c.vision = 2;
    CHECK(observe(b, world, people, agent, 4, c));
    int clear = agent.knowledge.visible.GetSize();
    world[agent.motion.at.Index()].smoke = true;
    CHECK(observe(b, world, people, agent, 5, c));
    CHECK(agent.knowledge.visible.GetSize() < clear);
}
void routing() {
    auto b = fixture(6, 1, "E..D.E");
    Agent a;
    a.motion.at = VertexId(1);
    CHECK(initializeKnowledge(b, a));
    Counters counts;
    SearchWorkspace search;
    CHECK(planRoute(a, frontier, true, 0, counts, search));
    CHECK(a.navigation.path.vertices.GetCount() == 2 && a.navigation.path.vertices[1] == VertexId(0));
    CHECK(a.knowledge.block(VertexId(0), 1));
    CHECK(planRoute(a, frontier, true, 1, counts, search));
    CHECK(a.navigation.path.vertices.GetCount() == 5 && a.navigation.path.vertices[4] == VertexId(5));
    CHECK(a.knowledge.block(VertexId(2), 3));
    CHECK(planRoute(a, reactive, true, 2, counts, search));
    CHECK(a.navigation.path.vertices.GetCount() == 0);
    Agent stranger;
    stranger.motion.at = VertexId(1);
    stranger.traits.familiarity = Familiarity::Stranger;
    CHECK(initializeKnowledge(b, stranger));
    KnownGraph local(stranger.knowledge);
    auto reached = BFS(local, stranger.motion.at);
    CHECK(reached && reached->order.GetCount() == 1 && !local.EdgeData(EdgeId(0)));
    CHECK(!local.point(VertexId(5)) && !local.point(VertexId(INT_MAX)));
    CHECK(!stranger.knowledge.learn(EdgeId(4)) && !local.EdgeData(EdgeId(4)));
    // Обеим политикам известен один и тот же коридор. Frontier планирует до дальнего
    // непросмотренного поворота, Reactive выбирает ровно один соседний шаг.
    for (int i = 0; i < 4; i++) {
        CHECK(stranger.knowledge.learnCell(VertexId(i)));
        CHECK(stranger.knowledge.inspect(VertexId(i), i == 3 ? 7 : 15));
    }
    CHECK(stranger.knowledge.block(VertexId(0), 0));
    for (int i = 0; i < 3; i++)
        CHECK(stranger.knowledge.learn(EdgeId(i)));
    CHECK(planRoute(stranger, reactive, true, 3, counts, search));
    CHECK(stranger.navigation.path.edges.GetCount() == 1);
    stranger.navigation.clear();
    CHECK(planRoute(stranger, frontier, true, 3, counts, search));
    CHECK(stranger.navigation.path.vertices.GetCount() == 3 && stranger.navigation.path.vertices[2] == VertexId(3));
    stranger.navigation.clear();
    CHECK(stranger.knowledge.inspect(VertexId(3), 15));
    CHECK(planRoute(stranger, frontier, true, 4, counts, search));
    CHECK(stranger.navigation.path.vertices.GetCount() == 0);
}
void occupancy(const Simulation& s) {
    int reservations = 0;
    for (int i = 0; i < s.state().cells.GetSize(); i++)
        reservations += s.state().cells[i].occupant.has_value();
    int expected = 0;
    DynamicArray<int> stairUsers;
    CHECK(stairUsers.Resize(s.layout().passageCount()));
    for (int i = 0; i < s.agents().GetSize(); i++) {
        const auto& a = s.agents()[i];
        CHECK(a.navigation.cursor >= 0 && a.navigation.cursor <= a.navigation.path.vertices.GetCount());
        if (a.metrics.evacuationTick >= 0) {
            CHECK(!a.moving() && a.state == State::Evacuated);
            continue;
        }
        const auto& source = s.layout().cell(s.layout().point(a.motion.at));
        if (source.tile == Tile::Flight) ++stairUsers[int(source.passage)];
        CHECK(s.state().cells[a.motion.at.Index()].occupant == AgentId(i));
        ++expected;
        if (a.destination()) {
            CHECK(*a.destination() != a.motion.at);
            CHECK(a.motion.transit->remaining > 0 && a.motion.transit->remaining <= a.motion.transit->duration);
            const auto& target = s.layout().cell(s.layout().point(*a.destination()));
            if (source.tile != Tile::Flight && target.tile == Tile::Flight)
                ++stairUsers[int(target.passage)];
            CHECK(s.state().cells[a.destination()->Index()].occupant == AgentId(i));
            ++expected;
        }
    }
    CHECK(reservations == expected);
    for (int i = 0; i < stairUsers.GetSize(); ++i)
        CHECK(stairUsers[i] == std::abs(s.state().passages[i].flow));
}
// Два коридора с единственной общей лестницей. Нет указателей, спавн
// только в дальнем конце исходного этажа, выход на противоположном.
Building stairFixture(bool down) {
    auto source = generate(Map::Hospital, 7);
    CHECK(source);
    Layout layout;
    layout.width = 14;
    layout.height = 9;
    layout.floors = 2;
    CHECK(layout.cells.Resize(2 * layout.width * layout.height));
    for (int i = 0; i < layout.cells.GetSize(); ++i)
        layout.cells[i].tile = Tile::Wall;
    Stairwell well{3, 1, 1};
    CHECK(layout.wells.Append(well));
    for (int f = 0; f < 2; ++f) {
        for (int x = 1; x < 13; ++x)
            layout.cells[layout.index({x, 1, f})].tile = f == int(down) && x >= 8 ? Tile::Floor : Tile::Door;
        for (int d = 0; d <= well.run + 1; ++d)
            for (int lane = -2; lane <= 2; ++lane) {
                const auto& part = source->cell(source->wells()[0].at(lane, d, f));
                auto& c = layout.cells[layout.index(well.at(lane, d, f))];
                if (d == 0)
                    continue;
                c.tile = f ? Tile::Shaft : part.tile;
                c.rise = f ? 0 : part.rise;
            }
        layout.cells[layout.index(well.at(f ? 1 : -1, 0, f))].tile = Tile::Stair;
    }
    layout.cells[layout.index({12, 1, int(!down)})].tile = Tile::Exit;
    auto built = materialize(layout);
    CHECK(built);
    return Move(*built);
}
void evacuation() {
    for (bool down : {false, true}) {
        auto b = stairFixture(down);
        const auto& well = b.wells()[0];
        const auto low = b.cell(well.at(-1, 0, 0)).vertex, high = b.cell(well.at(1, 0, 1)).vertex;
        for (auto policy : {reactive, frontier})
            for (auto role : {Familiarity::Stranger, Familiarity::Visitor, Familiarity::Employee}) {
                auto c = config(1);
                c.employees = role == Familiarity::Employee ? 100 : 0;
                c.visitors = role == Familiarity::Visitor ? 100 : 0;
                c.vision = 2;
                c.limit = 1000;
                auto s = Simulation::create(b, c, policy);
                CHECK(s);
                auto& a = s->agents()[0];
                if (!c.employees) {
                    CHECK(!a.knowledge.recall(low).known && !a.knowledge.recall(high).known);
                    CHECK(a.knowledge.exits == 0);
                }
                int steps = 0, changes = 0;
                while (!s->finished()) {
                    auto old = a.motion.at;
                    CHECK(s->step());
                    occupancy(*s);
                    if (a.motion.at == old)
                        continue;
                    steps += b.tile(a.motion.at) == Tile::Flight;
                    changes += b.point(old).floor != b.point(a.motion.at).floor;
                    CHECK(std::abs(b.climb(b.point(old), b.point(a.motion.at))) <= 2);
                    CHECK(a.knowledge.recall(a.motion.at).visited != Memory::never);
                }
                CHECK(s->rescued() == 1 && changes == 1 && steps == 13);
                CHECK(a.knowledge.recall(low).known && a.knowledge.recall(high).known);
                CHECK(b.point(a.motion.at).level() == int(!down) && b.tile(a.motion.at) == Tile::Exit);
            }
        for (auto policy : {reactive, frontier}) {
            auto c = config(5);
            c.limit = 1500;
            auto s = Simulation::create(b, c, policy);
            CHECK(s);
            int peak = 0;
            while (!s->finished()) {
                CHECK(s->step());
                occupancy(*s);
                int onStairs = 0;
                for (int i = 0; i < c.people; ++i)
                    onStairs += b.tile(s->agents()[i].motion.at) == Tile::Flight;
                if (onStairs > peak)
                    peak = onStairs;
            }
            CHECK(s->rescued() == c.people && peak > 1);
        }
        // Оба порога одновременно запрашивают вход. Встречный агент
        // отступает, дожидается выхода первого и проходит в обратную сторону.
        WorldState state;
        state.alarm = true;
        CHECK(state.initialize(b));
        DynamicArray<Agent> people;
        CHECK(people.Resize(2));
        auto c = config(2);
        Counters stats;
        Movement movement{b, c, state, people, stats, 0};
        for (int i = 0; i < 2; ++i) {
            auto& a = people[i];
            a.id = AgentId(i);
            a.motion.at = i ? high : low;
            a.traits.speed = 120;
            CHECK(initializeKnowledge(b, a));
            state.cells[a.motion.at.Index()].occupant = a.id;
        }
        int crossed = 0;
        for (; movement.clock < 600 && crossed != 3; ++movement.clock) {
            DynamicArray<Intent> intents;
            for (int i = 0; i < 2; ++i) {
                auto& a = people[i];
                CHECK(movement.advanceTransit(a));
                if (a.moving())
                    continue;
                if (a.motion.at == (i ? low : high))
                    crossed |= 1 << i;
                if (crossed & (1 << i)) {
                    if (b.tile(a.motion.at) == Tile::Stair) {
                        auto exit = b.cell(well.at(0, 0, i ? 0 : 1)).vertex;
                        if (state.cells[exit.Index()].occupant)
                            exit = b.cell(well.at(i ? -2 : 2, 0, i ? 0 : 1)).vertex;
                        CHECK(intents.Append({a.id, exit, 10}));
                    }
                    continue;
                }
                CHECK(observe(b, state.cells, people, a, movement.clock, c));
                if (b.tile(a.motion.at) == Tile::Flight) {
                    SearchWorkspace search;
                    CHECK(planRoute(a, frontier, true, movement.clock, stats, search));
                    CHECK(a.navigation.cursor < a.navigation.path.vertices.GetCount());
                    CHECK(intents.Append({a.id, a.navigation.path.vertices[a.navigation.cursor], 5}));
                } else {
                    auto target = b.tile(a.motion.at) == Tile::Stair ? b.cell(well.at(i ? 1 : -1, 1, 0)).vertex
                                                              : (i ? high : low);
                    CHECK(intents.Append({a.id, target, uint32_t(i == int(down) ? 2 : 1)}));
                }
            }
            CHECK(movement.resolveIntents(intents));
            CHECK(people[0].motion.at != people[1].motion.at);
            for (int i = 0; i < 2; ++i) {
                const auto& a = people[i];
                CHECK(state.cells[a.motion.at.Index()].occupant == a.id);
                if (a.destination())
                    CHECK(state.cells[a.destination()->Index()].occupant == a.id);
            }
        }
        CHECK(crossed == 3 && stats.conflicts > 0 &&
              state.passages[int(b.cell(b.point(low)).passage)].flow == 0);
    }
}
void movement() {
    auto b = fixture(3, 1, ".DE");
    auto s = Simulation::create(b, config(), frontier);
    CHECK(s);
    CHECK(s->step());
    const auto& a = s->agents()[0];
    CHECK(a.destination() && *a.destination() == VertexId(1));
    int time = (600 + a.traits.speed - 1) / a.traits.speed;
    CHECK(a.motion.transit->duration == time);
    CHECK(!s->schedule({0, EventType::Alarm, {}}));
    CHECK(!s->schedule({1, EventType::Smoke, VertexId(-1)}));
    CHECK(!s->schedule({1, EventType::CloseExit, VertexId(1)}));
    CHECK(s->schedule({1, EventType::Block, VertexId(1)}));
    CHECK(s->step());
    occupancy(*s);
    CHECK(!a.moving() && a.motion.at == VertexId(0) && !s->state().cells[1].occupant);
    CHECK(s->schedule({2, EventType::Unblock, VertexId(1)}));
    while (!s->finished()) {
        CHECK(s->step());
        occupancy(*s);
    }
    CHECK(s->rescued() == 1 && a.metrics.evacuationTick >= 2 + 2 * time);
    auto line = fixture(2, 1, ".E");
    auto run = Simulation::create(line, config(), reactive);
    CHECK(run);
    CHECK(run->schedule({0, EventType::Ignite, VertexId(0)}));
    while (!run->finished())
        CHECK(run->step());
    CHECK(run->rescued() == 1 && run->agents()[0].metrics.evacuationTick == (600 + run->agents()[0].traits.speed - 1) /
                                                                  run->agents()[0].traits.speed);
    int end = run->tick();
    CHECK(run->step() && run->tick() == end);
}
void conflicts() {
    auto b = fixture(4, 1, "...E");
    for (bool reverse : {false, true}) {
        WorldState world;
        CHECK(world.cells.Resize(4));
        DynamicArray<Agent> people;
        CHECK(people.Resize(2));
        for (int i = 0; i < 2; i++) {
            people[i].id = AgentId(i);
            people[i].motion.at = VertexId(i * 2);
            world.cells[i * 2].occupant = AgentId(i);
            CHECK(initializeKnowledge(b, people[i]));
        }
        auto c = config(2);
        Counters stats;
        Movement movement{b, c, world, people, stats, 0};
        DynamicArray<Intent> intents;
        for (int j = 0; j < 2; j++) {
            int id = reverse ? 1 - j : j;
            people[id].traits.speed = 100;
            CHECK(intents.Append({AgentId(id), VertexId(1), uint32_t(id + 1)}));
        }
        CHECK(movement.resolveIntents(intents));
        CHECK(people[1].destination() == VertexId(1) && !people[0].destination());
        CHECK(world.cells[2].occupant == AgentId(1) && world.cells[1].occupant == AgentId(1) &&
              stats.conflicts == 1);
    }
    for (bool obstruct : {false, true}) {
        auto c = config(2);
        WorldState world;
        CHECK(world.cells.Resize(4));
        DynamicArray<Agent> people;
        CHECK(people.Resize(2));
        Counters stats;
        for (int i = 0; i < 2; ++i) {
            auto& a = people[i];
            a.motion.at = VertexId(i);
            a.id = AgentId(i);
            a.traits.speed = 100;
            CHECK(initializeKnowledge(b, a));
            world.cells[i].occupant = AgentId(i);
        }
        world.cells[2].fire = obstruct;
        people[0].motion.blockedTicks = 4;
        people[0].traits.selfishness = 95;
        auto& victim = people[1];
        auto path = Path::Create(1);
        CHECK(path);
        victim.navigation.path = Move(*path);
        victim.navigation.cursor = 1;
        DynamicArray<Intent> intents;
        CHECK(intents.Append({AgentId(0), VertexId(1), 100}));
        CHECK(intents.Append({AgentId(1), VertexId(0), 0}));
        Movement movement{b, c, world, people, stats, 0};
        CHECK(movement.resolveIntents(intents));
        CHECK(!people[0].moving() && stats.attempts == 1 && stats.pushes == int(!obstruct));
        if (obstruct) {
            CHECK(!victim.destination() && world.cells[1].occupant == AgentId(1));
            continue;
        }
        CHECK(victim.destination() == VertexId(2) && victim.motion.at == VertexId(1) && victim.state == State::Stumble);
        CHECK(victim.navigation.path.vertices.GetCount() == 0 && world.cells[1].occupant == AgentId(1) &&
              world.cells[2].occupant == AgentId(1));
        while (victim.moving())
            CHECK(movement.advanceTransit(victim));
        CHECK(victim.motion.at == VertexId(2) && world.cells[1].occupant == std::nullopt && victim.motion.readyAt > 0);
        intents[0].target = VertexId(3);
        CHECK(!movement.resolveIntents(intents));
    }
}
void events() {
    auto b = fixture(9, 1, "E+.H.H.H.", Map::Evolution);
    auto c = config(4);
    c.map = Map::Evolution;
    c.capacity = 1;
    auto s = Simulation::create(b, c, frontier);
    CHECK(s);
    CHECK(s->schedule({0, EventType::CloseExit, VertexId(0)}));
    CHECK(s->schedule({0, EventType::OpenExit, VertexId(0)}));
    CHECK(s->step());
    CHECK(!s->state().cells[0].closed);
    for (int i = 1; i < 200; ++i) {
        CHECK(s->step());
        occupancy(*s);
    }
    CHECK(s->state().helicopter);
    int before = s->rescued();
    CHECK(s->step());
    CHECK(!s->state().helicopter && s->state().passengers == 1 && s->rescued() == before + 1);
    CHECK(s->step() && s->rescued() == before + 1);
    occupancy(*s);

    CHECK(!s->schedule({s->tick(), EventType::Spread, VertexId(0), 255}));

    auto corridor = fixture(9, 1, "E...D....");
    auto fireConfig = config();
    fireConfig.alarmTick = 200;
    auto fire = Simulation::create(corridor, fireConfig, reactive);
    CHECK(fire);
    CHECK(fire->schedule({0, EventType::Block, VertexId(4)}));
    CHECK(fire->schedule({0, EventType::Ignite, VertexId(3)}));
    while (fire->tick() <= 120) {
        CHECK(fire->step());
        occupancy(*fire);
        if (fire->tick() == 41) CHECK(fire->state().cells[2].fire && !fire->state().cells[1].fire);
    }
    CHECK(fire->state().cells[0].fire);
    CHECK(!fire->state().cells[4].fire && !fire->state().cells[5].smoke);
}
void incidents() {
    Layout layout;
    layout.width = 11;
    layout.height = layout.floors = 1;
    CHECK(layout.cells.Resize(11));
    layout.cells[5].tile = Tile::Door;
    layout.cells[3].sign = 0;
    layout.cells[10].tile = Tile::Exit;
    auto b = materialize(layout);
    CHECK(b);
    WorldState world;
    CHECK(world.initialize(*b));
    EventSchedule schedule;
    auto add = [&](Event e) { CHECK(schedule.add(*b, 0, e)); };
    add({0, EventType::Block, VertexId(5)});
    add({0, EventType::Smoke, VertexId(4), 4, 3, 60});
    add({0, EventType::DarkenFloor, VertexId(0)});
    add({0, EventType::DisableSign, VertexId(3)});
    add({0, EventType::AddObstacle, VertexId(2)});
    add({2, EventType::RestrictZone, VertexId(0), 2, 1, 15});
    add({6, EventType::RestrictZone, VertexId(1), 1, 1, 30});
    add({30, EventType::LightFloor, VertexId(1)});
    add({30, EventType::EnableSign, VertexId(3)});
    add({30, EventType::RemoveObstacle, VertexId(2)});

    for (int tick = 0; tick <= 100; ++tick) {
        while (auto event = schedule.takeDue(tick))
            CHECK(applyHazard(*b, world, schedule, *event));
        if (tick == 0) CHECK(world.darkFloors[0] && world.cells[3].signOff && impassable(world.cells[2]));
        if (tick == 8) {
            CHECK(world.cells[4].smoke == 3 && world.cells[3].smoke == 2);
            CHECK(!world.cells[5].smoke && !world.cells[6].smoke);
        }
        if (tick == 17) CHECK(world.cells[0].restrictedUntil == 36 && world.cells[2].restrictedUntil == 36);
        if (tick == 30) CHECK(!world.darkFloors[0] && !world.cells[3].signOff && impassable(world.cells[2]));
        if (tick == 36) CHECK(!impassable(world.cells[2]));
    }
    CHECK(!world.cells[3].smoke && !world.cells[4].smoke);
    CHECK(!applyHazard(*b, world, schedule, {0, EventType::CloseStairs, VertexId(0)}));
    CHECK(!applyHazard(*b, world, schedule, {0, EventType::DisableSign, VertexId(2)}));

    DynamicArray<Agent> people;
    CHECK(people.Resize(1));
    auto& agent = people[0];
    agent.motion.at = VertexId(1);
    auto cfg = config();
    cfg.vision = 6;
    cfg.fov = 360;
    CHECK(initializeKnowledge(*b, agent));
    CHECK(agent.knowledge.recall(VertexId(3)).signDirection == -1);
    CHECK(observe(*b, world.cells, people, agent, 0, cfg));
    CHECK(agent.knowledge.recall(VertexId(3)).signDirection == 0);
    const int light = agent.knowledge.visible.GetSize();
    world.cells[3].signOff = true;
    CHECK(observe(*b, world.cells, people, agent, 1, cfg));
    CHECK(agent.knowledge.recall(VertexId(3)).signDirection == -1);
    CHECK(observe(*b, world.cells, people, agent, 2, cfg, true));
    CHECK(agent.knowledge.visible.GetSize() < light);
}

void diagnostics() {
    auto building = fixture(12, 1, "...........E");
    auto cfg = config(4);
    cfg.limit = 200;
    auto scenario = Scenario::create(building, cfg);
    CHECK(scenario);
    auto plain = Simulation::create(*scenario, frontier);
    auto observed = Simulation::create(*scenario, frontier);
    CHECK(plain && observed);
    CHECK(observed->enableTelemetry() && observed->watchAgent(0));
    CHECK(!observed->watchAgent(4));
    for (int tick = 0; tick < cfg.limit; ++tick) {
        CHECK(plain->step() && observed->step());
        for (int i = 0; i < cfg.people; ++i) {
            const auto& left = plain->agents()[i];
            const auto& right = observed->agents()[i];
            CHECK(left.motion.at == right.motion.at && left.destination() == right.destination());
            CHECK(left.navigation.reason == right.navigation.reason && left.state == right.state);
        }
    }
    CHECK(csvRow(*plain, 0) == csvRow(*observed, 0));
    const auto& trace = observed->agentTrace();
    CHECK(trace.size > 1 && trace.search.kind == SearchKind::Dijkstra && trace.search.count > 0);
    CHECK(trace.search.target == VertexId(11) && trace.position(trace.size - 1) == VertexId(11));
    CHECK(observed->cellTelemetry()[11].evacuated == uint32_t(plain->rescued()));
    CHECK(plain->cellTelemetry().IsEmpty());
}

void scenario() {
    auto b = fixture(5, 1, ".DDDE");
    DynamicArray<Event> input;
    CHECK(input.Append({0, EventType::Block, VertexId(1)}));
    CHECK(input.Append({0, EventType::Unblock, VertexId(1)}));
    auto source = Scenario::create(b, config(), input);
    CHECK(source && source->population().GetSize() == 1);
    input[1].target = VertexId(0);
    CHECK(!Scenario::create(b, config(), input));

    auto a = Simulation::create(*source, reactive);
    auto f = Simulation::create(*source, frontier);
    CHECK(a && f && &a->layout().graph() == &f->layout().graph());
    CHECK(a->schedule({0, EventType::Block, VertexId(1)}));
    CHECK(a->schedule({0, EventType::Ignite, VertexId(3)}));
    CHECK(a->step() && f->step());
    CHECK(a->state().cells[1].closed && !f->state().cells[1].closed);
    CHECK(a->state().cells[3].fire && !f->state().cells[3].fire);
    bool spreadScheduled = false;
    for (int i = 0; i < a->script().GetSize(); ++i)
        spreadScheduled |= a->script()[i].type == EventType::Spread;
    CHECK(spreadScheduled);
    CHECK(f->script().GetSize() == 3 && source->schedule().entries().GetSize() == 3);

    auto replay = Simulation::create(*source, frontier);
    CHECK(replay && replay->tick() == 0 && !replay->state().alarm);
    CHECK(replay->step() && csvRow(*replay, 0) == csvRow(*f, 0));
    CHECK(replay->agents()[0].destination() == f->agents()[0].destination());
    auto moved = Move(*source);
    CHECK(!Simulation::create(*source, frontier) && Simulation::create(moved, frontier));

    WorldState world;
    EventSchedule schedule;
    CHECK(!applyHazard(b, world, schedule, {0, EventType::Smoke, VertexId(1)}));
    CHECK(world.initialize(b));
    CHECK(!applyHazard(b, world, schedule, {0, EventType::Block, VertexId(-1)}));
    CHECK(world.affected.IsEmpty());
}

void knowledge() {
    // Границы страниц и групп, включая неполную последнюю страницу рёбер.
    Layout layout;
    layout.width = 16386;
    layout.height = layout.floors = 1;
    CHECK(layout.cells.Resize(layout.width));
    layout.cells[layout.width - 1].tile = Tile::Exit;
    auto b = materialize(layout);
    CHECK(b);
    Knowledge k;
    CHECK(k.initialize(*b, false));
    for (int i : {0, 31, 32, 511, 512, 1023, 1024, 16383, 16384}) {
        CHECK(!k.knows(EdgeId(i)));
        CHECK(k.learnCell(VertexId(i)) && k.learnCell(VertexId(i + 1)));
        CHECK(k.learn(EdgeId(i)) && k.knows(EdgeId(i)));
        CHECK(k.visit(VertexId(i), i));
    }
    CHECK(k.exits == 1 && !k.knows(EdgeId(1)) && !k.knows(VertexId(1000)));
    CHECK(k.visitedAt(VertexId(31)) == 31 && k.visitedAt(VertexId(32)) == 32);
    CHECK(k.observedAt(VertexId(-1)) == Memory::never && k.visitedAt(VertexId(INT_MAX)) == Memory::never);
    CHECK(!k.visit(VertexId(0), Memory::never) && !k.block(VertexId(0), -1));
    CHECK(!k.inspect(VertexId(0), 16) && !k.avoid(VertexId(0), 65536));
    CHECK(k.inspect(VertexId(0), 2) && k.inspect(VertexId(0), 1) && k.recall(VertexId(0)).inspected == 3);
    CHECK(k.block(VertexId(0), 1) && !k.passable(VertexId(0), 300) && k.passable(VertexId(0), 301));
    CHECK(k.visible.Append(VertexId(0)));
    CHECK(k.initialize(*b, true) && k.visible.IsEmpty() && k.knows(VertexId(1000)));
    CHECK(k.visitedAt(VertexId(31)) == Memory::never && k.passable(VertexId(0), 1));
    CHECK(k.initialize(*b, false) && !k.knows(EdgeId(0)) && !k.knows(VertexId(0)) && !k.exits);
}

void strategy() {
    auto b = fixture(4, 1, "...E");
    Agent a;
    a.traits.familiarity = Familiarity::Stranger;
    a.motion.at = VertexId(0);
    CHECK(initializeKnowledge(b, a));
    Counters stats;
    SearchWorkspace search;
    const Strategy step{"Step", [](const Exploration&) -> Result<Plan> {
        return LocalStep{VertexId(1), EdgeId(0)};
    }};
    CHECK(!planRoute(a, step, true, 0, stats, search)); // Ребро существует только на полной карте.
    CHECK(a.navigation.path.vertices.IsEmpty() && !a.navigation.cursor);
    CHECK(a.knowledge.learnCell(VertexId(1)) && a.knowledge.learn(EdgeId(0)));
    CHECK(a.knowledge.avoid(VertexId(1), 5));
    CHECK(!planRoute(a, step, true, 4, stats, search));
    CHECK(planRoute(a, step, true, 5, stats, search));
    CHECK(a.navigation.path.edges.GetCount() == 1 && a.navigation.cursor == 1);
    a.navigation.clear();
    const Strategy path{"Path", [](const Exploration& input) -> Result<Plan> {
        auto p = Path::Create(2);
        if (!p) return std::unexpected(p.error());
        p->vertices[0] = input.at;
        p->vertices[1] = VertexId(1);
        p->vertices[2] = VertexId(2);
        p->edges[0] = EdgeId(0);
        p->edges[1] = EdgeId(1);
        return p;
    }};
    CHECK(!planRoute(a, path, true, 6, stats, search));
    CHECK(a.knowledge.learnCell(VertexId(2), true, 7) && a.knowledge.learn(EdgeId(1)));
    CHECK(!planRoute(a, path, true, 7, stats, search));
    CHECK(a.navigation.path.vertices.IsEmpty() && !a.navigation.cursor);
    CHECK(planRoute(a, path, true, 307, stats, search));
    CHECK(a.navigation.path.edges.GetCount() == 2 && stats.bfs == 0 && stats.dijkstra == 0);
}

void experiment() {
    auto b = generate(Map::Bunker, 17);
    CHECK(b);
    auto c = config(60);
    c.map = Map::Bunker;
    c.employees = 30;
    c.visitors = 30;
    c.hazards = true;
    c.alarmTick = 20;
    c.selfish = 100;
    c.limit = 600;
    auto shared = Scenario::create(*b, c);
    CHECK(shared);
    auto a = Simulation::create(*shared, reactive), f = Simulation::create(*shared, frontier),
         replay = Simulation::create(*b, c, frontier);
    CHECK(a && f && replay);
    auto less = c;
    less.people = 5;
    auto small = Simulation::create(*b, less, reactive);
    CHECK(small);
    CHECK(small->script().GetSize() == a->script().GetSize());
    for (int i = 0; i < a->script().GetSize(); ++i) {
        auto x = a->script()[i], y = small->script()[i];
        CHECK(x.tick == y.tick && x.type == y.type && x.target == y.target);
    }
    for (int tick = 0; tick < c.limit; ++tick) {
        if (tick <= c.alarmTick)
            for (int i = 0; i < c.people; ++i) {
                CHECK(a->agents()[i].motion.at == f->agents()[i].motion.at && a->agents()[i].destination() == f->agents()[i].destination());
                CHECK(a->agents()[i].traits.speed == f->agents()[i].traits.speed);
            }
        CHECK(a->step() && f->step() && replay->step());
        occupancy(*a);
        occupancy(*f);
        CHECK(f->rescued() == replay->rescued());
        for (int i = 0; i < c.people; ++i)
            CHECK(f->agents()[i].motion.at == replay->agents()[i].motion.at && f->agents()[i].destination() == replay->agents()[i].destination());
    }
    CHECK(csvRow(*f, 0) == csvRow(*replay, 0));
    CHECK(f->counters().bfs > 0 && a->counters().bfs == 0);
    CHECK(f->counters().pushes + a->counters().pushes > 0 && f->counters().attempts >= f->counters().pushes);
    CHECK(measure(*f).active + measure(*f).evacuated == c.people);
    if (f->rescued() < c.people)
        CHECK(csvRow(*f, 0).find(",0,,") != std::string::npos);
}
} // namespace
int main(int argc, char** argv) {
    if (argc != 2)
        return 2;
    struct Test {
        const char* name;
        void (*run)();
    };
    for (auto t : {Test{"integration", integration}, Test{"generation", generation}, Test{"stairs", stairs},
                   Test{"evacuation", evacuation}, Test{"perception", perception}, Test{"routing", routing},
                   Test{"movement", movement}, Test{"contracts", contracts}, Test{"conflicts", conflicts}, Test{"events", events},
                   Test{"incidents", incidents}, Test{"diagnostics", diagnostics}, Test{"scenario", scenario}, Test{"knowledge", knowledge}, Test{"strategy", strategy},
                   Test{"experiment", experiment}}) {
        if (std::string_view(argv[1]) == t.name) {
            t.run();
            return 0;
        }
    }
    return 2;
}
