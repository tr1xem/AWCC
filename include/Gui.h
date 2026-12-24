#pragma once
#include "AcpiUtils.h"
#include "Daemon.h"
#include "EffectController.h"
#include "Settings.h"
#include "Thermals.h"
#include <imgui.h>

namespace Gui {
// Draws one frame. Returns the seconds until the next one is due even if there
// is no input.
double App(int h, int w, Thermals &thermals, AcpiUtils &acpiUtils,
           int &selectedMode, int &gpuBoost, int &cpuBoost, ImFont &smallFont,
           ImFont &fontbold, int &brightness, EffectController &effects,
           bool &turbo, Daemon &daemon, ImFont &fontfooter);

void SetupImGuiStyle();

// The "Fan Curve" tab. Updates `saved` with what awccd accepts.
void CurveTab(Daemon &daemon, Settings &saved, const Sensors &sensors,
              int cpuBoost, int gpuBoost);
// The "Lights" tab: finds the lighting zones by lighting one at a time.
void LightsTab(Daemon &daemon, EffectController &effects,
               const std::vector<std::uint8_t> &databaseZones, Settings &saved);
// Restores the lights if a zone test is still running.
void EndZoneTest(EffectController &effects);

} // namespace Gui
