#include "simulation.hpp"
#include "perception.hpp"
#include <algorithm>

namespace evac {
namespace {
constexpr int flightPeriod = 300, arrivalDelay = 120, departureDelay = 200;
constexpr int maxPadWait = flightPeriod + departureDelay - arrivalDelay;
}
Result<Simulation> Simulation::create(const Building& b, Config c, Strategy strategy) {
    auto scenario = Scenario::create(b, c);
    if (!scenario) return std::unexpected(scenario.error());
    return create(*scenario, strategy);
}

Result<Simulation> Simulation::create(const Scenario& scenario, Strategy strategy) {
    if (scenario.settings().people != scenario.population().GetSize())
        return Fail(ErrorCode::InvalidState, "Население сценария недоступно.");
    if (!strategy.name || !strategy.explore)
        return Fail(ErrorCode::InvalidArgument, "Неизвестная стратегия.");
    Simulation sim(scenario.layout(), scenario.settings(), strategy);
    if (auto init = sim.prepare(scenario); !init) return std::unexpected(init.error());
    return sim;
}

Status Simulation::prepare(const Scenario& scenario) {
    search.profile = config.profileSearch;
    if (auto s = world.initialize(building); !s) return s;
    if (auto s = people.Resize(config.people); !s) return s;
    if (auto s = claimCount.Resize(building.graph().VertexCount()); !s) return s;
    if (auto s = intents.Reserve(config.people); !s) return s;
    auto schedule = scenario.schedule().fork();
    if (!schedule) return std::unexpected(schedule.error());
    events = Move(*schedule);

    for (int i = 0; i < people.GetSize(); ++i) {
        const auto& start = scenario.population()[i];
        auto& a = people[i];
        a.id = AgentId(i);
        a.motion.at = start.at;
        a.motion.heading = start.heading;
        a.traits = start.traits;
        world.cells[start.at.Index()].occupant = a.id;
        if (auto s = initializeKnowledge(building, a, config.seed); !s) return s;
    }
    // Первое наблюдение видит уже полностью расставленное население.
    for (int i = 0; i < people.GetSize(); ++i)
        if (auto s = observe(building, world.cells, people, people[i], 0, config); !s) return s;
    return {};
}

Status Simulation::prepareEvent(Event e) {
    if (fault) return std::unexpected(*fault);
    return events.prepare(building, clock, e);
}
Status Simulation::schedule(Event e) {
    if (fault) return std::unexpected(*fault);
    return events.add(building, clock, e);
}
void Simulation::evacuate(Agent& a) {
    assert(a.metrics.evacuationTick < 0 && !a.moving());
    world.cells[a.motion.at.Index()].occupant.reset();
    a.state = State::Evacuated;
    a.metrics.evacuationTick = clock;
    ++evacuated;
}
Status Simulation::apply(Event e) {
    if (e.type == EventType::Alarm) {
        if (!world.alarm) {
            world.alarm = true;
            world.alarmAt = clock;
            for (int i = 0; i < people.GetSize(); ++i) {
                people[i].navigation.clear();
                people[i].motion.readyAt = clock;
            }
        }
        return {};
    }
    if (e.type == EventType::Arrival) {
        world.helicopter = true;
        world.passengers = 0;
        return {};
    }
    if (e.type == EventType::Departure) {
        if (!world.helicopter)
            return {};
        DynamicArray<Agent*> queue;
        for (int i = 0; i < people.GetSize(); ++i) {
            Agent& a = people[i];
            if (a.state == State::AtPad && !impassable(world.cells[a.motion.at.Index()]))
                if (auto added = queue.Append(&a); !added) return added;
        }
        queue.Sort([](const Agent* a, const Agent* b) {
            if (a->motion.padArrivalTick != b->motion.padArrivalTick) return a->motion.padArrivalTick < b->motion.padArrivalTick;
            return a->id < b->id;
        });
        const int seats = std::min(config.capacity, queue.GetSize());
        for (int i = 0; i < seats; ++i) {
            auto& a = *queue[i];
            a.navigation.reason = Reason::Boarded;
            evacuate(a);
        }
        world.passengers = seats;
        world.helicopter = false;
        return {};
    }
    return applyHazard(building, world, events, e);
}
Status Simulation::step() {
    if (fault) return std::unexpected(*fault);
    auto status = tickOnce();
    if (!status) fault = status.error();
    return status;
}
Status Simulation::applyEvents() {
    while (auto event = events.takeDue(clock))
        if (auto s = apply(*event); !s) return s;
    if (world.alarm && config.map == Map::Evolution) {
        int phase = (clock - world.alarmAt) % flightPeriod;
        if (phase == arrivalDelay) return apply({clock, EventType::Arrival, {}});
        if (phase == departureDelay) return apply({clock, EventType::Departure, {}});
    }
    return {};
}
void Simulation::serviceExits() {
    // Сначала освобождаем все выходы. Затем каждый наблюдатель видит одну
    // и ту же занятость независимо от очередности принятия решений.
    for (int i = 0; i < people.GetSize(); ++i) {
        auto& a = people[i];
        if (a.metrics.evacuationTick >= 0 || a.moving())
            continue;
        Tile tile = building.tile(a.motion.at);
        if (world.alarm && !impassable(world.cells[a.motion.at.Index()])) {
            if (tile == Tile::Exit) {
                evacuate(a);
                continue;
            }
            if (tile == Tile::Pad && clock >= a.motion.padRetryAfter) {
                if (a.state != State::AtPad) a.motion.padArrivalTick = clock;
                if (clock - a.motion.padArrivalTick < maxPadWait) {
                    a.state = State::AtPad;
                    continue;
                }
            }
        }
        if (a.state == State::AtPad) {
            a.motion.padRetryAfter = clock + flightPeriod;
            a.navigation.clear();
            a.state = State::Waiting;
        }
    }
}
Status Simulation::collectIntents() {
    intents.Reset();
    for (int i = 0; i < people.GetSize(); ++i) {
        auto& a = people[i];
        if (a.metrics.evacuationTick >= 0 || a.moving() || a.state == State::AtPad)
            continue;
        if (clock < a.motion.readyAt) {
            a.state = world.alarm ? State::Waiting : State::Idle;
            if (!world.alarm) {
                auto p = building.point(a.motion.at);
                for (int d = 0; d < 4; ++d) {
                    Point q{p.x + dx[d], p.y + dy[d], p.floor};
                    if (building.inside(q) &&
                        (building.cell(q).tile == Tile::Desk || building.cell(q).tile == Tile::Sofa))
                        a.state = State::Sitting;
                }
            }
            continue;
        }
        if (clock - a.knowledge.lastObservationTick >= 3 || a.knowledge.visitedAt(a.motion.at) == clock) {
            if (auto s = observe(building, world.cells, people, a, clock, config); !s)
                return s;
        }
        if (auto s = planRoute(a, strategy, world.alarm, clock, stats, search); !s)
            return s;
        const auto& route = a.navigation;
        const int length = route.path.vertices.GetCount();
        if (route.cursor < 0 || route.cursor > length)
            return Fail(ErrorCode::InvalidState, "Некорректный индекс маршрута.");
        if (route.cursor == length) {
            a.motion.heading = (a.motion.heading + 1) % 4;
            a.motion.readyAt = clock + 3;
            a.state = State::Waiting;
            continue;
        }
        const auto next = route.path.vertices[route.cursor];
        if (!a.knowledge.passable(next, clock)) return Fail(ErrorCode::InvalidState, "Неизвестная или недоступная цель.");
        auto priority = uint32_t(std::min(1000, a.motion.blockedTicks) * 4 + a.traits.selfishness) * 256 +
                        deterministicRoll(config.seed, clock, int(a.id)) % 256;
        if (auto s = intents.Append({a.id, next, priority}); !s)
            return s;
    }
    return {};
}
void Simulation::countClaims() {
    for (int i = 0; i < intents.GetSize(); ++i) {
        int count = ++claimCount[intents[i].target.Index()];
        ++stats.claims;
        stats.claimedCells += count == 1;
        if (count > stats.peakClaims)
            stats.peakClaims = count;
    }
    for (int i = 0; i < intents.GetSize(); ++i)
        claimCount[intents[i].target.Index()] = 0;
}
Status Simulation::tickOnce() {
    if (finished()) return {};
    if (auto s = applyEvents(); !s) return s;
    Movement movement{building, config, world, people, stats, clock};
    for (int i = 0; i < people.GetSize(); ++i)
        if (auto s = movement.advanceTransit(people[i]); !s) return s;
    serviceExits();
    if (auto s = collectIntents(); !s) return s;
    countClaims();
    if (auto s = movement.resolveIntents(intents); !s)
        return s;
    for (int i = 0; i < people.GetSize(); ++i) {
        auto& a = people[i];
        if (a.state == State::Waiting || a.state == State::AtPad)
            ++a.metrics.waitTicks;
    }
    ++clock;
    return {};
}
} // namespace evac
