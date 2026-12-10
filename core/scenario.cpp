#include "scenario.hpp"
#include "GraphRandom.hpp"
#include <algorithm>

namespace evac {
Result<Scenario> Scenario::create(const Building& b, Config c, const DynamicArray<Event>& manual) {
    if (auto valid = validate(c); !valid)
        return std::unexpected(valid.error());
    if (c.map != b.map())
        return Fail(ErrorCode::InvalidArgument, "Конфигурация относится к другой карте.");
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
    if (config.hazards) {
        GraphRandom eventsRng(config.seed ^ 0x5ca11u);
        auto pick = eventsRng.Index(places.GetSize());
        if (!pick)
            return std::unexpected(pick.error());
        VertexId fire = places[*pick];
        for (auto e : {Event{config.alarmTick + 40, EventType::Smoke, fire},
                       Event{config.alarmTick + 60, EventType::Ignite, fire}})
            if (auto s = script.add(building, 0, e); !s)
                return s;
        DynamicArray<VertexId> doors;
        for (int i = 0; i < building.graph().VertexCount(); ++i)
            if (building.tile(VertexId(i)) == Tile::Door)
                if (auto s = doors.Append(VertexId(i)); !s)
                    return s;
        if (!doors.IsEmpty()) {
            auto door = eventsRng.Index(doors.GetSize());
            if (!door)
                return std::unexpected(door.error());
            if (auto s = script.add(building, 0, {config.alarmTick + 30, EventType::Block, doors[*door]}); !s)
                return s;
            if (auto s = script.add(building, 0, {config.alarmTick + 220, EventType::Unblock, doors[*door]}); !s)
                return s;
        }
    }
    return script.add(building, 0, {config.alarmTick, EventType::Alarm, {}});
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
