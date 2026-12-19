#include "core/knowledge.hpp"
#include <algorithm>

Status Knowledge::initialize(const Building& b, bool fullPlan) {
    Knowledge fresh;
    fresh.layout = b;
    fresh.fullPlan = fullPlan;
    fresh.vertices = b.graph().VertexCount();
    fresh.links = b.graph().EdgeCount();
    if (auto s = fresh.nodes.Size(fresh.vertices); !s) return s;
    if (fullPlan) {
        fresh.exits = b.exitCount();
    } else if (auto s = fresh.edges.Size(fresh.links / 8 + (fresh.links % 8 != 0)); !s) {
        return s;
    }
    *this = Move(fresh);
    return {};
}
bool Knowledge::knows(EdgeId e) const {
    return e.Fits(links) && (fullPlan || (edges.read(e.Index() / 8) & (1u << (e.Index() % 8))));
}
bool Knowledge::passable(VertexId v, int tick) const {
    if (!v.Fits(vertices)) return false;
    const auto& memory = nodes.read(v.Index());
    // Через 30 секунд сведения о перекрытии устаревают. Поиск снова может предложить
    // этот проход, а перед шагом система движения проверит его фактическое состояние.
    return (fullPlan || memory.known) && memory.avoidUntil <= tick &&
           !(memory.forbidden && memory.freshness(tick) == Observation::Current);
}
Status Knowledge::learn(EdgeId e) {
    if (knows(e)) return {};
    if (!e.Fits(links)) return Fail(ErrorCode::OutOfRange, "Неизвестное ребро.");
    // Знакомство с одной стороной двери ещё не раскрывает комнату за ней.
    const auto ends = layout->graph().Endpoints(e);
    if (!ends || !knows((**ends).from) || !knows((**ends).to))
        return Fail(ErrorCode::NotFound, "Концы ребра ещё неизвестны.");
    auto slot = edges.edit(e.Index() / 8);
    if (!slot) return std::unexpected(slot.error());
    **slot |= 1u << (e.Index() % 8);
    mapDiscovery(lastObservationTick);
    return {};
}
Memory Knowledge::recall(VertexId v) const {
    if (!v.Fits(vertices)) return {};
    auto memory = nodes.read(v.Index());
    if (fullPlan) {
        const auto& cell = layout->cell(v);
        memory.known = true;
        memory.place = cell.place;
        memory.exit = exitTile(cell.tile);
        memory.pad = cell.tile == Tile::Pad;
        memory.inspected = 15;
    }
    return memory;
}
Result<Memory*> Knowledge::edit(VertexId v) {
    if (!v.Fits(vertices)) return Fail(ErrorCode::OutOfRange, "Неизвестная вершина.");
    return nodes.edit(v.Index());
}
Result<Memory*> Knowledge::updateCell(VertexId v, std::optional<bool> blocked, int tick) {
    if (tick < 0 || tick >= Memory::never) return Fail(ErrorCode::OutOfRange, "Недопустимый такт наблюдения.");
    auto entry = edit(v);
    if (!entry) return entry;
    auto& memory = **entry;
    if (!fullPlan && !memory.known) {
        memory.known = true;
        ++discoveries;
        mapDiscovery(tick);
    }
    // Пустое значение означает, что известна лишь сама клетка. Явное false подтверждает
    // свободный проход и обновляет время наблюдения наравне с обнаруженной преградой.
    if (blocked) {
        const bool changed = (memory.forbidden && memory.freshness(tick) == Observation::Current) != *blocked;
        hazardsChanged |= changed;
        reopened |= changed && !*blocked;
        mapChanged |= changed;
        memory.forbidden = *blocked;
        memory.observed = tick;
    }
    return entry;
}
Status Knowledge::learnCell(VertexId v, std::optional<bool> blocked, int tick) {
    auto updated = updateCell(v, blocked, tick);
    if (!updated) return std::unexpected(updated.error());
    return {};
}
Status Knowledge::block(VertexId v, int tick) {
    return learnCell(v, true, tick);
}
Status Knowledge::recognizeExit(VertexId vertex) {
    if (!knows(vertex)) return Fail(ErrorCode::NotFound, "Выход ещё не наблюдался.");
    const Tile tile = layout->tile(vertex);
    if (!exitTile(tile))
        return Fail(ErrorCode::InvalidArgument, "В этой клетке нет выхода.");
    if (fullPlan || nodes.read(vertex.Index()).exit) return {};
    auto entry = edit(vertex);
    if (!entry) return std::unexpected(entry.error());
    (**entry).exit = true;
    (**entry).pad = tile == Tile::Pad;
    ++exits;
    mapDiscovery(lastObservationTick);
    lastExit = vertex;
    lastExitLevel = level.relative;
    news = Cue::Exit;
    return {};
}
Status Knowledge::rememberArrival(VertexId vertex) {
    auto entry = updateCell(vertex, {}, 0);
    if (!entry) return std::unexpected(entry.error());
    (**entry).place = layout->cell(vertex).place;
    returnTo = vertex;
    return {};
}
Status Knowledge::observeCell(VertexId vertex, bool blocked, int tick, uint8_t smoke, bool occupied) {
    auto entry = updateCell(vertex, blocked, tick);
    if (!entry) return std::unexpected(entry.error());
    auto& m = **entry;
    smokeChanged |= m.smoke != smoke;
    crowdChanged |= m.occupied != occupied;
    m.smoke = smoke;
    m.occupied = occupied;
    return {};
}
Status Knowledge::visit(VertexId v, int tick) {
    if (tick < 0 || tick >= Memory::never) return Fail(ErrorCode::OutOfRange, "Недопустимый такт посещения.");
    auto entry = edit(v);
    if (!entry) return std::unexpected(entry.error());
    (**entry).visited = tick;
    if (v == returnTo) returnTo = VertexId(-1);
    return {};
}
Status Knowledge::avoid(VertexId v, int until) {
    if (until < 0 || until >= Memory::never) return Fail(ErrorCode::OutOfRange, "Недопустимый срок обхода.");
    auto entry = edit(v);
    if (!entry) return std::unexpected(entry.error());
    (**entry).avoidUntil = until;
    return {};
}
Status Knowledge::inspect(VertexId v, uint8_t directions) {
    if (directions > 15 || !knows(v)) return Fail(ErrorCode::InvalidArgument, "Недопустимый осмотр.");
    if ((nodes.read(v.Index()).inspected & directions) == directions) return {};
    auto entry = edit(v);
    if (!entry) return std::unexpected(entry.error());
    (**entry).inspected |= directions;
    return {};
}
Status Knowledge::readLandmark(int id, const Landmark& sign) {
    // Повторно прочитанная табличка тоже уточняет этаж. Проверяем дубликат уже после
    // поправки, чтобы не засчитать знакомую надпись как новое открытие.
    const auto previous = level.towardsStreet();
    level.read(sign.number, sign.street);
    if (sign.streetReference) {
        level.street = sign.streetReference;
        level.streetSource = LevelSource::Observed;
    }
    if (previous != level.towardsStreet()) news = std::max(news, Cue::Stair);
    for (int i = 0; i < readSigns.GetSize(); ++i)
        if (readSigns[i] == id) return {};
    if (auto added = readSigns.Append(id); !added) return added;
    for (int i = 0; i < unreadSigns.GetSize(); ++i)
        if (unreadSigns[i].id == id) {
            unreadSigns[i] = unreadSigns[unreadSigns.GetSize() - 1];
            if (auto removed = unreadSigns.PopBack(); !removed) return removed;
            break;
        }
    learned(lastObservationTick);
    lastProgress = lastObservationTick;
    return {};
}
Status Knowledge::noticeLandmark(int id, VertexId at) {
    for (int i = 0; i < readSigns.GetSize(); ++i)
        if (readSigns[i] == id) return {};
    for (int i = 0; i < unreadSigns.GetSize(); ++i)
        if (unreadSigns[i].id == id) return {};
    if (auto added = unreadSigns.Append({id, at}); !added) return added;
    mapDiscovery(lastObservationTick);
    news = std::max(news, Cue::Sign);
    return {};
}
bool Knowledge::recentlyReviewed(VertexId at, int tick) const {
    for (auto review : reviews)
        if (review.at == at && review.until > tick) return true;
    return false;
}
bool Knowledge::canApproachLandmark(VertexId at, int tick) const {
    if (unreadSigns.IsEmpty() || recentlyReviewed(at, tick)) return false;
    for (int i = 0; i < unreadSigns.GetSize(); ++i)
        if (unreadSigns[i].at == at) return true;
    return false;
}
Status Knowledge::recognize(VertexId v, Place place, int tick) {
    if (!knows(v)) return Fail(ErrorCode::NotFound, "Объект вне наблюдения.");
    if (fullPlan || nodes.read(v.Index()).place == place) return {};
    auto entry = edit(v);
    if (!entry) return std::unexpected(entry.error());
    (**entry).place = place;
    learned(tick);
    if (place == Place::Door) {
        knowsDoor = true;
        news = std::max(news, Cue::Door);
    }
    if ((**entry).stairDirection()) {
        lastProgress = tick;
        news = std::max(news, Cue::Stair);
    }
    return {};
}
bool Knowledge::needsScan(VertexId v, int tick) const {
    const auto memory = recall(v);
    return memory.known && memory.unseenDirections() && memory.place != Place::Flight && !recentlyReviewed(v, tick);
}
void Knowledge::reviewed(VertexId v, int tick) {
    reviews[reviewCursor++ % 16] = {v, tick + 300};
}

int LevelBelief::streetConfidence() const { return street ? 100 : 20; }

void LevelBelief::read(int value, bool atStreet, LevelSource origin) {
    level = value;
    if (origin == LevelSource::Observed) lastRead = value;
    if (atStreet) streetSource = origin;
    if (atStreet) street = value;
    source = origin;
    confidence = 100;
}

void LevelBelief::crossed(int direction) {
    if (!direction) return;
    relative += direction;
    if (!level) return;
    *level += direction;
    source = LevelSource::Inferred;
    if (confidence > 40) confidence -= 10;
}

int LevelBelief::towardsStreet() const {
    if (!level) return 0;
    const int estimate = street.value_or(streetPrior);
    return (estimate > *level) - (estimate < *level);
}

unsigned Memory::unseenDirections() const { return 15u ^ inspected; }

int Memory::stairDirection() const { return place == Place::Up ? 1 : place == Place::Down ? -1 : 0; }

bool Memory::circulation() const {
    return place == Place::Corridor || place == Place::Junction || place == Place::Hall;
}

Observation Memory::freshness(int tick) const {
    if (observed == never) return Observation::Never;
    return tick - observed < 300 ? Observation::Current : Observation::Stale;
}

bool Knowledge::stalled(int tick) const {
    return tick - std::max(0, lastProgress) >= 180;
}

void Knowledge::learned(int tick) { ++revision; lastFact = tick; }

void Knowledge::mapDiscovery(int tick) {
    learned(std::max(0, tick));
    mapChanged = true;
    if (tick >= 0) lastProgress = tick;
}

// Здесь важны только изменения в самой точке. Новая комната в другом крыле
// не даёт повода снова обходить уже проверенные тупики.
int Knowledge::localRevision(VertexId v) const {
    const auto m = recall(v);
    return (m.stairDirection() ? 0 : m.inspected) | (int(m.place) << 4) | (m.smoke << 8) | (m.forbidden << 10) | (m.exit << 11);
}

void Knowledge::acknowledge() {
    news = Cue::None;
    mapChanged = hazardsChanged = smokeChanged = crowdChanged = reopened = false;
}

Memory Knowledge::observed(VertexId v) const { return v.Fits(vertices) ? nodes.read(v.Index()) : Memory{}; }

bool Knowledge::familiarExit(VertexId v, bool padAllowed) const {
    if (!fullPlan || !v.Fits(vertices)) return false;
    const auto tile = layout->tile(v);
    return tile == Tile::Exit || (padAllowed && tile == Tile::Pad);
}

bool Knowledge::knows(VertexId v) const { return v.Fits(vertices) && (fullPlan || nodes.read(v.Index()).known); }

bool Knowledge::knowsPlan() const { return fullPlan; }

uint16_t Knowledge::observedAt(VertexId v) const { return v.Fits(vertices) ? nodes.read(v.Index()).observed : Memory::never; }

uint16_t Knowledge::visitedAt(VertexId v) const { return v.Fits(vertices) ? nodes.read(v.Index()).visited : Memory::never; }

int Knowledge::vertexCount() const { return vertices; }

int Knowledge::allocatedPages() const { return nodes.allocatedPages() + edges.allocatedPages(); }

template <class T, int PageSize>
Status Knowledge::PagedArray<T, PageSize>::Size(int size) {
    return groups.Resize(size / span + (size % span != 0));
}

template <class T, int PageSize>
const T& Knowledge::PagedArray<T, PageSize>::read(int index) const {
    static constexpr T empty{};
    const auto& group = groups[index / span];
    if (!group) return empty;
    const auto& page = group->pages[index / PageSize % fanout];
    return page ? page->values[index % PageSize] : empty;
}

template <class T, int PageSize>
int Knowledge::PagedArray<T, PageSize>::allocatedPages() const { return pages; }

template <class T, int PageSize>
Result<T*> Knowledge::PagedArray<T, PageSize>::edit(int index) {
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

template class Knowledge::PagedArray<Memory, 32>;
template class Knowledge::PagedArray<uint8_t, 64>;
