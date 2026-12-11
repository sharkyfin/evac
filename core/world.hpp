#pragma once
#include "graphs/Graph.hpp"
#include <cassert>
#include <cstdint>
#include <memory>
#include <optional>

#ifdef EVAC_LAB_SHARED_PTR
// В обеих лабораторных есть глобальные Move, Swap и DefaultDelete.
namespace evac::lab {
#include <SharedPtr.hpp>
}
#endif

namespace evac {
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
    Sofa = 12, // Числа плиток входят в контракт геометрии WASM.
    Table,
    Lift,
    Shaft,
    Flight,
    Void,
    Helipad, // Посадочная зона вертолёта отделена от клеток ожидания Pad.
    LabBench,
    Cabinet,
    Counter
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
enum class PassageId : int {};

enum class Place : uint8_t { Unknown, Room, Door, Corridor, Junction, Hall, Up, Down, Flight };
struct Cell {
    Tile tile{Tile::Floor};
    VertexId vertex{-1};
    PassageId passage{-1}; // Общий идентификатор маршей и двух порогов между этажами.
    bool exitBoard{}; // Одна табличка на физический проём.
    int8_t rise{}; // Высота центра пути в подступенках над плитой своего этажа.
    int landmark{-1};
    Place place{};
};
using GridGraph = UndirectedGraph<Point, int>;
constexpr int dx[]{1, 0, -1, 0}, dy[]{0, 1, 0, -1};
inline int directionTo(Point from, Point to) {
    for (int direction = 0; direction < 4; ++direction)
        if (to.x - from.x == dx[direction] && to.y - from.y == dy[direction]) return direction;
    return -1;
}
constexpr int horizontalLength = 6; // Дециметры в клетке.
struct Stairwell {
    int x{}, y{}, direction{};
    int firstFloor{}, lastFloor{-1}; // Включительно, по индексам хранения.
    bool serves(int floor) const { return firstFloor <= floor && floor <= lastFloor; }
    static constexpr int run = 5, risers = 4 * run;
    static constexpr double floorHeight = 5.; // Три метра в координатах сетки по 0,6 м.
    Point at(int lane, int depth, int floor) const { return {x + lane, y + direction * depth, floor}; }
};
constexpr bool stair(Tile t) {
    return t == Tile::Stair || t == Tile::Flight;
}
constexpr bool solid(Tile t) {
    return t == Tile::Void || t == Tile::Helipad || (t >= Tile::LabBench && t <= Tile::Counter) ||
           (t >= Tile::Wall && t <= Tile::Plant) || (t >= Tile::Sofa && t <= Tile::Shaft);
}
enum class FloorRole { Interior, Underground, Entrance, Roof };
struct Floor {
    int number{};
    double height{}; // Координаты сетки относительно поверхности.
    FloorRole role{FloorRole::Interior};
    int left{}, top{}, right{}, bottom{}; // Полуоткрытая область контура, Void задаёт маску.
    bool supportsPopulation() const { return role != FloorRole::Entrance && role != FloorRole::Roof; }
};
struct Rect { int left{}, top{}, right{}, bottom{}; };
enum class RoomKind {
    Ward, Treatment, Reception, Staff, Waiting, Supply, Sanitary,
    Laboratory, Command, Technical, Bunks, Checkpoint,
    Office, OpenOffice, Meeting, Lounge, Kitchen
};
struct Room { FloorId floor; Rect area; RoomKind kind; };
struct Portal { int room{}, corridor{}; Point at; };
struct Fixture {
    int room{};
    Point at;
    Tile tile{};
    int width{1}, facing{};
    bool alongY() const { return facing % 2 != 0; }
    Point cell(int offset) const {
        return {at.x + (alongY() ? 0 : offset), at.y + (alongY() ? offset : 0), at.floor};
    }
};
enum class LandmarkKind { Exit, Floor, Roof };
struct Landmark {
    Point at;
    LandmarkKind kind;
    int facing{}, number{};
    bool street{};
    std::optional<int> streetReference{};
};
inline constexpr int generatorVersion = 1;
struct GenerationConfig {
    Map map{Map::Evolution};
    uint32_t seed{42};
    int width{}, height{};
};
// Планировка принадлежит редактору до построения графа.
struct Layout {
    Map map{};
    int width{}, height{}, floors{};
    DynamicArray<Cell> cells;
    DynamicArray<Stairwell> wells;
    DynamicArray<Floor> levels;
    DynamicArray<Room> rooms;
    DynamicArray<Portal> portals;
    DynamicArray<Fixture> fixtures;
    DynamicArray<Landmark> landmarks;
    uint32_t seed{};
    int generation{};
    int index(Point p) const { return (p.level() * height + p.y) * width + p.x; }
    bool inside(Point p) const {
        return p.x >= 0 && p.x < width && p.y >= 0 && p.y < height && p.level() >= 0 && p.level() < floors;
    }
};

// Копирование дескриптора продлевает жизнь общей топологии.
class Building {
    template <class T>
#ifdef EVAC_LAB_SHARED_PTR
    using Owner = lab::SharedPtr<T>;
#else
    using Owner = std::shared_ptr<T>;
#endif
    struct Data {
        Layout layout;
        GridGraph graph;
        DynamicArray<FloorId> passages;
        int exits{};
        bool landingPad{};
    };
    Owner<const Data> data;
    explicit Building(const Owner<Data>& owner) : data(owner) {}
    static Result<Owner<Data>> allocate(Layout);
    static Result<Building> build(Layout);
    friend Result<Building> materialize(const Layout&);
    friend Result<Building> generate(GenerationConfig);

public:
    Building(const Building&) noexcept = default;
    Building& operator=(const Building&) noexcept = default;
    int passageCount() const { return data->passages.GetSize(); }
    FloorId lowerFloor(PassageId id) const { return data->passages[int(id)]; }
    int exitCount() const { return data->exits; }
    bool hasLandingPad() const { return data->landingPad; }
    Map map() const { return data->layout.map; }
    int width() const { return data->layout.width; }
    int height() const { return data->layout.height; }
    int floors() const { return data->layout.floors; }
    const Floor& floor(FloorId id) const { return data->layout.levels[int(id)]; }
    const auto& cells() const { return data->layout.cells; }
    const auto& wells() const { return data->layout.wells; }
    const auto& rooms() const { return data->layout.rooms; }
    const auto& portals() const { return data->layout.portals; }
    const auto& fixtures() const { return data->layout.fixtures; }
    const auto& landmarks() const { return data->layout.landmarks; }
    const Landmark* landmark(Point p) const;
    uint32_t generationSeed() const { return data->layout.seed; }
    int generation() const { return data->layout.generation; }
    uint64_t topologyHash() const;
    const GridGraph& graph() const { return data->graph; }
    int index(Point p) const { return data->layout.index(p); }
    bool inside(Point p) const { return data->layout.inside(p); }
    const Cell& cell(Point p) const {
        assert(inside(p));
        return cells()[index(p)];
    }
    Point point(VertexId v) const {
        auto p = graph().VertexData(v);
        assert(p);
        return **p;
    }
    double elevation(Point p) const { return floor(p.floor).height + cell(p).rise * Stairwell::floorHeight / Stairwell::risers; }
    int climb(Point p, Point q) const {
        return (q.level() - p.level()) * Stairwell::risers + cell(q).rise - cell(p).rise;
    }
    int cost(Point p, Point q) const {
        const int delta = climb(p, q);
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
[[nodiscard]] Result<Building> materialize(const Layout& layout);
[[nodiscard]] Result<Building> generate(Map map, uint32_t seed);
[[nodiscard]] Result<Building> generate(GenerationConfig);
struct Distribution { int mean, deviation, minimum, maximum; };
inline constexpr Distribution viewDistance{24, 4, 12, 36}, viewAngle{190, 10, 160, 210};
inline constexpr Distribution walkingSpeed{134, 26, 60, 210}, recognitionPercent{100, 12, 65, 130};
inline constexpr int maximumVision = viewDistance.maximum;
enum class SimulationMode { Realistic };
enum class Strategy { Cognitive, Frontier, Reactive };
struct IncidentSettings {
    int probability{65}; // Проценты за интервал.
    int interval{240};   // Такты.
    int intensity{2}, scale{3}; // Дым 1–3, радиус и число волн 1–5.
};
struct Config {
    SimulationMode mode{SimulationMode::Realistic};
    Strategy strategy{Strategy::Cognitive};
    IncidentSettings incidents;
    Map map{Map::Evolution};
    uint32_t seed{42};
    int people{200}, employees{35}, visitors{35}, selfish{30}, vision{viewDistance.mean}, fov{viewAngle.mean};
    int limit{6000}, alarmTick{100}, capacity{8}, speedPercent{100};
    bool hazards{true}, profileSearch{};
};
[[nodiscard]] Status validate(const Config& c);
// Выбор по ключу не расходует последовательности генерации событий и населения.
uint32_t deterministicRoll(uint32_t seed, int tick, int id);
} // namespace evac
