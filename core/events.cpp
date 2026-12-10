#include "events.hpp"

namespace evac {
namespace {
constexpr int fireInterval = 40, fireWaves = 3;
}

Status validateTarget(EventType type, Tile tile) {
    if (type < EventType::Block || type > EventType::Smoke || solid(tile))
        return Fail(ErrorCode::InvalidArgument, "У события нет такой цели.");
    if ((type == EventType::CloseExit || type == EventType::OpenExit) && tile != Tile::Exit && tile != Tile::Pad)
        return Fail(ErrorCode::InvalidArgument, "Выберите клетку выхода.");
    if ((type == EventType::Block || type == EventType::Unblock) && tile != Tile::Door)
        return Fail(ErrorCode::InvalidArgument, "Выберите дверной проём.");
    return {};
}
namespace {
Status validateEvent(const Building& building, int clock, Event e) {
    if (clock < 0 || e.tick < clock || e.tick > 100000 || e.type < EventType::Alarm || e.type > EventType::Departure)
        return Fail(ErrorCode::InvalidArgument, "Недопустимый момент или тип события.");
    if (e.type == EventType::Spread && (e.waves < 1 || e.waves > fireWaves))
        return Fail(ErrorCode::InvalidArgument, "Недопустимое число волн пожара.");
    if (e.type >= EventType::Block && e.type <= EventType::Smoke) {
        if (!e.target.Fits(building.graph().VertexCount()))
            return Fail(ErrorCode::OutOfRange, "Неизвестная вершина события.");
        if (auto s = validateTarget(e.type, building.tile(e.target)); !s) return s;
    }
    return {};
}
} // namespace

Status EventSchedule::prepare(const Building& building, int clock, Event e) {
    if (auto s = validateEvent(building, clock, e); !s) return s;
    return events.ReserveForAppend();
}
Status EventSchedule::add(const Building& building, int clock, Event e) {
    if (auto s = prepare(building, clock, e); !s)
        return s;
    int i = events.GetSize();
    while (i > cursor && events[i - 1].tick > e.tick)
        --i;
    return events.InsertAt(i, e);
}

Result<EventSchedule> EventSchedule::fork() const {
    auto copy = events.Clone();
    if (!copy) return std::unexpected(copy.error());
    EventSchedule fresh;
    fresh.events = Move(*copy);
    return fresh;
}

std::optional<Event> EventSchedule::takeDue(int clock) {
    if (cursor >= events.GetSize() || events[cursor].tick != clock) return std::nullopt;
    // Копия переживёт возможное перераспределение массива при обработке события.
    return events[cursor++];
}

Status applyHazard(const Building& building, WorldState& world, EventSchedule& schedule, Event e) {
    if (e.type < EventType::Block || e.type > EventType::Smoke ||
        world.cells.GetSize() != building.graph().VertexCount())
        return Fail(ErrorCode::InvalidArgument, "Событие неприменимо к состоянию здания.");
    if (auto s = validateEvent(building, 0, e); !s) return s;
    if (auto s = world.touch(e.target); !s) return s;
    auto& cell = world.cells[e.target.Index()];
    switch (e.type) {
    case EventType::Block:
    case EventType::CloseExit:
        cell.closed = true;
        break;
    case EventType::Unblock:
    case EventType::OpenExit:
        cell.closed = false;
        break;
    case EventType::Smoke:
        cell.smoke = true;
        break;
    case EventType::Ignite:
        if (cell.fire) break;
        cell.fire = cell.smoke = true;
        return schedule.add(building, e.tick, {e.tick + fireInterval, EventType::Spread, e.target, fireWaves});
    case EventType::Spread: {
        if (!cell.fire || cell.closed) break;
        const Point p = building.point(e.target);
        for (int d = 0; d < 4; ++d) {
            Point q{p.x + dx[d], p.y + dy[d], p.floor};
            if (!building.inside(q) || !building.joinsOnFloor(p, q)) continue;
            const VertexId v = building.cell(q).vertex;
            auto& other = world.cells[v.Index()];
            if (other.fire || other.closed) continue;
            if (auto s = world.touch(v); !s) return s;
            other.fire = other.smoke = true;
            if (e.waves > 1)
                if (auto s = schedule.add(building, e.tick, {e.tick + fireInterval, EventType::Spread, v, uint8_t(e.waves - 1)}); !s)
                    return s;
        }
        break;
    }
    default:
        break;
    }
    return {};
}
} // namespace evac
