#include "Daemon.h"
#include "EffectController.h"
#include "KeyBinder.h"
#include "LightFX.h"
#include "helper.h"
#include <cerrno>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <loguru.hpp>
#include <poll.h>
#include <pwd.h>
#include <sys/eventfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>
#include <utility>

#define BUF_SIZE 1024

namespace {
constexpr uid_t EXPECTED_UID = 1000;

int s_signalFd = -1;

// Only wakes the server loop. Shutting down from here would join the hotkey
// thread while the interrupted thread may hold a lock that thread is waiting
// on.
void daemon_signal_handler(int /*unused*/) {
    const int savedErrno = errno;
    const std::uint64_t one = 1;
    [[maybe_unused]] const auto written = write(s_signalFd, &one, sizeof(one));
    errno = savedErrno;
}
} // namespace

Daemon::Daemon(EffectController &effectsController, std::string socket_path)
    : m_running(false), m_server_fd(-1), m_socket_path(std::move(socket_path)),
      m_effectsController(effectsController) {}

// Daemon::~Daemon() { stop(); }

Daemon::~Daemon() { LOG_S(INFO) << "Daemon Module deinitialized"; }
bool Daemon::isDaemonRunning() {
    return (access(m_socket_path.c_str(), F_OK) == 0 &&
            std::filesystem::exists(m_socket_path));
}

void Daemon::m_StopBinder() {
    if (m_binder != nullptr) {
        m_binder->stop();
        if (m_keybinderThread.joinable())
            m_keybinderThread.join();
        // Delete the binder
        delete m_binder;
        m_binder = nullptr;
    }
}

void Daemon::stop() {
    if (!m_running)
        return;
    // NOTE: Fix double free
    if (m_stopped.exchange(true))
        return;
    if (m_server_fd != -1)
        close(m_server_fd);
    unlink(m_socket_path.c_str());
    LOG_S(INFO) << "Cleaned up socket file. Daemon stopped.";
    LOG_S(INFO) << "Stopping KeyBinder Module";
    m_StopBinder();
}

void Daemon::m_onGmodeKey() {
    if (m_onGmodeKeyCallback) {
        m_onGmodeKeyCallback();
    } else
        LOG_S(ERROR) << "GMode Callback Not set";
}

void Daemon::m_onLightKey() {
    const std::string path = "/etc/awcc/brightness";

    if (std::filesystem::exists(path)) {
        std::ifstream in(path);
        int value;
        if (in >> value) {
            if (value == 0 || value == 50 || value == 100) {
                m_brightness = value;
            }
        }
    }

    switch (m_brightness) {
    case 0:
        m_brightness = 50;
        break;
    case 50:
        m_brightness = 100;
        break;
    case 100:
        m_brightness = 0;
        break;
    default:
        m_brightness = 0;
        break;
    }

    m_effectsController.Brightness(m_brightness);

    std::ofstream out(path);
    if (out) {
        out << m_brightness;
    }
}

void Daemon::m_shutdown(int status) {
    if (m_shutdownHandler)
        m_shutdownHandler();
    stop();
    exit(status);
}

void Daemon::init() {
    if (isDaemonRunning()) {
        LOG_S(ERROR)
            << "Socket file exists. Another daemon may be running. Exiting.";
        exit(1);
    }

    // Desktop systems do not expose the internal laptop keyboard used for
    // Alienware hotkeys. Keep the daemon usable and only skip those hotkeys.
    m_binder = new KeyBinder("AT Translated Set 2 keyboard");
    if (m_binder->isAvailable()) {
        m_binder->setOnGModeKey([this]() { this->m_onGmodeKey(); });
        m_binder->setOnLightKey([this]() { this->m_onLightKey(); });
        m_keybinderThread = std::thread([this]() { this->m_binder->run(); });
    } else {
        LOG_S(WARNING) << "Internal keyboard hotkeys unavailable; continuing "
                          "without KeyBinder";
        delete m_binder;
        m_binder = nullptr;
    }

    s_signalFd = eventfd(0, EFD_CLOEXEC);
    if (s_signalFd < 0) {
        LOG_S(ERROR) << "Failed to create eventfd: " << strerror(errno);
        exit(1);
    }
    signal(SIGINT, daemon_signal_handler);
    signal(SIGTERM, daemon_signal_handler);

    // Close-on-exec: the G-Mode key spawns dbus-send while clients are open.
    m_server_fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (m_server_fd < 0) {
        LOG_S(ERROR) << "Failed to create socket: " << strerror(errno);
        exit(1);
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, m_socket_path.c_str(), sizeof(addr.sun_path) - 1);

    if (bind(m_server_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        LOG_S(ERROR) << "Failed to bind socket: " << strerror(errno);
        exit(1);
    }

    // Security: set permissions and ownership
    // If running as root, chown to your app user and chmod to 0600
    chown(m_socket_path.c_str(), EXPECTED_UID, EXPECTED_UID);
    chmod(m_socket_path.c_str(), 0600);

    listen(m_server_fd, 5);
    m_running = true;
    LOG_S(INFO) << "Daemon listening on " << m_socket_path;

    pollfd fds[] = {{.fd = m_server_fd, .events = POLLIN, .revents = 0},
                    {.fd = s_signalFd, .events = POLLIN, .revents = 0}};
    while (m_running) {
        if (m_binder != nullptr && m_binder->isAvailable() &&
            !m_keybinderThread.joinable()) {
            LOG_S(ERROR) << "KeyBinder thread has exited!";
            m_StopBinder();
            break;
        }

        const int wait = m_periodicTask ? m_periodicTask() : -1;
        if (poll(fds, 2, wait) < 0) {
            if (errno == EINTR)
                continue;
            LOG_S(ERROR) << "poll failed: " << strerror(errno);
            m_shutdown(1);
        }
        if (fds[1].revents != 0)
            m_shutdown(0);
        if (fds[0].revents == 0)
            continue;

        int client_fd = accept4(m_server_fd, nullptr, nullptr, SOCK_CLOEXEC);
        if (client_fd < 0) {
            if (errno == EINTR)
                continue;
            LOG_S(ERROR) << "Accept failed: " << strerror(errno);
            continue;
        }

        // SO_PEERCRED security check (Linux only)
        struct ucred cred;
        socklen_t len = sizeof(cred);
        if (getsockopt(client_fd, SOL_SOCKET, SO_PEERCRED, &cred, &len) == 0) {
            LOG_S(INFO) << "fixme: Client UID " << cred.uid;
            if (cred.uid != EXPECTED_UID) {
                LOG_S(ERROR)
                    << "Rejected unauthorized client (UID=" << cred.uid << ")";
                close(client_fd);
                continue;
            }
        } else {
            LOG_S(ERROR) << "Failed to get peer credentials: "
                         << strerror(errno);
            close(client_fd);
            continue;
        }

        // A silent client must not stall other requests or shutdown.
        const timeval timeout{.tv_sec = 1, .tv_usec = 0};
        setsockopt(client_fd, SOL_SOCKET, SO_RCVTIMEO, &timeout,
                   sizeof(timeout));

        std::array<char, BUF_SIZE> buf{};
        int n = read(client_fd, buf.data(), buf.size() - 1);
        if (n > 0) {
            buf[n] = '\0';
            // Sanitize input for command check
            std::string cmd(buf.data());
            cmd.erase(cmd.find_last_not_of(" \n\r\t") + 1);
            if (cmd == "stop") {
                LOG_S(INFO) << "Received stop command, shutting down daemon.";
                send(client_fd, "Daemon stopped", 15, MSG_NOSIGNAL);
                close(client_fd);
                m_shutdown(0);
            } else {
                LOG_S(INFO) << "Request: " << cmd;
                std::string output =
                    m_requestHandler ? m_requestHandler(cmd) : "error";
                // A client that already hung up must not raise SIGPIPE.
                send(client_fd, output.c_str(), output.size(), MSG_NOSIGNAL);
            }
        }
        close(client_fd);
    }
}
std::string Daemon::executeFromDaemon(const std::string &request) {
    int sock_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (sock_fd < 0) {
        LOG_S(ERROR) << "Socket error: " << strerror(errno);
        return "Socket error";
    }

    struct sockaddr_un addr;
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, m_socket_path.c_str(), sizeof(addr.sun_path) - 1);

    if (connect(sock_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        LOG_S(ERROR) << "Connect error: " << strerror(errno);
        close(sock_fd);
        return "Connect error";
    }

    if (write(sock_fd, request.data(), request.size()) < 0) {
        LOG_S(ERROR) << "Write error: " << strerror(errno);
        close(sock_fd);
        return "Write error";
    }

    std::array<char, BUF_SIZE> buf{};
    std::string output;
    int n;
    while ((n = read(sock_fd, buf.data(), buf.size() - 1)) > 0) {
        buf[n] = '\0';
        output += buf.data();
    }
    close(sock_fd);
    if (output.starts_with("Rejected")) {
        LOG_S(ERROR) << "awccd rejected the request. After upgrading, restart "
                        "it and reopen the GUI.";
    }
    return output;
}
