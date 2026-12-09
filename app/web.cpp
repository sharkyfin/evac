#include "experiment.hpp"
#include <emscripten/bind.h>
#include <ctime>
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
};
class Session {
    UniquePtr<Building> building;
    Run runs[2];
    bool paused{true}, faulted{};

public:
    // Обе новые симуляции создаются до переключения; ошибка конфигурации сохраняет открытую сцену.
    val reset(int map, int mode, int people, int seed, int workers, int visitors, int selfish, int vision,
              int fov, bool hazards, int limit, int capacity, int speedPercent) {
        if (mode < 0 || mode > 2 || seed < 0)
            return failure("Проверьте режим и seed.");
        Config c;
        c.map = Map(map);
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
            return failure(s.error());
        auto layout = generate(c.map, c.seed);
        if (!layout)
            return failure(layout.error());
        auto owner = MakeUnique<Building>(Move(*layout));
        if (!owner)
            return failure(owner.error());
        Run fresh[2];
        for (int i = 0; i < 2; ++i)
            if (mode == 2 || mode == i) {
                auto sim = Simulation::create(**owner, c, Strategy(i));
                if (!sim)
                    return failure(sim.error());
                fresh[i].sim.emplace(Move(*sim));
            }
        for (int i = 0; i < 2; ++i) {
            runs[i].sim.reset();
            runs[i].cpu = 0;
            if (fresh[i].sim)
                runs[i].sim.emplace(Move(*fresh[i].sim));
        }
        building = Move(*owner);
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
        if (!building || ticks < 0 || ticks > 200)
            return failure("Недопустимый шаг.");
        if (!paused)
            for (auto& r : runs)
                if (r.sim) {
                    auto begin = std::clock();
                    for (int i = 0; i < ticks; ++i)
                        if (auto s = r.sim->step(); !s) {
                            paused = true;
                            faulted = true;
                            return failure(s.error());
                        }
                    r.cpu += 1000. * (std::clock() - begin) / CLOCKS_PER_SEC;
                }
        return answer(val(true));
    }
    val event(int type, int vertex) {
        if (!building)
            return failure("Сначала создайте сцену.");
        for (auto& r : runs)
            if (r.sim && !r.sim->finished()) {
                auto check = r.sim->prepareEvent({r.sim->tick(), EventType(type), VertexId(vertex)});
                if (!check)
                    return failure(check.error());
            }
        for (auto& r : runs)
            if (r.sim && !r.sim->finished()) {
                auto s = r.sim->schedule({r.sim->tick(), EventType(type), VertexId(vertex)});
                if (!s)
                    return failure(s.error());
            }
        return answer(val(true));
    }
    val geometry() const {
        if (!building)
            return failure("Сначала создайте сцену.");
        const auto& b = *building;
        auto o = val::object(), tiles = val::array(), ids = val::array(), edges = val::array(),
             rises = val::array(), arrows = val::array(), wells = val::array();
        o.set("width", b.width);
        o.set("height", b.height);
        o.set("floors", b.floors);
        o.set("map", int(b.map));
        for (int i = 0; i < b.cells.GetSize(); ++i) {
            tiles.set(i, int(b.cells[i].tile));
            ids.set(i, b.cells[i].vertex.Index());
            rises.set(i, b.cells[i].rise);
            arrows.set(i, b.cells[i].arrow);
        }
        auto s = b.graph.ForEachEdge([&](EdgeId e, VertexId a, VertexId z) -> Status {
            edges.set(e.Index() * 2, b.index(b.point(a)));
            edges.set(e.Index() * 2 + 1, b.index(b.point(z)));
            return {};
        });
        if (!s)
            return failure(s.error());
        o.set("tiles", tiles);
        o.set("ids", ids);
        o.set("edges", edges);
        for (int i = 0; i < b.wells.GetSize(); ++i) {
            const auto& well = b.wells[i];
            auto v = val::array();
            v.set(0, well.x);
            v.set(1, well.y);
            v.set(2, well.direction);
            wells.set(i, v);
        }
        o.set("wells", wells);
        o.set("rises", rises);
        o.set("arrows", arrows);
        o.set("risers", Stairwell::risers);
        o.set("stairRun", Stairwell::run);
        o.set("floorHeight", Stairwell::floorHeight);
        return answer(o);
    }
    val snapshot(int mode) const {
        if (mode < 0 || mode > 1 || !runs[mode].sim)
            return failure("Прогон отсутствует.");
        const auto& s = *runs[mode].sim;
        auto m = measure(s);
        auto o = val::object(), people = val::array(), hazard = val::array();
        auto floors = val::array();
        int counts[12]{};
        for (int i = 0; i < s.agents().GetSize(); ++i) {
            const auto& a = s.agents()[i];
            if (a.released >= 0)
                continue;
            Point p = building->point(a.at), q = a.to ? building->point(*a.to) : p;
            double t = a.to ? 1. - double(a.remaining) / a.duration : 0.;
            auto row = val::array();
            row.set(0, i);
            row.set(1, p.x + (q.x - p.x) * t);
            row.set(2, p.y + (q.y - p.y) * t);
            const double level =
                building->elevation(p) + (building->elevation(q) - building->elevation(p)) * t;
            row.set(3, level);
            row.set(4, a.heading);
            row.set(5, int(a.state));
            row.set(6, a.traits.model);
            row.set(7, a.traits.speed);
            row.set(8, a.moving());
            const bool onFlight =
                building->cell(p).tile == Tile::Flight || building->cell(q).tile == Tile::Flight;
            const int owner = std::min(p.level(), q.level());
            row.set(9, owner);
            row.set(10, onFlight ? owner + 1 : owner);
            people.call<void>("push", row);
            ++counts[owner];
        }
        for (int i = 0; i < building->floors; ++i)
            floors.set(i, counts[i]);
        for (int i = 0; i < s.state().cells.GetSize(); ++i) {
            auto c = s.state().cells[i];
            if (!(c.fire || c.closed || c.smoke))
                continue;
            auto p = point(building->point(VertexId(i)));
            p.set(3, c.fire ? 2 : c.closed ? 1 : 3);
            hazard.call<void>("push", p);
        }
        o.set("people", people);
        o.set("hazards", hazard);
        o.set("floors", floors);
        o.set("tick", s.tick());
        int timeline = s.tick();
        for (const auto& r : runs)
            if (r.sim && r.sim->tick() > timeline)
                timeline = r.sim->tick();
        o.set("timeline", timeline);
        o.set("fraction", double(m.evacuated) / s.settings().people);
        o.set("alarm", s.state().alarm);
        o.set("helicopter", s.state().helicopter);
        o.set("passengers", s.state().passengers);
        o.set("capacity", s.settings().capacity);
        o.set("evacuated", m.evacuated);
        o.set("total", s.settings().people);
        o.set("moving", m.moving);
        o.set("waiting", m.waiting);
        o.set("stranded", m.stranded);
        o.set("complete", s.finished());
        o.set("conflicts", s.counters().conflicts);
        o.set("pushes", s.counters().pushes);
        return answer(o);
    }
    val inspect(int mode, int id) const {
        if (mode < 0 || mode > 1 || !runs[mode].sim || id < 0 || id >= runs[mode].sim->agents().GetSize())
            return failure("Неизвестный агент.");
        const auto& a = runs[mode].sim->agents()[id];
        auto o = val::object(), route = val::array(), visible = val::array(), known = val::array();
        for (int i = 0; i < a.knowledge.visible.GetSize(); ++i)
            visible.set(i, point(building->point(a.knowledge.visible[i])));
        for (int i = 0; i < a.knowledge.nodes.GetSize(); ++i)
            if (a.knowledge.nodes[i].known)
                known.call<void>("push", building->index(building->point(VertexId(i))));
        route.call<void>("push", point(building->point(a.at)));
        if (a.to)
            route.call<void>("push", point(building->point(*a.to)));
        for (int i = a.cursor; i < a.path.vertices.GetCount(); ++i)
            route.call<void>("push", point(building->point(a.path.vertices[i])));
        o.set("id", id);
        o.set("visible", visible);
        o.set("known", known);
        o.set("route", route);
        o.set("state", int(a.state));
        o.set("role", int(a.traits.familiarity));
        o.set("reason", int(a.reason));
        o.set("exits", a.knowledge.exits);
        o.set("angle", a.traits.angle);
        o.set("radius", a.traits.radius);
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
        .function("event", &Session::event)
        .function("geometry", &Session::geometry)
        .function("snapshot", &Session::snapshot)
        .function("inspect", &Session::inspect)
        .function("csv", &Session::csv);
}
