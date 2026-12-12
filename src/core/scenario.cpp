#include "core/scenario.hpp"
#include "libs/GraphRandom.hpp"
#include <algorithm>
#include <cmath>

Result<Scenario> Scenario::create(Config config, const DynamicArray<Event>& manual) {
    if (auto valid = validate(config); !valid) return std::unexpected(valid.error());
    auto building = generate(config.map, config.seed);
    if (!building) return std::unexpected(building.error());
    return assemble(*building, config, manual);
}

Result<Scenario> Scenario::create(const Building& b, Config c, const DynamicArray<Event>& manual) {
    if (auto valid = validate(c); !valid)
        return std::unexpected(valid.error());
    if (c.map != b.map())
        return Fail(ErrorCode::InvalidArgument, "Конфигурация относится к другой карте.");
    return assemble(b, c, manual);
}

Result<Scenario> Scenario::assemble(const Building& b, Config c, const DynamicArray<Event>& manual) {
    Scenario scenario(b, c);
    DynamicArray<VertexId> places;
    for (int i = 0; i < b.graph().VertexCount(); ++i)
        if (b.tile(VertexId(i)) == Tile::Floor && b.floor(b.point(VertexId(i)).floor).supportsPopulation())
            if (auto s = places.Append(VertexId(i)); !s) return std::unexpected(s.error());
    if (places.GetSize() < c.people)
        return Fail(ErrorCode::InvalidArgument, "Недостаточно мест для спавна.");

    // События выбираются до перестановки мест, независимо от размера группы.
    if (auto s = scenario.generateEvents(places); !s) return std::unexpected(s.error());
    if (auto s = scenario.generatePopulation(places); !s) return std::unexpected(s.error());
    if (auto s = scenario.prepareArrivals(); !s) return std::unexpected(s.error());
    for (int i = 0; i < manual.GetSize(); ++i)
        if (auto s = scenario.script.add(b, 0, manual[i]); !s) return std::unexpected(s.error());
    return scenario;
}

Status Scenario::prepareArrivals() {
    bool hasVisitors = false;
    for (int i = 0; i < roster.GetSize(); ++i)
        hasVisitors |= roster[i].traits.familiarity == Familiarity::Visitor;
    if (!hasVisitors) return {};
    auto arrivals = PrepareBfs(building.graph().VertexCount());
    if (!arrivals) return std::unexpected(arrivals.error());
    int entrances = 0;
    for (int i = 0; i < building.cells().GetSize(); ++i) {
        const auto& cell = building.cells()[i];
        if (!cell.exitBoard) continue;
        arrivals->order[entrances++] = cell.vertex;
        arrivals->visited[cell.vertex.Index()] = true;
    }
    if (auto traced = TraverseBreadthFirst(building.graph(), *arrivals, entrances); !traced) return traced;
    arrivalRoutes = Move(arrivals->predecessor);
    return {};
}

Status Scenario::recallArrival(Agent& agent) const {
    if (agent.traits.familiarity != Familiarity::Visitor || arrivalRoutes.IsEmpty()) return {};
    const auto roll = deterministicRoll(config.seed ^ 0x3d7ab91u, 0, int(agent.id));
    auto atEntrance = [&](VertexId v) { return building.cell(building.point(v)).exitBoard; };
    // Воспоминание — непрерывный фрагмент фактически пройденного пути.
    // Бюджет зависит от человека и воспроизводится при том же seed.
    constexpr int minRememberedSteps = 18, extraRememberedSteps = 70;
    const int steps = minRememberedSteps + int((roll >> 8) % extraRememberedSteps);
    auto cursor = agent.motion.at;
    int knownLevels = 0;
    for (int i = 0; i < steps && !atEntrance(cursor); ++i) {
        const auto& previous = arrivalRoutes[cursor.Index()];
        if (auto noted = agent.knowledge.rememberArrival(previous.vertex); !noted) return noted;
        if (auto learned = agent.knowledge.learn(previous.edge); !learned) return learned;
        knownLevels += building.point(cursor).level() - building.point(previous.vertex).level();
        cursor = previous.vertex;
    }
    if (atEntrance(cursor)) {
        const auto* sign = building.landmark(building.point(cursor));
        if (sign && sign->street) {
            agent.knowledge.level.read(sign->number, true, LevelSource::Prior);
            agent.knowledge.level.crossed(knownLevels);
            agent.knowledge.level.relative = 0;
        }
        return agent.knowledge.recognizeExit(cursor);
    }
    return {};
}

Status Scenario::generateEvents(const DynamicArray<VertexId>& places) {
    if (auto result = script.add(building, 0, {config.alarmTick, EventType::Alarm, {}}); !result) return result;
    if (!config.hazards || !config.incidents.probability) return {};

    struct IncidentType { EventType start, recovery; };
    const IncidentType types[]{
        {EventType::Ignite, EventType::Ignite},
        {EventType::DarkenFloor, EventType::LightFloor},
        {EventType::Block, EventType::Unblock},
        {EventType::Smoke, EventType::Smoke},
        {EventType::RestrictZone, EventType::RestrictZone},
        {EventType::CloseStairs, EventType::OpenStairs},
        {EventType::AddObstacle, EventType::RemoveObstacle},
        {EventType::DisableExitBoard, EventType::EnableExitBoard},
        {EventType::CloseExit, EventType::OpenExit},
    };
    constexpr int typeCount = sizeof(types) / sizeof(types[0]);
    constexpr int extraFireChoices = 4;
    DynamicArray<VertexId> targets[typeCount];
    for (int i = 0; i < building.graph().VertexCount(); ++i) {
        const VertexId vertex(i);
        const auto& cell = building.cell(building.point(vertex));
        for (int type : {2, 5, 7, 8})
            if (validateTarget(types[type].start, cell))
                if (auto added = targets[type].Append(vertex); !added) return added;
    }

    GraphRandom rng(config.seed ^ 0x5ca11u);
    const auto& settings = config.incidents;
    bool firstIncident = true;
    for (int tick = config.alarmTick + settings.interval / 4; tick < config.limit; tick += settings.interval) {
        auto roll = rng.Index(100);
        if (!roll) return std::unexpected(roll.error());
        if (*roll >= settings.probability) continue;
        auto choice = rng.Index(typeCount + extraFireChoices);
        if (!choice) return std::unexpected(choice.error());
        const int type = firstIncident || *choice >= typeCount ? 0 : *choice;
        firstIncident = false;
        const bool usesDedicatedTargets = type == 2 || type == 5 || type == 7 || type == 8;
        const auto& eligible = usesDedicatedTargets ? targets[type] : places;
        if (eligible.IsEmpty()) continue;
        auto target = rng.Index(eligible.GetSize());
        if (!target) return std::unexpected(target.error());
        const auto incident = types[type];
        const int duration = settings.interval / 2 + settings.scale * 20;
        Event event{tick, incident.start, eligible[*target], uint8_t(settings.scale),
                    uint8_t(settings.intensity), duration};
        if (auto result = script.add(building, 0, event); !result) return result;
        if (incident.recovery != incident.start) {
            event.tick += duration;
            event.type = incident.recovery;
            if (auto result = script.add(building, 0, event); !result) return result;
        }
    }
    return {};
}

// Метод Марсальи. Отбрасываем хвосты, чтобы на границах не возникали пики.
static int sample(GraphRandom& rng, Distribution profile) {
    auto coordinate = [&] { return double(rng.Next()) / 2147483648. - 1.; };
    for (;;) {
        const double x = coordinate(), y = coordinate(), r = x * x + y * y;
        if (r <= 0. || r >= 1.) continue;
        const double value = profile.mean + profile.deviation * x * std::sqrt(-2. * std::log(r) / r);
        if (value >= profile.minimum && value <= profile.maximum) return int(std::round(value));
    }
}

static void sampleTraits(Traits& traits, GraphRandom& roster, const Config& cfg, int id) {
    // Фиксированный расход основной последовательности сохраняет спавны и роли.
    GraphRandom walking(deterministicRoll(roster.Next(), 1, id));
    GraphRandom sight(deterministicRoll(roster.Next(), 2, id));
    GraphRandom reading(deterministicRoll(roster.Next(), 3, id));
    traits.speed = sample(walking, walkingSpeed) * cfg.speedPercent / 100;
    traits.radius = std::clamp((sample(sight, viewDistance) * cfg.vision + viewDistance.mean / 2) / viewDistance.mean,
                               1, maximumVision);
    traits.angle = std::clamp(sample(sight, viewAngle) + cfg.fov - viewAngle.mean, 45, 360);
    traits.recognition = sample(reading, recognitionPercent);
}

Status Scenario::generatePopulation(DynamicArray<VertexId>& places) {
    if (auto s = roster.Resize(config.people); !s) return s;
    GraphRandom rng(config.seed ^ 0xba9ea3u);
    for (int i = 0; i < config.people; ++i) {
        auto slot = rng.Index(places.GetSize() - i);
        if (!slot)
            return std::unexpected(slot.error());
        Swap(places[i], places[i + *slot]);
        auto& a = roster[i];
        a.at = places[i];
        a.heading = int(rng.Next() >> 30);
        int group = int((rng.Next() >> 8) % 100);
        a.traits.familiarity = group < config.employees                     ? Familiarity::Employee
                               : group < config.employees + config.visitors ? Familiarity::Visitor
                                                                            : Familiarity::Stranger;
        sampleTraits(a.traits, rng, config, i);
        a.traits.selfishness =
            int((rng.Next() >> 8) % 100) < config.selfish ? 75 + int(rng.Next() % 26) : int(rng.Next() % 50);
        int costume = a.traits.familiarity == Familiarity::Employee ? 2 + 2 * int(config.map) : 0;
        a.traits.model = costume + int(rng.Next() >> 31);
    }
    return {};
}

Scenario::Scenario(const Building& b, Config c) : building(b), config(c) {}

const Building& Scenario::layout() const { return building; }

const Config& Scenario::settings() const { return config; }

const DynamicArray<Spawn>& Scenario::population() const { return roster; }

const EventSchedule& Scenario::schedule() const { return script; }
