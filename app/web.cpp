#include "experiment.hpp"
#include <emscripten/bind.h>
#include <algorithm>
#include <ctime>
#include <climits>
using emscripten::val;
using namespace evac;
namespace {
val answer(val value) {
    auto o = val::object();
    o.set("ok", true);
    o.set("value", value);
    return o;
}
val failure(const char* msg) {
    auto o = val::object();
    o.set("ok", false);
    o.set("message", std::string(msg));
    return o;
}
val point(Point p) {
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

int writeAgentPose(double* row, int id, const Agent& agent, const Building& layout) {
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

Status packActiveAgents(Run& run, int active) {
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

val collectHazards(const Simulation& sim) {
    auto hazards = val::array();
    const auto& state = sim.state();
    for (int i = 0; i < state.affected.GetSize(); ++i) {
        const VertexId vertex = state.affected[i];
        const auto& cell = state.cells[vertex.Index()];
        if (!(cell.fire || cell.closed || cell.smoke || cell.obstacle || cell.restrictedUntil || cell.signOff)) continue;
        auto hazard = point(sim.layout().point(vertex));
        hazard.set(3, cell.fire ? 2 : cell.closed ? 1 : cell.obstacle ? 4 : cell.restrictedUntil ? 5 : cell.smoke ? 3 : 0);
        hazard.set(4, int(cell.smoke));
        hazard.set(5, cell.signOff);
        hazards.call<void>("push", hazard);
    }
    return hazards;
}

void writeRunMetrics(val& snapshot, const Simulation& sim, const Metrics& metrics) {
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

class Session {
    std::optional<Building> building;
    Run runs[2];
    bool paused{true}, faulted{};

public:
    // Обе новые симуляции создаются до переключения; ошибка конфигурации сохраняет открытую сцену.
    val reset(int map, int mode, int people, int seed, int workers, int visitors, int selfish, int vision,
              int fov, bool hazards, int limit, int capacity, int speedPercent, int simulationMode,
              int probability, int interval, int intensity, int scale) {
        if (mode < 0 || mode > 2 || seed < 0)
            return failure("Проверьте режим и seed.");
        Config c;
        c.map = Map(map);
        c.mode = SimulationMode(simulationMode);
        c.incidents = {probability, interval, intensity, scale};
        c.seed = uint32_t(seed);
        c.people = people;
        c.employees = workers;
        c.visitors = visitors;
        c.selfish = selfish;
        c.vision = vision;
        c.fov = fov;
        c.hazards = hazards;
        c.limit = limit;
        c.capacity = capacity;
        c.speedPercent = speedPercent;
        if (auto s = validate(c); !s)
            return failure(s.error().message);
        auto layout = generate(c.map, c.seed);
        if (!layout)
            return failure(layout.error().message);
        auto scenario = Scenario::create(*layout, c);
        if (!scenario) return failure(scenario.error().message);
        std::optional<Simulation> fresh[2];
        for (int i = 0; i < 2; ++i)
            if (mode == 2 || mode == i) {
                auto sim = Simulation::create(*scenario, i == 0 ? reactive : frontier);
                if (!sim)
                    return failure(sim.error().message);
                fresh[i].emplace(Move(*sim));
            }
        for (int i = 0; i < 2; ++i) {
            runs[i].sim = Move(fresh[i]);
            runs[i].cpu = 0;
        }
        building = *layout;
        paused = true;
        faulted = false;
        return answer(val(true));
    }
    val play(bool active) {
        if (!building)
            return failure("Сначала создайте сцену.");
        if (faulted && active)
            return failure("После ошибки вычисления требуется сброс.");
        paused = !active;
        return answer(val(active));
    }
    val step(int ticks) {
        if (!building || ticks < 0 || ticks > 36000) return failure("Недопустимый шаг.");
        return paused ? answer(val(true)) : advance(ticks);
    }
    val singleStep() {
        if (!building) return failure("Сначала создайте сцену.");
        paused = true;
        return advance(1);
    }
    val advance(int ticks) {
        if (faulted) return failure("После ошибки вычисления требуется сброс.");
        for (auto& run : runs) {
            if (!run.sim) continue;
            const auto begin = std::clock();
            for (int i = 0; i < ticks && !run.sim->finished(); ++i)
                if (auto result = run.sim->step(); !result) {
                    paused = true;
                    faulted = true;
                    return failure(result.error().message);
                }
            run.cpu += 1000. * (std::clock() - begin) / CLOCKS_PER_SEC;
        }
        return answer(val(true));
    }
    val event(int type, int vertex) {
        return incident(type, vertex, 2, 3, 120, 0);
    }
    val incident(int type, int vertex, int strength, int scale, int duration, int delay) {
        if (!building) return failure("Сначала создайте сцену.");
        if (strength < 1 || strength > 3 || scale < 1 || scale > 5 || delay < 0 || delay > 36000)
            return failure("Проверьте параметры происшествия.");
        auto at = [&](int tick) {
            return Event{tick + delay, EventType(type), VertexId(vertex), uint8_t(scale), uint8_t(strength), duration};
        };
        bool active = false;
        for (auto& run : runs) {
            if (!run.sim || run.sim->finished()) continue;
            active = true;
            if (auto prepared = run.sim->prepareEvent(at(run.sim->tick())); !prepared)
                return failure(prepared.error().message);
        }
        if (!active) return failure("Прогон завершён.");
        for (auto& run : runs)
            if (run.sim && !run.sim->finished())
                if (auto added = run.sim->schedule(at(run.sim->tick())); !added)
                    return failure(added.error().message);
        return answer(val(true));
    }
    val eventTargets(int type, int floor) const {
        if (!building || floor < 0 || floor >= building->floors())
            return failure("Неизвестный этаж.");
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
        if (!building)
            return failure("Сначала создайте сцену.");
        const auto& b = *building;
        auto o = val::object(), tiles = val::array(), edges = val::array(),
             rises = val::array(), signs = val::array(), wells = val::array();
        o.set("width", b.width());
        o.set("height", b.height());
        o.set("floors", b.floors());
        o.set("map", int(b.map()));
        for (int i = 0; i < b.cells().GetSize(); ++i) {
            tiles.set(i, int(b.cells()[i].tile));
            rises.set(i, b.cells()[i].rise);
            if (b.cells()[i].sign >= 0) {
                auto sign = val::array();
                sign.set(0, i);
                sign.set(1, int(b.cells()[i].sign));
                signs.call<void>("push", sign);
            }
        }
        auto s = b.graph().ForEachEdge([&](EdgeId e, VertexId a, VertexId z) -> Status {
            edges.set(e.Index() * 2, b.index(b.point(a)));
            edges.set(e.Index() * 2 + 1, b.index(b.point(z)));
            return {};
        });
        if (!s)
            return failure(s.error().message);
        o.set("tiles", tiles);
        o.set("edges", edges);
        for (int i = 0; i < b.wells().GetSize(); ++i) {
            const auto& well = b.wells()[i];
            auto v = val::array();
            v.set(0, well.x);
            v.set(1, well.y);
            v.set(2, well.direction);
            wells.set(i, v);
        }
        o.set("wells", wells);
        o.set("rises", rises);
        o.set("signs", signs);
        o.set("risers", Stairwell::risers);
        o.set("stairRun", Stairwell::run);
        o.set("floorHeight", Stairwell::floorHeight);
        return answer(o);
    }
    val summary(int mode) const {
        if (mode < 0 || mode > 1 || !runs[mode].sim) return failure("Прогон отсутствует.");
        const auto& sim = *runs[mode].sim;
        auto summary = val::object();
        summary.set("tick", sim.tick());
        summary.set("evacuated", sim.rescued());
        summary.set("complete", sim.finished());
        return answer(summary);
    }
    val watch(int mode, int id) {
        if (mode < 0 || mode > 1 || !runs[mode].sim) return failure("Прогон отсутствует.");
        if (auto result = runs[mode].sim->watchAgent(id); !result) return failure(result.error().message);
        return answer(val(true));
    }
    val layers(int mode, int floor) {
        if (mode < 0 || mode > 1 || !runs[mode].sim || floor < 0 || floor >= building->floors())
            return failure("Неизвестный этаж или прогон.");
        auto& sim = *runs[mode].sim;
        for (auto& run : runs)
            if (run.sim)
                if (auto enabled = run.sim->enableTelemetry(); !enabled) return failure(enabled.error().message);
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
    val incidentLog(int mode) const {
        if (mode < 0 || mode > 1 || !runs[mode].sim) return failure("Прогон отсутствует.");
        const auto& sim = *runs[mode].sim;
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
    val snapshot(int mode) {
        if (mode < 0 || mode > 1 || !runs[mode].sim)
            return failure("Прогон отсутствует.");
        auto& run = runs[mode];
        const auto& sim = *run.sim;
        const auto metrics = measure(sim);
        if (auto packed = packActiveAgents(run, metrics.active); !packed)
            return failure(packed.error().message);

        // slice копирует снимок в JS до следующего вызова и возможного роста памяти WASM.
        const auto& data = run.snapshot;
        auto people = data.IsEmpty()
            ? val::global("Float64Array").new_(0)
            : val(emscripten::typed_memory_view(data.GetSize(), &data[0])).call<val>("slice");
        auto floors = val::array();
        for (int i = 0; i < run.floorCounts.GetSize(); ++i)
            floors.set(i, run.floorCounts[i]);
        int timeline = sim.tick();
        for (const auto& other : runs)
            if (other.sim) timeline = std::max(timeline, other.sim->tick());

        auto result = val::object();
        result.set("people", people);
        result.set("peopleStride", peopleStride);
        result.set("hazards", collectHazards(sim));
        auto dark = val::array();
        for (int i = 0; i < sim.state().darkFloors.GetSize(); ++i) dark.set(i, sim.state().darkFloors[i]);
        result.set("dark", dark);
        result.set("floors", floors);
        result.set("tick", sim.tick());
        result.set("timeline", timeline);
        writeRunMetrics(result, sim, metrics);
        return answer(result);
    }
    val inspect(int mode, int id, int floor) const {
        if (mode < 0 || mode > 1 || !runs[mode].sim || id < 0 || id >= runs[mode].sim->agents().GetSize() ||
            floor < 0 || floor >= building->floors())
            return failure("Неизвестный агент.");
        const auto& a = runs[mode].sim->agents()[id];
        auto o = val::object(), route = val::array(), visible = val::array(), known = val::array();
        for (int i = 0; i < a.knowledge.visible.GetSize(); ++i)
            visible.set(i, point(building->point(a.knowledge.visible[i])));
        for (int y = 0; y < building->height(); ++y)
            for (int x = 0; x < building->width(); ++x) {
                const Point at{x, y, floor};
                if (a.knowledge.knows(building->cell(at).vertex))
                    known.call<void>("push", building->index(at));
            }
        const auto& trace = runs[mode].sim->agentTrace();
        auto history = val::array(), search = val::array();
        if (trace.agent == id) {
            for (int i = 0; i < trace.size; ++i) history.set(i, point(building->point(trace.position(i))));
            for (int i = 0; i < std::min(trace.search.count, SearchTrace::capacity); ++i) {
                const Point at = building->point(trace.search.vertices[i]);
                if (at.level() == floor) search.call<void>("push", point(at));
            }
            if (trace.search.target.Fits(building->graph().VertexCount()))
                o.set("searchTarget", point(building->point(trace.search.target)));
            o.set("searchKind", int(trace.search.kind));
            o.set("searchTick", trace.search.tick);
            o.set("searchCount", trace.search.count);
        }
        o.set("history", history);
        o.set("search", search);
        o.set("blockedTicks", a.motion.blockedTicks);
        o.set("heading", a.motion.heading);
        route.call<void>("push", point(building->point(a.motion.at)));
        if (a.destination())
            route.call<void>("push", point(building->point(*a.destination())));
        for (int i = a.navigation.cursor; i < a.navigation.path.vertices.GetCount(); ++i)
            route.call<void>("push", point(building->point(a.navigation.path.vertices[i])));
        o.set("id", id);
        o.set("visible", visible);
        o.set("known", known);
        o.set("route", route);
        o.set("state", int(a.state));
        o.set("role", int(a.traits.familiarity));
        o.set("reason", int(a.navigation.reason));
        o.set("exits", a.knowledge.exits);
        o.set("angle", a.traits.angle);
        o.set("radius", a.traits.radius);
        const int smoke = runs[mode].sim->state().cells[a.motion.at.Index()].smoke;
        const bool dark = runs[mode].sim->state().darkFloors[building->point(a.motion.at).level()];
        o.set("smoke", smoke);
        o.set("dark", dark);
        o.set("speed", a.traits.speed);
        o.set("selfish", a.traits.selfishness);
        return answer(o);
    }
    std::string csv() const {
        auto out = csvHeader();
        for (const auto& r : runs)
            if (r.sim)
                out += csvRow(*r.sim, r.cpu);
        return out;
    }
};
} // namespace
EMSCRIPTEN_BINDINGS(evac_session) {
    emscripten::class_<Session>("Session")
        .constructor<>()
        .function("reset", &Session::reset)
        .function("play", &Session::play)
        .function("step", &Session::step)
        .function("singleStep", &Session::singleStep)
        .function("event", &Session::event)
        .function("incident", &Session::incident)
        .function("incidentLog", &Session::incidentLog)
        .function("summary", &Session::summary)
        .function("layers", &Session::layers)
        .function("watch", &Session::watch)
        .function("eventTargets", &Session::eventTargets)
        .function("geometry", &Session::geometry)
        .function("snapshot", &Session::snapshot)
        .function("inspect", &Session::inspect)
        .function("csv", &Session::csv);
}
