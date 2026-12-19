#include <array>
#include "app/experiment.hpp"
#include "core/decision.hpp"
#include "core/generation.hpp"
#include "core/perception.hpp"
#include "libs/algorithms/ShortestPath.hpp"
#include "libs/algorithms/Traversal.hpp"
#include <gtest/gtest.h>
#include <climits>
#include <cmath>
#include <cstdlib>
#include <set>
#include <sstream>
#include <vector>

static Result<Building> fixture(int w, int h, const char* tiles, Map map = Map::Hospital) {
    Layout layout;
    layout.map = map;
    layout.width = w;
    layout.height = h;
    layout.floors = 1;
    if (auto sized = layout.cells.Resize(w * h); !sized) return std::unexpected(sized.error());
    for (int i = 0; i < w * h; ++i) {
        auto& tile = layout.cells[i].tile;
        switch (tiles[i]) {
        case '#': tile = Tile::Wall; break;
        case 'E': tile = Tile::Exit; break;
        case 'D': tile = Tile::Door; break;
        case 'H': tile = Tile::Pad; break;
        case 'G': tile = Tile::Glass; break;
        case 'b': tile = Tile::Bed; break;
        case 'C': tile = Tile::Cabinet; break;
        }
    }
    return materialize(layout);
}
static Config config(int count = 1) {
    Config c;
    c.map = Map::Hospital;
    c.people = count;
    c.alarmTick = 0;
    c.profiles = standardMix(100, 0);
    c.hazards = false;
    return c;
}
TEST(GraphAlgorithms, UndirectedPathsAndClone) {
    UndirectedGraph<int, int> graph;
    for (int i = 0; i < 4; i++)
        ASSERT_TRUE(graph.AddVertex(i));
    for (auto e : {std::array{0, 1, 7}, std::array{0, 2, 2}, std::array{2, 1, 1}})
        ASSERT_TRUE(graph.AddEdge(VertexId(e[0]), VertexId(e[1]), e[2]));
    auto weight = [](int x) { return x; };
    auto heap = DijkstraHeap(graph, VertexId(0), weight);
    ASSERT_TRUE(heap) << heap.error().message;
    EXPECT_TRUE(heap->distance[1].known);
    EXPECT_EQ(heap->distance[1].value, 3);
    EXPECT_FALSE(heap->distance[3].known);
    auto path = RestorePath(*heap, VertexId(1));
    ASSERT_TRUE(path && path->vertices.GetCount() == 3 && path->vertices[1] == VertexId(2));
    auto copy = graph.Clone();
    ASSERT_TRUE(copy && copy->AddEdge(VertexId(1), VertexId(3), 1));
    auto throughCopy = BFS(*copy, VertexId(3));
    auto original = BFS(graph, VertexId(3));
    ASSERT_TRUE(throughCopy && throughCopy->order.GetCount() == 4);
    ASSERT_TRUE(original && original->order.GetCount() == 1 && graph.EdgeCount() == 3);
    ASSERT_TRUE(!BFS(graph, VertexId(-1)));
    ASSERT_TRUE(!materialize({}));
}
TEST(GraphAlgorithms, ReportsDistanceOverflow) {
    DirectedGraph<int, int> graph;
    for (int i = 0; i < 3; ++i) ASSERT_TRUE(graph.AddVertex(i));
    ASSERT_TRUE(graph.AddEdge(VertexId(0), VertexId(1), INT_MAX));
    ASSERT_TRUE(graph.AddEdge(VertexId(1), VertexId(2), 1));

    const auto weight = [](int cost) { return cost; };
    const auto heap = DijkstraHeap(graph, VertexId(0), weight);
    ASSERT_FALSE(heap.has_value());
    EXPECT_EQ(heap.error().code, ErrorCode::Overflow);
}

TEST(GraphAlgorithms, DirectedCloneAndReusableSearch) {
    DirectedGraph<int, int> graph;
    for (int i = 0; i < 5; ++i) ASSERT_TRUE(graph.AddVertex(i));
    ASSERT_TRUE(graph.AddEdge(VertexId(0), VertexId(1), 4));
    ASSERT_TRUE(graph.AddEdge(VertexId(0), VertexId(2), 1));
    ASSERT_TRUE(graph.AddEdge(VertexId(2), VertexId(1), 2));
    ASSERT_TRUE(graph.AddEdge(VertexId(2), VertexId(3), 9));
    ASSERT_TRUE(graph.AddEdge(VertexId(3), VertexId(3), 1));
    auto clone = graph.Clone();
    ASSERT_TRUE(clone);
    int edges = 0;
    ASSERT_TRUE(clone->ForEachOutgoing(VertexId(0), [&](VertexId, EdgeId e) -> Status {
        EXPECT_EQ(e, EdgeId(edges));
        ++edges;
        return {};
    }));
    ASSERT_TRUE(edges == 2);
    ASSERT_TRUE(clone->ForEachOutgoing(VertexId(3), [&](VertexId neighbor, EdgeId e) -> Status {
        auto ends = clone->Endpoints(e);
        EXPECT_TRUE(ends && (**ends).from == neighbor && (**ends).to == neighbor);
        ++edges;
        return {};
    }));
    ASSERT_TRUE(edges == 3);
    const auto weight = [](int cost) { return cost; };
    BfsWorkspace bfs;
    DijkstraWorkspace<int> dijkstra;
    // -1 обозначает недостижимую вершину. Эталонные расстояния рассчитаны вручную.
    constexpr int starts[]{0, 4, 2, 0};
    constexpr int distances[][5]{{0, 3, 1, 10, -1}, {-1, -1, -1, -1, 0},
                                 {-1, 2, 0, 9, -1}, {0, 3, 1, 10, -1}};
    for (int i = 0; i < 4; ++i) {
        const int start = starts[i];
        auto heap = DijkstraHeap(graph, VertexId(start), weight);
        ASSERT_TRUE(heap) << heap.error().message;
        for (int target = 0; target < graph.VertexCount(); ++target) {
            const int expected = distances[i][target];
            EXPECT_EQ(heap->distance[target].known, expected >= 0);
            if (expected >= 0) EXPECT_EQ(heap->distance[target].value, expected);
        }
        const auto goal = [](VertexId v) { return v == VertexId(1); };
        auto route = dijkstra.Nearest(graph, VertexId(start), weight, goal, IgnoreSettledVertex{});
        ASSERT_TRUE(route && route->vertices.GetCount() == (start == 4 ? 0 : start == 2 ? 2 : 3));
        ASSERT_TRUE(bfs.Search(graph, VertexId(start), goal));
        auto hops = bfs.Route(VertexId(1), graph.EdgeCount());
        ASSERT_TRUE(hops && hops->vertices.GetCount() == (start == 4 ? 0 : 2));
        if (start == 0) ASSERT_TRUE(route->vertices[1] == VertexId(2) && hops->vertices[1] == VertexId(1));
    }
    auto pinned = dijkstra.Nearest(graph, VertexId(0), weight,
                                   [](VertexId v) { return v == VertexId(1); }, IgnoreSettledVertex{});
    DirectedGraph<int, int> empty;
    ASSERT_TRUE(empty.AddVertex(0));
    ASSERT_TRUE(bfs.Search(empty, VertexId(0), NeverStop{}));
    auto noPath = bfs.Route(VertexId(1), 0);
    ASSERT_TRUE(!noPath && noPath.error().code == ErrorCode::OutOfRange);
    auto shortPath = dijkstra.Nearest(empty, VertexId(0), weight,
                                      [](VertexId) { return true; }, IgnoreSettledVertex{});
    ASSERT_TRUE(shortPath && shortPath->vertices.GetCount() == 1 && pinned && pinned->vertices.GetCount() == 3);
    ASSERT_TRUE(!graph.AddEdge(VertexId(-1), VertexId(0), 1));
    ASSERT_TRUE(!bfs.Search(empty, VertexId(INT_MAX), NeverStop{}));

}

TEST(Sequence, CopiesEmptyAndPopulatedCollectibles) {
    ArraySequence<int> values;
    auto none = ArraySequence<int>::From(values);
    ASSERT_TRUE(none && none->IsEmpty());
    ASSERT_TRUE(values.Append(3) && values.Append(6));
    auto copy = ArraySequence<int>::From(values);
    ASSERT_TRUE(copy && copy->GetCount() == 2 && (*copy)[0] == 3 && (*copy)[1] == 6);

}

TEST(Building, MaterializesAnOwnedValidLayout) {
    Layout plan{Map::Hospital, 3, 1, 1, {}, {}};
    ASSERT_TRUE(plan.cells.Resize(3));
    plan.cells[2].tile = Tile::Exit;
    auto frozen = materialize(plan);
    ASSERT_TRUE(frozen);
    plan.cells[0].tile = Tile::Wall;
    ASSERT_TRUE(frozen->cell({0, 0, 0}).tile == Tile::Floor);
    plan.cells[0].tile = Tile::Flight;
    ASSERT_TRUE(!materialize(plan));

}

TEST(Building, SimulationKeepsSharedTopologyAfterScenarioDestruction) {
    auto sim = []() -> Result<Simulation> {
        auto building = fixture(3, 1, ".DE");
        if (!building) return std::unexpected(building.error());
        auto scenario = Scenario::create(*building, config());
        if (!scenario) return std::unexpected(scenario.error());
        return Simulation::create(*scenario);
    }();
    ASSERT_TRUE(sim) << sim.error().message;
    EXPECT_EQ(sim->layout().graph().VertexCount(), 3);
    while (!sim->agents()[0].moving() && sim->tick() < 25) ASSERT_TRUE(sim->step());
    EXPECT_EQ(sim->agents()[0].destination(), VertexId(1));
}

TEST(Simulation, RejectedEventPreservesTheCurrentRun) {
    auto building = fixture(4, 1, "...E");
    ASSERT_TRUE(building);
    auto sim = Simulation::create(*building, config());
    ASSERT_TRUE(sim);
    const int scheduled = sim->script().GetSize();
    auto invalid = sim->schedule({0, EventType::Smoke, VertexId(-1)});
    ASSERT_FALSE(invalid);
    EXPECT_EQ(invalid.error().code, ErrorCode::OutOfRange);
    EXPECT_TRUE(sim->status());
    EXPECT_EQ(sim->script().GetSize(), scheduled);
    ASSERT_TRUE(sim->step());
    EXPECT_EQ(sim->tick(), 1);
}
class BuildingMapTest : public ::testing::TestWithParam<Map> {};

TEST_P(BuildingMapTest, GeneratesDeterministicTopology) {
    const Map map = GetParam();
    for (uint32_t seed : {1, 42, 809}) {
        SCOPED_TRACE(::testing::Message() << "seed=" << seed);
        auto b = generate(map, seed), same = generate(map, seed);
        ASSERT_TRUE(b) << b.error().message;
        ASSERT_TRUE(same) << same.error().message;
        ASSERT_EQ(b->graph().VertexCount(), same->graph().VertexCount());
        EXPECT_EQ(b->width(), map == Map::Hospital ? 100 : 80);
        EXPECT_EQ(b->height(), map == Map::Hospital ? 70 : map == Map::Bunker ? 60 : 80);
        EXPECT_EQ(b->floors(), map == Map::Hospital ? 3 : map == Map::Bunker ? 5 : 9);
        int scanned = 0;
        ASSERT_TRUE(b->graph().ForEachEdge([&](EdgeId e, VertexId v, VertexId n) -> Status {
            Point a = b->point(v), z = b->point(n);
            EXPECT_EQ(std::abs(a.x - z.x) + std::abs(a.y - z.y), 1);
            EXPECT_LE(std::abs(b->climb(a, z)), 2);
            EXPECT_FALSE(solid(b->tile(v)));
            EXPECT_FALSE(solid(b->tile(n)));
            if (a.floor != z.floor)
                EXPECT_TRUE(stair(b->tile(v)) && stair(b->tile(n)) && std::abs(b->climb(a, z)) == 1);
            auto weight = b->graph().EdgeData(e);
            EXPECT_TRUE(weight && **weight > 0);
            ++scanned;
            return {};
        }));
        EXPECT_EQ(scanned, b->graph().EdgeCount());
        ASSERT_EQ(b->cells().GetSize(), same->cells().GetSize());
        for (int i = 0; i < b->cells().GetSize(); ++i)
            ASSERT_TRUE(b->cells()[i].tile == same->cells()[i].tile && b->cells()[i].vertex == same->cells()[i].vertex);
    }
}

TEST(Scenario, RejectsInvalidConfiguration) {
    ASSERT_TRUE(!generate(Map(3), 1));
    auto fixtureResult = fixture(2, 1, ".E");
    ASSERT_TRUE(fixtureResult) << fixtureResult.error().message;
    const auto& b = *fixtureResult;
    auto c = config(0);
    ASSERT_TRUE(!Simulation::create(b, c));
    c.people = 2;
    ASSERT_TRUE(!Simulation::create(b, c));
    c.people = 1;
    c.fov = -1;
    ASSERT_TRUE(!validate(c));
}

TEST_P(BuildingMapTest, StairTopologyAndTravelCosts) {
    const Map map = GetParam();
    auto building = generate(map, 42);
    ASSERT_TRUE(building);
    const auto& b = *building;
    EXPECT_GE(b.wells().GetSize(), map == Map::Bunker ? 1 : 2);
    EXPECT_LE(b.wells().GetSize(), map == Map::Bunker ? 3 : map == Map::Hospital ? 4 : 5);
    for (int i = 0; i < b.wells().GetSize(); ++i)
        for (int floor = b.wells()[i].firstFloor; floor < b.wells()[i].lastFloor; ++floor) {
            const auto& well = b.wells()[i];
            auto low = b.cell(well.at(-1, 0, floor)).vertex,
                 high = b.cell(well.at(1, 0, floor + 1)).vertex;
            auto tree = DijkstraHeap(b.graph(), low, [](int value) { return value; });
            ASSERT_TRUE(tree);
            auto route = RestorePath(*tree, high);
            ASSERT_TRUE(route) << route.error().message;
            ASSERT_EQ(route->edges.GetCount(), 14);
            EXPECT_EQ(tree->distance[high.Index()].value, 116);
            for (int j = 1; j < route->vertices.GetCount(); ++j) {
                Point a = b.point(route->vertices[j - 1]), z = b.point(route->vertices[j]);
                ASSERT_TRUE(stair(b.cell(a).tile) && stair(b.cell(z).tile));
                ASSERT_TRUE(b.climb(a, z) >= 0 && b.climb(a, z) <= 2);
                if (b.cell(a).tile == Tile::Flight) {
                    int degree = 0;
                    ASSERT_TRUE(b.graph().ForEachOutgoing(route->vertices[j - 1],
                                                  [&](VertexId n, EdgeId) -> Status {
                                                      EXPECT_TRUE(stair(b.tile(n)));
                                                      ++degree;
                                                      return {};
                                                  }));
                    EXPECT_EQ(degree, 2); // Нельзя войти в марш сбоку или перейти через ограждение.
                }
            }
            // На верхнем этаже окно в перекрытии свободно от мебели и горизонтального пути.
            ASSERT_TRUE(b.cell(well.at(-1, 2, well.lastFloor)).tile == Tile::Shaft);
            if (i || floor)
                continue;
            for (bool descend : {false, true}) {
                WorldState world;
                ASSERT_TRUE(world.initialize(b));
                DynamicArray<Agent> people;
                ASSERT_TRUE(people.Resize(1));
                auto& a = people[0];
                a.motion.at = descend ? high : low;
                a.traits.speed = 100;
                ASSERT_TRUE(initializeKnowledge(b, a));
                world.cells[a.motion.at.Index()].occupant = a.id;
                Config c;
                Counters stats;
                Movement move{b, c, world, people, stats, 0};
                for (int j = 1; j < route->vertices.GetCount(); ++j) {
                    auto target = route->vertices[descend ? route->vertices.GetCount() - 1 - j : j];
                    DynamicArray<Intent> intents;
                    ASSERT_TRUE(intents.Append({a.id, target, 1}));
                    ASSERT_TRUE(move.resolveIntents(intents));
                    ASSERT_TRUE(a.destination() == target && a.motion.transit->duration == b.cost(b.point(a.motion.at), b.point(target)));
                    auto source = a.motion.at;
                    while (a.destination()) {
                        ASSERT_TRUE(world.cells[source.Index()].occupant == a.id);
                        ASSERT_TRUE(move.advanceTransit(a));
                    }
                    ASSERT_TRUE(a.motion.at == target && !world.cells[source.Index()].occupant);
                }
                ASSERT_TRUE(a.metrics.distance == 116 && a.motion.at == (descend ? low : high));
            }
        }
}

TEST_P(BuildingMapTest, ValidatesOneHundredProceduralSeeds) {
    std::set<uint64_t> topology;
    std::set<int> shafts;
    std::set<int> orientations;
    for (unsigned seed = 1; seed <= 100; ++seed) {
        SCOPED_TRACE(seed);
        auto b = generate(GetParam(), seed);
        ASSERT_TRUE(b) << b.error().message;
        EXPECT_EQ(b->generationSeed(), seed);
        ASSERT_GT(b->rooms().GetSize(), 1);
        ASSERT_GT(b->portals().GetSize(), 0);
        ASSERT_GT(b->fixtures().GetSize(), 0);
        std::vector<bool> occupied(b->cells().GetSize());
        for (int i = 0; i < b->fixtures().GetSize(); ++i) {
            const auto& item = b->fixtures()[i];
            ASSERT_GE(item.room, 0);
            ASSERT_LT(item.room, b->rooms().GetSize());
            const auto& room = b->rooms()[item.room];
            EXPECT_EQ(item.at.floor, room.floor);
            orientations.insert(item.facing);
            for (int shift = 0; shift < item.width; ++shift) {
                const Point p = item.cell(shift);
                EXPECT_GE(p.x, room.area.left);
                EXPECT_LT(p.x, room.area.right);
                EXPECT_GE(p.y, room.area.top);
                EXPECT_LT(p.y, room.area.bottom);
                ASSERT_TRUE(b->inside(p));
                const int index = b->index(p);
                EXPECT_FALSE(occupied[index]);
                occupied[index] = true;
                EXPECT_EQ(b->cell(p).tile, item.tile);
                EXPECT_TRUE(solid(item.tile));
            }
        }
        for (int i = 0; i < b->portals().GetSize(); ++i) {
            const auto& portal = b->portals()[i];
            EXPECT_EQ(b->cell(portal.at).tile, Tile::Door);
            EXPECT_EQ(portal.at.floor, b->rooms()[portal.room].floor);
        }
        for (int i = 0; i < b->landmarks().GetSize(); ++i) {
            const auto& sign = b->landmarks()[i];
            EXPECT_EQ(b->landmark(sign.at), &sign);
            EXPECT_EQ(sign.number, b->floor(sign.at.floor).number);
            EXPECT_FALSE(sign.twoSided);
            if (sign.kind == LandmarkKind::Exit) EXPECT_TRUE(sign.street);
        }
        if (seed <= 30) {
            topology.insert(b->topologyHash());
            shafts.insert(b->wells().GetSize());
            auto repeated = generate(GetParam(), seed);
            ASSERT_TRUE(repeated);
            EXPECT_EQ(repeated->topologyHash(), b->topologyHash());
            ASSERT_EQ(repeated->fixtures().GetSize(), b->fixtures().GetSize());
            for (int i = 0; i < b->fixtures().GetSize(); ++i) {
                const auto& a = b->fixtures()[i];
                const auto& z = repeated->fixtures()[i];
                EXPECT_TRUE(a.at.x == z.at.x && a.at.y == z.at.y && a.at.floor == z.at.floor &&
                            a.room == z.room && a.tile == z.tile && a.width == z.width && a.facing == z.facing);
            }
        }
    }
    EXPECT_GE(topology.size(), 27u);
    EXPECT_GE(shafts.size(), 2u);
    EXPECT_EQ(orientations, (std::set<int>{0, 1, 2, 3}));
}

TEST(Building, GenerationBoundsRejectOversizeAndUndersize) {
    for (const auto map : {Map::Hospital, Map::Bunker, Map::Evolution}) {
        EXPECT_FALSE(generate({map, 7, 71, 60}));
        EXPECT_FALSE(generate({map, 7, 128, 101}));
        EXPECT_TRUE(generate({map, 7, 72, 60}));
        EXPECT_TRUE(generate({map, 7, 128, 100}));
    }
}

INSTANTIATE_TEST_SUITE_P(Maps, BuildingMapTest,
                         ::testing::Values(Map::Hospital, Map::Bunker, Map::Evolution),
                         [](const ::testing::TestParamInfo<Map>& info) {
                             switch (info.param) {
                             case Map::Hospital: return "Hospital";
                             case Map::Bunker: return "Bunker";
                             case Map::Evolution: return "Evolution";
                             }
                             return "Unknown";
                         });

TEST(Building, BunkerExitIsInASmallHutAtGrade) {
    auto building = generate(Map::Bunker, 42);
    ASSERT_TRUE(building) << building.error().message;
    const auto& b = *building;
    ASSERT_EQ(b.floors(), 5);
    for (int i = 0; i < b.floors(); ++i) {
        EXPECT_EQ(b.floor(FloorId(i)).number, i - 3);
        EXPECT_DOUBLE_EQ(b.floor(FloorId(i)).height, (i - 4) * Stairwell::floorHeight);
        EXPECT_EQ(b.floor(FloorId(i)).role, i == 4 ? FloorRole::Entrance : FloorRole::Underground);
    }
    const auto& hut = b.floor(FloorId(4));
    EXPECT_LT((hut.right - hut.left) * (hut.bottom - hut.top), b.width() * b.height() / 20);
    int connections = 0;
    VertexId exit{-1};
    for (int i = 0; i < b.graph().VertexCount(); ++i) {
        const VertexId v(i);
        if (b.tile(v) != Tile::Exit) continue;
        EXPECT_FALSE(exit.Fits(b.graph().VertexCount()));
        EXPECT_EQ(b.point(v).floor, FloorId(4));
        exit = v;
    }
    ASSERT_TRUE(b.graph().ForEachEdge([&](EdgeId, VertexId a, VertexId z) -> Status {
        const auto from = b.point(a).level(), to = b.point(z).level();
        if (from != to && std::max(from, to) == 4) {
            EXPECT_EQ(std::min(from, to), 3);
            ++connections;
        }
        return {};
    }));
    EXPECT_EQ(connections, 1);
    auto reached = BFS(b.graph(), exit);
    ASSERT_TRUE(reached);
    EXPECT_EQ(reached->order.GetCount(), b.graph().VertexCount());
    auto cfg = config(100);
    cfg.map = Map::Bunker;
    auto scenario = Scenario::create(b, cfg);
    ASSERT_TRUE(scenario);
    for (int i = 0; i < cfg.people; ++i) {
        const auto v = scenario->population()[i].at;
        EXPECT_EQ(b.tile(v), Tile::Floor);
        EXPECT_LT(b.point(v).level(), 4);
    }
}

TEST(Building, BunkerLabEquipmentOccupiesSolidInteriorTiles) {
    auto building = generate(Map::Bunker, 42);
    ASSERT_TRUE(building) << building.error().message;
    const auto& b = *building;
    for (int f = 0; f < b.floors(); ++f) {
        int benches = 0;
        for (int y = 0; y < b.height(); ++y)
            for (int x = 0; x < b.width(); ++x) {
                const auto& cell = b.cell({x, y, f});
                if (cell.tile != Tile::LabBench) continue;
                ++benches;
                EXPECT_TRUE(solid(cell.tile));
                EXPECT_FALSE(cell.vertex.Fits(b.graph().VertexCount()));
            }
        EXPECT_EQ(benches > 0, b.floor(FloorId(f)).role == FloorRole::Underground);
    }
}

TEST(Building, RoofIsTheNinthLevelAndHasOnlyPhysicalStairConnections) {
    auto building = generate(Map::Evolution, 73);
    ASSERT_TRUE(building) << building.error().message;
    const auto& b = *building;
    ASSERT_EQ(b.floors(), 9);
    EXPECT_EQ(b.floor(FloorId(7)).role, FloorRole::Interior);
    EXPECT_EQ(b.floor(FloorId(8)).role, FloorRole::Roof);
    EXPECT_EQ(b.floor(FloorId(8)).number, 9);
    VertexId pad{-1}, entrance{-1};
    int crossings = 0, boardingCells = 0, overlookedOfficeFixtures = 0;
    for (int i = 0; i < b.graph().VertexCount(); ++i) {
        const VertexId v(i);
        if (b.tile(v) == Tile::Pad) {
            EXPECT_EQ(b.point(v).level(), 8);
            pad = v;
            ++boardingCells;
        }
        if (b.tile(v) == Tile::Exit) {
            EXPECT_EQ(b.point(v).level(), 0);
            entrance = v;
        }
    }
    for (int y = 0; y < b.height(); ++y)
        for (int x = 0; x < b.width(); ++x) {
            const auto tile = b.cell({x, y, 8}).tile;
            overlookedOfficeFixtures += tile == Tile::Desk || tile == Tile::Lift || tile == Tile::Sofa;
        }
    EXPECT_EQ(overlookedOfficeFixtures, 0);
    EXPECT_EQ(boardingCells, 15);
    ASSERT_TRUE(b.graph().ForEachEdge([&](EdgeId, VertexId a, VertexId z) -> Status {
        const auto from = b.point(a).level(), to = b.point(z).level();
        if (from != to && std::max(from, to) == 8) {
            EXPECT_EQ(std::min(from, to), 7);
            EXPECT_TRUE(stair(b.tile(a)) && stair(b.tile(z)));
            ++crossings;
        }
        return {};
    }));
    EXPECT_EQ(crossings, b.wells().GetSize());
    auto reachesRoof = BFS(b.graph(), entrance);
    ASSERT_TRUE(reachesRoof && pad.Fits(b.graph().VertexCount()));
    EXPECT_TRUE(reachesRoof->visited[pad.Index()]);
    auto cfg = config(100);
    cfg.map = Map::Evolution;
    auto scenario = Scenario::create(b, cfg);
    ASSERT_TRUE(scenario);
    for (int i = 0; i < cfg.people; ++i)
        EXPECT_LT(b.point(scenario->population()[i].at).level(), 8);
}

TEST(Building, ExitBoardsOnlyMarkActualOpenings) {
    for (auto map : {Map::Hospital, Map::Bunker, Map::Evolution}) {
        auto b = generate(map, 7);
        ASSERT_TRUE(b);
        int boards = 0;
        for (int i = 0; i < b->cells().GetSize(); ++i)
            if (const auto& cell = b->cells()[i]; cell.exitBoard) {
                EXPECT_EQ(cell.tile, Tile::Exit);
                ++boards;
            }
        EXPECT_EQ(boards, map == Map::Hospital ? 2 : 1);
    }
    auto wide = fixture(4, 2, "...." "EEEE");
    ASSERT_TRUE(wide);
    int boards = 0;
    for (int i = 0; i < wide->cells().GetSize(); ++i) boards += wide->cells()[i].exitBoard;
    EXPECT_EQ(boards, 1);
}

TEST(Perception, ExitIdentityRequiresIndependentObservation) {
    auto b = fixture(6, 2, ".#...E" "......");
    ASSERT_TRUE(b);
    WorldState world;
    ASSERT_TRUE(world.initialize(*b));
    Agent a;
    a.traits.knowsPlan = false;
    a.motion.at = b->cell({0, 0, 0}).vertex;
    const auto exit = b->cell({5, 0, 0}).vertex;
    ASSERT_TRUE(initializeKnowledge(*b, a));
    const auto cfg = config();
    ASSERT_TRUE(observe(*b, world.cells, a, 1, cfg));
    EXPECT_FALSE(a.knowledge.knows(exit)); // Стена.
    a.motion.at = b->cell({4, 0, 0}).vertex;
    a.motion.heading = 2;
    ASSERT_TRUE(observe(*b, world.cells, a, 2, cfg));
    EXPECT_FALSE(a.knowledge.knows(exit)); // За спиной.
    a.motion.heading = 0;
    world.cells[exit.Index()].smoke = 2;
    ASSERT_TRUE(observe(*b, world.cells, a, 3, cfg));
    EXPECT_TRUE(a.knowledge.knows(exit));
    EXPECT_FALSE(a.knowledge.recall(exit).exit); // Клетка видна, табличка в дыму.
    world.cells[exit.Index()].smoke = 0;
    ASSERT_TRUE(observe(*b, world.cells, a, 4, cfg, true));
    EXPECT_FALSE(a.knowledge.recall(exit).exit);
    ASSERT_TRUE(observe(*b, world.cells, a, 5, cfg));
    EXPECT_TRUE(a.knowledge.recall(exit).exit);
}

TEST(Perception, OpticalRangeDistinguishesGlassLowAndTallFurniture) {
    auto b = fixture(12, 2, "..G.b.C....E" "............");
    ASSERT_TRUE(b);
    WorldState world;
    ASSERT_TRUE(world.initialize(*b));
    Agent stranger;
    stranger.traits.knowsPlan = false;
    stranger.motion.at = b->cell({0, 0, 0}).vertex;
    ASSERT_TRUE(initializeKnowledge(*b, stranger));
    auto cfg = config();
    cfg.vision = 18;
    EXPECT_TRUE(visible(*b, world.cells, {0, 0, 0}, {5, 0, 0}, 0, 18, 90));
    EXPECT_FALSE(visible(*b, world.cells, {0, 0, 0}, {7, 0, 0}, 0, 18, 90));
    ASSERT_TRUE(observe(*b, world.cells, stranger, 0, cfg));
    EXPECT_TRUE(stranger.knowledge.knows(b->cell({5, 0, 0}).vertex));
    EXPECT_FALSE(stranger.knowledge.knows(b->cell({7, 0, 0}).vertex));
    EXPECT_FALSE(stranger.knowledge.level.level);
}

TEST(Perception, StrangerCanSeeAnAnchorBeforeReadingItsFloorNumber) {
    Layout layout;
    layout.width = 20;
    layout.height = layout.floors = 1;
    ASSERT_TRUE(layout.levels.Append({-2, -15., FloorRole::Underground}));
    ASSERT_TRUE(layout.cells.Resize(20));
    layout.cells[19].tile = Tile::Exit;
    ASSERT_TRUE(layout.landmarks.Append({{13, 0, 0}, LandmarkKind::Floor, 2, -2, false}));
    auto b = materialize(layout);
    ASSERT_TRUE(b) << b.error().message;
    WorldState world;
    ASSERT_TRUE(world.initialize(*b));
    Agent agent;
    agent.traits.knowsPlan = false;
    ASSERT_TRUE(initializeKnowledge(*b, agent));
    auto cfg = config();
    cfg.vision = 10;
    ASSERT_TRUE(observe(*b, world.cells, agent, 0, cfg));
    EXPECT_TRUE(agent.knowledge.knows(VertexId(13)));
    EXPECT_FALSE(agent.knowledge.level.level);
    agent.motion.at = VertexId(4);
    agent.motion.heading = 2;
    ASSERT_TRUE(observe(*b, world.cells, agent, 1, cfg));
    EXPECT_FALSE(agent.knowledge.level.level);
    agent.motion.gaze = 0;
    ASSERT_TRUE(observe(*b, world.cells, agent, 2, cfg, true));
    EXPECT_FALSE(agent.knowledge.level.level);
    ASSERT_TRUE(observe(*b, world.cells, agent, 3, cfg));
    EXPECT_EQ(agent.knowledge.level.level, -2);
    EXPECT_EQ(agent.knowledge.level.source, LevelSource::Observed);
    EXPECT_FALSE(agent.knowledge.level.street);
    EXPECT_EQ(agent.knowledge.level.towardsStreet(), 1);
    agent.knowledge.level.crossed(1);
    EXPECT_EQ(agent.knowledge.level.level, -1);
    EXPECT_EQ(agent.knowledge.level.source, LevelSource::Inferred);
    ASSERT_TRUE(observe(*b, world.cells, agent, 4, cfg));
    EXPECT_EQ(agent.knowledge.level.level, -2);
}

struct RoutingTest {
    Counters stats;
    SearchWorkspace search;
    Status plan(Agent& agent, int tick, Strategy strategy = Config::defaultStrategy) {
        return planRoute(agent, true, tick, stats, search, strategy);
    }
};

TEST(Routing, ScanCompletesAndDefersAnExhaustedSector) {
    auto b = fixture(3, 1, "..E");
    ASSERT_TRUE(b);
    Agent stranger;
    stranger.traits.knowsPlan = false;
    ASSERT_TRUE(initializeKnowledge(*b, stranger));
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(stranger, 0));
    EXPECT_EQ(stranger.navigation.reason, Reason::Scan);
    ASSERT_TRUE(routing.plan(stranger, 2));
    EXPECT_EQ(stranger.navigation.reason, Reason::Wait);
    EXPECT_EQ(stranger.cognition.outcome, Outcome::Exhausted);
}

TEST(Routing, VisibleUnreadLabelSurvivesACompletedGeometricScan) {
    auto b = fixture(35, 1, "..................................E");
    ASSERT_TRUE(b);
    WorldState world;
    ASSERT_TRUE(world.initialize(*b));
    Agent stranger;
    stranger.traits.knowsPlan = false;
    ASSERT_TRUE(initializeKnowledge(*b, stranger));
    auto cfg = config();
    cfg.vision = 24;
    ASSERT_TRUE(observe(*b, world.cells, stranger, 0, cfg));
    const VertexId sign(34);
    EXPECT_TRUE(stranger.knowledge.knows(sign));
    EXPECT_FALSE(stranger.knowledge.recall(sign).exit);
    ASSERT_EQ(stranger.knowledge.unreadSigns.GetSize(), 1);
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(stranger, 0));
    EXPECT_EQ(stranger.navigation.reason, Reason::Landmark);
    const auto& route = stranger.navigation.path().vertices;
    ASSERT_FALSE(route.IsEmpty());
    EXPECT_EQ(route[route.GetCount() - 1], sign);
}

TEST(Perception, OpenSidesCanBeConfirmedBeforeAnAgentReachesTheCell) {
    auto b = fixture(5, 3, "....." "....." "....E");
    ASSERT_TRUE(b);
    WorldState world;
    ASSERT_TRUE(world.initialize(*b));
    Agent stranger;
    stranger.traits.knowsPlan = false;
    stranger.motion.at = b->cell({0, 1, 0}).vertex;
    ASSERT_TRUE(initializeKnowledge(*b, stranger));
    auto cfg = config();
    cfg.vision = 2;
    cfg.fov = 360;
    ASSERT_TRUE(observe(*b, world.cells, stranger, 0, cfg));
    const auto near = b->cell({2, 1, 0}).vertex, rim = b->cell({3, 1, 0}).vertex;
    EXPECT_EQ(stranger.knowledge.recall(near).inspected, 15);
    EXPECT_EQ(stranger.knowledge.visitedAt(near), Memory::never);
    EXPECT_NE(stranger.knowledge.recall(rim).inspected, 15);
}

static Result<Building> stairFixture(bool down);

TEST(Scenario, CustomProfilesControlMemoryPaceAndClothingIndependently) {
    std::istringstream file("# key share plan min max pace uniform name\n"
        "a 0 1 0 0 100 0 A\nb 0 0 0 0 100 0 B\nc 0 0 5 9 100 0 C\nd 100 0 4 4 75 1 Новая группа\r\n");
    auto groups = readProfiles(file);
    ASSERT_TRUE(groups);
    auto cfg = config(4);
    auto b = fixture(10, 1, "E.........");
    ASSERT_TRUE(b);
    auto base = Scenario::create(*b, cfg);
    ASSERT_TRUE(base);
    cfg.profiles = *groups;
    auto custom = Scenario::create(*b, cfg);
    ASSERT_TRUE(custom);
    for (int i = 0; i < cfg.people; ++i) {
        const auto& a = custom->population()[i];
        EXPECT_EQ(a.at, base->population()[i].at);
        EXPECT_EQ(a.traits.profile, 3);
        EXPECT_FALSE(a.traits.knowsPlan);
        EXPECT_EQ(a.traits.rememberedSteps, 4);
        EXPECT_EQ(a.traits.speed, base->population()[i].traits.speed * 75 / 100);
        EXPECT_EQ(a.traits.model, base->population()[i].traits.model);
    }
    std::ostringstream roster;
    auto result = runExperiment(*custom, &roster);
    ASSERT_TRUE(result);
    EXPECT_NE(result->csv.find(",a:0:0:0|b:0:0:0|c:0:0:0|d:100:4:"), std::string::npos);
    EXPECT_TRUE(roster.str().ends_with(",d\n"));
}

TEST(Scenario, InvalidProfileFilesAreRejected) {
    for (auto line : {"", "a 99 0 0 0 100 0 A", "a 100 1 0 2 100 0 A", "a 100 0 6 3 100 0 A",
                      "a 100 0 0 0 0 0 A", "a 100 0 0 0 100 0", "a 50 0 0 0 100 0 A\na 50 1 0 0 100 0 B"}) {
        std::istringstream file(line);
        EXPECT_FALSE(readProfiles(file)) << line;
    }
}

TEST(Scenario, VisitorsRecallAConnectedArrivalFromTheEntrance) {
    auto b = stairFixture(false);
    ASSERT_TRUE(b);
    auto cfg = config();
    cfg.profiles = standardMix(0, 100);
    auto scenario = Scenario::create(*b, cfg);
    ASSERT_TRUE(scenario);
    Agent visitor;
    visitor.motion.at = scenario->population()[0].at;
    visitor.traits = scenario->population()[0].traits;
    ASSERT_TRUE(initializeKnowledge(*b, visitor));
    ASSERT_TRUE(scenario->recallArrival(visitor));
    auto known = BFS(KnownGraph(visitor.knowledge), visitor.motion.at);
    ASSERT_TRUE(known);
    int stairs = 0, exits = 0;
    for (int i = 0; i < known->order.GetCount(); ++i) {
        const auto vertex = known->order[i];
        EXPECT_TRUE(visitor.knowledge.knows(vertex));
        EXPECT_EQ(visitor.knowledge.observedAt(vertex), Memory::never);
        stairs += b->tile(vertex) == Tile::Flight;
        exits += visitor.knowledge.recall(vertex).exit;
    }
    EXPECT_EQ(stairs, 13);
    EXPECT_EQ(exits, 1);
    EXPECT_LT(known->order.GetCount(), b->graph().VertexCount());
}

TEST(Perception, RejectsIncompleteWorldAndInvalidAgentHeading) {
    auto building = fixture(3, 1, ".DE");
    ASSERT_TRUE(building) << building.error().message;
    Conditions world;
    Agent agent;
    ASSERT_TRUE(initializeKnowledge(*building, agent));
    const auto incomplete = observe(*building, world, agent, 0, config());
    ASSERT_FALSE(incomplete);
    EXPECT_EQ(incomplete.error().code, ErrorCode::InvalidState);
    EXPECT_FALSE(visible(*building, world, {0, 0, 0}, {2, 0, 0}, 0, 6, 120));

    ASSERT_TRUE(world.Resize(3));
    agent.motion.heading = 4;
    const auto invalid = observe(*building, world, agent, 0, config());
    ASSERT_FALSE(invalid);
    EXPECT_EQ(invalid.error().code, ErrorCode::InvalidArgument);
}

TEST(Perception, OcclusionAndObservedDoorState) {
    auto fixtureResult = fixture(6, 4,
                     "..#..E"
                     "..#..."
                     "..D..."
                     "......");
    ASSERT_TRUE(fixtureResult) << fixtureResult.error().message;
    const auto& b = *fixtureResult;
    Conditions world;
    ASSERT_TRUE(world.Resize(b.graph().VertexCount()));
    Point a{1, 1, 0};
    ASSERT_TRUE(!visible(b, world, a, {3, 1, 0}, 0, 6, 120)); // За стеной
    ASSERT_TRUE(!visible(b, world, a, {2, 2, 0}, 0, 6, 120)); // Касание угла
    ASSERT_TRUE(!visible(b, world, a, {0, 1, 0}, 0, 6, 120));
    ASSERT_TRUE(visible(b, world, a, {0, 1, 0}, 2, 6, 120));
    ASSERT_TRUE(!visible(b, world, a, {1, 1, 1}, 2, 6, 360));
    ASSERT_TRUE(visible(b, world, {0, 2, 0}, {4, 2, 0}, 0, 6, 120));
    ASSERT_TRUE(!visible(b, world, {0, 2, 0}, {4, 2, 0}, 0, 1, 120));
    auto door = b.cell({2, 2, 0}).vertex;
    world[door.Index()].closed = true;
    ASSERT_TRUE(!visible(b, world, {0, 2, 0}, {4, 2, 0}, 0, 6, 120));
    Agent agent;
    agent.traits.knowsPlan = false;
    agent.motion.at = b.cell({0, 2, 0}).vertex;
    ASSERT_TRUE(initializeKnowledge(b, agent));
    ASSERT_TRUE(agent.knowledge.exits == 0);
    auto c = config();
    ASSERT_TRUE(observe(b, world, agent, 1, c));
    ASSERT_TRUE(agent.knowledge.recall(door).forbidden);
    world[door.Index()].closed = false;
    agent.motion.heading = 2;
    ASSERT_TRUE(observe(b, world, agent, 2, c));
    ASSERT_TRUE(agent.knowledge.recall(door).forbidden);
    agent.motion.heading = 0;
    ASSERT_TRUE(observe(b, world, agent, 3, c));
    ASSERT_TRUE(!agent.knowledge.recall(door).forbidden);
    c.vision = 2;
    ASSERT_TRUE(observe(b, world, agent, 4, c));
    int clear = agent.knowledge.visible.GetSize();
    world[agent.motion.at.Index()].smoke = true;
    ASSERT_TRUE(observe(b, world, agent, 5, c));
    ASSERT_TRUE(agent.knowledge.visible.GetSize() < clear);
}
TEST(Routing, ReplansAroundBlocksAndRespectsPartialKnowledge) {
    auto fixtureResult = fixture(6, 1, "E..D.E");
    ASSERT_TRUE(fixtureResult) << fixtureResult.error().message;
    const auto& b = *fixtureResult;
    Agent a;
    a.motion.at = VertexId(1);
    ASSERT_TRUE(initializeKnowledge(b, a));
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(a, 0));
    ASSERT_TRUE(a.navigation.path().vertices.GetCount() == 2 && a.navigation.path().vertices[1] == VertexId(0));
    ASSERT_TRUE(a.knowledge.block(VertexId(0), 1));
    ASSERT_TRUE(routing.plan(a, 1));
    ASSERT_TRUE(a.navigation.path().vertices.GetCount() == 5 && a.navigation.path().vertices[4] == VertexId(5));
    ASSERT_TRUE(a.knowledge.block(VertexId(2), 3));
    ASSERT_TRUE(routing.plan(a, 2));
    ASSERT_TRUE(a.navigation.path().vertices.GetCount() == 0);
    Agent stranger;
    stranger.motion.at = VertexId(1);
    stranger.traits.knowsPlan = false;
    ASSERT_TRUE(initializeKnowledge(b, stranger));
    KnownGraph local(stranger.knowledge);
    auto reached = BFS(local, stranger.motion.at);
    ASSERT_TRUE(reached && reached->order.GetCount() == 1 && !local.EdgeData(EdgeId(0)));
    EXPECT_EQ(local.bearing(stranger.motion.at, VertexId(5)), -1);
    EXPECT_EQ(local.bearing(stranger.motion.at, VertexId(INT_MAX)), -1);
    ASSERT_TRUE(!stranger.knowledge.learn(EdgeId(4)) && !local.EdgeData(EdgeId(4)));
    // Цель за границей осмотра достижима только по подтверждённым рёбрам.
    for (int i = 0; i < 4; i++) {
        ASSERT_TRUE(stranger.knowledge.learnCell(VertexId(i)));
        ASSERT_TRUE(stranger.knowledge.inspect(VertexId(i), i == 3 ? 7 : 15));
    }
    ASSERT_TRUE(stranger.knowledge.block(VertexId(0), 0));
    for (int i = 0; i < 3; i++)
        ASSERT_TRUE(stranger.knowledge.learn(EdgeId(i)));
    ASSERT_TRUE(routing.plan(stranger, 3));
    ASSERT_TRUE(stranger.navigation.path().vertices.GetCount() == 3 && stranger.navigation.path().vertices[2] == VertexId(3));
    stranger.navigation.clear();
    ASSERT_TRUE(stranger.knowledge.inspect(VertexId(3), 15));
    ASSERT_TRUE(routing.plan(stranger, 4));
    ASSERT_TRUE(stranger.navigation.path().vertices.GetCount() == 0);
}

TEST(Routing, RemoteUnknownGeometryDoesNotChangeLocalChoices) {
    auto old = fixture(12, 1, "...........E");
    auto extended = fixture(17, 1, "................E");
    ASSERT_TRUE(old && extended);
    auto next = [](const Building& building) -> Result<Point> {
        Agent stranger;
        stranger.traits.knowsPlan = false;
        stranger.motion.at = VertexId(0);
        if (auto started = initializeKnowledge(building, stranger); !started)
            return std::unexpected(started.error());
        Conditions world;
        if (auto sized = world.Resize(building.graph().VertexCount()); !sized)
            return std::unexpected(sized.error());
        auto cfg = config();
        cfg.vision = 2;
        cfg.fov = 360;
        if (auto seen = observe(building, world, stranger, 0, cfg); !seen)
            return std::unexpected(seen.error());
        RoutingTest routing;
        if (auto planned = routing.plan(stranger, 0); !planned)
            return std::unexpected(planned.error());
        if (stranger.knowledge.exits || !stranger.navigation.next())
            return Fail(ErrorCode::InvalidState, "Нарушена локальность решения.");
        return building.point(*stranger.navigation.next());
    };
    const auto first = next(*old), second = next(*extended);
    ASSERT_TRUE(first && second);
    EXPECT_EQ(first->x, second->x);
    EXPECT_EQ(first->x, 1);
    EXPECT_EQ(first->y, second->y);
    EXPECT_EQ(first->floor, second->floor);
}

TEST(Evacuation, UnfamiliarAgentTurnsFromDeadEndAndFindsTheExit) {
    auto b = fixture(7, 1, "EDDDDD.");
    ASSERT_TRUE(b);
    auto cfg = config();
    cfg.profiles = standardMix(0, 0);
    cfg.vision = 1;
    cfg.limit = 200;
    auto sim = Simulation::create(*b, cfg);
    ASSERT_TRUE(sim);
    EXPECT_EQ(sim->agents()[0].knowledge.exits, 0);
    while (!sim->finished()) ASSERT_TRUE(sim->step());
    EXPECT_EQ(sim->rescued(), 1);
    EXPECT_EQ(sim->agents()[0].motion.at, VertexId(0));
}

TEST(Routing, FlightReversesOnlyWhenTheNextSegmentIsBlocked) {
    auto b = stairFixture(false);
    ASSERT_TRUE(b);
    auto cfg = config();
    cfg.vision = 2;
    WorldState world;
    ASSERT_TRUE(world.initialize(*b));
    Agent agent;
    agent.traits.knowsPlan = false;
    const auto& well = b->wells()[0];
    const auto behind = b->cell(well.at(-1, 1, 0)).vertex;
    const auto ahead = b->cell(well.at(-1, 3, 0)).vertex;
    agent.motion.at = b->cell(well.at(-1, 2, 0)).vertex;
    agent.motion.previous = behind;
    agent.motion.heading = 1;
    ASSERT_TRUE(initializeKnowledge(*b, agent));
    ASSERT_TRUE(observe(*b, world.cells, agent, 0, cfg));
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(agent, 0));
    EXPECT_EQ(agent.navigation.next(), ahead);
    world.cells[ahead.Index()].closed = true;
    ASSERT_TRUE(observe(*b, world.cells, agent, 1, cfg));
    ASSERT_TRUE(routing.plan(agent, 1));
    EXPECT_EQ(agent.navigation.next(), behind);
    EXPECT_EQ(agent.navigation.reason, Reason::Stairs);
    EXPECT_EQ(agent.navigation.replannedAt, 1);
    // Отступление упёрлось в очередь. После открытия марша снова идём вперёд.
    agent.motion.blockedTicks = 30;
    world.cells[ahead.Index()].closed = false;
    ASSERT_TRUE(observe(*b, world.cells, agent, 31, cfg));
    ASSERT_TRUE(routing.plan(agent, 31));
    EXPECT_EQ(agent.navigation.next(), ahead);
}

static void expectOccupancyInvariants(const Simulation& s) {
    SCOPED_TRACE(::testing::Message() << "tick=" << s.tick());
    int reservations = 0;
    for (int i = 0; i < s.state().cells.GetSize(); i++)
        reservations += s.state().cells[i].occupant.has_value();
    int expected = 0;
    DynamicArray<int> stairUsers;
    ASSERT_TRUE(stairUsers.Resize(s.layout().passageCount()));
    for (int i = 0; i < s.agents().GetSize(); i++) {
        const auto& a = s.agents()[i];
        ASSERT_TRUE(a.navigation.cursor() >= 0 && a.navigation.cursor() <= a.navigation.path().vertices.GetCount());
        if (a.metrics.evacuationTick >= 0) {
            ASSERT_TRUE(!a.moving() && a.state == State::Evacuated);
            continue;
        }
        const auto& source = s.layout().cell(s.layout().point(a.motion.at));
        if (source.tile == Tile::Flight) ++stairUsers[int(source.passage)];
        ASSERT_TRUE(s.state().cells[a.motion.at.Index()].occupant == AgentId(i));
        ++expected;
        if (a.destination()) {
            ASSERT_TRUE(*a.destination() != a.motion.at);
            ASSERT_TRUE(a.motion.transit->remaining > 0 && a.motion.transit->remaining <= a.motion.transit->duration);
            const auto& target = s.layout().cell(s.layout().point(*a.destination()));
            if (source.tile != Tile::Flight && target.tile == Tile::Flight)
                ++stairUsers[int(target.passage)];
            ASSERT_TRUE(s.state().cells[a.destination()->Index()].occupant == AgentId(i));
            ++expected;
        }
    }
    ASSERT_TRUE(reservations == expected);
    for (int i = 0; i < stairUsers.GetSize(); ++i)
        ASSERT_TRUE(stairUsers[i] == std::abs(s.state().passages[i].flow));
}
// Два коридора с единственной общей лестницей. Нет указателей, спавн
// только в дальнем конце исходного этажа, выход на противоположном.
static Result<Building> stairFixture(bool down) {
    Layout layout;
    layout.width = 14;
    layout.height = 9;
    layout.floors = 2;
    if (auto sized = layout.cells.Resize(2 * layout.width * layout.height); !sized)
        return std::unexpected(sized.error());
    for (int i = 0; i < layout.cells.GetSize(); ++i)
        layout.cells[i].tile = Tile::Wall;
    Stairwell well{3, 1, 1};
    if (auto added = layout.wells.Append(well); !added) return std::unexpected(added.error());
    for (int f = 0; f < 2; ++f) {
        for (int x = 1; x < 13; ++x)
            layout.cells[layout.index({x, 1, f})].tile = f == int(down) && x >= 8 ? Tile::Floor : Tile::Door;
        for (int d = 1; d <= well.run + 1; ++d)
            for (int lane = -2; lane <= 2; ++lane)
                layout.cells[layout.index(well.at(lane, d, f))].tile = Tile::Shaft;
        layout.cells[layout.index(well.at(f ? 1 : -1, 0, f))].tile = Tile::Stair;
    }
    well.forEachStep(0, [&](Point p, int rise) {
        layout.cells[layout.index(p)] = {.tile = Tile::Flight, .rise = int8_t(rise)};
    });
    layout.cells[layout.index({12, 1, int(!down)})].tile = Tile::Exit;
    return materialize(layout);
}
TEST(Evacuation, CrossesStairsAtEveryFamiliarityLevel) {
    for (bool down : {false, true}) {
        auto fixtureResult = stairFixture(down);
        ASSERT_TRUE(fixtureResult) << fixtureResult.error().message;
        const auto& b = *fixtureResult;
        const auto& well = b.wells()[0];
        const auto low = b.cell(well.at(-1, 0, 0)).vertex, high = b.cell(well.at(1, 0, 1)).vertex;
        for (int role : {2, 1, 0}) {
            auto c = config(1);
            c.profiles = standardMix(role == 0 ? 100 : 0, role == 1 ? 100 : 0);
            c.vision = 2;
            c.limit = 1000;
            auto s = Simulation::create(b, c);
            ASSERT_TRUE(s);
            auto& a = s->agents()[0];
            if (role == 2) {
                ASSERT_TRUE(!a.knowledge.recall(low).known && !a.knowledge.recall(high).known);
                ASSERT_TRUE(a.knowledge.exits == 0);
            }
            int steps = 0, changes = 0;
            while (!s->finished()) {
                auto old = a.motion.at;
                ASSERT_TRUE(s->step());
                ASSERT_NO_FATAL_FAILURE(expectOccupancyInvariants(*s));
                if (a.motion.at == old)
                    continue;
                steps += b.tile(a.motion.at) == Tile::Flight;
                changes += b.point(old).floor != b.point(a.motion.at).floor;
                ASSERT_TRUE(std::abs(b.climb(b.point(old), b.point(a.motion.at))) <= 2);
                ASSERT_TRUE(a.knowledge.recall(a.motion.at).visited != Memory::never);
            }
            const auto end = b.point(a.motion.at);
            ASSERT_TRUE(s->rescued() == 1 && changes == 1 && steps == 13)
                << "role=" << int(role) << " down=" << down << " rescued=" << s->rescued()
                << " changes=" << changes << " steps=" << steps << " end=" << end.x << "," << end.y << "," << end.level()
                << " reason=" << int(a.navigation.reason);
            ASSERT_TRUE(a.knowledge.recall(low).known && a.knowledge.recall(high).known);
            ASSERT_TRUE(b.point(a.motion.at).level() == int(!down) && b.tile(a.motion.at) == Tile::Exit);
        }
        auto crowd = config(5);
        crowd.limit = 1500;
        auto s = Simulation::create(b, crowd);
        ASSERT_TRUE(s);
        int peak = 0;
        while (!s->finished()) {
            ASSERT_TRUE(s->step());
            ASSERT_NO_FATAL_FAILURE(expectOccupancyInvariants(*s));
            int onStairs = 0;
            for (int i = 0; i < crowd.people; ++i)
                onStairs += b.tile(s->agents()[i].motion.at) == Tile::Flight;
            if (onStairs > peak)
                peak = onStairs;
        }
        ASSERT_TRUE(s->rescued() == crowd.people && peak > 1);
        // Оба порога одновременно запрашивают вход. Встречный агент
        // отступает, дожидается выхода первого и проходит в обратную сторону.
        WorldState state;
        state.alarm = true;
        ASSERT_TRUE(state.initialize(b));
        DynamicArray<Agent> people;
        ASSERT_TRUE(people.Resize(2));
        auto c = config(2);
        RoutingTest routing;
        Movement movement{b, c, state, people, routing.stats, 0};
        for (int i = 0; i < 2; ++i) {
            auto& a = people[i];
            a.id = AgentId(i);
            a.motion.at = i ? high : low;
            a.traits.speed = 120;
            ASSERT_TRUE(initializeKnowledge(b, a));
            state.cells[a.motion.at.Index()].occupant = a.id;
        }
        int crossed = 0;
        for (; movement.clock < 600 && crossed != 3; ++movement.clock) {
            DynamicArray<Intent> intents;
            for (int i = 0; i < 2; ++i) {
                auto& a = people[i];
                ASSERT_TRUE(movement.advanceTransit(a));
                if (a.moving())
                    continue;
                if (a.motion.at == (i ? low : high))
                    crossed |= 1 << i;
                if (crossed & (1 << i)) {
                    if (b.tile(a.motion.at) == Tile::Stair) {
                        auto exit = b.cell(well.at(0, 0, i ? 0 : 1)).vertex;
                        if (state.cells[exit.Index()].occupant)
                            exit = b.cell(well.at(i ? -2 : 2, 0, i ? 0 : 1)).vertex;
                        ASSERT_TRUE(intents.Append({a.id, exit, 10}));
                    }
                    continue;
                }
                ASSERT_TRUE(observe(b, state.cells, a, movement.clock, c));
                if (b.tile(a.motion.at) == Tile::Flight) {
                    ASSERT_TRUE(routing.plan(a, movement.clock));
                    ASSERT_TRUE(a.navigation.cursor() < a.navigation.path().vertices.GetCount());
                    ASSERT_TRUE(intents.Append({a.id, a.navigation.path().vertices[a.navigation.cursor()], 5}));
                } else {
                    auto target = b.tile(a.motion.at) == Tile::Stair ? b.cell(well.at(i ? 1 : -1, 1, 0)).vertex
                                                              : (i ? high : low);
                    ASSERT_TRUE(intents.Append({a.id, target, uint32_t(i == int(down) ? 2 : 1)}));
                }
            }
            ASSERT_TRUE(movement.resolveIntents(intents));
            ASSERT_TRUE(people[0].motion.at != people[1].motion.at);
            for (int i = 0; i < 2; ++i) {
                const auto& a = people[i];
                ASSERT_TRUE(state.cells[a.motion.at.Index()].occupant == a.id);
                if (a.destination())
                    ASSERT_TRUE(state.cells[a.destination()->Index()].occupant == a.id);
            }
        }
        ASSERT_TRUE(crossed == 3 && routing.stats.conflicts > 0 &&
              state.passages[int(b.cell(b.point(low)).passage)].flow == 0);
    }
}
TEST(Movement, ReservesReleasesAndCancelsTransit) {
    auto fixtureResult = fixture(3, 1, ".DE");
    ASSERT_TRUE(fixtureResult) << fixtureResult.error().message;
    const auto& b = *fixtureResult;
    auto s = Simulation::create(b, config());
    ASSERT_TRUE(s);
    const auto& a = s->agents()[0];
    while (!a.moving() && s->tick() < 25) ASSERT_TRUE(s->step());
    ASSERT_TRUE(a.destination() && *a.destination() == VertexId(1));
    int time = (600 + a.traits.speed - 1) / a.traits.speed;
    ASSERT_TRUE(a.motion.transit->duration == time);
    ASSERT_TRUE(!s->schedule({0, EventType::Alarm, {}}));
    const auto blockedAt = s->tick();
    ASSERT_TRUE(!s->schedule({blockedAt, EventType::Smoke, VertexId(-1)}));
    ASSERT_TRUE(!s->schedule({blockedAt, EventType::CloseExit, VertexId(1)}));
    ASSERT_TRUE(s->schedule({blockedAt, EventType::Block, VertexId(1)}));
    ASSERT_TRUE(s->step());
    ASSERT_NO_FATAL_FAILURE(expectOccupancyInvariants(*s));
    ASSERT_TRUE(!a.moving() && a.motion.at == VertexId(0) && !s->state().cells[1].occupant);
    ASSERT_TRUE(s->schedule({blockedAt + 1, EventType::Unblock, VertexId(1)}));
    while (!s->finished()) {
        ASSERT_TRUE(s->step());
        ASSERT_NO_FATAL_FAILURE(expectOccupancyInvariants(*s));
    }
    ASSERT_TRUE(s->rescued() == 1 && a.metrics.evacuationTick >= blockedAt + 1 + 2 * time);
    auto lineResult = fixture(2, 1, ".E");
    ASSERT_TRUE(lineResult) << lineResult.error().message;
    const auto& line = *lineResult;
    auto run = Simulation::create(line, config());
    ASSERT_TRUE(run);
    ASSERT_TRUE(run->schedule({0, EventType::Ignite, VertexId(0)}));
    while (!run->finished())
        ASSERT_TRUE(run->step());
    const int travel = (600 + run->agents()[0].traits.speed - 1) / run->agents()[0].traits.speed;
    ASSERT_EQ(run->rescued(), 1);
    EXPECT_GE(run->agents()[0].metrics.evacuationTick, travel);
    EXPECT_LT(run->agents()[0].metrics.evacuationTick, travel + 20);
    int end = run->tick();
    ASSERT_TRUE(run->step() && run->tick() == end);
}
TEST(Movement, ResolvesOccupationAndPushesDeterministically) {
    auto fixtureResult = fixture(4, 1, "...E");
    ASSERT_TRUE(fixtureResult) << fixtureResult.error().message;
    const auto& b = *fixtureResult;
    for (bool reverse : {false, true}) {
        WorldState world;
        ASSERT_TRUE(world.cells.Resize(4));
        DynamicArray<Agent> people;
        ASSERT_TRUE(people.Resize(2));
        for (int i = 0; i < 2; i++) {
            people[i].id = AgentId(i);
            people[i].motion.at = VertexId(i * 2);
            world.cells[i * 2].occupant = AgentId(i);
            ASSERT_TRUE(initializeKnowledge(b, people[i]));
        }
        auto c = config(2);
        Counters stats;
        Movement movement{b, c, world, people, stats, 0};
        DynamicArray<Intent> intents;
        for (int j = 0; j < 2; j++) {
            int id = reverse ? 1 - j : j;
            people[id].traits.speed = 100;
            ASSERT_TRUE(intents.Append({AgentId(id), VertexId(1), uint32_t(id + 1)}));
        }
        ASSERT_TRUE(movement.resolveIntents(intents));
        ASSERT_TRUE(people[1].destination() == VertexId(1) && !people[0].destination());
        ASSERT_TRUE(world.cells[2].occupant == AgentId(1) && world.cells[1].occupant == AgentId(1) &&
              stats.conflicts == 1);
    }
    for (bool obstruct : {false, true}) {
        auto c = config(2);
        WorldState world;
        world.alarm = true;
        ASSERT_TRUE(world.cells.Resize(4));
        DynamicArray<Agent> people;
        ASSERT_TRUE(people.Resize(2));
        Counters stats;
        for (int i = 0; i < 2; ++i) {
            auto& a = people[i];
            a.motion.at = VertexId(i);
            a.id = AgentId(i);
            a.traits.speed = 100;
            ASSERT_TRUE(initializeKnowledge(b, a));
            world.cells[i].occupant = AgentId(i);
        }
        world.cells[2].fire = obstruct;
        people[0].motion.blockedTicks = 4;
        people[0].traits.selfishness = 95;
        auto& victim = people[1];
        auto path = Path::Create(1);
        ASSERT_TRUE(path);
        ASSERT_TRUE(victim.navigation.follow(Move(*path), Reason::Routine));
        DynamicArray<Intent> intents;
        ASSERT_TRUE(intents.Append({AgentId(0), VertexId(1), 100}));
        ASSERT_TRUE(intents.Append({AgentId(1), VertexId(0), 0}));
        Movement movement{b, c, world, people, stats, 0};
        ASSERT_TRUE(movement.resolveIntents(intents));
        ASSERT_TRUE(!people[0].moving() && stats.attempts == 1 && stats.pushes == int(!obstruct));
        if (obstruct) {
            ASSERT_TRUE(!victim.destination() && world.cells[1].occupant == AgentId(1));
            continue;
        }
        ASSERT_TRUE(victim.destination() == VertexId(2) && victim.motion.at == VertexId(1) && victim.state == State::Stumble);
        ASSERT_TRUE(victim.navigation.path().vertices.GetCount() == 0 && world.cells[1].occupant == AgentId(1) &&
              world.cells[2].occupant == AgentId(1));
        while (victim.moving())
            ASSERT_TRUE(movement.advanceTransit(victim));
        ASSERT_TRUE(victim.motion.at == VertexId(2) && world.cells[1].occupant == std::nullopt && victim.motion.readyAt > 0);
        EXPECT_FALSE(victim.knowledge.passable(VertexId(1), 1));
        EXPECT_TRUE(victim.knowledge.passable(VertexId(1), 30));
        intents[0].target = VertexId(3);
        ASSERT_TRUE(!movement.resolveIntents(intents));
    }
}
TEST(Events, PreservesSameTickOrderAndHelicopterCapacity) {
    auto fixtureResult = fixture(9, 1, "ED.H.H.H.", Map::Evolution);
    ASSERT_TRUE(fixtureResult) << fixtureResult.error().message;
    const auto& b = *fixtureResult;
    auto c = config(4);
    c.map = Map::Evolution;
    c.capacity = 1;
    auto s = Simulation::create(b, c);
    ASSERT_TRUE(s);
    ASSERT_TRUE(s->schedule({0, EventType::CloseExit, VertexId(0)}));
    ASSERT_TRUE(s->schedule({0, EventType::OpenExit, VertexId(0)}));
    ASSERT_TRUE(s->step());
    ASSERT_TRUE(!s->state().cells[0].closed);
    for (int i = 1; i < 200; ++i) {
        ASSERT_TRUE(s->step());
        ASSERT_NO_FATAL_FAILURE(expectOccupancyInvariants(*s));
    }
    ASSERT_TRUE(s->state().helicopter);
    int before = s->rescued();
    ASSERT_TRUE(s->step());
    ASSERT_TRUE(!s->state().helicopter && s->state().passengers == 1 && s->rescued() == before + 1);
    ASSERT_TRUE(s->step() && s->rescued() == before + 1);
    ASSERT_NO_FATAL_FAILURE(expectOccupancyInvariants(*s));

    ASSERT_TRUE(!s->schedule({s->tick(), EventType::Spread, VertexId(0), 255}));
}

TEST(Events, FireSpreadsInWavesAndStopsAtClosedDoor) {
    auto corridorResult = fixture(9, 1, "E...D....");
    ASSERT_TRUE(corridorResult) << corridorResult.error().message;
    const auto& corridor = *corridorResult;
    auto fireConfig = config();
    fireConfig.alarmTick = 250;
    auto fire = Simulation::create(corridor, fireConfig);
    ASSERT_TRUE(fire);
    ASSERT_TRUE(fire->schedule({0, EventType::Block, VertexId(4)}));
    ASSERT_TRUE(fire->schedule({0, EventType::Ignite, VertexId(3)}));
    while (fire->tick() <= 225) {
        ASSERT_TRUE(fire->step());
        ASSERT_NO_FATAL_FAILURE(expectOccupancyInvariants(*fire));
        if (fire->tick() == 75) ASSERT_FALSE(fire->state().cells[2].fire);
        if (fire->tick() == 76) ASSERT_TRUE(fire->state().cells[2].fire && !fire->state().cells[1].fire);
    }
    ASSERT_TRUE(fire->state().cells[0].fire);
    ASSERT_TRUE(!fire->state().cells[4].fire && !fire->state().cells[5].smoke);
}

TEST(Events, FireSpreadsUpOpenStairIntoNextFloor) {
    auto b = stairFixture(false);
    ASSERT_TRUE(b);
    const auto& well = b->wells()[0];
    const auto origin = b->cell(well.at(-1, 0, 0)).vertex;
    const auto flight = b->cell(well.at(-1, 1, 0)).vertex;
    const auto landing = well.at(1, 0, 1);
    const auto upper = b->cell(landing).vertex;
    const auto corridor = b->cell({landing.x + 1, landing.y, landing.floor}).vertex;

    for (int openAt : {0, 775, -1}) {
        SCOPED_TRACE(openAt);
        WorldState world;
        ASSERT_TRUE(world.initialize(*b));
        EventSchedule schedule;
        ASSERT_TRUE(schedule.add(*b, 0, {0, EventType::Ignite, origin, 1}));
        if (openAt != 0) ASSERT_TRUE(schedule.add(*b, 0, {0, EventType::CloseStairs, upper}));
        if (openAt > 0) ASSERT_TRUE(schedule.add(*b, 0, {openAt, EventType::OpenStairs, upper}));
        for (int tick = 0; tick <= 925; ++tick) {
            while (auto event = schedule.takeDue(tick))
                ASSERT_TRUE(applyHazard(*b, world, schedule, *event));
            if (tick == 50) {
                EXPECT_TRUE(world.cells[flight.Index()].fire);
                EXPECT_FALSE(world.cells[upper.Index()].fire);
            }
            if (tick == openAt) EXPECT_FALSE(world.cells[upper.Index()].fire);
        }
        EXPECT_EQ(world.cells[upper.Index()].fire, openAt >= 0);
        EXPECT_EQ(world.cells[corridor.Index()].fire, openAt >= 0);
    }
}

TEST(Events, AutomaticScenarioStartsOnlyOneFire) {
    auto b = fixture(9, 1, "E........");
    ASSERT_TRUE(b);
    auto c = config();
    c.hazards = true;
    c.incidents.probability = 100;
    auto scenario = Scenario::create(*b, c);
    ASSERT_TRUE(scenario);
    const auto& events = scenario->schedule().entries();
    int fires = 0;
    for (int i = 0; i < events.GetSize(); ++i) fires += events[i].type == EventType::Ignite;
    EXPECT_EQ(fires, 1);
}

TEST(Events, UpdatesSmokeLightExitBoardsAndTemporaryZones) {
    Layout layout;
    layout.width = 11;
    layout.height = layout.floors = 1;
    ASSERT_TRUE(layout.cells.Resize(11));
    layout.cells[5].tile = Tile::Door;
    layout.cells[10].tile = Tile::Exit;
    auto b = materialize(layout);
    ASSERT_TRUE(b);
    WorldState world;
    ASSERT_TRUE(world.initialize(*b));
    EventSchedule schedule;

    const Event sequence[]{
        {0, EventType::Block, VertexId(5)},
        {0, EventType::Smoke, VertexId(4), 4, 3, 60},
        {0, EventType::DarkenFloor, VertexId(0)},
        {0, EventType::DisableExitBoard, VertexId(10)},
        {0, EventType::AddObstacle, VertexId(2)},
        {2, EventType::RestrictZone, VertexId(0), 2, 1, 15},
        {6, EventType::RestrictZone, VertexId(1), 1, 1, 30},
        {30, EventType::LightFloor, VertexId(1)},
        {30, EventType::EnableExitBoard, VertexId(10)},
        {30, EventType::RemoveObstacle, VertexId(2)},
    };
    for (const auto& event : sequence)
        ASSERT_TRUE(schedule.add(*b, 0, event));

    for (int tick = 0; tick <= 100; ++tick) {
        while (auto event = schedule.takeDue(tick))
            ASSERT_TRUE(applyHazard(*b, world, schedule, *event));
        if (tick == 0) ASSERT_TRUE(world.darkFloors[0] && world.cells[10].exitBoardOff && impassable(world.cells[2]));
        if (tick == 8) {
            ASSERT_TRUE(world.cells[4].smoke == 3 && world.cells[3].smoke == 2);
            ASSERT_TRUE(!world.cells[5].smoke && !world.cells[6].smoke);
        }
        if (tick == 17) ASSERT_TRUE(world.cells[0].restrictedUntil == 36 && world.cells[2].restrictedUntil == 36);
        if (tick == 30) ASSERT_TRUE(!world.darkFloors[0] && !world.cells[10].exitBoardOff && impassable(world.cells[2]));
        if (tick == 36) ASSERT_TRUE(!impassable(world.cells[2]));
    }
    ASSERT_TRUE(!world.cells[3].smoke && !world.cells[4].smoke);
    ASSERT_TRUE(!applyHazard(*b, world, schedule, {0, EventType::CloseStairs, VertexId(0)}));
    ASSERT_TRUE(!applyHazard(*b, world, schedule, {0, EventType::DisableExitBoard, VertexId(2)}));

    Agent agent;
    agent.traits.knowsPlan = false;
    agent.motion.at = VertexId(6);
    auto cfg = config();
    cfg.vision = 6;
    cfg.fov = 360;
    ASSERT_TRUE(initializeKnowledge(*b, agent));
    const auto exit = VertexId(10);
    EXPECT_FALSE(agent.knowledge.recall(exit).exit);
    world.cells[10].exitBoardOff = true;
    ASSERT_TRUE(observe(*b, world.cells, agent, 0, cfg));
    EXPECT_TRUE(agent.knowledge.knows(exit));
    EXPECT_FALSE(agent.knowledge.recall(exit).exit);
    EXPECT_FALSE(impassable(world.cells[10]));
    world.cells[10].exitBoardOff = false;
    ASSERT_TRUE(observe(*b, world.cells, agent, 1, cfg));
    EXPECT_TRUE(agent.knowledge.recall(exit).exit);
    const int light = agent.knowledge.visible.GetSize();
    world.cells[10].exitBoardOff = true;
    ASSERT_TRUE(observe(*b, world.cells, agent, 2, cfg, true));
    EXPECT_TRUE(agent.knowledge.recall(exit).exit);
    ASSERT_TRUE(agent.knowledge.visible.GetSize() < light);
}

TEST(Diagnostics, RecordsTraceWithoutChangingRun) {
    auto buildingResult = fixture(12, 1, "...........E");
    ASSERT_TRUE(buildingResult) << buildingResult.error().message;
    const auto& building = *buildingResult;
    auto cfg = config(4);
    cfg.limit = 200;
    auto scenario = Scenario::create(building, cfg);
    ASSERT_TRUE(scenario);
    auto plain = Simulation::create(*scenario);
    auto observed = Simulation::create(*scenario);
    ASSERT_TRUE(plain && observed);
    ASSERT_TRUE(observed->enableTelemetry() && observed->watchAgent(0));
    ASSERT_TRUE(!observed->watchAgent(4));
    for (int tick = 0; tick < cfg.limit; ++tick) {
        ASSERT_TRUE(plain->step() && observed->step());
        for (int i = 0; i < cfg.people; ++i) {
            const auto& left = plain->agents()[i];
            const auto& right = observed->agents()[i];
            ASSERT_TRUE(left.motion.at == right.motion.at && left.destination() == right.destination());
            ASSERT_TRUE(left.navigation.reason == right.navigation.reason && left.state == right.state);
        }
    }
    ASSERT_TRUE(csvRow(*plain, 0) == csvRow(*observed, 0));
    const auto& trace = observed->agentTrace();
    ASSERT_TRUE(trace.size > 1 && trace.search.tick >= 0 && trace.search.count > 0);
    ASSERT_TRUE(trace.search.target == VertexId(11) && trace.position(trace.size - 1) == VertexId(11));
    ASSERT_TRUE(observed->cellTelemetry()[11].evacuated == uint32_t(plain->rescued()));
    ASSERT_TRUE(plain->cellTelemetry().IsEmpty());

    ASSERT_TRUE(plain->watchAgent(0));
    const auto& recent = plain->agentTrace();
    ASSERT_GT(recent.size, 1);
    ASSERT_LE(recent.size, trace.size);
    for (int i = 0; i < recent.size; ++i)
        EXPECT_EQ(recent.position(i), trace.position(trace.size - recent.size + i));
}

TEST(Scenario, ForksIndependentRunsFromSharedInputs) {
    auto fixtureResult = fixture(5, 1, ".DDDE");
    ASSERT_TRUE(fixtureResult) << fixtureResult.error().message;
    const auto& b = *fixtureResult;
    DynamicArray<Event> input;
    ASSERT_TRUE(input.Append({0, EventType::Block, VertexId(1)}));
    ASSERT_TRUE(input.Append({0, EventType::Unblock, VertexId(1)}));
    auto source = Scenario::create(b, config(), input);
    ASSERT_TRUE(source && source->population().GetSize() == 1);
    input[1].target = VertexId(0);
    ASSERT_TRUE(!Scenario::create(b, config(), input));

    auto a = Simulation::create(*source);
    auto f = Simulation::create(*source);
    ASSERT_TRUE(a && f && &a->layout().graph() == &f->layout().graph());
    ASSERT_TRUE(a->schedule({0, EventType::Block, VertexId(1)}));
    ASSERT_TRUE(a->schedule({0, EventType::Ignite, VertexId(3)}));
    ASSERT_TRUE(a->step() && f->step());
    ASSERT_TRUE(a->state().cells[1].closed && !f->state().cells[1].closed);
    ASSERT_TRUE(a->state().cells[3].fire && !f->state().cells[3].fire);
    bool spreadScheduled = false;
    for (int i = 0; i < a->script().GetSize(); ++i)
        spreadScheduled |= a->script()[i].type == EventType::Spread;
    ASSERT_TRUE(spreadScheduled);
    const auto csv = csvRow(*a, 0);
    EXPECT_NE(csv.find("0:5:3"), std::string::npos);
    EXPECT_EQ(csv.find("60:6:3"), std::string::npos);
    ASSERT_TRUE(f->script().GetSize() == 3 && source->schedule().entries().GetSize() == 3);

    auto replay = Simulation::create(*source);
    ASSERT_TRUE(replay && replay->tick() == 0 && !replay->state().alarm);
    ASSERT_TRUE(replay->step() && csvRow(*replay, 0) == csvRow(*f, 0));
    ASSERT_TRUE(replay->agents()[0].destination() == f->agents()[0].destination());
    auto moved = Move(*source);
    ASSERT_TRUE(!Simulation::create(*source) && Simulation::create(moved));

    WorldState world;
    EventSchedule schedule;
    ASSERT_TRUE(!applyHazard(b, world, schedule, {0, EventType::Smoke, VertexId(1)}));
    ASSERT_TRUE(world.initialize(b));
    ASSERT_TRUE(!applyHazard(b, world, schedule, {0, EventType::Block, VertexId(-1)}));
    ASSERT_TRUE(world.affected.IsEmpty());
}

TEST(Knowledge, PreservesSparsePagesAndResetsBetweenLayouts) {
    // Границы страниц и групп, включая неполную последнюю страницу рёбер.
    Layout layout;
    layout.width = 16386;
    layout.height = layout.floors = 1;
    ASSERT_TRUE(layout.cells.Resize(layout.width));
    layout.cells[layout.width - 1].tile = Tile::Exit;
    auto b = materialize(layout);
    ASSERT_TRUE(b);
    Knowledge k;
    ASSERT_TRUE(k.initialize(*b, false));
    const auto unknown = k.learnCell(VertexId(-1));
    ASSERT_FALSE(unknown);
    EXPECT_EQ(unknown.error().code, ErrorCode::OutOfRange);
    for (int i : {0, 31, 32, 511, 512, 1023, 1024, 16383, 16384}) {
        ASSERT_TRUE(!k.knows(EdgeId(i)));
        ASSERT_TRUE(k.learnCell(VertexId(i)) && k.learnCell(VertexId(i + 1)));
        ASSERT_TRUE(k.learn(EdgeId(i)) && k.knows(EdgeId(i)));
        ASSERT_TRUE(k.visit(VertexId(i), i));
    }
    ASSERT_TRUE(k.recognizeExit(VertexId(16385)));
    ASSERT_TRUE(k.exits == 1 && !k.knows(EdgeId(1)) && !k.knows(VertexId(1000)));
    ASSERT_TRUE(k.visitedAt(VertexId(31)) == 31 && k.visitedAt(VertexId(32)) == 32);
    ASSERT_TRUE(k.observedAt(VertexId(-1)) == Memory::never && k.visitedAt(VertexId(INT_MAX)) == Memory::never);
    ASSERT_TRUE(!k.visit(VertexId(0), Memory::never) && !k.block(VertexId(0), -1));
    ASSERT_TRUE(!k.inspect(VertexId(0), 16) && !k.avoid(VertexId(0), 65536));
    ASSERT_TRUE(k.inspect(VertexId(0), 2) && k.inspect(VertexId(0), 1) && k.recall(VertexId(0)).inspected == 3);
    ASSERT_TRUE(k.block(VertexId(0), 1) && !k.passable(VertexId(0), 300) && k.passable(VertexId(0), 301));
    ASSERT_TRUE(k.visible.Append(VertexId(0)));
    ASSERT_TRUE(k.initialize(*b, true) && k.visible.IsEmpty() && k.knows(VertexId(1000)));
    ASSERT_TRUE(k.visitedAt(VertexId(31)) == Memory::never && k.passable(VertexId(0), 1));
    ASSERT_TRUE(k.initialize(*b, false) && !k.knows(EdgeId(0)) && !k.knows(VertexId(0)) && !k.exits);
}

TEST(Routing, RejectsMalformedPathWithoutLosingCurrentStep) {
    NavigationState navigation;
    ASSERT_TRUE(navigation.followStep(VertexId(0), VertexId(1), EdgeId(0)));
    const auto invalid = navigation.follow(Path{}, Reason::Explore);
    ASSERT_FALSE(invalid.has_value());
    EXPECT_EQ(invalid.error().code, ErrorCode::InvalidState);
    EXPECT_EQ(navigation.next(), VertexId(1));
    EXPECT_EQ(navigation.routeReason(), Reason::LocalStep);
    navigation.advance();
    EXPECT_FALSE(navigation.next());
}

TEST(Routing, RejectsUnknownAndUnavailableSteps) {
    auto fixtureResult = fixture(4, 1, "...E");
    ASSERT_TRUE(fixtureResult) << fixtureResult.error().message;
    const auto& b = *fixtureResult;
    Agent a;
    a.traits.knowsPlan = false;
    a.motion.at = VertexId(0);
    ASSERT_TRUE(initializeKnowledge(b, a));
    RoutingTest routing;
    ASSERT_TRUE(a.knowledge.inspect(VertexId(0), 15));
    ASSERT_TRUE(routing.plan(a, 0));
    EXPECT_FALSE(a.navigation.next());
    ASSERT_TRUE(a.knowledge.learnCell(VertexId(1)));
    ASSERT_TRUE(routing.plan(a, 1));
    EXPECT_FALSE(a.navigation.next());
    ASSERT_TRUE(a.knowledge.learn(EdgeId(0)));
    ASSERT_TRUE(a.knowledge.avoid(VertexId(1), 5));
    ASSERT_TRUE(routing.plan(a, 4));
    EXPECT_FALSE(a.navigation.next());
    ASSERT_TRUE(routing.plan(a, 35));
    ASSERT_EQ(a.navigation.next(), VertexId(1));
    ASSERT_EQ(a.navigation.target(), VertexId(1));
    ASSERT_TRUE(a.knowledge.learnCell(VertexId(2)));
    ASSERT_TRUE(a.knowledge.inspect(VertexId(1), 15));
    ASSERT_TRUE(a.knowledge.learn(EdgeId(1)));
    a.navigation.invalidate(36);
    ASSERT_TRUE(routing.plan(a, 36));
    EXPECT_EQ(a.navigation.target(), VertexId(2));
    EXPECT_EQ(a.navigation.path().edges.GetCount(), 2);
}

TEST(Experiment, ReplaysScenarioFromBuildingDeterministically) {
    auto b = generate(Map::Bunker, 17);
    ASSERT_TRUE(b);
    auto c = config(60);
    c.map = Map::Bunker;
    c.profiles = standardMix(30, 30);
    c.hazards = true;
    c.alarmTick = 20;
    c.selfish = 100;
    c.limit = 600;
    auto shared = Scenario::create(*b, c);
    ASSERT_TRUE(shared);
    auto run = Simulation::create(*shared);
    auto replay = Simulation::create(*b, c);
    ASSERT_TRUE(run && replay);
    auto less = c;
    less.people = 5;
    auto small = Simulation::create(*b, less);
    ASSERT_TRUE(small);
    ASSERT_EQ(run->script().GetSize(), small->script().GetSize());
    for (int i = 0; i < run->script().GetSize(); ++i) {
        auto x = run->script()[i], y = small->script()[i];
        ASSERT_TRUE(x.tick == y.tick && x.type == y.type && x.target == y.target);
    }
    for (int i = 0; i < c.people; ++i) {
        const auto& left = run->agents()[i].traits;
        const auto& right = replay->agents()[i].traits;
        ASSERT_EQ(left.speed, right.speed);
        ASSERT_EQ(left.angle, right.angle);
        ASSERT_EQ(left.radius, right.radius);
        ASSERT_EQ(left.recognition, right.recognition);
        ASSERT_EQ(left.profile, right.profile);
    }
    for (int tick = 0; tick < c.limit; ++tick) {
        ASSERT_TRUE(run->step() && replay->step());
        ASSERT_NO_FATAL_FAILURE(expectOccupancyInvariants(*run));
        ASSERT_NO_FATAL_FAILURE(expectOccupancyInvariants(*replay));
        ASSERT_EQ(run->rescued(), replay->rescued());
        for (int i = 0; i < c.people; ++i) {
            ASSERT_EQ(run->agents()[i].motion.at, replay->agents()[i].motion.at);
            ASSERT_EQ(run->agents()[i].destination(), replay->agents()[i].destination());
        }
    }
    EXPECT_EQ(csvRow(*run, 0), csvRow(*replay, 0));
    const auto& counters = run->counters();
    EXPECT_GT(counters.dijkstra, 0);
    EXPECT_GT(counters.settled, 0);
    EXPECT_GT(counters.pushes, 0);
    EXPECT_GE(counters.attempts, counters.pushes);
    const auto metrics = measure(*run);
    EXPECT_EQ(metrics.active + metrics.evacuated, c.people);
    if (run->rescued() < c.people)
        EXPECT_NE(csvRow(*run, 0).find(",0,,"), std::string::npos);
}

TEST(Scenario, AdultProfilesVaryIndependentlyOfFamiliarity) {
    auto cfg = config(1500);
    auto staff = Scenario::create(cfg);
    ASSERT_TRUE(staff);
    cfg.profiles = standardMix(0, 0);
    auto strangers = Scenario::create(staff->layout(), cfg);
    ASSERT_TRUE(strangers);
    cfg.profiles = standardMix(0, 100);
    auto visitors = Scenario::create(staff->layout(), cfg);
    ASSERT_TRUE(visitors);
    const Distribution profiles[]{viewDistance, viewAngle, walkingSpeed, recognitionPercent};
    double sum[4]{}, squares[4]{};
    for (int i = 0; i < cfg.people; ++i) {
        const auto& a = staff->population()[i];
        const std::array values{a.traits.radius, a.traits.angle, a.traits.speed, a.traits.recognition};
        for (const auto* other : {&strangers->population()[i], &visitors->population()[i]}) {
            const auto& traits = other->traits;
            ASSERT_NE(a.traits.profile, traits.profile);
            ASSERT_EQ(a.at, other->at);
            ASSERT_EQ(a.heading, other->heading);
            ASSERT_EQ(values, (std::array{traits.radius, traits.angle, traits.speed, traits.recognition}));
        }
        for (int j = 0; j < 4; ++j) {
            ASSERT_GE(values[j], profiles[j].minimum);
            ASSERT_LE(values[j], profiles[j].maximum);
            sum[j] += values[j];
            squares[j] += values[j] * values[j];
        }
    }
    for (int j = 0; j < 4; ++j) {
        const double mean = sum[j] / cfg.people;
        EXPECT_NEAR(mean, profiles[j].mean, .15 * profiles[j].deviation);
        EXPECT_NEAR(std::sqrt(squares[j] / cfg.people - mean * mean), profiles[j].deviation,
                    .15 * profiles[j].deviation);
    }
    cfg.vision = maximumVision;
    EXPECT_TRUE(validate(cfg));
    ++cfg.vision;
    EXPECT_FALSE(validate(cfg));
}

TEST(Perception, SameGeometryRequiresIndividualRecognitionAtFifteenMetres) {
    auto b = fixture(26, 1, ".........................E");
    ASSERT_TRUE(b);
    WorldState world;
    ASSERT_TRUE(world.initialize(*b));
    for (int factor : {65, 130}) {
        Agent a;
        a.traits.knowsPlan = false;
        a.traits.recognition = factor;
        ASSERT_TRUE(initializeKnowledge(*b, a));
        ASSERT_TRUE(observe(*b, world.cells, a, 0, config()));
        ASSERT_TRUE(a.knowledge.knows(VertexId(25)));
        EXPECT_EQ(a.knowledge.recall(VertexId(25)).exit, factor == 130);
    }
}

TEST(Evacuation, StrangerLeavesRoomThroughObservedDoor) {
    Layout layout;
    layout.width = 10;
    layout.height = 3;
    layout.floors = 1;
    ASSERT_TRUE(layout.cells.Resize(30));
    for (int i = 0; i < 30; ++i) layout.cells[i].tile = i / 10 == 1 ? Tile::Floor : Tile::Wall;
    layout.cells[15].tile = Tile::Door;
    layout.cells[9].tile = Tile::Exit;
    ASSERT_TRUE(layout.rooms.Append({FloorId(0), {0, 1, 5, 2}, RoomKind::Office}));
    ASSERT_TRUE(layout.portals.Append({0, 0, {5, 1, 0}}));
    auto b = materialize(layout);
    ASSERT_TRUE(b) << b.error().message;
    auto cfg = config();
    cfg.profiles = standardMix(0, 0);
    cfg.vision = 3;
    cfg.fov = 360;
    cfg.seed = 14;
    auto sim = Simulation::create(*b, cfg);
    ASSERT_TRUE(sim);
    const auto& a = sim->agents()[0];
    ASSERT_EQ(b->cell(b->point(a.motion.at)).place, Place::Room);
    bool choseDoor = false, inCorridor = false;
    while (!sim->finished() && sim->tick() < 200) {
        ASSERT_TRUE(sim->step());
        choseDoor |= a.navigation.routeReason() == Reason::Door &&
                     a.navigation.target() == b->cell({5, 1, 0}).vertex;
        inCorridor |= a.knowledge.recall(a.motion.at).place == Place::Corridor;
    }
    EXPECT_TRUE(choseDoor);
    EXPECT_TRUE(inCorridor);
    EXPECT_EQ(sim->rescued(), 1);
}

TEST(Routing, StairRemainsGoalOutOfSightUntilBlocked) {
    auto b = stairFixture(false);
    ASSERT_TRUE(b);
    WorldState world;
    ASSERT_TRUE(world.initialize(*b));
    const auto landing = b->cell({2, 1, 0}).vertex;
    Agent a;
    a.traits.knowsPlan = false;
    a.motion.at = b->cell({12, 1, 0}).vertex;
    a.motion.heading = 2;
    ASSERT_TRUE(initializeKnowledge(*b, a));
    RoutingTest routing;
    ASSERT_TRUE(observe(*b, world.cells, a, 0, config()));
    ASSERT_TRUE(routing.plan(a, 0));
    EXPECT_EQ(a.navigation.routeReason(), Reason::Stairs);
    ASSERT_EQ(a.navigation.target(), landing);
    EXPECT_FALSE(a.knowledge.knows(b->cell({4, 1, 1}).vertex));
    const auto searches = routing.stats.dijkstra;
    a.motion.gaze = 0;
    ASSERT_TRUE(observe(*b, world.cells, a, 1, config()));
    ASSERT_EQ(a.knowledge.observedAt(landing), 0);
    ASSERT_TRUE(routing.plan(a, 1));
    EXPECT_EQ(a.navigation.target(), landing);
    EXPECT_EQ(routing.stats.dijkstra, searches);
    ASSERT_TRUE(a.knowledge.block(landing, 2));
    ASSERT_TRUE(routing.plan(a, 2));
    EXPECT_NE(a.navigation.target(), landing);
    EXPECT_EQ(a.navigation.replannedAt, 2);
}

TEST(Routing, RecognizedExitImmediatelyPreemptsExploration) {
    auto b = fixture(12, 1, "...........E");
    ASSERT_TRUE(b);
    WorldState world;
    ASSERT_TRUE(world.initialize(*b));
    Agent a;
    a.traits.knowsPlan = false;
    ASSERT_TRUE(initializeKnowledge(*b, a));
    auto cfg = config();
    cfg.vision = 2;
    RoutingTest routing;
    ASSERT_TRUE(observe(*b, world.cells, a, 0, cfg));
    ASSERT_TRUE(routing.plan(a, 0));
    ASSERT_TRUE(a.navigation.next());
    EXPECT_EQ(a.navigation.routeReason(), Reason::Explore);
    const auto initialSearches = routing.stats.dijkstra;
    ASSERT_TRUE(observe(*b, world.cells, a, 1, config()));
    ASSERT_TRUE(routing.plan(a, 1));
    EXPECT_EQ(a.navigation.routeReason(), Reason::ExitRoute);
    EXPECT_EQ(a.navigation.target(), VertexId(11));
    EXPECT_EQ(routing.stats.dijkstra, initialSearches + 1);
}

TEST(Routing, VisibleExitAcrossUnknownGapOnlyAllowsKnownSteps) {
    auto b = fixture(6, 1, ".....E");
    ASSERT_TRUE(b);
    WorldState world;
    ASSERT_TRUE(world.initialize(*b));
    Agent a;
    a.traits.knowsPlan = false;
    ASSERT_TRUE(initializeKnowledge(*b, a));
    auto near = config();
    near.vision = 2;
    ASSERT_TRUE(observe(*b, world.cells, a, 0, near));
    ASSERT_TRUE(a.knowledge.learnCell(VertexId(5)));
    ASSERT_TRUE(a.knowledge.recognizeExit(VertexId(5)));
    ASSERT_FALSE(a.knowledge.knows(VertexId(4)));
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(a, 0));
    EXPECT_EQ(a.navigation.routeReason(), Reason::Explore);
    EXPECT_EQ(a.navigation.target(), VertexId(3));
    ASSERT_TRUE(observe(*b, world.cells, a, 1, config()));
    ASSERT_TRUE(routing.plan(a, 1));
    EXPECT_EQ(a.navigation.routeReason(), Reason::ExitRoute);
    EXPECT_EQ(a.navigation.target(), VertexId(5));
}

TEST(Diagnostics, FinalReachabilitySeparatesClosedDoorFromShortHorizon) {
    auto b = fixture(3, 1, ".DE");
    ASSERT_TRUE(b);
    auto cfg = config();
    cfg.limit = 1;
    cfg.profiles = standardMix(0, 0);
    for (bool closed : {false, true}) {
        DynamicArray<Event> events;
        if (closed) ASSERT_TRUE(events.Append({0, EventType::Block, VertexId(1)}));
        auto scenario = Scenario::create(*b, cfg, events);
        ASSERT_TRUE(scenario);
        std::ostringstream roster;
        auto result = runExperiment(*scenario, &roster);
        ASSERT_TRUE(result);
        EXPECT_EQ(result->metrics.evacuated, 0);
        EXPECT_TRUE(roster.str().ends_with(closed ? ",-1,strangers\n" : ",2,strangers\n")) << roster.str();
    }
}

TEST(Routing, VisitorReturnsAlongRememberedSegmentWithoutKnowingExit) {
    auto b = fixture(130, 1, ("E" + std::string(129, '.')).c_str());
    ASSERT_TRUE(b);
    auto cfg = config();
    cfg.profiles = standardMix(0, 100);
    cfg.seed = 3;
    auto scenario = Scenario::create(*b, cfg);
    ASSERT_TRUE(scenario);
    Agent visitor;
    visitor.motion.at = scenario->population()[0].at;
    visitor.traits = scenario->population()[0].traits;
    ASSERT_TRUE(initializeKnowledge(*b, visitor));
    ASSERT_TRUE(scenario->recallArrival(visitor));
    const auto anchor = visitor.knowledge.returnTo;
    ASSERT_GT(anchor.Index(), 0);
    EXPECT_FALSE(visitor.knowledge.knows(VertexId(anchor.Index() - 1)));
    EXPECT_EQ(visitor.knowledge.exits, 0);
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(visitor, 0));
    EXPECT_EQ(visitor.navigation.routeReason(), Reason::Return);
    EXPECT_EQ(visitor.navigation.target(), anchor);
    EXPECT_GE(visitor.navigation.path().edges.GetCount(), 18);
}

TEST(Evacuation, StrangersQueueWithoutFollowingEachOtherInCircles) {
    auto b = fixture(20, 1, "...................E");
    ASSERT_TRUE(b);
    auto cfg = config(8);
    cfg.profiles = standardMix(0, 0);
    cfg.selfish = 0;
    cfg.fov = 360;
    cfg.limit = 1000;
    auto sim = Simulation::create(*b, cfg);
    ASSERT_TRUE(sim);
    while (!sim->finished()) {
        ASSERT_TRUE(sim->step());
        ASSERT_NO_FATAL_FAILURE(expectOccupancyInvariants(*sim));
    }
    EXPECT_EQ(sim->rescued(), cfg.people);
    EXPECT_GT(sim->counters().conflicts, 0);
    for (int i = 0; i < cfg.people; ++i) EXPECT_EQ(sim->agents()[i].metrics.cycles, 0);
}

TEST(Movement, YieldsToCyclesAtTheFrontOrInsideTheQueue) {
    auto b = fixture(4, 2, "...E" "....");
    ASSERT_TRUE(b);
    for (int lastTarget : {4, 1, 6}) {
        // Свободный выход из очереди, общий цикл или встречная пара впереди.
        const int queue[] = {1, 2, 6, 5, lastTarget};
        WorldState world;
        ASSERT_TRUE(world.initialize(*b));
        world.alarm = true;
        DynamicArray<Agent> people;
        DynamicArray<Intent> intents;
        ASSERT_TRUE(people.Resize(4));
        for (int i = 0; i < 4; ++i) {
            auto& a = people[i];
            a.id = AgentId(i);
            a.motion.at = VertexId(queue[i]);
            a.motion.blockedTicks = 28;
            a.traits.speed = 100;
            ASSERT_TRUE(initializeKnowledge(*b, a));
            const VertexId target(queue[i + 1]);
            ASSERT_TRUE(b->graph().ForEachOutgoing(a.motion.at, [&](VertexId v, EdgeId e) -> Status {
                if (v == target) return a.navigation.followStep(a.motion.at, v, e);
                return {};
            }));
            ASSERT_EQ(a.navigation.next(), target);
            world.cells[queue[i]].occupant = a.id;
            ASSERT_TRUE(intents.Append({a.id, target, uint32_t(4 - i)}));
        }
        Counters stats;
        auto cfg = config(4);
        Movement movement{*b, cfg, world, people, stats, 259};
        ASSERT_TRUE(movement.resolveIntents(intents));
        if (lastTarget != 4) {
            EXPECT_EQ(people[0].destination(), VertexId(0));
            EXPECT_EQ(world.cells[1].occupant, AgentId(0));
        } else {
            EXPECT_FALSE(people[0].moving());
            EXPECT_EQ(people[0].navigation.next(), VertexId(2));
            EXPECT_EQ(people[3].destination(), VertexId(4));
            EXPECT_FALSE(world.cells[0].occupant);
        }
    }
}

static void expectYield(const Building& b, VertexId from, VertexId target, VertexId side) {
    const VertexId cells[]{from, target};
    WorldState world;
    ASSERT_TRUE(world.initialize(b));
    world.alarm = true;
    DynamicArray<Agent> people;
    DynamicArray<Intent> intents;
    ASSERT_TRUE(people.Resize(2));
    for (int i = 0; i < 2; ++i) {
        auto& a = people[i];
        a.id = AgentId(i);
        a.motion.at = cells[i];
        a.motion.blockedTicks = 12;
        a.traits.speed = 100;
        ASSERT_TRUE(initializeKnowledge(b, a));
        ASSERT_TRUE(a.navigation.followStep(a.motion.at, cells[1 - i], EdgeId(0)));
        world.cells[cells[i].Index()].occupant = a.id;
        ASSERT_TRUE(intents.Append({a.id, cells[1 - i], uint32_t(2 - i)}));
    }
    Counters stats;
    auto cfg = config(2);
    Movement movement{b, cfg, world, people, stats, 14};
    ASSERT_TRUE(movement.resolveIntents(intents));
    ASSERT_EQ(people[0].destination(), side);
    EXPECT_EQ(world.cells[from.Index()].occupant, AgentId(0));
    EXPECT_EQ(world.cells[side.Index()].occupant, AgentId(0));
    EXPECT_FALSE(people[1].moving());
    EXPECT_EQ(stats.pushes, 0);
    while (people[0].moving()) ASSERT_TRUE(movement.advanceTransit(people[0]));
    EXPECT_FALSE(world.cells[from.Index()].occupant);
    EXPECT_EQ(world.cells[side.Index()].occupant, AgentId(0));
    EXPECT_FALSE(people[0].knowledge.passable(from, movement.clock));
    EXPECT_TRUE(people[0].knowledge.passable(from, movement.clock + 15));
}

TEST(Movement, MutualBlockYieldsWithoutDroppingOriginReservation) {
    auto b = fixture(3, 2, "..E" "...");
    ASSERT_TRUE(b);
    expectYield(*b, VertexId(0), VertexId(1), VertexId(3));
}

TEST(Movement, CorridorYieldsToBlockedLandingWithoutPushing) {
    auto b = stairFixture(false);
    ASSERT_TRUE(b);
    const auto& well = b->wells()[0];
    auto at = [&](int lane) { return b->cell(well.at(lane, 0, 0)).vertex; };
    expectYield(*b, at(0), at(-1), at(1));
}

TEST(Evacuation, InformedStrangerWaitsForScheduledFlight) {
    auto b = fixture(40, 1, (".H" + std::string(37, 'D') + "E").c_str(), Map::Evolution);
    ASSERT_TRUE(b);
    auto cfg = config();
    cfg.map = Map::Evolution;
    cfg.profiles = standardMix(0, 0);
    cfg.fov = 360;
    auto sim = Simulation::create(*b, cfg);
    ASSERT_TRUE(sim);
    const auto& a = sim->agents()[0];
    // При создании уже выполнено первое наблюдение. Видна только ближняя площадка.
    EXPECT_EQ(a.knowledge.exits, 1);
    EXPECT_TRUE(a.knowledge.recall(VertexId(1)).pad);
    EXPECT_FALSE(a.knowledge.recall(VertexId(39)).exit);
    while (!sim->finished() && sim->tick() < 100) ASSERT_TRUE(sim->step());
    EXPECT_EQ(a.state, State::AtPad);
    EXPECT_TRUE(a.knowledge.recall(a.motion.at).pad);
    EXPECT_FALSE(sim->state().helicopter);
    while (!sim->finished()) ASSERT_TRUE(sim->step());
    EXPECT_EQ(a.metrics.evacuationTick, 200);
    EXPECT_EQ(a.navigation.reason, Reason::Boarded);
}

TEST(Evacuation, HospitalStrangersDoNotShuttleBetweenTwoCells) {
    Config cfg;
    cfg.map = Map::Hospital;
    cfg.seed = 42;
    cfg.people = 20;
    cfg.profiles = standardMix(0, 0);
    cfg.hazards = false;
    cfg.limit = 6000;
    auto scenario = Scenario::create(cfg);
    ASSERT_TRUE(scenario);
    auto sim = Simulation::create(*scenario);
    ASSERT_TRUE(sim);
    struct Track {
        VertexId previous{-1}, current{-1};
        bool reversed{};
    };
    std::vector<Track> tracks(cfg.people);
    while (!sim->finished()) {
        ASSERT_TRUE(sim->step());
        if (!sim->state().alarm) continue;
        for (int i = 0; i < cfg.people; ++i) {
            const auto at = sim->agents()[i].motion.at;
            auto& track = tracks[i];
            if (at == track.current) continue;
            const bool reversed = at == track.previous;
            ASSERT_FALSE(track.reversed && reversed) << "agent " << i << ", tick " << sim->tick();
            track = {track.current, at, reversed};
        }
    }
    EXPECT_EQ(sim->rescued(), cfg.people);
}

TEST(Evacuation, FinishesRoomInspectionAndClearsReversingStairQueue) {
    for (auto map : {Map::Hospital, Map::Bunker}) {
        Config cfg;
        cfg.map = map;
        cfg.seed = 7;
        cfg.people = 20;
        cfg.profiles = standardMix(0, map == Map::Hospital ? 100 : 0);
        cfg.hazards = map == Map::Bunker;
        cfg.limit = 12000;
        auto scenario = Scenario::create(cfg);
        ASSERT_TRUE(scenario);
        auto sim = Simulation::create(*scenario);
        ASSERT_TRUE(sim);
        while (!sim->finished()) {
            ASSERT_TRUE(sim->step());
            if (sim->tick() % 100 == 0) ASSERT_NO_FATAL_FAILURE(expectOccupancyInvariants(*sim));
        }
        EXPECT_EQ(sim->rescued(), cfg.people) << int(map);
    }
}

TEST(GraphAlgorithms, DirectedCostsSettleOnceAndRestoreAnyEarlierTarget) {
    UndirectedGraph<int, int> graph;
    for (int i = 0; i < 5; ++i) ASSERT_TRUE(graph.AddVertex(i));
    for (int i = 1; i < 5; ++i) ASSERT_TRUE(graph.AddEdge(VertexId(i-1), VertexId(i), 1));
    DijkstraWorkspace<int> search;
    auto weight = [](VertexId from, VertexId to, EdgeId, int w) { return from.Index() < to.Index() ? w : w+2; };
    int last{};
    auto record = [&](VertexId, int cost, Predecessor) -> Status { last = cost; return {}; };
    ASSERT_TRUE(search.Search(graph, VertexId(4), weight, [](VertexId v) { return v == VertexId(1); }, record));
    EXPECT_EQ(last, 9);
    auto route = search.Route(VertexId(3));
    ASSERT_TRUE(route);
    EXPECT_EQ(route->edges.GetCount(), 1);
    EXPECT_TRUE(search.Route(VertexId(0))->vertices.IsEmpty());
    ASSERT_TRUE(search.Search(graph, VertexId(0), weight, NeverStop{}, record));
    EXPECT_EQ(last, 4);
    EXPECT_EQ(search.Route(VertexId(2))->edges.GetCount(), 2);
    EXPECT_FALSE(search.Route(VertexId(-1)));
    for (int bad : {-1, INT_MAX}) {
        auto result = search.Search(graph, VertexId(0), [=](VertexId, VertexId, EdgeId, int) { return bad; },
                                    NeverStop{}, record);
        ASSERT_FALSE(result);
        EXPECT_EQ(result.error().code, bad < 0 ? ErrorCode::InvalidArgument : ErrorCode::Overflow);
    }
    ASSERT_TRUE(search.Search(graph, VertexId(1), weight, NeverStop{}, record));
    BfsWorkspace bfs;
    for (int stop : {3, 10}) {
        ASSERT_TRUE(bfs.Search(graph, VertexId(0), [=](VertexId v) { return v.Index() == stop; }));
        EXPECT_EQ(bfs.Route(VertexId(2), graph.EdgeCount())->edges.GetCount(), 2);
    }
}

static void learnPrefix(Agent& a, const Building& b, int count) {
    a.traits.knowsPlan = false;
    a.traits.speed = 120;
    ASSERT_TRUE(initializeKnowledge(b, a));
    for (int i = 0; i < count; ++i) ASSERT_TRUE(a.knowledge.learnCell(VertexId(i)));
    ASSERT_TRUE(b.graph().ForEachEdge([&](EdgeId e, VertexId u, VertexId v) -> Status {
        if (u.Index() < count && v.Index() < count) return a.knowledge.learn(e);
        return {};
    }));
}

TEST(Routing, ReactiveExploresWithLocalSteps) {
    auto b = fixture(7, 1, "......E");
    ASSERT_TRUE(b);
    Agent a;
    learnPrefix(a, *b, 5);
    for (int i = 0; i < 4; ++i) ASSERT_TRUE(a.knowledge.inspect(VertexId(i), 15));
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(a, 0, Strategy::Reactive));
    ASSERT_EQ(a.navigation.next(), VertexId(1));
    EXPECT_EQ(a.cognition.intent.kind, Goal::None);
    EXPECT_EQ(a.navigation.target(), VertexId(1));
    EXPECT_EQ(routing.stats.bfs, 0);
    EXPECT_EQ(routing.stats.dijkstra, 0);
    ASSERT_TRUE(a.knowledge.block(VertexId(1), 1));
    ASSERT_TRUE(routing.plan(a, 1, Strategy::Reactive));
    EXPECT_FALSE(a.navigation.next());

    auto& trace = routing.search.trace;
    trace.select(int(a.id));
    ASSERT_TRUE(a.knowledge.rememberArrival(VertexId(3)));
    ASSERT_TRUE(a.knowledge.observeCell(VertexId(1), false, 31, 0, false));
    ASSERT_TRUE(routing.plan(a, 31, Strategy::Reactive));
    EXPECT_EQ(routing.stats.bfs, 1);
    EXPECT_EQ(trace.search.kind, SearchKind::BreadthFirst);
    EXPECT_EQ(trace.search.target, VertexId(3));
}

TEST(Experiment, EachSelectedStrategyRunsToARecognizedExitAndLabelsItsCsv) {
    auto b = fixture(8, 1, ".......E");
    ASSERT_TRUE(b);
    for (const auto& option : strategies) {
        auto cfg = config();
        cfg.strategy = option.id;
        cfg.limit = 200;
        auto scenario = Scenario::create(*b, cfg);
        ASSERT_TRUE(scenario);
        auto run = runExperiment(*scenario);
        ASSERT_TRUE(run);
        EXPECT_EQ(run->metrics.evacuated, 1);
        EXPECT_EQ(run->csv.find(std::string("Hospital,42,") + option.name + ','), 0);
    }
    auto cfg = config();
    cfg.strategy = static_cast<Strategy>(999);
    EXPECT_FALSE(Scenario::create(*b, cfg));
    EXPECT_FALSE(parseStrategy("both"));
}

TEST(Cognitive, ExplorationPrefersForwardButAnExitOrDeadEndJustifiesReturning) {
    auto b = fixture(6, 1, "E.....");
    ASSERT_TRUE(b);
    for (bool deadEnd : {false, true}) {
        Agent a;
        a.motion.at = VertexId(2);
        a.motion.previous = VertexId(1);
        learnPrefix(a, *b, 6);
        for (int i = 0; i < 6; ++i)
            ASSERT_TRUE(a.knowledge.inspect(VertexId(i), i == 0 || i == 5 ? 7 : 15));
        RoutingTest routing;
        ASSERT_TRUE(routing.plan(a, 0));
        EXPECT_EQ(a.navigation.target(), VertexId(5));
        EXPECT_EQ(a.navigation.next(), VertexId(3));
        if (deadEnd) {
            ASSERT_TRUE(a.knowledge.block(VertexId(3), 1));
        } else {
            ASSERT_TRUE(a.knowledge.recognizeExit(VertexId(0)));
        }
        ASSERT_TRUE(routing.plan(a, 1));
        EXPECT_EQ(a.cognition.intent.kind, deadEnd ? Goal::Explore : Goal::Exit);
        EXPECT_EQ(a.navigation.next(), VertexId(1));
    }
}

TEST(Cognitive, DoorJustCrossedDoesNotPullExplorerOutOfAnUninspectedRoom) {
    auto b = fixture(4, 1, "D..E");
    ASSERT_TRUE(b);
    Agent a;
    a.motion.at = VertexId(1);
    a.motion.previous = VertexId(0);
    learnPrefix(a, *b, 3);
    auto& k = a.knowledge;
    ASSERT_TRUE(k.recognize(VertexId(0), Place::Door, 0));
    ASSERT_TRUE(k.recognize(VertexId(1), Place::Room, 0));
    ASSERT_TRUE(k.inspect(VertexId(0), 15));
    ASSERT_TRUE(k.inspect(VertexId(1), 15));
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(a, 1));
    EXPECT_EQ(a.navigation.next(), VertexId(2));
}

TEST(Cognitive, SearchLimitKeepsTheBestDistantBoundaryEvenWithNegativeUtility) {
    auto b = fixture(301, 1, (std::string(300, '.') + "E").c_str());
    ASSERT_TRUE(b);
    Agent a;
    learnPrefix(a, *b, 300);
    for (int i = 0; i < 300; ++i)
        ASSERT_TRUE(a.knowledge.inspect(VertexId(i), i == 65 || i == 75 ? 7 : 15));
    ASSERT_TRUE(a.knowledge.recognize(VertexId(75), Place::Junction, 0));
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(a, 0));
    EXPECT_EQ(routing.stats.settled, 256);
    EXPECT_LT(a.cognition.intent.score, 0);
    EXPECT_EQ(a.navigation.target(), VertexId(75));
    EXPECT_GT(a.cognition.widening, 0);
}

TEST(Cognitive, EqualObservationsGiveEqualUtilityAndFullPathDespiteHiddenDifferences) {
    auto shortMap = fixture(9, 2, "........E" "#########");
    auto longMap = fixture(18, 2, ".......#...E......" "######.......#####");
    ASSERT_TRUE(shortMap && longMap);
    std::vector<std::vector<int>> records;
    for (const auto* b : {&*shortMap, &*longMap}) {
        Agent a;
        a.traits.knowsPlan = false;
        ASSERT_TRUE(initializeKnowledge(*b, a));
        WorldState world;
        ASSERT_TRUE(world.initialize(*b));
        if (b == &*longMap) world.cells[6].occupant = AgentId(9);
        auto cfg = config();
        cfg.vision = 2;
        ASSERT_TRUE(observe(*b, world.cells, a, 0, cfg));
        RoutingTest routing;
        auto& trace = routing.search.trace;
        trace.select(0);
        ASSERT_TRUE(routing.plan(a, 0));
        ASSERT_FALSE(a.knowledge.exits);
        ASSERT_TRUE(a.navigation.next());
        std::vector<int> result;
        for (int i = 0; i < trace.choiceCount; ++i) {
            result.push_back(trace.choices[i].value.score());
            result.push_back(trace.choices[i].key.at.Index());
        }
        for (int i = 0; i < a.navigation.path().vertices.GetCount(); ++i)
            result.push_back(a.navigation.path().vertices[i].Index());
        records.push_back(result);
    }
    EXPECT_EQ(records.front(), records.back());
}

TEST(Cognitive, RingAndNestedCulDeSacsReachTheSideBranch) {
    // Точка отмечает единственное место старта. От длинного обходного пути ответвляются тупики с развилками.
    for (const char* maze : {
        ".DDDDDDDDDDDDDDDDDDDD"
        "D###################D"
        "D#########EDDDDD####D"
        "D##############D####D"
        "DDDDDDDDDDDDDDDDDDDDD",
        ".DDDDDDDDDDDDDDDDDDDD"
        "###D#########D#######"
        "###DDDDDDD###DDDDDDDE"
        "#####D##########D####"
        "#####DDDD#######DDDDD"}) {
        auto b = fixture(21, 5, maze);
        ASSERT_TRUE(b);
        auto cfg = config();
        cfg.profiles = standardMix(0, 0);
        cfg.vision = 2;
        cfg.limit = 2200;
        auto sim = Simulation::create(*b, cfg);
        ASSERT_TRUE(sim);
        while (!sim->finished()) ASSERT_TRUE(sim->step());
        EXPECT_EQ(sim->rescued(), 1);
        EXPECT_LT(sim->agents()[0].metrics.scanTicks, 250);
        EXPECT_LT(sim->agents()[0].navigation.steps, 240u);
    }
}

TEST(Cognitive, LongRepeatedDirectionDiffersFromAUsefulReturnOrWaiting) {
    Knowledge k;
    Cognition c;
    for (int i = 0; i < 21; ++i)
        ASSERT_TRUE(c.arrive(k, VertexId(i), VertexId((i+1)%21), i+1, 10*i, false));
    ASSERT_TRUE(c.arrive(k, VertexId(1), VertexId(0), 22, 234, false));
    EXPECT_FALSE(c.loop);
    ASSERT_TRUE(c.arrive(k, VertexId(0), VertexId(1), 23, 240, false));
    EXPECT_TRUE(c.loop);
    c.loop = false;
    k.learned(250);
    ASSERT_TRUE(c.arrive(k, VertexId(1), VertexId(2), 24, 260, false));
    for (int tick = 261; tick < 500; ++tick)
        ASSERT_TRUE(c.arrive(k, VertexId(1), VertexId(2), 24, tick, false));
    EXPECT_EQ(c.loops, 1);
    EXPECT_FALSE(c.loop);
}

TEST(Cognitive, SectorExhaustionSurvivesTimeButRelevantEvidenceReopensIt) {
    auto b = fixture(3, 1, "..E");
    ASSERT_TRUE(b);
    Agent a;
    learnPrefix(a, *b, 1);
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(a, 1));
    ASSERT_EQ(a.cognition.intent.kind, Goal::Scan);
    const auto key = a.cognition.intent.key;
    a.navigation.scans = 1;
    ASSERT_TRUE(routing.plan(a, 4));
    EXPECT_EQ(a.navigation.reason, Reason::Scan);
    EXPECT_EQ(routing.stats.dijkstra, 1);
    a.navigation.scans = 0;
    ASSERT_TRUE(routing.plan(a, 7));
    EXPECT_EQ(a.cognition.outcome, Outcome::Exhausted);
    ASSERT_TRUE(routing.plan(a, 900));
    EXPECT_EQ(a.navigation.reason, Reason::Wait);
    ASSERT_TRUE(a.knowledge.inspect(a.motion.at, 2));
    EXPECT_TRUE(a.cognition.branches.find(key)->available(901, a.knowledge.localRevision(a.motion.at)));
    ASSERT_TRUE(routing.plan(a, 940));
    EXPECT_EQ(a.navigation.reason, Reason::Scan);
    EXPECT_EQ(a.cognition.branches.size(), 2);
    EXPECT_FALSE(a.cognition.branches.edit({VertexId(-1), 2}));
}

TEST(Cognitive, MoreInformativeJunctionWinsAndFarBoundarySurvivesBudget) {
    std::string cells(401, '.');
    cells.back() = 'E';
    auto b = fixture(401, 1, cells.c_str());
    ASSERT_TRUE(b);
    for (bool far : {false, true}) {
        Agent a;
        learnPrefix(a, *b, 400);
        const VertexId goal(far ? 399 : 8);
        for (int i = 0; i < 400; ++i) {
            if (i == goal.Index()) continue;
            ASSERT_TRUE(a.knowledge.inspect(VertexId(i), !far && i == 1 ? 7 : 15));
        }
        ASSERT_TRUE(a.knowledge.recognize(goal, Place::Junction, 0));
        RoutingTest routing;
        ASSERT_TRUE(routing.plan(a, 0));
        if (far) {
            EXPECT_EQ(routing.stats.settled, 256);
            EXPECT_EQ(a.navigation.reason, Reason::Wait);
            ASSERT_TRUE(routing.plan(a, 31));
        }
        EXPECT_EQ(a.navigation.target(), goal);
        EXPECT_EQ(a.navigation.path().edges.GetCount(), goal.Index());
    }
}

TEST(Cognitive, StreetLevelFavorsAnUnexploredPassageButAllowsRooms) {
    auto b = fixture(47, 1, (std::string(46, '.') + "E").c_str());
    ASSERT_TRUE(b);
    for (int level : {1, 2}) {
        for (bool passage : {false, true}) {
            Agent a;
            learnPrefix(a, *b, 46);
            auto& k = a.knowledge;
            k.level.read(level, false);
            ASSERT_TRUE(k.recognize(VertexId(0), Place::Corridor, 0));
            ASSERT_TRUE(k.recognize(VertexId(1), Place::Room, 0));
            ASSERT_TRUE(k.recognize(VertexId(45), Place::Corridor, 0));
            for (int i = 0; i < 46; ++i)
                if (i != 1 && (!passage || i != 45)) ASSERT_TRUE(k.inspect(VertexId(i), 15));
            RoutingTest routing;
            ASSERT_TRUE(routing.plan(a, 0));
            EXPECT_EQ(a.navigation.target(), VertexId(level == 1 && passage ? 45 : 1));
        }
    }
}

TEST(Cognitive, DisconnectedExitAllowsAnInitiallyRecedingDetourOnlyOnKnownEdges) {
    auto b = fixture(5, 3, "...#E.###......");
    ASSERT_TRUE(b);
    Agent a;
    a.motion.at = VertexId(2);
    learnPrefix(a, *b, 3);
    auto& k = a.knowledge;
    ASSERT_TRUE(k.learnCell(VertexId(3)));
    ASSERT_TRUE(k.recognizeExit(VertexId(3)));
    ASSERT_TRUE(k.inspect(VertexId(1), 15));
    ASSERT_TRUE(k.inspect(VertexId(2), 15));
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(a, 0));
    EXPECT_EQ(a.cognition.intent.kind, Goal::Explore);
    EXPECT_EQ(a.navigation.target(), VertexId(0));
    EXPECT_EQ(a.navigation.next(), VertexId(1));
    ASSERT_TRUE(k.learnCell(VertexId(4)));
    for (int i = 5; i < b->graph().VertexCount(); ++i) ASSERT_TRUE(k.learnCell(VertexId(i)));
    ASSERT_TRUE(b->graph().ForEachEdge([&](EdgeId edge, VertexId, VertexId) { return k.learn(edge); }));
    ASSERT_TRUE(routing.plan(a, 1));
    EXPECT_EQ(a.navigation.target(), VertexId(3));
    EXPECT_EQ(a.navigation.next(), VertexId(1));
    EXPECT_EQ(a.cognition.intent.kind, Goal::Exit);
    EXPECT_EQ(a.cognition.outcome, Outcome::Superseded);
}

TEST(Cognitive, StepsOnALongerDetourCountAsProgressTowardsTheSameExit) {
    auto b = fixture(5, 2, "....E.....");
    ASSERT_TRUE(b);
    Agent a;
    learnPrefix(a, *b, 10);
    ASSERT_TRUE(a.knowledge.recognizeExit(VertexId(4)));
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(a, 1));
    ASSERT_EQ(a.navigation.path().edges.GetCount(), 4);
    ASSERT_TRUE(a.knowledge.observeCell(VertexId(1), false, 21, 3, false));
    ASSERT_TRUE(routing.plan(a, 21));
    ASSERT_EQ(a.navigation.path().edges.GetCount(), 6);
    ASSERT_TRUE(a.navigation.next());
    a.motion.previous = a.motion.at;
    a.motion.at = *a.navigation.next();
    a.navigation.advance();
    ++a.navigation.steps;
    ASSERT_TRUE(routing.plan(a, 106));
    EXPECT_EQ(a.cognition.intent.progress, 106);
    EXPECT_EQ(a.cognition.intent.since, 1);
    EXPECT_EQ(routing.stats.dijkstra, 2);
}

TEST(Cognitive, DirectedSmokeAndQueuePenaltiesChangeWithoutTopologyChanges) {
    auto b = fixture(5, 2, "....E.....");
    ASSERT_TRUE(b);
    Agent a;
    a.traits.speed = 120;
    ASSERT_TRUE(initializeKnowledge(*b, a));
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(a, 0));
    EXPECT_EQ(a.navigation.next(), VertexId(1));
    ASSERT_TRUE(a.knowledge.observeCell(VertexId(1), false, 1, 2, false));
    ASSERT_TRUE(routing.plan(a, 1));
    EXPECT_EQ(a.navigation.next(), VertexId(5));
    EXPECT_EQ(a.cognition.intent.since, 0);
    const auto memory = a.knowledge.recall(VertexId(1));
    EXPECT_LT(perceivedPenalty(memory, 301, 0).sum(), perceivedPenalty(memory, 1, 0).sum());
    EXPECT_GT(perceivedPenalty(memory, 301, 0).sum(), 0);
    ASSERT_TRUE(a.knowledge.observeCell(VertexId(1), false, 25, 0, false));
    ASSERT_TRUE(routing.plan(a, 25));
    EXPECT_EQ(a.navigation.next(), VertexId(1));
    ASSERT_TRUE(a.knowledge.observeCell(VertexId(1), false, 26, 0, true));
    ASSERT_TRUE(routing.plan(a, 26));
    EXPECT_EQ(routing.stats.dijkstra, 3);
    a.motion.blockedTicks = 20;
    ASSERT_TRUE(routing.plan(a, 65));
    EXPECT_EQ(a.cognition.cause, Cause::Queue);
    ASSERT_TRUE(a.knowledge.block(VertexId(1), 66));
    ASSERT_TRUE(routing.plan(a, 66));
    EXPECT_EQ(a.navigation.next(), VertexId(5));
    ASSERT_TRUE(a.knowledge.block(VertexId(5), 67));
    ASSERT_TRUE(routing.plan(a, 67));
    EXPECT_FALSE(a.navigation.next());
    ASSERT_TRUE(a.knowledge.observeCell(VertexId(1), false, 68, 2, false));
    ASSERT_TRUE(routing.plan(a, 68));
    EXPECT_EQ(a.navigation.next(), VertexId(1));
}

TEST(Cognitive, IncorrectStreetPriorDoesNotExcludeEitherDirection) {
    for (bool down : {false, true}) {
        auto b = stairFixture(down);
        ASSERT_TRUE(b);
        Agent a;
        a.motion.at = b->cell({11,1,int(down)}).vertex;
        a.motion.heading = 2;
        a.traits.knowsPlan = false;
        ASSERT_TRUE(initializeKnowledge(*b, a));
        WorldState world;
        ASSERT_TRUE(world.initialize(*b));
        auto cfg = config();
        cfg.fov = 360;
        ASSERT_TRUE(observe(*b, world.cells, a, 0, cfg));
        a.knowledge.level.read(1, false);
        for (int i = 0; i < a.knowledge.visible.GetSize(); ++i) {
            auto v = a.knowledge.visible[i];
            ASSERT_TRUE(a.knowledge.inspect(v, 15));
            if (a.knowledge.recall(v).place == Place::Door) {
                auto branch = a.cognition.branches.edit({v, Sector::doorway});
                ASSERT_TRUE(branch);
                (**branch).revision = a.knowledge.localRevision(v);
                (**branch).retry = Branch::exhausted;
            }
        }
        RoutingTest routing;
        ASSERT_TRUE(routing.plan(a, 0));
        EXPECT_EQ(a.cognition.intent.kind, Goal::Stair);
        EXPECT_EQ(a.knowledge.level.streetConfidence(), 20);
        EXPECT_FALSE(a.knowledge.level.street);
    }
    LevelBelief belief;
    belief.crossed(-1);
    EXPECT_EQ(belief.relative, -1);
    EXPECT_FALSE(belief.level);
    belief.read(4, false);
    belief.crossed(1);
    EXPECT_EQ(belief.lastRead, 4);
    EXPECT_EQ(belief.level, 5);
    EXPECT_EQ(belief.relative, 0);
}

TEST(Cognitive, DiagnosticsDoNotAlterChoicesAndRunsRemainIndependent) {
    auto cfg = config(14);
    cfg.profiles = standardMix(0, 30);
    cfg.hazards = true;
    cfg.seed = 7;
    cfg.limit = 500;
    auto scenario = Scenario::create(cfg);
    ASSERT_TRUE(scenario);
    auto watched = Simulation::create(*scenario);
    auto plain = Simulation::create(*scenario);
    ASSERT_TRUE(watched && plain);
    ASSERT_TRUE(watched->watchAgent(0));
    ASSERT_TRUE(watched->enableTelemetry());
    EXPECT_EQ(plain->agents()[0].cognition.branches.bytes(), 0);
    while (!watched->finished()) {
        ASSERT_TRUE(watched->step());
        ASSERT_EQ(watched->tick(), plain->tick()+1);
        ASSERT_TRUE(plain->step());
        for (int i = 0; i < cfg.people; ++i) {
            EXPECT_EQ(watched->agents()[i].motion.at, plain->agents()[i].motion.at);
            EXPECT_EQ(watched->agents()[i].navigation.next(), plain->agents()[i].navigation.next());
        }
    }
    EXPECT_EQ(csvRow(*watched, 0), csvRow(*plain, 0));
    EXPECT_GT(watched->agentTrace().search.count, 0);
    EXPECT_EQ(plain->agentTrace().choiceCount, 0);
}

TEST(Cognitive, InformedRetreatRechecksForwardAfterSeveralBackwardSteps) {
    auto b = stairFixture(false);
    ASSERT_TRUE(b);
    const auto& well = b->wells()[0];
    Agent a;
    a.motion.at = b->cell(well.at(-1, 2, 0)).vertex;
    a.motion.previous = b->cell(well.at(-1, 3, 0)).vertex;
    a.motion.stairEntry = b->cell(well.at(-1, 0, 0)).vertex;
    const auto behind = b->cell(well.at(-1, 1, 0)).vertex;
    ASSERT_TRUE(initializeKnowledge(*b, a));
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(a, 1));
    ASSERT_EQ(a.navigation.next(), behind);
    a.motion.blockedTicks = 35;
    ASSERT_TRUE(routing.plan(a, 36));
    EXPECT_EQ(a.navigation.next(), a.motion.previous);
    EXPECT_EQ(a.navigation.routeReason(), Reason::ExitRoute);
    EXPECT_EQ(a.cognition.cause, Cause::Queue);
    EXPECT_EQ(a.knowledge.level.relative, 0);
    ASSERT_TRUE(routing.plan(a, 37));
    EXPECT_EQ(routing.stats.dijkstra, 1);
    EXPECT_EQ(a.navigation.next(), a.motion.previous);
}

TEST(Cognitive, ReturningToTheEntryLandingDoesNotIncrementRelativeLevel) {
    auto b = stairFixture(false);
    ASSERT_TRUE(b);
    auto cfg = config();
    WorldState world;
    ASSERT_TRUE(world.initialize(*b));
    DynamicArray<Agent> people;
    ASSERT_TRUE(people.Resize(1));
    auto& a = people[0];
    const auto& well = b->wells()[0];
    const auto entry = b->cell(well.at(-1, 0, 0)).vertex;
    const auto step = b->cell(well.at(-1, 1, 0)).vertex;
    a.motion.at = entry;
    a.traits.speed = 120;
    ASSERT_TRUE(initializeKnowledge(*b, a));
    world.cells[entry.Index()].occupant = a.id;
    Counters stats;
    Movement movement{*b, cfg, world, people, stats, 0};
    for (auto v : {step, entry}) {
        DynamicArray<Intent> intents;
        ASSERT_TRUE(intents.Append({a.id, v, 1}));
        ASSERT_TRUE(movement.resolveIntents(intents));
        ASSERT_TRUE(a.moving());
        while (a.moving()) ASSERT_TRUE(movement.advanceTransit(a));
    }
    EXPECT_EQ(a.motion.at, entry);
    EXPECT_EQ(a.knowledge.level.relative, 0);
    EXPECT_EQ(a.motion.stairEntry, VertexId(-1));
    EXPECT_EQ(world.passages[0].flow, 0);
}

TEST(Cognitive, AlternativeLandingAndReopenedOnlyPassageStayReachable) {
    // Здесь важны только сведения с табличек на площадках. Сам переход по лестнице проверяем на stairFixture.
    auto b = fixture(7, 1, "......E");
    ASSERT_TRUE(b);
    Agent a;
    a.motion.at = VertexId(2);
    learnPrefix(a, *b, 6);
    auto& k = a.knowledge;
    k.level.read(0, false);
    for (int i = 0; i < 6; ++i) ASSERT_TRUE(k.inspect(VertexId(i), 15));
    for (int i : {1, 5}) ASSERT_TRUE(k.recognize(VertexId(i), Place::Up, 0));
    ASSERT_TRUE(k.block(VertexId(1), 0));
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(a, 0));
    ASSERT_EQ(a.navigation.target(), VertexId(5));
    ASSERT_TRUE(k.block(VertexId(5), 1));
    ASSERT_TRUE(k.observeCell(VertexId(1), false, 1, 0, false));
    ASSERT_TRUE(routing.plan(a, 1));
    EXPECT_EQ(a.cognition.outcome, Outcome::Blocked);
    EXPECT_EQ(a.navigation.target(), VertexId(1));
    EXPECT_TRUE(k.passable(VertexId(5), 302));
    EXPECT_GT(perceivedPenalty(k.recall(VertexId(5)), 302, 0).stale, 0);
}

TEST(Cognitive, FloorSignCanMakeTheJustCrossedStairUsefulAgain) {
    auto b = stairFixture(false);
    ASSERT_TRUE(b);
    const auto& well = b->wells()[0];
    const auto entry = b->cell(well.at(-1, 0, 0)).vertex;
    const auto lip = b->cell(well.at(1, 1, 0)).vertex;
    const auto landing = well.at(1, 0, 1);
    Agent a;
    a.traits.knowsPlan = false;
    a.motion.at = b->cell(landing).vertex;
    ASSERT_TRUE(initializeKnowledge(*b, a));
    auto& k = a.knowledge;
    for (auto v : {entry, lip, a.motion.at}) ASSERT_TRUE(k.learnCell(v));
    ASSERT_TRUE(k.recognize(entry, Place::Up, 0));
    ASSERT_TRUE(k.recognize(lip, Place::Flight, 0));
    ASSERT_TRUE(k.recognize(a.motion.at, Place::Down, 0));
    for (auto v : {entry, a.motion.at}) ASSERT_TRUE(k.inspect(v, 15));
    ASSERT_TRUE(b->graph().ForEachOutgoing(a.motion.at, [&](VertexId v, EdgeId e) -> Status {
        return v == lip ? k.learn(e) : Status{};
    }));
    k.level.read(1, false);
    a.cognition.intent = {Goal::Stair, {entry, Sector::up}};
    ASSERT_TRUE(a.cognition.branches.edit(a.cognition.intent.key));
    a.cognition.enteredStair = true;
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(a, 100));
    EXPECT_EQ(a.cognition.intent.kind, Goal::Wait);
    ASSERT_TRUE(k.readLandmark(0, {landing, LandmarkKind::Floor, 0, 2, false, 1}));
    ASSERT_TRUE(routing.plan(a, 101));
    EXPECT_EQ(a.cognition.intent.kind, Goal::Stair);
    EXPECT_EQ(a.navigation.next(), lip);
}

TEST(Cognitive, NewRecognizedExitPreemptsAValidLongerPlanImmediately) {
    auto b = fixture(9, 1, "E.......E");
    ASSERT_TRUE(b);
    Agent a;
    a.motion.at = VertexId(2);
    learnPrefix(a, *b, 9);
    ASSERT_TRUE(a.knowledge.recognizeExit(VertexId(8)));
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(a, 0));
    EXPECT_EQ(a.navigation.target(), VertexId(8));
    ASSERT_TRUE(a.knowledge.recognizeExit(VertexId(0)));
    ASSERT_TRUE(routing.plan(a, 1));
    EXPECT_EQ(a.navigation.target(), VertexId(0));
    EXPECT_EQ(a.cognition.cause, Cause::Evidence);
    EXPECT_EQ(a.cognition.outcome, Outcome::Superseded);
    EXPECT_EQ(a.cognition.intent.since, 1);
}

TEST(Cognitive, DisplacementIsNotAnExplorationLoop) {
    auto b = fixture(5, 1, "....E");
    ASSERT_TRUE(b);
    Agent a;
    learnPrefix(a, *b, 3);
    RoutingTest routing;
    ASSERT_TRUE(routing.plan(a, 1));
    auto& c = a.cognition;
    ASSERT_TRUE(c.arrive(a.knowledge, VertexId(0), VertexId(1), 1, 2, true));
    EXPECT_EQ(c.outcome, Outcome::Displaced);
    EXPECT_EQ(c.intent.kind, Goal::None);
    EXPECT_FALSE(c.loop);
    EXPECT_EQ(c.loops, 0);
}
