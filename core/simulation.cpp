#include "simulation.hpp"
#include "movement.hpp"
#include "GraphRandom.hpp"
#include <algorithm>

namespace evac {
Result<Simulation> Simulation::create(const Building& b, Config c, Strategy s) {
    if (auto valid = validate(c); !valid)
        return std::unexpected(valid.error());
    if (c.map != b.map)
        return std::unexpected("Конфигурация относится к другой карте.");
    if (s != Strategy::Reactive && s != Strategy::Frontier)
        return std::unexpected("Неизвестная стратегия.");
    Simulation sim(b, c, s);
    if (auto init = sim.prepare(); !init)
        return std::unexpected(init.error());
    return sim;
}
Status Simulation::prepare() {
    const auto& g = building.graph;
    if (auto s = world.cells.Resize(g.VertexCount()); !s)
        return s;
    DynamicArray<VertexId> places;
    for (int i = 0; i < g.VertexCount(); ++i)
        if (building.tile(VertexId(i)) == Tile::Floor)
            if (auto s = places.Append(VertexId(i)); !s)
                return s;
    if (places.GetSize() < config.people)
        return std::unexpected("Недостаточно мест для спавна.");
    if (auto s = people.Resize(config.people); !s)
        return s;
    if (auto s = claimCount.Resize(g.VertexCount()); !s)
        return s;
    if (auto s = intents.Reserve(config.people); !s)
        return s;
    // События выбираются из канонического порядка клеток до перемешивания мест спавна.
    if (config.hazards) {
        GraphRandom eventsRng(config.seed ^ 0x5ca11u);
        auto pick = eventsRng.Index(places.GetSize());
        if (!pick)
            return std::unexpected(pick.error());
        VertexId fire = places[*pick];
        for (auto e : {Event{config.alarmTick + 40, EventType::Smoke, fire},
                       Event{config.alarmTick + 60, EventType::Ignite, fire},
                       Event{config.alarmTick + 100, EventType::Spread, fire}})
            if (auto s = schedule(e); !s)
                return s;
        DynamicArray<VertexId> doors;
        for (int i = 0; i < g.VertexCount(); ++i)
            if (building.tile(VertexId(i)) == Tile::Door)
                if (auto s = doors.Append(VertexId(i)); !s)
                    return s;
        if (!doors.IsEmpty()) {
            auto door = eventsRng.Index(doors.GetSize());
            if (!door)
                return std::unexpected(door.error());
            if (auto s = schedule({config.alarmTick + 30, EventType::Block, doors[*door]}); !s)
                return s;
            if (auto s = schedule({config.alarmTick + 220, EventType::Unblock, doors[*door]}); !s)
                return s;
        }
    }
    GraphRandom rng(config.seed ^ 0xba9ea3u);
    for (int i = 0; i < config.people; ++i) {
        auto slot = rng.Index(places.GetSize() - i);
        if (!slot)
            return std::unexpected(slot.error());
        Swap(places[i], places[i + *slot]);
        Agent& a = people[i];
        a.id = AgentId(i);
        a.spawn = a.at = places[i];
        world.cells[a.at.Index()].occupant = a.id;
        a.initialHeading = a.heading = int(rng.Next() >> 30);
        int group = int((rng.Next() >> 8) % 100);
        a.traits.familiarity = group < config.employees                     ? Familiarity::Employee
                               : group < config.employees + config.visitors ? Familiarity::Visitor
                                                                            : Familiarity::Stranger;
        a.traits.speed = (70 + int((rng.Next() >> 8) % 131)) * config.speedPercent / 100;
        a.traits.radius = std::max(1, config.vision - int(rng.Next() >> 31));
        int angleVariation = int(rng.Next() % 11);
        a.traits.angle = config.fov == 360 ? 360 : std::max(45, config.fov - angleVariation);
        a.traits.selfishness =
            int((rng.Next() >> 8) % 100) < config.selfish ? 75 + int(rng.Next() % 26) : int(rng.Next() % 50);
        int costume = a.traits.familiarity == Familiarity::Employee ? 2 + 2 * int(config.map) : 0;
        a.traits.model = costume + int(rng.Next() >> 31);
        if (auto s = initializeKnowledge(building, a); !s)
            return s;
    }
    for (int i = 0; i < people.GetSize(); ++i)
        if (auto s = observe(building, world.cells, people, people[i], 0, config); !s)
            return s;
    if (auto s = schedule({config.alarmTick, EventType::Alarm, {}}); !s)
        return s;
    return {};
}
Status Simulation::prepareEvent(Event e) {
    if (e.tick < clock || e.tick > 100000 || e.type < EventType::Alarm || e.type > EventType::Departure)
        return std::unexpected("Недопустимый момент или тип события.");
    if (e.type >= EventType::Block && e.type <= EventType::Smoke) {
        if (!e.target.Fits(building.graph.VertexCount()))
            return std::unexpected("Неизвестная вершина события.");
        auto t = building.tile(e.target);
        if ((e.type == EventType::CloseExit || e.type == EventType::OpenExit) && t != Tile::Exit &&
            t != Tile::Pad)
            return std::unexpected("Выберите клетку выхода.");
        if ((e.type == EventType::Block || e.type == EventType::Unblock) && t != Tile::Door)
            return std::unexpected("Выберите дверной проём.");
    }
    return events.ReserveForAppend();
}
Status Simulation::schedule(Event e) {
    if (auto s = prepareEvent(e); !s)
        return s;
    int i = events.GetSize();
    while (i > eventCursor && events[i - 1].tick > e.tick)
        --i;
    return events.InsertAt(i, e);
}
void Simulation::evacuate(Agent& a) {
    assert(a.released < 0 && !a.moving());
    world.cells[a.at.Index()].occupant.reset();
    a.state = State::Evacuated;
    a.released = clock;
    ++evacuated;
}
void Simulation::apply(Event e) {
    if (e.type == EventType::Alarm) {
        if (!world.alarm) {
            world.alarm = true;
            world.alarmAt = clock;
            for (int i = 0; i < people.GetSize(); ++i) {
                people[i].forgetRoute();
                people[i].ready = clock;
            }
        }
        return;
    }
    if (e.type == EventType::Arrival) {
        world.helicopter = true;
        world.passengers = 0;
        return;
    }
    if (e.type == EventType::Departure) {
        if (!world.helicopter)
            return;
        // FIFO по времени прибытия. При равном времени стабильный ID.
        for (int seat = 0; seat < config.capacity; ++seat) {
            Agent* first = nullptr;
            for (int i = 0; i < people.GetSize(); ++i) {
                Agent& a = people[i];
                if (a.state == State::AtPad && !impassable(world.cells[a.at.Index()]) &&
                    (!first || a.padSince < first->padSince))
                    first = &a;
            }
            if (!first)
                break;
            first->reason = Reason::Boarded;
            evacuate(*first);
            ++world.passengers;
        }
        world.helicopter = false;
        return;
    }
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
        cell.fire = true;
        cell.smoke = true;
        break;
    case EventType::Spread: {
        auto p = building.point(e.target);
        for (int d = 0; d < 4; ++d) {
            Point q{p.x + dx[d], p.y + dy[d], p.floor};
            if (building.inside(q) && building.joinsOnFloor(p, q) && cell.fire) {
                auto& other = world.cells[building.cell(q).vertex.Index()];
                other.fire = true;
                other.smoke = true;
            }
        }
        break;
    }
    default:
        break;
    }
}
Status Simulation::step() {
    if (finished())
        return {};
    while (eventCursor < events.GetSize() && events[eventCursor].tick == clock)
        apply(events[eventCursor++]);
    if (world.alarm && config.map == Map::Evolution) {
        int phase = (clock - world.alarmAt) % 300;
        if (phase == 120)
            apply({clock, EventType::Arrival, {}});
        if (phase == 200)
            apply({clock, EventType::Departure, {}});
    }
    Movement movement{building, config, world, people, stats, clock};
    for (int i = 0; i < people.GetSize(); ++i)
        movement.advance(people[i]);
    if (auto s = intents.Resize(0); !s)
        return s;
    // Сначала освобождаем все выходы. Затем каждый наблюдатель видит одну
    // и ту же занятость независимо от очередности принятия решений.
    for (int i = 0; i < people.GetSize(); ++i) {
        auto& a = people[i];
        if (a.released >= 0 || a.moving())
            continue;
        Tile tile = building.tile(a.at);
        if (world.alarm && !impassable(world.cells[a.at.Index()])) {
            if (tile == Tile::Exit) {
                evacuate(a);
                continue;
            }
            if (tile == Tile::Pad) {
                if (a.state != State::AtPad)
                    a.padSince = clock;
                a.state = State::AtPad;
                continue;
            }
        }
        if (a.state == State::AtPad)
            a.state = State::Waiting;
    }
    for (int i = 0; i < people.GetSize(); ++i) {
        auto& a = people[i];
        if (a.released >= 0 || a.moving() || a.state == State::AtPad)
            continue;
        if (clock < a.ready) {
            a.state = world.alarm ? State::Waiting : State::Idle;
            if (!world.alarm) {
                auto p = building.point(a.at);
                for (int d = 0; d < 4; ++d) {
                    Point q{p.x + dx[d], p.y + dy[d], p.floor};
                    if (building.inside(q) &&
                        (building.cell(q).tile == Tile::Desk || building.cell(q).tile == Tile::Sofa))
                        a.state = State::Sitting;
                }
            }
            continue;
        }
        if (clock - a.knowledge.seenTick >= 3 || a.knowledge.nodes[a.at.Index()].visited == clock) {
            if (auto s = observe(building, world.cells, people, a, clock, config); !s)
                return s;
        }
        KnownGraph view(building.graph, a.knowledge, clock);
        if (auto s = decide(view, a, strategy, world.alarm, clock, stats); !s)
            return s;
        if (a.cursor >= a.path.vertices.GetCount()) {
            a.heading = (a.heading + 1) % 4;
            a.ready = clock + 3;
            a.state = State::Waiting;
            continue;
        }
        auto priority = uint32_t(std::min(1000, a.wait) * 4 + a.traits.selfishness) * 256 +
                        ballot(config.seed, clock, i) % 256;
        if (auto s = intents.Append({a.id, a.path.vertices[a.cursor], priority}); !s)
            return s;
    }
    for (int i = 0; i < intents.GetSize(); ++i) {
        int count = ++claimCount[intents[i].target.Index()];
        ++stats.claims;
        stats.claimedCells += count == 1;
        if (count > stats.peakClaims)
            stats.peakClaims = count;
    }
    for (int i = 0; i < intents.GetSize(); ++i)
        claimCount[intents[i].target.Index()] = 0;
    if (auto s = movement.resolve(intents); !s)
        return s;
    for (int i = 0; i < people.GetSize(); ++i) {
        auto& a = people[i];
        if (a.state == State::Waiting || a.state == State::AtPad)
            ++a.waitTicks;
    }
    ++clock;
    return {};
}
} // namespace evac
