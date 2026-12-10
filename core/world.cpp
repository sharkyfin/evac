#include "world.hpp"
#include "algorithms/Traversal.hpp"
#include "GraphRandom.hpp"
#include <climits>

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
Result<Building> Building::build(Layout layout, bool signs) {
    if (layout.map < Map::Hospital || layout.map > Map::Evolution ||
        layout.width < 1 || layout.height < 1 || layout.floors < 1 ||
        layout.width > INT_MAX / layout.height / layout.floors ||
        layout.cells.GetSize() != layout.width * layout.height * layout.floors)
        return Fail(ErrorCode::InvalidTopology, "Некорректные размеры планировки.");
    auto data = std::make_shared<Data>(Data{Move(layout), {}, {}, 0});
    auto& l = data->layout;
    auto& graph = data->graph;
    Building b(data);
    for (int i = 0; i < l.cells.GetSize(); ++i) {
        auto& cell = l.cells[i];
        if (cell.tile < Tile::Floor || cell.tile > Tile::Flight ||
            cell.arrow < -1 || cell.arrow > 3 ||
            (cell.tile == Tile::Flight ? (cell.rise <= 0 || cell.rise >= Stairwell::risers) : cell.rise != 0))
            return Fail(ErrorCode::InvalidTopology, "Некорректная геометрия клетки.");
        cell.vertex = VertexId(-1);
        cell.passage = PassageId(-1);
    }
    VertexId exit{-1};
    for (int f = 0; f < l.floors; ++f)
        for (int y = 0; y < l.height; ++y)
            for (int x = 0; x < l.width; ++x) {
                Point p{x, y, f};
                Cell& cell = l.cells[b.index(p)];
                if (solid(cell.tile))
                    continue;
                auto id = graph.AddVertex(p);
                if (!id)
                    return std::unexpected(id.error());
                cell.vertex = *id;
                data->exits += cell.tile == Tile::Exit || cell.tile == Tile::Pad;
                if (cell.tile == Tile::Exit)
                    exit = *id;
                for (auto q : {Point{x - 1, y, f}, Point{x, y - 1, f}}) {
                    if (!b.inside(q) || !b.joinsOnFloor(p, q))
                        continue;
                    auto edge = graph.AddEdge(*id, b.cell(q).vertex, b.cost(p, q));
                    if (!edge)
                        return std::unexpected(edge.error());
                }
            }
    for (int i = 0; i < l.wells.GetSize(); ++i) {
        const auto& well = l.wells[i];
        if ((well.direction != 1 && well.direction != -1) || l.floors < 2 ||
            well.x < 1 || well.x >= l.width - 1 || well.y < 0 || well.y >= l.height ||
            (well.direction < 0 ? well.y : l.height - 1 - well.y) < well.run + 1)
            return Fail(ErrorCode::InvalidTopology, "Шахта лестницы выходит за границы здания.");
        for (int f = 1; f < l.floors; ++f) {
            Point low = well.at(-1, 0, f - 1), high = well.at(1, 0, f);
            const PassageId passage{data->passages.GetSize()};
            auto attach = [&](Point p, Tile tile, int rise) {
                auto& cell = l.cells[b.index(p)];
                if (cell.tile != tile || cell.rise != rise || int(cell.passage) >= 0) return false;
                cell.passage = passage;
                return true;
            };
            if (!attach(low, Tile::Stair, 0) || !attach(high, Tile::Stair, 0))
                return Fail(ErrorCode::InvalidTopology, "Некорректные пороги лестницы.");
            for (int d = 1; d <= well.run; ++d)
                if (!attach(well.at(-1, d, f - 1), Tile::Flight, 2 * d - 1) ||
                    !attach(well.at(1, d, f - 1), Tile::Flight, well.risers - (2 * d - 1)))
                    return Fail(ErrorCode::InvalidTopology, "Некорректная геометрия лестничного марша.");
            for (int lane = -1; lane <= 1; ++lane)
                if (!attach(well.at(lane, well.run + 1, f - 1), Tile::Flight, well.risers / 2))
                    return Fail(ErrorCode::InvalidTopology, "Некорректная поворотная площадка.");
            if (auto added = data->passages.Append(low.floor); !added)
                return std::unexpected(added.error());
            Point lip = well.at(1, 1, f - 1);
            auto edge = graph.AddEdge(b.cell(lip).vertex, b.cell(high).vertex, b.cost(lip, high));
            if (!edge) return std::unexpected(edge.error());
        }
    }
    for (int i = 0; i < l.cells.GetSize(); ++i) {
        const auto& cell = l.cells[i];
        if (stair(cell.tile) && int(cell.passage) < 0)
            return Fail(ErrorCode::InvalidTopology, "Лестничная клетка не относится к маршу.");
        if (cell.tile != Tile::Flight) continue;
        int degree = 0;
        auto checked = graph.ForEachOutgoing(cell.vertex, [&](VertexId n, EdgeId) -> Status {
            ++degree;
            if (b.cell(b.point(n)).passage != cell.passage)
                return Fail(ErrorCode::InvalidTopology, "Лестничный марш соединён с чужим порогом.");
            return {};
        });
        if (!checked) return std::unexpected(checked.error());
        if (degree != 2)
            return Fail(ErrorCode::InvalidTopology, "Лестничный марш должен соединять два порога.");
    }
    if (!exit.Fits(graph.VertexCount()))
        return Fail(ErrorCode::InvalidTopology, "Нет наземного выхода.");
    auto reachable = BFS(graph, exit);
    if (!reachable)
        return std::unexpected(reachable.error());
    if (reachable->order.GetCount() != graph.VertexCount())
        return Fail(ErrorCode::InvalidTopology, "Изолированное помещение.");
    if (!signs)
        return b;
    // Обратный обход от выходов задаёт стрелки от дверей к путям эвакуации.
    auto marks = PrepareBfs(graph.VertexCount());
    if (!marks)
        return std::unexpected(marks.error());
    int count = 0;
    for (int i = 0; i < l.cells.GetSize(); ++i) {
        const Cell& c = l.cells[i];
        if (c.tile == Tile::Exit || c.tile == Tile::Pad) {
            marks->visited[c.vertex.Index()] = true;
            marks->order[count++] = c.vertex;
        }
    }
    if (auto status = TraverseBreadthFirst(graph, *marks, count); !status)
        return std::unexpected(status.error());
    for (int i = 0; i < count; ++i) {
        VertexId v = marks->order[i];
        if (b.tile(v) != Tile::Door && b.tile(v) != Tile::Stair)
            continue;
        while (true) {
            Point p = b.point(v);
            Cell& c = l.cells[b.index(p)];
            if (c.arrow >= 0 || c.tile == Tile::Exit || c.tile == Tile::Pad || c.tile == Tile::Flight)
                break;
            v = marks->predecessor[v.Index()].vertex;
            Point q = b.point(v);
            for (int d = 0; d < 4; ++d)
                if (p.x + dx[d] == q.x && p.y + dy[d] == q.y)
                    c.arrow = d;
        }
    }
    return b;
}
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
    for (int f = 0; f < b.floors; ++f) {
        auto put = [&](int x, int y, Tile t) { b.cells[b.index({x, y, f})].tile = t; };
        int w = b.width, h = b.height, mid = h / 2;
        for (int x = 0; x < w; ++x)
            for (int y = 0; y < h; ++y) {
                if (x == 0 || x == w - 1 || y == 0 || y == h - 1)
                    put(x, y, map == Map::Evolution ? Tile::Glass : Tile::Wall);
            }
        // Три продольные галереи и два сквозных поперечных прохода.
        // Внешний ряд комнат имеет выход в галерею, внутренний — сразу в две.
        const int bays = map == Map::Hospital ? 6 : map == Map::Bunker ? 5 : 4;
        for (int side : {-1, 1}) {
            for (int row = 0; row < 2; ++row) {
                int near = row ? gallery + 2 : 3, far = row ? mid - (side > 0 ? 1 : 0) : gallery - 2;
                for (int j = 0; j < bays; ++j) {
                    int left = j * (w - 1) / bays, right = (j + 1) * (w - 1) / bays;
                    int door = (left + right) / 2;
                    auto place = [&](int x, int depth, Tile tile) { put(x, mid + side * depth, tile); };
                    for (int x = left + 1; x < right; ++x) {
                        Tile t = x == door || x == door + 1 ? Tile::Door : Tile::Wall;
                        place(x, near, t);
                        if (!row)
                            place(x, far, t);
                    }
                    if (left)
                        for (int d = near; d <= far && d < mid - (side > 0 ? 1 : 0); ++d)
                            place(left, d, d == (near + far) / 2 ? Tile::Door : Tile::Wall);
                    bool lounge = (j + row + f + (side > 0)) % 4 == 0;
                    Tile item = map == Map::Hospital ? Tile::Bed
                                : map == Map::Bunker ? Tile::Crate
                                                     : Tile::Desk;
                    if (lounge) {
                        for (int x = left + 3; x < left + 7; ++x)
                            place(x, near + 3, Tile::Sofa);
                        for (int x = right - 6; x < right - 3; ++x)
                            place(x, near + 5, Tile::Table);
                    } else {
                        for (int d = near + 3; d <= far - 2; d += map == Map::Bunker ? 3 : 4)
                            for (int x : {left + 3, right - 5}) {
                                int start = x + int(rng.Next() >> 31);
                                place(start, d, item);
                                place(start + 1, d, item);
                            }
                    }
                    place(right - 2, near + 1, Tile::Plant);
                }
            }
            for (int x : {w / 4, 3 * w / 4})
                for (int d = 3; d <= gallery - 2; ++d)
                    for (int offset = -1; offset <= 1; ++offset)
                        put(x + offset, mid + side * d, Tile::Floor);
        }
        if (map == Map::Evolution) {
            for (int x = w / 2 - 3; x <= w / 2 + 3; ++x)
                for (int y = mid - 6; y <= mid - 3; ++y)
                    put(x, y, y == mid - 3 && x % 2 == 0 ? Tile::Lift : Tile::Wall);
        }
        for (int i = 0; i < b.wells.GetSize(); ++i) {
            const auto& well = b.wells[i];
            auto mark = [&](int lane, int depth, Tile tile, int rise = 0) {
                auto& c = b.cells[b.index(well.at(lane, depth, f))];
                c.tile = tile;
                c.rise = rise;
            };
            // Дверь соседней комнаты выводит на коридор в обход шахты.
            for (int offset : {-4, 4})
                put(well.x + offset, well.y + 2 * well.direction, Tile::Door);
            // Проём сохраняется на верхнем этаже: в нём виден марш снизу.
            for (int d = 1; d <= well.run + 1; ++d)
                for (int lane = -2; lane <= 2; ++lane)
                    mark(lane, d, Tile::Shaft);
            for (int lane = -2; lane <= 2; ++lane)
                mark(lane, 0, Tile::Floor);
            if (f > 0)
                mark(1, 0, Tile::Stair);
            if (f + 1 == b.floors)
                continue;
            mark(-1, 0, Tile::Stair);
            for (int d = 1; d <= well.run; ++d) {
                mark(-1, d, Tile::Flight, 2 * d - 1);
                mark(1, d, Tile::Flight, well.risers - (2 * d - 1));
            }
            for (int lane = -1; lane <= 1; ++lane)
                mark(lane, well.run + 1, Tile::Flight, well.risers / 2);
        }

        if (!f || (map == Map::Bunker && f == 2))
            put(0, mid, Tile::Exit);
        if (!f && map == Map::Hospital)
            put(w - 1, mid, Tile::Exit);
        if (map == Map::Evolution && f == b.floors - 1)
            for (int x = w / 2 - 2; x <= w / 2 + 2; ++x)
                for (int y = mid - 1; y <= mid + 1; ++y)
                    put(x, y, Tile::Pad);
    }
    return Building::build(Move(b), true);
}
} // namespace evac
