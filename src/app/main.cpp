#include "app/experiment.hpp"
#include <charconv>
#include <fstream>
#include <iostream>
#include <new>
#include <string_view>

static Result<int> number(std::string_view text) {
    int value{};
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), value);
    if (parsed.ec != std::errc{} || parsed.ptr != text.data() + text.size())
        return Fail(ErrorCode::InvalidArgument, "Ожидалось целое число.");
    return value;
}

static Result<Event> parseEvent(std::string_view text) {
    int fields[]{0, 0, 0, eventDefaults.waves, eventDefaults.strength, eventDefaults.duration};
    constexpr int capacity = std::size(fields);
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

static Status setConfigOption(Config& config, std::string_view key, std::string_view value) {
    if (key == "--strategy") {
        auto strategy = parseStrategy(value);
        if (!strategy) return std::unexpected(strategy.error());
        config.strategy = *strategy;
        return {};
    }
    if (key == "--map") {
        for (int i = 0; i < int(std::size(archetypes)); ++i)
            if (value == archetypes[i].key) {
                config.map = Map(i);
                return {};
            }
        return Fail(ErrorCode::InvalidArgument, "Неизвестная карта.");
    }
    auto parsed = number(value);
    if (!parsed) return std::unexpected(parsed.error());
    const int n = *parsed;
    if (key == "--profile" && (n == 0 || n == 1)) config.profileSearch = n;
    else if (key == "--hazards" && (n == 0 || n == 1)) config.hazards = n;
    else if (key == "--alarm") config.alarmTick = n;
    else {
        bool found = false;
        eachParameter(config, [&](const char* name, auto& field, int min, int max, const char*) {
            if (key.starts_with("--") && key.substr(2) == name && n >= min && n <= max) {
                field = n;
                found = true;
            }
        });
        if (!found) return Fail(ErrorCode::InvalidArgument, "Неизвестный параметр или значение.");
    }
    return {};
}

static Status writeRun(const Scenario& scenario, const char* rosterFile) {
    std::ofstream roster;
    if (rosterFile) {
        roster.open(rosterFile);
        if (!roster) return Fail(ErrorCode::Io, "Не удалось открыть файл профилей.");
        roster << rosterHeader();
    }

    auto run = runExperiment(scenario, rosterFile ? &roster : nullptr);
    if (!run) return std::unexpected(run.error());
    std::cout << csvHeader() << run->csv;
    if (rosterFile) {
        roster.close();
        if (!roster) return Fail(ErrorCode::Io, "Ошибка записи профилей.");
    }
    return {};
}

static Status writeHelp() {
    std::cout << "evac --map hospital|bunker|evolution --strategy cognitive|reactive "
                 "--seed N --people N --ticks N --alarm N [--employees % --visitors % | --profiles file] "
                 "--selfish % --vision m --fov deg --hazards 0|1 --capacity N --speed-percent N "
                 "--agents profiles.csv --event tick:type:vertex[:scale[:intensity[:duration]]] --profile 0|1 "
                 "--incident-probability % --incident-interval ticks "
                 "--incident-intensity 1..3 --incident-scale 1..5\n"
              << "--vision 1.." << maximumVision << " m (default " << viewDistance.mean
              << "), --fov 45..360 deg (default " << viewAngle.mean << ")\n";
    if (!std::cout.flush()) return Fail(ErrorCode::Io, "Ошибка записи справки.");
    return {};
}

static Status run(int argc, char** argv) {
    Config config;
    const char* rosterFile = nullptr;
    const char* profilesFile = nullptr;
    if (!config.profiles) return Fail(ErrorCode::Allocation, "Недоступны профили агентов.");
    int employees = (*config.profiles)[0].share, visitors = (*config.profiles)[1].share;
    bool customShares = false, customPeople = false;
    DynamicArray<Event> manual;
    for (int i = 1; i < argc; i += 2) {
        const std::string_view key = argv[i];
        if (key == "--help") return writeHelp();
        if (i + 1 >= argc) return Fail(ErrorCode::InvalidArgument, "Отсутствует значение параметра.");
        const std::string_view value = argv[i + 1];
        customPeople |= key == "--people";
        if (key == "--agents") {
            rosterFile = argv[i + 1];
        } else if (key == "--profiles") {
            profilesFile = argv[i + 1];
        } else if (key == "--employees" || key == "--visitors") {
            auto n = number(value);
            if (!n) return std::unexpected(n.error());
            (key == "--employees" ? employees : visitors) = *n;
            customShares = true;
        } else if (key == "--event") {
            auto event = parseEvent(value);
            if (!event) return std::unexpected(event.error());
            if (auto added = manual.Append(*event); !added) return added;
        } else if (auto option = setConfigOption(config, key, value); !option) {
            return option;
        }
    }
    if (!customPeople) config.people = archetypes[int(config.map)].people;
    if (profilesFile) {
        if (customShares) return Fail(ErrorCode::InvalidArgument, "Доли заданы в файле профилей.");
        std::ifstream file(profilesFile);
        if (!file) return Fail(ErrorCode::Io, "Не удалось открыть файл профилей.");
        auto profiles = readProfiles(file);
        if (!profiles) return std::unexpected(profiles.error());
        config.profiles = *profiles;
    } else if (customShares) config.profiles = standardMix(employees, visitors);
    auto scenario = Scenario::create(config, manual);
    if (!scenario) return std::unexpected(scenario.error());
    return writeRun(*scenario, rosterFile);
}

int main(int argc, char** argv) try {
    return reportResult(run(argc, argv));
} catch (const std::bad_alloc&) {
    std::cerr << "Недостаточно памяти.\n";
    return 1;
}
