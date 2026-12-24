#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct CurvePoint {
    int temperature; // degrees Celsius
    int boost;       // percent
    bool operator==(const CurvePoint &) const = default;
};
using Curve = std::vector<CurvePoint>;

// Parses "60:0 75:25 95:100": 2 to 8 points, temperatures rising, boost 0-100
// and never falling.
std::optional<Curve> parseCurve(std::string_view text);
std::string formatCurve(const Curve &curve);
// Linear between points, flat beyond the ends.
int boostAt(const Curve &curve, int temperature);
// Edits that keep a curve valid. A moved point stops at its neighbours.
void moveCurvePoint(Curve &curve, std::size_t index, int temperature,
                    int boost);
bool addCurvePoint(Curve &curve, int temperature, int boost);
bool removeCurvePoint(Curve &curve, std::size_t index);

// Zones of the AW-ELC lighting controller run from 0 to this, exclusive.
constexpr int ZONE_LIMIT = 24;
// Parses "0 1 5": rising zone numbers. Empty text is an empty list.
std::optional<std::vector<std::uint8_t>> parseZones(std::string_view text);
std::string formatZones(const std::vector<std::uint8_t> &zones);

// What awccd restores at startup, kept in /etc/awcc/config.json.
struct Settings {
    std::string keyboard; // last keyboard effect, e.g. "static ff0000"
    // Lighting zones the zone test found; empty to use the device database.
    std::vector<std::uint8_t> zones;
    bool curveEnabled{false};
    Curve cpuCurve{{60, 0}, {75, 25}, {85, 60}, {95, 100}};
    Curve gpuCurve{{55, 0}, {70, 25}, {80, 60}, {87, 100}};

    // Defaults for whatever is missing or invalid.
    static Settings load();
    // When the file was last written; the earliest time if there is none.
    static std::filesystem::file_time_type changed();
    bool save() const; // needs root
};
