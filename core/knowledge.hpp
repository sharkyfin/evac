#pragma once

#include "world.hpp"
#include <optional>

namespace evac {
enum class Observation { Never, Current, Stale };

struct Memory {
    static constexpr uint16_t never = UINT16_MAX; // Максимум 36 000 тактов на прогон.
    uint16_t observed{never}, visited{never}, avoidUntil{};
    uint16_t inspected : 4 = 0, smoke : 2 = 0;
    bool known : 1 = false, forbidden : 1 = false, exit : 1 = false, flight : 1 = false, pad : 1 = false;
    bool landing : 1 = false, crowded : 1 = false, arrival : 1 = false;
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
    [[nodiscard]] Result<Memory*> edit(VertexId);

public:
    DynamicArray<VertexId> visible;
    int lastObservationTick{-1}, exits{};
    int crowd[4]{};
    bool mapChanged{true}, hazardsChanged{};

    [[nodiscard]] Status initialize(const Building&, bool staff);
    [[nodiscard]] Status learn(EdgeId);
    [[nodiscard]] Status learnCell(VertexId, std::optional<bool> blocked = {}, int tick = 0);
    [[nodiscard]] Status block(VertexId, int tick);
    [[nodiscard]] Status recognizeExit(VertexId);
    [[nodiscard]] Status rememberArrival(VertexId);
    [[nodiscard]] Status observeCell(VertexId, bool blocked, int tick, uint8_t smoke, bool crowded);
    [[nodiscard]] Status visit(VertexId, int tick);
    [[nodiscard]] Status avoid(VertexId, int until);
    [[nodiscard]] Status inspect(VertexId, uint8_t directions);
    Memory recall(VertexId) const;
    bool knows(VertexId v) const { return v.Fits(vertices) && (staff || nodes.read(v.Index()).known); }
    bool knows(EdgeId e) const;
    bool passable(VertexId v, int tick) const;
    bool knowsPlan() const { return staff; }
    uint16_t observedAt(VertexId v) const { return v.Fits(vertices) ? nodes.read(v.Index()).observed : Memory::never; }
    uint16_t visitedAt(VertexId v) const { return v.Fits(vertices) ? nodes.read(v.Index()).visited : Memory::never; }
    int vertexCount() const { return vertices; }
};
} // namespace evac
