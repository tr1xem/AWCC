#include <string>

#include <cstdlib>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <loguru.hpp>
#include <nlohmann/json.hpp>

#include "AcpiUtils.h"
#include "helper.h"

using json = nlohmann::json;

const char *AcpiUtils::getPrefix() {
    std::ifstream cpuinfo("/proc/cpuinfo");
    if (!cpuinfo.is_open()) {
        LOG_S(ERROR) << "Cannot read /proc/cpuinfo";
        std::exit(1);
    }
    std::string line;
    std::string deviceName = Helper::getDeviceName();
    // NOTE: Dell is just doing some weird things with this device only it made
    // amd's perfix like intel's for no reason apparently
    //
    // TODO:
    // Find some other device so that i can modularise it
    if (deviceName.contains("Dell G15 5515") ||
        deviceName.contains("Alienware m15 R7 AMD")) {
        LOG_S(INFO) << "Special prefix detected using: AMW3";
        return "AMW3";
    }
    if (deviceName.contains("Alienware m18 R1 AMD") ||
        deviceName.contains("G5 5505") ||
        deviceName.contains("Alienware m16 R1 AMD") ||
        deviceName.contains("Alienware m15 R6") ||
        deviceName.contains("Alienware m15 R7")) {
        LOG_S(INFO) << "Special prefix detected using: AMWW";
        return "AMWW";
    }
    // NOTE: Aurora are weird??
    if (deviceName.contains("Alienware Aurora R9") ||
        deviceName.contains("Alienware 17 R5") ||
        deviceName.contains("G5 5590") ||
        deviceName.contains("Alienware Aurora R16") ||
        deviceName.contains("Alienware Area-51m R2") ||
        deviceName.contains("Alienware Area-51m") ||
        deviceName.contains("Alienware x17 R1") ||
        deviceName.contains("G3 3590") || deviceName.contains("G5 5590") ||
        deviceName.contains("Alienware m15 R3") ||
        deviceName.contains("Alienware Aurora R12") ||
        deviceName.contains("Alienware m17 R2") ||
        deviceName.contains("Alienware Aurora R7") ||
        deviceName.contains("Alienware Aurora R15") ||
        deviceName.contains("Alienware Aurora R12") ||
        deviceName.contains("Alienware Aurora Ryzen Edition R14") ||
        deviceName.contains("Alienware Aurora Ryzen Edition") ||
        deviceName.contains("Alienware x15 R2") ||
        deviceName.contains("Alienware m15 R4") ||
        deviceName.contains("Alienware m17 R4") ||
        deviceName.contains("Alienware m15") ||
        deviceName.contains("Alienware x14") ||
        deviceName.contains("Alienware Aurora R11") ||
        deviceName.contains("Alienware Aurora R13") ||
        deviceName.contains("Alienware x17 R2")

    ) {
        LOG_S(INFO) << "Special prefix detected using: AMW1";
        return "AMW1";
    }
    while (std::getline(cpuinfo, line)) {
        if (line.find("vendor_id") != std::string::npos) {
            if (line.find("GenuineIntel") != std::string::npos) {
                LOG_S(INFO) << "Found Intel using Prefix : AMWW";
                return "AMWW";
            } else if (line.find("AuthenticAMD") != std::string::npos) {
                LOG_S(INFO) << "Found AMD using Prefix : AMW3";
                return "AMW3";
            }
        }
    }
    LOG_S(ERROR) << "Cannot get vendor from /proc/cpuinfo";
    std::exit(1);
    return "";
}

int AcpiUtils::m_resolveDevicefromDatabase() {
    m_deviceName = Helper::getDeviceName();
    std::string path = "/etc/awcc/database.json";
    if (const char *envPath = std::getenv("AWCC_DB_PATH");
        envPath != nullptr && envPath[0] != '\0') {
        path = envPath;
    }
    std::ifstream file(path);
    if (!file && std::filesystem::exists("database.json")) {
        path = "database.json";
        file.open(path);
    }

    auto populateFallbackZones = [this]() {
        if (m_zones.empty()) {
            for (size_t i = 0; i < m_keyboardZones.size(); ++i) {
                ZoneDefinition def;
                def.id = std::format("zone_{}", i + 1);
                def.name = std::format("Zone {}", i + 1);
                def.controller = LightingControllerType::ELC;
                def.leds = {m_keyboardZones[i]};
                m_zones.push_back(std::move(def));
            }
        }
    };

    if (!file) {
        if (m_testMode) {
            populateFallbackZones();
            return 0;
        }
        LOG_S(ERROR) << "Failed to find database.json in :" << path;
        return -1;
    }

    json jsonHandel;
    file >> jsonHandel;

    if (!jsonHandel.contains(m_deviceName)) {
        if (m_testMode) {
            populateFallbackZones();
            return 0;
        }
        LOG_S(ERROR) << "Device not found: " << m_deviceName;
        deviceInfo(true);
        return -1;
    }

    json &device = jsonHandel[m_deviceName];

    if (!device.empty() && !device.is_null()) {
        bool found = false;

        if (device.contains("featureSet")) {
            m_featureSetBits =
                std::bitset<7>(device["featureSet"].get<std::string>());
            found = true;
        }

        if (device.contains("thermalModes")) {
            m_thermalModeBits =
                std::bitset<8>(device["thermalModes"].get<std::string>());
            found = true;
        }

        if (device.contains("lightingModes")) {
            m_lightingModesBits =
                std::bitset<6>(device["lightingModes"].get<std::string>());
            found = true;
        }

        if (device.contains("keyboardZones")) {
            if (device["keyboardZones"].is_array()) {
                m_keyboardZones.clear();
                for (const auto &zone : device["keyboardZones"]) {
                    if (zone.is_string()) {
                        m_keyboardZones.push_back(static_cast<uint8_t>(
                            std::stoul(zone.get<std::string>(), nullptr, 16)));
                    } else if (zone.is_number_unsigned()) {
                        m_keyboardZones.push_back(zone.get<uint8_t>());
                    }
                }
#ifndef NDEBUG
                LOG_S(INFO) << "Mapped " << m_keyboardZones.size()
                            << " dynamic keyboard zones";
#endif
            } else {
#ifndef NDEBUG
                LOG_S(WARNING)
                    << "keyboardZones exists but is not an array for device: "
                    << m_deviceName;
#endif
            }
        }

        auto parseHexOrInt = [](const json &val) -> uint32_t {
            if (val.is_string()) {
                return static_cast<uint32_t>(
                    std::stoul(val.get<std::string>(), nullptr, 0));
            }
            if (val.is_number_unsigned()) {
                return val.get<uint32_t>();
            }
            return 0;
        };

        if (device.contains("darfonKeyboard") &&
            device["darfonKeyboard"].is_object()) {
            const auto &dk = device["darfonKeyboard"];
            m_darfonKeyboard.configured = true;
            if (dk.contains("vendorId")) {
                m_darfonKeyboard.vendorId =
                    static_cast<uint16_t>(parseHexOrInt(dk["vendorId"]));
            }
            if (dk.contains("productId")) {
                m_darfonKeyboard.productId =
                    static_cast<uint16_t>(parseHexOrInt(dk["productId"]));
            }
            if (dk.contains("rows")) {
                m_darfonKeyboard.rows = dk["rows"].get<uint8_t>();
            }
            if (dk.contains("cols")) {
                m_darfonKeyboard.cols = dk["cols"].get<uint8_t>();
            }
            if (dk.contains("maxLed")) {
                m_darfonKeyboard.maxLed = dk["maxLed"].get<uint8_t>();
            }
        }

        m_zones.clear();
        if (device.contains("zones") && device["zones"].is_array()) {
            for (const auto &z : device["zones"]) {
                if (!z.is_object() || !z.contains("id") ||
                    !z.contains("leds") || !z["leds"].is_array()) {
                    continue;
                }
                ZoneDefinition def;
                def.id = z["id"].get<std::string>();
                def.name = z.value("name", def.id);
                const std::string ctrl = z.value("controller", "elc");
                def.controller = (ctrl == "darfon")
                                     ? LightingControllerType::Darfon
                                     : LightingControllerType::ELC;
                def.overlay = z.value("overlay", false);
                for (const auto &led : z["leds"]) {
                    def.leds.push_back(
                        static_cast<uint8_t>(parseHexOrInt(led)));
                }
                if (!def.leds.empty()) {
                    m_zones.push_back(std::move(def));
                }
            }
        }

        // Backwards compatibility: synthesize default ELC zones if none listed
        if (m_zones.empty()) {
            for (size_t i = 0; i < m_keyboardZones.size(); ++i) {
                ZoneDefinition def;
                def.id = std::format("zone_{}", i + 1);
                def.name = std::format("Zone {}", i + 1);
                def.controller = LightingControllerType::ELC;
                def.leds = {m_keyboardZones[i]};
                m_zones.push_back(std::move(def));
            }
        }

        if (!found) {
            deviceInfo(true);
            return -1;
        } else {
            LOG_S(INFO) << "Device info resolved from database";
            LOG_S(INFO) << "Found Device: " << m_deviceName;
            m_deviceResolved = true;
            return 0;
        }
    } else {
        deviceInfo(true);
        return -1;
    }
}

AcpiUtils::~AcpiUtils() { LOG_S(INFO) << "ACPIUtils Module deinitialized"; }

AcpiUtils::AcpiUtils(Daemon &daemon, bool testMode)
    : m_daemon(daemon), m_testMode(testMode) {
    LOG_S(INFO) << "Initializing ACPIUtils Module";
    m_acpiPrefix = getPrefix();
    int resolveStatus = m_resolveDevicefromDatabase();

    if (!m_deviceResolved || resolveStatus == -1) {
        if (!m_testMode) {
            LOG_S(ERROR) << "Device resolution failed";
            std::exit(1);
        }
    }
    if (!m_testMode) {
        LOG_S(INFO)
            << "AcpiUtils Module initialization completed got device info and "
               "feature supported";
        // LOG_S(INFO) << "FeatureSet: " << m_featureSetBits;
        // LOG_S(INFO) << "ThermalModes: " << m_thermalModeBits;
        // LOG_S(INFO) << "LightingModes: " << m_lightingModesBits;
        // if (m_daemon.isDaemonRunning())
        //     LOG_S(WARNING) << "Daemon is running, commands will be sent to
        //     daemon";
        // else
        //     LOG_S(WARNING) << "Daemon is not running, running in traditional
        //     mode
        //     ";
    } else {
        LOG_S(WARNING) << "Running in test mode - continuing despite device "
                          "resolution failure";
    }
}

// INFO: Any check for ACPI support should be done before calling this function
// it is just a interface to execute a command
// '\_SB.AMWW.WMAX 0 {} {{{}, {}, 0x0, 0x00}}'
int AcpiUtils::executeAcpiCommand(int arg1, int arg2, int arg3, int arg4) {
    std::array<char, 128> buffer{};
    [[maybe_unused]] std::string result;
    std::string command =
        std::format("pkexec sh -c 'echo \"\\_SB.{}.WMAX 0 {:#x} "
                    "{{{:#x},{:#x},{:#x},0x00}}\" "
                    "> /proc/acpi/call && cat /proc/acpi/call'",
                    m_acpiPrefix, arg1, arg2, arg3, arg4);

#ifndef NDEBUG
    LOG_S(INFO) << "Executing command: " << command;
    LOG_S(WARNING) << "In debug mode, not executing command";
    return 0;
#else
    if (std::filesystem::exists("/proc/acpi/call")) {
        if (m_daemon.isDaemonRunning()) {
            result = m_daemon.executeFromDaemon(command.c_str());
            if (!result.contains("error")) {
                if (!result.empty() && result.back() == '\n')
                    result.pop_back();
                try {
                    if (result.empty()) {
                        LOG_S(ERROR) << "ACPI output is empty";
                        return -1;
                    }
                    if (result.starts_with("0x")) { // starts with 0x
                        return std::stoul(result, nullptr, 16);
                    } else {
                        return std::stoul(result); // decimal
                    }
                } catch (const std::exception &e) {
                    LOG_S(ERROR) << "Failed to parse ACPI output '" << result
                                 << "': " << e.what();
                    return -1;
                }

            } else {
                LOG_S(ERROR) << "Daemon returned error: " << result;
                return -1;
            }
        } else {
            LOG_S(INFO) << "Executing command: " << command;
            FILE *pipe = popen(command.c_str(), "r");
            if (pipe == nullptr) {
                LOG_S(ERROR) << "Failed to execute command";
                return -1;
            } else {
                while (fgets(buffer.data(), buffer.size(), pipe) != nullptr) {
                    result += buffer.data();
                }
                int status = pclose(pipe);
                if (status == 0) {
                    if (!result.empty() && result.back() == '\n')
                        result.pop_back();
                    try {
                        if (result.empty()) {
                            LOG_S(ERROR) << "ACPI output is empty";
                            return -1;
                        }
                        if (result.starts_with("0x")) { // starts with 0x
                            return std::stoul(result, nullptr, 16);
                        } else {
                            return std::stoul(result); // decimal
                        }
                    } catch (const std::exception &e) {
                        LOG_S(ERROR) << "Failed to parse ACPI output '"
                                     << result << "': " << e.what();
                        return -1;
                    }
                } else {
                    LOG_S(ERROR) << "Command failed with status: " << status;
                    return -1;
                }
            }
        }
    } else {
        LOG_S(ERROR) << "ACPI module not found in kernel";
        return -1;
    }
#endif
}

void AcpiUtils::deviceInfo(bool unknownDevice) {
    if (unknownDevice) {

        LOG_S(ERROR) << "Device Found is currently not supported, please run "
                        "\"awcc test-modes --test-mode\" and send the output "
                        "to the developer";
    }
    const char *deviceName = Helper::getDeviceName();

    if (!unknownDevice) {
        std::cout << "Device Name: " << deviceName << "\n";
        std::cout << "Device Prefix: " << m_acpiPrefix << "\n";
        std::cout << "Version: " << VERSION << "\n";
        std::cout << "Features enabled:\n";
        if (hasFeature(FeatureSet::FanBoost))
            std::cout << "  Fan Boost\n";
        if (hasFeature(FeatureSet::ThermalModes))
            std::cout << "  Thermal Modes\n";
        if (hasFeature(FeatureSet::AutoBoost))
            std::cout << "  Auto Boost\n";
        if (hasFeature(FeatureSet::CpuTemp))
            std::cout << "  CPU Temp\n";
        if (hasFeature(FeatureSet::GpuTemp))
            std::cout << "  GPU Temp\n";
        if (hasFeature(FeatureSet::BrightnessControl))
            std::cout << "  Brightness Control\n";
        if (hasFeature(FeatureSet::GModeToggle))
            std::cout << "  GMode Toggle\n";

        std::cout << "Thermal modes enabled:\n";
        if (hasThermalMode(ThermalModeSet::Quiet))
            std::cout << "  Quiet\n";
        if (hasThermalMode(ThermalModeSet::Balanced))
            std::cout << "  Balanced\n";
        if (hasThermalMode(ThermalModeSet::Performance))
            std::cout << "  Performance\n";
        if (hasThermalMode(ThermalModeSet::BatterySaver))
            std::cout << "  Battery Saver\n";
        if (hasThermalMode(ThermalModeSet::Cool))
            std::cout << "  Cool\n";
        if (hasThermalMode(ThermalModeSet::FullSpeed))
            std::cout << "  Full Speed\n";
        if (hasThermalMode(ThermalModeSet::GMode))
            std::cout << "  GMode\n";
        if (hasThermalMode(ThermalModeSet::Manual))
            std::cout << "  Manual\n";

        std::cout << "Lighting modes enabled:\n";
        if (hasLightingMode(LightingSet::StaticColor))
            std::cout << "  Static Color\n";
        if (hasLightingMode(LightingSet::SpectrumEffect))
            std::cout << "  Spectrum Effect\n";
        if (hasLightingMode(LightingSet::BreathingEffect))
            std::cout << "  Breathing Effect\n";
        if (hasLightingMode(LightingSet::RainbowEffect))
            std::cout << "  Rainbow Effect\n";
        if (hasLightingMode(LightingSet::WaveEffect))
            std::cout << "  Wave Effect\n";
        if (hasLightingMode(LightingSet::BackForthEffect))
            std::cout << "  Back Forth Effect\n";

        if (!m_zones.empty()) {
            std::cout << "Lighting zones configured:\n";
            for (const auto &z : m_zones) {
                std::cout << "  " << z.id << " (" << z.name << ") ["
                          << (z.controller == LightingControllerType::Darfon
                                  ? "Darfon"
                                  : "ELC")
                          << ", " << z.leds.size() << " LED(s)"
                          << (z.overlay ? ", overlay" : "") << "]\n";
            }
        }
        if (m_darfonKeyboard.configured) {
            std::cout << std::format(
                "Darfon per-key keyboard: {:04x}:{:04x} ({}x{}, {} LEDs)\n",
                m_darfonKeyboard.vendorId, m_darfonKeyboard.productId,
                m_darfonKeyboard.rows, m_darfonKeyboard.cols,
                m_darfonKeyboard.maxLed);
        }
    }
}
bool AcpiUtils::hasLightingMode(LightingSet l) const {
    return (m_lightingModesBits.to_ulong() & static_cast<unsigned long>(l)) !=
           0;
}

bool AcpiUtils::hasThermalMode(ThermalModeSet m) const {
    return (m_thermalModeBits.to_ulong() & static_cast<unsigned long>(m)) != 0;
}

bool AcpiUtils::hasFeature(FeatureSet f) const {
    return (m_featureSetBits.to_ulong() & static_cast<unsigned long>(f)) != 0;
}

bool AcpiUtils::isIntel() {
    std::ifstream cpuinfo("/proc/cpuinfo");
    std::string line;
    while (std::getline(cpuinfo, line)) {
        if (line.find("GenuineIntel") != std::string::npos)
            return true;
    }
    return false;
}

bool AcpiUtils::isAMD() {
    std::ifstream cpuinfo("/proc/cpuinfo");
    std::string line;
    while (std::getline(cpuinfo, line)) {
        if (line.find("AuthenticAMD") != std::string::npos)
            return true;
    }
    return false;
}

bool AcpiUtils::getTurboBoost() const {
    if (isIntel()) {
        std::ifstream file("/sys/devices/system/cpu/intel_pstate/no_turbo");
        int val;
        if (file >> val) {
            // 0 = on, 1 = off
            return val == 0;
        }
    } else if (isAMD()) {
        std::ifstream file("/sys/devices/system/cpu/cpufreq/boost");
        int val;
        if (file >> val) {
            // 1 = on, 0 = off
            return val == 1;
        }
    }
    // Unknown/unsupported: treat as off
    return false;
}

bool AcpiUtils::setTurboBoost(bool enable) {
    std::string cmd;

    if (isIntel()) {
        int writeVal = enable ? 0 : 1;
        cmd = "echo " + std::to_string(writeVal) +
              " | sudo tee /sys/devices/system/cpu/intel_pstate/no_turbo";
        LOG_S(INFO) << "Setting Turbo Boost (Intel) to: " << writeVal;
    } else if (isAMD()) {
        int writeVal = enable ? 1 : 0;
        cmd = "echo " + std::to_string(writeVal) +
              " | sudo tee /sys/devices/system/cpu/cpufreq/boost";
        LOG_S(INFO) << "Setting Turbo Boost (AMD) to: " << writeVal;
    } else {
        return false;
    }

    // Assume m_daemon.executeFromDaemon(cmd) returns true on success
    m_daemon.executeFromDaemon(cmd.c_str());
    return true;
}
