#include "world.hpp"
#include "algorithms/Traversal.hpp"
#include "GraphRandom.hpp"
#include <climits>
#include <cmath>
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
    auto levels = layout.levels.Clone();
    if (!levels) return std::unexpected(levels.error());
    return Building::build({layout.map, layout.width, layout.height, layout.floors,
                            Move(*cells), Move(*wells), Move(*levels)});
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
        if (cell.tile < Tile::Floor || cell.tile > Tile::LabBench ||
            (cell.tile > Tile::Pad && cell.tile < Tile::Sofa) ||
            (cell.tile == Tile::Flight ? (cell.rise <= 0 || cell.rise >= Stairwell::risers) : cell.rise != 0))
            return Fail(ErrorCode::InvalidTopology, "Некорректная геометрия клетки.");
        cell.exitBoard = false;
        cell.vertex = VertexId(-1);
        cell.passage = PassageId(-1);
    }
    return {};
}

Result<VertexId> indexFloorCells(Layout& layout, const Building& building, GridGraph& graph,
                                 int& exitCount, bool& landingPad) {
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
                landingPad |= cell.tile == Tile::Pad;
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
        if ((well.direction != 1 && well.direction != -1) ||
            well.firstFloor < 0 || well.lastFloor <= well.firstFloor || well.lastFloor >= layout.floors ||
            well.x < 1 || well.x >= layout.width - 1 || well.y < 0 || well.y >= layout.height ||
            (well.direction < 0 ? well.y : layout.height - 1 - well.y) < well.run + 1)
            return Fail(ErrorCode::InvalidTopology, "Шахта лестницы выходит за границы здания.");
        for (int floor = well.firstFloor; floor < well.lastFloor; ++floor)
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

Status prepareFloors(Layout& layout) {
    if (layout.levels.IsEmpty()) {
        if (auto sized = layout.levels.Resize(layout.floors); !sized) return sized;
        for (int i = 0; i < layout.floors; ++i)
            layout.levels[i] = {i + 1, i * Stairwell::floorHeight};
    }
    if (layout.levels.GetSize() != layout.floors)
        return Fail(ErrorCode::InvalidTopology, "Нет описания этажа.");
    for (int i = 0; i < layout.floors; ++i) {
        auto& floor = layout.levels[i];
        if (!std::isfinite(floor.height) || floor.role < FloorRole::Interior || floor.role > FloorRole::Roof)
            return Fail(ErrorCode::InvalidTopology, "Некорректное описание этажа.");
        if (i > 0 && (floor.number <= layout.levels[i - 1].number ||
                       floor.height != layout.levels[i - 1].height + Stairwell::floorHeight))
            return Fail(ErrorCode::InvalidTopology, "Несогласованные уровни лестниц.");
        floor.left = layout.width;
        floor.top = layout.height;
        floor.right = floor.bottom = 0;
        for (int y = 0; y < layout.height; ++y)
            for (int x = 0; x < layout.width; ++x) {
                if (layout.cells[layout.index({x, y, i})].tile == Tile::Void) continue;
                if (x < floor.left) floor.left = x;
                if (y < floor.top) floor.top = y;
                if (x >= floor.right) floor.right = x + 1;
                if (y >= floor.bottom) floor.bottom = y + 1;
            }
        if (floor.right <= floor.left || floor.bottom <= floor.top)
            return Fail(ErrorCode::InvalidTopology, "Пустой уровень здания.");
    }
    return {};
}

void markExitBoards(Layout& layout) {
    auto isExit = [&](Point p) {
        return layout.inside(p) && layout.cells[layout.index(p)].tile == Tile::Exit;
    };
    for (int f = 0; f < layout.floors; ++f)
        for (int y = 0; y < layout.height; ++y)
            for (int x = 0; x < layout.width; ++x) {
                if (!isExit({x, y, f}) || isExit({x - 1, y, f}) || isExit({x, y - 1, f})) continue;
                const bool alongX = isExit({x + 1, y, f});
                int span = 1;
                while (isExit({x + (alongX ? span : 0), y + (alongX ? 0 : span), f})) ++span;
                const int middle = (span - 1) / 2;
                layout.cells[layout.index({x + (alongX ? middle : 0), y + (alongX ? 0 : middle), f})].exitBoard = true;
            }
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

Result<Building> Building::build(Layout layout) {
    if (auto result = validateLayoutDimensions(layout); !result) return std::unexpected(result.error());
    if (auto result = resetCellTopology(layout); !result) return std::unexpected(result.error());

    if (auto result = prepareFloors(layout); !result) return std::unexpected(result.error());
    for (int i = 0; i < layout.wells.GetSize(); ++i)
        if (layout.wells[i].lastFloor == -1) layout.wells[i].lastFloor = layout.floors - 1;
    markExitBoards(layout);

    auto storage = allocate(Move(layout));
    if (!storage) return std::unexpected(storage.error());
    auto& data = *storage;
    const Building building(data);
    auto groundExit = indexFloorCells(data->layout, building, data->graph, data->exits, data->landingPad);
    if (!groundExit) return std::unexpected(groundExit.error());
    if (auto result = connectStairwells(data->layout, building, data->graph, data->passages); !result)
        return std::unexpected(result.error());
    if (auto result = validateStairConnections(building); !result) return std::unexpected(result.error());
    if (auto result = validateGroundExitReachability(data->graph, *groundExit); !result)
        return std::unexpected(result.error());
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

void furnishRoom(const auto& place, GraphRandom& rng, int left, int right, int near, int far,
                 Tile furniture, int rowSpacing) {
    if (furniture == Tile::Sofa) {
        for (int x = left + 3; x < left + 7; ++x)
            place(x, near + 3, Tile::Sofa);
        for (int x = right - 6; x < right - 3; ++x)
            place(x, near + 5, Tile::Table);
    } else {
        for (int depth = near + 3; depth <= far - 2; depth += rowSpacing)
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
    const bool bunker = layout.map == Map::Bunker;
    const Tile usualFurniture = bunker ? Tile::Crate : layout.map == Map::Hospital ? Tile::Bed : Tile::Desk;
    // Выбираем центральное помещение под лабораторию, сохраняя исходные комнаты отдыха.
    const int centerRoom = roomCount / 2;
    const int labRoom = (centerRoom + floor) % 4 == 0 ? centerRoom + 1 : centerRoom;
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
            const bool laboratory = bunker && side < 0 && row == 0 && room == labRoom;
            const Tile furniture = lounge ? Tile::Sofa : laboratory ? Tile::LabBench : usualFurniture;
            furnishRoom(place, rng, left, right, near, far, furniture, bunker ? 3 : 4);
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
    if (!well.serves(floor)) return;
    auto mark = [&](int lane, int depth, Tile tile, int rise = 0) {
        auto& cell = layout.cells[layout.index(well.at(lane, depth, floor))];
        cell.tile = tile;
        cell.rise = rise;
    };
    if (layout.levels[floor].role == FloorRole::Interior || layout.levels[floor].role == FloorRole::Underground)
        for (int offset : {-4, 4})
            placeTile(layout, floor, well.x + offset, well.y + 2 * well.direction, Tile::Door);
    // Проём сохраняется на верхнем этаже: в нём виден марш снизу.
    for (int depth = 1; depth <= well.run + 1; ++depth)
        for (int lane = -2; lane <= 2; ++lane)
            mark(lane, depth, Tile::Shaft);
    for (int lane = -2; lane <= 2; ++lane)
        mark(lane, 0, Tile::Floor);
    if (floor > well.firstFloor) mark(1, 0, Tile::Stair);
    if (floor == well.lastFloor) return;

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
    if (floor == 0 && layout.map != Map::Bunker)
        placeTile(layout, floor, 0, center, Tile::Exit);
    if (floor == 0 && layout.map == Map::Hospital)
        placeTile(layout, floor, layout.width - 1, center, Tile::Exit);
}

void buildHelipad(Layout& layout, int floor) {
    const int x = layout.width / 2, y = layout.height / 2;
    constexpr int halfWidth = 10, halfDepth = 8, separation = 3;
    for (int row = y - halfDepth; row <= y + halfDepth; ++row)
        for (int column = x - halfWidth; column <= x + halfWidth; ++column)
            placeTile(layout, floor, column, row, Tile::Helipad);
    for (int row = y + halfDepth + separation + 1; row <= y + halfDepth + separation + 3; ++row)
        for (int column = x - 2; column <= x + 2; ++column)
            placeTile(layout, floor, column, row, Tile::Pad);
}

void buildEntranceHut(Layout& layout, int floor) {
    const auto& well = layout.wells[0];
    const int left = well.x - 4, right = well.x + 5;
    const int top = well.y - well.run - 2, bottom = well.y + 3;
    for (int y = 0; y < layout.height; ++y)
        for (int x = 0; x < layout.width; ++x) {
            Tile tile = Tile::Void;
            if (x >= left && x <= right && y >= top && y <= bottom)
                tile = x == left || x == right || y == top || y == bottom ? Tile::Wall : Tile::Floor;
            placeTile(layout, floor, x, y, tile);
        }
    placeTile(layout, floor, left, well.y, Tile::Exit);
}

void generateFloor(Layout& layout, int floor, GraphRandom& rng) {
    const auto role = layout.levels[floor].role;
    if (role == FloorRole::Entrance) {
        buildEntranceHut(layout, floor);
    } else {
        encloseFloor(layout, floor);
        if (role != FloorRole::Roof) {
            for (int side : {-1, 1})
                buildRoomRows(layout, floor, side, rng);
            if (layout.map == Map::Evolution) buildLiftBank(layout, floor);
        }
    }
    for (int i = 0; i < layout.wells.GetSize(); ++i)
        buildStairwell(layout, floor, layout.wells[i]);
    placeExits(layout, floor);
    if (role == FloorRole::Roof) buildHelipad(layout, floor);
}
} // namespace

Result<Building> generate(Map map, uint32_t seed) {
    if (map < Map::Hospital || map > Map::Evolution)
        return Fail(ErrorCode::InvalidArgument, "Неизвестная карта.");
    Layout b;
    b.map = map;
    b.width = map == Map::Hospital ? 100 : 80;
    b.height = map == Map::Hospital ? 70 : map == Map::Bunker ? 60 : 80;
    b.floors = map == Map::Hospital ? 3 : map == Map::Bunker ? 5 : 9;
    if (auto s = b.cells.Resize(b.width * b.height * b.floors); !s)
        return std::unexpected(s.error());
    if (auto s = b.levels.Resize(b.floors); !s) return std::unexpected(s.error());
    for (int i = 0; i < b.floors; ++i) {
        const int base = map == Map::Bunker ? b.floors - 1 : 0;
        FloorRole role = FloorRole::Interior;
        if (map == Map::Bunker) role = i == base ? FloorRole::Entrance : FloorRole::Underground;
        if (map == Map::Evolution && i == b.floors - 1) role = FloorRole::Roof;
        b.levels[i] = {i - base + 1, (i - base) * Stairwell::floorHeight, role};
    }
    const int center = b.height / 2, gallery = center / 2;
    for (auto well : {Stairwell{8, center - 1, -1}, Stairwell{b.width - 9, center + 1, 1},
                      Stairwell{b.width / 2 - 7, center - gallery - 1, -1},
                      Stairwell{b.width / 2 + 7, center + gallery + 1, 1}}) {
        well.lastFloor = b.floors - 1;
        if (map == Map::Bunker && !b.wells.IsEmpty()) --well.lastFloor;
        if (auto added = b.wells.Append(well); !added)
            return std::unexpected(added.error());
    }
    GraphRandom rng(seed ^ 0xfbb932u);
    for (int floor = 0; floor < b.floors; ++floor)
        generateFloor(b, floor, rng);
    return Building::build(Move(b));
}
} // namespace evac
