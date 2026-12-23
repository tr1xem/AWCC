#pragma once
#include "EffectController.h"
#include "KeyBinder.h"
#include <atomic>
#include <functional>
#include <loguru.hpp>
#include <string>
#include <string_view>
#include <thread>

class Daemon {
  private:
    bool m_running;
    std::atomic<bool> m_stopped{false};
    int m_server_fd;
    std::string m_socket_path;
    std::thread m_keybinderThread;
    void m_StopBinder();
    KeyBinder *m_binder = nullptr;
    EffectController &m_effectsController;
    // Thermals &thermals;

    short m_brightness{};
    void m_onGmodeKey();
    void m_onLightKey();
    std::function<void()> m_onGmodeKeyCallback;
    std::function<std::string(std::string_view)> m_requestHandler;

  public:
    Daemon(EffectController &effectsController,
           std::string socket_path = "/tmp/awcc.sock");
    ~Daemon();
    void setOnGmodeKeyCallback(std::function<void()> cb) {
        m_onGmodeKeyCallback = std::move(cb);
    }
    void
    setRequestHandler(std::function<std::string(std::string_view)> handler) {
        m_requestHandler = std::move(handler);
    }
    bool isDaemonRunning();
    void init();
    // Client side: sends a request to the running daemon and returns its reply.
    std::string executeFromDaemon(const std::string &request);
    void stop();
    [[nodiscard]] bool isServerMode() const { return m_running; }
    // NOTE: This is not needed as handled manually
    // ~Daemon();
};
