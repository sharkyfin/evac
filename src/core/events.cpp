#include "core/events.hpp"
#include <algorithm>
#include <cstdlib>
#include <span>

constexpr int fireInterval = 75, stairFireInterval = 50, smokeInterval = 8, maxWaves = 5, maxEventTick = 100000;

Status validateTarget(EventType type, const Cell& cell) {
    const auto tile = cell.tile;
    if (type < EventType::Block || type > EventType::ReleaseZone || isGlobalEvent(type) || solid(tile))
        return Fail(ErrorCode::InvalidArgument, "У события нет такой цели.");
    for (const auto& rule : incidents)
        if (rule.accepts && (type == rule.start || type == rule.recovery) && !rule.accepts(cell))
            return Fail(ErrorCode::InvalidArgument, rule.rejection);
    return {};
}

static Status validateEvent(const Building& building, int clock, Event event) {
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
    return validateTarget(event.type, building.cell(event.target));
}

Status EventSchedule::add(const Building& building, int clock, Event e) {
    if (auto s = validateEvent(building, clock, e); !s) return s;
    const int end = events.GetSize();
    if (end == cursor || events[end - 1].tick <= e.tick) return events.Append(e);
    // Ищем место после всех событий того же такта. Уже обработанную часть журнала не трогаем.
    const std::span pending(&events[cursor], std::size_t(end - cursor));
    const auto position = std::ranges::upper_bound(pending, e.tick, {}, &Event::tick);
    return events.InsertAt(cursor + int(position - pending.begin()), e);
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

static Status scheduleAfter(EventSchedule& schedule, const Building& building, Event parent,
                            int delay, EventType type, int waves = 1) {
    if (parent.tick > maxEventTick - delay) return {};
    return schedule.add(building, parent.tick,
                        {parent.tick + delay, type, parent.target, uint8_t(waves), parent.strength, parent.duration, true});
}

// Ограничение доступа останавливает людей, но не огонь и дым.
static bool blocksSpread(const Condition& cell) { return cell.closed || cell.obstacle; }

static Status releaseSmoke(const Building& building, WorldState& world, EventSchedule& schedule, Event event) {
    auto& origin = world.cells[event.target.Index()];
    // Пока волна шла, сюда мог прийти дым из соседнего очага. Повторно распространяем
    // его только при усилении, иначе волны ходили бы по кругу.
    if (event.type == EventType::SmokeWave && (blocksSpread(origin) || origin.smoke >= event.strength))
        return {};
    origin.smoke = std::max(uint8_t(origin.smoke), event.strength);
    origin.smokeUntil = event.tick + event.duration;
    if (!origin.fire)
        if (auto s = scheduleAfter(schedule, building, event, event.duration, EventType::FadeSmoke); !s) return s;

    if (event.waves <= 1 || blocksSpread(origin)) return {};
    auto wave = event;
    wave.strength = std::max(1, event.strength - 1);
    return building.graph().ForEachOutgoing(event.target, [&](VertexId neighbor, EdgeId) -> Status {
        const auto& cell = world.cells[neighbor.Index()];
        if (blocksSpread(cell) || cell.smoke >= wave.strength) return {};
        wave.target = neighbor;
        return scheduleAfter(schedule, building, wave, smokeInterval, EventType::SmokeWave, event.waves - 1);
    });
}

// Каждая загоревшаяся клетка через паузу поджигает соседей. Число волн ограничивает
// дым от нового очага, поэтому огонь может уйти далеко за исходный радиус.
static Status continueFire(const Building& building, EventSchedule& schedule, Event fire) {
    const int delay = stair(building.tile(fire.target)) ? stairFireInterval : fireInterval;
    return scheduleAfter(schedule, building, fire, delay, EventType::Spread, std::min(int(fire.waves), 2));
}

static Status igniteCell(const Building& building, WorldState& world, EventSchedule& schedule, Event event) {
    auto& cell = world.cells[event.target.Index()];
    if (cell.fire || (event.type == EventType::Spread && blocksSpread(cell))) return {};
    if (auto result = world.touch(event.target); !result) return result;
    cell.fire = true;
    if (building.cell(event.target).exitBoard) cell.exitBoardOff = true;
    if (auto result = releaseSmoke(building, world, schedule, event); !result) return result;
    if (event.type == EventType::Ignite && event.strength == 3)
        if (auto s = scheduleAfter(schedule, building, event, fireInterval, EventType::DarkenFloor); !s) return s;
    return continueFire(building, schedule, event);
}

static Status spreadFire(const Building& building, WorldState& world, EventSchedule& schedule, Event event) {
    const auto& origin = world.cells[event.target.Index()];
    // К моменту распространения очаг могли потушить, а проход перекрыть.
    if (!origin.fire || blocksSpread(origin)) return {};
    return building.graph().ForEachOutgoing(event.target, [&](VertexId neighbor, EdgeId) -> Status {
        Event burning = event;
        burning.target = neighbor;
        return igniteCell(building, world, schedule, burning);
    });
}

// У закрытой двери цепочка возгораний прерывается. Когда проход снова свободен,
// достаточно проверить сам проём и соседние очаги, чтобы огонь мог пойти дальше.
static Status resumeFire(const Building& building, WorldState& world, EventSchedule& schedule, Event opening) {
    const auto& cell = world.cells[opening.target.Index()];
    if (blocksSpread(cell)) return {};
    if (cell.fire) return continueFire(building, schedule, opening);
    return building.graph().ForEachOutgoing(opening.target, [&](VertexId neighbor, EdgeId) -> Status {
        const auto& source = world.cells[neighbor.Index()];
        if (!source.fire || blocksSpread(source)) return {};
        auto fire = opening;
        fire.target = neighbor;
        fire.strength = std::max(1, int(source.smoke));
        return continueFire(building, schedule, fire);
    });
}

static Status changeZoneAccess(const Building& building, WorldState& world, EventSchedule& schedule, Event event) {
    const Point center = building.point(event.target);
    const int radius = event.waves;
    const int expires = event.tick + event.duration;
    if (event.type == EventType::RestrictZone) {
        if (auto s = scheduleAfter(schedule, building, event, event.duration, EventType::ReleaseZone, radius); !s) return s;
    }
    for (int dy = -radius; dy <= radius; ++dy)
        for (int dx = -radius + std::abs(dy); dx <= radius - std::abs(dy); ++dx) {
            const Point point{center.x + dx, center.y + dy, center.floor};
            if (!building.inside(point) || solid(building.cell(point).tile)) continue;
            const VertexId vertex = building.cell(point).vertex;
            auto& cell = world.cells[vertex.Index()];
            if (event.type == EventType::RestrictZone) {
                if (auto result = world.touch(vertex); !result) return result;
                // В пересечении двух зон ждём конца более долгого запрета.
                cell.restrictedUntil = std::max(cell.restrictedUntil, expires);
            } else if (event.type == EventType::ReopenZone || cell.restrictedUntil <= event.tick) {
                cell.restrictedUntil = 0;
            }
        }
    return {};
}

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
        if (!cell.closed) break;
        cell.closed = false;
        return resumeFire(building, world, schedule, event);
    case EventType::Smoke:
    case EventType::SmokeWave:
        return releaseSmoke(building, world, schedule, event);
    case EventType::FadeSmoke:
        // Старый таймер не должен убрать дым, который появился здесь позже.
        if (cell.smokeUntil > event.tick) break;
        [[fallthrough]];
    case EventType::ClearSmoke:
        if (!cell.fire) cell.smoke = 0;
        break;
    case EventType::Extinguish:
        cell.fire = false;
        return releaseSmoke(building, world, schedule, event);
    case EventType::AddObstacle:
        cell.obstacle = true;
        break;
    case EventType::RemoveObstacle:
        if (!cell.obstacle) break;
        cell.obstacle = false;
        return resumeFire(building, world, schedule, event);
    case EventType::DisableExitBoard:
    case EventType::EnableExitBoard:
        cell.exitBoardOff = event.type == EventType::DisableExitBoard;
        break;
    default:
        break;
    }
    return {};
}

int EventSchedule::pendingIndex() const { return cursor; }
const DynamicArray<Event>& EventSchedule::entries() const { return events; }
