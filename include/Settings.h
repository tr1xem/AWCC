#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct CurvePoint {
    int temperature; // degrees Celsius
    int boost;       // percent
};
using Curve = std::vector<CurvePoint>;

// Parses "60:0 75:25 95:100": 2 to 8 points, temperatures rising, boost 0-100
// and never falling.
std::optional<Curve> parseCurve(std::string_view text);
std::string formatCurve(const Curve &curve);
// Linear between points, flat beyond the ends.
int boostAt(const Curve &curve, int temperature);

// What awccd restores at startup, kept in /etc/awcc/config.json.
struct Settings {
    std::string keyboard; // last keyboard effect, e.g. "static ff0000"
    bool curveEnabled{false};
    Curve cpuCurve{{60, 0}, {75, 25}, {85, 60}, {95, 100}};
    Curve gpuCurve{{55, 0}, {70, 25}, {80, 60}, {87, 100}};

    // Defaults for whatever is missing or invalid.
    static Settings load();
    bool save() const; // needs root
};
