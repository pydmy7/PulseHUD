#pragma once

#include <windows.h>
#include "Hud.h"

// Repaint only when the integer changes or Windows moves/rescales the overlay.
bool drawOverlay(HWND window, HMONITOR monitor, int fps, bool lower, Hud* hud);
