#pragma once
// NyxUi — in-game ESP renderer drawn in the old Nyx panel's exact style.
// Reads the same client state the PARAXiT client uses (GameData view matrix + entity table)
// and draws boxes/lines/skeleton/info-card with the old panel's geometry, thickness, glow
// and fonts. The client's own ESP drawing flags are neutralised (NyxEsp_DisableParaxit).
#include "nyx_ui_imgui.h"

bool NyxEsp_Active(const NyxUiState& s);
void NyxEsp_Render(const NyxUiState& s);
void NyxEsp_DisableParaxit(void* st);

// Client-thread pump. The client's own managed runtime (NyxCli.dll) crashes with a GC heap
// fault (0xc0000005 at NyxCli+0x3c0bd, IGCHeap::Promote) about 38 s after ADB connect if any
// of its functions are called from a foreign (non-client) thread. Every client call now
// happens here, inside the client's own UI thread (the cimgui igBegin hook), and results are
// published to the overlay thread through plain memory.
void  NyxEsp_ClientPump(void);   // call from Hooked_igBegin (client UI thread)
void  NyxEsp_RequestConnect(void);// ask the pump to invoke the client Connect handler
void* NyxEsp_Settings(void);     // last settings ptr fetched by the pump (may be null)
void* NyxEsp_UiState(void);      // last UiState ptr fetched by the pump (may be null)
void* NyxEsp_GameHwnd(void);     // main emulator/game window (for focus restore)
