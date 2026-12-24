#include "Hwmon.h"
#include <format>
#include <fstream>

namespace fs = std::filesystem;

namespace Hwmon {
std::optional<fs::path> find() {
    std::error_code error;
    for (const auto &entry :
         fs::directory_iterator("/sys/class/hwmon", error)) {
        std::ifstream file(entry.path() / "name");
        std::string name;
        if (file >> name && name == "alienware_wmi")
            return entry.path();
    }
    return std::nullopt;
}

std::vector<Channel> channels(const fs::path &device, std::string_view kind) {
    std::vector<Channel> found;
    // Channels are numbered from 1 without gaps.
    for (int index = 1;; ++index) {
        std::ifstream file(device / std::format("{}{}_label", kind, index));
        std::string label;
        if (!std::getline(file, label))
            return found;
        found.push_back({index, label});
    }
}

std::optional<int> read(const fs::path &device, std::string_view kind,
                        int index, std::string_view attribute) {
    std::ifstream file(device / std::format("{}{}_{}", kind, index, attribute));
    int value{};
    if (file >> value)
        return value;
    return std::nullopt;
}

bool writeBoost(const fs::path &device, int fan, int value) {
    std::ofstream file(device / std::format("fan{}_boost", fan));
    file << value;
    file.close();
    return file.good();
}
} // namespace Hwmon
