#include "app/experiment.hpp"
#include <algorithm>
#include <chrono>
#include <iostream>
#include <string_view>
#include <vector>

using Clock = std::chrono::steady_clock;
static double elapsed(Clock::time_point start) {
    return std::chrono::duration<double, std::milli>(Clock::now() - start).count();
}

// The control layouts are frozen independently of the procedural generator.
static Result<Building> controlBuilding(Map map) {
    Layout layout;
    layout.map = map;
    layout.width = 48;
    layout.height = 32;
    layout.floors = 1;
    if (auto sized = layout.cells.Resize(layout.width * layout.height); !sized)
        return std::unexpected(sized.error());
    auto set = [&](int x, int y, Tile t) { layout.cells[layout.index({x, y, 0})].tile = t; };
    for (int y = 0; y < layout.height; ++y)
        for (int x = 0; x < layout.width; ++x)
            if (!x || !y || x == layout.width - 1 || y == layout.height - 1) set(x, y, Tile::Wall);
    set(0, 15, Tile::Exit);
    for (int x : {12, 24, 36})
        for (int y = 1; y < layout.height - 1; ++y) {
            const bool opening = map == Map::Hospital ? y == 15 || y == 7 || y == 24
                : map == Map::Bunker ? y == (x == 24 ? 25 : 6) : y == 15 || y == 24;
            set(x, y, opening ? Tile::Door : Tile::Wall);
        }
    for (int x = 2; x < layout.width - 2; ++x)
        if (x % 12 > 2 && x % 12 < 8)
            set(x, map == Map::Bunker ? 12 : 20, Tile::Crate);
    return materialize(layout);
}

static Status fixedStudy(Strategy strategy) {
    std::cout << "variant," << csvHeader();
    for (const auto map : {Map::Hospital, Map::Bunker, Map::Evolution}) {
        auto building = controlBuilding(map);
        if (!building) return std::unexpected(building.error());
        for (int seed = 1; seed <= 6; ++seed)
            for (const bool hazards : {false, true})
                for (const bool mixed : {false, true}) {
                    Config cfg;
                    cfg.strategy = strategy;
                    cfg.map = map;
                    cfg.seed = seed;
                    cfg.people = 24;
                    cfg.limit = 2000;
                    cfg.alarmTick = 50;
                    cfg.hazards = hazards;
                    cfg.employees = cfg.visitors = mixed ? 35 : 0;
                    cfg.profileSearch = true;
                    for (int variant = 0; variant < 2; ++variant) {
                        auto tested = cfg;
                        if (!variant) tested.vision = 6;
                        auto scenario = Scenario::create(*building, tested);
                        if (!scenario) return std::unexpected(scenario.error());
                        auto result = runExperiment(*scenario);
                        if (!result) return std::unexpected(result.error());
                        std::cout << variant << ',' << result->csv;
                    }
                }
    }
    return {};
}

static bool partition(Tile tile) {
    return tile == Tile::Wall || tile == Tile::Glass || tile == Tile::Door;
}
static double floorSimilarity(const Building& b, int floor) {
    int both = 0, either = 0;
    for (int y = 1; y < b.height() - 1; ++y)
        for (int x = 1; x < b.width() - 1; ++x) {
            bool core = false;
            for (int i = 0; i < b.wells().GetSize(); ++i)
                core |= std::abs(x - b.wells()[i].x) <= 3;
            if (core) continue;
            const auto a = b.cell({x, y, floor - 1}).tile, z = b.cell({x, y, floor}).tile;
            either += partition(a) || partition(z);
            both += partition(a) && a == z;
        }
    return either ? double(both) / either : 1.;
}

static void writeRoomStats(const Building& building) {
    const auto& rooms = building.rooms();
    int smallest = building.width() * building.height(), largest = 0, total = 0;
    for (int i = 0; i < rooms.GetSize(); ++i) {
        const auto area = rooms[i].area;
        const int size = (area.right - area.left) * (area.bottom - area.top);
        smallest = std::min(smallest, size);
        largest = std::max(largest, size);
        total += size;
    }
    // У каждого помещения обязательный вход. Остальные порталы добавляют циклы
    // через уже связанные галереи его этажа.
    const int roomLoops = building.portals().GetSize() - rooms.GetSize();
    std::cout << ',' << roomLoops << ',' << smallest << ',' << double(total) / rooms.GetSize() << ',' << largest;
}

static Status topologyStudy() {
    std::cout << "map,seed,generation,topology,rooms,portals,objects,shafts,exits,vertices,edges,mean_adjacent_jaccard,"
                 "wall_ms,room_loops,min_room_cells,mean_room_cells,max_room_cells\n";
    for (const auto map : {Map::Hospital, Map::Bunker, Map::Evolution})
        for (unsigned seed = 1; seed <= 100; ++seed) {
            auto start = Clock::now();
            auto b = generate(map, seed);
            const double wall = elapsed(start);
            if (!b) return std::unexpected(b.error());
            int pairs = 0, exits = 0;
            double similarity = 0.;
            for (int f = 1; f < b->floors(); ++f)
                if (b->floor(FloorId(f-1)).supportsPopulation() && b->floor(FloorId(f)).supportsPopulation()) {
                    similarity += floorSimilarity(*b, f);
                    ++pairs;
                }
            for (int i = 0; i < b->landmarks().GetSize(); ++i)
                exits += b->landmarks()[i].kind == LandmarkKind::Exit;
            std::cout << int(map) << ',' << seed << ',' << b->generation() << ',' << b->topologyHash() << ','
                      << b->rooms().GetSize() << ',' << b->portals().GetSize() << ',' << b->fixtures().GetSize()
                      << ',' << b->wells().GetSize() << ',' << exits << ',' << b->graph().VertexCount()
                      << ',' << b->graph().EdgeCount() << ',' << similarity / pairs << ',' << wall;
            writeRoomStats(*b);
            std::cout << '\n';
        }
    return {};
}

static Status measureLatency(const Scenario& scenario, double preparation) {
    const auto& cfg = scenario.settings();
    auto sim = Simulation::create(scenario);
    if (!sim) return std::unexpected(sim.error());
    std::vector<double> timings;
    timings.reserve(cfg.limit);
    for (int t = 0; t < cfg.limit; ++t) {
        const auto start = Clock::now();
        if (auto stepped = sim->step(); !stepped) return stepped;
        timings.push_back(elapsed(start));
    }
    std::sort(timings.begin(), timings.end());
    const auto m = measure(*sim);
    std::cout << cfg.people << ',' << cfg.vision << ',' << sim->tick() << ',' << preparation << ','
              << timings[timings.size() / 2] << ',' << timings[95 * timings.size() / 100] << ',' << m.sightChecks
              << ',' << m.memoryPages << ',' << sim->counters().searchMs << '\n';
    return {};
}

static Status latencyStudy(Strategy strategy) {
    std::cout << "people,vision,ticks,scenario_ms,p50_tick_ms,p95_tick_ms,los_checks,memory_pages,search_cpu_ms\n";
    for (int count : {200, 1000, 5000})
        for (int vision : {6, viewDistance.mean}) {
            Config cfg;
            cfg.strategy = strategy;
            cfg.people = count;
            cfg.vision = vision;
            cfg.seed = 42;
            cfg.alarmTick = 0;
            cfg.limit = 40;
            cfg.hazards = false;
            cfg.profileSearch = true;
            const auto start = Clock::now();
            auto scenario = Scenario::create(cfg);
            if (!scenario) return std::unexpected(scenario.error());
            if (auto measured = measureLatency(*scenario, elapsed(start)); !measured) return measured;
        }
    return {};
}

static Status study(std::string_view mode, Strategy strategy) {
    if (mode == "fixed") return fixedStudy(strategy);
    if (mode == "topology") return topologyStudy();
    if (mode == "latency") return latencyStudy(strategy);
    return Fail(ErrorCode::InvalidArgument, "Укажите fixed, topology или latency.");
}

int main(int argc, char** argv) {
    auto strategy = readStudyStrategy(argc, argv);
    if (!strategy) {
        std::cerr << strategy.error().message << '\n';
        return 1;
    }
    auto result = study(argc == 2 ? std::string_view(argv[1]) : std::string_view{}, *strategy);
    if (result && std::cout.flush()) return 0;
    if (!result) std::cerr << result.error().message << '\n';
    return 1;
}
