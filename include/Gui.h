#pragma once
#include "AcpiUtils.h"
#include "EffectController.h"
#include "Thermals.h"
#include <atomic>
#include <cstdint>
#include <functional>
#include <imgui.h>

namespace Gui {

struct SliderState {
    int value{0};
    int lastApplied{0};
    float timer{0.0F};
    bool active{false};

    void init(int initial) {
        value = initial;
        lastApplied = initial;
        timer = 0.0F;
        active = false;
    }

    // Only apply external updates when the user isn't dragging or waiting on debounce.
    void syncFromExternal(int externalValue) {
        if (!active && value == lastApplied) {
            value = externalValue;
            lastApplied = externalValue;
        }
    }
};

struct State {
    int selectedMode{-1};
    SliderState cpuBoost;
    SliderState gpuBoost;
    SliderState brightness;
    bool turbo{false};
    std::atomic<std::uint64_t> editGeneration{0};
    std::function<void()> onModeChanged;
};

// Call this once at startup
void App(int h, int w, Thermals &thermals, AcpiUtils &acpiUtils, State &state,
         ImFont &smallFont, ImFont &fontbold, EffectController &effects);

void SetupImGuiStyle();

} // namespace Gui
