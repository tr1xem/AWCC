#pragma once
#include <string_view>

// Per-key RGB keyboard controllers (Darfon, AlienFX API v5), driven with HID
// feature reports through hidraw. The same interface can carry key input, so
// only root opens it: other processes ask awccd.
namespace Keyboard {
// Whether a controller is present. Needs no privileges.
bool isPresent();
// Carries out "static|breathe|wave|bkf|rainbow <rrggbb>" or
// "brightness <0-100>". Effects are shown at `brightness` percent. Needs root.
bool apply(std::string_view request, int brightness);
} // namespace Keyboard
