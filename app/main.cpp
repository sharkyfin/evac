#include "experiment.hpp"
#include <charconv>
#include <fstream>
#include <iostream>
#include <string_view>

using namespace evac;
namespace {
Result<int> number(std::string_view text) {
    int v{};
    auto r = std::from_chars(text.data(), text.data() + text.size(), v);
    if (r.ec != std::errc{} || r.ptr != text.data() + text.size())
        return Fail(ErrorCode::InvalidArgument, "Ожидалось целое число.");
    return v;
}
Status run(int argc, char** argv) {
    Config c;
    int mode = 2;
    const char* rosterFile = nullptr;
    DynamicArray<Event> manual;
    for (int i = 1; i < argc; i += 2) {
        std::string_view key = argv[i];
        if (key == "--help") {
            std::cout << "evac --map hospital|bunker|evolution --strategy reactive|frontier|both "
                         "--seed N --people N --ticks N --alarm N --employees % --visitors % "
                         "--selfish % --vision m --fov deg --hazards 0|1 --capacity N --speed-percent N "
                         "--agents profiles.csv --event tick:type:vertex --profile 0|1\n";
            return {};
        }
        if (i + 1 >= argc)
            return Fail(ErrorCode::InvalidArgument, "Отсутствует значение параметра.");
        std::string_view value = argv[i + 1];
        if (key == "--agents")
            rosterFile = argv[i + 1];
        else if (key == "--event") {
            auto first = value.find(':'), last = value.rfind(':');
            if (first == last)
                return Fail(ErrorCode::InvalidArgument, "Событие задаётся как такт:тип:вершина.");
            auto tick = number(value.substr(0, first)),
                 type = number(value.substr(first + 1, last - first - 1)),
                 id = number(value.substr(last + 1));
            if (!tick || !type || !id)
                return Fail(ErrorCode::InvalidArgument, "В событии три целых числа.");
            if (auto s = manual.Append({*tick, EventType(*type), VertexId(*id)}); !s)
                return s;
        } else if (key == "--map") {
            if (value == "hospital")
                c.map = Map::Hospital;
            else if (value == "bunker")
                c.map = Map::Bunker;
            else if (value == "evolution")
                c.map = Map::Evolution;
            else
                return Fail(ErrorCode::InvalidArgument, "Неизвестная карта.");
        } else if (key == "--strategy") {
            if (value == "reactive")
                mode = 0;
            else if (value == "frontier")
                mode = 1;
            else if (value == "both")
                mode = 2;
            else
                return Fail(ErrorCode::InvalidArgument, "Неизвестная стратегия.");
        } else {
            auto n = number(value);
            if (!n)
                return std::unexpected(n.error());
            if (key == "--seed" && *n >= 0)
                c.seed = *n;
            else if (key == "--people")
                c.people = *n;
            else if (key == "--ticks")
                c.limit = *n;
            else if (key == "--alarm")
                c.alarmTick = *n;
            else if (key == "--employees")
                c.employees = *n;
            else if (key == "--visitors")
                c.visitors = *n;
            else if (key == "--vision")
                c.vision = *n;
            else if (key == "--fov")
                c.fov = *n;
            else if (key == "--selfish")
                c.selfish = *n;
            else if (key == "--speed-percent")
                c.speedPercent = *n;
            else if (key == "--capacity")
                c.capacity = *n;
            else if (key == "--profile" && (*n == 0 || *n == 1))
                c.profileSearch = *n;
            else if (key == "--hazards" && (*n == 0 || *n == 1))
                c.hazards = *n;
            else
                return Fail(ErrorCode::InvalidArgument, "Неизвестный параметр или значение.");
        }
    }
    if (auto s = validate(c); !s)
        return s;
    auto b = generate(c.map, c.seed);
    if (!b)
        return std::unexpected(b.error());
    auto scenario = Scenario::create(*b, c, manual);
    if (!scenario) return std::unexpected(scenario.error());
    std::ofstream roster;
    if (rosterFile) {
        roster.open(rosterFile);
        if (!roster)
            return Fail(ErrorCode::Io, "Не удалось открыть файл профилей.");
        roster << "strategy,agent,spawn,heading,familiarity,model,speed_cm_s,selfish_percent,radius_m,fov_"
                  "deg,exit_tick\n";
    }
    std::cout << csvHeader();
    for (int p = 0; p < 2; ++p) {
        if (mode != 2 && p != mode)
            continue;
        auto run = runExperiment(*scenario, p == 0 ? reactive : frontier, rosterFile ? &roster : nullptr);
        if (!run)
            return std::unexpected(run.error());
        std::cout << run->csv;
    }
    if (!std::cout)
        return Fail(ErrorCode::Io, "Ошибка записи CSV.");
    return {};
}
} // namespace
int main(int argc, char** argv) {
    if (auto s = run(argc, argv); !s) {
        std::cerr << s.error().message << '\n';
        return 1;
    }
}
