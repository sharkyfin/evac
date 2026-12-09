#include <array>
#include "experiment.hpp"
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
Building fixture(int w, int h, const char* tiles) {
    Building b;
    b.width = w;
    b.height = h;
    b.floors = 1;
    CHECK(b.cells.Resize(w * h));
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
        b.cells[i].tile = t;
    }
    auto built = materialize(Move(b));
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
    CHECK(!BFS(graph, VertexId(-1)));
    CHECK(!materialize({}));
}
void generation() {
    for (auto map : {Map::Hospital, Map::Bunker, Map::Evolution})
        for (uint32_t seed : {1, 42, 809}) {
            auto b = generate(map, seed), same = generate(map, seed);
            CHECK(b && same && b->graph.VertexCount() == same->graph.VertexCount());
            CHECK(b->width == (map == Map::Hospital ? 100 : 80));
            CHECK(b->height == (map == Map::Hospital ? 70 : map == Map::Bunker ? 60 : 80));
            CHECK(b->floors == (map == Map::Hospital ? 3 : map == Map::Bunker ? 4 : 8));
            int scanned = 0;
            CHECK(b->graph.ForEachEdge([&](EdgeId e, VertexId v, VertexId n) -> Status {
                Point a = b->point(v), z = b->point(n);
                CHECK(std::abs(a.x - z.x) + std::abs(a.y - z.y) == 1 && std::abs(b->climb(a, z)) <= 2);
                CHECK(!solid(b->tile(v)) && !solid(b->tile(n)));
                if (a.floor != z.floor)
                    CHECK(stair(b->tile(v)) && stair(b->tile(n)) && std::abs(b->climb(a, z)) == 1);
                auto weight = b->graph.EdgeData(e);
                CHECK(weight && **weight > 0);
                ++scanned;
                return {};
            }));
            CHECK(scanned == b->graph.EdgeCount());
            for (int i = 0; i < b->cells.GetSize(); ++i)
                CHECK(b->cells[i].tile == same->cells[i].tile && b->cells[i].vertex == same->cells[i].vertex);
        }
    CHECK(!generate(Map(3), 1));
    auto b = fixture(2, 1, ".E");
    auto c = config(0);
    CHECK(!Simulation::create(b, c, Strategy::Reactive));
    c.people = 2;
    CHECK(!Simulation::create(b, c, Strategy::Reactive));
    c.people = 1;
    c.fov = -1;
    CHECK(!validate(c));
}
void stairs() {
    for (auto map : {Map::Hospital, Map::Bunker, Map::Evolution}) {
        auto building = generate(map, 42);
        CHECK(building);
        const auto& b = *building;
        CHECK(b.wells.GetSize() == 4);
        for (int i = 0; i < b.wells.GetSize(); ++i)
            for (int floor = 0; floor + 1 < b.floors; ++floor) {
                const auto& well = b.wells[i];
                auto low = b.cell(well.at(-1, 0, floor)).vertex,
                     high = b.cell(well.at(1, 0, floor + 1)).vertex;
                auto tree = DijkstraHeap(b.graph, low, [](int value) { return value; });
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
                        CHECK(b.graph.ForEachOutgoing(route->vertices[j - 1],
                                                      [&](VertexId n, EdgeId) -> Status {
                                                          CHECK(stair(b.tile(n)));
                                                          ++degree;
                                                          return {};
                                                      }));
                        CHECK(degree == 2); // Нельзя войти в марш сбоку или перейти через ограждение.
                    }
                }
                // На верхнем этаже окно в перекрытии свободно от мебели и горизонтального пути.
                CHECK(b.cell(well.at(-1, 2, b.floors - 1)).tile == Tile::Shaft);
                if (i || floor)
                    continue;
                for (bool descend : {false, true}) {
                    WorldState world;
                    CHECK(world.cells.Resize(b.graph.VertexCount()));
                    DynamicArray<Agent> people;
                    CHECK(people.Resize(1));
                    auto& a = people[0];
                    a.at = descend ? high : low;
                    a.traits.speed = 100;
                    CHECK(initializeKnowledge(b, a));
                    world.cells[a.at.Index()].occupant = a.id;
                    Config c;
                    Counters stats;
                    Movement move{b, c, world, people, stats, 0};
                    for (int j = 1; j < route->vertices.GetCount(); ++j) {
                        auto target = route->vertices[descend ? route->vertices.GetCount() - 1 - j : j];
                        DynamicArray<Intent> intents;
                        CHECK(intents.Append({a.id, target, 1}));
                        CHECK(move.resolve(intents));
                        CHECK(a.to == target && a.duration == b.cost(b.point(a.at), b.point(target)));
                        auto source = a.at;
                        while (a.to) {
                            CHECK(world.cells[source.Index()].occupant == a.id);
                            move.advance(a);
                        }
                        CHECK(a.at == target && !world.cells[source.Index()].occupant);
                    }
                    CHECK(a.distance == 116 && a.at == (descend ? low : high));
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
    CHECK(world.Resize(b.graph.VertexCount()));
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
    agent.at = b.cell({0, 2, 0}).vertex;
    CHECK(initializeKnowledge(b, agent));
    CHECK(agent.knowledge.exits == 0);
    auto c = config();
    CHECK(observe(b, world, people, agent, 1, c));
    CHECK(agent.knowledge.nodes[door.Index()].forbidden);
    world[door.Index()].closed = false;
    agent.heading = 2;
    CHECK(observe(b, world, people, agent, 2, c));
    CHECK(agent.knowledge.nodes[door.Index()].forbidden);
    agent.heading = 0;
    CHECK(observe(b, world, people, agent, 3, c));
    CHECK(!agent.knowledge.nodes[door.Index()].forbidden);
    c.vision = 2;
    CHECK(observe(b, world, people, agent, 4, c));
    int clear = agent.knowledge.visible.GetSize();
    world[agent.at.Index()].smoke = true;
    CHECK(observe(b, world, people, agent, 5, c));
    CHECK(agent.knowledge.visible.GetSize() < clear);
}
void routing() {
    auto b = fixture(6, 1, "E..D.E");
    Agent a;
    a.at = VertexId(1);
    CHECK(initializeKnowledge(b, a));
    Counters counts;
    KnownGraph view(b.graph, a.knowledge);
    CHECK(decide(view, a, Strategy::Frontier, true, 0, counts));
    CHECK(a.path.vertices.GetCount() == 2 && a.path.vertices[1] == VertexId(0));
    a.knowledge.nodes[0].forbidden = true;
    a.knowledge.nodes[0].exit = false;
    CHECK(decide(view, a, Strategy::Frontier, true, 1, counts));
    CHECK(a.path.vertices.GetCount() == 5 && a.path.vertices[4] == VertexId(5));
    a.knowledge.nodes[2].forbidden = true;
    CHECK(decide(view, a, Strategy::Reactive, true, 2, counts));
    CHECK(a.path.vertices.GetCount() == 0);
    Agent stranger;
    stranger.at = VertexId(1);
    stranger.traits.familiarity = Familiarity::Stranger;
    CHECK(initializeKnowledge(b, stranger));
    KnownGraph local(b.graph, stranger.knowledge);
    auto reached = BFS(local, stranger.at);
    CHECK(reached && reached->order.GetCount() == 1 && !local.EdgeData(EdgeId(0)));
    // Обеим политикам известен один и тот же коридор. Frontier планирует до дальнего
    // непросмотренного поворота, Reactive выбирает ровно один соседний шаг.
    for (int i = 0; i < 4; i++) {
        auto& m = stranger.knowledge.nodes[i];
        m.known = true;
        m.inspected = i == 3 ? 7 : 15;
    }
    for (int i = 0; i < 3; i++)
        stranger.knowledge.learn(EdgeId(i));
    CHECK(decide(local, stranger, Strategy::Reactive, true, 3, counts));
    CHECK(stranger.path.edges.GetCount() == 1);
    stranger.forgetRoute();
    CHECK(decide(local, stranger, Strategy::Frontier, true, 3, counts));
    CHECK(stranger.path.vertices.GetCount() == 3 && stranger.path.vertices[2] == VertexId(3));
    stranger.forgetRoute();
    stranger.knowledge.nodes[3].inspected = 15;
    CHECK(decide(local, stranger, Strategy::Frontier, true, 4, counts));
    CHECK(stranger.path.vertices.GetCount() == 0);
}
void occupancy(const Simulation& s) {
    int reservations = 0;
    for (int i = 0; i < s.state().cells.GetSize(); i++)
        reservations += s.state().cells[i].occupant.has_value();
    int expected = 0;
    for (int i = 0; i < s.agents().GetSize(); i++) {
        const auto& a = s.agents()[i];
        if (a.released >= 0)
            continue;
        CHECK(s.state().cells[a.at.Index()].occupant == AgentId(i));
        ++expected;
        if (a.to) {
            CHECK(*a.to != a.at);
            CHECK(s.state().cells[a.to->Index()].occupant == AgentId(i));
            ++expected;
        }
    }
    CHECK(reservations == expected);
}
// Два коридора с единственной общей лестницей. Нет указателей, спавн
// только в дальнем конце исходного этажа, выход на противоположном.
Building stairFixture(bool down) {
    auto source = generate(Map::Hospital, 7);
    CHECK(source);
    Building layout;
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
                const auto& part = source->cell(source->wells[0].at(lane, d, f));
                auto& c = layout.cells[layout.index(well.at(lane, d, f))];
                if (d == 0)
                    continue;
                c.tile = f ? Tile::Shaft : part.tile;
                c.rise = f ? 0 : part.rise;
            }
        layout.cells[layout.index(well.at(f ? 1 : -1, 0, f))].tile = Tile::Stair;
    }
    layout.cells[layout.index({12, 1, int(!down)})].tile = Tile::Exit;
    auto built = materialize(Move(layout));
    CHECK(built);
    return Move(*built);
}
void evacuation() {
    for (bool down : {false, true}) {
        auto b = stairFixture(down);
        const auto& well = b.wells[0];
        const auto low = b.cell(well.at(-1, 0, 0)).vertex, high = b.cell(well.at(1, 0, 1)).vertex;
        for (auto policy : {Strategy::Reactive, Strategy::Frontier})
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
                    CHECK(!a.knowledge.nodes[low.Index()].known && !a.knowledge.nodes[high.Index()].known);
                    CHECK(a.knowledge.exits == 0);
                }
                int steps = 0, changes = 0;
                while (!s->finished()) {
                    auto old = a.at;
                    CHECK(s->step());
                    occupancy(*s);
                    if (a.at == old)
                        continue;
                    steps += b.tile(a.at) == Tile::Flight;
                    changes += b.point(old).floor != b.point(a.at).floor;
                    CHECK(std::abs(b.climb(b.point(old), b.point(a.at))) <= 2);
                    CHECK(a.knowledge.nodes[a.at.Index()].visited != Memory::never);
                }
                CHECK(s->rescued() == 1 && changes == 1 && steps == 13);
                CHECK(a.knowledge.nodes[low.Index()].known && a.knowledge.nodes[high.Index()].known);
                CHECK(b.point(a.at).level() == int(!down) && b.tile(a.at) == Tile::Exit);
            }
        for (auto policy : {Strategy::Reactive, Strategy::Frontier}) {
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
                    onStairs += b.tile(s->agents()[i].at) == Tile::Flight;
                if (onStairs > peak)
                    peak = onStairs;
            }
            CHECK(s->rescued() == c.people && peak > 1);
        }
        // Оба порога одновременно запрашивают вход. Встречный агент
        // отступает, дожидается выхода первого и проходит в обратную сторону.
        WorldState state;
        state.alarm = true;
        CHECK(state.cells.Resize(b.graph.VertexCount()));
        DynamicArray<Agent> people;
        CHECK(people.Resize(2));
        auto c = config(2);
        Counters stats;
        Movement movement{b, c, state, people, stats, 0};
        for (int i = 0; i < 2; ++i) {
            auto& a = people[i];
            a.id = AgentId(i);
            a.at = i ? high : low;
            a.traits.speed = 120;
            CHECK(initializeKnowledge(b, a));
            state.cells[a.at.Index()].occupant = a.id;
        }
        int crossed = 0;
        for (; movement.clock < 600 && crossed != 3; ++movement.clock) {
            DynamicArray<Intent> intents;
            for (int i = 0; i < 2; ++i) {
                auto& a = people[i];
                movement.advance(a);
                if (a.moving())
                    continue;
                if (a.at == (i ? low : high))
                    crossed |= 1 << i;
                if (crossed & (1 << i)) {
                    if (b.tile(a.at) == Tile::Stair) {
                        auto exit = b.cell(well.at(0, 0, i ? 0 : 1)).vertex;
                        if (state.cells[exit.Index()].occupant)
                            exit = b.cell(well.at(i ? -2 : 2, 0, i ? 0 : 1)).vertex;
                        CHECK(intents.Append({a.id, exit, 10}));
                    }
                    continue;
                }
                CHECK(observe(b, state.cells, people, a, movement.clock, c));
                if (b.tile(a.at) == Tile::Flight) {
                    KnownGraph g(b.graph, a.knowledge, movement.clock);
                    CHECK(decide(g, a, Strategy::Frontier, true, movement.clock, stats));
                    CHECK(a.cursor < a.path.vertices.GetCount());
                    CHECK(intents.Append({a.id, a.path.vertices[a.cursor], 5}));
                } else {
                    auto target = b.tile(a.at) == Tile::Stair ? b.cell(well.at(i ? 1 : -1, 1, 0)).vertex
                                                              : (i ? high : low);
                    CHECK(intents.Append({a.id, target, uint32_t(i == int(down) ? 2 : 1)}));
                }
            }
            CHECK(movement.resolve(intents));
            CHECK(people[0].at != people[1].at);
            for (int i = 0; i < 2; ++i) {
                const auto& a = people[i];
                CHECK(state.cells[a.at.Index()].occupant == a.id);
                if (a.to)
                    CHECK(state.cells[a.to->Index()].occupant == a.id);
            }
        }
        CHECK(crossed == 3 && stats.conflicts > 0 &&
              state.cells[b.cell(b.point(low)).passage.Index()].flow == 0);
    }
}
void movement() {
    auto b = fixture(3, 1, ".DE");
    auto s = Simulation::create(b, config(), Strategy::Frontier);
    CHECK(s);
    CHECK(s->step());
    const auto& a = s->agents()[0];
    CHECK(a.to && *a.to == VertexId(1));
    int time = (600 + a.traits.speed - 1) / a.traits.speed;
    CHECK(a.duration == time);
    CHECK(!s->schedule({0, EventType::Alarm, {}}));
    CHECK(!s->schedule({1, EventType::Smoke, VertexId(-1)}));
    CHECK(!s->schedule({1, EventType::CloseExit, VertexId(1)}));
    CHECK(s->schedule({1, EventType::Block, VertexId(1)}));
    CHECK(s->step());
    occupancy(*s);
    CHECK(!a.moving() && a.at == VertexId(0) && !s->state().cells[1].occupant);
    CHECK(s->schedule({2, EventType::Unblock, VertexId(1)}));
    while (!s->finished()) {
        CHECK(s->step());
        occupancy(*s);
    }
    CHECK(s->rescued() == 1 && a.released >= 2 + 2 * time);
    auto line = fixture(2, 1, ".E");
    auto run = Simulation::create(line, config(), Strategy::Reactive);
    CHECK(run);
    CHECK(run->schedule({0, EventType::Ignite, VertexId(0)}));
    while (!run->finished())
        CHECK(run->step());
    CHECK(run->rescued() == 1 && run->agents()[0].released == (600 + run->agents()[0].traits.speed - 1) /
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
            people[i].at = VertexId(i * 2);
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
        CHECK(movement.resolve(intents));
        CHECK(people[1].to == VertexId(1) && !people[0].to);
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
            a.at = VertexId(i);
            a.id = AgentId(i);
            a.traits.speed = 100;
            CHECK(initializeKnowledge(b, a));
            world.cells[i].occupant = AgentId(i);
        }
        world.cells[2].fire = obstruct;
        people[0].wait = 4;
        people[0].traits.selfishness = 95;
        auto& victim = people[1];
        auto path = Path::Create(1);
        CHECK(path);
        victim.path = Move(*path);
        victim.cursor = 1;
        DynamicArray<Intent> intents;
        CHECK(intents.Append({AgentId(0), VertexId(1), 100}));
        CHECK(intents.Append({AgentId(1), VertexId(0), 0}));
        Movement movement{b, c, world, people, stats, 0};
        CHECK(movement.resolve(intents));
        CHECK(!people[0].moving() && stats.attempts == 1 && stats.pushes == int(!obstruct));
        if (obstruct) {
            CHECK(!victim.to && world.cells[1].occupant == AgentId(1));
            continue;
        }
        CHECK(victim.to == VertexId(2) && victim.at == VertexId(1) && victim.state == State::Stumble);
        CHECK(victim.path.vertices.GetCount() == 0 && world.cells[1].occupant == AgentId(1) &&
              world.cells[2].occupant == AgentId(1));
        while (victim.moving())
            movement.advance(victim);
        CHECK(victim.at == VertexId(2) && world.cells[1].occupant == std::nullopt && victim.ready > 0);
        intents[0].target = VertexId(3);
        CHECK(!movement.resolve(intents));
    }
}
void events() {
    auto b = fixture(9, 1, "E+.H.H.H.");
    auto c = config(4);
    c.map = Map::Evolution;
    b.map = c.map;
    c.capacity = 1;
    auto s = Simulation::create(b, c, Strategy::Frontier);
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
    auto a = Simulation::create(*b, c, Strategy::Reactive), f = Simulation::create(*b, c, Strategy::Frontier),
         replay = Simulation::create(*b, c, Strategy::Frontier);
    CHECK(a && f && replay);
    auto less = c;
    less.people = 5;
    auto small = Simulation::create(*b, less, Strategy::Reactive);
    CHECK(small);
    CHECK(small->script().GetSize() == a->script().GetSize());
    for (int i = 0; i < a->script().GetSize(); ++i) {
        auto x = a->script()[i], y = small->script()[i];
        CHECK(x.tick == y.tick && x.type == y.type && x.target == y.target);
    }
    for (int tick = 0; tick < c.limit; ++tick) {
        if (tick <= c.alarmTick)
            for (int i = 0; i < c.people; ++i) {
                CHECK(a->agents()[i].at == f->agents()[i].at && a->agents()[i].to == f->agents()[i].to);
                CHECK(a->agents()[i].traits.speed == f->agents()[i].traits.speed);
            }
        CHECK(a->step() && f->step() && replay->step());
        occupancy(*a);
        occupancy(*f);
        CHECK(f->rescued() == replay->rescued());
        for (int i = 0; i < c.people; ++i)
            CHECK(f->agents()[i].at == replay->agents()[i].at && f->agents()[i].to == replay->agents()[i].to);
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
                   Test{"movement", movement}, Test{"conflicts", conflicts}, Test{"events", events},
                   Test{"experiment", experiment}}) {
        if (std::string_view(argv[1]) == t.name) {
            t.run();
            return 0;
        }
    }
    return 2;
}
