#include "EffectController.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <map>
#include <nlohmann/json.hpp>
#include <numbers>
#include <random>
#include <string>
#include <sys/stat.h>
#include <vector>

using json = nlohmann::json;

namespace {

std::string toLowerCopy(std::string_view input) {
    std::string out(input);
    std::ranges::transform(out, out.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return out;
}

uint32_t hsvToRgb(double hDeg, double s, double v) {
    double h = std::fmod(hDeg, 360.0);
    if (h < 0.0) {
        h += 360.0;
    }
    const double c = v * s;
    const double x = c * (1.0 - std::fabs(std::fmod(h / 60.0, 2.0) - 1.0));
    const double m = v - c;

    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    if (h < 60.0) {
        r = c;
        g = x;
    } else if (h < 120.0) {
        r = x;
        g = c;
    } else if (h < 180.0) {
        g = c;
        b = x;
    } else if (h < 240.0) {
        g = x;
        b = c;
    } else if (h < 300.0) {
        r = x;
        b = c;
    } else {
        r = c;
        b = x;
    }

    const auto ri = static_cast<uint32_t>(std::clamp((r + m) * 255.0, 0.0, 255.0));
    const auto gi = static_cast<uint32_t>(std::clamp((g + m) * 255.0, 0.0, 255.0));
    const auto bi = static_cast<uint32_t>(std::clamp((b + m) * 255.0, 0.0, 255.0));
    return (ri << 16) | (gi << 8) | bi;
}

uint32_t scaleColor(uint32_t color, double factor) {
    factor = std::clamp(factor, 0.0, 1.0);
    const auto r = static_cast<uint32_t>(
        std::clamp(((color >> 16) & 0xFF) * factor, 0.0, 255.0));
    const auto g = static_cast<uint32_t>(
        std::clamp(((color >> 8) & 0xFF) * factor, 0.0, 255.0));
    const auto b =
        static_cast<uint32_t>(std::clamp((color & 0xFF) * factor, 0.0, 255.0));
    return (r << 16) | (g << 8) | b;
}

uint32_t computeDarfonLedColor(const ZoneState &state, double normX,
                               double elapsedSec) {
    uint32_t baseColor = 0;
    switch (state.effect) {
    case LightingEffect::Static:
        baseColor = state.color;
        break;
    case LightingEffect::DefaultBlue:
        baseColor = 0x00FFFF;
        break;
    case LightingEffect::Off:
        baseColor = 0x000000;
        break;
    case LightingEffect::Breathe: {
        const double period = std::max(0.5, state.duration / 333.0);
        const double phase =
            0.5 + 0.5 * std::cos((2.0 * std::numbers::pi * elapsedSec) / period);
        baseColor = scaleColor(state.color, 0.12 + 0.88 * phase);
        break;
    }
    case LightingEffect::Spectrum: {
        const double speed = 360.0 / std::max(2.0, state.duration / 160.0);
        baseColor = hsvToRgb(elapsedSec * speed, 1.0, 1.0);
        break;
    }
    case LightingEffect::Rainbow: {
        const double speed = 360.0 / std::max(1.5, state.duration / 180.0);
        baseColor = hsvToRgb((normX * 360.0) - (elapsedSec * speed), 1.0, 1.0);
        break;
    }
    case LightingEffect::Wave: {
        const double pos = std::fmod(elapsedSec * 0.6, 1.0);
        double dist = std::fabs(normX - pos);
        dist = std::min(dist, 1.0 - dist);
        const double intensity = 0.15 + 0.85 * std::exp(-(dist * dist) / 0.035);
        baseColor = scaleColor(state.color, intensity);
        break;
    }
    case LightingEffect::BackAndForth: {
        const double pos =
            0.5 - 0.5 * std::cos(elapsedSec * 2.5); // 0 -> 1 -> 0
        const double dist = std::fabs(normX - pos);
        const double intensity = 0.15 + 0.85 * std::exp(-(dist * dist) / 0.03);
        baseColor = scaleColor(state.color, intensity);
        break;
    }
    }

    return scaleColor(baseColor, static_cast<double>(state.brightness) / 100.0);
}

uint32_t m_randomColor() {
    static const uint32_t colors[] = {
        0xFF0000, // Red
        0x00FF00, // Green
        0x0000FF, // Blue
        0xFFFF00, // Yellow
        0xFF00FF, // Magenta
        0x00FFFF, // Cyan
        0xFF8000, // Orange
        0x8000FF, // Purple
    };

    static std::random_device rd;
    static std::mt19937 gen(rd());
    std::uniform_int_distribution<size_t> dist(0, std::size(colors) - 1);
    return colors[dist(gen)];
}

} // namespace

EffectController::~EffectController() {
    stopAnimationLoop();
    m_darfon.close();
    m_lightfx.deviceClose();
    LOG_S(INFO) << "Effect Controller deinitialized";
}

void EffectController::setZones(const std::vector<uint8_t> &kbdZones) {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_zoneAll = kbdZones;
    if (m_zones.empty()) {
        for (size_t i = 0; i < m_zoneAll.size(); ++i) {
            ZoneDefinition def;
            def.id = std::format("zone_{}", i + 1);
            def.name = std::format("Zone {}", i + 1);
            def.controller = LightingControllerType::ELC;
            def.leds = {m_zoneAll[i]};
            m_zones.push_back(std::move(def));
            m_zoneStates[m_zones.back().id] = ZoneState{};
        }
    }
    LOG_S(INFO) << "Keyboard zones updated to " << m_zoneAll.size() << " zones";
}

void EffectController::configureZones(const std::vector<ZoneDefinition> &zones,
                                      const DarfonKeyboardConfig &darfonCfg) {
    const auto defaultBrightness =
        static_cast<uint8_t>(std::clamp(getBrightness(), 0, 100));

    std::lock_guard<std::mutex> lock(m_stateMutex);
    m_darfonConfig = darfonCfg;
    if (m_darfonConfig.configured) {
        m_darfon.open(m_darfonConfig.vendorId, m_darfonConfig.productId);
    }

    m_zones.clear();
    m_zoneAll.clear();
    m_zoneStates.clear();
    for (const auto &z : zones) {
        // Only expose Darfon virtual zones if the Darfon keyboard is actually
        // present and accessible (e.g. skip on 4-zone non-Darfon SKUs).
        if (z.controller == LightingControllerType::Darfon &&
            !m_darfon.isAvailable()) {
            continue;
        }
        m_zones.push_back(z);
        if (z.controller == LightingControllerType::ELC) {
            for (uint8_t led : z.leds) {
                if (std::ranges::find(m_zoneAll, led) == m_zoneAll.end()) {
                    m_zoneAll.push_back(led);
                }
            }
        }
        ZoneState st;
        st.brightness = defaultBrightness;
        st.enabled = !z.overlay;
        m_zoneStates[z.id] = st;
    }

    loadStateLocked();
    LOG_S(INFO) << "Configured " << m_zones.size()
                << " named lighting zones (ELC="
                << (m_lightfx.isAvailable() ? "ready" : "none") << ", Darfon="
                << (m_darfon.isAvailable() ? "ready" : "none") << ")";
}

bool EffectController::hasControllerType(LightingControllerType type) const {
    return std::ranges::any_of(
        m_zones, [type](const ZoneDefinition &z) { return z.controller == type; });
}

ZoneState EffectController::getZoneState(const std::string &zoneId) const {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    auto it = m_zoneStates.find(zoneId);
    if (it != m_zoneStates.end()) {
        return it->second;
    }
    return ZoneState{};
}

std::vector<size_t>
EffectController::resolveTargetIndicesLocked(std::string_view target) const {
    const std::string key = toLowerCopy(target);
    std::vector<size_t> indices;

    if (key.empty() || key == "all") {
        indices.reserve(m_zones.size());
        for (size_t i = 0; i < m_zones.size(); ++i) {
            indices.push_back(i);
        }
        return indices;
    }

    if (key == "chassis" || key == "elc") {
        for (size_t i = 0; i < m_zones.size(); ++i) {
            if (m_zones[i].controller == LightingControllerType::ELC) {
                indices.push_back(i);
            }
        }
        return indices;
    }

    if (key == "keyboard" || key == "kbd") {
        for (size_t i = 0; i < m_zones.size(); ++i) {
            if (m_zones[i].controller == LightingControllerType::Darfon) {
                indices.push_back(i);
            }
        }
        return indices;
    }

    for (size_t i = 0; i < m_zones.size(); ++i) {
        if (toLowerCopy(m_zones[i].id) == key ||
            toLowerCopy(m_zones[i].name) == key) {
            indices.push_back(i);
            return indices;
        }
    }
    return indices;
}

bool EffectController::applyTargetEffect(std::string_view target,
                                         LightingEffect effect, uint32_t color,
                                         uint16_t duration) {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    const auto indices = resolveTargetIndicesLocked(target);
    if (indices.empty()) {
        LOG_S(ERROR) << "Unknown lighting target: " << target;
        return false;
    }

    const std::string key = toLowerCopy(target);
    const bool isGroupTarget =
        (key.empty() || key == "all" || key == "chassis" || key == "elc" ||
         key == "keyboard" || key == "kbd");

    bool touchElc = false;
    bool touchDarfon = false;

    for (size_t idx : indices) {
        const auto &zone = m_zones[idx];
        auto &st = m_zoneStates[zone.id];
        st.effect = effect;
        st.color = color & 0xFFFFFF;
        st.duration = duration;
        if (zone.overlay) {
            // Group updates sync the whole keyboard cleanly by clearing
            // independent overlay overrides; targeting the overlay directly
            // enables it automatically.
            st.enabled = !isGroupTarget;
        } else {
            st.enabled = true;
        }

        if (zone.controller == LightingControllerType::ELC) {
            touchElc = true;
        } else {
            touchDarfon = true;
        }
    }

    if (touchElc) {
        commitElcZonesLocked();
    }
    if (touchDarfon) {
        commitDarfonFrameLocked(0.0, true);
        m_animCv.notify_all();
    }
    saveStateLocked();
    return true;
}

bool EffectController::applyTargetBrightness(std::string_view target,
                                             uint8_t value) {
    value = std::min<uint8_t>(value, 100);
    std::lock_guard<std::mutex> lock(m_stateMutex);
    const auto indices = resolveTargetIndicesLocked(target);
    if (indices.empty()) {
        LOG_S(ERROR) << "Unknown lighting target for brightness: " << target;
        return false;
    }

    bool touchElc = false;
    bool touchDarfon = false;

    for (size_t idx : indices) {
        const auto &zone = m_zones[idx];
        m_zoneStates[zone.id].brightness = value;
        if (zone.controller == LightingControllerType::ELC) {
            touchElc = true;
        } else {
            touchDarfon = true;
        }
    }

    if (touchElc && m_lightfx.isAvailable()) {
        m_lightfx.deviceAcquire();
        for (size_t idx : indices) {
            const auto &zone = m_zones[idx];
            if (zone.controller == LightingControllerType::ELC) {
                m_lightfx.SendSetDim(static_cast<uint8_t>(100 - value),
                                     zone.leds);
            }
        }
        m_lightfx.deviceRelease();
    }

    if (touchDarfon) {
        const std::string key = toLowerCopy(target);
        if (key.empty() || key == "all" || key == "keyboard" || key == "kbd") {
            // Reload persisted user state first so daemon hotkeys (Fn+F7)
            // don't overwrite user colors when adjusting brightness.
            loadStateLocked();
            for (size_t idx : indices) {
                m_zoneStates[m_zones[idx].id].brightness = value;
            }
        }
        commitDarfonFrameLocked(0.0, true);
    }

    const std::string key = toLowerCopy(target);
    if (key.empty() || key == "all" || key == "keyboard" || key == "kbd") {
        saveBrightnessFile(value);
    }

    saveStateLocked();
    LOG_S(INFO) << "Brightness for target '" << target << "' set to "
                << static_cast<int>(value) << "%";
    return true;
}

bool EffectController::setZoneEnabled(std::string_view zoneId, bool enabled) {
    std::lock_guard<std::mutex> lock(m_stateMutex);
    const auto indices = resolveTargetIndicesLocked(zoneId);
    if (indices.empty()) {
        return false;
    }

    bool touchElc = false;
    bool touchDarfon = false;
    for (size_t idx : indices) {
        const auto &zone = m_zones[idx];
        m_zoneStates[zone.id].enabled = enabled;
        if (zone.controller == LightingControllerType::ELC) {
            touchElc = true;
        } else {
            touchDarfon = true;
        }
    }

    if (touchElc) {
        commitElcZonesLocked();
    }
    if (touchDarfon) {
        commitDarfonFrameLocked(0.0, true);
        m_animCv.notify_all();
    }
    saveStateLocked();
    return true;
}

void EffectController::commitElcZonesLocked() {
    if (!m_lightfx.isAvailable()) {
        return;
    }

    std::vector<size_t> elcIndices;
    for (size_t i = 0; i < m_zones.size(); ++i) {
        if (m_zones[i].controller == LightingControllerType::ELC) {
            elcIndices.push_back(i);
        }
    }
    if (elcIndices.empty()) {
        return;
    }

    constexpr std::array<uint32_t, 7> rainbowColors = {
        0xFF0000, // Red
        0xFFA500, // Orange
        0xFFFF00, // Yellow
        0x008000, // Green
        0x00BFFF, // Sky Blue
        0x0000FF, // Blue
        0x800080  // Purple
    };

    const size_t elcCount = elcIndices.size();
    std::vector<size_t> bkfSequence;
    if (elcCount > 1) {
        for (size_t i = 0; i < elcCount; ++i)
            bkfSequence.push_back(i);
        for (size_t i = elcCount - 2; i > 0; --i)
            bkfSequence.push_back(i);
    }

    m_lightfx.deviceAcquire();
    for (size_t idx : elcIndices) {
        const auto &zone = m_zones[idx];
        const auto &st = m_zoneStates[zone.id];
        const uint8_t dim =
            st.enabled ? static_cast<uint8_t>(100 - std::min<uint8_t>(st.brightness, 100))
                       : 100;
        m_lightfx.SendSetDim(dim, zone.leds);
    }

    m_lightfx.SendAnimationRemove(0x0061);
    m_lightfx.SendAnimationConfigStart(0x0061);

    for (size_t pos = 0; pos < elcCount; ++pos) {
        const auto &zone = m_zones[elcIndices[pos]];
        const auto &st = m_zoneStates[zone.id];
        const uint16_t dur = std::max<uint16_t>(st.duration, 100);

        m_lightfx.SendZoneSelect(1, zone.leds);

        if (!st.enabled || st.effect == LightingEffect::Off) {
            m_lightfx.SendAddAction(m_actionColor, 1, 2, 0x000000);
            continue;
        }

        switch (st.effect) {
        case LightingEffect::Static:
            m_lightfx.SendAddAction(m_actionColor, 1, 2, st.color);
            break;
        case LightingEffect::DefaultBlue:
            m_lightfx.SendAddAction(m_actionColor, 2000, 250, 0x00FFFF);
            break;
        case LightingEffect::Breathe:
            m_lightfx.SendAddAction(m_actionMorph, 500, 64, st.color);
            m_lightfx.SendAddAction(m_actionMorph, 2000, 64, st.color);
            m_lightfx.SendAddAction(m_actionMorph, 500, 64, 0);
            m_lightfx.SendAddAction(m_actionMorph, 2000, 64, 0);
            break;
        case LightingEffect::Spectrum:
            for (uint32_t c : rainbowColors) {
                m_lightfx.SendAddAction(m_actionMorph, dur, 64, c);
            }
            break;
        case LightingEffect::Rainbow:
            for (size_t j = 0; j < rainbowColors.size(); ++j) {
                const size_t colorIdx = (pos + j) % rainbowColors.size();
                m_lightfx.SendAddAction(m_actionMorph, dur, 64,
                                        rainbowColors[colorIdx]);
            }
            break;
        case LightingEffect::Wave:
            if (elcCount > 1) {
                for (size_t j = 0; j < elcCount; ++j) {
                    m_lightfx.SendAddAction(m_actionMorph, 500, 64,
                                            (pos == j) ? st.color : 0);
                }
            } else {
                m_lightfx.SendAddAction(m_actionMorph, 500, 64, st.color);
                m_lightfx.SendAddAction(m_actionMorph, 500, 64, 0);
            }
            break;
        case LightingEffect::BackAndForth:
            if (elcCount > 1) {
                for (size_t step : bkfSequence) {
                    m_lightfx.SendAddAction(m_actionMorph, 500, 64,
                                            (pos == step) ? st.color : 0);
                }
            } else {
                m_lightfx.SendAddAction(m_actionColor, 1, 2, st.color);
            }
            break;
        case LightingEffect::Off:
            m_lightfx.SendAddAction(m_actionColor, 1, 2, 0x000000);
            break;
        }
    }

    m_lightfx.SendAnimationConfigSave(0x0061);
    m_lightfx.SendAnimationSetDefault(0x0061);
    m_lightfx.deviceRelease();
}

void EffectController::commitDarfonFrameLocked(double elapsedSec,
                                               bool withReset) {
    if (!m_darfon.isAvailable() || m_darfonConfig.maxLed == 0) {
        return;
    }

    const size_t maxLed = m_darfonConfig.maxLed;
    const uint8_t stride = std::max<uint8_t>(m_darfonConfig.cols, 1);
    const double visualMaxCol = 15.0; // 16 physical columns (0..15) on m15 R4

    std::vector<DarfonLedColor> frame(maxLed);
    for (size_t i = 0; i < maxLed; ++i) {
        frame[i] = DarfonLedColor{static_cast<uint8_t>(i + 1), 0, 0, 0};
    }

    auto paintZone = [&](const ZoneDefinition &zone) {
        const auto &st = m_zoneStates[zone.id];
        if (!st.enabled) {
            return;
        }
        for (uint8_t ledId : zone.leds) {
            if (ledId == 0 || ledId > maxLed) {
                continue;
            }
            const uint8_t col = static_cast<uint8_t>((ledId - 1) % stride);
            const double normX =
                std::clamp(static_cast<double>(col) / visualMaxCol, 0.0, 1.0);
            const uint32_t rgb = computeDarfonLedColor(st, normX, elapsedSec);
            frame[ledId - 1] = DarfonLedColor{
                ledId,
                static_cast<uint8_t>((rgb >> 16) & 0xFF),
                static_cast<uint8_t>((rgb >> 8) & 0xFF),
                static_cast<uint8_t>(rgb & 0xFF),
            };
        }
    };

    // Paint base zones first, then active overlay zones (e.g. WASD) on top.
    for (const auto &z : m_zones) {
        if (z.controller == LightingControllerType::Darfon && !z.overlay) {
            paintZone(z);
        }
    }
    for (const auto &z : m_zones) {
        if (z.controller == LightingControllerType::Darfon && z.overlay) {
            paintZone(z);
        }
    }

    m_darfon.applyFrame(frame, withReset);
}

bool EffectController::hasAnimatedDarfonZoneLocked() const {
    if (!m_darfon.isAvailable()) {
        return false;
    }
    for (const auto &z : m_zones) {
        if (z.controller != LightingControllerType::Darfon) {
            continue;
        }
        auto it = m_zoneStates.find(z.id);
        if (it == m_zoneStates.end() || !it->second.enabled) {
            continue;
        }
        const auto eff = it->second.effect;
        if (eff == LightingEffect::Breathe || eff == LightingEffect::Spectrum ||
            eff == LightingEffect::Wave || eff == LightingEffect::Rainbow ||
            eff == LightingEffect::BackAndForth) {
            return true;
        }
    }
    return false;
}

void EffectController::startAnimationLoop() {
    if (!m_darfon.isAvailable()) {
        return;
    }
    if (m_animRunning.exchange(true)) {
        return;
    }

    m_animThread = std::thread([this]() {
        const auto startTime = std::chrono::steady_clock::now();
        while (m_animRunning.load()) {
            std::unique_lock<std::mutex> lock(m_stateMutex);
            if (!hasAnimatedDarfonZoneLocked()) {
                m_animCv.wait(lock, [this]() {
                    return !m_animRunning.load() ||
                           hasAnimatedDarfonZoneLocked();
                });
                if (!m_animRunning.load()) {
                    break;
                }
            }
            const double elapsed =
                std::chrono::duration<double>(std::chrono::steady_clock::now() -
                                              startTime)
                    .count();
            commitDarfonFrameLocked(elapsed, false);
            lock.unlock();
            std::this_thread::sleep_for(std::chrono::milliseconds(65));
        }
    });
}

void EffectController::stopAnimationLoop() {
    if (!m_animRunning.exchange(false)) {
        return;
    }
    m_animCv.notify_all();
    if (m_animThread.joinable()) {
        m_animThread.join();
    }
}

std::string EffectController::getStateFilePath() const {
    if (const char *xdg = std::getenv("XDG_CONFIG_HOME");
        xdg != nullptr && xdg[0] != '\0') {
        return std::string(xdg) + "/awcc/lighting_state.json";
    }
    if (const char *home = std::getenv("HOME");
        home != nullptr && home[0] != '\0') {
        return std::string(home) + "/.config/awcc/lighting_state.json";
    }
    return "/etc/awcc/lighting_state.json";
}

void EffectController::loadStateLocked() {
    const std::string path = getStateFilePath();
    std::ifstream ifs(path);
    if (!ifs.is_open()) {
        return;
    }

    try {
        json j;
        ifs >> j;
        if (!j.contains("zones") || !j["zones"].is_object()) {
            return;
        }
        const auto &zonesJson = j["zones"];
        for (const auto &z : m_zones) {
            if (!zonesJson.contains(z.id) || !zonesJson[z.id].is_object()) {
                continue;
            }
            const auto &entry = zonesJson[z.id];
            ZoneState &st = m_zoneStates[z.id];
            if (entry.contains("effect") && entry["effect"].is_string()) {
                st.effect =
                    parseLightingEffectKey(entry["effect"].get<std::string>());
            }
            if (entry.contains("color") && entry["color"].is_number_unsigned()) {
                st.color = entry["color"].get<uint32_t>() & 0xFFFFFF;
            }
            if (entry.contains("brightness") &&
                entry["brightness"].is_number_unsigned()) {
                st.brightness =
                    std::min<uint8_t>(entry["brightness"].get<uint8_t>(), 100);
            }
            if (entry.contains("duration") &&
                entry["duration"].is_number_unsigned()) {
                st.duration = entry["duration"].get<uint16_t>();
            }
            if (entry.contains("enabled") && entry["enabled"].is_boolean()) {
                st.enabled = entry["enabled"].get<bool>();
            }
        }
    } catch (const std::exception &e) {
        LOG_S(WARNING) << "Failed to parse lighting state from " << path << ": "
                       << e.what();
    }
}

void EffectController::saveStateLocked() const {
    const std::string path = getStateFilePath();
    try {
        std::filesystem::path p(path);
        if (p.has_parent_path()) {
            std::filesystem::create_directories(p.parent_path());
        }
        json j;
        json zonesJson = json::object();
        for (const auto &z : m_zones) {
            auto it = m_zoneStates.find(z.id);
            if (it == m_zoneStates.end()) {
                continue;
            }
            const auto &st = it->second;
            zonesJson[z.id] = {
                {"effect", lightingEffectKey(st.effect)},
                {"color", st.color},
                {"brightness", st.brightness},
                {"duration", st.duration},
                {"enabled", st.enabled},
            };
        }
        j["zones"] = zonesJson;
        std::ofstream ofs(path, std::ios::trunc);
        if (ofs.is_open()) {
            ofs << j.dump(2);
        }
    } catch (const std::exception &e) {
        LOG_S(WARNING) << "Could not save lighting state to " << path << ": "
                       << e.what();
    }
}

void EffectController::saveBrightnessFile(uint8_t value) const {
    std::ofstream ofs(m_brightnessFile, std::ios::trunc);
    if (ofs.is_open()) {
        ofs << static_cast<int>(value);
        chmod(m_brightnessFile.c_str(), 0666);
    }
}

void EffectController::Brightness(uint8_t value) {
    applyTargetBrightness("all", value);
}

int EffectController::getBrightness() {
    std::ifstream ifs(m_brightnessFile);
    int value = 0;
    if (ifs.is_open()) {
        ifs >> value;
        value = std::clamp(value, 0, 100);
    } else {
        value = 50;
        std::ofstream ofs(m_brightnessFile, std::ios::trunc);
        if (ofs.is_open()) {
            ofs << value;
            ofs.close();
            chmod(m_brightnessFile.c_str(), 0666);
        }
    }
    return value;
}

void EffectController::StaticColor(uint32_t color) {
    applyTargetEffect("all", LightingEffect::Static, color, 1000);
}

void EffectController::Breathe(uint32_t color) {
    applyTargetEffect("all", LightingEffect::Breathe, color, 1000);
}

void EffectController::Spectrum(uint16_t duration) {
    applyTargetEffect("all", LightingEffect::Spectrum, 0x00FFFF, duration);
}

void EffectController::Wave(uint32_t color) {
    applyTargetEffect("all", LightingEffect::Wave, color, 1000);
}

void EffectController::Rainbow(uint16_t duration) {
    applyTargetEffect("all", LightingEffect::Rainbow, 0x00FFFF, duration);
}

void EffectController::BackAndForth(uint32_t color) {
    applyTargetEffect("all", LightingEffect::BackAndForth, color, 1000);
}

void EffectController::DefaultBlue() {
    applyTargetEffect("all", LightingEffect::DefaultBlue, 0x00FFFF, 1000);
}

void EffectController::ScanZones() {
    std::map<std::string, int> zonesFound;
    int maxZone = 0x8000;

    int zone = 1;
    for (; zone <= 0x20; ++zone) {
        uint32_t color = m_randomColor();
        std::vector<uint8_t> zoneVec = {static_cast<uint8_t>(zone)};

        m_lightfx.deviceAcquire();
        m_lightfx.SendSetDim(0, std::span<const uint8_t>(zoneVec));
        m_lightfx.SendAnimationConfigStart(0);
        m_lightfx.SendZoneSelect(1, std::span<const uint8_t>(zoneVec));
        m_lightfx.SendAddAction(m_actionColor, 1, 2, color);
        m_lightfx.SendAnimationConfigPlay(0);
        m_lightfx.deviceRelease();

        while (true) {
            std::cout << "Is zone 0x" << std::hex << zone
                      << " colored? (y/n): ";
            std::string reply;
            std::getline(std::cin >> std::ws, reply);

            if (!reply.empty() && (reply[0] == 'y' || reply[0] == 'Y')) {
                std::cout << "Enter a name for this zone: ";
                std::string zonename;
                std::getline(std::cin >> std::ws, zonename);
                zonesFound[zonename] = zone;
                break;
            } else if (!reply.empty() && (reply[0] == 'n' || reply[0] == 'N')) {
                break;
            } else {
                std::cout << "Please enter only 'y' or 'n'." << '\n';
            }
        }
    }
    for (zone = 0x40; zone <= maxZone; zone *= 2) {
        std::vector<uint8_t> zoneVec = {static_cast<uint8_t>(zone)};
        uint32_t color = m_randomColor();

        m_lightfx.deviceAcquire();
        m_lightfx.SendSetDim(0, std::span<const uint8_t>(zoneVec));
        m_lightfx.SendAnimationConfigStart(0);
        m_lightfx.SendZoneSelect(1, std::span<const uint8_t>(zoneVec));
        m_lightfx.SendAddAction(m_actionColor, 1, 2, color);
        m_lightfx.SendAnimationConfigPlay(0);
        m_lightfx.deviceRelease();

        while (true) {
            std::cout << "Is zone 0x" << std::hex << zone
                      << " colored? (y/n): ";
            std::string reply;
            std::getline(std::cin >> std::ws, reply);

            if (!reply.empty() && (reply[0] == 'y' || reply[0] == 'Y')) {
                std::cout << "Enter a name for this zone: ";
                std::string zonename;
                std::getline(std::cin >> std::ws, zonename);
                zonesFound[zonename] = zone;
                break;
            } else if (!reply.empty() && (reply[0] == 'n' || reply[0] == 'N')) {
                break;
            } else {
                std::cout << "Please enter only 'y' or 'n'." << '\n';
            }
        }
    }

    std::cout << "Zones found:\n";
    for (const auto &z : zonesFound) {
        std::cout << z.first << ": 0x" << std::hex << z.second << "\n";
    }
}
