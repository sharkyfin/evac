#include "simulation.hpp"
#include "perception.hpp"
#include <algorithm>

namespace evac {
namespace {
constexpr int flightPeriod = 300, arrivalDelay = 120, departureDelay = 200;
constexpr int reactionTicks = 20, scanInterval = 3, idleReviewInterval = 6;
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
    return spawnPopulation(scenario);
}

Status Simulation::spawnPopulation(const Scenario& scenario) {
    for (int i = 0; i < people.GetSize(); ++i) {
        const auto& start = scenario.population()[i];
        auto& a = people[i];
        a.id = AgentId(i);
        a.motion.at = start.at;
        a.motion.heading = start.heading;
        a.traits = start.traits;
        world.cells[start.at.Index()].occupant = a.id;
        if (auto s = initializeKnowledge(building, a); !s) return s;
        if (auto s = scenario.recallArrival(a); !s) return s;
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
Status Simulation::enableTelemetry() {
    if (telemetryStart >= 0) return {};
    if (auto result = telemetry.Resize(building.graph().VertexCount()); !result) return result;
    telemetryStart = clock;
    return {};
}

Status Simulation::watchAgent(int id) {
    if (id < -1 || id >= people.GetSize()) return Fail(ErrorCode::OutOfRange, "Неизвестный агент.");
    if (id == observedAgent.agent) return {};
    observedAgent.select(id);
    if (id >= 0) observedAgent.visit(people[id].motion.at);
    return {};
}

void Simulation::evacuate(Agent& a) {
    assert(a.metrics.evacuationTick < 0 && !a.moving());
    world.cells[a.motion.at.Index()].occupant.reset();
    a.state = State::Evacuated;
    a.metrics.evacuationTick = clock;
    ++evacuated;
    if (!telemetry.IsEmpty()) ++telemetry[a.motion.at.Index()].evacuated;
}
Status Simulation::raiseAlarm() {
    if (world.alarm) return {};
    world.alarm = true;
    world.alarmAt = clock;
    for (int i = 0; i < people.GetSize(); ++i) {
        people[i].navigation.clear();
        auto& agent = people[i];
        const auto reaction = deterministicRoll(config.seed ^ 0x7aff1e0u, 0, i) % reactionTicks;
        agent.motion.readyAt = clock + (agent.moving() ? 0 : int(reaction));
        agent.navigation.nextExitSearch = agent.navigation.nextFrontierSearch = clock;
        agent.navigation.reason = Reason::Reaction;
    }
    if (!building.hasLandingPad()) return {};
    for (int flight = clock; flight + arrivalDelay < config.limit; flight += flightPeriod) {
        if (auto added = events.add(building, clock, {flight + arrivalDelay, EventType::Arrival, {}}); !added)
            return added;
        if (auto added = events.add(building, clock, {flight + departureDelay, EventType::Departure, {}}); !added)
            return added;
    }
    return {};
}

void Simulation::arriveHelicopter() {
    world.helicopter = true;
    world.passengers = 0;
}

Status Simulation::departHelicopter() {
    if (!world.helicopter) return {};
    DynamicArray<Agent*> queue;
    for (int i = 0; i < people.GetSize(); ++i) {
        auto& agent = people[i];
        if (agent.state == State::AtPad && !impassable(world.cells[agent.motion.at.Index()]))
            if (auto added = queue.Append(&agent); !added) return added;
    }
    queue.Sort([](const Agent* left, const Agent* right) {
        if (left->motion.padArrivalTick != right->motion.padArrivalTick)
            return left->motion.padArrivalTick < right->motion.padArrivalTick;
        return left->id < right->id;
    });
    const int seats = std::min(config.capacity, queue.GetSize());
    for (int i = 0; i < seats; ++i) {
        queue[i]->navigation.reason = Reason::Boarded;
        evacuate(*queue[i]);
    }
    world.passengers = seats;
    world.helicopter = false;
    return {};
}

Status Simulation::applyEvent(Event event) {
    switch (event.type) {
    case EventType::Alarm:
        return raiseAlarm();
    case EventType::Arrival:
        arriveHelicopter();
        return {};
    case EventType::Departure:
        return departHelicopter();
    default:
        return applyHazard(building, world, events, event);
    }
}
Status Simulation::step() {
    if (fault) return std::unexpected(*fault);
    auto status = tickOnce();
    if (!status) fault = status.error();
    return status;
}
Status Simulation::applyEvents() {
    while (auto event = events.takeDue(clock))
        if (auto result = applyEvent(*event); !result) return result;
    return {};
}

void Simulation::serviceExit(Agent& agent) {
    if (agent.metrics.evacuationTick >= 0 || agent.moving()) return;

    const VertexId at = agent.motion.at;
    const Tile tile = building.tile(at);
    if (world.alarm && !impassable(world.cells[at.Index()])) {
        if (tile == Tile::Exit) {
            evacuate(agent);
            return;
        }
        if (tile == Tile::Pad && clock >= agent.motion.padRetryAfter) {
            const auto floor = building.point(at).level();
            const bool witnessesLanding = world.helicopter && !world.darkFloors[floor] && world.cells[at.Index()].smoke < 2;
            if (agent.state != State::AtPad && !agent.knowledge.knowsPlan() && !witnessesLanding) {
                agent.motion.padRetryAfter = clock + 30;
                agent.navigation.clear();
                return;
            }
            if (agent.state != State::AtPad) agent.motion.padArrivalTick = clock;
            if (clock - agent.motion.padArrivalTick < maxPadWait) {
                agent.navigation.reason = Reason::WaitForFlight;
                agent.state = State::AtPad;
                return;
            }
        }
    }
    if (agent.state == State::AtPad) {
        agent.motion.padRetryAfter = clock + flightPeriod;
        agent.navigation.clear();
        agent.state = State::Waiting;
    }
}

void Simulation::serviceExits() {
    // Все выходы освобождаются до того, как агенты увидят занятость.
    for (int i = 0; i < people.GetSize(); ++i)
        serviceExit(people[i]);
}

void Simulation::updateRestingState(Agent& agent) {
    agent.state = world.alarm ? State::Waiting : State::Idle;
    if (world.alarm) return;
    const Point at = building.point(agent.motion.at);
    for (int direction = 0; direction < 4; ++direction) {
        const Point neighbor{at.x + dx[direction], at.y + dy[direction], at.floor};
        if (!building.inside(neighbor)) continue;
        const Tile tile = building.cell(neighbor).tile;
        if (tile == Tile::Desk || tile == Tile::Sofa) {
            agent.state = State::Sitting;
            return;
        }
    }
}

Status Simulation::collectIntent(Agent& agent) {
    if (agent.metrics.evacuationTick >= 0 || agent.moving() || agent.state == State::AtPad) return {};
    if (clock < agent.motion.readyAt) {
        updateRestingState(agent);
        return {};
    }

    auto& knowledge = agent.knowledge;
    auto& motion = agent.motion;
    if (config.activeGaze && agent.navigation.glance && agent.traits.familiarity != Familiarity::Employee) {
        const int side = deterministicRoll(config.seed ^ 0x36851u, clock, int(agent.id)) % 2 ? 2 : 6;
        motion.gaze = (motion.heading * 2 + side) % 8;
    }
    if (clock - knowledge.lastObservationTick >= 3 || knowledge.visitedAt(motion.at) == clock || agent.navigation.glance)
        if (auto result = observe(building, world.cells, people, agent, clock, config,
                                  world.darkFloors[building.point(motion.at).level()]); !result) return result;
    agent.navigation.glance = false;
    search.observer = observedAgent.agent == int(agent.id) ? &observedAgent : nullptr;
    auto planned = planRoute(agent, strategy, world.alarm, clock, stats, search, config.recovery);
    search.observer = nullptr;
    if (!planned) return planned;

    const auto target = agent.navigation.next();
    if (!target) {
        auto& route = agent.navigation;
        if (route.scanAt != motion.at) {
            route.scanAt = motion.at;
            route.scans = 0;
        }
        if (route.reason == Reason::Scan) {
            const int count = config.activeGaze && agent.traits.angle < 90 ? 8 : 4;
            if (route.scans++ < count) {
                if (config.activeGaze)
                    motion.gaze = (motion.heading * 2 + route.scans * (8 / count)) % 8;
                else {
                    motion.heading = (motion.heading + 1) % 4;
                    motion.gaze = -1;
                }
            } else {
                knowledge.reviewed(motion.at, clock);
                route.scans = 0;
                route.reason = Reason::NoFrontier;
            }
        }
        motion.readyAt = clock + (route.reason == Reason::Scan ? scanInterval : idleReviewInterval);
        agent.state = State::Waiting;
        return {};
    }
    if (world.alarm && agent.metrics.firstGoal < 0 && knowledge.recall(*target).landing)
        agent.metrics.firstGoal = clock;

    if (!knowledge.passable(*target, clock))
        return Fail(ErrorCode::InvalidState, "Неизвестная или недоступная цель.");
    const auto waitingPriority = uint32_t(std::min(1000, motion.blockedTicks) * 4 + agent.traits.selfishness);
    const auto tieBreak = deterministicRoll(config.seed, clock, int(agent.id)) % 256;
    return intents.Append({agent.id, *target, waitingPriority * 256 + tieBreak});
}

Status Simulation::collectIntents() {
    intents.Reset();
    for (int i = 0; i < people.GetSize(); ++i)
        if (auto result = collectIntent(people[i]); !result) return result;
    return {};
}

void Simulation::recordClaims() {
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
void Simulation::recordWaitingTime() {
    for (int i = 0; i < people.GetSize(); ++i) {
        auto& a = people[i];
        if (!world.alarm || a.metrics.evacuationTick >= 0) continue;
        if (a.state == State::Waiting || a.state == State::AtPad)
            ++a.metrics.waitTicks;
        if (a.navigation.reason == Reason::Scan) ++a.metrics.scanTicks;
        if (a.state == State::Exploring) ++a.metrics.exploreTicks;
        const bool stalled = clock - std::max(world.alarmAt, a.knowledge.lastProgress) >= 180;
        if (stalled && !a.metrics.stalled) {
            ++a.metrics.stalls;
            a.navigation.recoverUntil = clock + 64;
        }
        a.metrics.stalled = stalled;
    }
}

Status Simulation::tickOnce() {
    if (finished()) return {};
    if (auto s = applyEvents(); !s) return s;
    Movement movement{building, config, world, people, stats, clock, telemetry.IsEmpty() ? nullptr : &telemetry[0]};
    for (int i = 0; i < people.GetSize(); ++i)
        if (auto s = movement.advanceTransit(people[i]); !s) return s;
    if (observedAgent.agent >= 0) observedAgent.visit(people[observedAgent.agent].motion.at);
    serviceExits();
    if (auto s = collectIntents(); !s) return s;
    recordClaims();
    if (auto s = movement.resolveIntents(intents); !s)
        return s;
    recordWaitingTime();
    ++clock;
    return {};
}
} // namespace evac
