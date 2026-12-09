#pragma once
#include "graphs/Graph.hpp"
#include <cassert>
#include <cstdint>

namespace evac {
template <class T> using Result = std::expected<T, const char*>;
using Status = Result<void>;
static_assert(__cpp_lib_expected >= 202202L);
enum class Map { Hospital, Bunker, Evolution };
enum class Tile {
    Floor,
    Wall,
    Glass,
    Desk,
    Bed,
    Crate,
    Plant,
    Door,
    Stair,
    Exit,
    Pad,
    Sign,
    Sofa,
    Table,
    Lift,
    Shaft,
    Flight
};
enum class FloorId : int {};
struct Point {
    int x{}, y{};
    FloorId floor{};
    constexpr Point() = default;
    constexpr Point(int x, int y, FloorId f) : x(x), y(y), floor(f) {}
    constexpr Point(int x, int y, int f) : Point(x, y, FloorId(f)) {}
    constexpr int level() const { return static_cast<int>(floor); }
};
struct Cell {
    Tile tile{Tile::Floor};
    VertexId vertex{-1};
    VertexId passage{-1}; // Общий идентификатор маршей и двух порогов между этажами.
    int8_t arrow{-1}; // Направление видимой разметки пути эвакуации.
    int8_t rise{}; // Высота центра пути в подступенках над плитой своего этажа.
};
using GridGraph = UndirectedGraph<Point, int>;
constexpr int dx[]{1, 0, -1, 0}, dy[]{0, 1, 0, -1};
constexpr int horizontalLength = 6; // Дециметры в клетке.
struct Stairwell {
    int x{}, y{}, direction{};
    static constexpr int run = 5, risers = 4 * run;
    static constexpr double floorHeight = 5.; // Три метра в координатах сетки по 0,6 м.
    Point at(int lane, int depth, int floor) const { return {x + lane, y + direction * depth, floor}; }
};
constexpr bool stair(Tile t) {
    return t == Tile::Stair || t == Tile::Flight;
}
constexpr bool solid(Tile t) {
    return (t >= Tile::Wall && t <= Tile::Plant) || (t >= Tile::Sofa && t <= Tile::Shaft);
}
struct Building {
    Map map{};
    int width{}, height{}, floors{};
    DynamicArray<Cell> cells;
    GridGraph graph;
    DynamicArray<Stairwell> wells;
    int index(Point p) const { return (p.level() * height + p.y) * width + p.x; }
    bool inside(Point p) const {
        return p.x >= 0 && p.x < width && p.y >= 0 && p.y < height && p.level() >= 0 && p.level() < floors;
    }
    const Cell& cell(Point p) const {
        assert(inside(p));
        return cells[index(p)];
    }
    Point point(VertexId v) const {
        auto p = graph.VertexData(v);
        assert(p);
        return **p;
    }
    double elevation(Point p) const { return p.level() + double(cell(p).rise) / Stairwell::risers; }
    int climb(Point p, Point q) const {
        return (q.level() - p.level()) * Stairwell::risers + cell(q).rise - cell(p).rise;
    }
    int cost(Point p, Point q) const {
        int delta = climb(p, q); // Время подъёма/спуска одинаково в обеих стратегиях.
        return delta == 0 ? horizontalLength : (delta == 1 || delta == -1 ? 8 : 9);
    }
    bool joinsOnFloor(Point p, Point q) const {
        const auto a = cell(p), b = cell(q);
        if (solid(a.tile) || solid(b.tile))
            return false;
        if (a.tile != Tile::Flight && b.tile != Tile::Flight)
            return true;
        const int delta = climb(p, q);
        return stair(a.tile) && stair(b.tile) && delta >= -2 && delta <= 2;
    }
    Tile tile(VertexId v) const { return cell(point(v)).tile; }
};
// Проводит рёбра только через соседние доступные клетки и верхние пороги лестничных маршей.
// Принимает ещё не индексированную планировку, возвращает проверенную связную топологию.
[[nodiscard]] Result<Building> materialize(Building layout);
[[nodiscard]] Result<Building> generate(Map map, uint32_t seed);
struct Config {
    Map map{Map::Evolution};
    uint32_t seed{42};
    int people{200}, employees{35}, visitors{35}, selfish{30}, vision{6}, fov{120};
    int limit{6000}, alarmTick{100}, capacity{8}, speedPercent{100};
    bool hazards{true};
};
[[nodiscard]] Status validate(const Config& c);
// Детерминированная ничья, не расходующая последовательности событий и спавна.
uint32_t ballot(uint32_t seed, int tick, int id);
} // namespace evac
