#include "Settings.h"
#include "check.h"

#include <filesystem>
#include <fstream>
#include <random>

namespace {
bool valid(const Curve &curve) {
    const auto parsed = parseCurve(formatCurve(curve));
    return parsed && *parsed == curve;
}

void parsing() {
    CHECK(parseCurve("60:0 95:100") == (Curve{{60, 0}, {95, 100}}));
    CHECK(!parseCurve(""));
    CHECK(!parseCurve("60:0"));         // one point
    CHECK(!parseCurve("70:0 60:10"));   // temperature falls
    CHECK(!parseCurve("60:0 60:10"));   // temperature repeats
    CHECK(!parseCurve("60:50 70:10"));  // boost falls
    CHECK(!parseCurve("60:0 70:101"));  // boost too high
    CHECK(!parseCurve("60:0 111:100")); // temperature too high
    CHECK(!parseCurve("a:b 70:10"));    // not numbers
    CHECK(!parseCurve("1:1 2:2 3:3 4:4 5:5 6:6 7:7 8:8 9:9")); // nine points

    CHECK(parseZones("") && parseZones("")->empty());
    CHECK(parseZones("0 1 23"));
    CHECK(!parseZones("24"));
    CHECK(!parseZones("3 3"));
    CHECK(!parseZones("5 4"));
    CHECK(!parseZones("-1"));
    CHECK(!parseZones("1 a"));
    CHECK(formatZones({0, 2, 4}) == "0 2 4");
}

void interpolation() {
    const Curve curve{{60, 0}, {80, 40}, {90, 100}};
    CHECK(boostAt(curve, 20) == 0);
    CHECK(boostAt(curve, 60) == 0);
    CHECK(boostAt(curve, 70) == 20);
    CHECK(boostAt(curve, 80) == 40);
    CHECK(boostAt(curve, 85) == 70);
    CHECK(boostAt(curve, 120) == 100);
}

void editing() {
    Curve curve{{60, 0}, {95, 100}};
    CHECK(!removeCurvePoint(curve, 0)); // two points stay
    moveCurvePoint(curve, 0, 200, 50);  // stops short of its neighbour
    CHECK(curve[0] == (CurvePoint{94, 50}));
    moveCurvePoint(curve, 1, 0, 0);
    CHECK(curve[1] == (CurvePoint{95, 50}));

    curve = {{60, 20}, {80, 60}};
    CHECK(!addCurvePoint(curve, 60, 30)); // temperature taken
    CHECK(!addCurvePoint(curve, 111, 30));
    CHECK(addCurvePoint(curve, 70, 90)); // boost held between neighbours
    CHECK(curve[1] == (CurvePoint{70, 60}));

    // No sequence of edits may make a curve awccd would refuse.
    std::mt19937 random(1);
    const auto any = [&random] {
        return static_cast<int>(random() % 200) - 40;
    };
    bool alwaysValid = true;
    for (int i = 0; i < 20000; ++i) {
        switch (random() % 3) {
        case 0:
            addCurvePoint(curve, any(), any());
            break;
        case 1:
            removeCurvePoint(curve, random() % curve.size());
            break;
        default:
            moveCurvePoint(curve, random() % curve.size(), any(), any());
        }
        alwaysValid = alwaysValid && valid(curve);
    }
    CHECK(alwaysValid);
}

void file() {
    std::filesystem::remove(AWCC_CONFIG_PATH);
    CHECK(!Settings::load().curveEnabled); // off until asked for
    CHECK(Settings::changed() == std::filesystem::file_time_type::min());

    Settings saved;
    saved.keyboard = "static ff0000";
    saved.zones = {0, 2, 4};
    saved.curveEnabled = true;
    saved.cpuCurve = {{50, 10}, {90, 90}};
    CHECK(saved.save());
    const Settings loaded = Settings::load();
    CHECK(loaded.keyboard == saved.keyboard);
    CHECK(loaded.zones == saved.zones);
    CHECK(loaded.curveEnabled);
    CHECK(loaded.cpuCurve == saved.cpuCurve);
    CHECK(loaded.gpuCurve == saved.gpuCurve);

    for (const char *broken :
         {"{", "[]", R"({"keyboard":5,"zones":[1],"fanCurve":{"cpu":1}})",
          R"({"zones":"9 9","fanCurve":{"enabled":"yes","cpu":"nonsense"}})"}) {
        std::ofstream(AWCC_CONFIG_PATH) << broken;
        const Settings fallback = Settings::load();
        CHECK(!fallback.curveEnabled);
        CHECK(fallback.zones.empty());
        CHECK(fallback.cpuCurve == Settings{}.cpuCurve);
    }
    std::filesystem::remove(AWCC_CONFIG_PATH);
}
} // namespace

int main() {
    parsing();
    interpolation();
    editing();
    file();
    return failures != 0;
}
