#pragma once
#include "LightFX.h"
#include <array>
#include <cstdint>
#include <functional>
#include <loguru.hpp>
#include <string>
#include <vector>

class EffectController {
  public:
    EffectController(LightFX &LightFX) : m_lightfx(LightFX) {
        m_lightfx.deviceOpen();
        LOG_S(INFO) << "Effect Controller initialized";
    };

    void setZones(const std::vector<uint8_t> &kbdZones) {
        m_zoneAll = kbdZones;
        LOG_S(INFO) << "Keyboard zones updated to " << m_zoneAll.size()
                    << " zones";
    }
    ~EffectController();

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

    // How a process without root reaches the keyboard: a request to awccd.
    void
    setKeyboardSender(std::function<std::string(const std::string &)> sender) {
        m_sendKeyboard = std::move(sender);
    }
    // Daemon side: carries out one keyboard request, returns the reply.
    std::string handleKeyboardRequest(std::string_view request);

  private:
    void m_keyboard(const std::string &request);
    std::function<std::string(const std::string &)> m_sendKeyboard;
    LightFX &m_lightfx;
    std::string m_brightnessFile = "/etc/awcc/brightness";
    static constexpr uint8_t m_actionColor = 0x00;
    static constexpr uint8_t m_actionMorph = 0x02;
    // Keyboard zones fetched from database
    std::vector<uint8_t> m_zoneAll = {0x00, 0x01, 0x02, 0x03};
};
