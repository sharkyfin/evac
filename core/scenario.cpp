#include "scenario.hpp"
#include "GraphRandom.hpp"
#include <algorithm>

namespace evac {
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
        if (b.tile(VertexId(i)) == Tile::Floor)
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
        {EventType::DisableSign, EventType::EnableSign},
        {EventType::CloseExit, EventType::OpenExit},
    };
    constexpr int typeCount = sizeof(types) / sizeof(types[0]);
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
        auto choice = rng.Index(typeCount);
        if (!choice) return std::unexpected(choice.error());
        const int type = firstIncident ? 0 : *choice;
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
        a.traits.speed = (70 + int((rng.Next() >> 8) % 131)) * config.speedPercent / 100;
        a.traits.radius = std::max(1, config.vision - int(rng.Next() >> 31));
        int angleVariation = int(rng.Next() % 11);
        a.traits.angle = config.fov == 360 ? 360 : std::max(45, config.fov - angleVariation);
        a.traits.selfishness =
            int((rng.Next() >> 8) % 100) < config.selfish ? 75 + int(rng.Next() % 26) : int(rng.Next() % 50);
        int costume = a.traits.familiarity == Familiarity::Employee ? 2 + 2 * int(config.map) : 0;
        a.traits.model = costume + int(rng.Next() >> 31);
    }
    return {};
}
} // namespace evac
