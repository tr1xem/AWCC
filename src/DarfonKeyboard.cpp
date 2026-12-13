#include "DarfonKeyboard.h"
#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <format>
#include <fstream>
#include <linux/hidraw.h>
#include <loguru.hpp>
#include <sys/ioctl.h>
#include <thread>
#include <unistd.h>

DarfonKeyboard::DarfonKeyboard() {
    LOG_S(INFO) << "DarfonKeyboard Module initialized";
}

DarfonKeyboard::~DarfonKeyboard() {
    close();
    LOG_S(INFO) << "DarfonKeyboard Module deinitialized";
}

std::string DarfonKeyboard::findHidrawPath(uint16_t vendorId,
                                           uint16_t productId) {
    const std::string target =
        std::format("0003:{:08X}:{:08X}", vendorId, productId);
    const std::filesystem::path hidrawRoot("/sys/class/hidraw");
    if (!std::filesystem::exists(hidrawRoot)) {
        return {};
    }

    for (const auto &entry : std::filesystem::directory_iterator(hidrawRoot)) {
        const auto ueventPath = entry.path() / "device" / "uevent";
        std::ifstream file(ueventPath);
        if (!file.is_open()) {
            continue;
        }
        std::string line;
        while (std::getline(file, line)) {
            if (!line.starts_with("HID_ID=")) {
                continue;
            }
            std::string hidId = line.substr(7);
            std::ranges::transform(hidId, hidId.begin(), [](unsigned char c) {
                return static_cast<char>(std::toupper(c));
            });
            if (hidId == target) {
                return "/dev/" + entry.path().filename().string();
            }
        }
    }
    return {};
}

bool DarfonKeyboard::open(uint16_t vendorId, uint16_t productId) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_fd >= 0) {
        return true;
    }

    m_devicePath = findHidrawPath(vendorId, productId);
    if (m_devicePath.empty()) {
        LOG_S(INFO) << "No Darfon keyboard hidraw device found for "
                    << std::format("{:04x}:{:04x}", vendorId, productId);
        return false;
    }

    m_fd = ::open(m_devicePath.c_str(), O_RDWR | O_CLOEXEC);
    if (m_fd < 0) {
        LOG_S(ERROR) << "Failed to open Darfon keyboard " << m_devicePath
                     << ": " << std::strerror(errno)
                     << " (check udev rules in /etc/udev/rules.d/70-awcc.rules)";
        return false;
    }

    LOG_S(INFO) << "Opened Darfon keyboard at " << m_devicePath << " ("
                << std::format("{:04x}:{:04x}", vendorId, productId) << ")";
    m_initialized = false;
    return true;
}

void DarfonKeyboard::close() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_fd >= 0) {
        ::close(m_fd);
        m_fd = -1;
        m_initialized = false;
    }
}

bool DarfonKeyboard::sendFeature(std::span<const uint8_t> payload,
                                 int delayMs) {
    if (m_fd < 0) {
        return false;
    }

    std::array<uint8_t, m_packetSize> buf{};
    buf[0] = m_reportId;
    const size_t copyLen = std::min(payload.size(), m_packetSize - 1);
    std::memcpy(buf.data() + 1, payload.data(), copyLen);

    if (ioctl(m_fd, HIDIOCSFEATURE(m_packetSize), buf.data()) < 0) {
        LOG_S(ERROR) << "HIDIOCSFEATURE failed on " << m_devicePath << ": "
                     << std::strerror(errno);
        return false;
    }

    if (delayMs > 0) {
        std::this_thread::sleep_for(std::chrono::milliseconds(delayMs));
    }
    return true;
}

bool DarfonKeyboard::getFeature(std::array<uint8_t, m_packetSize> &out) {
    if (m_fd < 0) {
        return false;
    }

    out.fill(0);
    out[0] = m_reportId;
    if (ioctl(m_fd, HIDIOCGFEATURE(m_packetSize), out.data()) < 0) {
        LOG_S(ERROR) << "HIDIOCGFEATURE failed on " << m_devicePath << ": "
                     << std::strerror(errno);
        return false;
    }
    return true;
}

bool DarfonKeyboard::handshakeLocked(bool sendReset) {
    if (sendReset) {
        constexpr std::array<uint8_t, 1> resetCmd{m_cmdReset};
        if (!sendFeature(resetCmd, 10)) {
            return false;
        }
    }

    constexpr std::array<uint8_t, 1> statusCmd{m_cmdStatus};
    if (!sendFeature(statusCmd, 10)) {
        return false;
    }

    std::array<uint8_t, m_packetSize> resp{};
    if (!getFeature(resp)) {
        return false;
    }
    if (resp[0] != m_reportId || resp[1] != m_cmdStatus) {
        LOG_S(WARNING) << "Unexpected Darfon status response: "
                       << std::format("{:02x} {:02x} {:02x}", resp[0], resp[1],
                                      resp[2]);
    }

    const std::array<uint8_t, 4> turnOnCmd{m_cmdTurnOn, 0x38, 0x9C,
                                           m_hwBrightness};
    if (!sendFeature(turnOnCmd, 10)) {
        return false;
    }

    m_initialized = true;
    return true;
}

bool DarfonKeyboard::setBrightness(uint8_t brightness255) {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_hwBrightness = brightness255;
    if (m_fd < 0) {
        return false;
    }
    const std::array<uint8_t, 4> turnOnCmd{m_cmdTurnOn, 0x38, 0x9C,
                                           m_hwBrightness};
    return sendFeature(turnOnCmd, 8);
}

bool DarfonKeyboard::applyFrame(std::span<const DarfonLedColor> leds,
                                bool withReset) {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_fd < 0) {
        return false;
    }

    if (withReset || !m_initialized) {
        if (!handshakeLocked(withReset)) {
            return false;
        }
    }

    // Stream LEDs in chunks of up to 15 per 64-byte packet:
    // [0xCC] [0x8C 0x02 0x00] [ledId, R, G, B] x N
    for (size_t offset = 0; offset < leds.size();
         offset += m_maxLedsPerPacket) {
        const size_t count =
            std::min(m_maxLedsPerPacket, leds.size() - offset);
        std::array<uint8_t, m_packetSize - 1> payload{};
        payload[0] = m_cmdColorBlock;
        payload[1] = 0x02;
        payload[2] = 0x00;

        for (size_t i = 0; i < count; ++i) {
            const auto &led = leds[offset + i];
            const size_t base = 3 + (i * 4);
            payload[base] = led.ledId;
            payload[base + 1] = led.r;
            payload[base + 2] = led.g;
            payload[base + 3] = led.b;
        }

        if (!sendFeature(payload, 5)) {
            return false;
        }
    }

    constexpr std::array<uint8_t, 2> loopCmd{m_cmdColorBlock, 0x13};
    if (!sendFeature(loopCmd, 5)) {
        return false;
    }

    constexpr std::array<uint8_t, 3> updateCmd{m_cmdUpdate, 0x01, 0xFF};
    if (!sendFeature(updateCmd, 5)) {
        return false;
    }

    return true;
}
