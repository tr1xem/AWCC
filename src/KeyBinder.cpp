#include "KeyBinder.h"
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <loguru.hpp>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

KeyBinder::KeyBinder(const std::string &target_device_name, double timeout_sec)
    : fd_(-1), m_stopFd(eventfd(0, EFD_CLOEXEC)), dev_(nullptr),
      m_timeoutSec(timeout_sec) {
    LOG_S(INFO) << "Initializing KeyBinder Module";
    for (const auto &entry :
         std::filesystem::directory_iterator("/dev/input")) {
        if (entry.path().string().find("event") != std::string::npos) {
            int fd =
                open(entry.path().c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0) {
                LOG_S(WARNING) << "Failed to open " << entry.path();
                continue;
            }
            libevdev *dev = nullptr;
            if (libevdev_new_from_fd(fd, &dev) == 0) {
                if (target_device_name == libevdev_get_name(dev)) {
                    fd_ = fd;
                    dev_ = dev;
                    LOG_S(INFO) << "Found device: " << entry.path() << " ("
                                << target_device_name << ")";
                    break;
                }
                libevdev_free(dev);
            }
            close(fd);
        }
    }
    if (dev_ == nullptr) {
        LOG_S(WARNING) << "Device " << target_device_name << " not found!";
    } else {
        LOG_S(INFO) << "KeyBinder module initialized";
    }
}

KeyBinder::~KeyBinder() {
    if (dev_ != nullptr)
        libevdev_free(dev_);
    if (fd_ >= 0)
        close(fd_);
    if (m_stopFd >= 0)
        close(m_stopFd);
}

void KeyBinder::setOnGModeKey(Callback cb) { m_onGmodeKey = std::move(cb); }
void KeyBinder::setOnLightKey(Callback cb) { m_onLightKey = std::move(cb); }

void KeyBinder::run() {
    if (dev_ == nullptr)
        return;
    pollfd fds[] = {{.fd = fd_, .events = POLLIN, .revents = 0},
                    {.fd = m_stopFd, .events = POLLIN, .revents = 0}};
    struct input_event ev;
    while (true) {
        // Sleep until a key event arrives or stop() is called.
        if (poll(fds, 2, -1) < 0) {
            if (errno == EINTR)
                continue;
            LOG_S(ERROR) << "poll failed: " << strerror(errno);
            break;
        }
        if (fds[1].revents != 0)
            break;

        int rc;
        while ((rc = libevdev_next_event(dev_, LIBEVDEV_READ_FLAG_NORMAL,
                                         &ev)) >= 0) {
            if (rc == LIBEVDEV_READ_STATUS_SUCCESS && ev.type == EV_MSC)
                m_handleScanCode(
                    ev.value, static_cast<double>(ev.time.tv_sec) +
                                  static_cast<double>(ev.time.tv_usec) / 1e6);
        }
        if (rc != -EAGAIN) {
            LOG_S(ERROR) << "Error or device removed (rc=" << rc << ")";
            break;
        }
    }
}

void KeyBinder::m_handleScanCode(int code, double time) {
    // NOTE:For EV_MSC, ev.value is the key id
    // Also MSC key dont support active high and low
    // Debounce on when the key was pressed: the release is queued while a slow
    // callback runs and must not count as a second press.
    auto it = m_lastTriggered.find(code);
    if (it != m_lastTriggered.end() && time - it->second < m_timeoutSec)
        return;
    m_lastTriggered[code] = time;

    if (code == 104 && m_onGmodeKey) {
        m_onGmodeKey();
    } else if (code == 105 && m_onLightKey) {
        m_onLightKey();
    }
}

void KeyBinder::stop() { eventfd_write(m_stopFd, 1); }
