#include "core/scenario.hpp"
#include "core/generation.hpp"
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
    for (int i = 0; i < manual.GetSize(); ++i)
        if (auto s = scenario.script.add(b, 0, manual[i]); !s) return std::unexpected(s.error());
    return scenario;
}

Status Scenario::prepareArrivals() {
    auto arrivals = PrepareBfs(building.graph().VertexCount());
    if (!arrivals) return std::unexpected(arrivals.error());
    // Начинаем обход в ширину сразу от всех входов. Одного обхода хватит, чтобы
    // для любой стартовой точки восстановить кратчайший по числу шагов путь назад.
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
    const int steps = agent.traits.rememberedSteps;
    if (!steps || arrivalRoutes.IsEmpty()) return {};
    auto atEntrance = [&](VertexId v) { return building.cell(v).exitBoard; };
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
            // Разница этажей помогла восстановить номер стартового этажа. В самом
            // прогоне агент ещё никуда не поднимался и не спускался.
            agent.knowledge.level.relative = 0;
        }
        return agent.knowledge.recognizeExit(cursor);
    }
    return {};
}

Status Scenario::generateEvents(const DynamicArray<VertexId>& places) {
    if (auto result = script.add(building, 0, {config.alarmTick, EventType::Alarm, {}}); !result) return result;
    if (!config.hazards || !config.incidents.probability) return {};

    constexpr int typeCount = std::size(incidents);
    DynamicArray<VertexId> targets[typeCount];
    for (int i = 0; i < building.graph().VertexCount(); ++i) {
        const VertexId vertex(i);
        const auto& cell = building.cell(vertex);
        for (int type = 0; type < typeCount; ++type)
            if (incidents[type].accepts && incidents[type].accepts(cell))
                if (auto added = targets[type].Append(vertex); !added) return added;
    }

    GraphRandom rng(config.seed ^ 0x5ca11u);
    const auto& settings = config.incidents;
    bool firstIncident = true;
    for (int tick = config.alarmTick + settings.interval / 4; tick < config.limit; tick += settings.interval) {
        auto roll = rng.Index(100);
        if (!roll) return std::unexpected(roll.error());
        // При включённых происшествиях первый интервал даёт очаг пожара.
        // Со следующего интервала вероятность решает, случится ли что-то ещё.
        if (!firstIncident && *roll >= settings.probability) continue;
        const int choice = int((rng.Next() >> 16) % (typeCount - 1));
        const int type = firstIncident ? 0 : choice + 1;
        firstIncident = false;
        const auto& incident = incidents[type];
        const auto& eligible = incident.accepts ? targets[type] : places;
        if (eligible.IsEmpty()) continue;
        auto target = rng.Index(eligible.GetSize());
        if (!target) return std::unexpected(target.error());
        const int duration = settings.interval / 2 + settings.scale * 20;
        Event event{tick, incident.start, eligible[*target], uint8_t(settings.scale),
                    uint8_t(settings.intensity), duration};
        if (auto result = script.add(building, 0, event); !result) return result;
        if (incident.timed) {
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

static Traits sampleTraits(GraphRandom& rng, const Config& cfg, int id) {
    Traits traits;
    const auto& profiles = *cfg.profiles;
    int group = int((rng.Next() >> 8) % 100);
    while (group >= profiles[traits.profile].share) {
        group -= profiles[traits.profile].share;
        ++traits.profile;
    }
    const auto& profile = profiles[traits.profile];
    traits.knowsPlan = profile.knowsPlan;
    const auto roll = deterministicRoll(cfg.seed ^ 0x3d7ab91u, 0, id);
    traits.rememberedSteps = profile.minSteps + (roll >> 8) % (1u + profile.maxSteps - profile.minSteps);

    // Подбор скорости или дальности зрения может потребовать нескольких попыток.
    // Отдельные последовательности не дают этим попыткам изменить места и профили следующих людей.
    GraphRandom walking(deterministicRoll(rng.Next(), 1, id));
    GraphRandom sight(deterministicRoll(rng.Next(), 2, id));
    GraphRandom reading(deterministicRoll(rng.Next(), 3, id));
    const int speed = sample(walking, walkingSpeed) * cfg.speedPercent / 100;
    traits.speed = std::max(1, speed * profile.pace / 100);
    traits.radius = std::clamp((sample(sight, viewDistance) * cfg.vision + viewDistance.mean / 2) / viewDistance.mean,
                               1, maximumVision);
    traits.angle = std::clamp(sample(sight, viewAngle) + cfg.fov - viewAngle.mean, 45, 360);
    traits.recognition = sample(reading, recognitionPercent);
    traits.selfishness = int((rng.Next() >> 8) % 100) < cfg.selfish ? 75 + int(rng.Next() % 26) : int(rng.Next() % 50);
    const int costume = profile.uniform ? archetypes[int(cfg.map)].uniform : 0;
    traits.model = costume + int(rng.Next() >> 31);
    return traits;
}

Status Scenario::generatePopulation(DynamicArray<VertexId>& places) {
    if (auto s = roster.Resize(config.people); !s) return s;
    GraphRandom rng(config.seed ^ 0xba9ea3u);
    bool needsArrivals = false;
    for (int i = 0; i < config.people; ++i) {
        auto slot = rng.Index(places.GetSize() - i);
        if (!slot) return std::unexpected(slot.error());
        // Все места левее текущего уже заняты. Выбор из оставшейся части исключает совпадения.
        Swap(places[i], places[i + *slot]);
        const int heading = int(rng.Next() >> 30);
        roster[i] = {places[i], heading, sampleTraits(rng, config, i)};
        needsArrivals |= roster[i].traits.rememberedSteps > 0;
    }
    return needsArrivals ? prepareArrivals() : Status{};
}

Scenario::Scenario(const Building& b, Config c) : building(b), config(c) {}

const Building& Scenario::layout() const { return building; }

const Config& Scenario::settings() const { return config; }

const DynamicArray<Spawn>& Scenario::population() const { return roster; }

const EventSchedule& Scenario::schedule() const { return script; }
