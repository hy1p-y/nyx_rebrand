#pragma once
// NyxUi — old Nyx panel ESP brain (VMM guest-memory reader + oldesp/oldesp_frame.inc).
// Implemented in nyx_old_esp.cpp; called from NyxEsp_Render (nyx_esp.cpp).
#include "nyx_ui_imgui.h"

void NyxOldEsp_Run(const NyxUiState& s);
