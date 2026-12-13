#pragma once
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

enum class LightingControllerType : std::uint8_t {
    ELC = 0,
    Darfon = 1
};

enum class LightingEffect : std::uint8_t {
    Static = 0,
    Breathe = 1,
    Spectrum = 2,
    Wave = 3,
    Rainbow = 4,
    BackAndForth = 5,
    DefaultBlue = 6,
    Off = 7
};

struct ZoneDefinition {
    std::string id;
    std::string name;
    LightingControllerType controller{LightingControllerType::ELC};
    std::vector<uint8_t> leds;
    bool overlay{false};
};

struct ZoneState {
    LightingEffect effect{LightingEffect::Static};
    uint32_t color{0x00FFFF};
    uint8_t brightness{100};
    uint16_t duration{1000};
    bool enabled{true};
};

struct DarfonKeyboardConfig {
    bool configured{false};
    uint16_t vendorId{0x0d62};
    uint16_t productId{0x0a1c};
    uint8_t rows{7};
    uint8_t cols{20};
    uint8_t maxLed{140};
};

inline const char *lightingEffectName(LightingEffect effect) {
    switch (effect) {
    case LightingEffect::Static:
        return "Static";
    case LightingEffect::Breathe:
        return "Breathe";
    case LightingEffect::Spectrum:
        return "Spectrum";
    case LightingEffect::Wave:
        return "Wave";
    case LightingEffect::Rainbow:
        return "Rainbow";
    case LightingEffect::BackAndForth:
        return "Back and Forth";
    case LightingEffect::DefaultBlue:
        return "Default blue";
    case LightingEffect::Off:
        return "Off";
    }
    return "Static";
}

inline std::string lightingEffectKey(LightingEffect effect) {
    switch (effect) {
    case LightingEffect::Static:
        return "static";
    case LightingEffect::Breathe:
        return "breathe";
    case LightingEffect::Spectrum:
        return "spectrum";
    case LightingEffect::Wave:
        return "wave";
    case LightingEffect::Rainbow:
        return "rainbow";
    case LightingEffect::BackAndForth:
        return "bkf";
    case LightingEffect::DefaultBlue:
        return "defaultblue";
    case LightingEffect::Off:
        return "off";
    }
    return "static";
}

inline LightingEffect parseLightingEffectKey(std::string_view key) {
    if (key == "static")
        return LightingEffect::Static;
    if (key == "breathe")
        return LightingEffect::Breathe;
    if (key == "spectrum")
        return LightingEffect::Spectrum;
    if (key == "wave")
        return LightingEffect::Wave;
    if (key == "rainbow")
        return LightingEffect::Rainbow;
    if (key == "bkf" || key == "backandforth")
        return LightingEffect::BackAndForth;
    if (key == "defaultblue")
        return LightingEffect::DefaultBlue;
    if (key == "off")
        return LightingEffect::Off;
    return LightingEffect::Static;
}
