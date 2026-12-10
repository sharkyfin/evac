#include "world.hpp"
#include "algorithms/Traversal.hpp"
#include "GraphRandom.hpp"
#include <climits>
#include <new>

namespace evac {
Status validate(const Config& c) {
    if (c.map < Map::Hospital || c.map > Map::Evolution)
        return Fail(ErrorCode::InvalidArgument, "Неизвестная карта.");
    if (c.people < 1)
        return Fail(ErrorCode::InvalidArgument, "Укажите положительное число людей.");
    if (c.employees < 0 || c.visitors < 0 || c.employees > 100 || c.visitors > 100 - c.employees ||
        c.selfish < 0 || c.selfish > 100)
        return Fail(ErrorCode::InvalidArgument, "Проверьте проценты профилей.");
    if (c.vision < 1 || c.vision > 12 || c.fov < 45 || c.fov > 360)
        return Fail(ErrorCode::InvalidArgument, "Радиус 1–12 м, угол 45–360°.");
    if (c.limit < 1 || c.limit > 36000 || c.alarmTick < 0 || c.alarmTick > 36000 || c.speedPercent < 50 ||
        c.speedPercent > 150 || c.capacity < 1)
        return Fail(ErrorCode::InvalidArgument, "Недопустимое время или вместимость.");
    if (c.mode != SimulationMode::Realistic)
        return Fail(ErrorCode::InvalidArgument, "Неизвестный режим симуляции.");
    const auto& incidents = c.incidents;
    if (incidents.probability < 0 || incidents.probability > 100 || incidents.interval < 40 ||
        incidents.interval > 36000 || incidents.intensity < 1 || incidents.intensity > 3 ||
        incidents.scale < 1 || incidents.scale > 5)
        return Fail(ErrorCode::InvalidArgument, "Проверьте параметры происшествий.");
    return {};
}
uint32_t deterministicRoll(uint32_t seed, int tick, int id) {
    uint32_t n = seed ^ (uint32_t(tick) * 0x9e3779b9u) ^ (uint32_t(id) * 0x85ebca6bu);
    n ^= n >> 16;
    n *= 0x7feb352du;
    n ^= n >> 15;
    n *= 0x846ca68bu;
    return n ^ (n >> 16);
}
Result<Building> materialize(const Layout& layout) {
    auto cells = layout.cells.Clone();
    if (!cells) return std::unexpected(cells.error());
    auto wells = layout.wells.Clone();
    if (!wells) return std::unexpected(wells.error());
    return Building::build({layout.map, layout.width, layout.height, layout.floors,
                            Move(*cells), Move(*wells)}, false);
}
namespace {
Status validateLayoutDimensions(const Layout& layout) {
    if (layout.map < Map::Hospital || layout.map > Map::Evolution ||
        layout.width < 1 || layout.height < 1 || layout.floors < 1 ||
        layout.width > INT_MAX / layout.height / layout.floors ||
        layout.cells.GetSize() != layout.width * layout.height * layout.floors)
        return Fail(ErrorCode::InvalidTopology, "Некорректные размеры планировки.");
    return {};
}

Status resetCellTopology(Layout& layout) {
    for (int i = 0; i < layout.cells.GetSize(); ++i) {
        auto& cell = layout.cells[i];
        if (cell.tile < Tile::Floor || cell.tile > Tile::Flight ||
            (cell.tile > Tile::Pad && cell.tile < Tile::Sofa) ||
            cell.sign < -1 || cell.sign > 4 || (cell.sign >= 0 && solid(cell.tile)) ||
            (cell.tile == Tile::Flight ? (cell.rise <= 0 || cell.rise >= Stairwell::risers) : cell.rise != 0))
            return Fail(ErrorCode::InvalidTopology, "Некорректная геометрия клетки.");
        cell.vertex = VertexId(-1);
        cell.passage = PassageId(-1);
    }
    return {};
}

Result<VertexId> indexFloorCells(Layout& layout, const Building& building, GridGraph& graph, int& exitCount) {
    VertexId groundExit{-1};
    for (int f = 0; f < layout.floors; ++f)
        for (int y = 0; y < layout.height; ++y)
            for (int x = 0; x < layout.width; ++x) {
                Point p{x, y, f};
                Cell& cell = layout.cells[building.index(p)];
                if (solid(cell.tile))
                    continue;
                auto id = graph.AddVertex(p);
                if (!id)
                    return std::unexpected(id.error());
                cell.vertex = *id;
                exitCount += cell.tile == Tile::Exit || cell.tile == Tile::Pad;
                if (cell.tile == Tile::Exit)
                    groundExit = *id;
                for (auto q : {Point{x - 1, y, f}, Point{x, y - 1, f}}) {
                    if (!building.inside(q) || !building.joinsOnFloor(p, q))
                        continue;
                    auto edge = graph.AddEdge(*id, building.cell(q).vertex, building.cost(p, q));
                    if (!edge)
                        return std::unexpected(edge.error());
                }
            }
    return groundExit;
}

Status connectStairFlight(Layout& layout, const Building& building, GridGraph& graph,
                          DynamicArray<FloorId>& passages, const Stairwell& well, int lowerLevel) {
    Point low = well.at(-1, 0, lowerLevel), high = well.at(1, 0, lowerLevel + 1);
    const PassageId passage{passages.GetSize()};
    auto attach = [&](Point p, Tile tile, int rise) {
        auto& cell = layout.cells[layout.index(p)];
        if (cell.tile != tile || cell.rise != rise || int(cell.passage) >= 0) return false;
        cell.passage = passage;
        return true;
    };
    if (!attach(low, Tile::Stair, 0) || !attach(high, Tile::Stair, 0))
        return Fail(ErrorCode::InvalidTopology, "Некорректные пороги лестницы.");
    for (int d = 1; d <= well.run; ++d)
        if (!attach(well.at(-1, d, lowerLevel), Tile::Flight, 2 * d - 1) ||
            !attach(well.at(1, d, lowerLevel), Tile::Flight, well.risers - (2 * d - 1)))
            return Fail(ErrorCode::InvalidTopology, "Некорректная геометрия лестничного марша.");
    for (int lane = -1; lane <= 1; ++lane)
        if (!attach(well.at(lane, well.run + 1, lowerLevel), Tile::Flight, well.risers / 2))
            return Fail(ErrorCode::InvalidTopology, "Некорректная поворотная площадка.");
    if (auto added = passages.Append(low.floor); !added)
        return added;
    Point lip = well.at(1, 1, lowerLevel);
    auto edge = graph.AddEdge(building.cell(lip).vertex, building.cell(high).vertex, building.cost(lip, high));
    if (!edge) return std::unexpected(edge.error());
    return {};
}

Status connectStairwells(Layout& layout, const Building& building, GridGraph& graph, DynamicArray<FloorId>& passages) {
    for (int i = 0; i < layout.wells.GetSize(); ++i) {
        const auto& well = layout.wells[i];
        if ((well.direction != 1 && well.direction != -1) || layout.floors < 2 ||
            well.x < 1 || well.x >= layout.width - 1 || well.y < 0 || well.y >= layout.height ||
            (well.direction < 0 ? well.y : layout.height - 1 - well.y) < well.run + 1)
            return Fail(ErrorCode::InvalidTopology, "Шахта лестницы выходит за границы здания.");
        for (int floor = 0; floor + 1 < layout.floors; ++floor)
            if (auto result = connectStairFlight(layout, building, graph, passages, well, floor); !result)
                return result;
    }
    return {};
}

Status validateStairConnections(const Building& building) {
    for (int i = 0; i < building.cells().GetSize(); ++i) {
        const auto& cell = building.cells()[i];
        if (stair(cell.tile) && int(cell.passage) < 0)
            return Fail(ErrorCode::InvalidTopology, "Лестничная клетка не относится к маршу.");
        if (cell.tile != Tile::Flight) continue;
        int degree = 0;
        auto checked = building.graph().ForEachOutgoing(cell.vertex, [&](VertexId n, EdgeId) -> Status {
            ++degree;
            if (building.cell(building.point(n)).passage != cell.passage)
                return Fail(ErrorCode::InvalidTopology, "Лестничный марш соединён с чужим порогом.");
            return {};
        });
        if (!checked) return checked;
        if (degree != 2)
            return Fail(ErrorCode::InvalidTopology, "Лестничный марш должен соединять два порога.");
    }
    return {};
}

Status validateGroundExitReachability(const GridGraph& graph, VertexId exit) {
    if (!exit.Fits(graph.VertexCount()))
        return Fail(ErrorCode::InvalidTopology, "Нет наземного выхода.");
    auto reachable = BFS(graph, exit);
    if (!reachable)
        return std::unexpected(reachable.error());
    if (reachable->order.GetCount() != graph.VertexCount())
        return Fail(ErrorCode::InvalidTopology, "Изолированное помещение.");
    return {};
}

bool isSignedJunction(const Building& building, Point point) {
    // Только узлы, где центральные галереи пересекают поперечные проходы.
    const int center = building.height() / 2;
    const bool across = point.x == building.width() / 4 || point.x == 3 * building.width() / 4;
    return across && (point.y == center || point.y == center / 2 || point.y == center + center / 2);
}

Status addExitSigns(Layout& layout, const Building& building) {
    auto tree = PrepareBfs(building.graph().VertexCount());
    if (!tree) return std::unexpected(tree.error());
    int seeds = 0;
    for (int i = 0; i < layout.cells.GetSize(); ++i) {
        auto& cell = layout.cells[i];
        if (cell.tile == Tile::Exit) cell.sign = 4;
        if (cell.tile == Tile::Pad) {
            const Point at = building.point(cell.vertex);
            if (at.x == layout.width / 2 && at.y == layout.height / 2) cell.sign = 4;
        }
        if (cell.tile != Tile::Exit) continue;
        tree->visited[cell.vertex.Index()] = true;
        tree->order[seeds++] = cell.vertex;
    }
    int count = seeds;
    if (auto result = TraverseBreadthFirst(building.graph(), *tree, count); !result) return result;
    for (int i = seeds; i < count; ++i) {
        const VertexId vertex = tree->order[i];
        const Point at = building.point(vertex);
        auto& cell = layout.cells[layout.index(at)];
        if (cell.sign >= 0 || cell.tile == Tile::Flight) continue;
        if (cell.tile == Tile::Door && at.x > 0 && building.cell({at.x - 1, at.y, at.floor}).tile == Tile::Door)
            continue; // Одна табличка на двустворчатый проём.
        if (cell.tile != Tile::Door && cell.tile != Tile::Stair && !isSignedJunction(building, at)) continue;
        const Point next = building.point(tree->predecessor[vertex.Index()].vertex);
        cell.sign = directionTo(at, next);
    }
    return {};
}
} // namespace

Result<Building::Owner<Building::Data>> Building::allocate(Layout layout) {
    try {
#ifdef EVAC_LAB_SHARED_PTR
        return Owner<Data>(new Data{Move(layout), {}, {}, 0});
#else
        return std::make_shared<Data>(Data{Move(layout), {}, {}, 0});
#endif
    } catch (const std::bad_alloc&) {
        return Fail(ErrorCode::Allocation, "Не удалось выделить память для здания.");
    }
}

Result<Building> Building::build(Layout layout, bool generateSigns) {
    if (auto result = validateLayoutDimensions(layout); !result) return std::unexpected(result.error());
    if (auto result = resetCellTopology(layout); !result) return std::unexpected(result.error());

    auto storage = allocate(Move(layout));
    if (!storage) return std::unexpected(storage.error());
    auto& data = *storage;
    const Building building(data);
    auto groundExit = indexFloorCells(data->layout, building, data->graph, data->exits);
    if (!groundExit) return std::unexpected(groundExit.error());
    if (auto result = connectStairwells(data->layout, building, data->graph, data->passages); !result)
        return std::unexpected(result.error());
    if (auto result = validateStairConnections(building); !result) return std::unexpected(result.error());
    if (auto result = validateGroundExitReachability(data->graph, *groundExit); !result)
        return std::unexpected(result.error());
    if (generateSigns)
        if (auto result = addExitSigns(data->layout, building); !result) return std::unexpected(result.error());
    return building;
}
namespace {
void placeTile(Layout& layout, int floor, int x, int y, Tile tile) {
    layout.cells[layout.index({x, y, floor})].tile = tile;
}

void encloseFloor(Layout& layout, int floor) {
    const Tile facade = layout.map == Map::Evolution ? Tile::Glass : Tile::Wall;
    for (int x = 0; x < layout.width; ++x)
        for (int y = 0; y < layout.height; ++y)
            if (x == 0 || x == layout.width - 1 || y == 0 || y == layout.height - 1)
                placeTile(layout, floor, x, y, facade);
}

void furnishRoom(const auto& place, Map map, GraphRandom& rng, int left, int right, int near, int far, bool lounge) {
    if (lounge) {
        for (int x = left + 3; x < left + 7; ++x)
            place(x, near + 3, Tile::Sofa);
        for (int x = right - 6; x < right - 3; ++x)
            place(x, near + 5, Tile::Table);
    } else {
        const Tile furniture = map == Map::Hospital ? Tile::Bed : map == Map::Bunker ? Tile::Crate : Tile::Desk;
        for (int depth = near + 3; depth <= far - 2; depth += map == Map::Bunker ? 3 : 4)
            for (int x : {left + 3, right - 5}) {
                const int start = x + int(rng.Next() >> 31);
                place(start, depth, furniture);
                place(start + 1, depth, furniture);
            }
    }
    place(right - 2, near + 1, Tile::Plant);
}

void buildRoomRows(Layout& layout, int floor, int side, GraphRandom& rng) {
    const int center = layout.height / 2, gallery = center / 2;
    const int edgeDepth = center - (side > 0 ? 1 : 0);
    const int roomCount = layout.map == Map::Hospital ? 6 : layout.map == Map::Bunker ? 5 : 4;
    auto place = [&](int x, int depth, Tile tile) { placeTile(layout, floor, x, center + side * depth, tile); };
    for (int row = 0; row < 2; ++row) {
        const int near = row ? gallery + 2 : 3;
        const int far = row ? edgeDepth : gallery - 2;
        for (int room = 0; room < roomCount; ++room) {
            const int left = room * (layout.width - 1) / roomCount;
            const int right = (room + 1) * (layout.width - 1) / roomCount;
            const int door = (left + right) / 2;
            for (int x = left + 1; x < right; ++x) {
                const Tile wall = x == door || x == door + 1 ? Tile::Door : Tile::Wall;
                place(x, near, wall);
                if (!row) place(x, far, wall);
            }
            if (left)
                for (int depth = near; depth <= far && depth < edgeDepth; ++depth)
                    place(left, depth, depth == (near + far) / 2 ? Tile::Door : Tile::Wall);
            const bool lounge = (room + row + floor + (side > 0)) % 4 == 0;
            furnishRoom(place, layout.map, rng, left, right, near, far, lounge);
        }
    }
    // Поперечные проходы соединяют продольные галереи.
    for (int x : {layout.width / 4, 3 * layout.width / 4})
        for (int depth = 3; depth <= gallery - 2; ++depth)
            for (int offset = -1; offset <= 1; ++offset)
                place(x + offset, depth, Tile::Floor);
}

void buildLiftBank(Layout& layout, int floor) {
    const int centerX = layout.width / 2, centerY = layout.height / 2;
    for (int x = centerX - 3; x <= centerX + 3; ++x)
        for (int y = centerY - 6; y <= centerY - 3; ++y)
            placeTile(layout, floor, x, y, y == centerY - 3 && x % 2 == 0 ? Tile::Lift : Tile::Wall);
}

void buildStairwell(Layout& layout, int floor, const Stairwell& well) {
    auto mark = [&](int lane, int depth, Tile tile, int rise = 0) {
        auto& cell = layout.cells[layout.index(well.at(lane, depth, floor))];
        cell.tile = tile;
        cell.rise = rise;
    };
    for (int offset : {-4, 4})
        placeTile(layout, floor, well.x + offset, well.y + 2 * well.direction, Tile::Door);
    // Проём сохраняется на верхнем этаже: в нём виден марш снизу.
    for (int depth = 1; depth <= well.run + 1; ++depth)
        for (int lane = -2; lane <= 2; ++lane)
            mark(lane, depth, Tile::Shaft);
    for (int lane = -2; lane <= 2; ++lane)
        mark(lane, 0, Tile::Floor);
    if (floor > 0) mark(1, 0, Tile::Stair);
    if (floor + 1 == layout.floors) return;

    mark(-1, 0, Tile::Stair);
    for (int depth = 1; depth <= well.run; ++depth) {
        mark(-1, depth, Tile::Flight, 2 * depth - 1);
        mark(1, depth, Tile::Flight, well.risers - (2 * depth - 1));
    }
    for (int lane = -1; lane <= 1; ++lane)
        mark(lane, well.run + 1, Tile::Flight, well.risers / 2);
}

void placeExits(Layout& layout, int floor) {
    const int center = layout.height / 2;
    if (floor == 0 || (layout.map == Map::Bunker && floor == 2))
        placeTile(layout, floor, 0, center, Tile::Exit);
    if (floor == 0 && layout.map == Map::Hospital)
        placeTile(layout, floor, layout.width - 1, center, Tile::Exit);
    if (layout.map == Map::Evolution && floor == layout.floors - 1)
        for (int x = layout.width / 2 - 2; x <= layout.width / 2 + 2; ++x)
            for (int y = center - 1; y <= center + 1; ++y)
                placeTile(layout, floor, x, y, Tile::Pad);
}

void generateFloor(Layout& layout, int floor, GraphRandom& rng) {
    encloseFloor(layout, floor);
    for (int side : {-1, 1})
        buildRoomRows(layout, floor, side, rng);
    if (layout.map == Map::Evolution) buildLiftBank(layout, floor);
    for (int i = 0; i < layout.wells.GetSize(); ++i)
        buildStairwell(layout, floor, layout.wells[i]);
    placeExits(layout, floor);
}
} // namespace

Result<Building> generate(Map map, uint32_t seed) {
    if (map < Map::Hospital || map > Map::Evolution)
        return Fail(ErrorCode::InvalidArgument, "Неизвестная карта.");
    Layout b;
    b.map = map;
    b.width = map == Map::Hospital ? 100 : 80;
    b.height = map == Map::Hospital ? 70 : map == Map::Bunker ? 60 : 80;
    b.floors = map == Map::Hospital ? 3 : map == Map::Bunker ? 4 : 8;
    if (auto s = b.cells.Resize(b.width * b.height * b.floors); !s)
        return std::unexpected(s.error());
    const int center = b.height / 2, gallery = center / 2;
    for (auto well : {Stairwell{8, center - 1, -1}, Stairwell{b.width - 9, center + 1, 1},
                      Stairwell{b.width / 2 - 7, center - gallery - 1, -1},
                      Stairwell{b.width / 2 + 7, center + gallery + 1, 1}})
        if (auto added = b.wells.Append(well); !added)
            return std::unexpected(added.error());
    GraphRandom rng(seed ^ 0xfbb932u);
    for (int floor = 0; floor < b.floors; ++floor)
        generateFloor(b, floor, rng);
    return Building::build(Move(b), true);
}
} // namespace evac
