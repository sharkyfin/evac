#pragma once
#include "graphs/Graph.hpp"
#include <cstdint>
#include <optional>

#include <SharedPtr.hpp>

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
    constexpr Point(int x, int y, FloorId f);
    constexpr Point(int x, int y, int f);
    constexpr int level() const;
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
int directionTo(Point from, Point to);
constexpr int horizontalLength = 6; // Дециметры в клетке.
struct Stairwell {
    int x{}, y{}, direction{};
    int firstFloor{}, lastFloor{-1}; // Включительно, по индексам хранения.
    bool serves(int floor) const;
    static constexpr int run = 5, risers = 4 * run;
    static constexpr double floorHeight = 5.; // Три метра в координатах сетки по 0,6 м.
    Point at(int lane, int depth, int floor) const;
};
constexpr bool stair(Tile t);
constexpr bool solid(Tile t);
enum class FloorRole { Interior, Underground, Entrance, Roof };
struct Floor {
    int number{};
    double height{}; // Координаты сетки относительно поверхности.
    FloorRole role{FloorRole::Interior};
    int left{}, top{}, right{}, bottom{}; // Полуоткрытая область контура, Void задаёт маску.
    bool supportsPopulation() const;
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
    bool alongY() const;
    Point cell(int offset) const;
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
    int index(Point p) const;
    bool inside(Point p) const;
};

// Копирование дескриптора продлевает жизнь общей топологии.
class Building {
    struct Data;
    SharedPtr<const Data> data;
    explicit Building(const SharedPtr<Data>& owner);
    static Result<SharedPtr<Data>> allocate(Layout);
    static Result<Building> build(Layout);
    friend Result<Building> materialize(const Layout&);
    friend Result<Building> generate(GenerationConfig);

public:
    Building(const Building&) noexcept;
    Building& operator=(const Building&) noexcept;
    ~Building();
    int passageCount() const;
    FloorId lowerFloor(PassageId id) const;
    int exitCount() const;
    bool hasLandingPad() const;
    Map map() const;
    int width() const;
    int height() const;
    int floors() const;
    const Floor& floor(FloorId id) const;
    const DynamicArray<Cell>& cells() const;
    const DynamicArray<Stairwell>& wells() const;
    const DynamicArray<Room>& rooms() const;
    const DynamicArray<Portal>& portals() const;
    const DynamicArray<Fixture>& fixtures() const;
    const DynamicArray<Landmark>& landmarks() const;
    const Landmark* landmark(Point p) const;
    uint32_t generationSeed() const;
    int generation() const;
    uint64_t topologyHash() const;
    const GridGraph& graph() const;
    int index(Point p) const;
    bool inside(Point p) const;
    const Cell& cell(Point p) const;
    Point point(VertexId v) const;
    double elevation(Point p) const;
    int climb(Point p, Point q) const;
    int cost(Point p, Point q) const;
    bool joinsOnFloor(Point p, Point q) const;
    Tile tile(VertexId v) const;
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

#include "core/world_geometry.cpp"
