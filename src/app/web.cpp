#include "app/experiment.hpp"
#include "core/perception.hpp"
#include <emscripten/bind.h>
#include <emscripten/heap.h>
#include <algorithm>
#include <new>
#include <sstream>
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
    o.set("message", std::string(error.message));
    return o;
}
constexpr Error missingScene{ErrorCode::InvalidState, "Сначала создайте сцену."};

template<class... Values>
static val row(Values... values) {
    auto data = val::array();
    int i = 0;
    (data.set(i++, values), ...);
    return data;
}
static val mapArray(const auto& items, auto encode) {
    auto result = val::array();
    for (int i = 0; i < items.GetSize(); ++i) result.set(i, encode(items[i]));
    return result;
}

// Снимок должен пережить следующий такт и рост памяти WASM.
static val copyBuffer(const auto& data, int count = -1) {
    if (count < 0) count = data.GetSize();
    return val(emscripten::typed_memory_view(count, count ? &data[0] : nullptr)).call<val>("slice");
}
static val point(Point p) { return row(p.x, p.y, p.level()); }

static bool floorWide(EventType type) { return type == EventType::DarkenFloor || type == EventType::LightFloor; }

static Result<SharedPtr<Profiles>> parseProfiles(const val& text) {
    if (text.isUndefined() || text.isNull()) {
        auto groups = standardMix();
        if (!groups) return Fail(ErrorCode::Allocation, "Недоступны профили агентов.");
        return groups;
    }
    std::istringstream input(text.as<std::string>());
    return readProfiles(input);
}

struct Run {
    std::optional<Simulation> sim;
    double cpu{};
    DynamicArray<double> snapshot;
    DynamicArray<int> floorCounts, hazards;
};
constexpr int peopleStride = 11, hazardStride = 6;

static int writeAgentPose(double* row, int id, const Agent& agent, const Building& layout) {
    const auto& transit = agent.motion.transit;
    const Point from = layout.point(agent.motion.at);
    const Point to = transit ? layout.point(transit->target) : from;
    const double progress = transit ? 1. - double(transit->remaining) / transit->duration : 0.;
    const double start = layout.elevation(from);
    const double elevation = start + (layout.elevation(to) - start) * progress;
    const bool onFlight = layout.cell(from).tile == Tile::Flight || layout.cell(to).tile == Tile::Flight;
    const int lowerFloor = std::min(from.level(), to.level());
    const double pose[peopleStride]{
        double(id), from.x + (to.x - from.x) * progress, from.y + (to.y - from.y) * progress, elevation,
        double(agent.motion.heading), double(int(agent.state)), double(agent.traits.model), double(agent.traits.speed),
        double(agent.moving()), double(lowerFloor), double(onFlight ? lowerFloor + 1 : lowerFloor)
    };
    std::copy_n(pose, peopleStride, row);
    return lowerFloor;
}

static Status packActiveAgents(Run& run, val& snapshot) {
    const auto& sim = *run.sim;
    const int active = sim.agents().GetSize() - sim.rescued();
    if (active > INT_MAX / peopleStride) return Fail(ErrorCode::Overflow, "Снимок слишком велик.");
    if (auto sized = run.snapshot.Resize(active * peopleStride); !sized) return sized;
    run.floorCounts.Reset();
    if (auto sized = run.floorCounts.Resize(sim.layout().floors()); !sized) return sized;

    int row = 0, moving = 0, waiting = 0;
    for (int id = 0; id < sim.agents().GetSize(); ++id) {
        const auto& agent = sim.agents()[id];
        if (agent.metrics.evacuationTick >= 0) continue;
        const int floor = writeAgentPose(&run.snapshot[row], id, agent, sim.layout());
        ++run.floorCounts[floor];
        moving += agent.moving();
        waiting += agent.state == State::Waiting || agent.state == State::AtPad;
        row += peopleStride;
    }
    snapshot.set("people", copyBuffer(run.snapshot));
    snapshot.set("peopleStride", peopleStride);
    snapshot.set("floors", copyBuffer(run.floorCounts));
    snapshot.set("moving", moving);
    snapshot.set("waiting", waiting);
    return {};
}

static Result<val> collectHazards(Run& run) {
    const auto& sim = *run.sim;
    const auto& state = sim.state();
    if (state.affected.GetSize() > INT_MAX / hazardStride)
        return Fail(ErrorCode::Overflow, "Снимок происшествий слишком велик.");
    if (auto sized = run.hazards.Resize(state.affected.GetSize() * hazardStride); !sized)
        return std::unexpected(sized.error());
    int size = 0;
    for (int i = 0; i < state.affected.GetSize(); ++i) {
        const VertexId vertex = state.affected[i];
        const auto& cell = state.cells[vertex.Index()];
        if (!impassable(cell) && !cell.smoke && !cell.exitBoardOff) continue;
        const auto at = sim.layout().point(vertex);
        const int type = cell.fire ? 2 : cell.closed ? 1 : cell.obstacle ? 4 : cell.restrictedUntil ? 5 : cell.smoke ? 3 : 0;
        for (int value : {at.x, at.y, at.level(), type, int(cell.smoke), int(cell.exitBoardOff)})
            run.hazards[size++] = value;
    }
    return copyBuffer(run.hazards, size);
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
        o.set("attempts", b->attempts);
        o.set("gained", b->gained);
    }
    const auto& trace = sim.agentTrace();
    auto alternatives = val::array();
    if (trace.agent == int(a.id)) {
        for (int i = 0; i < trace.choiceCount; ++i) {
            const auto& candidate = trace.choices[i];
            const auto& u = candidate.value;
            alternatives.set(i, row(int(candidate.kind), candidate.key.at.Index(), u.score(), candidate.age,
                                    u.evidence, u.gain, u.floor, u.novelty, u.travel, u.risk, u.queue, u.stale, u.failure, u.change));
        }
    }
    o.set("choices", alternatives);
}

class Session {
    Run run;
    bool paused{true};

    val advance(int ticks) {
        if (!run.sim) return failure(missingScene);
        if (run.sim->error()) return failure(*run.sim->error());
        if (auto result = advanceTimed(*run.sim, ticks, run.cpu); !result) {
            paused = true;
            return failure(result.error());
        }
        return answer(val(true));
    }
    val schedule(Event event) {
        if (!run.sim) return failure(missingScene);
        if (run.sim->finished()) return failure({ErrorCode::InvalidState, "Прогон завершён."});
        event.tick += run.sim->tick();
        auto result = run.sim->schedule(event);
        return result ? answer(val(true)) : failure(result.error());
    }

public:
    val viewSettings() const {
        Config defaults;
        auto settings = val::object(), fields = val::array(), options = val::array(), maps = val::array(), actions = val::array();
        eachParameter(defaults, [&](const char* key, auto value, int min, int max, const char* label) {
            fields.call<void>("push", row(val(key), std::string(label), value, min, max));
        });
        for (const auto& strategy : strategies) {
            options.call<void>("push", row(val(strategy.key), val(strategy.label)));
            if (strategy.id == defaults.strategy) settings.set("strategy", val(strategy.key));
        }
        for (const auto& map : archetypes) maps.call<void>("push", row(std::string(map.label), map.people));
        for (const auto& event : incidents) {
            actions.call<void>("push", row(int(event.start), std::string(event.label), floorWide(event.start)));
            actions.call<void>("push", row(int(event.recovery), std::string(event.reverse), floorWide(event.recovery)));
        }
        auto labels = val::object();
        labels.set(int(EventType::Alarm), std::string("Тревога"));
        labels.set(int(EventType::Arrival), std::string("Прибытие"));
        labels.set(int(EventType::Departure), std::string("Отправление"));
        labels.set(int(EventType::Spread), std::string("Распространение огня"));
        labels.set(int(EventType::SmokeWave), std::string("Распространение дыма"));
        labels.set(int(EventType::FadeSmoke), std::string("Ослабление дыма"));
        labels.set(int(EventType::ReleaseZone), std::string("Открытие зоны по таймеру"));
        settings.set("labels", labels);
        settings.set("fields", fields);
        settings.set("strategies", options);
        settings.set("maps", maps);
        settings.set("map", int(defaults.map));
        settings.set("streetPrior", LevelBelief::streetPrior);
        settings.set("actions", actions);
        return settings;
    }
    val profileOptions(val text) const {
        auto profiles = parseProfiles(text);
        if (!profiles) return failure(profiles.error());
        return answer(mapArray(**profiles, [](const Profile& p) { return row(p.name, p.share); }));
    }
    // До успешного создания нового прогона сохраняем открытую сцену.
    val reset(val options) {
        auto profiles = parseProfiles(options["profileText"]);
        if (!profiles) return failure(profiles.error());
        Config config{.profiles = *profiles};
        if (!options["map"].isUndefined()) config.map = Map(options["map"].as<int>());
        if (!validMap(config.map)) return failure({ErrorCode::InvalidArgument, "Неизвестная карта."});
        config.people = archetypes[int(config.map)].people;
        if (!options["strategy"].isUndefined()) {
            auto strategy = parseStrategy(options["strategy"].as<std::string>());
            if (!strategy) return failure(strategy.error());
            config.strategy = *strategy;
        }
        if (!options["hazards"].isUndefined()) config.hazards = options["hazards"].as<bool>();
        bool valid = true;
        eachParameter(config, [&](const char* key, auto& field, int min, int max, const char*) {
            const auto value = options[key];
            if (value.isUndefined()) return;
            const double n = value.as<double>();
            if (n >= min && n <= max && int(n) == n) field = int(n);
            else valid = false;
        });
        if (!valid) return failure({ErrorCode::InvalidArgument, "Проверьте параметры прогона."});
        auto shares = options["shares"];
        if (!shares.isUndefined()) {
            if (shares["length"].as<int>() != (*profiles)->GetSize())
                return failure({ErrorCode::InvalidArgument, "Проверьте число профилей."});
            for (int i = 0; i < (*profiles)->GetSize(); ++i) {
                const double share = shares[i].as<double>();
                if (!(share >= 0 && share <= 100 && int(share) == share))
                    return failure({ErrorCode::InvalidArgument, "Доли групп задаются в целых процентах."});
                (**profiles)[i].share = int(share);
            }
        }
        auto scenario = Scenario::create(config);
        if (!scenario) return failure(scenario.error());

        auto sim = Simulation::create(*scenario);
        if (!sim) return failure(sim.error());
        run.sim.emplace(Move(*sim));
        run.cpu = 0;
        paused = true;
        return answer(val(true));
    }
    val play(bool active) {
        if (!run.sim) return failure(missingScene);
        if (active && run.sim->error()) return failure(*run.sim->error());
        paused = !active;
        return answer(val(active));
    }
    val step(int ticks) {
        if (ticks < 0 || ticks > 36000) return failure({ErrorCode::OutOfRange, "Недопустимый шаг."});
        return advance(paused ? 0 : ticks);
    }
    val singleStep() {
        paused = true;
        return advance(1);
    }
    val alarm() { return schedule({0, EventType::Alarm, {}}); }
    val incident(int type, int vertex, int strength, int scale, int duration, int delay) {
        if (strength < 1 || strength > 3 || scale < 1 || scale > 5 || delay < 0 || delay > 36000)
            return failure({ErrorCode::InvalidArgument, "Проверьте параметры происшествия."});
        return schedule({delay, EventType(type), VertexId(vertex), uint8_t(scale), uint8_t(strength), duration});
    }
    val eventTargets(int type, int floor) const {
        if (!run.sim) return failure(missingScene);
        const auto& building = run.sim->layout();
        if (floor < 0 || floor >= building.floors())
            return failure({ErrorCode::OutOfRange, "Неизвестный этаж."});
        if (type < int(EventType::Alarm) || type > int(EventType::ReleaseZone))
            return failure({ErrorCode::InvalidArgument, "Неизвестный тип происшествия."});
        auto targets = val::array();
        for (int y = 0; y < building.height(); ++y)
            for (int x = 0; x < building.width(); ++x) {
                const auto& cell = building.cell({x, y, floor});
                if (!validateTarget(EventType(type), cell)) continue;
                targets.call<void>("push", row(cell.vertex.Index(), x, y));
                if (floorWide(EventType(type))) return answer(targets);
            }
        return answer(targets);
    }
    val geometry() const {
        if (!run.sim) return failure(missingScene);
        const auto& b = run.sim->layout();
        auto o = val::object(), exitBoards = val::array(), levels = val::array();
        DynamicArray<uint8_t> tiles, rises;
        DynamicArray<uint32_t> edges;
        if (b.graph().EdgeCount() > INT_MAX / 2)
            return failure({ErrorCode::Overflow, "Слишком много рёбер для снимка."});
        if (auto s = tiles.Resize(b.cells().GetSize()); !s) return failure(s.error());
        if (auto s = rises.Resize(b.cells().GetSize()); !s) return failure(s.error());
        if (auto s = edges.Resize(2 * b.graph().EdgeCount()); !s) return failure(s.error());
        o.set("width", b.width());
        o.set("seed", b.generationSeed());
        o.set("topology", std::to_string(b.topologyHash()));
        o.set("cellMetres", horizontalLength / 10.);
        o.set("height", b.height());
        o.set("floors", b.floors());
        o.set("map", int(b.map()));
        const auto& map = archetypes[int(b.map())];
        o.set("levelLabel", std::string(map.levelLabel));
        o.set("bunker", map.bunker);
        o.set("tower", map.roof);
        o.set("clinical", map.clinical);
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
        o.set("tiles", copyBuffer(tiles));
        o.set("edges", copyBuffer(edges));
        o.set("wells", mapArray(b.wells(), [](const Stairwell& well) {
            return row(well.x, well.y, well.direction, well.firstFloor, well.lastFloor);
        }));
        o.set("rises", copyBuffer(rises));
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
        o.set("roomCount", b.rooms().GetSize());
        o.set("portals", mapArray(b.portals(), [&](const Portal& p) { return b.index(p.at); }));
        o.set("fixtures", mapArray(b.fixtures(), [](const Fixture& item) {
            auto row = val::object();
            row.set("at", point(item.at));
            row.set("tile", int(item.tile)); row.set("width", item.width); row.set("facing", item.facing);
            return row;
        }));
        o.set("landmarks", mapArray(b.landmarks(), [](const Landmark& sign) {
            auto row = val::object();
            row.set("at", point(sign.at)); row.set("kind", int(sign.kind));
            row.set("number", sign.number); row.set("facing", sign.facing); row.set("street", sign.street);
            if (sign.streetReference) row.set("streetReference", *sign.streetReference);
            return row;
        }));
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
        const auto& building = sim.layout();
        if (floor < 0 || floor >= building.floors())
            return failure({ErrorCode::OutOfRange, "Неизвестный этаж."});
        if (auto enabled = sim.enableTelemetry(); !enabled) return failure(enabled.error());
        auto rows = val::array(), exits = val::array(), result = val::object();
        for (int y = 0; y < building.height(); ++y)
            for (int x = 0; x < building.width(); ++x) {
                const auto& cell = building.cell({x, y, floor});
                if (solid(cell.tile)) continue;
                const auto data = sim.cellTelemetry()[cell.vertex.Index()];
                const bool exit = exitTile(cell.tile);
                if (!exit && !data.visits && !data.conflicts) continue;
                auto entry = row(x, y, data.visits, data.conflicts, data.evacuated, impassable(sim.state().cells[cell.vertex.Index()]));
                if (exit) exits.call<void>("push", entry);
                if (data.visits || data.conflicts) rows.call<void>("push", entry);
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
        const int firstPending = sim.pendingIndex();
        const int first = std::max(0, firstPending - 100);
        const int last = std::min(script.GetSize(), firstPending + 50);
        for (int i = first; i < last; ++i) {
            const auto& event = script[i];
            rows.call<void>("push", row(event.tick, int(event.type), isGlobalEvent(event.type) ? -1 : event.target.Index(),
                                        i < firstPending));
        }
        return answer(rows);
    }
    val snapshot() {
        if (!run.sim) return failure(missingScene);
        const auto& sim = *run.sim;
        auto result = val::object();
        if (auto packed = packActiveAgents(run, result); !packed) return failure(packed.error());
        auto hazards = collectHazards(run);
        if (!hazards) return failure(hazards.error());
        result.set("hazards", *hazards);
        result.set("hazardStride", hazardStride);
        result.set("dark", mapArray(sim.state().darkFloors, [](bool dark) { return dark; }));
        result.set("tick", sim.tick());
        result.set("alarm", sim.state().alarm);
        result.set("helicopter", sim.state().helicopter);
        result.set("passengers", sim.state().passengers);
        result.set("capacity", sim.settings().capacity);
        result.set("evacuated", sim.rescued());
        result.set("total", sim.settings().people);
        result.set("complete", sim.finished());
        result.set("conflicts", double(sim.counters().conflicts));
        result.set("pushes", double(sim.counters().pushes));
        return answer(result);
    }
    val inspect(int id, int floor) const {
        if (!run.sim) return failure(missingScene);
        const auto& sim = *run.sim;
        const auto& building = sim.layout();
        if (id < 0 || id >= sim.agents().GetSize() || floor < 0 || floor >= building.floors())
            return failure({ErrorCode::OutOfRange, "Неизвестный агент или этаж."});
        const auto& a = sim.agents()[id];
        auto o = val::object(), route = val::array(), known = val::array();
        auto knownExits = val::array(), knownStairs = val::array(), knownRisk = val::array();
        auto position = [&](VertexId v) { return point(building.point(v)); };
        for (int y = 0; y < building.height(); ++y)
            for (int x = 0; x < building.width(); ++x) {
                const Point at{x, y, floor};
                const auto vertex = building.cell(at).vertex;
                if (!a.knowledge.knows(vertex)) continue;
                const auto index = building.index(at);
                const auto m = a.knowledge.recall(vertex);
                known.call<void>("push", index);
                if (m.exit) knownExits.call<void>("push", index);
                if (m.stairDirection() || m.place == Place::Flight) knownStairs.call<void>("push", index);
                if (m.forbidden || m.smoke) knownRisk.call<void>("push", index);
            }
        const auto& trace = sim.agentTrace();
        auto history = val::array(), search = val::array();
        if (trace.agent == id) {
            for (int i = 0; i < trace.size; ++i) history.set(i, position(trace.position(i)));
            for (int i = 0; i < std::min(trace.search.count, SearchTrace::capacity); ++i) {
                const Point at = building.point(trace.search.vertices[i]);
                if (at.level() == floor) search.call<void>("push", point(at));
            }
            if (trace.search.target.Fits(building.graph().VertexCount()))
                o.set("searchTarget", position(trace.search.target));
            o.set("searchTick", trace.search.tick);
            o.set("searchKind", std::string(trace.search.kind == SearchKind::BreadthFirst ? "BFS" : "Дейкстра"));
            o.set("searchCount", trace.search.count);
        }
        o.set("history", history);
        o.set("search", search);
        o.set("blockedTicks", a.motion.blockedTicks);
        route.call<void>("push", position(a.motion.at));
        if (auto target = a.destination()) route.call<void>("push", position(*target));
        for (int i = a.navigation.cursor(); i < a.navigation.path().vertices.GetCount(); ++i)
            route.call<void>("push", position(a.navigation.path().vertices[i]));
        o.set("visible", mapArray(a.knowledge.visible, position));
        o.set("known", known);
        o.set("knownExits", knownExits);
        o.set("knownStairs", knownStairs);
        o.set("knownRisk", knownRisk);
        o.set("route", route);
        o.set("state", int(a.state));
        o.set("role", (*sim.settings().profiles)[a.traits.profile].name);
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
        o.set("lastFact", a.knowledge.lastFact);
        o.set("relative", belief.relative);
        o.set("streetSource", int(belief.streetSource));
        o.set("streetConfidence", belief.streetConfidence());
        if (sim.settings().strategy == Strategy::Cognitive) writeDecision(o, sim, a);
        o.set("readSigns", copyBuffer(a.knowledge.readSigns));
        o.set("angle", a.traits.angle);
        o.set("radius", a.traits.radius);
        o.set("recognition", a.traits.recognition);
        o.set("place", int(a.knowledge.recall(a.motion.at).place));
        o.set("goalReached", a.metrics.goalReached);
        o.set("firstStair", a.knowledge.firstStair);
        o.set("firstExit", a.knowledge.firstExit);
        const int smoke = sim.state().cells[a.motion.at.Index()].smoke;
        const bool dark = sim.state().darkFloors[building.point(a.motion.at).level()];
        o.set("smoke", smoke);
        o.set("dark", dark);
        o.set("sightRange", sightRange(a.traits.radius, smoke, dark));
        o.set("speed", a.traits.speed);
        o.set("selfish", a.traits.selfishness);
        return answer(o);
    }
    val csv() const try {
        if (!run.sim) return failure(missingScene);
        return answer(val(csvHeader() + csvRow(*run.sim, run.cpu)));
    } catch (const std::bad_alloc&) {
        return failure({ErrorCode::Allocation, "Недостаточно памяти для CSV."});
    }
};
EMSCRIPTEN_BINDINGS(evac_session) {
    emscripten::class_<Session>("Session")
        .constructor<>()
        .function("viewSettings", &Session::viewSettings)
        .function("profileOptions", &Session::profileOptions)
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
