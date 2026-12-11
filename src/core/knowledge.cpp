#include "core/knowledge.hpp"
#include <algorithm>

static Place familiarPlace(const Building& building, VertexId v) {
    const auto at = building.point(v);
    const auto& cell = building.cell(at);
    if (cell.tile == Tile::Door) return Place::Door;
    if (cell.tile == Tile::Flight) return Place::Flight;
    if (cell.tile == Tile::Stair)
        return at.floor == building.lowerFloor(cell.passage) ? Place::Up : Place::Down;
    return cell.place;
}
Status Knowledge::initialize(const Building& b, bool employee) {
    Knowledge fresh;
    fresh.layout = b;
    fresh.staff = employee;
    fresh.vertices = b.graph().VertexCount();
    fresh.links = b.graph().EdgeCount();
    if (auto s = fresh.nodes.Size(fresh.vertices); !s) return s;
    if (employee) {
        fresh.exits = b.exitCount();
    } else if (auto s = fresh.edges.Size(fresh.links / 8 + (fresh.links % 8 != 0)); !s) {
        return s;
    }
    *this = Move(fresh);
    return {};
}
bool Knowledge::knows(EdgeId e) const {
    return e.Fits(links) && (staff || (edges.read(e.Index() / 8) & (1u << (e.Index() % 8))));
}
bool Knowledge::passable(VertexId v, int tick) const {
    if (!v.Fits(vertices)) return false;
    const auto& memory = nodes.read(v.Index());
    return (staff || memory.known) && memory.avoidUntil <= tick &&
           !(memory.forbidden && memory.freshness(tick) == Observation::Current);
}
Status Knowledge::learn(EdgeId e) {
    if (!e.Fits(links)) return Fail(ErrorCode::OutOfRange, "Неизвестное ребро.");
    if (knows(e)) return {};
    const auto ends = layout->graph().Endpoints(e);
    if (!ends || !knows((**ends).from) || !knows((**ends).to))
        return Fail(ErrorCode::NotFound, "Концы ребра ещё неизвестны.");
    auto slot = edges.edit(e.Index() / 8);
    if (!slot) return std::unexpected(slot.error());
    learned(std::max(0, lastObservationTick));
    **slot |= 1u << (e.Index() % 8);
    mapChanged = true;
    if (lastObservationTick >= 0) lastProgress = lastObservationTick;
    return {};
}
Memory Knowledge::recall(VertexId v) const {
    if (!v.Fits(vertices)) return {};
    auto memory = nodes.read(v.Index());
    if (staff) {
        const auto& cell = layout->cell(layout->point(v));
        memory.known = true;
        memory.place = familiarPlace(*layout, v);
        memory.exit = cell.tile == Tile::Exit || cell.tile == Tile::Pad;
        memory.pad = cell.tile == Tile::Pad;
        memory.inspected = 15;
    }
    return memory;
}
Result<Memory*> Knowledge::edit(VertexId v) {
    if (!v.Fits(vertices)) return Fail(ErrorCode::OutOfRange, "Неизвестная вершина.");
    return nodes.edit(v.Index());
}
Status Knowledge::learnCell(VertexId v, std::optional<bool> blocked, int tick) {
    if (tick < 0 || tick >= Memory::never) return Fail(ErrorCode::OutOfRange, "Недопустимый такт наблюдения.");
    auto entry = edit(v);
    if (!entry) return std::unexpected(entry.error());
    auto& memory = **entry;
    if (!staff && !memory.known) {
        memory.known = true;
        ++discoveries;
        learned(tick);
        lastProgress = tick;
        mapChanged = true;
    }
    if (blocked) {
        const bool changed = (memory.forbidden && memory.freshness(tick) == Observation::Current) != *blocked;
        hazardsChanged |= changed;
        reopened |= changed && !*blocked;
        mapChanged |= changed;
        memory.forbidden = *blocked;
        memory.observed = tick;
    }
    return {};
}
Status Knowledge::block(VertexId v, int tick) {
    return learnCell(v, true, tick);
}
Status Knowledge::recognizeExit(VertexId vertex) {
    if (!knows(vertex)) return Fail(ErrorCode::NotFound, "Выход ещё не наблюдался.");
    const Tile tile = layout->tile(vertex);
    if (tile != Tile::Exit && tile != Tile::Pad)
        return Fail(ErrorCode::InvalidArgument, "В этой клетке нет выхода.");
    if (staff || nodes.read(vertex.Index()).exit) return {};
    auto entry = edit(vertex);
    if (!entry) return std::unexpected(entry.error());
    (**entry).exit = true;
    (**entry).pad = tile == Tile::Pad;
    ++exits;
    learned(std::max(0, lastObservationTick));
    lastExit = vertex;
    lastExitLevel = level.relative;
    news = Cue::Exit;
    mapChanged = true;
    if (lastObservationTick >= 0) lastProgress = lastObservationTick;
    return {};
}
Status Knowledge::rememberArrival(VertexId vertex) {
    if (auto noted = learnCell(vertex); !noted) return noted;
    auto entry = edit(vertex);
    if (!entry) return std::unexpected(entry.error());
    (**entry).place = familiarPlace(*layout, vertex);
    returnTo = vertex;
    return {};
}
Status Knowledge::observeCell(VertexId vertex, bool blocked, int tick, uint8_t smoke, bool occupied) {
    if (auto learned = learnCell(vertex, blocked, tick); !learned) return learned;
    auto entry = edit(vertex);
    if (!entry) return std::unexpected(entry.error());
    smokeChanged |= (**entry).smoke != smoke;
    crowdChanged |= (**entry).occupied != occupied;

    (**entry).smoke = smoke;
    (**entry).occupied = occupied;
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
    auto apply = [&] {
        const auto previous = level.towardsStreet();
        level.read(sign.number, sign.street);
        if (sign.streetReference) {
            level.street = sign.streetReference;
            level.streetSource = LevelSource::Observed;
        }
        if (previous != level.towardsStreet()) news = std::max(news, Cue::Stair);
    };
    for (int i = 0; i < readSigns.GetSize(); ++i)
        if (readSigns[i] == id) {
            apply();
            return {};
        }
    if (auto added = readSigns.Append(id); !added) return added;
    for (int i = 0; i < unreadSigns.GetSize(); ++i)
        if (unreadSigns[i].id == id) {
            unreadSigns[i] = unreadSigns[unreadSigns.GetSize() - 1];
            if (auto removed = unreadSigns.PopBack(); !removed) return removed;
            break;
        }
    apply();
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
    learned(lastObservationTick);
    news = std::max(news, Cue::Sign);
    lastProgress = lastObservationTick;
    mapChanged = true;
    return {};
}
bool Knowledge::canApproachLandmark(VertexId at, int tick) const {
    if (unreadSigns.IsEmpty()) return false;
    for (auto review : reviews)
        if (review.at == at && review.until > tick) return false;
    for (int i = 0; i < unreadSigns.GetSize(); ++i)
        if (unreadSigns[i].at == at) return true;
    return false;
}
Status Knowledge::recognize(VertexId v, Place place, int tick) {
    if (!knows(v)) return Fail(ErrorCode::NotFound, "Объект вне наблюдения.");
    if (staff || nodes.read(v.Index()).place == place) return {};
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
    if (!memory.known || memory.inspected == 15 || memory.place == Place::Flight) return false;
    for (auto review : reviews)
        if (review.at == v && review.until > tick) return false;
    return true;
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
    // Первым этажом считаем улицу лишь как гипотезу, пока не прочитано иное.
    const int estimate = street.value_or(1);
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

bool Knowledge::stalled(int tick, int since) const {
    return tick - lastProgress >= 180 && tick - since >= 180;
}

void Knowledge::learned(int tick) { ++revision; lastFact = tick; }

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
    if (!staff || !v.Fits(vertices)) return false;
    const auto tile = layout->tile(v);
    return tile == Tile::Exit || (padAllowed && tile == Tile::Pad);
}

bool Knowledge::knows(VertexId v) const { return v.Fits(vertices) && (staff || nodes.read(v.Index()).known); }

bool Knowledge::knowsPlan() const { return staff; }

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
