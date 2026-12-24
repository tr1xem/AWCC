#pragma once
#include "AcpiUtils.h"
#include "Daemon.h"
#include "EffectController.h"
#include "Thermals.h"
#include <GLFW/glfw3.h>

namespace RenderUi {
bool Init(Thermals &thermals, AcpiUtils &acpiUtils, EffectController &effects,
          Daemon &daemon);

} // namespace RenderUi
