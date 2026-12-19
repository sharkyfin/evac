#include "core/generation.hpp"
#include "libs/GraphRandom.hpp"
#include <algorithm>

constexpr int hallHalfWidth = 3;
constexpr int retries = 4;
static int choose(GraphRandom& rng, int first, int last) {
    return first + *rng.Index(last - first + 1);
}
static void paint(Layout& layout, Point at, Tile tile) {
    layout.cells[layout.index(at)].tile = tile;
}
static void fill(Layout& layout, int level, Rect area, Tile tile) {
    for (int y = area.top; y < area.bottom; ++y)
        for (int x = area.left; x < area.right; ++x)
            paint(layout, {x, y, level}, tile);
}

// Положение шахт выбираем один раз на всё здание. В бункере только первая
// лестница доходит до наземной постройки, остальные заканчиваются под землёй.
static Status planShafts(Layout& layout, const Archetype& type, GraphRandom& rng) {
    const int count = choose(rng, type.minWells, type.maxWells);
    auto reserved = layout.wells.Reserve(count);
    if (!reserved) return reserved;
    for (int i = 0; i < count; ++i) {
        const int x = layout.width * (i + 1) / (count + 1) + choose(rng, -2, 2);
        const int direction = type.bunker && i == 0 ? -1 : choose(rng, 0, 1) ? 1 : -1;
        const int inset = choose(rng, 10, 12);
        const int y = direction < 0 ? inset : layout.height - 1 - inset;
        const int last = layout.floors - 1 - (type.bunker && i != 0 ? 1 : 0);
        if (auto added = layout.wells.Append({x, y, direction, 0, last}); !added) return added;
    }
    return {};
}

static void buildStairwell(Layout& layout, int floor, const Stairwell& well) {
    for (int depth = 0; depth <= well.run + 1; ++depth)
        for (int lane = -2; lane <= 2; ++lane)
            paint(layout, well.at(lane, depth, floor), depth ? Tile::Shaft : Tile::Floor);
    if (floor > well.firstFloor) paint(layout, well.at(1, 0, floor), Tile::Stair);
    if (floor == well.lastFloor) return;
    paint(layout, well.at(-1, 0, floor), Tile::Stair);
    well.forEachStep(floor, [&](Point p, int rise) {
        auto& cell = layout.cells[layout.index(p)];
        cell.tile = Tile::Flight;
        cell.rise = static_cast<int8_t>(rise);
    });
}

struct Strip { int first, end; };
// Сначала намечаем полосы коридоров вдоль и поперёк этажа. Прямоугольники
// между ними потом делим на комнаты, сохраняя подходы к лестницам.
struct FloorProgram {
    DynamicArray<Strip> northSouth;
    Strip eastWest[2]{};
    int bands{};
};

static Result<FloorProgram> planCirculation(const Layout& layout, GraphRandom& rng) {
    FloorProgram plan;
    int previous = 1;
    for (int i = 0; i <= layout.wells.GetSize(); ++i) {
        const bool atEdge = i == layout.wells.GetSize();
        const int left = atEdge ? layout.width - 1 : layout.wells[i].x - hallHalfWidth;
        // Широким блокам добавляем служебный проход, чтобы глубина помещений была ограничена.
        for (int cursor = previous; left - cursor > 26;) {
            const int start = cursor + choose(rng, 12, 19);
            if (auto added = plan.northSouth.Append({start, start + 3}); !added)
                return std::unexpected(added.error());
            cursor = start + 3;
        }
        if (atEdge) break;
        previous = left + 2 * hallHalfWidth + 1;
        if (auto added = plan.northSouth.Append({left, previous}); !added)
            return std::unexpected(added.error());
    }
    plan.bands = choose(rng, 1, 2);
    for (int i = 0; i < plan.bands; ++i) {
        const int center = (i + 1) * layout.height / (plan.bands + 1) + choose(rng, -4, 4);
        const int width = choose(rng, 3, 4);
        plan.eastWest[i] = {center - 1, center - 1 + width};
    }
    return plan;
}

static Tile roomFixture(RoomKind kind, bool secondary) {
    switch (kind) {
    case RoomKind::Ward: case RoomKind::Bunks: return secondary ? Tile::Cabinet : Tile::Bed;
    case RoomKind::Treatment: case RoomKind::Laboratory: return secondary ? Tile::Cabinet : Tile::LabBench;
    case RoomKind::Reception: case RoomKind::Checkpoint: return secondary ? Tile::Plant : Tile::Counter;
    case RoomKind::Waiting: case RoomKind::Lounge: return secondary ? Tile::Plant : Tile::Sofa;
    case RoomKind::Supply: case RoomKind::Technical: return secondary ? Tile::Cabinet : Tile::Crate;
    case RoomKind::Sanitary: case RoomKind::Kitchen: return secondary ? Tile::Cabinet : Tile::Counter;
    case RoomKind::Meeting: return secondary ? Tile::Plant : Tile::Table;
    default: return secondary ? Tile::Cabinet : Tile::Desk;
    }
}

static int fixtureWidth(Tile tile, int span) {
    if (span < 6) return 1;
    switch (tile) {
    case Tile::Desk: case Tile::Bed: case Tile::LabBench:
    case Tile::Sofa: case Tile::Counter: case Tile::Table: return 2;
    default: return 1;
    }
}

static Status furnishWall(Layout& layout, int roomId, Tile tile, int facing, GraphRandom& rng) {
    const auto& room = layout.rooms[roomId];
    const auto r = room.area;
    const bool vertical = facing % 2 != 0;
    const int first = vertical ? r.top : r.left;
    // Оставляем свободный подход к нижнему углу рядом со вторым рядом мебели.
    const int end = vertical ? r.bottom - 1 : r.right;
    const int width = fixtureWidth(tile, end - first);
    for (int start = first + 1; start + width < end; start += width + 2) {
        if (start != first + 1 && choose(rng, 0, 3) == 0) continue;
        const Point at = vertical ? Point{facing == 1 ? r.left : r.right - 1, start, room.floor}
                                  : Point{start, facing == 0 ? r.top : r.bottom - 1, room.floor};
        const Fixture item{roomId, at, tile, width, facing};
        if (auto added = layout.fixtures.Append(item); !added) return added;
        for (int i = 0; i < width; ++i) paint(layout, item.cell(i), tile);
    }
    return {};
}

static Status buildRoom(Layout& layout, Room room, int column, int lastColumn,
                        GraphRandom& planning, GraphRandom& furniture) {
    const int id = layout.rooms.GetSize();
    if (auto added = layout.rooms.Append(room); !added) return added;
    const auto r = room.area;
    fill(layout, int(room.floor), r, Tile::Floor);
    auto door = [&](bool west) {
        const Point at{west ? r.left - 1 : r.right, choose(planning, r.top + 1, r.bottom - 2), room.floor};
        paint(layout, at, Tile::Door);
        return layout.portals.Append({id, west ? column - 1 : column, at});
    };
    const bool west = column == lastColumn || (column > 0 && choose(planning, 0, 1));
    if (auto added = door(west); !added) return added;
    const bool twoDoors = column > 0 && column < lastColumn && choose(planning, 0, 4) == 0;
    if (twoDoors)
        if (auto added = door(!west); !added) return added;

    // Боковую стену можно занять только напротив единственной двери.
    const int facing = !twoDoors && choose(furniture, 0, 3) == 0 ? (west ? 3 : 1) : 0;
    if (auto placed = furnishWall(layout, id, roomFixture(room.kind, false), facing, furniture); !placed)
        return placed;
    if (r.bottom - r.top < 6 || (r.right - r.left) * (r.bottom - r.top) < 30) return {};
    return furnishWall(layout, id, roomFixture(room.kind, true), 2, furniture);
}

static Status planRooms(Layout& layout, int f, const Archetype& type, const FloorProgram& plan,
                        GraphRandom& planning, GraphRandom& furniture) {
    const int firstRoom = layout.rooms.GetSize();
    const int n = plan.northSouth.GetSize();
    for (int column = 0; column <= n; ++column) {
        const int left = column == 0 ? 1 : plan.northSouth[column - 1].end;
        const int right = column == n ? layout.width - 1 : plan.northSouth[column].first;
        if (right - left < 6) continue;
        for (int band = 0; band <= plan.bands; ++band) {
            const int end = band == plan.bands ? layout.height - 1 : plan.eastWest[band].first;
            int y = band == 0 ? 1 : plan.eastWest[band - 1].end;
            while (end - y >= 6) {
                int next = std::min(end, y + choose(planning, 7, 13));
                // Узкий остаток полосы отдаём последней комнате, чтобы не оставить карман без двери.
                if (end - next < 6) next = end;
                const Rect area{left + 1, y + 1, right - 1, next - 1};
                RoomKind kind = type.rooms[choose(planning, 0, int(type.rooms.size()) - 1)];
                if (type.bunker && layout.rooms.GetSize() == firstRoom) kind = RoomKind::Laboratory;
                if (!type.bunker && f == 0 && column == 0 && band == 0 && next == end)
                    kind = RoomKind::Reception;
                const Room room{FloorId(f), area, kind};
                if (auto built = buildRoom(layout, room, column, n, planning, furniture); !built) return built;
                y = next;
            }
        }
    }
    return {};
}

static Status solveFloor(Layout& layout, int f, const Archetype& type, GraphRandom& planning, GraphRandom& furniture) {
    auto plan = planCirculation(layout, planning);
    if (!plan) return std::unexpected(plan.error());
    fill(layout, f, {0, 0, layout.width, layout.height}, Tile::Wall);
    for (int i = 0; i < plan->northSouth.GetSize(); ++i) {
        const auto strip = plan->northSouth[i];
        fill(layout, f, {strip.first, 1, strip.end, layout.height - 1}, Tile::Floor);
    }
    for (int i = 0; i < plan->bands; ++i) {
        const auto strip = plan->eastWest[i];
        fill(layout, f, {1, strip.first, layout.width - 1, strip.end}, Tile::Floor);
        for (int j = 0; j < plan->northSouth.GetSize(); ++j) {
            const auto crossing = plan->northSouth[j];
            for (int y = strip.first; y < strip.end; ++y)
                for (int x = crossing.first; x < crossing.end; ++x)
                    layout.cells[layout.index({x, y, f})].place = Place::Junction;
        }
    }
    if (auto built = planRooms(layout, f, type, *plan, planning, furniture); !built) return built;

    if (type.roof) {
        for (int x = 1; x < layout.width - 1; ++x)
            for (int y : {0, layout.height - 1}) paint(layout, {x, y, f}, Tile::Glass);
        for (int y = 0; y < layout.height; ++y)
            for (int x : {0, layout.width - 1}) paint(layout, {x, y, f}, Tile::Glass);
    }
    if (f == 0 && !type.bunker) {
        paint(layout, {0, plan->eastWest[0].first + 1, f}, Tile::Exit);
        if (!type.roof)
            paint(layout, {layout.width - 1, plan->eastWest[plan->bands - 1].first + 1, f}, Tile::Exit);
    }
    return {};
}

static void buildHut(Layout& layout, int f) {
    const auto& well = layout.wells[0];
    const int far = well.y + well.direction * (Stairwell::run + 2);
    const int near = well.y - well.direction * 3;
    const Rect bounds{well.x - 4, std::min(far, near), well.x + 6, std::max(far, near) + 1};
    fill(layout, f, {0, 0, layout.width, layout.height}, Tile::Void);
    fill(layout, f, bounds, Tile::Wall);
    fill(layout, f, {bounds.left + 1, bounds.top + 1, bounds.right - 1, bounds.bottom - 1}, Tile::Floor);
    paint(layout, {bounds.left, well.y, f}, Tile::Exit);
}

// Место для посадки вертолёта оставляем свободным. Люди ждут в отдельной зоне рядом.
static void buildRoof(Layout& layout, int f) {
    fill(layout, f, {0, 0, layout.width, layout.height}, Tile::Wall);
    fill(layout, f, {1, 1, layout.width - 1, layout.height - 1}, Tile::Floor);
    const int x = layout.width / 2, y = layout.height / 2;
    fill(layout, f, {x - 10, y - 8, x + 11, y + 9}, Tile::Helipad);
    fill(layout, f, {x - 2, y + 12, x + 3, y + 15}, Tile::Pad);
}

static Status generateFloor(Layout& layout, int f, const Archetype& type, uint32_t attemptSeed) {
    const int ground = type.bunker ? layout.floors - 1 : 0;
    FloorRole role = type.bunker ? (f == ground ? FloorRole::Entrance : FloorRole::Underground) : FloorRole::Interior;
    if (type.roof && f == layout.floors - 1) role = FloorRole::Roof;
    layout.levels[f] = {f - ground + 1, (f - ground) * Stairwell::floorHeight, role};
    if (role == FloorRole::Entrance) buildHut(layout, f);
    else if (role == FloorRole::Roof) buildRoof(layout, f);
    else {
        // Отдельная последовательность для мебели позволяет менять обстановку,
        // сохраняя выбранные размеры комнат и расположение коридоров.
        GraphRandom planning(deterministicRoll(attemptSeed ^ 0x17fa81u, f, 0));
        GraphRandom furnishing(deterministicRoll(attemptSeed ^ 0x663af4u, f, 0));
        if (auto s = solveFloor(layout, f, type, planning, furnishing); !s) return s;
    }
    for (int i = 0; i < layout.wells.GetSize(); ++i) {
        const auto& well = layout.wells[i];
        if (!well.serves(f)) continue;
        buildStairwell(layout, f, well);
        const auto at = well.at(f == well.firstFloor ? -1 : 1, 0, f);
        const auto kind = role == FloorRole::Roof ? LandmarkKind::Roof : LandmarkKind::Floor;
        const auto street = i == 0 && f != ground && kind == LandmarkKind::Floor
            ? std::optional<int>{1} : std::nullopt;
        if (auto added = layout.landmarks.Append({at, kind, well.direction < 0 ? 1 : 3,
                                                   layout.levels[f].number, false, street}); !added)
            return added;
    }
    return {};
}

// После расстановки мебели и лестниц проверяем подход с обеих сторон двери.
// Если проход перекрыт, ищем место на той же стене с выходом в тот же коридор.
static Status repairPortals(Layout& layout) {
    for (int i = 0; i < layout.portals.GetSize(); ++i) {
        auto& p = layout.portals[i];
        const auto& room = layout.rooms[p.room];
        const auto at = p.at;
        if (at.floor != room.floor || at.y < room.area.top || at.y >= room.area.bottom ||
            (at.x != room.area.left - 1 && at.x != room.area.right))
            return Fail(ErrorCode::InvalidTopology, "Дверь не принадлежит помещению.");
        auto open = [&](int y) {
            for (int dx : {-1, 1})
                if (layout.cells[layout.index({at.x + dx, y, at.floor})].tile != Tile::Floor) return false;
            return true;
        };
        if (open(at.y)) continue;
        for (int y = room.area.top + 1; y < room.area.bottom - 1; ++y) {
            const Point candidate{at.x, y, at.floor};
            if (!open(y) || layout.cells[layout.index(candidate)].tile != Tile::Wall) continue;
            paint(layout, at, Tile::Wall);
            paint(layout, candidate, Tile::Door);
            p.at = candidate;
            break;
        }
        if (p.at.y == at.y) return Fail(ErrorCode::InvalidTopology, "Не удалось освободить подход к двери.");
    }
    return {};
}

static Result<Layout> draft(GenerationConfig config, const Archetype& type, int attempt) {
    Layout layout{.map = config.map, .width = config.width, .height = config.height,
                  .floors = type.floors, .seed = config.seed};
    if (auto s = layout.cells.Resize(layout.width * layout.height * layout.floors); !s)
        return std::unexpected(s.error());
    if (auto s = layout.levels.Resize(layout.floors); !s) return std::unexpected(s.error());
    const uint32_t attemptSeed = deterministicRoll(config.seed, attempt, int(config.map));
    GraphRandom stairs(attemptSeed ^ 0xa655e2u);
    if (auto s = planShafts(layout, type, stairs); !s) return std::unexpected(s.error());
    for (int f = 0; f < layout.floors; ++f)
        if (auto made = generateFloor(layout, f, type, attemptSeed); !made) return std::unexpected(made.error());
    if (auto s = repairPortals(layout); !s) return std::unexpected(s.error());
    return layout;
}

Result<Building> generate(GenerationConfig config) {
    if (!validMap(config.map))
        return Fail(ErrorCode::InvalidArgument, "Неизвестная карта.");
    const auto& type = archetypes[int(config.map)];
    if (config.width == 0) config.width = type.width;
    if (config.height == 0) config.height = type.height;
    if (config.width < 72 || config.width > 128 || config.height < 60 || config.height > 100)
        return Fail(ErrorCode::InvalidArgument, "Генератор поддерживает ширину 72–128 и длину 60–100 клеток.");
    Error last{ErrorCode::InvalidTopology, "Планировка не построена."};
    // Новая планировка может исправить ошибку связности. При остальных ошибках,
    // например нехватке памяти, повторять генерацию бессмысленно.
    for (int attempt = 0; attempt < retries; ++attempt) {
        auto layout = draft(config, type, attempt);
        auto building = layout ? Building::build(Move(*layout), /* сгенерированный план */ true)
                               : Result<Building>(std::unexpected(layout.error()));
        if (building || building.error().code != ErrorCode::InvalidTopology) return building;
        last = building.error();
    }
    return std::unexpected(last);
}

Result<Building> generate(Map map, uint32_t seed) { return generate({map, seed}); }
