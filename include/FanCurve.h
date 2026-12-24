#pragma once
#include "Settings.h"
#include <chrono>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>

class Thermals;

// Daemon side: drives the fan boost from the temperatures. Boost only adds to
// the firmware's own fan control, so 0 hands the fans back to the firmware.
class FanCurveControl {
  public:
    FanCurveControl(Thermals &thermals, Settings &settings)
        : m_thermals(thermals), m_settings(settings) {}

    // Does due work and returns the milliseconds until the next, -1 if off.
    int run();
    // "on", "off", "cpu <points>" or "gpu <points>". Replies "ok", "unsaved",
    // "unsupported" or "error".
    std::string handleRequest(std::string_view request);
    // The boost is being set by hand: hand the fans back and turn off.
    void disable();
    // Hands the fans back to the firmware without changing the settings.
    void release();
    // Runs a thermal mode change while the curve is not writing, then has it
    // look at the fans afresh.
    void changeMode(const std::function<void()> &change);

  private:
    struct Group {
        int boost{-1};     // what the curve last wrote, -1 before the first
        int temperature{}; // the temperature it was written for
        bool foreign{};    // last seen at a value the curve did not write
    };
    void m_tick();
    void m_forget();
    void m_releaseLocked();
    void m_turnOff();

    Thermals &m_thermals;
    Settings &m_settings;
    Group m_cpu;
    Group m_gpu;
    std::chrono::steady_clock::time_point m_next;
    std::mutex m_modeMutex;
};
