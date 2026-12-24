#pragma once
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The hwmon device of the in-kernel alienware-wmi driver. Reading needs no
// privileges, writing a fan boost needs root.
namespace Hwmon {
struct Channel {
    int index;
    std::string label;
};

// Directory of the device, if the driver provides one.
std::optional<std::filesystem::path> find();
// Channels of one kind, "fan" or "temp".
std::vector<Channel> channels(const std::filesystem::path &device,
                              std::string_view kind);
// Reads e.g. fan2_input. Empty if the firmware call behind it fails.
std::optional<int> read(const std::filesystem::path &device,
                        std::string_view kind, int index,
                        std::string_view attribute);
bool writeBoost(const std::filesystem::path &device, int fan, int value);
} // namespace Hwmon
