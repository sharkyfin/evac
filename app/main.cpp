#include "experiment.hpp"
#include <charconv>
#include <fstream>
#include <iostream>
#include <new>
#include <string_view>

using namespace evac;
namespace {
Result<int> number(std::string_view text) {
    int value{};
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size())
        return Fail(ErrorCode::InvalidArgument, "Ожидалось целое число.");
    return value;
}

Result<Event> parseEvent(std::string_view text) {
    int fields[]{0, 0, 0, 3, 2, 120};
    constexpr int capacity = sizeof(fields) / sizeof(fields[0]);
    int count = 0;
    while (count < capacity) {
        const auto separator = text.find(':');
        auto field = number(text.substr(0, separator));
        if (!field) return std::unexpected(field.error());
        fields[count++] = *field;
        if (separator == std::string_view::npos) break;
        if (count == capacity) return Fail(ErrorCode::InvalidArgument, "Слишком много полей события.");
        text.remove_prefix(separator + 1);
    }
    if (count < 3 || fields[3] < 1 || fields[3] > 5 || fields[4] < 1 || fields[4] > 3)
        return Fail(ErrorCode::InvalidArgument, "Проверьте параметры события.");
    return Event{fields[0], EventType(fields[1]), VertexId(fields[2]), uint8_t(fields[3]),
                 uint8_t(fields[4]), fields[5]};
}

Result<StrategySelection> parseStrategy(std::string_view value) {
    if (value == "reactive") return StrategySelection::Reactive;
    if (value == "frontier") return StrategySelection::Frontier;
    if (value == "both") return StrategySelection::Both;
    return Fail(ErrorCode::InvalidArgument, "Неизвестная стратегия.");
}

Status setConfigOption(Config& config, std::string_view key, std::string_view value) {
    if (key == "--map") {
        if (value == "hospital") config.map = Map::Hospital;
        else if (value == "bunker") config.map = Map::Bunker;
        else if (value == "evolution") config.map = Map::Evolution;
        else return Fail(ErrorCode::InvalidArgument, "Неизвестная карта.");
        return {};
    }
    if (key == "--mode") {
        if (value == "realistic") return {};
        return Fail(ErrorCode::InvalidArgument, "Неизвестный режим симуляции.");
    }

    auto parsed = number(value);
    if (!parsed) return std::unexpected(parsed.error());
    const int n = *parsed;
    if (key == "--seed" && n >= 0) config.seed = uint32_t(n);
    else if (key == "--people") config.people = n;
    else if (key == "--ticks") config.limit = n;
    else if (key == "--alarm") config.alarmTick = n;
    else if (key == "--employees") config.employees = n;
    else if (key == "--visitors") config.visitors = n;
    else if (key == "--vision") config.vision = n;
    else if (key == "--fov") config.fov = n;
    else if (key == "--selfish") config.selfish = n;
    else if (key == "--speed-percent") config.speedPercent = n;
    else if (key == "--capacity") config.capacity = n;
    else if (key == "--incident-probability") config.incidents.probability = n;
    else if (key == "--incident-interval") config.incidents.interval = n;
    else if (key == "--incident-intensity") config.incidents.intensity = n;
    else if (key == "--incident-scale") config.incidents.scale = n;
    else if (key == "--profile" && (n == 0 || n == 1)) config.profileSearch = n;
    else if (key == "--hazards" && (n == 0 || n == 1)) config.hazards = n;
    else if (key == "--active-gaze" && (n == 0 || n == 1)) config.activeGaze = n;
    else if (key == "--landmarks" && (n == 0 || n == 1)) config.landmarks = n;
    else if (key == "--recovery" && (n == 0 || n == 1)) config.recovery = n;
    else return Fail(ErrorCode::InvalidArgument, "Неизвестный параметр или значение.");
    return {};
}

Status writeRuns(const Scenario& scenario, StrategySelection selection, const char* rosterFile) {
    std::ofstream roster;
    if (rosterFile) {
        roster.open(rosterFile);
        if (!roster) return Fail(ErrorCode::Io, "Не удалось открыть файл профилей.");
        roster << rosterHeader();
    }

    std::cout << csvHeader();
    for (int i = 0; i < strategyCount; ++i) {
        if (!selects(selection, i)) continue;
        auto run = runExperiment(scenario, comparedStrategies[i], rosterFile ? &roster : nullptr);
        if (!run) return std::unexpected(run.error());
        std::cout << run->csv;
    }
    if (rosterFile) {
        roster.close();
        if (!roster) return Fail(ErrorCode::Io, "Ошибка записи профилей.");
    }
    if (!std::cout.flush()) return Fail(ErrorCode::Io, "Ошибка записи CSV.");
    return {};
}

Status writeHelp() {
    std::cout << "evac --map hospital|bunker|evolution --strategy reactive|frontier|both "
                 "--seed N --people N --ticks N --alarm N --employees % --visitors % "
                 "--selfish % --vision m --fov deg --hazards 0|1 --capacity N --speed-percent N "
                 "--agents profiles.csv --event tick:type:vertex[:scale[:intensity[:duration]]] --profile 0|1 "
                 "--active-gaze 0|1 --landmarks 0|1 --recovery 0|1 "
                 "--mode realistic --incident-probability % --incident-interval ticks "
                 "--incident-intensity 1..3 --incident-scale 1..5\n";
    if (!std::cout.flush()) return Fail(ErrorCode::Io, "Ошибка записи справки.");
    return {};
}

Status run(int argc, char** argv) {
    Config config;
    auto selection = StrategySelection::Both;
    const char* rosterFile = nullptr;
    DynamicArray<Event> manual;
    for (int i = 1; i < argc; i += 2) {
        const std::string_view key = argv[i];
        if (key == "--help") return writeHelp();
        if (i + 1 >= argc) return Fail(ErrorCode::InvalidArgument, "Отсутствует значение параметра.");
        const std::string_view value = argv[i + 1];
        if (key == "--agents") {
            rosterFile = argv[i + 1];
        } else if (key == "--event") {
            auto event = parseEvent(value);
            if (!event) return std::unexpected(event.error());
            if (auto added = manual.Append(*event); !added) return added;
        } else if (key == "--strategy") {
            auto strategy = parseStrategy(value);
            if (!strategy) return std::unexpected(strategy.error());
            selection = *strategy;
        } else if (auto option = setConfigOption(config, key, value); !option) {
            return option;
        }
    }
    auto scenario = Scenario::create(config, manual);
    if (!scenario) return std::unexpected(scenario.error());
    return writeRuns(*scenario, selection, rosterFile);
}
} // namespace

int main(int argc, char** argv) try {
    if (auto result = run(argc, argv); !result) {
        std::cerr << result.error().message << '\n';
        return 1;
    }
} catch (const std::bad_alloc&) {
    std::cerr << "Недостаточно памяти.\n";
    return 1;
}
