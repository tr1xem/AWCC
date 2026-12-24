#include "EffectController.h"
#include "Gui.h"
#include "Renderui.h"
#include "helper.h"
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include "imgui_internal.h" // the queue of pending input
#include "resource.h"
#include <algorithm>
#include <format>
#include <loguru.hpp>
#include <string>
#define GL_SILENCE_DEPRECATION
#include <GLFW/glfw3.h>

static void glfw_error_callback(int error, const char *description) {
    LOG_S(ERROR) << "GLFW Error " << error << ": " << description;
}

// Exposing or resizing the window needs a redraw but is no ImGui input.
static bool windowDamaged = false;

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
bool RenderUi::Init(Thermals &thermals, AcpiUtils &acpiUtils,
                    EffectController &effects, Daemon &daemon) {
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
    io.IniFilename =
        nullptr; // Disable imgui.ini (window is fixed-size, no layout to save)
    (void)io;
    ImFontConfig cfg;
    cfg.FontDataOwnedByAtlas = false;
    ImFont *font = io.Fonts->AddFontFromMemoryTTF(
        roboto_regular, static_cast<int>(roboto_regular_len), 17.0F, &cfg);
    ImFont *fontbold = io.Fonts->AddFontFromMemoryTTF(
        roboto_bold, static_cast<int>(roboto_bold_len), 18.0F, &cfg);
    ImFont *smallFont = io.Fonts->AddFontFromMemoryTTF(
        roboto_light, static_cast<int>(roboto_light_len), 17.0F, &cfg);
    ImFont *fontfooter = io.Fonts->AddFontFromMemoryTTF(
        roboto_medium, static_cast<int>(roboto_medium_len), 15.0F, &cfg);
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    glfwSetWindowRefreshCallback(window,
                                 [](GLFWwindow *) { windowDamaged = true; });
    glfwSetFramebufferSizeCallback(
        window, [](GLFWwindow *, int, int) { windowDamaged = true; });
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init(glsl_version);

    // Our state

    ThermalModes buttonModes[] = {
        acpiUtils.hasThermalMode(ThermalModeSet::BatterySaver)
            ? ThermalModes::BatterySaver
            : ThermalModes::Cool,
        ThermalModes::Quiet,
        ThermalModes::Balanced,
        ThermalModes::Performance,
        ThermalModes::Gmode,
    };

    static int selected{0};
    {
        ThermalModes current = thermals.getCurrentMode();
        for (int i = 0; i < 5; ++i) {
            if (buttonModes[i] == current) {
                selected = i;
                break;
            }
        }
    }

    static int gpuBoost{thermals.getGpuBoost()};
    static int cpuBoost{thermals.getCpuBoost()};
    static int brightness{effects.getBrightness()};

    static bool turbo{acpiUtils.getTurboBoost()};

    static int h, w;
    // glfwGetFramebufferSize(window, &w, &h);
    // keepWindowSizeFixed(window, w, h);
    // Main loop. Draws only after input or when the UI says a frame is due;
    // ImGui needs a few frames to settle each time.
    constexpr int SETTLE_FRAMES = 3;
    int frames = SETTLE_FRAMES;
    double due = 0.0;
    while (glfwWindowShouldClose(window) == 0) {
        if (frames > 0) {
            glfwPollEvents();
        } else {
            // Gamepad input raises no events.
            const bool gamepad = glfwJoystickIsGamepad(GLFW_JOYSTICK_1);
            const double left = std::max(due - glfwGetTime(), 0.001);
            glfwWaitEventsTimeout(gamepad ? std::min(left, 0.05) : left);
            // The wait also returns for the compositor's replies to our own
            // frames (Wayland), so look for a reason to draw.
            if (!gamepad && !windowDamaged && glfwGetTime() < due &&
                GImGui->InputEventsQueue.empty())
                continue;
            frames = SETTLE_FRAMES;
        }
        windowDamaged = false;
        if (glfwGetWindowAttrib(window, GLFW_ICONIFIED) != 0) {
            glfwWaitEvents();
            continue;
        }
        --frames;

        static int h, w;
        glfwGetWindowSize(window, &w, &h);
        // Start the Dear ImGui frame
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();
        ImVec4 clear_color = ImVec4(0.00F, 0.00F, 0.00F, 0.00F);

        // LOG_S(INFO) << "Rendering" << h << w;
        const double wait = Gui::App(
            h, w, thermals, acpiUtils, selected, gpuBoost, cpuBoost, *smallFont,
            *fontbold, brightness, effects, turbo, daemon, *fontfooter);
        due = glfwGetTime() + wait;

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
    Gui::EndZoneTest(effects);
    // Cleanup
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();

    return false;
}
