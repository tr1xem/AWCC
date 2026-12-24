#include "helper.h"
#include <cerrno>
#include <fcntl.h>
#include <format>
#include <fstream>
#include <initializer_list>
#include <loguru.hpp>
#include <spawn.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace {
// Makes one method call on the system bus. True if it succeeded.
bool dbusSend(std::initializer_list<const char *> call) {
    // Absolute paths: this runs as root, so PATH must not choose the program.
    constexpr const char *programs[] = {"/usr/bin/dbus-send",
                                        "/run/current-system/sw/bin/dbus-send"};
    std::vector<const char *> argv{nullptr, "--system", "--print-reply",
                                   "--reply-timeout=1000"};
    argv.insert(argv.end(), call);
    argv.push_back(nullptr);

    // Failure is normal on a system without the service.
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_addopen(&actions, STDOUT_FILENO, "/dev/null",
                                     O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&actions, STDERR_FILENO, "/dev/null",
                                     O_WRONLY, 0);
    pid_t pid{};
    int error = ENOENT;
    for (const char *program : programs) {
        argv[0] = program;
        error = posix_spawn(&pid, program, &actions, nullptr,
                            const_cast<char *const *>(argv.data()), environ);
        if (error != ENOENT)
            break;
    }
    posix_spawn_file_actions_destroy(&actions);

    int status{};
    return error == 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) &&
           WEXITSTATUS(status) == 0;
}

bool isRunningOnBus(const char *name) {
    const std::string argument = std::format("string:{}", name);
    return dbusSend({"--dest=org.freedesktop.DBus", "/org/freedesktop/DBus",
                     "org.freedesktop.DBus.GetNameOwner", argument.c_str()});
}
} // namespace

bool Helper::setPowerProfile(const char *profile) {
#ifndef NDEBUG
    LOG_S(INFO) << "Power profile: " << profile;
    LOG_S(WARNING) << "In debug mode, not executing command";
    return false;
#endif
    // Calling a service that is not running would start it, and starting
    // power-profiles-daemon stops TLP and others. tuned writes the platform
    // profile after replying, which would override the mode, so leave it be.
    if (!isRunningOnBus("net.hadess.PowerProfiles") ||
        isRunningOnBus("com.redhat.tuned"))
        return false;

    const std::string value = std::format("variant:string:{}", profile);
    dbusSend({"--dest=net.hadess.PowerProfiles", "/net/hadess/PowerProfiles",
              "org.freedesktop.DBus.Properties.Set",
              "string:net.hadess.PowerProfiles", "string:ActiveProfile",
              value.c_str()});
    // Even a reply that timed out may still be applied.
    return true;
}

const char *Helper::getDeviceName() {
    static std::string deviceName;
    std::ifstream dmiFile("/sys/class/dmi/id/product_name");
    if (!dmiFile.is_open()) {
        LOG_S(ERROR) << "Cannot read /sys/class/dmi/id/product_name";
        std::exit(1);
    }

    std::getline(dmiFile, deviceName);
    if (!deviceName.empty() && deviceName.back() == '\n') {
        deviceName.pop_back();
    }

    return deviceName.c_str();
};
