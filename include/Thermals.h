#pragma once
#include "AcpiUtils.h"
#include "database.h"
#include <string>
#include <unordered_map>
#include <vector>

struct SensorReading {
    std::string name;
    int value;
};

struct Sensors {
    std::vector<SensorReading> temps; // degrees Celsius
    std::vector<SensorReading> fans;  // RPM
};

class Thermals {
  private:
    enum class FanKind : std::uint8_t { Cpu, Gpu };
    [[nodiscard]] std::vector<int> m_acpiFanIds(FanKind kind) const;
    void m_setBoost(FanKind kind, int boost);
    int m_getBoost(FanKind kind);
    void m_syncPowerProfile(ThermalModes mode);
    bool m_isAuroraR11{false};
    static ThermalModeSet m_mapToBitset(ThermalModes mode);
    const char *m_thermalModeToName(ThermalModes mode);

    std::unordered_map<ThermalModes, std::uint16_t> m_modeToSetCode;
    std::unordered_map<std::uint16_t, ThermalModes> m_getCodeToMode;
    std::unordered_map<ThermalModes, std::string> m_modeToName;

    void initializeThermalModes();
    void patchModes(const std::string &deviceName);

    AcpiUtils &m_acpiUtils; // reference to external AcpiUtils
    ThermalModes m_currentMode;
    ThermalModes m_defaultMode{ThermalModes::Balanced};

  public:
    Thermals(AcpiUtils &acpiUtils);
    ~Thermals();
    void setThermalMode(ThermalModes mode);
    bool supportsThemeralMode(ThermalModes mode);
    void setCpuBoost(int boost);
    void setGpuBoost(int boost);
    int getCpuBoost();
    int getGpuBoost();
    Sensors readSensors();
    std::vector<SensorReading> readTemps(); // "CPU" and "GPU" among them
    bool isGmodeActive();
    ThermalModes getCurrentMode();

    ThermalModes queryThermalMode();
    const char *getCurrentModeName();
    void toggleGmode();

    // Static method to get thermal mode codes for testing purposes
    static std::uint16_t getThermalModeCode(ThermalModes mode);

    // Thermal mode testing functionality
    void testThermalModes();
    std::string generateThermalModesBitmap();
};
