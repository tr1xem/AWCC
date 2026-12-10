#include "EffectController.h"
#include "Gui.h"
#include "Renderui.h"
#include "helper.h"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "resource.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <format>
#include <loguru.hpp>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#define GL_SILENCE_DEPRECATION
#include <GLFW/glfw3.h>

static void glfw_error_callback(int error, const char *description) {
    LOG_S(ERROR) << "GLFW Error " << error << ": " << description;
}

static void keepWindowSizeFixed(GLFWwindow *window, int bufferWidth,
                                int bufferHeight) {
    int w = 600, h = 900;
    glfwGetWindowSize(window, &w, &h);
    if (w != bufferWidth) {
        w = float(w);
        h = float(h);
        glfwSetWindowSize(window, w * w / bufferWidth, h * h / bufferHeight);
    }
}
namespace {

struct PolledSnapshot {
    std::uint64_t generation{0};
    ThermalModes mode{ThermalModes::Manual};
    int cpuBoost{-1};
    int gpuBoost{-1};
    int brightness{-1};
    bool turbo{false};
};

struct PollerContext {
    std::mutex mutex;
    std::condition_variable cv;
    bool stopRequested{false};
    bool refreshRequested{false};
    std::atomic<bool> iconified{false};
    std::optional<PolledSnapshot> latestSnapshot;

    void requestRefresh() {
        {
            std::scoped_lock lock(mutex);
            refreshRequested = true;
        }
        cv.notify_one();
    }
};

int modeToButtonIndex(ThermalModes mode, bool hasBatterySaver) {
    const std::array<ThermalModes, 5> buttonModes{
        hasBatterySaver ? ThermalModes::BatterySaver : ThermalModes::Cool,
        ThermalModes::Quiet,
        ThermalModes::Balanced,
        ThermalModes::Performance,
        ThermalModes::Gmode,
    };
    for (int i = 0; i < static_cast<int>(buttonModes.size()); ++i) {
        if (buttonModes[i] == mode) {
            return i;
        }
    }
    return -1;
}

int clampBoostOrZero(int value) {
    return value >= 0 ? std::clamp(value, 0, 100) : 0;
}

} // namespace

bool RenderUi::Init(Thermals &thermals, AcpiUtils &acpiUtils,
                    EffectController &effects) {
    glfwSetErrorCallback(glfw_error_callback);
    glfwInitHint(GLFW_WAYLAND_LIBDECOR, GLFW_WAYLAND_DISABLE_LIBDECOR);
    if (glfwInit() == 0)
        return false;

    const char *glsl_version = "#version 130";
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);
    std::string title =
        std::format("Alienware Command Centre - {}", Helper::getDeviceName());
    GLFWwindow *window =
        glfwCreateWindow(600, 900, title.c_str(), nullptr, nullptr);
    if (window == nullptr)
        return true;
    glfwMakeContextCurrent(window);
    glfwSwapInterval(1);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.IniFilename = nullptr;  // Disable imgui.ini (window is fixed-size, no layout to save)
    (void)io;
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;
    ImFont *font = io.Fonts->AddFontFromMemoryTTF(
        roboto_regular, static_cast<int>(roboto_regular_len), 17.0F, &cfg);
    ImFont *fontbold = io.Fonts->AddFontFromMemoryTTF(
        roboto_bold, static_cast<int>(roboto_bold_len), 18.0F, &cfg);
    ImFont *smallFont = io.Fonts->AddFontFromMemoryTTF(
        roboto_light, static_cast<int>(roboto_light_len), 17.0F, &cfg);
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version);

    // Our state
    const bool hasBatterySaver =
        acpiUtils.hasThermalMode(ThermalModeSet::BatterySaver);

    Gui::State state;
    state.selectedMode =
        modeToButtonIndex(thermals.getCurrentMode(), hasBatterySaver);
    state.cpuBoost.init(clampBoostOrZero(thermals.getCpuBoost()));
    state.gpuBoost.init(clampBoostOrZero(thermals.getGpuBoost()));
    state.brightness.init(std::clamp(effects.getBrightness(), 0, 100));
    state.turbo = acpiUtils.getTurboBoost();

    PollerContext poller;
    state.onModeChanged = [&poller]() { poller.requestRefresh(); };

    constexpr auto kPollInterval = std::chrono::milliseconds(1000);
    std::thread pollThread([&]() {
        while (true) {
            {
                std::unique_lock lock(poller.mutex);
                poller.cv.wait_for(lock, kPollInterval, [&poller]() {
                    return poller.stopRequested || poller.refreshRequested;
                });
                if (poller.stopRequested) {
                    break;
                }
                poller.refreshRequested = false;
            }

            if (poller.iconified.load(std::memory_order_relaxed)) {
                continue;
            }

            const std::uint64_t pollGen =
                state.editGeneration.load(std::memory_order_acquire);
            PolledSnapshot snapshot{
                .generation = pollGen,
                .mode = thermals.getCurrentMode(),
                .cpuBoost = thermals.getCpuBoost(),
                .gpuBoost = thermals.getGpuBoost(),
                .brightness = effects.getBrightness(),
                .turbo = acpiUtils.getTurboBoost(),
            };

            std::scoped_lock lock(poller.mutex);
            if (!poller.stopRequested) {
                poller.latestSnapshot = snapshot;
            }
        }
    });

    bool wasIconified = false;
    bool wasFocused = glfwGetWindowAttrib(window, GLFW_FOCUSED) != 0;

    // Main loop
    while (glfwWindowShouldClose(window) == 0) {
        glfwPollEvents();
        const bool isIconified =
            glfwGetWindowAttrib(window, GLFW_ICONIFIED) != 0;
        poller.iconified.store(isIconified, std::memory_order_relaxed);
        if (isIconified) {
            wasIconified = true;
            ImGui_ImplGlfw_Sleep(10);
            continue;
        }

        const bool isFocused = glfwGetWindowAttrib(window, GLFW_FOCUSED) != 0;
        if (wasIconified || (!wasFocused && isFocused)) {
            poller.requestRefresh();
        }
        wasIconified = false;
        wasFocused = isFocused;

        std::optional<PolledSnapshot> snapshot;
        {
            std::scoped_lock lock(poller.mutex);
            if (poller.latestSnapshot.has_value()) {
                snapshot = poller.latestSnapshot;
                poller.latestSnapshot.reset();
            }
        }
        if (snapshot.has_value() &&
            snapshot->generation ==
                state.editGeneration.load(std::memory_order_acquire)) {
            state.selectedMode =
                modeToButtonIndex(snapshot->mode, hasBatterySaver);
            if (snapshot->cpuBoost >= 0) {
                state.cpuBoost.syncFromExternal(
                    std::clamp(snapshot->cpuBoost, 0, 100));
            }
            if (snapshot->gpuBoost >= 0) {
                state.gpuBoost.syncFromExternal(
                    std::clamp(snapshot->gpuBoost, 0, 100));
            }
            if (snapshot->brightness >= 0) {
                state.brightness.syncFromExternal(
                    std::clamp(snapshot->brightness, 0, 100));
            }
            state.turbo = snapshot->turbo;
        }

        int h = 0;
        int w = 0;
        glfwGetWindowSize(window, &w, &h);
        // Start the Dear ImGui frame
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImVec4 clear_color = ImVec4(0.00F, 0.00F, 0.00F, 0.00F);

        // LOG_S(INFO) << "Rendering" << h << w;
        Gui::App(h, w, thermals, acpiUtils, state, *smallFont, *fontbold,
                 effects);

        // Rendering
        ImGui::Render();
        int display_w, display_h;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        glViewport(0, 0, display_w, display_h);
        glClearColor(clear_color.x * clear_color.w,
                     clear_color.y * clear_color.w,
                     clear_color.z * clear_color.w, clear_color.w);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        // Update and Render additional Platform Windows
        // (Platform functions may change the current OpenGL context, so we
        // save/restore it to make it easier to paste this code elsewhere.
        //  For this specific demo app we could also call
        //  glfwMakeContextCurrent(window) directly)
        // if ((io.ConfigFlags & ImGuiConfigFlags_ViewportsEnable) != 0) {
        //     GLFWwindow *backup_current_context = glfwGetCurrentContext();
        //     ImGui::UpdatePlatformWindows();
        //     ImGui::RenderPlatformWindowsDefault();
        //     glfwMakeContextCurrent(backup_current_context);
        // }

        glfwSwapBuffers(window);
    }
    {
        std::scoped_lock lock(poller.mutex);
        poller.stopRequested = true;
    }
    poller.cv.notify_all();
    if (pollThread.joinable()) {
        pollThread.join();
    }

    // Cleanup
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();

    return false;
}
