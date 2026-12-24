#pragma once
#include "Daemon.h"
#include "database.h"
#include <bitset>
#include <string>
#include <string_view>
#include <vector>

class AcpiUtils {
  private:
    const char *m_deviceName{};
    const char *m_acpiPrefix{};
    bool m_deviceResolved{true};
    std::bitset<7> m_featureSetBits{"1111111"};
    std::bitset<8> m_thermalModeBits{"1111111"};
    std::bitset<6> m_lightingModesBits{"111111"};
    static const char *getPrefix();
    int m_resolveDevicefromDatabase();
    static bool isIntel();
    static bool isAMD();
    static bool m_writeTurbo(bool enable);
    static bool m_writeKernelBoost(int fan, int value);
    bool m_testMode{false};
    Daemon &m_daemon;

  public:
    AcpiUtils(Daemon &daemon, bool testMode = false);
    ~AcpiUtils();
    int executeAcpiCommand(int arg1, int arg2 = 0x00, int arg3 = 0x00,
                           int arg4 = 0x00);
    // Daemon side: validates one client request, performs it, returns the
    // reply.
    std::string handleRequest(std::string_view request);
    // Sets the boost of one alienware-wmi hwmon fan, through the daemon unless
    // running as root.
    bool setKernelBoost(int fan, int value);
    // Whether ACPI calls work without a polkit password prompt.
    [[nodiscard]] bool canCallUnprompted() const;
    [[nodiscard]] bool hasFeature(FeatureSet f) const;

    [[nodiscard]] bool hasThermalMode(ThermalModeSet m) const;

    [[nodiscard]] bool hasLightingMode(LightingSet l) const;
    void deviceInfo(bool unknownDevice = false);
    [[nodiscard]] bool getTurboBoost() const;
    bool setTurboBoost(bool enable);
    [[nodiscard]] const std::vector<uint8_t> &getKeyboardZones() const {
        return m_keyboardZones;
    }

  private:
    std::vector<uint8_t> m_keyboardZones = {0x00, 0x01, 0x02, 0x03};
};
