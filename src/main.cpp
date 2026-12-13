#include "AcpiUtils.h"
#include "Daemon.h"
#include "EffectController.h"
#include "LightFX.h"
#include "Thermals.h"
#include <Renderui.h>
#include <algorithm>
#include <cstring>
#include <format>
#include <ios>
#include <iostream>
#include <loguru.hpp>
#include <sstream>
#include <string>
#include <unistd.h> // for geteuid()
#include <vector>

// TODO: Added checks for various lightparts
namespace awcc {
static auto shouldRunDaemon(std::span<char *> args) -> bool {
    return std::ranges::any_of(args.subspan(1), // skip program name
                               [](char *arg) {
                                   std::string_view s{arg};
                                   return s == "-d" || s == "--daemon";
                               });
}

static auto shouldRunTestMode(std::span<char *> args) -> bool {
    return std::ranges::any_of(args.subspan(1), // skip program name
                               [](char *arg) {
                                   std::string_view s{arg};
                                   return s == "--test-mode";
                               });
}

static void runDaemonServer(Daemon &daemon) {
#ifdef NDEBUG
    if (geteuid() != 0) {
        LOG_S(ERROR) << "Daemon server can only be run with admin permissions "
                        "(root). Exiting.";
        exit(1);
    }
    LOG_S(INFO) << "Starting daemon as server";
    daemon.init();
#else
    LOG_S(ERROR) << "In Debug mode, daemon cannot be started as server";
#endif
}

static void printHelp() {
    std::cout << std::format(R"(Alienware Command Center v{}
Copyright (c) 2025 tr1x_em. All Rights Reserved.
==========================================

App Commands:
  --daemon     (-d)        Run app in Daemon Mode (run with sudo)
  --gui        (-g)        Starts Gui
  --test-mode              Run in test mode (bypasses device detection)
  -v                       Runs app in verbose mosde

Lighting Controls (optional --zone / -z <all|chassis|keyboard|zone_id>):
  zones                    List available lighting zones and current states
  brightness <0-100>       Set brightness (for all zones or --zone target)
  static     <color_hex>   Set static color
  spectrum                 Color spectrum effect
  breathe    <color_hex>   Breathing effect
  rainbow                  Rainbow wave effect
  wave       <color_hex>   Wave effect
  bkf        <color_hex>   Back and forth effect
  defaultblue              Default blue color
  off                      Turn lighting off (for all zones or --zone target)
  inherit                  Disable overlay zone override (e.g. --zone kbd_wasd)

Fan Controls (Run as root):
  qm                       Query current fan mode
  quiet        (q )        Quiet mode for minimal noise
  battery      (bs)        Battery saving mode
  balance      (b )        Balanced performance and power
  fullspeed    (fs)        Full Speed mode
  performance  (p )        High performance mode
  gmode        (g )        Gaming mode (G-Mode)
  cool         (c )        Cool Mode
  manual       (m )        Manual mode
  gt                       Toggle G-Mode (useful for keybinds)


Fan Boost Controls (Run as root):
  cb                       Get CPU fan boost
  scb <value>              Set CPU fan boost (1-100)
  gb                       Get GPU fan boost
  sgb <value>              Set GPU fan boost (1-100)

Extra:
  setturbo <0,1> (st)      Sets Cpu turbo boost mode
  getturbo                 Gets Cpu turbo boost mode

System Information:
  device-info              Show detected device model and supported features
  test-zones               Scans for zones
  test-modes               Test all thermal modes and show device mappings
)",
                             VERSION)
              << "\n";
}

static inline uint32_t parseHexColor(std::string hex) {
    if (hex.starts_with("#")) {
        hex.erase(0, 1);
    } else if (hex.starts_with("0x") || hex.starts_with("0X")) {
        hex.erase(0, 2);
    }
    uint32_t color = 0;
    std::stringstream ss;
    ss << std::hex << hex;
    ss >> color;
    return color & 0xFFFFFF;
}

static void printZones(const EffectController &effects) {
    const auto &zones = effects.getZones();
    if (zones.empty()) {
        std::cout << "No lighting zones configured.\n";
        return;
    }
    std::cout << "Group targets: all, chassis, keyboard\n";
    std::cout << "Individual zones:\n";
    for (const auto &z : zones) {
        const auto st = effects.getZoneState(z.id);
        const char *ctrl =
            (z.controller == LightingControllerType::Darfon) ? "Darfon" : "ELC";
        std::cout << std::format(
            "  {:<12} {:<18} [{:<6}] effect={:<14} color=#{:06X} "
            "brightness={:3d}%{}\n",
            z.id, z.name, ctrl, lightingEffectName(st.effect), st.color,
            static_cast<int>(st.brightness),
            z.overlay ? (st.enabled ? " (override active)" : " (inherited)")
                      : "");
    }
}

static int handleCliCommands(std::span<char *> args, EffectController &effects,
                             Thermals &thermals, AcpiUtils &acpiUtils) {
    // Parse optional global flags (--zone/-z, -v, --test-mode) and collect
    // positional command arguments.
    std::string zoneTarget = "all";
    std::vector<std::string> positional;
    for (size_t i = 1; i < args.size(); ++i) {
        std::string_view arg{args[i]};
        if (arg == "--zone" || arg == "-z") {
            if ((i + 1) >= args.size()) {
                std::cerr << "Missing target name after " << arg << "\n";
                return 1;
            }
            zoneTarget = args[++i];
        } else if (arg.starts_with("--zone=")) {
            zoneTarget = std::string(arg.substr(7));
        } else if (arg == "-v" || arg == "--test-mode") {
            continue;
        } else {
            positional.emplace_back(arg);
        }
    }

    if (positional.empty()) {
        printHelp();
        return 0;
    }
    std::string_view cmd = positional[0];

    // Help
    if (cmd == "-h" || cmd == "--help" || cmd == "help") {
        printHelp();
        return 0;
    }

    // Lighting Controls
    if (cmd == "zones") {
        printZones(effects);
        return 0;
    }
    if (cmd == "static" && positional.size() > 1) {
        uint32_t color = parseHexColor(positional[1]);
        if (!effects.applyTargetEffect(zoneTarget, LightingEffect::Static,
                                       color)) {
            std::cerr << "Unknown zone: " << zoneTarget << "\n";
            return 1;
        }
        std::cout << "Set static color #" << std::format("{:06X}", color)
                  << " on zone: " << zoneTarget << "\n";
        return 0;
    }
    if (cmd == "breathe" && positional.size() > 1) {
        uint32_t color = parseHexColor(positional[1]);
        if (!effects.applyTargetEffect(zoneTarget, LightingEffect::Breathe,
                                       color)) {
            std::cerr << "Unknown zone: " << zoneTarget << "\n";
            return 1;
        }
        std::cout << "Set breathe color #" << std::format("{:06X}", color)
                  << " on zone: " << zoneTarget << "\n";
        return 0;
    }
    if (cmd == "wave" && positional.size() > 1) {
        uint32_t color = parseHexColor(positional[1]);
        if (!effects.applyTargetEffect(zoneTarget, LightingEffect::Wave,
                                       color)) {
            std::cerr << "Unknown zone: " << zoneTarget << "\n";
            return 1;
        }
        std::cout << "Set wave color #" << std::format("{:06X}", color)
                  << " on zone: " << zoneTarget << "\n";
        return 0;
    }
    if (cmd == "bkf" && positional.size() > 1) {
        uint32_t color = parseHexColor(positional[1]);
        if (!effects.applyTargetEffect(zoneTarget, LightingEffect::BackAndForth,
                                       color)) {
            std::cerr << "Unknown zone: " << zoneTarget << "\n";
            return 1;
        }
        std::cout << "Set back and forth color #"
                  << std::format("{:06X}", color)
                  << " on zone: " << zoneTarget << "\n";
        return 0;
    }
    if (cmd == "brightness" && positional.size() > 1) {
        int val = 0;
        try {
            val = std::clamp(std::stoi(positional[1]), 0, 100);
        } catch (const std::exception &) {
            std::cerr << "Invalid brightness value: " << positional[1] << "\n";
            return 1;
        }
        if (!effects.applyTargetBrightness(zoneTarget,
                                           static_cast<uint8_t>(val))) {
            std::cerr << "Unknown zone: " << zoneTarget << "\n";
            return 1;
        }
        std::cout << "Set brightness to " << val
                  << "% on zone: " << zoneTarget << "\n";
        return 0;
    }
    if (cmd == "spectrum") {
        if (!effects.applyTargetEffect(zoneTarget, LightingEffect::Spectrum,
                                       0x00FFFF, 1000)) {
            std::cerr << "Unknown zone: " << zoneTarget << "\n";
            return 1;
        }
        std::cout << "Set spectrum mode on zone: " << zoneTarget << "\n";
        return 0;
    }
    if (cmd == "rainbow") {
        if (!effects.applyTargetEffect(zoneTarget, LightingEffect::Rainbow,
                                       0x00FFFF, 500)) {
            std::cerr << "Unknown zone: " << zoneTarget << "\n";
            return 1;
        }
        std::cout << "Set rainbow mode on zone: " << zoneTarget << "\n";
        return 0;
    }
    if (cmd == "defaultblue") {
        if (!effects.applyTargetEffect(zoneTarget, LightingEffect::DefaultBlue,
                                       0x00FFFF, 1000)) {
            std::cerr << "Unknown zone: " << zoneTarget << "\n";
            return 1;
        }
        std::cout << "Set default blue color on zone: " << zoneTarget << "\n";
        return 0;
    }
    if (cmd == "off") {
        if (!effects.applyTargetEffect(zoneTarget, LightingEffect::Off,
                                       0x000000)) {
            std::cerr << "Unknown zone: " << zoneTarget << "\n";
            return 1;
        }
        std::cout << "Turned off lighting on zone: " << zoneTarget << "\n";
        return 0;
    }
    if (cmd == "inherit") {
        if (!effects.setZoneEnabled(zoneTarget, false)) {
            std::cerr << "Unknown zone: " << zoneTarget << "\n";
            return 1;
        }
        std::cout << "Disabled custom override on zone: " << zoneTarget << "\n";
        return 0;
    }
    // Fan Controls
    if (cmd == "qm") {
        std::cout << "Current Mode: " << thermals.getCurrentModeName() << "\n";
        return 0;
    }
    if (cmd == "quiet" || cmd == "q") {
        thermals.setThermalMode(ThermalModes::Quiet);
        std::cout << "Set fan to quiet mode." << "\n";
        return 0;
    }
    if (cmd == "fullspeed" || cmd == "fs") {
        thermals.setThermalMode(ThermalModes::FullSpeed);
        std::cout << "Set fan to full speed mode." << "\n";
        return 0;
    }
    if (cmd == "battery" || cmd == "bs") {
        thermals.setThermalMode(ThermalModes::BatterySaver);
        std::cout << "Set fan to battery saving mode." << "\n";
        return 0;
    }
    if (cmd == "balance" || cmd == "b") {
        thermals.setThermalMode(ThermalModes::Balanced);
        std::cout << "Set fan to balanced mode." << "\n";
        return 0;
    }
    if (cmd == "performance" || cmd == "p") {
        thermals.setThermalMode(ThermalModes::Performance);
        std::cout << "Set fan to performance mode." << "\n";
        return 0;
    }
    if (cmd == "gmode" || cmd == "g") {
        thermals.setThermalMode(ThermalModes::Gmode);
        std::cout << "Set fan to gaming mode (G-Mode)." << "\n";
        return 0;
    }
    if (cmd == "gt") {
        thermals.toggleGmode();
        std::cout << "Toggle G-Mode." << "\n";
        return 0;
    }
    if (cmd == "cool" || cmd == "c") {
        thermals.setThermalMode(ThermalModes::Cool);
        std::cout << "Set fan to Cool mode." << "\n";
        return 0;
    }
    if (cmd == "manual" || cmd == "m") {
        thermals.setThermalMode(ThermalModes::Manual);
        std::cout << "Set fan to manual mode." << "\n";
        return 0;
    }

    // Fan Boost Controls
    if (cmd == "cb") {
        std::cout << "Cpu Boost: " << thermals.getCpuBoost() << "\n";
        return 0;
    }
    if (cmd == "scb" && positional.size() > 1) {
        thermals.setCpuBoost(std::stoi(positional[1]));
        std::cout << "Set CPU fan boost: " << positional[1] << "\n";
        return 0;
    }
    if (cmd == "gb") {
        std::cout << "Gpu Boost: " << thermals.getGpuBoost() << "\n";
        std::cout << "Get GPU fan boost." << "\n";
        return 0;
    }
    if (cmd == "sgb" && positional.size() > 1) {
        thermals.setGpuBoost(std::stoi(positional[1]));
        std::cout << "Set GPU fan boost: " << positional[1] << "\n";
        return 0;
    }

    if ((cmd == "setturbo" || cmd == "st") && positional.size() > 1) {
        acpiUtils.setTurboBoost(std::stoi(positional[1]) != 0);
        std::cout << "Set Turbo Boost to: " << std::boolalpha
                  << (std::stoi(positional[1]) != 0) << "\n";
        return 0;
    }

    if (cmd == "getturbo") {
        std::cout << "Turbo Boost for Cpu: " << std::boolalpha
                  << acpiUtils.getTurboBoost() << "\n";
        return 0;
    }
    if (cmd == "device-info") {
        acpiUtils.deviceInfo();
        return 0;
    }

    if (cmd == "device-info") {
        acpiUtils.deviceInfo();
        return 0;
    }
    if (cmd == "test-zones") {
        effects.ScanZones();
        return 0;
    }

    if (cmd == "test-modes") {
        thermals.testThermalModes();
        return 0;
    }

    LOG_S(ERROR) << "Unknown command: " << cmd << "\n";
    // printHelp();
    return 1;
}

} // namespace awcc

int main(int argc, char *argv[]) {
    std::span<char *> args(argv, argc);
    // loguru::g_stderr_verbosity = -1;
    // loguru::init(argc, argv);

    bool verbose_mode = false;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-v") == 0) {
            verbose_mode = true;
            break;
        }
    }

    if (verbose_mode) {
        loguru::g_stderr_verbosity = 0;
    } else {
        loguru::g_stderr_verbosity = -1;
    }

    bool start_gui = false;
    for (int i = 1; i < argc; ++i) {
        if (strcmp(argv[i], "-g") == 0 || strcmp(argv[i], "--gui") == 0) {
            start_gui = true;
            break;
        }
    }

    if (start_gui) {
        LOG_S(INFO) << "Initializing LightFX Module";
        LightFX lightfx;

        LOG_S(INFO) << "Initializing EffectController Module";
        EffectController effects(lightfx);

        LOG_S(INFO) << "Initializing Daemon Module";
        Daemon daemon(effects);

        LOG_S(INFO) << "Initializing AcpiUtils Module";
        AcpiUtils acpiUtils(daemon, true);

        effects.setZones(acpiUtils.getKeyboardZones());
        effects.configureZones(acpiUtils.getZones(),
                               acpiUtils.getDarfonKeyboardConfig());

        LOG_S(INFO) << "Initializing Thermals Module";
        Thermals awccthermals(acpiUtils);

        // TODO: Add check for light mode in gui
        if (daemon.isDaemonRunning()) {
            LOG_S(INFO) << "Rendering UI";
            RenderUi::Init(awccthermals, acpiUtils, effects);
            return 0;
        } else {
            LOG_S(ERROR) << "GUI Mode Requires daemon by default,run daemon by "
                            "sudo ./main -d";
            return 1;
        }
    }
    if (awcc::shouldRunDaemon(args)) {
        LOG_S(INFO) << "Initializing LightFX Module";
        LightFX lightfx;

        LOG_S(INFO) << "Initializing EffectController Module";
        EffectController effects(lightfx);

        LOG_S(INFO) << "Initializing Daemon Module";
        Daemon daemon(effects);

        LOG_S(INFO) << "Initializing AcpiUtils Module";
        AcpiUtils acpiUtils(daemon, true);

        effects.setZones(acpiUtils.getKeyboardZones());
        effects.configureZones(acpiUtils.getZones(),
                               acpiUtils.getDarfonKeyboardConfig());

        LOG_S(INFO) << "Initializing Thermals Module";
        Thermals awccthermals(acpiUtils);

        daemon.setOnGmodeKeyCallback(
            [&awccthermals]() { awccthermals.toggleGmode(); });
        awcc::runDaemonServer(daemon);

        if (geteuid() != 0) {
            LOG_S(ERROR)
                << "Daemon server can only be run with admin permissions "
                   "(root). Exiting.";
            exit(1);
        }
        LOG_S(INFO) << "Starting daemon as server";
        daemon.init();
    } else {
        LOG_S(INFO) << "Initializing LightFX Module";
        LightFX lightfx;

        LOG_S(INFO) << "Initializing EffectController Module";
        EffectController effects(lightfx);

        LOG_S(INFO) << "Initializing Daemon Module";
        Daemon daemon(effects);

        LOG_S(INFO) << "Initializing AcpiUtils Module";
        AcpiUtils acpiUtils(daemon, true);

        effects.setZones(acpiUtils.getKeyboardZones());
        effects.configureZones(acpiUtils.getZones(),
                               acpiUtils.getDarfonKeyboardConfig());

        LOG_S(INFO) << "Initializing Thermals Module";
        Thermals awccthermals(acpiUtils);

        return awcc::handleCliCommands(args, effects, awccthermals, acpiUtils);
    }

    // NOTE:  Stop the daemon from client
    // if (daemon.isDaemonRunning()) {
    //     LOG_S(INFO) << daemon.executeFromDaemon("stop");
    // }
    return 0;
}
