#pragma once
#include "LightingTypes.h"
#include <array>
#include <cstdint>
#include <mutex>
#include <span>
#include <string>

struct DarfonLedColor {
    uint8_t ledId; // 1-based LED index in the Darfon matrix (1..140)
    uint8_t r;
    uint8_t g;
    uint8_t b;
};

class DarfonKeyboard {
  public:
    DarfonKeyboard();
    ~DarfonKeyboard();

    DarfonKeyboard(const DarfonKeyboard &) = delete;
    DarfonKeyboard &operator=(const DarfonKeyboard &) = delete;

    bool open(uint16_t vendorId, uint16_t productId);
    void close();
    [[nodiscard]] bool isAvailable() const { return m_fd >= 0; }

    bool setBrightness(uint8_t brightness255);
    bool applyFrame(std::span<const DarfonLedColor> leds, bool withReset = true);

  private:
    static constexpr uint8_t m_reportId = 0xCC;
    static constexpr size_t m_packetSize = 64;
    static constexpr size_t m_maxLedsPerPacket = 15;

    static constexpr uint8_t m_cmdReset = 0x94;
    static constexpr uint8_t m_cmdStatus = 0x93;
    static constexpr uint8_t m_cmdTurnOn = 0x83;
    static constexpr uint8_t m_cmdUpdate = 0x8B;
    static constexpr uint8_t m_cmdColorBlock = 0x8C;

    int m_fd{-1};
    uint8_t m_hwBrightness{0xFF};
    bool m_initialized{false};
    std::string m_devicePath;
    mutable std::mutex m_mutex;

    static std::string findHidrawPath(uint16_t vendorId, uint16_t productId);
    bool sendFeature(std::span<const uint8_t> payload, int delayMs = 8);
    bool getFeature(std::array<uint8_t, m_packetSize> &out);
    bool handshakeLocked(bool sendReset);
};
