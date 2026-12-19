#pragma once
#include "libs/Graph.hpp"
#include "libs/pointers/SharedPtr.hpp"
#include <cstdint>
#include <optional>
#include <string>
#include <span>

enum class Map { Hospital, Bunker, Evolution };

// Тип клетки определяет её внешний вид и проходимость. Порядок значений важен
// для проверки препятствий и передачи геометрии в браузер.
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
    Sofa = 12, // оставляем пропуск в нумерации, чтобы не сдвинуть коды в браузере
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

// Индекс этажа в массиве начинается с нуля. На табличке у этого этажа может
// стоять другой номер, в том числе отрицательный.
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

// Для навигации важно назначение места. Одна и та же плитка пола может лежать
// внутри комнаты, в коридоре или на развилке.
enum class Place : uint8_t { Unknown, Room, Door, Corridor, Junction, Hall, Up, Down, Flight };

// Ячейка плана. Индекс в сетке есть даже у стены, а вершина графа появляется
// только там, где человек может стоять.
struct Cell {
    Tile tile{Tile::Floor};
    VertexId vertex{-1};
    PassageId passage{-1}; // Общий идентификатор маршей и двух порогов между этажами.
    bool exitBoard{}; // Одна табличка на физический проём.
    int8_t rise{}; // Высота центра пути в подступенках над плитой своего этажа.
    int landmark{-1};
    Place place{};
};
using GridGraph = UndirectedGraph<Point, int>; // координаты в вершинах, длина шага в дециметрах на рёбрах
constexpr int dx[]{1, 0, -1, 0}, dy[]{0, 1, 0, -1};
int directionTo(Point from, Point to);
constexpr int horizontalLength = 6; // Дециметры в клетке.

// Одна лестничная шахта на несколько этажей. Отсчёт глубины идёт от порогов
// вдоль марша, смещение поперёк шахты различает две параллельные части лестницы.
struct Stairwell {
    int x{}, y{}, direction{};
    int firstFloor{}, lastFloor{-1}; // Включительно, по индексам хранения.
    bool serves(int floor) const;
    static constexpr int run = 5, risers = 4 * run;
    static constexpr double floorHeight = 5.; // Три метра в координатах сетки по 0,6 м.
    Point at(int lane, int depth, int floor) const;
    // Оба пролёта и поворотная площадка лежат в сетке нижнего этажа. Передаём каждой
    // клетке её высоту в подступенках, чтобы отличить соседние в плане участки пути.
    void forEachStep(int floor, auto visit) const {
        for (int d = 1; d <= run; ++d) {
            visit(at(-1, d, floor), 2 * d - 1);
            visit(at(1, d, floor), risers - (2 * d - 1));
        }
        for (int lane = -1; lane <= 1; ++lane) visit(at(lane, run + 1, floor), risers / 2);
    }
};
constexpr bool stair(Tile t) { return t == Tile::Stair || t == Tile::Flight; }
constexpr bool solid(Tile t) {
    return t == Tile::Void || t == Tile::Helipad || (t >= Tile::LabBench && t <= Tile::Counter) ||
           (t >= Tile::Wall && t <= Tile::Plant) || (t >= Tile::Sofa && t <= Tile::Shaft);
}
constexpr bool exitTile(Tile t) { return t == Tile::Exit || t == Tile::Pad; }
enum class FloorRole { Interior, Underground, Entrance, Roof };

// Номер нужен для ориентирования, высота для геометрии, а назначение этажа
// определяет, можно ли размещать здесь людей в начале прогона.
struct Floor {
    int number{};
    double height{}; // Координаты сетки относительно поверхности.
    FloorRole role{FloorRole::Interior};
    int left{}, top{}, right{}, bottom{}; // Полуоткрытая область контура, Void задаёт маску.
    bool supportsPopulation() const;
};

// Левая и верхняя границы входят в область, правая и нижняя указывают за её пределы.
struct Rect { int left{}, top{}, right{}, bottom{}; };
enum class RoomKind {
    Ward, Treatment, Reception, Staff, Waiting, Supply, Sanitary,
    Laboratory, Command, Technical, Bunks, Checkpoint,
    Office, OpenOffice, Meeting, Lounge, Kitchen
};
struct Room { FloorId floor; Rect area; RoomKind kind; };

// Связь комнаты с коридором через конкретный проём в стене.
struct Portal { int room{}, corridor{}; Point at; };

// Один предмет мебели может занимать несколько клеток. Начальная точка и ориентация
// задают, вдоль какой стены отсчитывать его ширину.
struct Fixture {
    int room{};
    Point at;
    Tile tile{};
    int width{1}, facing{};
    bool alongY() const;
    Point cell(int offset) const;
};
enum class LandmarkKind { Exit, Floor, Roof };

// Табличка привязана к клетке и читается с указанной стороны. На ней может быть
// как номер текущего этажа, так и подсказка, на каком этаже искать выход на улицу.
struct Landmark {
    Point at;
    LandmarkKind kind;
    int facing{}, number{};
    bool street{}; // сама табличка находится на уровне улицы
    std::optional<int> streetReference{}; // на каком этаже выход на улицу, если это указано отдельно
    bool twoSided{};
};
inline constexpr RoomKind medical[]{RoomKind::Ward, RoomKind::Treatment, RoomKind::Staff, RoomKind::Waiting,
    RoomKind::Supply, RoomKind::Sanitary};
inline constexpr RoomKind shelter[]{RoomKind::Command, RoomKind::Supply, RoomKind::Technical, RoomKind::Bunks,
    RoomKind::Sanitary, RoomKind::Laboratory};
inline constexpr RoomKind commercial[]{RoomKind::Office, RoomKind::OpenOffice, RoomKind::Meeting, RoomKind::Lounge,
    RoomKind::Kitchen, RoomKind::Technical};

// Общие параметры типа здания задают типовые размеры, набор помещений и особенности
// генерации. Конкретное расположение комнат выбирается для каждой карты.
struct Archetype {
    const char *key, *name, *label, *levelLabel;
    int people, uniform;
    int width, height, floors, minWells, maxWells;
    bool bunker, roof, clinical;
    std::span<const RoomKind> rooms;
};
inline constexpr Archetype archetypes[]{
    {"hospital", "Hospital", "Больница", "Палатное отделение",
     100, 2, 100, 70, 3, 2, 4, false, false, true, medical},
    {"bunker", "Bunker", "Бункер", "Технический уровень",
     60, 4, 80, 60, 5, 1, 3, true, false, false, shelter},
    {"evolution", "Evolution", "Башня «Эволюция»", "Офисный уровень",
     200, 6, 80, 80, 9, 2, 5, false, true, false, commercial}
};

constexpr bool validMap(Map map) { return unsigned(map) < std::size(archetypes); }

// Черновик здания. Здесь ещё можно переносить двери и менять стены. Номера вершин
// и связи между этажами появятся при построении графа.
struct Layout {
    Map map{};
    int width{}, height{}, floors{};
    DynamicArray<Cell> cells{};
    DynamicArray<Stairwell> wells{};
    DynamicArray<Floor> levels{};
    DynamicArray<Room> rooms{};
    DynamicArray<Portal> portals{};
    DynamicArray<Fixture> fixtures{};
    DynamicArray<Landmark> landmarks{};
    uint32_t seed{};
    int index(Point p) const;
    bool inside(Point p) const;
};

struct GenerationConfig;

// Проверенная планировка и граф переходов хранятся вместе. Копии здания разделяют
// эти данные, поэтому личные карты агентов могут ссылаться на одни и те же вершины.
class Building {
    struct Data;
    SharedPtr<const Data> data;
    explicit Building(const SharedPtr<Data>& owner);
    static Result<Building> build(Layout, bool procedural);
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
    uint64_t topologyHash() const;
    const GridGraph& graph() const;
    int index(Point p) const;
    bool inside(Point p) const;
    const Cell& cell(Point p) const;
    const Cell& cell(VertexId v) const;
    Point point(VertexId v) const;
    double elevation(Point p) const;
    // Перепад высоты в подступенках с учётом этажа, которому принадлежит каждая клетка.
    int climb(Point p, Point q) const;
    int cost(Point p, Point q) const;
    // Для соседей по стороне на одном этаже проверяет, допустим ли прямой шаг между ними.
    bool joinsOnFloor(Point p, Point q) const;
    Tile tile(VertexId v) const;
};

// Проводит рёбра только через соседние доступные клетки и верхние пороги лестничных маршей.
// Принимает ещё не индексированную планировку, возвращает проверенную связную топологию.
[[nodiscard]] Result<Building> materialize(const Layout& layout);

// Параметры нормального распределения. Выборку за пределами диапазона повторяем.
struct Distribution { int mean, deviation, minimum, maximum; };
inline constexpr Distribution viewDistance{24, 4, 12, 36}, viewAngle{190, 10, 160, 210};
inline constexpr Distribution walkingSpeed{134, 26, 60, 210}, recognitionPercent{100, 12, 65, 130};
inline constexpr int maximumVision = viewDistance.maximum;
enum class Strategy { Cognitive, Reactive };
struct IncidentSettings {
    int probability{85}; // Проценты за интервал.
    int interval{120};   // Такты.
    int intensity{2}, scale{4}; // Дым 1–3, радиус и число волн 1–5.
};

// Правила для группы людей. Участник либо знаком со всем планом, либо помнит
// часть пути от места старта в сторону входа.
struct Profile {
    std::string key, name;
    int share; // вероятность выбора в процентах, точная численность группы может меняться
    bool knowsPlan;
    int minSteps, maxSteps, pace; // диапазон знакомых шагов и поправка к личной скорости в процентах
    bool uniform;
};
using Profiles = DynamicArray<Profile>;
[[nodiscard]] Status validate(const Profiles&);
SharedPtr<Profiles> standardMix(int employees = 35, int visitors = 35);

// Условия прогона. По начальному числу можно воспроизвести расстановку людей
// и происшествия, а затем сравнить стратегии на одинаковых исходных данных.
struct Config {
    static constexpr Map defaultMap = Map::Evolution;
    static constexpr Strategy defaultStrategy = Strategy::Cognitive;
    SharedPtr<const Profiles> profiles = standardMix();
    Strategy strategy{defaultStrategy};
    IncidentSettings incidents;
    Map map{defaultMap};
    uint32_t seed{42};
    int people{archetypes[int(defaultMap)].people}, selfish{30}, vision{viewDistance.mean}, fov{viewAngle.mean};
    // Лимит времени и момент тревоги заданы в тактах, вместимость вертолёта в людях за рейс.
    int limit{6000}, alarmTick{100}, capacity{8}, speedPercent{100};
    bool hazards{true}, profileSearch{};
};
[[nodiscard]] Status validate(const Config& c);

// Выбор по ключу не расходует последовательности генерации событий и населения.
uint32_t deterministicRoll(uint32_t seed, int tick, int id);
