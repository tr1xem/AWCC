#include "FanCurve.h"
#include "Thermals.h"

#include <algorithm>
#include <loguru.hpp>
#include <utility>

using namespace std::chrono_literals;

namespace {
constexpr auto INTERVAL = 2s;
// The boost drops only after the temperature has fallen this far.
constexpr int HYSTERESIS = 3;
// A temperature no sensor reports: the next run writes the target again.
constexpr int REWRITE = 1000;
} // namespace

int FanCurveControl::run() {
    const std::lock_guard lock(m_modeMutex);
    if (!m_settings.curveEnabled)
        return -1;
    const auto now = std::chrono::steady_clock::now();
    if (now >= m_next) {
        m_tick();
        m_next = now + INTERVAL;
        if (!m_settings.curveEnabled)
            return -1;
    }
    return static_cast<int>(
        std::chrono::ceil<std::chrono::milliseconds>(m_next - now).count());
}

// An enabled curve owns the boost outside G-Mode. Whatever it finds before its
// first write, e.g. left by a crash, is taken over.
void FanCurveControl::m_tick() {
    if (m_thermals.isGmodeActive()) {
        m_forget();
        return;
    }
    const std::vector<SensorReading> temps = m_thermals.readTemps();

    // False if the boost was set by somebody else.
    const auto follow = [&](Group &group, const Curve &curve,
                            std::string_view sensor, auto getBoost,
                            auto setBoost) {
        const int current = getBoost();
        if (current < 0) // unreadable: change nothing
            return true;
        // Not what the curve wrote, and not a reset to 0. Believed the second
        // time, as G-Mode may have switched on since it was checked.
        if (group.boost >= 0 && current != group.boost && current != 0)
            return !std::exchange(group.foreign, true);
        group.foreign = false;

        // False if G-Mode started meanwhile: it wants full boost.
        const auto write = [&](int boost) {
            setBoost(boost);
            if (!m_thermals.isGmodeActive())
                return true;
            setBoost(100);
            group = {};
            return false;
        };
        const auto temp =
            std::ranges::find(temps, sensor, &SensorReading::name);
        if (temp == temps.end()) {
            // Retried until it reads back as 0.
            if (current != 0) {
                LOG_S(WARNING) << "No " << sensor
                               << " temperature, leaving its fans to the "
                                  "firmware";
                write(0);
            }
            return true;
        }
        const int target = boostAt(curve, temp->value);
        // `current` differs after a reset, e.g. leaving G-Mode.
        if (current == group.boost &&
            (target == group.boost ||
             (target < group.boost &&
              temp->value > group.temperature - HYSTERESIS)))
            return true;
        if (!write(target))
            return true;
        // Keep what the fans report, so a failed write is not taken for a
        // change by hand, and is retried.
        group.boost = getBoost();
        group.temperature = group.boost == target ? temp->value : REWRITE;
        return true;
    };

    if (!follow(
            m_cpu, m_settings.cpuCurve, "CPU",
            [this] { return m_thermals.getCpuBoost(); },
            [this](int boost) { m_thermals.setCpuBoost(boost); }) ||
        !follow(
            m_gpu, m_settings.gpuCurve, "GPU",
            [this] { return m_thermals.getGpuBoost(); },
            [this](int boost) { m_thermals.setGpuBoost(boost); })) {
        m_releaseLocked();
        m_turnOff();
    }
}

void FanCurveControl::m_turnOff() {
    LOG_S(INFO) << "Fan boost set by hand: the fan curve is now off";
    m_forget();
    m_settings.curveEnabled = false;
    if (!m_settings.save())
        LOG_S(ERROR) << "The fan curve will be on again after a restart";
}

void FanCurveControl::m_forget() {
    m_cpu = {};
    m_gpu = {};
}

// Hands the fans of an enabled curve back to the firmware. Also what a mode
// change made it forget, but neither a boost set by hand nor G-Mode's full one.
void FanCurveControl::m_releaseLocked() {
    if (!m_settings.curveEnabled)
        return;
    const bool gmode = m_thermals.isGmodeActive();
    const auto handBack = [gmode](const Group &group, int current,
                                  auto setBoost) {
        const bool byHand =
            group.boost >= 0 && current >= 0 && current != group.boost;
        if (current != 0 && !byHand && !(gmode && current >= 100))
            setBoost(0);
    };
    handBack(m_cpu, m_thermals.getCpuBoost(),
             [this](int boost) { m_thermals.setCpuBoost(boost); });
    handBack(m_gpu, m_thermals.getGpuBoost(),
             [this](int boost) { m_thermals.setGpuBoost(boost); });
    m_forget();
}

void FanCurveControl::release() {
    const std::lock_guard lock(m_modeMutex);
    m_releaseLocked();
}

void FanCurveControl::changeMode(const std::function<void()> &change) {
    const std::lock_guard lock(m_modeMutex);
    change();
    m_forget();
    // A switch may take two requests, e.g. G-Mode and then its mode code.
    m_next = std::chrono::steady_clock::now() + INTERVAL;
}

void FanCurveControl::disable() {
    const std::lock_guard lock(m_modeMutex);
    if (!m_settings.curveEnabled)
        return;
    m_releaseLocked();
    m_turnOff();
}

std::string FanCurveControl::handleRequest(std::string_view request) {
    const std::lock_guard lock(m_modeMutex);
    if (request == "on") {
        if (m_thermals.readTemps().empty() || m_thermals.getCpuBoost() < 0)
            return "unsupported";
        m_settings.curveEnabled = true;
        m_forget();
        m_next = {};
    } else if (request == "off") {
        m_releaseLocked();
        m_settings.curveEnabled = false;
    } else if (request.starts_with("cpu ") || request.starts_with("gpu ")) {
        auto curve = parseCurve(request.substr(4));
        if (!curve)
            return "error";
        (request.starts_with("cpu ") ? m_settings.cpuCurve
                                     : m_settings.gpuCurve) = std::move(*curve);
        // Apply at once, without waiting for the hysteresis.
        m_cpu.temperature = m_gpu.temperature = REWRITE;
        m_next = {};
    } else {
        return "error";
    }
    return m_settings.save() ? "ok" : "unsaved";
}
