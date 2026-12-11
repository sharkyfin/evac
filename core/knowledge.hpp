#pragma once

#include "world.hpp"
#include <optional>

namespace evac {
enum class Observation { Never, Current, Stale };
enum class Cue { None, Door, Sign, Stair, Exit };
enum class LevelSource { Unknown, Observed, Inferred, Prior };
struct LevelBelief {
    std::optional<int> level, street;
    LevelSource source{LevelSource::Unknown};
    int confidence{}, relative{};
    std::optional<int> lastRead;
    LevelSource streetSource{LevelSource::Prior};
    int streetConfidence() const { return street ? 100 : 20; }

    void read(int value, bool atStreet, LevelSource origin = LevelSource::Observed) {
        level = value;
        if (origin == LevelSource::Observed) lastRead = value;
        if (atStreet) streetSource = origin;
        if (atStreet) street = value;
        source = origin;
        confidence = 100;
    }
    void crossed(int direction) {
        if (!direction) return;
        relative += direction;
        if (!level) return;
        *level += direction;
        source = LevelSource::Inferred;
        if (confidence > 40) confidence -= 10;
    }
    int towardsStreet() const {
        if (!level) return 0;
        // Первым этажом считаем улицу лишь как гипотезу, пока не прочитано иное.
        const int estimate = street.value_or(1);
        return (estimate > *level) - (estimate < *level);
    }
};

struct Memory {
    static constexpr uint16_t never = UINT16_MAX; // Максимум 36 000 тактов на прогон.
    uint16_t observed{never}, visited{never}, avoidUntil{};
    uint16_t inspected : 4 = 0, smoke : 2 = 0;
    bool known : 1 = false, forbidden : 1 = false;
    Place place : 4 = Place::Unknown;
    bool exit : 1 = false, pad : 1 = false, occupied : 1 = false;
    unsigned unseenDirections() const { return 15u ^ inspected; }
    int stairDirection() const { return place == Place::Up ? 1 : place == Place::Down ? -1 : 0; }
    bool circulation() const {
        return place == Place::Corridor || place == Place::Junction || place == Place::Hall;
    }
    Observation freshness(int tick) const {
        if (observed == never) return Observation::Never;
        return tick - observed < 300 ? Observation::Current : Observation::Stale;
    }
};
static_assert(sizeof(Memory) <= 8);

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
    [[nodiscard]] Status Size(int size) {
        return groups.Resize(size / span + (size % span != 0));
    }
    const T& read(int index) const {
        static constexpr T empty{};
        const auto& group = groups[index / span];
        if (!group) return empty;
        const auto& page = group->pages[index / PageSize % fanout];
        return page ? page->values[index % PageSize] : empty;
    }
    int allocatedPages() const { return pages; }
    [[nodiscard]] Result<T*> edit(int index) {
        auto& group = groups[index / span];
        if (!group) {
            auto table = MakeUnique<Group>();
            if (!table) return std::unexpected(table.error());
            group = Move(*table);
        }
        auto& page = group->pages[index / PageSize % fanout];
        if (!page) {
            auto values = MakeUnique<Page>();
            if (!values) return std::unexpected(values.error());
            page = Move(*values);
            ++pages;
        }
        return &page->values[index % PageSize];
    }
};

class Knowledge {
    std::optional<Building> layout;
    bool staff{};
    friend class KnownGraph;
    PagedArray<Memory, 32> nodes;
    PagedArray<uint8_t, 64> edges;
    int vertices{}, links{};
    struct Review { VertexId at{-1}; int until{}; };
    Review reviews[16]{};
    unsigned reviewCursor{};
    [[nodiscard]] Result<Memory*> edit(VertexId);

public:
    DynamicArray<VertexId> visible;
    DynamicArray<int> readSigns;
    struct UnreadSign { int id; VertexId at; };
    DynamicArray<UnreadSign> unreadSigns;
    LevelBelief level;
    int firstStair{-1}, firstExit{-1}, discoveries{}, lastProgress{};
    bool stalled(int tick, int since = 0) const {
        return tick - lastProgress >= 180 && tick - since >= 180;
    }
    int64_t sightChecks{};
    int lastObservationTick{-1}, exits{};
    VertexId returnTo{-1}, lastExit{-1};
    Cue news{Cue::None};
    int revision{}, lastFact{}, sight{}, lastExitLevel{};
    bool dark{}, smokeChanged{}, crowdChanged{}, reopened{}, knowsDoor{};
    void learned(int tick) { ++revision; lastFact = tick; }
    int localRevision(VertexId v) const {
        const auto m = recall(v);
        return (m.stairDirection() ? 0 : m.inspected) | (int(m.place) << 4) | (m.smoke << 8) | (m.forbidden << 10) | (m.exit << 11);
    }
    bool mapChanged{true}, hazardsChanged{};
    void acknowledge() {
        news = Cue::None;
        mapChanged = hazardsChanged = smokeChanged = crowdChanged = reopened = false;
    }

    [[nodiscard]] Status initialize(const Building&, bool staff);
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
    Memory observed(VertexId v) const { return v.Fits(vertices) ? nodes.read(v.Index()) : Memory{}; }
    bool familiarExit(VertexId v, bool padAllowed) const {
        if (!staff || !v.Fits(vertices)) return false;
        const auto tile = layout->tile(v);
        return tile == Tile::Exit || (padAllowed && tile == Tile::Pad);
    }
    bool knows(VertexId v) const { return v.Fits(vertices) && (staff || nodes.read(v.Index()).known); }
    bool knows(EdgeId e) const;
    bool passable(VertexId v, int tick) const;
    bool knowsPlan() const { return staff; }
    uint16_t observedAt(VertexId v) const { return v.Fits(vertices) ? nodes.read(v.Index()).observed : Memory::never; }
    uint16_t visitedAt(VertexId v) const { return v.Fits(vertices) ? nodes.read(v.Index()).visited : Memory::never; }
    int vertexCount() const { return vertices; }
    int allocatedPages() const { return nodes.allocatedPages() + edges.allocatedPages(); }
};
} // namespace evac
