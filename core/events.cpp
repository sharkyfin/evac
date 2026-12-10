#include "events.hpp"
#include <algorithm>
#include <cstdlib>

namespace evac {
namespace {
constexpr int fireInterval = 40, smokeInterval = 8, maxWaves = 5, maxEventTick = 100000;

bool isGlobalEvent(EventType type) {
    return type == EventType::Alarm || type == EventType::Arrival || type == EventType::Departure;
}
} // namespace

Status validateTarget(EventType type, const Cell& cell) {
    const auto tile = cell.tile;
    if (type < EventType::Block || type > EventType::ReleaseZone || isGlobalEvent(type) || solid(tile))
        return Fail(ErrorCode::InvalidArgument, "У события нет такой цели.");
    switch (type) {
    case EventType::CloseExit:
    case EventType::OpenExit:
        if (tile != Tile::Exit && tile != Tile::Pad)
            return Fail(ErrorCode::InvalidArgument, "Выберите клетку выхода.");
        break;
    case EventType::Block:
    case EventType::Unblock:
        if (tile != Tile::Door) return Fail(ErrorCode::InvalidArgument, "Выберите дверной проём.");
        break;
    case EventType::CloseStairs:
    case EventType::OpenStairs:
        if (!stair(tile)) return Fail(ErrorCode::InvalidArgument, "Выберите клетку лестницы.");
        break;
    case EventType::DisableExitBoard:
    case EventType::EnableExitBoard:
        if (!cell.exitBoard) return Fail(ErrorCode::InvalidArgument, "В этой клетке нет таблички «ВЫХОД».");
        break;
    default:
        break;
    }
    return {};
}

namespace {
Status validateEvent(const Building& building, int clock, Event event) {
    if (clock < 0 || event.tick < clock || event.tick > maxEventTick ||
        event.type < EventType::Alarm || event.type > EventType::ReleaseZone)
        return Fail(ErrorCode::InvalidArgument, "Недопустимый момент или тип события.");
    if (event.waves < 1 || event.waves > maxWaves || event.strength < 1 || event.strength > 3 ||
        event.duration < 1 || event.duration > 36000)
        return Fail(ErrorCode::InvalidArgument, "Недопустимые параметры события.");
    if (isGlobalEvent(event.type)) {
        if (event.type != EventType::Alarm && !building.hasLandingPad())
            return Fail(ErrorCode::InvalidArgument, "У здания нет посадочной площадки.");
        return {};
    }
    if (!event.target.Fits(building.graph().VertexCount()))
        return Fail(ErrorCode::OutOfRange, "Неизвестная вершина события.");
    return validateTarget(event.type, building.cell(building.point(event.target)));
}
} // namespace

Status EventSchedule::prepare(const Building& building, int clock, Event e) {
    if (auto s = validateEvent(building, clock, e); !s) return s;
    return events.ReserveForAppend();
}
Status EventSchedule::add(const Building& building, int clock, Event e) {
    if (auto s = prepare(building, clock, e); !s)
        return s;
    const int end = events.GetSize();
    if (end == cursor || events[end - 1].tick <= e.tick) return events.Append(e);
    int first = cursor, last = end;
    while (first < last) {
        const int middle = first + (last - first) / 2;
        if (events[middle].tick <= e.tick) first = middle + 1;
        else last = middle;
    }
    return events.InsertAt(first, e);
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

namespace {
Status scheduleAfter(EventSchedule& schedule, const Building& building, Event parent, int delay, EventType type,
                     VertexId target, int waves, int intensity) {
    if (parent.tick > maxEventTick - delay) return {};
    return schedule.add(building, parent.tick,
                        {parent.tick + delay, type, target, uint8_t(waves), uint8_t(intensity), parent.duration});
}

Status releaseSmoke(const Building& building, WorldState& world, EventSchedule& schedule, Event event) {
    auto& origin = world.cells[event.target.Index()];
    if (event.type == EventType::SmokeWave && (origin.closed || origin.obstacle || origin.smoke >= event.strength))
        return {};
    origin.smoke = std::max(uint8_t(origin.smoke), event.strength);
    origin.smokeUntil = event.tick + event.duration;
    if (auto result = scheduleAfter(schedule, building, event, event.duration, EventType::FadeSmoke,
                                    event.target, 1, event.strength); !result) return result;

    if (event.waves <= 1 || origin.closed || origin.obstacle) return {};
    const int strength = std::max(1, event.strength - 1);
    return building.graph().ForEachOutgoing(event.target, [&](VertexId neighbor, EdgeId) -> Status {
        const auto& cell = world.cells[neighbor.Index()];
        if (cell.closed || cell.obstacle || cell.smoke >= strength) return {};
        return scheduleAfter(schedule, building, event, smokeInterval, EventType::SmokeWave,
                             neighbor, event.waves - 1, strength);
    });
}

Status igniteCell(const Building& building, WorldState& world, EventSchedule& schedule, Event event) {
    auto& cell = world.cells[event.target.Index()];
    if (cell.fire) return {};
    if (auto result = world.touch(event.target); !result) return result;
    cell.fire = true;
    if (auto result = releaseSmoke(building, world, schedule, event); !result) return result;
    if (building.cell(building.point(event.target)).exitBoard) cell.exitBoardOff = true;
    if (event.strength == 3)
        if (auto result = scheduleAfter(schedule, building, event, fireInterval, EventType::DarkenFloor,
                                        event.target, 1, event.strength); !result) return result;
    return scheduleAfter(schedule, building, event, fireInterval, EventType::Spread,
                         event.target, event.waves, event.strength);
}

Status spreadFire(const Building& building, WorldState& world, EventSchedule& schedule, Event event) {
    if (!world.cells[event.target.Index()].fire || world.cells[event.target.Index()].closed) return {};
    const Point origin = building.point(event.target);
    return building.graph().ForEachOutgoing(event.target, [&](VertexId neighbor, EdgeId) -> Status {
        if (building.point(neighbor).floor != origin.floor) return {};
        auto& cell = world.cells[neighbor.Index()];
        if (cell.fire || cell.closed || cell.obstacle) return {};
        if (auto result = world.touch(neighbor); !result) return result;
        cell.fire = true;
        if (building.cell(building.point(neighbor)).exitBoard) cell.exitBoardOff = true;
        Event smoke = event;
        smoke.target = neighbor;
        if (auto result = releaseSmoke(building, world, schedule, smoke); !result) return result;
        if (event.waves == 1) return {};
        return scheduleAfter(schedule, building, event, fireInterval, EventType::Spread,
                             neighbor, event.waves - 1, event.strength);
    });
}

Status changeZoneAccess(const Building& building, WorldState& world, EventSchedule& schedule, Event event) {
    const Point center = building.point(event.target);
    const int radius = event.waves;
    const int expires = event.tick + event.duration;
    if (event.type == EventType::RestrictZone) {
        if (auto result = scheduleAfter(schedule, building, event, event.duration, EventType::ReleaseZone,
                                        event.target, radius, event.strength); !result) return result;
    }
    for (int dy = -radius; dy <= radius; ++dy)
        for (int dx = -radius + std::abs(dy); dx <= radius - std::abs(dy); ++dx) {
            const Point point{center.x + dx, center.y + dy, center.floor};
            if (!building.inside(point) || solid(building.cell(point).tile)) continue;
            const VertexId vertex = building.cell(point).vertex;
            auto& cell = world.cells[vertex.Index()];
            if (event.type == EventType::RestrictZone) {
                if (auto result = world.touch(vertex); !result) return result;
                cell.restrictedUntil = std::max(cell.restrictedUntil, expires);
            } else if (event.type == EventType::ReopenZone || cell.restrictedUntil <= event.tick) {
                cell.restrictedUntil = 0;
            }
        }
    return {};
}
} // namespace

Status applyHazard(const Building& building, WorldState& world, EventSchedule& schedule, Event event) {
    if (isGlobalEvent(event.type) || world.cells.GetSize() != building.graph().VertexCount())
        return Fail(ErrorCode::InvalidArgument, "Событие неприменимо к состоянию здания.");
    if (auto result = validateEvent(building, 0, event); !result) return result;

    switch (event.type) {
    case EventType::DarkenFloor:
    case EventType::LightFloor:
        if (world.darkFloors.GetSize() != building.floors())
            return Fail(ErrorCode::InvalidState, "Освещение здания не инициализировано.");
        world.darkFloors[building.point(event.target).level()] = event.type == EventType::DarkenFloor;
        return {};
    case EventType::RestrictZone:
    case EventType::ReopenZone:
    case EventType::ReleaseZone:
        return changeZoneAccess(building, world, schedule, event);
    case EventType::Ignite:
        return igniteCell(building, world, schedule, event);
    case EventType::Spread:
        return spreadFire(building, world, schedule, event);
    default:
        break;
    }

    if (auto result = world.touch(event.target); !result) return result;
    auto& cell = world.cells[event.target.Index()];
    switch (event.type) {
    case EventType::Block:
    case EventType::CloseExit:
    case EventType::CloseStairs:
        cell.closed = true;
        break;
    case EventType::Unblock:
    case EventType::OpenExit:
    case EventType::OpenStairs:
        cell.closed = false;
        break;
    case EventType::Smoke:
    case EventType::SmokeWave:
        return releaseSmoke(building, world, schedule, event);
    case EventType::FadeSmoke:
        if (cell.smokeUntil <= event.tick && !cell.fire) cell.smoke = 0;
        break;
    case EventType::ClearSmoke:
        if (!cell.fire) cell.smoke = 0;
        break;
    case EventType::Extinguish:
        cell.fire = false;
        return releaseSmoke(building, world, schedule, event);
    case EventType::AddObstacle:
    case EventType::RemoveObstacle:
        cell.obstacle = event.type == EventType::AddObstacle;
        break;
    case EventType::DisableExitBoard:
    case EventType::EnableExitBoard:
        cell.exitBoardOff = event.type == EventType::DisableExitBoard;
        break;
    default:
        break;
    }
    return {};
}
} // namespace evac
