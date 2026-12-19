#include "core/simulation.hpp"
#include "core/perception.hpp"
#include <algorithm>
#include <bit>
#include <cassert>
#include <iterator>

constexpr int flightPeriod = 300, arrivalDelay = 120, departureDelay = 200;
constexpr int reactionTicks = 20, scanInterval = 3, idleReviewInterval = 6;
constexpr int maxPadWait = flightPeriod + departureDelay - arrivalDelay;

static int walkingGaze(const Agent& agent, bool evacuating, unsigned seed, int tick) {
    const auto& motion = agent.motion;
    const auto& route = agent.navigation;
    const int forward = motion.heading * 2;
    const auto here = agent.knowledge.recall(motion.at);
    // Повернув взгляд на 45°, агент видит и боковой проход, и клетку прямо перед собой.
    if (evacuating && here.circulation() && agent.traits.angle >= 90) {
        const auto unseen = here.unseenDirections();
        const bool right = unseen & (1u << ((motion.heading + 1) % 4));
        const bool left = unseen & (1u << ((motion.heading + 3) % 4));
        if (right || left) {
            const bool lookRight = right && (!left || route.steps % 2);
            return (forward + (lookRight ? 1 : 7)) % 8;
        }
    }
    if (!route.glance) return motion.gaze;
    const bool right = deterministicRoll(seed ^ 0x36851u, tick, int(agent.id)) % 2;
    return (forward + (right ? 2 : 6)) % 8;
}

static void turnToInspect(Agent& agent, int tick) {
    auto& motion = agent.motion;
    auto& route = agent.navigation;
    auto& knowledge = agent.knowledge;
    const auto unseen = knowledge.recall(motion.at).unseenDirections();
    ++route.scans;
    // Даже если дым мешает проверить все стороны, агент не должен бесконечно крутиться на месте.
    if (unseen && route.scans <= 4) {
        motion.gaze = 2 * std::countr_zero(unseen);
        return;
    }
    knowledge.reviewed(motion.at, tick);
    route.scans = 0;
    route.reason = Reason::ScanComplete;
}
Result<Simulation> Simulation::create(const Building& b, Config c) {
    auto scenario = Scenario::create(b, c);
    if (!scenario) return std::unexpected(scenario.error());
    return create(*scenario);
}

Result<Simulation> Simulation::create(const Scenario& scenario) {
    if (scenario.settings().people != scenario.population().GetSize())
        return Fail(ErrorCode::InvalidState, "Население сценария недоступно.");
    Simulation sim(scenario.layout(), scenario.settings());
    if (auto init = sim.prepare(scenario); !init) return std::unexpected(init.error());
    return sim;
}

Status Simulation::prepare(const Scenario& scenario) {
    search.profile = config.profileSearch;
    if (auto s = world.initialize(building); !s) return s;
    if (auto s = people.Resize(config.people); !s) return s;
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
        if (auto s = observe(building, world.cells, people[i], 0, config); !s) return s;
    return {};
}

Status Simulation::schedule(Event e) {
    return runStatus ? events.add(building, clock, e) : runStatus;
}
Status Simulation::enableTelemetry() {
    if (telemetryStart >= 0) return {};
    if (auto result = telemetry.Resize(building.graph().VertexCount()); !result) return result;
    telemetryStart = clock;
    return {};
}

Status Simulation::watchAgent(int id) {
    if (id < -1 || id >= people.GetSize()) return Fail(ErrorCode::OutOfRange, "Неизвестный агент.");
    auto& observedAgent = search.trace;
    if (id == observedAgent.agent) return {};
    observedAgent.select(id);
    if (id < 0) return {};

    const auto& agent = people[id];
    const auto& route = agent.navigation;
    // Показываем след сразу после выбора агента. До включения инспектора доступны
    // лишь последние шаги из короткой памяти маршрута.
    const unsigned capacity = std::size(route.recent);
    if (route.steps == 1) observedAgent.visit(agent.motion.previous);
    for (unsigned remaining = std::min(route.steps, capacity); remaining; --remaining)
        observedAgent.visit(route.recent[(route.steps - remaining) % capacity]);
    observedAgent.visit(agent.motion.at);
    return {};
}

void Simulation::evacuate(Agent& a) {
    assert(a.metrics.evacuationTick < 0 && !a.moving());
    world.cells[a.motion.at.Index()].occupant.reset();
    if (a.cognition.intent.kind == Goal::Exit) {
        a.cognition.outcome = Outcome::Reached;
        a.cognition.intent.progress = clock;
    }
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
        // Кто уже идёт, закончит начатый шаг. Остальные реагируют с разной задержкой,
        // чтобы вся группа не стартовала в один такт.
        const auto reaction = deterministicRoll(config.seed ^ 0x7aff1e0u, 0, i) % reactionTicks;
        agent.motion.readyAt = clock + (agent.moving() ? 0 : int(reaction));
        agent.navigation.nextGoalSearch = clock;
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

Status Simulation::departHelicopter() {
    if (!world.helicopter) return {};
    DynamicArray<Agent*> queue;
    for (int i = 0; i < people.GetSize(); ++i) {
        auto& agent = people[i];
        if (agent.state == State::AtPad && !impassable(world.cells[agent.motion.at.Index()]))
            if (auto added = queue.Append(&agent); !added) return added;
    }
    // На посадку первыми идут те, кто раньше пришёл на площадку. Номер агента решает
    // только при одновременном прибытии.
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
        world.helicopter = true;
        world.passengers = 0;
        return {};
    case EventType::Departure:
        return departHelicopter();
    default:
        return applyHazard(building, world, events, event);
    }
}
Status Simulation::step() {
    if (runStatus) runStatus = tickOnce();
    return runStatus;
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
            if (!agent.knowledge.recall(at).pad) return;
            if (agent.state != State::AtPad) agent.motion.padArrivalTick = clock;
            if (clock - agent.motion.padArrivalTick < maxPadWait) {
                agent.navigation.reason = Reason::WaitForFlight;
                agent.state = State::AtPad;
                return;
            }
        }
    }
    if (agent.state == State::AtPad) {
        // После долгого ожидания или закрытия площадки даём агенту один период между
        // рейсами на поиск другого пути, иначе он сразу встанет в ту же очередь.
        agent.motion.padRetryAfter = clock + flightPeriod;
        agent.navigation.clear();
        agent.state = State::Waiting;
    }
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

Status Simulation::observeBeforeStep(Agent& agent) {
    const auto& knowledge = agent.knowledge;
    auto& motion = agent.motion;
    const bool arrived = knowledge.visitedAt(motion.at) == clock;
    auto& glance = agent.navigation.glance;
    // После шага или взгляда в сторону нужен свежий обзор. На месте можно реже
    // проверять те же лучи, даже если агент каждый такт пытается пройти.
    if (!arrived && !glance && clock - knowledge.lastObservationTick < 3) return {};
    if ((arrived || glance) && !knowledge.knowsPlan())
        motion.gaze = walkingGaze(agent, arrived && world.alarm, config.seed, clock);
    glance = false;
    const auto floor = building.point(motion.at).level();
    return observe(building, world.cells, agent, clock, config, world.darkFloors[floor]);
}

Status Simulation::collectIntent(Agent& agent) {
    if (agent.metrics.evacuationTick >= 0 || agent.moving() || agent.state == State::AtPad) return {};
    if (clock < agent.motion.readyAt) {
        updateRestingState(agent);
        return {};
    }

    if (auto seen = observeBeforeStep(agent); !seen) return seen;
    if (auto plan = planRoute(agent, world.alarm, clock, stats, search, config.strategy); !plan) return plan;

    auto& motion = agent.motion;
    const auto target = agent.navigation.next();
    if (!target) {
        auto& route = agent.navigation;
        if (route.reason == Reason::Scan) turnToInspect(agent, clock);
        motion.readyAt = clock + (route.reason == Reason::Scan ? scanInterval : idleReviewInterval);
        agent.state = State::Waiting;
        return {};
    }

    if (!agent.knowledge.passable(*target, clock))
        return Fail(ErrorCode::InvalidState, "Неизвестная или недоступная цель.");
    // С каждым тактом ожидания растёт шанс пройти раньше более напористого соседа.
    // Жребий занимает младший байт и не может перевесить разницу в приоритете.
    const auto waitingPriority = uint32_t(std::min(1000, motion.blockedTicks) * 4 + agent.traits.selfishness);
    const auto tieBreak = deterministicRoll(config.seed, clock, int(agent.id)) % 256;
    return intents.Append({agent.id, *target, waitingPriority * 256 + tieBreak});
}

void Simulation::recordWaitingTime() {
    if (!world.alarm) return;
    for (int i = 0; i < people.GetSize(); ++i) {
        auto& a = people[i];
        if (a.metrics.evacuationTick >= 0) continue;
        if (a.state == State::Waiting || a.state == State::AtPad)
            ++a.metrics.waitTicks;
        if (a.navigation.reason == Reason::Scan) ++a.metrics.scanTicks;
    }
}

Status Simulation::tickOnce() {
    if (finished()) return {};
    // События происходят до завершения шагов. Если вертолёт улетает в этот такт,
    // агент, который только заканчивает шаг на площадку, уже не успеет на рейс.
    while (auto event = events.takeDue(clock))
        if (auto result = applyEvent(*event); !result) return result;
    Movement movement{building, config, world, people, stats, clock, telemetry.IsEmpty() ? nullptr : &telemetry[0]};
    for (int i = 0; i < people.GetSize(); ++i)
        if (auto s = movement.advanceTransit(people[i]); !s) return s;
    if (search.trace.agent >= 0) search.trace.visit(people[search.trace.agent].motion.at);
    // Все выходы освобождаются до того, как агенты увидят занятость.
    for (int i = 0; i < people.GetSize(); ++i) serviceExit(people[i]);
    // Сначала собираем все заявки по одной картине занятости. Если сразу раздавать
    // места, результат наблюдения зависел бы от индекса агента в массиве.
    intents.Reset();
    for (int i = 0; i < people.GetSize(); ++i)
        if (auto s = collectIntent(people[i]); !s) return s;
    if (auto s = movement.resolveIntents(intents); !s) return s;
    recordWaitingTime();
    ++clock;
    return {};
}

Simulation::Simulation(const Building& b, Config c) : building(b), config(c) {}

const DynamicArray<CellTelemetry>& Simulation::cellTelemetry() const { return telemetry; }

const AgentTrace& Simulation::agentTrace() const { return search.trace; }

int Simulation::telemetrySince() const { return telemetryStart; }

const Status& Simulation::status() const { return runStatus; }
bool Simulation::finished() const { return clock >= config.limit || evacuated == people.GetSize(); }

int Simulation::tick() const { return clock; }

int Simulation::rescued() const { return evacuated; }

int Simulation::pendingIndex() const { return events.pendingIndex(); }
const DynamicArray<Event>& Simulation::script() const { return events.entries(); }

const DynamicArray<Agent>& Simulation::agents() const { return people; }

const WorldState& Simulation::state() const { return world; }

const Counters& Simulation::counters() const { return stats; }

const Building& Simulation::layout() const { return building; }

const Config& Simulation::settings() const { return config; }
