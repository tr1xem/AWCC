#include "Thermals.h"
#include "Hwmon.h"
#include "database.h"
#include "helper.h"
#include <algorithm>
#include <bitset>
#include <cstring>
#include <format>
#include <fstream>
#include <iostream>
#include <loguru.hpp>
#include <vector>

using std::strcmp;

namespace {
// Temperature sensor IDs of the ACPI interface.
constexpr int CPU_TEMP_SENSOR = 0x01;
constexpr int GPU_TEMP_SENSOR = 0x06;
} // namespace

Thermals::~Thermals() { LOG_S(INFO) << "Thermals Module deinitialized"; }
Thermals::Thermals(AcpiUtils &acpiUtils) : m_acpiUtils(acpiUtils) {
    m_isAuroraR11 =
        strcmp(Helper::getDeviceName(), "Alienware Aurora R11") == 0;
    initializeThermalModes();
    patchModes(Helper::getDeviceName());
    LOG_S(INFO) << "Thermals Module initialized";
}

void Thermals::setThermalMode(ThermalModes mode) {
    if (!supportsThemeralMode(mode)) {
        LOG_S(ERROR) << m_thermalModeToName(mode)
                     << " mode not supported by device, aborting";
        return;
    }

    // The G-Mode key and other clients change the mode behind our back.
    m_currentMode = queryThermalMode();
    if (mode == m_currentMode) {
        LOG_S(WARNING) << "Current thermal mode is already set to: "
                       << m_thermalModeToName(mode);
        return;
    }

    // NOTE: GMODE handle
    if (mode == ThermalModes::Gmode) {
        m_acpiUtils.executeAcpiCommand(0x25, 0x01);
    } else if (m_currentMode == ThermalModes::Gmode) {
        m_acpiUtils.executeAcpiCommand(0x25, 0x00);
    }

    LOG_S(INFO) << "Setting thermal mode to: " << m_thermalModeToName(mode);
    m_acpiUtils.executeAcpiCommand(0x15, 0x01,
                                   static_cast<int>(m_modeToSetCode[mode]));
    m_currentMode = mode;
    m_syncPowerProfile(mode);
}

void Thermals::m_syncPowerProfile(ThermalModes mode) {
    // Setting the profile makes the service write its own platform profile, so
    // the requested mode is set again afterwards. Skip both if that second call
    // would ask for a password.
    if (!m_acpiUtils.canCallUnprompted())
        return;

    // Modes without an equivalent count as balanced, so that an earlier
    // power-saver or performance profile does not stay in force. "performance"
    // would switch G-Mode on in the kernel.
    const char *profile = "balanced";
    if (mode == ThermalModes::Quiet || mode == ThermalModes::BatterySaver)
        profile = "power-saver";
    else if (mode == ThermalModes::Gmode)
        profile = "performance";

    if (Helper::setPowerProfile(profile))
        m_acpiUtils.executeAcpiCommand(0x15, 0x01,
                                       static_cast<int>(m_modeToSetCode[mode]));
}

bool Thermals::supportsThemeralMode(ThermalModes mode) {
    ThermalModeSet bit = m_mapToBitset(mode);
    return m_acpiUtils.hasThermalMode(bit);
}

const char *Thermals::m_thermalModeToName(ThermalModes mode) {
    auto it = m_modeToName.find(mode);
    if (it != m_modeToName.end()) {
        return it->second.c_str();
    }
    return "Unknown";
}

ThermalModeSet Thermals::m_mapToBitset(ThermalModes mode) {
    switch (mode) {
    case ThermalModes::Quiet:
        return ThermalModeSet::Quiet;
    case ThermalModes::Balanced:
        return ThermalModeSet::Balanced;
    case ThermalModes::Performance:
        return ThermalModeSet::Performance;
    case ThermalModes::BatterySaver:
        return ThermalModeSet::BatterySaver;
    case ThermalModes::Cool:
        return ThermalModeSet::Cool;
    case ThermalModes::FullSpeed:
        return ThermalModeSet::FullSpeed;
    case ThermalModes::Gmode:
        return ThermalModeSet::GMode;
    case ThermalModes::Manual:
        return ThermalModeSet::Manual;
    default:
        return ThermalModeSet::Manual; // fallback
    }
}

ThermalModes Thermals::queryThermalMode() {
    int result = m_acpiUtils.executeAcpiCommand(0x14, 0x0b, 0x00);

    // Use our map to look up the mode by code
    auto it = m_getCodeToMode.find(static_cast<std::uint8_t>(result));
    if (it != m_getCodeToMode.end()) {
        m_currentMode = it->second;
        return it->second;
    }

    // Fallback for unknown codes
    LOG_S(ERROR) << "Unknown thermal mode returned: 0x" << std::hex << result;
    m_currentMode = ThermalModes::Manual;
    return ThermalModes::Manual;
}

ThermalModes Thermals::getCurrentMode() { return queryThermalMode(); }
const char *Thermals::getCurrentModeName() {
    m_currentMode = queryThermalMode();
    return m_thermalModeToName(m_currentMode);
}

void Thermals::toggleGmode() {
    if (queryThermalMode() == ThermalModes::Gmode) {
        setThermalMode(m_defaultMode);
    } else {
        setThermalMode(ThermalModes::Gmode);
    }
}

std::vector<int> Thermals::m_acpiFanIds(FanKind kind) const {
    if (kind == FanKind::Cpu)
        return {0x32, 0x3b};
    // The Aurora R11 has its GPU fans at 0x36 and 0x3a.
    if (m_isAuroraR11)
        return {0x36, 0x3a};
    return {0x33, 0x3c};
}

void Thermals::m_setBoost(FanKind kind, int boost) {
    boost = std::clamp(boost, 0, 255);
    const char *label = kind == FanKind::Cpu ? "CPU Fan" : "GPU Fan";

    // The driver does not label the R11's GPU fans as such.
    size_t kernelFans = 0;
    if (const auto device = Hwmon::find(); device && !m_isAuroraR11) {
        bool written = true;
        for (const auto &fan : Hwmon::channels(*device, "fan")) {
            if (fan.label != label)
                continue;
            ++kernelFans;
            written = m_acpiUtils.setKernelBoost(fan.index, boost) && written;
        }
        if (kernelFans > 0 && written)
            return;
    }

    const std::vector<int> ids = m_acpiFanIds(kind);
    for (size_t i = 0; i < ids.size(); ++i) {
        // Not every model has a second fan: go by the driver's count, or ask.
        const bool present =
            i == 0 || (m_isAuroraR11 && kind == FanKind::Gpu) ||
            (kernelFans > 0
                 ? i < kernelFans
                 : m_acpiUtils.executeAcpiCommand(0x14, 0x0c, ids[i]) >= 0);
        if (present)
            m_acpiUtils.executeAcpiCommand(0x15, 0x02, ids[i], boost);
    }
}

int Thermals::m_getBoost(FanKind kind) {
    const char *label = kind == FanKind::Cpu ? "CPU Fan" : "GPU Fan";
    if (const auto device = Hwmon::find(); device && !m_isAuroraR11) {
        for (const auto &fan : Hwmon::channels(*device, "fan")) {
            if (fan.label != label)
                continue;
            if (const auto boost =
                    Hwmon::read(*device, "fan", fan.index, "boost"))
                return *boost;
        }
    }
    return m_acpiUtils.executeAcpiCommand(0x14, 0x0c, m_acpiFanIds(kind)[0]);
}

int Thermals::getCpuBoost() { return m_getBoost(FanKind::Cpu); }
int Thermals::getGpuBoost() { return m_getBoost(FanKind::Gpu); }

void Thermals::setCpuBoost(int boost) {
    m_setBoost(FanKind::Cpu, boost);
    LOG_S(INFO) << "Set CPU Boost to: " << boost << "%";
}
void Thermals::setGpuBoost(int boost) {
    m_setBoost(FanKind::Gpu, boost);
    LOG_S(INFO) << "Set GPU Boost to: " << boost << "%";
}

// Leaves m_currentMode alone: the G-Mode key changes it on another thread.
bool Thermals::isGmodeActive() {
    if (m_acpiUtils.canCallUnprompted()) {
        // Any code the firmware gives settles it, mapped or not.
        if (const int code = m_acpiUtils.executeAcpiCommand(0x14, 0x0b, 0x00);
            code >= 0) {
            const auto mode = m_getCodeToMode.find(code);
            return mode != m_getCodeToMode.end() &&
                   mode->second == ThermalModes::Gmode;
        }
    }
    // Without its answer, take the driver's "performance", which is how it
    // switches G-Mode on.
    std::string profile;
    std::ifstream("/sys/firmware/acpi/platform_profile") >> profile;
    return profile == "performance";
}

// Both readers use the kernel driver, and ask the firmware without it. They are
// polled, so they must never ask for a password. -1 means not present.
std::vector<SensorReading> Thermals::readTemps() {
    std::vector<SensorReading> temps;
    if (const auto device = Hwmon::find()) {
        for (const auto &temp : Hwmon::channels(*device, "temp")) {
            if (const auto value =
                    Hwmon::read(*device, "temp", temp.index, "input"))
                temps.push_back({temp.label, *value / 1000});
        }
        if (!temps.empty())
            return temps;
    }
    if (!m_acpiUtils.canCallUnprompted())
        return temps;
    for (const auto &[name, id] : {std::pair{"CPU", CPU_TEMP_SENSOR},
                                   std::pair{"GPU", GPU_TEMP_SENSOR}}) {
        if (const int value = m_acpiUtils.executeAcpiCommand(0x14, 0x04, id);
            value >= 0)
            temps.push_back({name, value});
    }
    return temps;
}

Sensors Thermals::readSensors() {
    Sensors sensors;
    sensors.temps = readTemps();
    if (const auto device = Hwmon::find()) {
        for (const auto &fan : Hwmon::channels(*device, "fan")) {
            if (const auto value =
                    Hwmon::read(*device, "fan", fan.index, "input"))
                sensors.fans.push_back({fan.label, *value});
        }
        if (!sensors.fans.empty())
            return sensors;
    }
    if (!m_acpiUtils.canCallUnprompted())
        return sensors;
    for (const FanKind kind : {FanKind::Cpu, FanKind::Gpu}) {
        for (const int id : m_acpiFanIds(kind)) {
            if (const int rpm = m_acpiUtils.executeAcpiCommand(0x14, 0x05, id);
                rpm >= 0)
                sensors.fans.push_back(
                    {kind == FanKind::Cpu ? "CPU Fan" : "GPU Fan", rpm});
        }
    }
    return sensors;
}

void Thermals::initializeThermalModes() {
    m_modeToSetCode = {
        {ThermalModes::Manual, 0x0},        {ThermalModes::Balanced, 0xa0},
        {ThermalModes::Performance, 0xa1},  {ThermalModes::Cool, 0xa2},
        {ThermalModes::Quiet, 0xa3},        {ThermalModes::FullSpeed, 0xa4},
        {ThermalModes::BatterySaver, 0xa5}, {ThermalModes::Gmode, 0xab}};

    m_getCodeToMode = {
        {0x0, ThermalModes::Manual},        {0xa0, ThermalModes::Balanced},
        {0xa1, ThermalModes::Performance},  {0xa2, ThermalModes::Cool},
        {0xa3, ThermalModes::Quiet},        {0xa4, ThermalModes::FullSpeed},
        {0xa5, ThermalModes::BatterySaver}, {0xab, ThermalModes::Gmode}};

    m_modeToName = {{ThermalModes::Manual, "Manual"},
                    {ThermalModes::Balanced, "Balanced"},
                    {ThermalModes::Performance, "Performance"},
                    {ThermalModes::Cool, "Cool"},
                    {ThermalModes::Quiet, "Quiet"},
                    {ThermalModes::FullSpeed, "Full Speed"},
                    {ThermalModes::BatterySaver, "Battery Saver"},
                    {ThermalModes::Gmode, "G-Mode"}};
}

void Thermals::patchModes(const std::string &deviceName) {
    // NOTE: Device-specific overrides with separate set/get codes

    // Example 1: Symmetric mapping (same code for set/get)
    // if (deviceName.contains("Device1")) {
    //     m_modeToSetCode[ThermalModes::Performance] = 0x11;
    //     m_getCodeToMode[0x11] = ThermalModes::Performance;
    //     m_modeToName[ThermalModes::Performance] = "Turbo Mode";
    // }

    // Example 2: Asymmetric mapping (different codes for set/get)
    // if (deviceName.contains("Device2")) {
    //     m_modeToSetCode[ThermalModes::Performance] = 103;  // Send 103 to set
    //     performance mode m_getCodeToMode[98] = ThermalModes::Performance; //
    //     Hardware returns 98 when in performance mode
    //     m_modeToName[ThermalModes::Performance] = "High Performance";
    // }
    if (deviceName.contains("Alienware Aurora R9")) {
        m_modeToSetCode[ThermalModes::Balanced] = 0x197;
        m_getCodeToMode[0x97] = ThermalModes::Balanced;

        m_modeToSetCode[ThermalModes::Performance] = 0x198;
        m_getCodeToMode[0x98] = ThermalModes::Performance;
    }
    if (deviceName.contains("Alienware 17 R5")) {
        m_modeToSetCode[ThermalModes::Quiet] = 0x196;
        m_getCodeToMode[0x96] = ThermalModes::Quiet;

        m_modeToSetCode[ThermalModes::Balanced] = 0x197;
        m_getCodeToMode[0x97] = ThermalModes::Balanced;

        m_modeToSetCode[ThermalModes::Performance] = 0x198;
        m_getCodeToMode[0x98] = ThermalModes::Performance;

        // m_modeToSetCode[ThermalModes::Gmode] = 0x199;
        // m_getCodeToMode[0x99] = ThermalModes::Gmode;
    }
    if (deviceName.contains("Dell G15 5515")) {
        m_modeToSetCode[ThermalModes::Balanced] = 0x97;
        m_getCodeToMode[0x97] = ThermalModes::Balanced;
    }
}

std::uint16_t Thermals::getThermalModeCode(ThermalModes mode) {
    // Static method to provide default thermal mode codes for testing
    // This returns the standard codes without device-specific overrides
    switch (mode) {
    case ThermalModes::Manual:
        return 0x0;
    case ThermalModes::Balanced:
        return 0xa0;
    case ThermalModes::Performance:
        return 0xa1;
    case ThermalModes::Cool:
        return 0xa2;
    case ThermalModes::Quiet:
        return 0xa3;
    case ThermalModes::FullSpeed:
        return 0xa4;
    case ThermalModes::BatterySaver:
        return 0xa5;
    case ThermalModes::Gmode:
        return 0xab;
    default:
        return 0x0; // fallback to Manual
    }
}

void Thermals::testThermalModes() {
    std::cout << "Device Name: " << Helper::getDeviceName() << "\n";
    std::cout << "Testing thermal modes...\n\n";

    std::vector<int> testModes;

    for (int i = 0xa0; i <= 0xa9; ++i) {
        testModes.push_back(i);
    }

    for (int i = 0xaa; i <= 0xab; ++i) {
        testModes.push_back(i);
    }

    for (int mode : testModes) {
        int result = m_acpiUtils.executeAcpiCommand(0x15, 0x01, mode, 0x00);

        // Find the mode name using reverse lookup
        std::string modeName = "Unknown";
        auto it = m_getCodeToMode.find(static_cast<std::uint16_t>(mode));
        if (it != m_getCodeToMode.end()) {
            modeName = m_modeToName[it->second];
        }

        std::cout << std::format("{:#x} -> {:#x} ({})\n", mode, result,
                                 modeName);
    }

    std::string bitmap = generateThermalModesBitmap();
    std::cout << "\nGenerated thermal modes bitmap for database.json:\n";
    std::cout << std::format("\"thermalModes\": \"{}\"\n", bitmap);

    std::cout << "\nReverting to balanced.\n";
    setThermalMode(ThermalModes::Balanced);
}

std::string Thermals::generateThermalModesBitmap() {
    std::bitset<8> bitmap{0};

    if (m_acpiUtils.executeAcpiCommand(
            0x15, 0x01, static_cast<int>(m_modeToSetCode[ThermalModes::Quiet]),
            0x00) == 0) {
        bitmap |= static_cast<uint8_t>(ThermalModeSet::Quiet);
    }
    if (m_acpiUtils.executeAcpiCommand(
            0x15, 0x01,
            static_cast<int>(m_modeToSetCode[ThermalModes::Balanced]),
            0x00) == 0) {
        bitmap |= static_cast<uint8_t>(ThermalModeSet::Balanced);
    }
    if (m_acpiUtils.executeAcpiCommand(
            0x15, 0x01,
            static_cast<int>(m_modeToSetCode[ThermalModes::Performance]),
            0x00) == 0) {
        bitmap |= static_cast<uint8_t>(ThermalModeSet::Performance);
    }
    if (m_acpiUtils.executeAcpiCommand(
            0x15, 0x01,
            static_cast<int>(m_modeToSetCode[ThermalModes::BatterySaver]),
            0x00) == 0) {
        bitmap |= static_cast<uint8_t>(ThermalModeSet::BatterySaver);
    }
    if (m_acpiUtils.executeAcpiCommand(
            0x15, 0x01, static_cast<int>(m_modeToSetCode[ThermalModes::Cool]),
            0x00) == 0) {
        bitmap |= static_cast<uint8_t>(ThermalModeSet::Cool);
    }
    if (m_acpiUtils.executeAcpiCommand(
            0x15, 0x01,
            static_cast<int>(m_modeToSetCode[ThermalModes::FullSpeed]),
            0x00) == 0) {
        bitmap |= static_cast<uint8_t>(ThermalModeSet::FullSpeed);
    }
    if (m_acpiUtils.executeAcpiCommand(
            0x15, 0x01, static_cast<int>(m_modeToSetCode[ThermalModes::Gmode]),
            0x00) == 0) {
        bitmap |= static_cast<uint8_t>(ThermalModeSet::GMode);
    }
    if (m_acpiUtils.executeAcpiCommand(
            0x15, 0x01, static_cast<int>(m_modeToSetCode[ThermalModes::Manual]),
            0x00) == 0) {
        bitmap |= static_cast<uint8_t>(ThermalModeSet::Manual);
    }

    return bitmap.to_string();
}
