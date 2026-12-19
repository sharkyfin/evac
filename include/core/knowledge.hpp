#pragma once

#include "core/world.hpp"
#include <optional>

enum class Observation { Never, Current, Stale };
enum class Cue { None, Door, Sign, Stair, Exit };
enum class LevelSource { Unknown, Observed, Inferred, Prior };

// Агент может помнить, что поднялся на два этажа, даже если ни разу не видел их номеров.
// В relative считаем переходы от старта, а в level и street храним оценки номеров этажей.
struct LevelBelief {
    static constexpr int streetPrior = 1; // Гипотеза до получения сведений об улице.
    std::optional<int> level, street;
    LevelSource source{LevelSource::Unknown};
    int confidence{}, relative{};
    std::optional<int> lastRead;
    LevelSource streetSource{LevelSource::Prior};
    int streetConfidence() const;

    void read(int value, bool atStreet, LevelSource origin = LevelSource::Observed);
    void crossed(int direction);
    int towardsStreet() const; // +1 вверх, −1 вниз, 0 на уровне улицы или пока свой этаж неизвестен
};

// Запись об одной клетке в памяти одного агента. Клетку можно увидеть издали (observed),
// пройти через неё (visited) или временно исключить из маршрутов после затора (avoidUntil).
struct Memory {
    static constexpr uint16_t never = UINT16_MAX; // Максимум 36 000 тактов на прогон.
    uint16_t observed{never}, visited{never}, avoidUntil{};
    uint16_t inspected : 4 = 0, smoke : 2 = 0; // по биту на каждую осмотренную сторону и два бита на плотность дыма
    bool known : 1 = false, forbidden : 1 = false;
    Place place : 4 = Place::Unknown;
    bool exit : 1 = false, pad : 1 = false, occupied : 1 = false;
    unsigned unseenDirections() const;
    int stairDirection() const;
    bool circulation() const;
    Observation freshness(int tick) const;
};
static_assert(sizeof(Memory) <= 8);

// Личная карта складывается из плана, знакомой части пути от входа и собственных наблюдений.
// Даже зная все проходы, агент узнаёт о дыме, людях и перекрытиях только по ходу прогона.
class Knowledge {
    // Карта растёт по мере знакомства со зданием. Для группы из 32 страниц сначала
    // нужен один указатель. Чтение пустой страницы возвращает общую пустую запись.
    template <class T, int PageSize>
    class PagedArray {
        static constexpr int fanout = 32, span = PageSize * fanout;
        struct Page { T values[PageSize]{}; };
        struct Group { UniquePtr<Page> pages[fanout]; };
        DynamicArray<UniquePtr<Group>> groups;
        int pages{};

    public:
        [[nodiscard]] Status Size(int size);
        const T& read(int index) const;
        int allocatedPages() const;
        [[nodiscard]] Result<T*> edit(int index);
    };

    std::optional<Building> layout;
    bool fullPlan{};
    friend class KnownGraph;
    PagedArray<Memory, 32> nodes;
    PagedArray<uint8_t, 64> edges; // один бит на известное ребро, при полном плане таблица не нужна
    int vertices{}, links{};
    // После осмотра даём агенту время уйти с развилки, прежде чем предлагать осмотреть её снова.
    struct Review { VertexId at{-1}; int until{}; };
    Review reviews[16]{};
    unsigned reviewCursor{};
    [[nodiscard]] Result<Memory*> edit(VertexId);
    [[nodiscard]] Result<Memory*> updateCell(VertexId, std::optional<bool> blocked, int tick);
    void mapDiscovery(int tick);
    bool recentlyReviewed(VertexId, int tick) const;

public:
    DynamicArray<VertexId> visible; // только последний обзор, ранее увиденные клетки остаются в памяти
    DynamicArray<int> readSigns;
    struct UnreadSign { int id; VertexId at; }; // табличку уже заметили, к ней можно подойти поближе
    DynamicArray<UnreadSign> unreadSigns;
    LevelBelief level;
    int firstStair{-1}, firstExit{-1}, discoveries{}, lastProgress{};
    bool stalled(int tick) const;
    int64_t sightChecks{};
    int lastObservationTick{-1}, exits{};
    VertexId returnTo{-1}, lastExit{-1}; // конец знакомого пути назад и последний распознанный выход
    Cue news{Cue::None}; // из новых подсказок сохраняем самую важную, например выход важнее двери
    // Версия знаний меняется при открытии новых фактов. Время последнего открытия
    // помогает отличить полезную разведку от долгого блуждания.
    int revision{}, lastFact{}, sight{}, lastExitLevel{};
    bool dark{}, smokeChanged{}, crowdChanged{}, reopened{}, knowsDoor{};
    void learned(int tick);
    int localRevision(VertexId v) const;
    bool mapChanged{true}, hazardsChanged{};
    // Сбрасывает признаки изменений, на которые планировщик уже отреагировал. Сама карта остаётся.
    void acknowledge();

    [[nodiscard]] Status initialize(const Building&, bool fullPlan);
    [[nodiscard]] Status learn(EdgeId);
    [[nodiscard]] Status learnCell(VertexId, std::optional<bool> blocked = {}, int tick = 0);
    [[nodiscard]] Status block(VertexId, int tick);
    [[nodiscard]] Status recognizeExit(VertexId);
    [[nodiscard]] Status rememberArrival(VertexId);
    [[nodiscard]] Status observeCell(VertexId, bool blocked, int tick, uint8_t smoke, bool occupied);
    [[nodiscard]] Status recognize(VertexId, Place, int tick);
    [[nodiscard]] Status visit(VertexId, int tick);
    [[nodiscard]] Status avoid(VertexId, int until);
    [[nodiscard]] Status inspect(VertexId, uint8_t directions);
    [[nodiscard]] Status readLandmark(int id, const Landmark&);
    [[nodiscard]] Status noticeLandmark(int id, VertexId at);
    bool canApproachLandmark(VertexId, int tick) const;
    bool needsScan(VertexId, int tick) const;
    void reviewed(VertexId, int tick);
    // При полном плане recall() дополняет запись сведениями о здании. Через observed()
    // можно получить запись как есть и отличить знакомый по плану выход от увиденного.
    Memory recall(VertexId) const;
    Memory observed(VertexId v) const;
    bool familiarExit(VertexId v, bool padAllowed) const;
    bool knows(VertexId v) const;
    bool knows(EdgeId e) const;
    bool passable(VertexId v, int tick) const;
    bool knowsPlan() const;
    uint16_t observedAt(VertexId v) const;
    uint16_t visitedAt(VertexId v) const;
    int vertexCount() const;
    int allocatedPages() const;
};
