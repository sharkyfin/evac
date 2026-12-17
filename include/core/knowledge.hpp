#pragma once

#include "core/world.hpp"
#include <optional>

enum class Observation { Never, Current, Stale };
enum class Cue { None, Door, Sign, Stair, Exit };
enum class LevelSource { Unknown, Observed, Inferred, Prior };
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
    int towardsStreet() const;
};

struct Memory {
    static constexpr uint16_t never = UINT16_MAX; // Максимум 36 000 тактов на прогон.
    uint16_t observed{never}, visited{never}, avoidUntil{};
    uint16_t inspected : 4 = 0, smoke : 2 = 0;
    bool known : 1 = false, forbidden : 1 = false;
    Place place : 4 = Place::Unknown;
    bool exit : 1 = false, pad : 1 = false, occupied : 1 = false;
    unsigned unseenDirections() const;
    int stairDirection() const;
    bool circulation() const;
    Observation freshness(int tick) const;
};
static_assert(sizeof(Memory) <= 8);

class Knowledge {
    // На старте нужен лишь один указатель на группу. Чтение пустой области
    // не создаёт ни таблицу страниц, ни сами записи.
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
    PagedArray<uint8_t, 64> edges;
    int vertices{}, links{};
    struct Review { VertexId at{-1}; int until{}; };
    Review reviews[16]{};
    unsigned reviewCursor{};
    [[nodiscard]] Result<Memory*> edit(VertexId);
    [[nodiscard]] Result<Memory*> updateCell(VertexId, std::optional<bool> blocked, int tick);
    void mapDiscovery(int tick);
    bool recentlyReviewed(VertexId, int tick) const;

public:
    DynamicArray<VertexId> visible;
    DynamicArray<int> readSigns;
    struct UnreadSign { int id; VertexId at; };
    DynamicArray<UnreadSign> unreadSigns;
    LevelBelief level;
    int firstStair{-1}, firstExit{-1}, discoveries{}, lastProgress{};
    bool stalled(int tick, int since = 0) const;
    int64_t sightChecks{};
    int lastObservationTick{-1}, exits{};
    VertexId returnTo{-1}, lastExit{-1};
    Cue news{Cue::None};
    int revision{}, lastFact{}, sight{}, lastExitLevel{};
    bool dark{}, smokeChanged{}, crowdChanged{}, reopened{}, knowsDoor{};
    void learned(int tick);
    int localRevision(VertexId v) const;
    bool mapChanged{true}, hazardsChanged{};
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
