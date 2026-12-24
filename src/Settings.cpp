#include "Settings.h"

#include <algorithm>
#include <filesystem>
#include <format>
#include <fstream>
#include <loguru.hpp>
#include <nlohmann/json.hpp>
#include <sstream>

using json = nlohmann::json;

namespace {
constexpr const char *PATH = "/etc/awcc/config.json";
}

std::optional<Curve> parseCurve(std::string_view text) {
    std::istringstream in{std::string(text)};
    Curve curve;
    while (!(in >> std::ws).eof()) {
        CurvePoint point{};
        char separator{};
        if (!(in >> point.temperature >> separator >> point.boost) ||
            separator != ':' || point.temperature < 0 ||
            point.temperature > 110 || point.boost < 0 || point.boost > 100 ||
            (!curve.empty() && (point.temperature <= curve.back().temperature ||
                                point.boost < curve.back().boost)) ||
            curve.size() == 8)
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
