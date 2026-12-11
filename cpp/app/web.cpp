#include "app/experiment.hpp"
#include "core/perception.hpp"
#include <emscripten/bind.h>
#include <emscripten/heap.h>
#include <algorithm>
#include <new>
#include <climits>
using emscripten::val;
static val answer(val value) {
    auto o = val::object();
    o.set("ok", true);
    o.set("value", value);
    return o;
}
static val failure(Error error) {
    auto o = val::object();
    o.set("ok", false);
    o.set("code", int(error.code));
    o.set("message", val(error.message));
    return o;
}
constexpr Error missingScene{ErrorCode::InvalidState, "Сначала создайте сцену."};

static val point(Point p) {
    auto v = val::array();
    v.set(0, p.x);
    v.set(1, p.y);
    v.set(2, p.level());
    return v;
}
struct Run {
    std::optional<Simulation> sim;
    double cpu{};
    DynamicArray<double> snapshot;
    DynamicArray<int> floorCounts;
};
constexpr int peopleStride = 11;

static int writeAgentPose(double* row, int id, const Agent& agent, const Building& layout) {
    const auto& transit = agent.motion.transit;
    const Point from = layout.point(agent.motion.at);
    const Point to = transit ? layout.point(transit->target) : from;
    const double progress = transit ? 1. - double(transit->remaining) / transit->duration : 0.;
    const double elevation = layout.elevation(from) + (layout.elevation(to) - layout.elevation(from)) * progress;
    const bool onFlight = layout.cell(from).tile == Tile::Flight || layout.cell(to).tile == Tile::Flight;
    const int lowerFloor = std::min(from.level(), to.level());
    const double pose[peopleStride]{
        double(id), from.x + (to.x - from.x) * progress, from.y + (to.y - from.y) * progress, elevation,
        double(agent.motion.heading), double(int(agent.state)), double(agent.traits.model), double(agent.traits.speed),
        double(agent.moving()), double(lowerFloor), double(onFlight ? lowerFloor + 1 : lowerFloor)
    };
    for (int column = 0; column < peopleStride; ++column)
        row[column] = pose[column];
    return lowerFloor;
}

static Status packActiveAgents(Run& run, int active) {
    const auto& sim = *run.sim;
    if (active > INT_MAX / peopleStride) return Fail(ErrorCode::Overflow, "Снимок слишком велик.");
    if (auto sized = run.snapshot.Resize(active * peopleStride); !sized) return sized;
    run.floorCounts.Reset();
    if (auto sized = run.floorCounts.Resize(sim.layout().floors()); !sized) return sized;

    int row = 0;
    for (int id = 0; id < sim.agents().GetSize(); ++id) {
        const auto& agent = sim.agents()[id];
        if (agent.metrics.evacuationTick >= 0) continue;
        const int floor = writeAgentPose(&run.snapshot[row], id, agent, sim.layout());
        ++run.floorCounts[floor];
        row += peopleStride;
    }
    return {};
}

static val collectHazards(const Simulation& sim) {
    auto hazards = val::array();
    const auto& state = sim.state();
    for (int i = 0; i < state.affected.GetSize(); ++i) {
        const VertexId vertex = state.affected[i];
        const auto& cell = state.cells[vertex.Index()];
        if (!(cell.fire || cell.closed || cell.smoke || cell.obstacle || cell.restrictedUntil || cell.exitBoardOff)) continue;
        auto hazard = point(sim.layout().point(vertex));
        hazard.set(3, cell.fire ? 2 : cell.closed ? 1 : cell.obstacle ? 4 : cell.restrictedUntil ? 5 : cell.smoke ? 3 : 0);
        hazard.set(4, int(cell.smoke));
        hazard.set(5, cell.exitBoardOff);
        hazards.call<void>("push", hazard);
    }
    return hazards;
}

static void writeRunMetrics(val& snapshot, const Simulation& sim, const Metrics& metrics) {
    snapshot.set("fraction", double(metrics.evacuated) / sim.settings().people);
    snapshot.set("alarm", sim.state().alarm);
    snapshot.set("helicopter", sim.state().helicopter);
    snapshot.set("passengers", sim.state().passengers);
    snapshot.set("capacity", sim.settings().capacity);
    snapshot.set("evacuated", metrics.evacuated);
    snapshot.set("total", sim.settings().people);
    snapshot.set("moving", metrics.moving);
    snapshot.set("waiting", metrics.waiting);
    snapshot.set("stranded", metrics.stranded);
    snapshot.set("complete", sim.finished());
    snapshot.set("conflicts", double(sim.counters().conflicts));
    snapshot.set("pushes", double(sim.counters().pushes));
}

static void writeDecision(val& o, const Simulation& sim, const Agent& a) {
    const auto& c = a.cognition;
    o.set("intent", int(c.intent.kind));
    o.set("since", c.intent.since);
    o.set("utility", c.intent.score);
    o.set("outcome", int(c.outcome));
    o.set("cause", int(c.cause));
    o.set("progress", c.intent.progress);
    o.set("loops", c.loops);
    if (a.knowledge.knows(c.intent.key.at)) o.set("target", c.intent.key.at.Index());
    if (const auto* b = c.branches.find(c.intent.key)) {
        o.set("branch", int(b->state));
        o.set("attempts", b->attempts);
        o.set("gained", b->gained);
    }
    const auto& trace = sim.agentTrace();
    auto alternatives = val::array();
    if (trace.agent == int(a.id)) {
        for (int i = 0; i < trace.choiceCount; ++i) {
            const auto& candidate = trace.choices[i];
            const auto& u = candidate.value;
            auto row = val::array();
            int col = 0;
            for (int value : {int(candidate.kind), candidate.key.at.Index(), u.score(), candidate.age,
                              u.evidence, u.gain, u.floor, u.novelty, u.travel, u.risk, u.queue, u.stale, u.failure, u.change})
                row.set(col++, value);
            alternatives.set(i, row);
        }
    }
    o.set("choices", alternatives);
}

class Session {
    Run run;
    bool paused{true};
    std::optional<Error> fault;

    const Building* layout() const {
        return run.sim ? &run.sim->layout() : nullptr;
    }
    Status advance(int ticks) {
        if (fault) return std::unexpected(*fault);
        auto result = advanceTimed(*run.sim, ticks, run.cpu);
        if (!result) {
            paused = true;
            fault = result.error();
        }
        return result;
    }
    Status schedule(Event event) {
        if (!run.sim) return std::unexpected(missingScene);
        if (fault) return std::unexpected(*fault);
        if (run.sim->finished()) return Fail(ErrorCode::InvalidState, "Прогон завершён.");
        event.tick += run.sim->tick();
        return run.sim->schedule(event);
    }

public:
    val viewSettings() const {
        auto settings = val::object();
        settings.set("vision", viewDistance.mean);
        settings.set("fov", viewAngle.mean);
        settings.set("maximumVision", maximumVision);
        auto options = val::array();
        for (const auto& strategy : strategies) {
            auto item = val::object();
            item.set("key", val(strategy.key));
            item.set("label", val(strategy.id == Strategy::Reactive ? "Reactive Greedy" : strategy.name));
            options.call<void>("push", item);
            if (strategy.id == Config{}.strategy) settings.set("strategy", val(strategy.key));
        }
        settings.set("strategies", options);
        return settings;
    }
    // До успешного создания нового прогона сохраняем открытую сцену.
    val reset(int map, int people, int seed, int workers, int visitors, int selfish, int vision,
              int fov, bool hazards, int limit, int capacity, int speedPercent,
              int probability, int interval, int intensity, int scale, const std::string& algorithm) {
        if (seed < 0) return failure({ErrorCode::InvalidArgument, "Проверьте seed."});
        auto strategy = parseStrategy(algorithm);
        if (!strategy) return failure(strategy.error());
        Config config;
        config.strategy = *strategy;
        config.map = Map(map);
        config.incidents = {probability, interval, intensity, scale};
        config.seed = uint32_t(seed);
        config.people = people;
        config.employees = workers;
        config.visitors = visitors;
        config.selfish = selfish;
        config.vision = vision;
        config.fov = fov;
        config.hazards = hazards;
        config.limit = limit;
        config.capacity = capacity;
        config.speedPercent = speedPercent;
        auto scenario = Scenario::create(config);
        if (!scenario) return failure(scenario.error());

        auto sim = Simulation::create(*scenario);
        if (!sim) return failure(sim.error());
        run.sim.emplace(Move(*sim));
        run.cpu = 0;
        paused = true;
        fault.reset();
        return answer(val(true));
    }
    val play(bool active) {
        if (!layout()) return failure(missingScene);
        if (fault && active) return failure(*fault);
        paused = !active;
        return answer(val(active));
    }
    val step(int ticks) {
        if (!layout()) return failure(missingScene);
        if (ticks < 0 || ticks > 36000) return failure({ErrorCode::OutOfRange, "Недопустимый шаг."});
        if (fault) return failure(*fault);
        if (!paused)
            if (auto result = advance(ticks); !result) return failure(result.error());
        return answer(val(true));
    }
    val singleStep() {
        if (!layout()) return failure(missingScene);
        paused = true;
        auto result = advance(1);
        return result ? answer(val(true)) : failure(result.error());
    }
    val alarm() {
        auto result = schedule({0, EventType::Alarm, {}});
        return result ? answer(val(true)) : failure(result.error());
    }
    val incident(int type, int vertex, int strength, int scale, int duration, int delay) {
        if (strength < 1 || strength > 3 || scale < 1 || scale > 5 || delay < 0 || delay > 36000)
            return failure({ErrorCode::InvalidArgument, "Проверьте параметры происшествия."});
        auto result = schedule({delay, EventType(type), VertexId(vertex), uint8_t(scale), uint8_t(strength), duration});
        return result ? answer(val(true)) : failure(result.error());
    }
    val eventTargets(int type, int floor) const {
        const auto* building = layout();
        if (!building) return failure(missingScene);
        if (floor < 0 || floor >= building->floors())
            return failure({ErrorCode::OutOfRange, "Неизвестный этаж."});
        if (type < int(EventType::Alarm) || type > int(EventType::ReleaseZone))
            return failure({ErrorCode::InvalidArgument, "Неизвестный тип происшествия."});
        auto targets = val::array();
        for (int y = 0; y < building->height(); ++y)
            for (int x = 0; x < building->width(); ++x) {
                const auto& cell = building->cell({x, y, floor});
                if (!validateTarget(EventType(type), cell)) continue;
                auto row = val::array();
                row.set(0, cell.vertex.Index());
                row.set(1, x);
                row.set(2, y);
                targets.call<void>("push", row);
            }
        return answer(targets);
    }
    val geometry() const {
        const auto* building = layout();
        if (!building) return failure(missingScene);
        const auto& b = *building;
        auto o = val::object(), exitBoards = val::array(), wells = val::array(), levels = val::array();
        DynamicArray<uint8_t> tiles, rises;
        DynamicArray<uint32_t> edges;
        if (b.graph().EdgeCount() > INT_MAX / 2)
            return failure({ErrorCode::Overflow, "Слишком много рёбер для снимка."});
        if (auto s = tiles.Resize(b.cells().GetSize()); !s) return failure(s.error());
        if (auto s = rises.Resize(b.cells().GetSize()); !s) return failure(s.error());
        if (auto s = edges.Resize(2 * b.graph().EdgeCount()); !s) return failure(s.error());
        o.set("width", b.width());
        o.set("schema", 2);
        o.set("generation", b.generation());
        o.set("seed", b.generationSeed());
        o.set("topology", std::to_string(b.topologyHash()));
        o.set("cellMetres", horizontalLength / 10.);
        o.set("height", b.height());
        o.set("floors", b.floors());
        o.set("map", int(b.map()));
        for (int i = 0; i < b.cells().GetSize(); ++i) {
            tiles[i] = uint8_t(b.cells()[i].tile);
            rises[i] = uint8_t(b.cells()[i].rise);
            if (b.cells()[i].exitBoard) exitBoards.call<void>("push", i);
        }
        auto s = b.graph().ForEachEdge([&](EdgeId e, VertexId a, VertexId z) -> Status {
            edges[e.Index() * 2] = uint32_t(b.index(b.point(a)));
            edges[e.Index() * 2 + 1] = uint32_t(b.index(b.point(z)));
            return {};
        });
        if (!s)
            return failure(s.error());
        auto copy = [](const auto& data) {
            return data.IsEmpty() ? val::array()
                : val(emscripten::typed_memory_view(data.GetSize(), &data[0])).call<val>("slice");
        };
        o.set("tiles", copy(tiles));
        o.set("edges", copy(edges));
        for (int i = 0; i < b.wells().GetSize(); ++i) {
            const auto& well = b.wells()[i];
            auto v = val::array();
            v.set(0, well.x);
            v.set(1, well.y);
            v.set(2, well.direction);
            v.set(3, well.firstFloor);
            v.set(4, well.lastFloor);
            wells.set(i, v);
        }
        o.set("wells", wells);
        o.set("rises", copy(rises));
        o.set("exitBoards", exitBoards);
        for (int i = 0; i < b.floors(); ++i) {
            const auto& floor = b.floor(FloorId(i));
            auto v = val::object();
            v.set("number", floor.number);
            v.set("height", floor.height);
            v.set("role", int(floor.role));
            v.set("left", floor.left);
            v.set("top", floor.top);
            v.set("right", floor.right);
            v.set("bottom", floor.bottom);
            levels.set(i, v);
        }
        o.set("levels", levels);
        auto rooms = val::array(), portals = val::array(), fixtures = val::array(), landmarks = val::array();
        for (int i = 0; i < b.rooms().GetSize(); ++i) {
            const auto& room = b.rooms()[i];
            auto row = val::object();
            row.set("floor", int(room.floor));
            row.set("kind", int(room.kind));
            row.set("left", room.area.left); row.set("top", room.area.top);
            row.set("right", room.area.right); row.set("bottom", room.area.bottom);
            rooms.set(i, row);
        }
        for (int i = 0; i < b.portals().GetSize(); ++i) {
            const auto& door = b.portals()[i];
            auto row = val::object();
            row.set("at", point(door.at));
            row.set("room", door.room);
            row.set("corridor", door.corridor);
            row.set("facing", door.at.x < b.rooms()[door.room].area.left ? 0 : 2);
            portals.set(i, row);
        }
        for (int i = 0; i < b.fixtures().GetSize(); ++i) {
            const auto& item = b.fixtures()[i];
            auto row = val::object();
            row.set("at", point(item.at)); row.set("room", item.room);
            row.set("tile", int(item.tile)); row.set("width", item.width); row.set("facing", item.facing);
            fixtures.set(i, row);
        }
        for (int i = 0; i < b.landmarks().GetSize(); ++i) {
            const auto& sign = b.landmarks()[i];
            auto row = val::object();
            row.set("at", point(sign.at)); row.set("kind", int(sign.kind));
            row.set("number", sign.number); row.set("facing", sign.facing); row.set("street", sign.street);
            if (sign.streetReference) row.set("streetReference", *sign.streetReference);
            landmarks.set(i, row);
        }
        o.set("rooms", rooms); o.set("portals", portals);
        o.set("fixtures", fixtures); o.set("landmarks", landmarks);
        o.set("risers", Stairwell::risers);
        o.set("stairRun", Stairwell::run);
        o.set("floorHeight", Stairwell::floorHeight);
        return answer(o);
    }
    double memoryBytes() const { return double(emscripten_get_heap_size()); }
    val watch(int id) {
        if (!run.sim) return failure(missingScene);
        if (auto result = run.sim->watchAgent(id); !result) return failure(result.error());
        return answer(val(true));
    }
    val layers(int floor) {
        if (!run.sim) return failure(missingScene);
        auto& sim = *run.sim;
        const auto* building = &sim.layout();
        if (floor < 0 || floor >= building->floors())
            return failure({ErrorCode::OutOfRange, "Неизвестный этаж."});
        if (auto enabled = sim.enableTelemetry(); !enabled) return failure(enabled.error());
        auto rows = val::array(), exits = val::array(), result = val::object();
        for (int y = 0; y < building->height(); ++y)
            for (int x = 0; x < building->width(); ++x) {
                const auto& cell = building->cell({x, y, floor});
                if (solid(cell.tile)) continue;
                const auto data = sim.cellTelemetry()[cell.vertex.Index()];
                const bool exit = cell.tile == Tile::Exit || cell.tile == Tile::Pad;
                if (!exit && !data.visits && !data.conflicts) continue;
                auto row = val::array();
                row.set(0, x);
                row.set(1, y);
                row.set(2, data.visits);
                row.set(3, data.conflicts);
                row.set(4, data.evacuated);
                row.set(5, impassable(sim.state().cells[cell.vertex.Index()]));
                if (exit) exits.call<void>("push", row);
                if (data.visits || data.conflicts) rows.call<void>("push", row);
            }
        result.set("cells", rows);
        result.set("exits", exits);
        result.set("since", sim.telemetrySince());
        return answer(result);
    }
    val incidentLog() const {
        if (!run.sim) return failure(missingScene);
        const auto& sim = *run.sim;
        const auto& script = sim.script();
        auto rows = val::array();
        int firstPending = 0;
        while (firstPending < script.GetSize() && script[firstPending].tick < sim.tick()) ++firstPending;
        const int first = std::max(0, firstPending - 100);
        const int last = std::min(script.GetSize(), firstPending + 50);
        for (int i = first; i < last; ++i) {
            const auto& event = script[i];
            auto row = val::array();
            row.set(0, event.tick);
            row.set(1, int(event.type));
            row.set(2, (event.type == EventType::Alarm || event.type == EventType::Arrival ||
                        event.type == EventType::Departure) ? -1 : event.target.Index());
            row.set(3, event.tick < sim.tick());
            rows.call<void>("push", row);
        }
        return answer(rows);
    }
    val snapshot() {
        if (!run.sim) return failure(missingScene);
        const auto& sim = *run.sim;
        const auto metrics = measure(sim);
        if (auto packed = packActiveAgents(run, metrics.active); !packed)
            return failure(packed.error());

        // slice копирует снимок в JS до следующего вызова и возможного роста памяти WASM.
        const auto& data = run.snapshot;
        auto people = data.IsEmpty()
            ? val::global("Float64Array").new_(0)
            : val(emscripten::typed_memory_view(data.GetSize(), &data[0])).call<val>("slice");
        auto floors = val::array();
        for (int i = 0; i < run.floorCounts.GetSize(); ++i)
            floors.set(i, run.floorCounts[i]);
        auto result = val::object();
        result.set("people", people);
        result.set("peopleStride", peopleStride);
        result.set("hazards", collectHazards(sim));
        auto dark = val::array();
        for (int i = 0; i < sim.state().darkFloors.GetSize(); ++i) dark.set(i, sim.state().darkFloors[i]);
        result.set("dark", dark);
        result.set("floors", floors);
        result.set("tick", sim.tick());
        writeRunMetrics(result, sim, metrics);
        return answer(result);
    }
    val inspect(int id, int floor) const {
        if (!run.sim) return failure(missingScene);
        const auto& sim = *run.sim;
        const auto* building = &sim.layout();
        if (id < 0 || id >= sim.agents().GetSize() || floor < 0 || floor >= building->floors())
            return failure({ErrorCode::OutOfRange, "Неизвестный агент или этаж."});
        const auto& a = sim.agents()[id];
        auto o = val::object(), route = val::array(), visible = val::array(), known = val::array();
        auto knownExits = val::array(), knownStairs = val::array(), knownRisk = val::array();
        for (int i = 0; i < a.knowledge.visible.GetSize(); ++i)
            visible.set(i, point(building->point(a.knowledge.visible[i])));
        for (int y = 0; y < building->height(); ++y)
            for (int x = 0; x < building->width(); ++x) {
                const Point at{x, y, floor};
                const auto vertex = building->cell(at).vertex;
                if (!a.knowledge.knows(vertex)) continue;
                const auto index = building->index(at);
                const auto m = a.knowledge.recall(vertex);
                known.call<void>("push", index);
                if (m.exit) knownExits.call<void>("push", index);
                if (m.stairDirection() || m.place == Place::Flight) knownStairs.call<void>("push", index);
                if (m.forbidden || m.smoke) knownRisk.call<void>("push", index);
            }
        const auto& trace = sim.agentTrace();
        auto history = val::array(), search = val::array();
        if (trace.agent == id) {
            for (int i = 0; i < trace.size; ++i) history.set(i, point(building->point(trace.position(i))));
            for (int i = 0; i < std::min(trace.search.count, SearchTrace::capacity); ++i) {
                const Point at = building->point(trace.search.vertices[i]);
                if (at.level() == floor) search.call<void>("push", point(at));
            }
            if (trace.search.target.Fits(building->graph().VertexCount()))
                o.set("searchTarget", point(building->point(trace.search.target)));
            o.set("searchTick", trace.search.tick);
            o.set("searchKind", val(trace.search.kind == SearchKind::BreadthFirst ? "BFS" : "Дейкстра"));
            o.set("searchCount", trace.search.count);
        }
        o.set("history", history);
        o.set("search", search);
        o.set("blockedTicks", a.motion.blockedTicks);
        route.call<void>("push", point(building->point(a.motion.at)));
        if (a.destination())
            route.call<void>("push", point(building->point(*a.destination())));
        for (int i = a.navigation.cursor(); i < a.navigation.path().vertices.GetCount(); ++i)
            route.call<void>("push", point(building->point(a.navigation.path().vertices[i])));
        o.set("visible", visible);
        o.set("known", known);
        o.set("knownExits", knownExits);
        o.set("knownStairs", knownStairs);
        o.set("knownRisk", knownRisk);
        o.set("route", route);
        o.set("state", int(a.state));
        o.set("role", int(a.traits.familiarity));
        o.set("reason", int(a.navigation.reason));
        o.set("replannedAt", a.navigation.replannedAt);
        o.set("revisits", a.metrics.revisits);
        o.set("exits", a.knowledge.exits);
        o.set("gaze", a.motion.gaze < 0 ? a.motion.heading * 2 : a.motion.gaze);
        const auto& belief = a.knowledge.level;
        if (belief.level) o.set("levelBelief", *belief.level);
        if (belief.street) o.set("streetBelief", *belief.street);
        o.set("levelSource", int(belief.source));
        o.set("levelConfidence", belief.confidence);
        o.set("lastProgress", a.knowledge.lastProgress);
        o.set("lastFact", a.knowledge.lastFact);
        o.set("relative", belief.relative);
        o.set("streetSource", int(belief.streetSource));
        o.set("streetConfidence", belief.streetConfidence());
        if (belief.lastRead) o.set("lastRead", *belief.lastRead);
        if (sim.settings().strategy == Strategy::Cognitive) writeDecision(o, sim, a);
        auto read = val::array();
        for (int i = 0; i < a.knowledge.readSigns.GetSize(); ++i)
            read.set(i, a.knowledge.readSigns[i]);
        o.set("readSigns", read);
        o.set("angle", a.traits.angle);
        o.set("radius", a.traits.radius);
        o.set("recognition", a.traits.recognition);
        o.set("place", int(a.knowledge.recall(a.motion.at).place));
        o.set("conflicts", a.metrics.conflicts);
        o.set("cycles", a.metrics.cycles);
        o.set("goalReached", a.metrics.goalReached);
        o.set("firstStair", a.knowledge.firstStair);
        o.set("firstExit", a.knowledge.firstExit);
        const int smoke = sim.state().cells[a.motion.at.Index()].smoke;
        const bool dark = sim.state().darkFloors[building->point(a.motion.at).level()];
        o.set("smoke", smoke);
        o.set("dark", dark);
        o.set("sightRange", sightRange(a.traits.radius, smoke, dark));
        o.set("speed", a.traits.speed);
        o.set("selfish", a.traits.selfishness);
        return answer(o);
    }
    val csv() const try {
        if (!layout()) return failure(missingScene);
        return answer(val(csvHeader() + csvRow(*run.sim, run.cpu)));
    } catch (const std::bad_alloc&) {
        return failure({ErrorCode::Allocation, "Недостаточно памяти для CSV."});
    }
};
EMSCRIPTEN_BINDINGS(evac_session) {
    emscripten::class_<Session>("Session")
        .constructor<>()
        .function("viewSettings", &Session::viewSettings)
        .function("reset", &Session::reset)
        .function("play", &Session::play)
        .function("step", &Session::step)
        .function("singleStep", &Session::singleStep)
        .function("alarm", &Session::alarm)
        .function("incident", &Session::incident)
        .function("incidentLog", &Session::incidentLog)
        .function("layers", &Session::layers)
        .function("watch", &Session::watch)
        .function("eventTargets", &Session::eventTargets)
        .function("geometry", &Session::geometry)
        .function("memoryBytes", &Session::memoryBytes)
        .function("snapshot", &Session::snapshot)
        .function("inspect", &Session::inspect)
        .function("csv", &Session::csv);
}
