#include "FanCurve.h"
#include "check.h"

#include <filesystem>
#include <optional>

using namespace std::chrono_literals;

namespace {
struct FakeFans : FanHardware {
    std::optional<int> cpuTemp{50};
    std::optional<int> gpuTemp{40};
    int cpu{0}; // boost
    int gpu{0};
    bool gmode{false};
    bool readable{true};
    bool gmodeAfterNextWrite{false};
    int writes{0};

    std::vector<SensorReading> readTemps() override {
        std::vector<SensorReading> temps;
        if (cpuTemp)
            temps.push_back({"CPU", *cpuTemp});
        if (gpuTemp)
            temps.push_back({"GPU", *gpuTemp});
        return temps;
    }
    int getCpuBoost() override { return readable ? cpu : -1; }
    int getGpuBoost() override { return readable ? gpu : -1; }
    void setCpuBoost(int boost) override { write(cpu, boost); }
    void setGpuBoost(int boost) override { write(gpu, boost); }
    bool isGmodeActive() override { return gmode; }

    void write(int &fan, int boost) {
        fan = boost;
        ++writes;
        if (gmodeAfterNextWrite) {
            gmodeAfterNextWrite = false;
            gmode = true;
        }
    }
    void enterGmode() {
        gmode = true;
        cpu = gpu = 100;
    }
};

// A curve with no waiting between runs.
struct Rig {
    FakeFans fans;
    Settings settings;
    FanCurveControl curve{fans, settings, 0ms};

    void on() {
        CHECK(curve.handleRequest("on") == "ok");
        curve.run();
    }
    void temps(int cpu, int gpu) {
        fans.cpuTemp = cpu;
        fans.gpuTemp = gpu;
        curve.run();
    }
    bool boost(int cpu, int gpu) const {
        return fans.cpu == cpu && fans.gpu == gpu;
    }
};

void offByDefault() {
    Rig rig;
    CHECK(rig.curve.run() == -1);
    CHECK(rig.fans.writes == 0);
}

void refusesWithoutSensors() {
    Rig rig;
    rig.fans.cpuTemp.reset();
    rig.fans.gpuTemp.reset();
    CHECK(rig.curve.handleRequest("on") == "unsupported");
    CHECK(!rig.settings.curveEnabled);
}

void followsTemperatures() {
    Rig rig;
    rig.on();
    CHECK(rig.boost(0, 0));
    rig.temps(75, 70);
    CHECK(rig.boost(25, 25));
    rig.temps(85, 55);
    CHECK(rig.boost(60, 0));
    rig.temps(83, 55); // falls less than the hysteresis
    CHECK(rig.boost(60, 0));
    rig.temps(80, 55);
    CHECK(rig.boost(42, 0));
    CHECK(rig.curve.handleRequest("cpu 40:10 90:90") == "ok");
    rig.curve.run(); // new points apply at once
    CHECK(rig.boost(74, 0));
    CHECK(rig.curve.handleRequest("cpu 90:90 40:10") == "error");
    CHECK(rig.curve.handleRequest("nonsense") == "error");
}

void pausesInGmode() {
    Rig rig;
    rig.on();
    rig.temps(85, 80);
    rig.fans.enterGmode();
    rig.temps(60, 55);
    CHECK(rig.boost(100, 100));
    rig.fans.gmode = false; // leaving may keep the full boost
    rig.temps(85, 80);
    CHECK(rig.boost(60, 60));
    rig.fans.enterGmode();
    rig.curve.run();
    rig.fans.gmode = false; // or reset it
    rig.fans.cpu = rig.fans.gpu = 0;
    rig.curve.run();
    CHECK(rig.boost(60, 60));
}

void neverLowersGmodesFullBoost() {
    Rig rig;
    rig.on();
    rig.temps(100, 100); // the curve itself writes 100
    CHECK(rig.boost(100, 100));
    rig.fans.enterGmode();
    rig.temps(60, 55);
    CHECK(rig.boost(100, 100));
    rig.curve.release();
    CHECK(rig.boost(100, 100));
    CHECK(rig.curve.handleRequest("off") == "ok");
    CHECK(rig.boost(100, 100));
}

void gmodeStartingDuringAWrite() {
    Rig rig;
    rig.on();
    rig.temps(75, 70);
    rig.fans.gmodeAfterNextWrite = true;
    rig.temps(85, 70);
    CHECK(rig.fans.cpu == 100);
}

void turnsOffWhenSetByHand() {
    Rig rig;
    rig.on();
    rig.temps(75, 70);
    rig.fans.cpu = 50;
    rig.curve.run();
    CHECK(rig.settings.curveEnabled); // one odd reading is not believed
    rig.curve.run();
    CHECK(!rig.settings.curveEnabled);
    CHECK(rig.boost(50, 0)); // the hand-set one stays, the other goes back
    CHECK(!Settings::load().curveEnabled);
}

void gmodeSeenLate() {
    Rig rig;
    rig.on();
    rig.temps(75, 70);
    rig.fans.cpu = 100; // G-Mode's boost, before G-Mode reports itself
    rig.curve.run();
    rig.fans.enterGmode();
    rig.curve.run();
    rig.curve.run();
    CHECK(rig.settings.curveEnabled);
    CHECK(rig.boost(100, 100));
}

void sensorTrouble() {
    Rig rig;
    rig.on();
    rig.temps(85, 80);
    rig.fans.cpuTemp.reset();
    rig.curve.run();
    CHECK(rig.boost(0, 60)); // no temperature: back to the firmware
    rig.temps(85, 80);
    CHECK(rig.boost(60, 60));
    rig.fans.readable = false;
    const int before = rig.fans.writes;
    rig.temps(95, 90);
    rig.curve.run();
    CHECK(rig.fans.writes == before); // unreadable boost: change nothing
    CHECK(rig.settings.curveEnabled);
}

void handsFansBack() {
    Rig rig;
    rig.on();
    rig.temps(85, 80);
    rig.curve.release();
    CHECK(rig.boost(0, 0));
    CHECK(rig.settings.curveEnabled); // a restart picks it up again

    rig.curve.run();
    rig.fans.cpu = 35; // set by hand, not yet noticed
    rig.curve.release();
    CHECK(rig.boost(35, 0));

    rig.on();
    rig.temps(85, 80);
    rig.curve.changeMode([] {});
    CHECK(rig.curve.handleRequest("off") == "ok");
    CHECK(rig.boost(0, 0)); // also right after a mode change

    rig.on();
    rig.temps(85, 80);
    rig.curve.disable();
    CHECK(rig.boost(0, 0));
    CHECK(!rig.settings.curveEnabled);
}

void takesOverAfterACrash() {
    Rig rig;
    rig.settings.curveEnabled = true;  // as loaded at startup
    rig.fans.cpu = rig.fans.gpu = 100; // left behind
    rig.curve.run();
    CHECK(rig.boost(0, 0));
}
} // namespace

int main() {
    offByDefault();
    refusesWithoutSensors();
    followsTemperatures();
    pausesInGmode();
    neverLowersGmodesFullBoost();
    gmodeStartingDuringAWrite();
    turnsOffWhenSetByHand();
    gmodeSeenLate();
    sensorTrouble();
    handsFansBack();
    takesOverAfterACrash();
    std::filesystem::remove(AWCC_CONFIG_PATH);
    return failures != 0;
}
