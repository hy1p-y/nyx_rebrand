#pragma once
// Host-side ESP adapter: projects the NativeAOT client's entity table with the new
// client's own W2S math and feeds the verbatim old-panel ESP render block.
#include <windows.h>
#include "imgui.h"

struct NyxEspConfig {
    bool  line      = false;
    bool  info      = false;
    bool  boxV1     = false;
    bool  boxV2     = false;
    bool  boxFilled = false;
    bool  bones     = false;
    bool  showInvis = false;
    bool  rgb       = false;
    int   lineType  = 0;
    int   lineType1 = 0;
    float maxDistance = 100.0f;
    float lineWidth   = 1.5f;
    float rgbSpeed    = 1.0f;
    ImVec4 boxColorV1    = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    ImVec4 boxColorV2    = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    ImVec4 distanceColor = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    ImVec4 lineColor     = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    ImVec4 nameColor     = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    ImVec4 bonesColor    = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    ImVec4 boxFillColor  = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
    ImVec4 healthColor   = ImVec4(0.0f, 1.0f, 0.0f, 1.0f);
};

// Push the UI/settings state into the old ESP globals (called once per frame).
void NyxEsp_SetConfig(const NyxEspConfig& cfg);
// Map the old-fork widget font slots to the new panel's UI fonts.
void NyxEsp_SetFonts(ImFont* primaryFont, ImFont* secondFont);
// Add the old panel's embedded ESP fonts (Poppins 20/18 + NotoRegular 16) to the atlas.
// Must be called once before the first ImGui frame, after NyxEsp_SetFonts.
void NyxEsp_LoadOldFonts(ImFontAtlas* atlas);
// Render all eligible host entities into ImGui's background draw list.
// client: NyxCli.dll / Client.dll module handle. screenW/H: overlay window size.
void NyxEsp_Render(HMODULE client, int screenW, int screenH);
