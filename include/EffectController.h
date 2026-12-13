#pragma once
#include "DarfonKeyboard.h"
#include "LightFX.h"
#include "LightingTypes.h"
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <loguru.hpp>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

class EffectController {
  public:
    explicit EffectController(LightFX &lightfx) : m_lightfx(lightfx) {
        m_lightfx.deviceOpen();
        LOG_S(INFO) << "Effect Controller initialized";
    }

    ~EffectController();

    EffectController(const EffectController &) = delete;
    EffectController &operator=(const EffectController &) = delete;

    // Backwards-compatible fallback configuration
    void setZones(const std::vector<uint8_t> &kbdZones);

    // Rich multi-controller named zone configuration
    void configureZones(const std::vector<ZoneDefinition> &zones,
                        const DarfonKeyboardConfig &darfonCfg);

    // Whole-system convenience controls (backwards-compatible)
    void Brightness(uint8_t value);
    void StaticColor(uint32_t color);
    void Breathe(uint32_t color);
    void Spectrum(uint16_t duration);
    void Wave(uint32_t color);
    void Rainbow(uint16_t duration);
    void BackAndForth(uint32_t color);
    void DefaultBlue();
    void ScanZones();
    int getBrightness();

    // Per-zone & group controls ("all", "chassis"/"elc", "keyboard"/"kbd", or
    // zone id/name)
    bool applyTargetEffect(std::string_view target, LightingEffect effect,
                           uint32_t color, uint16_t duration = 1000);
    bool applyTargetBrightness(std::string_view target, uint8_t value);
    bool setZoneEnabled(std::string_view zoneId, bool enabled);

    // Live animation loop for Darfon keyboard effects (used by GUI)
    void startAnimationLoop();
    void stopAnimationLoop();

    // Introspection for GUI & CLI
    [[nodiscard]] const std::vector<ZoneDefinition> &getZones() const {
        return m_zones;
    }
    [[nodiscard]] ZoneState getZoneState(const std::string &zoneId) const;
    [[nodiscard]] bool hasDarfonKeyboard() const {
        return m_darfon.isAvailable();
    }
    [[nodiscard]] bool hasElcController() const {
        return m_lightfx.isAvailable();
    }
    [[nodiscard]] bool hasControllerType(LightingControllerType type) const;

  private:
    LightFX &m_lightfx;
    DarfonKeyboard m_darfon;
    DarfonKeyboardConfig m_darfonConfig;

    std::string m_brightnessFile = "/etc/awcc/brightness";
    static constexpr uint8_t m_actionColor = 0x00;
    static constexpr uint8_t m_actionMorph = 0x02;

    std::vector<uint8_t> m_zoneAll = {0x00, 0x01, 0x02, 0x03};
    std::vector<ZoneDefinition> m_zones;
    std::unordered_map<std::string, ZoneState> m_zoneStates;

    mutable std::mutex m_stateMutex;
    std::atomic<bool> m_animRunning{false};
    std::thread m_animThread;
    std::condition_variable m_animCv;

    std::vector<size_t> resolveTargetIndicesLocked(std::string_view target) const;
    void commitElcZonesLocked();
    void commitDarfonFrameLocked(double elapsedSec, bool withReset);
    [[nodiscard]] bool hasAnimatedDarfonZoneLocked() const;

    std::string getStateFilePath() const;
    void loadStateLocked();
    void saveStateLocked() const;
    void saveBrightnessFile(uint8_t value) const;
};
