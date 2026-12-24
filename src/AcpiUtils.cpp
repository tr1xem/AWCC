#include <string>

#include <algorithm>
#include <array>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <loguru.hpp>
#include <mutex>
#include <nlohmann/json.hpp>
#include <sstream>
#include <unistd.h>

#include "AcpiUtils.h"
#include "Hwmon.h"
#include "helper.h"

using json = nlohmann::json;

namespace {
constexpr const char *ACPI_CALL = "/proc/acpi/call";
// The WMAX methods AWCC uses: thermal information, thermal control, G-Mode.
constexpr std::array<int, 3> WMAX_METHODS{0x14, 0x15, 0x25};
// Mode codes such as 0x197 do not fit in a byte.
constexpr int MAX_ARG = 0xffff;

std::string wmaxCall(const char *prefix, int arg1, int arg2, int arg3,
                     int arg4) {
    return std::format("\\_SB.{}.WMAX 0 {:#x} {{{:#x},{:#x},{:#x},0x00}}",
                       prefix, arg1, arg2, arg3, arg4);
}

// Needs root. Returns the raw reply, empty on failure.
std::string callAcpi(const std::string &call) {
    // acpi_call keeps a single result buffer, so a write and its read must not
    // interleave between threads (socket requests and the G-Mode key).
    static std::mutex mutex;
    const std::lock_guard lock(mutex);

    std::ofstream out(ACPI_CALL);
    out << call;
    out.close();
    if (!out) {
        LOG_S(ERROR) << "Failed to write " << ACPI_CALL;
        return {};
    }
    std::ifstream in(ACPI_CALL);
    std::string result;
    std::getline(in, result, '\0');
    return result;
}

int parseAcpiResult(std::string result) {
    if (!result.empty() && result.back() == '\n')
        result.pop_back();
    try {
        return std::stoul(result, nullptr, result.starts_with("0x") ? 16 : 10);
    } catch (const std::exception &e) {
        LOG_S(ERROR) << "Failed to parse ACPI output '" << result
                     << "': " << e.what();
        return -1;
    }
}
} // namespace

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
    std::ifstream file(path);
    if (m_testMode) {
        return 0;
    }

    if (!file) {
        LOG_S(ERROR) << "Failed to find database.json in :" << path;
        return -1;
    }

    json jsonHandel;
    file >> jsonHandel;

    if (!jsonHandel.contains(m_deviceName)) {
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
                        m_keyboardZones.push_back(
                            std::stoul(zone.get<std::string>(), nullptr, 16));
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
    const std::string call = wmaxCall(m_acpiPrefix, arg1, arg2, arg3, arg4);

#ifndef NDEBUG
    LOG_S(INFO) << "ACPI call: " << call;
    LOG_S(WARNING) << "In debug mode, not executing command";
    return 0;
#else
    if (!std::filesystem::exists(ACPI_CALL)) {
        LOG_S(ERROR) << "ACPI module not found in kernel";
        return -1;
    }
    if (geteuid() == 0)
        return parseAcpiResult(callAcpi(call));
    if (m_daemon.isDaemonRunning())
        return parseAcpiResult(m_daemon.executeFromDaemon(
            std::format("acpi {} {} {} {}", arg1, arg2, arg3, arg4)));

    // No daemon: ask polkit. `call` holds only the prefix and numbers.
    const std::string command =
        std::format("pkexec sh -c 'echo \"{}\" > {} && cat {}'", call,
                    ACPI_CALL, ACPI_CALL);
    LOG_S(INFO) << "Executing command: " << command;
    FILE *pipe = popen(command.c_str(), "r");
    if (pipe == nullptr) {
        LOG_S(ERROR) << "Failed to execute command";
        return -1;
    }
    std::array<char, 128> buffer{};
    std::string result;
    while (fgets(buffer.data(), buffer.size(), pipe) != nullptr) {
        result += buffer.data();
    }
    const int status = pclose(pipe);
    if (status != 0) {
        LOG_S(ERROR) << "Command failed with status: " << status;
        return -1;
    }
    return parseAcpiResult(result);
#endif
}

std::string AcpiUtils::handleRequest(std::string_view request) {
    std::istringstream in{std::string(request)};
    std::string verb;
    in >> verb;

    if (verb == "acpi") {
        std::array<int, 4> args{};
        const bool numbers = std::ranges::all_of(args, [&in](int &arg) {
            return (in >> arg) && arg >= 0 && arg <= MAX_ARG;
        });
        if (numbers && (in >> std::ws).eof() &&
            std::ranges::contains(WMAX_METHODS, args[0])) {
            return callAcpi(
                wmaxCall(m_acpiPrefix, args[0], args[1], args[2], args[3]));
        }
    } else if (verb == "boost") {
        int fan{};
        int value{};
        if ((in >> fan >> value) && (in >> std::ws).eof()) {
            return m_writeKernelBoost(fan, value) ? "ok" : "error";
        }
    } else if (verb == "turbo") {
        int enable{};
        if ((in >> enable) && (enable == 0 || enable == 1) &&
            (in >> std::ws).eof()) {
            return m_writeTurbo(enable == 1) ? "ok" : "error";
        }
    }
    LOG_S(ERROR) << "Rejected request: " << request;
    return "Rejected request";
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

bool AcpiUtils::m_writeKernelBoost(int fan, int value) {
    const auto device = Hwmon::find();
    // The driver takes a byte and only numbers the fans it has.
    if (!device || value < 0 || value > 255 ||
        !std::ranges::contains(Hwmon::channels(*device, "fan"), fan,
                               &Hwmon::Channel::index))
        return false;
    return Hwmon::writeBoost(*device, fan, value);
}

bool AcpiUtils::canCallUnprompted() const {
    return std::filesystem::exists(ACPI_CALL) &&
           (geteuid() == 0 || m_daemon.isDaemonRunning());
}

bool AcpiUtils::setKernelBoost(int fan, int value) {
#ifndef NDEBUG
    LOG_S(INFO) << "Fan " << fan << " boost: " << value;
    LOG_S(WARNING) << "In debug mode, not executing command";
    return true;
#else
    if (geteuid() == 0)
        return m_writeKernelBoost(fan, value);
    return m_daemon.isDaemonRunning() &&
           m_daemon.executeFromDaemon(std::format("boost {} {}", fan, value)) ==
               "ok";
#endif
}

bool AcpiUtils::m_writeTurbo(bool enable) {
    const bool intel = isIntel();
    if (!intel && !isAMD())
        return false;
    // Intel exposes "turbo off", AMD exposes "boost on".
    std::ofstream out(intel ? "/sys/devices/system/cpu/intel_pstate/no_turbo"
                            : "/sys/devices/system/cpu/cpufreq/boost");
    out << (intel ? !enable : enable);
    out.close();
    return out.good();
}

bool AcpiUtils::setTurboBoost(bool enable) {
    LOG_S(INFO) << "Setting Turbo Boost to: " << enable;
    if (geteuid() == 0)
        return m_writeTurbo(enable);
    return m_daemon.executeFromDaemon(
               std::format("turbo {}", enable ? 1 : 0)) == "ok";
}
