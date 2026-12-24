#include "Settings.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <loguru.hpp>
#include <nlohmann/json.hpp>
#include <sstream>

using json = nlohmann::json;

// The tests build with a path of their own.
#ifndef AWCC_CONFIG_PATH
#define AWCC_CONFIG_PATH "/etc/awcc/config.json"
#endif

namespace {
constexpr const char *PATH = AWCC_CONFIG_PATH;
constexpr int MAX_TEMPERATURE = 110;
constexpr std::size_t MAX_POINTS = 8;
} // namespace

std::optional<Curve> parseCurve(std::string_view text) {
    std::istringstream in{std::string(text)};
    Curve curve;
    while (!(in >> std::ws).eof()) {
        CurvePoint point{};
        char separator{};
        if (!(in >> point.temperature >> separator >> point.boost) ||
            separator != ':' || point.temperature < 0 ||
            point.temperature > MAX_TEMPERATURE || point.boost < 0 ||
            point.boost > 100 ||
            (!curve.empty() && (point.temperature <= curve.back().temperature ||
                                point.boost < curve.back().boost)) ||
            curve.size() == MAX_POINTS)
            return std::nullopt;
        curve.push_back(point);
    }
    if (curve.size() < 2)
        return std::nullopt;
    return curve;
}

std::string formatCurve(const Curve &curve) {
    std::string text;
    for (const auto &point : curve)
        text += std::format("{}{}:{}", text.empty() ? "" : " ",
                            point.temperature, point.boost);
    return text;
}

int boostAt(const Curve &curve, int temperature) {
    const auto above = std::ranges::upper_bound(curve, temperature, {},
                                                &CurvePoint::temperature);
    if (above == curve.begin())
        return curve.front().boost;
    if (above == curve.end())
        return curve.back().boost;
    const CurvePoint &low = *(above - 1);
    return low.boost + (above->boost - low.boost) *
                           (temperature - low.temperature) /
                           (above->temperature - low.temperature);
}

void moveCurvePoint(Curve &curve, std::size_t index, int temperature,
                    int boost) {
    const bool first = index == 0;
    const bool last = index + 1 == curve.size();
    curve[index] = {
        std::clamp(temperature, first ? 0 : curve[index - 1].temperature + 1,
                   last ? MAX_TEMPERATURE : curve[index + 1].temperature - 1),
        std::clamp(boost, first ? 0 : curve[index - 1].boost,
                   last ? 100 : curve[index + 1].boost)};
}

bool addCurvePoint(Curve &curve, int temperature, int boost) {
    const auto above = std::ranges::lower_bound(curve, temperature, {},
                                                &CurvePoint::temperature);
    if (curve.size() >= MAX_POINTS || temperature < 0 ||
        temperature > MAX_TEMPERATURE ||
        (above != curve.end() && above->temperature == temperature))
        return false;
    boost = std::clamp(boost, above == curve.begin() ? 0 : (above - 1)->boost,
                       above == curve.end() ? 100 : above->boost);
    curve.insert(above, {temperature, boost});
    return true;
}

bool removeCurvePoint(Curve &curve, std::size_t index) {
    if (curve.size() <= 2 || index >= curve.size())
        return false;
    curve.erase(curve.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

std::optional<std::vector<std::uint8_t>> parseZones(std::string_view text) {
    std::istringstream in{std::string(text)};
    std::vector<std::uint8_t> zones;
    while (!(in >> std::ws).eof()) {
        int zone = 0;
        if (!(in >> zone) || zone < 0 || zone >= ZONE_LIMIT ||
            (!zones.empty() && zone <= zones.back()))
            return std::nullopt;
        zones.push_back(static_cast<std::uint8_t>(zone));
    }
    return zones;
}

std::string formatZones(const std::vector<std::uint8_t> &zones) {
    std::string text;
    for (const std::uint8_t zone : zones)
        text += std::format("{}{}", text.empty() ? "" : " ", zone);
    return text;
}

std::filesystem::file_time_type Settings::changed() {
    std::error_code error;
    const auto time = std::filesystem::last_write_time(PATH, error);
    return error ? std::filesystem::file_time_type::min() : time;
}

Settings Settings::load() {
    Settings settings;
    std::ifstream file(PATH);
    if (!file)
        return settings;
    // Parse errors and wrong types leave the defaults.
    const json root = json::parse(file, nullptr, false);
    if (!root.is_object()) {
        LOG_S(WARNING) << PATH << " is not valid, using the defaults";
        return settings;
    }
    if (const auto keyboard = root.find("keyboard");
        keyboard != root.end() && keyboard->is_string())
        settings.keyboard = keyboard->get<std::string>();
    if (const auto zones = root.find("zones");
        zones != root.end() && zones->is_string())
        settings.zones = parseZones(zones->get<std::string>())
                             .value_or(std::vector<std::uint8_t>{});

    const auto curve = root.find("fanCurve");
    if (curve == root.end() || !curve->is_object())
        return settings;
    if (const auto enabled = curve->find("enabled");
        enabled != curve->end() && enabled->is_boolean())
        settings.curveEnabled = enabled->get<bool>();
    const auto readCurve = [&curve](const char *name, Curve &into) {
        const auto value = curve->find(name);
        if (value == curve->end() || !value->is_string())
            return;
        if (auto parsed = parseCurve(value->get<std::string>()))
            into = std::move(*parsed);
        else
            LOG_S(WARNING) << PATH << ": invalid " << name << " fan curve";
    };
    readCurve("cpu", settings.cpuCurve);
    readCurve("gpu", settings.gpuCurve);
    return settings;
}

bool Settings::save() const {
    const json root = {{"keyboard", keyboard},
                       {"zones", formatZones(zones)},
                       {"fanCurve",
                        {{"enabled", curveEnabled},
                         {"cpu", formatCurve(cpuCurve)},
                         {"gpu", formatCurve(gpuCurve)}}}};
    // Replace in one step, so a crash never leaves half a file.
    const std::string temporary = std::string(PATH) + ".tmp";
    std::ofstream file(temporary);
    file << root.dump(2) << '\n';
    file.close();
    std::error_code error;
    if (file)
        std::filesystem::rename(temporary, PATH, error);
    if (!file || error) {
        LOG_S(ERROR) << "Failed to save " << PATH;
        return false;
    }
    return true;
}
