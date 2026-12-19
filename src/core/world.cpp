#include "core/world.hpp"
#include "libs/algorithms/Traversal.hpp"
#include <cassert>
#include <climits>
#include <cmath>
#include <new>

struct Building::Data {
    Layout layout;
    GridGraph graph{};
    DynamicArray<FloorId> passages{};
    int exits{};
    bool landingPad{};
};

Building::Building(const SharedPtr<Data>& owner) : data(owner) {}
Building::Building(const Building&) noexcept = default;
Building& Building::operator=(const Building&) noexcept = default;
Building::~Building() = default;

SharedPtr<Profiles> standardMix(int employees, int visitors) {
    SharedPtr<Profiles> mix(new Profiles);
    const int rest = employees >= 0 && employees <= 100 && visitors >= 0 && visitors <= 100
        ? 100 - employees - visitors : -1;
    if (!mix->Append({"employees", "Сотрудник", employees, true, 0, 0, 100, true}) ||
        !mix->Append({"visitors", "Посетитель", visitors, false, 18, 87, 100, false}) ||
        !mix->Append({"strangers", "Незнакомец", rest, false, 0, 0, 100, false})) return SharedPtr<Profiles>();
    return mix;
}

Status validate(const Profiles& profiles) {
    int remaining = 100;
    for (int i = 0; i < profiles.GetSize(); ++i) {
        const auto& p = profiles[i];
        if (p.key.empty() || p.key.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos ||
            p.name.empty() || p.share < 0 || p.share > remaining || p.pace < 1 || p.pace > 300 ||
            p.minSteps < 0 || p.minSteps > p.maxSteps || (p.knowsPlan && p.maxSteps))
            return Fail(ErrorCode::InvalidArgument, "Проверьте долю, знания и скорость каждого профиля.");
        for (int j = 0; j < i; ++j)
            if (p.key == profiles[j].key) return Fail(ErrorCode::InvalidArgument, "Ключ профиля повторяется.");
        remaining -= p.share;
    }
    if (remaining)
        return Fail(ErrorCode::InvalidArgument, "Сумма долей профилей должна равняться 100%.");
    return {};
}

Status validate(const Config& c) {
    if (!validMap(c.map))
        return Fail(ErrorCode::InvalidArgument, "Неизвестная карта.");
    if (c.people < 1)
        return Fail(ErrorCode::InvalidArgument, "Укажите положительное число людей.");
    if (!c.profiles) return Fail(ErrorCode::Allocation, "Недоступны профили агентов.");
    if (auto result = validate(*c.profiles); !result) return result;
    if (c.selfish < 0 || c.selfish > 100) return Fail(ErrorCode::InvalidArgument, "Доля эгоистов от 0 до 100%.");
    if (c.vision < 1 || c.vision > maximumVision || c.fov < 45 || c.fov > 360)
        return Fail(ErrorCode::InvalidArgument, "Радиус 1–36 м, угол 45–360°.");
    if (c.limit < 1 || c.limit > 36000 || c.alarmTick < 0 || c.alarmTick > 36000 || c.speedPercent < 50 ||
        c.speedPercent > 150 || c.capacity < 1)
        return Fail(ErrorCode::InvalidArgument, "Недопустимое время или вместимость.");
    if (c.strategy < Strategy::Cognitive || c.strategy > Strategy::Reactive)
        return Fail(ErrorCode::InvalidArgument, "Неизвестный алгоритм навигации.");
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
    Layout copy{.map = layout.map, .width = layout.width, .height = layout.height,
                .floors = layout.floors, .seed = layout.seed};
    auto clone = [](auto& dst, const auto& src) -> Status {
        auto owned = src.Clone();
        if (!owned) return std::unexpected(owned.error());
        dst = Move(*owned);
        return {};
    };
    if (auto s = clone(copy.cells, layout.cells); !s) return std::unexpected(s.error());
    if (auto s = clone(copy.wells, layout.wells); !s) return std::unexpected(s.error());
    if (auto s = clone(copy.levels, layout.levels); !s) return std::unexpected(s.error());
    if (auto s = clone(copy.rooms, layout.rooms); !s) return std::unexpected(s.error());
    if (auto s = clone(copy.portals, layout.portals); !s) return std::unexpected(s.error());
    if (auto s = clone(copy.fixtures, layout.fixtures); !s) return std::unexpected(s.error());
    if (auto s = clone(copy.landmarks, layout.landmarks); !s) return std::unexpected(s.error());
    return Building::build(Move(copy), /* готовая планировка */ false);
}
static Status validateLayoutDimensions(const Layout& layout) {
    if (!validMap(layout.map) ||
        layout.width < 1 || layout.height < 1 || layout.floors < 1 ||
        layout.width > INT_MAX / layout.height / layout.floors ||
        layout.cells.GetSize() != layout.width * layout.height * layout.floors)
        return Fail(ErrorCode::InvalidTopology, "Некорректные размеры планировки.");
    return {};
}

static Status resetCellTopology(Layout& layout) {
    for (int i = 0; i < layout.cells.GetSize(); ++i) {
        auto& cell = layout.cells[i];
        if (cell.tile < Tile::Floor || cell.tile > Tile::Counter ||
            (cell.tile > Tile::Pad && cell.tile < Tile::Sofa) ||
            (cell.tile == Tile::Flight ? (cell.rise <= 0 || cell.rise >= Stairwell::risers) : cell.rise != 0))
            return Fail(ErrorCode::InvalidTopology, "Некорректная геометрия клетки.");
        cell.exitBoard = false;
        cell.landmark = -1;
        cell.vertex = VertexId(-1);
        cell.passage = PassageId(-1);
    }
    return {};
}

static Result<VertexId> indexFloorCells(Layout& layout, const Building& building, GridGraph& graph,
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
                if (!id) return id;
                cell.vertex = *id;
                if (cell.tile == Tile::Door) cell.place = Place::Door;
                if (cell.tile == Tile::Flight) cell.place = Place::Flight;
                if (cell.tile == Tile::Floor && cell.place == Place::Unknown && !layout.rooms.IsEmpty())
                    cell.place = layout.levels[f].supportsPopulation() ? Place::Corridor : Place::Hall;
                landingPad |= cell.tile == Tile::Pad;
                exitCount += exitTile(cell.tile);
                if (cell.tile == Tile::Exit)
                    groundExit = *id;
                // Слева и сверху вершины уже созданы. Для неориентированного графа
                // этого достаточно, чтобы провести каждое ребро ровно один раз.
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

static Status connectStairFlight(Layout& layout, const Building& building, GridGraph& graph,
                          DynamicArray<FloorId>& passages, const Stairwell& well, int lowerLevel) {
    Point low = well.at(-1, 0, lowerLevel), high = well.at(1, 0, lowerLevel + 1);
    const PassageId passage{passages.GetSize()};
    auto attach = [&](Point p, Tile tile, int rise) {
        auto& cell = layout.cells[layout.index(p)];
        if (cell.tile != tile || cell.rise != rise || int(cell.passage) >= 0) return false;
        cell.passage = passage;
        if (tile == Tile::Stair) cell.place = p.floor == low.floor ? Place::Up : Place::Down;
        return true;
    };
    if (!attach(low, Tile::Stair, 0) || !attach(high, Tile::Stair, 0))
        return Fail(ErrorCode::InvalidTopology, "Некорректные пороги лестницы.");
    bool valid = true;
    well.forEachStep(lowerLevel, [&](Point p, int rise) { valid &= attach(p, Tile::Flight, rise); });
    if (!valid) return Fail(ErrorCode::InvalidTopology, "Некорректная геометрия лестничного марша или площадки.");
    if (auto added = passages.Append(low.floor); !added)
        return added;
    // Последний участок марша хранится этажом ниже верхнего порога.
    // Только этот шаг пересекает границу двух сеток, поэтому добавляем его отдельно.
    Point lip = well.at(1, 1, lowerLevel);
    auto edge = graph.AddEdge(building.cell(lip).vertex, building.cell(high).vertex, building.cost(lip, high));
    if (!edge) return std::unexpected(edge.error());
    return {};
}

static Status connectStairwells(Layout& layout, const Building& building, GridGraph& graph, DynamicArray<FloorId>& passages) {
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

static Status validateStairConnections(const Building& building) {
    for (int i = 0; i < building.cells().GetSize(); ++i) {
        const auto& cell = building.cells()[i];
        if (stair(cell.tile) && int(cell.passage) < 0)
            return Fail(ErrorCode::InvalidTopology, "Лестничная клетка не относится к маршу.");
        if (cell.tile != Tile::Flight) continue;
        int degree = 0;
        auto checked = building.graph().ForEachOutgoing(cell.vertex, [&](VertexId n, EdgeId) -> Status {
            ++degree;
            if (building.cell(n).passage != cell.passage)
                return Fail(ErrorCode::InvalidTopology, "Лестничный марш соединён с чужим порогом.");
            return {};
        });
        if (!checked) return checked;
        // С любой ступени можно идти только вперёд или назад. Третья связь позволила бы
        // сойти с лестницы посреди пролёта.
        if (degree != 2)
            return Fail(ErrorCode::InvalidTopology, "Лестничный марш должен соединять два порога.");
    }
    return {};
}

static Status validateGroundExitReachability(const GridGraph& graph, VertexId exit) {
    if (!exit.Fits(graph.VertexCount()))
        return Fail(ErrorCode::InvalidTopology, "Нет наземного выхода.");
    // Переходы двусторонние. Если из одного наземного выхода достижим весь граф,
    // значит, из любой проходимой клетки можно добраться до этого выхода.
    auto reachable = BFS(graph, exit);
    if (!reachable)
        return std::unexpected(reachable.error());
    if (reachable->order.GetCount() != graph.VertexCount())
        return Fail(ErrorCode::InvalidTopology, "Изолированное помещение.");
    return {};
}

static Status prepareFloors(Layout& layout) {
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

static Status validateProgram(Layout& layout) {
    if (layout.rooms.IsEmpty() && layout.fixtures.IsEmpty() && layout.portals.IsEmpty()) return {};
    // Ноль оставляем для клеток вне комнат. Номер комнаты сдвигаем на единицу,
    // а уже занятую мебелью клетку помечаем значением −1.
    DynamicArray<int> owners;
    if (auto sized = owners.Resize(layout.cells.GetSize()); !sized) return sized;
    for (int i = 0; i < layout.rooms.GetSize(); ++i) {
        const auto& room = layout.rooms[i];
        const auto [left, top, right, bottom] = room.area;
        if (right <= left || bottom <= top || !layout.inside({left, top, room.floor}) ||
            !layout.inside({right - 1, bottom - 1, room.floor}))
            return Fail(ErrorCode::InvalidTopology, "Помещение выходит за границы этажа.");
        for (int y = top; y < bottom; ++y)
            for (int x = left; x < right; ++x) {
                auto& owner = owners[layout.index({x, y, room.floor})];
                if (owner) return Fail(ErrorCode::InvalidTopology, "Помещения пересекаются.");
                owner = i + 1;
                layout.cells[layout.index({x, y, room.floor})].place = Place::Room;
            }
    }
    for (int i = 0; i < layout.fixtures.GetSize(); ++i) {
        const auto& fixture = layout.fixtures[i];
        if (!layout.inside(fixture.at) || fixture.width < 1 ||
            fixture.width > (fixture.alongY() ? layout.height - fixture.at.y : layout.width - fixture.at.x) ||
            fixture.room < 0 || fixture.room >= layout.rooms.GetSize() || !solid(fixture.tile) ||
            fixture.facing < 0 || fixture.facing > 3)
            return Fail(ErrorCode::InvalidTopology, "Некорректный предмет.");
        for (int offset = 0; offset < fixture.width; ++offset) {
            const int index = layout.index(fixture.cell(offset));
            if (owners[index] != fixture.room + 1 || layout.cells[index].tile != fixture.tile)
                return Fail(ErrorCode::InvalidTopology, "Предмет пересекает границу помещения или другой предмет.");
            owners[index] = -1;
        }
    }
    for (int i = 0; i < layout.portals.GetSize(); ++i) {
        const auto& portal = layout.portals[i];
        if (portal.room < 0 || portal.room >= layout.rooms.GetSize() || !layout.inside(portal.at) ||
            layout.cells[layout.index(portal.at)].tile != Tile::Door || portal.corridor < 0)
            return Fail(ErrorCode::InvalidTopology, "Портал не совпадает с дверью.");
    }
    return {};
}

static Status indexLandmarks(Layout& layout, bool procedural) {
    for (int i = 0; i < layout.landmarks.GetSize(); ++i) {
        auto& sign = layout.landmarks[i];
        if (!layout.inside(sign.at) || sign.facing < 0 || sign.facing >= 4)
            return Fail(ErrorCode::InvalidTopology, "Табличка вне планировки.");
        auto& cell = layout.cells[layout.index(sign.at)];
        if (solid(cell.tile) || cell.landmark >= 0 || (sign.kind == LandmarkKind::Exit && cell.tile != Tile::Exit))
            return Fail(ErrorCode::InvalidTopology, "Некорректное место таблички.");
        cell.landmark = i;
        cell.exitBoard = sign.kind == LandmarkKind::Exit;
        if (cell.exitBoard && !procedural) sign.twoSided = true;
    }

    auto isExit = [&](Point p) {
        return layout.inside(p) && layout.cells[layout.index(p)].tile == Tile::Exit;
    };
    for (int f = 0; f < layout.floors; ++f)
        for (int y = 0; y < layout.height; ++y)
            for (int x = 0; x < layout.width; ++x) {
                if (!isExit({x, y, f}) || isExit({x - 1, y, f}) || isExit({x, y - 1, f})) continue;
                // Широкий проём даёт несколько клеток для выхода, но общую табличку
                // ставим один раз, как можно ближе к середине.
                const bool alongX = isExit({x + 1, y, f});
                int span = 1;
                while (isExit({x + (alongX ? span : 0), y + (alongX ? 0 : span), f})) ++span;
                const int middle = (span - 1) / 2;
                const Point at{x + (alongX ? middle : 0), y + (alongX ? 0 : middle), f};
                auto& cell = layout.cells[layout.index(at)];
                if (cell.exitBoard) continue;
                if (cell.landmark >= 0) return Fail(ErrorCode::InvalidTopology, "Две таблички у выхода.");
                int face = 0;
                for (int d = 0; d < 4; ++d) {
                    const Point next{at.x + dx[d], at.y + dy[d], at.floor};
                    if (layout.inside(next) && !solid(layout.cells[layout.index(next)].tile) && !isExit(next)) {
                        face = d;
                        break;
                    }
                }
                cell.landmark = layout.landmarks.GetSize();
                cell.exitBoard = true;
                if (auto s = layout.landmarks.Append({.at = at, .kind = LandmarkKind::Exit, .facing = face,
                                                       .number = layout.levels[f].number, .street = procedural,
                                                       .twoSided = !procedural}); !s) return s;
            }
    return {};
}

Result<Building> Building::build(Layout layout, bool procedural) try {
    if (auto result = validateLayoutDimensions(layout); !result) return std::unexpected(result.error());
    if (auto result = resetCellTopology(layout); !result) return std::unexpected(result.error());

    if (auto result = prepareFloors(layout); !result) return std::unexpected(result.error());
    if (auto result = validateProgram(layout); !result) return std::unexpected(result.error());
    for (int i = 0; i < layout.wells.GetSize(); ++i)
        if (layout.wells[i].lastFloor == -1) layout.wells[i].lastFloor = layout.floors - 1;
    if (auto s = indexLandmarks(layout, procedural); !s) return std::unexpected(s.error());

    SharedPtr<Data> data(new Data{.layout = Move(layout)});
    const Building building(data);
    // Сначала нумеруем все клетки, по которым можно пройти. Лестницы связывают
    // уже готовые этажи, и только после этого можно проверять связность здания.
    auto groundExit = indexFloorCells(data->layout, building, data->graph, data->exits, data->landingPad);
    if (!groundExit) return std::unexpected(groundExit.error());
    if (auto result = connectStairwells(data->layout, building, data->graph, data->passages); !result)
        return std::unexpected(result.error());
    if (auto result = validateStairConnections(building); !result) return std::unexpected(result.error());
    if (auto result = validateGroundExitReachability(data->graph, *groundExit); !result)
        return std::unexpected(result.error());
    return building;
} catch (const std::bad_alloc&) {
    return Fail(ErrorCode::Allocation, "Не удалось выделить память для здания.");
}
const Landmark* Building::landmark(Point p) const {
    const int id = cell(p).landmark;
    return id >= 0 ? &landmarks()[id] : nullptr;
}

// Сравниваем контур, перегородки и лестницы. Перестановка мебели не меняет этот
// отпечаток, хотя может изменить доступные проходы.
uint64_t Building::topologyHash() const {
    uint64_t hash = 14695981039346656037ull;
    auto add = [&](uint32_t value) {
        hash ^= value;
        hash *= 1099511628211ull;
    };
    add(width()); add(height()); add(floors());
    for (int i = 0; i < cells().GetSize(); ++i) {
        const auto& cell = cells()[i];
        switch (cell.tile) {
        case Tile::Wall: case Tile::Glass: case Tile::Door: case Tile::Exit:
        case Tile::Stair: case Tile::Shaft: case Tile::Flight: case Tile::Void: case Tile::Helipad:
            add(uint32_t(cell.tile)); break;
        default: add(0);
        }
        add(uint32_t(cell.rise));
    }
    for (int i = 0; i < wells().GetSize(); ++i) {
        const auto& well = wells()[i];
        add(well.x); add(well.y); add(well.direction); add(well.firstFloor); add(well.lastFloor);
    }
    return hash;
}

int Building::passageCount() const { return data->passages.GetSize(); }

FloorId Building::lowerFloor(PassageId id) const { return data->passages[int(id)]; }

int Building::exitCount() const { return data->exits; }

bool Building::hasLandingPad() const { return data->landingPad; }

Map Building::map() const { return data->layout.map; }

int Building::width() const { return data->layout.width; }

int Building::height() const { return data->layout.height; }

int Building::floors() const { return data->layout.floors; }

const Floor& Building::floor(FloorId id) const { return data->layout.levels[int(id)]; }

const DynamicArray<Cell>& Building::cells() const { return data->layout.cells; }

const DynamicArray<Stairwell>& Building::wells() const { return data->layout.wells; }

const DynamicArray<Room>& Building::rooms() const { return data->layout.rooms; }

const DynamicArray<Portal>& Building::portals() const { return data->layout.portals; }

const DynamicArray<Fixture>& Building::fixtures() const { return data->layout.fixtures; }

const DynamicArray<Landmark>& Building::landmarks() const { return data->layout.landmarks; }

uint32_t Building::generationSeed() const { return data->layout.seed; }

const GridGraph& Building::graph() const { return data->graph; }

int Building::index(Point p) const { return data->layout.index(p); }

bool Building::inside(Point p) const { return data->layout.inside(p); }

const Cell& Building::cell(Point p) const {
    assert(inside(p));
    return cells()[index(p)];
}

Point Building::point(VertexId v) const {
    auto p = graph().VertexData(v);
    assert(p);
    return **p;
}

double Building::elevation(Point p) const { return floor(p.floor).height + cell(p).rise * Stairwell::floorHeight / Stairwell::risers; }

int Building::climb(Point p, Point q) const {
    return (q.level() - p.level()) * Stairwell::risers + cell(q).rise - cell(p).rise;
}

// Подъём и спуск увеличивают длину шага одинаково. Один и тот же вес ребра
// используется при поиске и при расчёте длительности шага.
int Building::cost(Point p, Point q) const {
    const int delta = climb(p, q);
    return delta == 0 ? horizontalLength : (delta == 1 || delta == -1 ? 8 : 9);
}

bool Building::joinsOnFloor(Point p, Point q) const {
    const auto a = cell(p), b = cell(q);
    if (solid(a.tile) || solid(b.tile))
        return false;
    if (a.tile != Tile::Flight && b.tile != Tile::Flight)
        return true;
    const int delta = climb(p, q);
    return stair(a.tile) && stair(b.tile) && delta >= -2 && delta <= 2;
}

const Cell& Building::cell(VertexId v) const { return cell(point(v)); }

Tile Building::tile(VertexId v) const { return cell(v).tile; }

int Layout::index(Point p) const { return (p.level() * height + p.y) * width + p.x; }

bool Layout::inside(Point p) const {
    return p.x >= 0 && p.x < width && p.y >= 0 && p.y < height && p.level() >= 0 && p.level() < floors;
}

bool Stairwell::serves(int floor) const { return firstFloor <= floor && floor <= lastFloor; }

Point Stairwell::at(int lane, int depth, int floor) const { return {x + lane, y + direction * depth, floor}; }

bool Floor::supportsPopulation() const { return role != FloorRole::Entrance && role != FloorRole::Roof; }

bool Fixture::alongY() const { return facing % 2 != 0; }

Point Fixture::cell(int offset) const {
    return {at.x + (alongY() ? 0 : offset), at.y + (alongY() ? offset : 0), at.floor};
}

int directionTo(Point from, Point to) {
    for (int direction = 0; direction < 4; ++direction)
        if (to.x - from.x == dx[direction] && to.y - from.y == dy[direction]) return direction;
    return -1;
}
