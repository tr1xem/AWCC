#include "Keyboard.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <linux/hidraw.h>
#include <loguru.hpp>
#include <optional>
#include <sstream>
#include <string>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>

namespace fs = std::filesystem;
using namespace std::chrono_literals;

namespace {
using Packet = std::array<std::uint8_t, 64>;
constexpr std::uint8_t REPORT_ID = 0xcc;
// Light IDs run up to 135; the firmware ignores the gaps.
constexpr int LIGHTS = 136;
constexpr int COLUMNS = 20; // light ID = row * 20 + column
constexpr int LIGHTS_PER_PACKET = 15;

// Firmware effect codes.
constexpr std::uint8_t EFFECT_BREATHE = 0x02;
constexpr std::uint8_t EFFECT_WAVE = 0x03;
constexpr std::uint8_t EFFECT_SCANNER = 0x0a;

// Contents of a sysfs file. Reading through rdbuf() does not throw if the
// device is unplugged meanwhile.
std::string readFile(const fs::path &path) {
    std::ifstream file(path, std::ios::binary);
    std::ostringstream contents;
    contents << file.rdbuf();
    return contents.str();
}

// The hidraw node of a Darfon controller with the v5 lighting report.
std::optional<std::string> find() {
    // Usage page 0xff89, usage 0xcc: the lighting feature report.
    constexpr std::string_view LIGHTING_USAGE = "\x06\x89\xff\x09\xcc";
    std::error_code error;
    for (const auto &entry :
         fs::directory_iterator("/sys/class/hidraw", error)) {
        const fs::path device = entry.path() / "device";
        // HID_ID is bus:vendor:product.
        if (readFile(device / "uevent").contains("HID_ID=0003:00000D62:") &&
            readFile(device / "report_descriptor").contains(LIGHTING_USAGE))
            return "/dev/" + entry.path().filename().string();
    }
    return std::nullopt;
}

// One open controller. `ok` turns false at the first failed transfer.
class Controller {
  public:
    explicit Controller(const std::string &path)
        : m_fd(open(path.c_str(), O_WRONLY | O_CLOEXEC)), ok(m_fd >= 0) {
        if (!ok)
            LOG_S(ERROR) << "Cannot open " << path << ": " << strerror(errno);
        // A sequence must not interleave with another thread's or process's.
        // Released when the descriptor is closed.
        else if (flock(m_fd, LOCK_EX) != 0) {
            LOG_S(ERROR) << "Cannot lock " << path << ": " << strerror(errno);
            ok = false;
        }
    }
    ~Controller() {
        if (m_fd >= 0)
            close(m_fd);
    }
    Controller(const Controller &) = delete;
    Controller &operator=(const Controller &) = delete;

    void send(std::initializer_list<std::uint8_t> command) {
        Packet packet{REPORT_ID};
        std::ranges::copy(command, packet.begin() + 1);
        send(packet);
    }

    void send(Packet &packet) {
        if (!ok)
            return;
        if (ioctl(m_fd, HIDIOCSFEATURE(packet.size()), packet.data()) < 0) {
            LOG_S(ERROR) << "Keyboard write failed: " << strerror(errno);
            ok = false;
        }
        std::this_thread::sleep_for(8ms);
    }

    // Colour packets are rejected unless the status is read after a reset.
    void reset() {
        send({0x94});
        send({0x93});
        Packet reply{REPORT_ID};
        if (ok && ioctl(m_fd, HIDIOCGFEATURE(reply.size()), reply.data()) < 0) {
            LOG_S(ERROR) << "Keyboard status read failed: " << strerror(errno);
            ok = false;
        }
    }

    void brightness(int percent) {
        Packet packet{REPORT_ID, 0x83, 0x38, 0x9c};
        packet[4] = static_cast<std::uint8_t>(percent * 255 / 100);
        send(packet);
    }

    void update() { send({0x8b, 0x01, 0xff}); }

  private:
    int m_fd;

  public:
    bool ok;
};

// Sets every light from `colourOf(light)`, returning 0xrrggbb.
void showColours(Controller &keyboard, int brightness, auto colourOf) {
    keyboard.reset();
    keyboard.brightness(brightness);
    keyboard.send({0x80, 0x01, 0xfe, 0x00, 0x00, 0x01, 0x01, 0x01});
    // Colours sent sooner after the mode switch are dropped.
    std::this_thread::sleep_for(100ms);
    for (int first = 0; first < LIGHTS; first += LIGHTS_PER_PACKET) {
        Packet packet{REPORT_ID, 0x8c, 0x02};
        for (int slot = 0; slot < LIGHTS_PER_PACKET && first + slot < LIGHTS;
             ++slot) {
            const int light = first + slot;
            const std::uint32_t colour = colourOf(light);
            std::uint8_t *block = &packet[4 + 4 * slot];
            block[0] = static_cast<std::uint8_t>(light + 1);
            block[1] = static_cast<std::uint8_t>(colour >> 16);
            block[2] = static_cast<std::uint8_t>(colour >> 8);
            block[3] = static_cast<std::uint8_t>(colour);
        }
        keyboard.send(packet);
    }
    keyboard.send({0x8c, 0x13});
    keyboard.update();
}

// An effect the firmware animates by itself.
void showEffect(Controller &keyboard, int brightness, std::uint8_t effect,
                std::uint32_t colour) {
    keyboard.reset();
    keyboard.brightness(brightness);
    Packet packet{REPORT_ID, 0x80, effect, 0x07, 0x00, 0x00, 0x01, 0x01, 0x01};
    packet[10] = static_cast<std::uint8_t>(colour >> 16);
    packet[11] = static_cast<std::uint8_t>(colour >> 8);
    packet[12] = static_cast<std::uint8_t>(colour);
    keyboard.send(packet);
    keyboard.update();
}

std::uint32_t rainbow(int light) {
    constexpr std::array<std::uint32_t, 7> COLOURS = {
        0xff0000, 0xffa500, 0xffff00, 0x008000, 0x00bfff, 0x0000ff, 0x800080};
    return COLOURS[(light % COLUMNS) * COLOURS.size() / COLUMNS];
}
} // namespace

namespace Keyboard {
bool isPresent() { return find().has_value(); }

bool apply(std::string_view request, int brightness) {
    std::istringstream in{std::string(request)};
    std::string verb;
    std::string argument;
    in >> verb >> argument;
    if (argument.empty() || !(in >> std::ws).eof())
        return false;

    const bool isBrightness = verb == "brightness";
    if (!isBrightness && verb != "static" && verb != "breathe" &&
        verb != "wave" && verb != "bkf" && verb != "rainbow")
        return false;
    std::uint32_t value{};
    const char *end = argument.data() + argument.size();
    const auto parsed =
        std::from_chars(argument.data(), end, value, isBrightness ? 10 : 16);
    if (parsed.ec != std::errc{} || parsed.ptr != end ||
        value > (isBrightness ? 100U : 0xffffffU))
        return false;

    const auto path = find();
    if (!path)
        return false;
    Controller keyboard(*path);
    brightness = std::clamp(brightness, 0, 100);

    if (isBrightness)
        keyboard.brightness(static_cast<int>(value));
    else if (verb == "static")
        showColours(keyboard, brightness, [value](int) { return value; });
    else if (verb == "rainbow")
        showColours(keyboard, brightness, rainbow);
    else
        showEffect(keyboard, brightness,
                   verb == "breathe" ? EFFECT_BREATHE
                   : verb == "wave"  ? EFFECT_WAVE
                                     : EFFECT_SCANNER,
                   value);
    return keyboard.ok;
}
} // namespace Keyboard
