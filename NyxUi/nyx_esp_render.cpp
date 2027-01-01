// Host-side ESP adapter for the new NativeAOT client + verbatim v193 ESP render block.
// The draw block below is inserted byte-for-byte from the old panel's main.cpp
// (lines 1016-1419, CRLF, 28040 bytes); everything around it is the new host adapter.
#define WIN32_LEAN_AND_MEAN
#define _USE_MATH_DEFINES
#define IMGUI_DEFINE_MATH_OPERATORS
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cfloat>
#include <cmath>
#include <algorithm>
#include <chrono>
#include <string>
#include <vector>

#include "imgui.h"
#include "imgui_internal.h"
#include "imgui_settings.h"
#include "nyx_esp_render.h"
#include "nyx_old_fonts.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// ---------------------------------------------------------------------------
// Types / legacy globals consumed by the verbatim render block
// ---------------------------------------------------------------------------
struct Vector2 {
    float X, Y;
    Vector2() : X(0.0f), Y(0.0f) {}
    Vector2(float x, float y) : X(x), Y(y) {}
};

bool  ESPLine = false;
bool  ESPInfo = false;
bool  ESPBoxV1 = false;
bool  ESPBoxV2 = false;
bool  ESPBoxFILLED = false;
bool  ESPBones = false;
bool  ShowInvis = false;
bool  RgbMode = false;
int   g_windowWidth = 0;
int   g_windowHeight = 0;
int   lineType = 0;
int   lineType1 = 0;
float maxDistance = 100.0f;
float EsplineWidth = 1.5f;
float rgbSpeed = 1.0f;
ImVec4 boxColornormalv1 = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
ImVec4 boxColornormalv2 = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
ImVec4 distanciaColor = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
// Old Complementos.h color globals referenced by the render block.
ImVec4 boxColor = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
ImVec4 lineColorEnemy = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
ImVec4 nameColor = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
ImVec4 bonesColor = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
ImVec4 boxColorFilled = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);
ImVec4 healthcolor = ImVec4(0.0f, 1.0f, 0.0f, 1.0f);

// ---------------------------------------------------------------------------
// Host-memory shims for the old guest-memory helpers
// ---------------------------------------------------------------------------
static bool HostRead(uintptr_t address, void* out, size_t len)
{
    if (!address || !out || len == 0 || len > 0x10000) return false;
    SIZE_T got = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), (const void*)address, out, len, &got)) return false;
    return got == len;
}

template <typename T>
static bool HostReadT(uintptr_t address, T& out)
{
    return HostRead(address, &out, sizeof(T));
}

template <typename T>
static bool ReadZ(uintptr_t address, T& data)
{
    return HostReadT<T>(address, data);
}

// New NativeAOT managed string layout: object+0x08 = int32 length, +0x0C = UTF-16 chars.
static uintptr_t StrLenOff()   { return 0x08; }
static uintptr_t StrCharsOff() { return 0x0C; }
static const uintptr_t Player_Name = 0x08; // entity+0x08 -> managed string object

static bool ReadArrayZ2(uintptr_t address, std::vector<uint8_t>& out)
{
    return HostRead(address, out.data(), out.size());
}

static std::string ReadStringZ2(uintptr_t address, int size, bool unicode = true)
{
    if (size <= 0 || size >= 256) return "";

    if (unicode)
    {
        std::vector<uint8_t> stringBytes((size_t)size * 2);
        if (!ReadArrayZ2(address, stringBytes)) return "";

        std::wstring wstr((size_t)size, L'\0');
        memcpy(&wstr[0], stringBytes.data(), (size_t)size * 2);
        size_t nul = wstr.find(L'\0');
        if (nul != std::wstring::npos) wstr.resize(nul);
        if (wstr.empty()) return "";

        int need = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), (int)wstr.size(), nullptr, 0, nullptr, nullptr);
        if (need <= 0) return "";
        std::string out((size_t)need, '\0');
        WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), (int)wstr.size(), &out[0], need, nullptr, nullptr);
        return out;
    }
    std::vector<uint8_t> stringBytes((size_t)size);
    if (!ReadArrayZ2(address, stringBytes)) return "";
    return std::string(stringBytes.begin(), stringBytes.end());
}

static double getCurrentTime()
{
    auto now = std::chrono::high_resolution_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count() / 1000.0;
}

static bool FontHasGlyph(ImFont* f, ImWchar c)
{
    return f && f->FindGlyphNoFallback(c) != nullptr;
}

ImFont* FindFontForChar(ImWchar c)
{
    if (FontHasGlyph(font::noto_reg, c)) return font::noto_reg;
    if (FontHasGlyph(font::noto_korean, c)) return font::noto_korean;
    if (FontHasGlyph(font::noto_khmer, c)) return font::noto_khmer;
    if (FontHasGlyph(font::noto_arabic, c)) return font::noto_arabic;
    if (FontHasGlyph(font::noto_devanagari, c)) return font::noto_devanagari;
    if (FontHasGlyph(font::noto_sinhala, c)) return font::noto_sinhala;
    if (FontHasGlyph(font::noto_tamil, c)) return font::noto_tamil;
    if (FontHasGlyph(font::noto_thai, c)) return font::noto_thai;
    if (FontHasGlyph(font::noto_symbols2, c)) return font::noto_symbols2;
    if (FontHasGlyph(font::unifont, c)) return font::unifont;
    if (font::second_font) return font::second_font;
    if (font::primary_font) return font::primary_font;
    return ImGui::GetFont();
}

// ---------------------------------------------------------------------------
// New NativeAOT client adapter (read-only host memory)
// ---------------------------------------------------------------------------
struct Vec3 { float X, Y, Z; };
struct Proj2 { float x, y; bool ok; };

static Proj2 ProjectPoint(const float m[16], const Vec3& p, int width, int height)
{
    // Matches client RVA 0x495A30 (W2S): column-major matrix offsets, w >= 0.001.
    float xp = p.X * m[0] + p.Y * m[4] + p.Z * m[8]  + m[12];
    float yp = p.X * m[1] + p.Y * m[5] + p.Z * m[9]  + m[13];
    float w  = p.X * m[3] + p.Y * m[7] + p.Z * m[11] + m[15];
    if ((double)w < 0.001) return { -1.0f, -1.0f, false };
    const float halfW = (float)width * 0.5f;
    const float halfH = (float)height * 0.5f;
    const float sx = halfW + (xp * halfW) / w;
    const float sy = halfH - (yp * halfH) / w;
    return { sx, sy, std::isfinite(sx) && std::isfinite(sy) };
}

static bool ReadVec3(uintptr_t entity, uintptr_t off, Vec3& out)
{
    return HostReadT<Vec3>(entity + off, out);
}

// A bone slot is usable only when it holds a finite, non-zero world position.
// The NativeAOT entity's bone array leaves several slots zeroed (notably +0x44,
// +0xE0, +0xEC), and projecting those zeros lands far off-screen.
static bool ValidBone(const Vec3& v)
{
    return std::isfinite(v.X) && std::isfinite(v.Y) && std::isfinite(v.Z) &&
           (std::fabs(v.X) > 0.001f || std::fabs(v.Y) > 0.001f || std::fabs(v.Z) > 0.001f);
}

static Vec3 ReadBoneOr(uintptr_t entity, uintptr_t off, const Vec3& fallback)
{
    Vec3 v{};
    if (ReadVec3(entity, off, v) && ValidBone(v)) return v;
    return fallback;
}

static ImVec2 ToImVec2(const Proj2& p)
{
    return p.ok ? ImVec2(p.x, p.y) : ImVec2(-1.0f, -1.0f);
}

// ---------------------------------------------------------------------------
// Public configuration
// ---------------------------------------------------------------------------
void NyxEsp_SetConfig(const NyxEspConfig& cfg)
{
    ESPLine       = cfg.line;
    ESPInfo       = cfg.info;
    ESPBoxV1      = cfg.boxV1;
    ESPBoxV2      = cfg.boxV2;
    ESPBoxFILLED  = cfg.boxFilled;
    ESPBones      = cfg.bones;
    ShowInvis     = cfg.showInvis;
    RgbMode       = cfg.rgb;
    lineType      = cfg.lineType;
    lineType1     = cfg.lineType1;
    maxDistance   = cfg.maxDistance;
    EsplineWidth  = cfg.lineWidth;
    rgbSpeed      = cfg.rgbSpeed;
    boxColornormalv1 = cfg.boxColorV1;
    boxColornormalv2 = cfg.boxColorV2;
    distanciaColor   = cfg.distanceColor;
    lineColorEnemy   = cfg.lineColor;
    nameColor        = cfg.nameColor;
    bonesColor       = cfg.bonesColor;
    boxColorFilled   = cfg.boxFillColor;
    healthcolor      = cfg.healthColor;
}

void NyxEsp_SetFonts(ImFont* primaryFont, ImFont* secondFont)
{
    ImFont* primary = primaryFont ? primaryFont : secondFont;
    ImFont* second  = secondFont ? secondFont : primaryFont;
    // The old ImGui fork has custom widgets that reference these font slots directly
    // (e.g. InputTextEx uses font::lexend_bold). Map those to the new panel UI fonts so
    // the menu keeps its own look. The ESP font slots (primary_font, second_font,
    // noto_*) are assigned by NyxEsp_LoadOldFonts() to the old panel's embedded fonts.
    font::icomoon = primary;
    font::picomoon = primary;
    font::icon_font = primary;
    font::tab_font = primary;
    font::lexend_bold = second;
    font::lexend_regular = primary;
    font::lexend_general_bold = second;
    font::lexend_general_bold2 = second;
    font::icomoon_widget = primary;
    font::icomoon_widget2 = primary;
    font::icon_font2 = primary;
    font::Nevan = primary;
    font::ContiB = second;
    font::ContiM = primary;
    font::gff = primary;
}

void NyxEsp_LoadOldFonts(ImFontAtlas* atlas)
{
    if (!atlas) return;

    // Exact old-panel font setup (main.cpp lines 322-356):
    //   primary_font = PoppinsRegular 20 (Cyrillic ranges)
    //   second_font  = PoppinsRegular 18 (Cyrillic ranges)
    //   noto_reg     = NotoRegular 16 (full 0x20..0x10FFFF range)
    // All use ImFontConfig defaults (OversampleH=2, OversampleV=1, PixelSnapH=false)
    // because the old panel passed NULL for the config on these three fonts.
    static ImWchar font_range[] = { 0x0020, 0x10FFFF, 0 };
    ImFontConfig cfg;                 // identical defaults to old panel's NULL config
    cfg.FontDataOwnedByAtlas = false; // let the atlas own a copy of our static data
    font::primary_font = atlas->AddFontFromMemoryTTF(
        NyxOldPoppinsRegular, (int)sizeof(NyxOldPoppinsRegular), 20.0f, &cfg,
        atlas->GetGlyphRangesCyrillic());
    font::second_font = atlas->AddFontFromMemoryTTF(
        NyxOldPoppinsRegular, (int)sizeof(NyxOldPoppinsRegular), 18.0f, &cfg,
        atlas->GetGlyphRangesCyrillic());
    font::noto_reg = atlas->AddFontFromMemoryTTF(
        NyxOldNotoRegular, (int)sizeof(NyxOldNotoRegular), 16.0f, &cfg, font_range);

    // The old panel also embedded huge fallback fonts for other scripts (all Noto
    // suites + Unifont). They are not needed for the Latin/Cyrillic names Free Fire
    // uses; keep these slots null so FindFontForChar falls through cleanly.
    font::noto_symbols2 = nullptr;
    font::noto_arabic = nullptr;
    font::noto_devanagari = nullptr;
    font::noto_japanese = nullptr;
    font::noto_khmer = nullptr;
    font::noto_korean = nullptr;
    font::noto_sc = nullptr;
    font::noto_sinhala = nullptr;
    font::noto_tamil = nullptr;
    font::noto_tc = nullptr;
    font::noto_thai = nullptr;
    font::unifont = nullptr;
}

void NyxEsp_Render(HMODULE client, int screenW, int screenH)
{
    g_windowWidth  = screenW;
    g_windowHeight = screenH;

    if (!client) return;
    if (!(ESPLine || ESPInfo || ESPBoxV1 || ESPBoxV2 || ESPBoxFILLED || ESPBones)) return;

    uint8_t* base = (uint8_t*)client;

    // Never call the NativeAOT getters (0x1DE3/0x5B91) from this Win32 thread: entering a
    // class constructor on an unmanaged thread corrupts the client's GC state (intermittent
    // NyxCli.dll+0x3c0bd crash). Mirror the getters directly once their cctor state is 1.
    int32_t cctorState = 0;
    if (!HostReadT<int32_t>((uintptr_t)base + 0x17D90E8, cctorState) || cctorState != 1) return;
    uint8_t* gs = base + 0x17D90F0; // getter 0x1DE3 returns this static GameState address
    if (!gs) return;

    uint8_t valid = 0;
    if (!HostReadT<uint8_t>((uintptr_t)gs + 0x70, valid) || !valid) return;

    float matrix[16] = {};
    if (!HostRead((uintptr_t)gs + 0x74, matrix, sizeof(matrix))) return;

    Vec3 localPos{};
    if (!HostReadT<Vec3>((uintptr_t)gs + 0xC0, localPos)) return;

    int gameW = 0, gameH = 0;
    HostReadT<int>((uintptr_t)gs + 0x68, gameW);
    HostReadT<int>((uintptr_t)gs + 0x6C, gameH);
    if (gameW <= 0 || gameH <= 0) return;

    uint64_t ghwnd = 0;
    HostReadT<uint64_t>((uintptr_t)gs + 0x60, ghwnd);
    uintptr_t localPlayer = 0;
    HostReadT<uintptr_t>((uintptr_t)gs + 0xB8, localPlayer);

    // If G+0x60 is the BlueStacks Qt top-level window, use the child game render
    // window instead. The old panel projected/clipped against this child's rect
    // (title bar / window border excluded), not the outer BlueStacks window.
    HWND gameHwnd = (HWND)(uintptr_t)ghwnd;
    if (gameHwnd && !GetParent(gameHwnd))
    {
        HWND child = FindWindowExA(gameHwnd, nullptr, "BlueStacksApp", nullptr);
        if (!child) child = FindWindowExA(gameHwnd, nullptr, nullptr, "HD-Player");
        if (child) gameHwnd = child;
    }
    RECT wr{};
    if (!gameHwnd || !GetWindowRect(gameHwnd, &wr)) return;

    const int rectW = wr.right - wr.left;
    const int rectH = wr.bottom - wr.top;
    // The old panel used the child window rect's width/height for W2S and clipping.
    const int emulatorWidth  = (rectW > 0) ? rectW : gameW;
    const int emulatorHeight = (rectH > 0) ? rectH : gameH;
    if (emulatorWidth <= 0 || emulatorHeight <= 0) return;
    const int x = wr.left;
    const int y = wr.top;
    const int clientX = x;
    const int clientY = y;

    // getT() 0x5B91 -> *(void**)(base+0x17DFCB8) once cctor state (above) is 1;
    // +8 -> dictionary; +8 -> tables; +8 -> bucket array.
    uintptr_t t1 = 0;
    if (!HostReadT<uintptr_t>((uintptr_t)base + 0x17DFCB8, t1) || !t1) return;
    uintptr_t dict = 0, tbl = 0, arr = 0;
    if (!HostReadT<uintptr_t>(t1 + 0x08, dict) || !dict) return;
    if (!HostReadT<uintptr_t>(dict + 0x08, tbl) || !tbl) return;
    if (!HostReadT<uintptr_t>(tbl + 0x08, arr) || !arr) return;

    int bucketCount = 0;
    if (!HostReadT<int>(arr + 0x08, bucketCount) || bucketCount <= 0 || bucketCount > 0x100000) return;

    float espMax = maxDistance;
    if (espMax > 100.0f) espMax = 100.0f;
    if (espMax < 0.0f) espMax = 0.0f;

    int visited = 0;
    for (int bi = 0; bi < bucketCount && visited < 100000; ++bi)
    {
        uintptr_t node = 0;
        if (!HostReadT<uintptr_t>(arr + 0x10 + (size_t)bi * 8, node)) continue;
        for (int guard = 0; node && guard < 4096 && visited < 100000; ++guard)
        {
            ++visited;
            uintptr_t ent = 0;
            HostReadT<uintptr_t>(node + 0x08, ent);
            if (ent && ent != localPlayer)
            {
                int id = 0;
                uint8_t alive = 0, dead = 0, team = 0;
                int16_t hp = 0;
                if (HostReadT<int>(ent + 0x28, id) && id != 0 &&
                    HostReadT<uint8_t>(ent + 0x2F, dead) && dead == 0 &&
                    HostReadT<uint8_t>(ent + 0x2E, alive) && alive != 0 &&
                    HostReadT<uint8_t>(ent + 0x30, team))
                {
                    // Old block never draws teammates (all sections are gated by !IsTeam).
                    if (team != 0) { /* skip teammate */ }
                    else
                    {
                        Vec3 head{}, root{};
                        if (ReadVec3(ent, 0x38, head) && ReadVec3(ent, 0x74, root))
                        {
                            float dx = head.X - localPos.X;
                            float dy = head.Y - localPos.Y;
                            float dz = head.Z - localPos.Z;
                            float DistanceA = sqrtf(dx * dx + dy * dy + dz * dz);
                            if (std::isfinite(DistanceA) && DistanceA > 1.5f && DistanceA <= espMax &&
                                std::isfinite(head.X) && std::isfinite(head.Y) && std::isfinite(head.Z) &&
                                std::isfinite(root.X) && std::isfinite(root.Y) && std::isfinite(root.Z))
                            {
                                Proj2 pHead = ProjectPoint(matrix, head, emulatorWidth, emulatorHeight);
                                Proj2 pRoot = ProjectPoint(matrix, root, emulatorWidth, emulatorHeight);
                                if (pHead.ok && pRoot.ok &&
                                    pHead.x > 0.0f && pHead.y > 0.0f &&
                                    pHead.x <= (float)emulatorWidth && pHead.y <= (float)emulatorHeight)
                                {
                                    float CornerHeight = std::fabs((y + pHead.y) - (y + pRoot.y));
                                    float CornerWidth  = CornerHeight * 0.65f;
                                    if (CornerHeight > 1.0f && std::isfinite(CornerHeight))
                                    {
                                        // Bone map for the new NativeAOT entity (18 contiguous Vec3 slots from +0x38).
                                        // The client's own skeleton graph uses the same slots:
                                        //   head +0x38, spine/neck +0x44 (zeroed -> use +0x68 chest),
                                        //   pelvis +0x80, legs +0x80->+0x98->+0xB0 and +0x80->+0x8C->+0xA4,
                                        //   arms +0x44->+0xC8/+0xD4->+0x104/+0xF8->+0xEC/+0xE0->+0x50/+0x5C.
                                        // Zero slots are replaced by their nearest valid joint so the
                                        // old-panel skeleton never fans out to world origin.
                                        Vec3 spineW = ReadBoneOr(ent, 0x68, root);
                                        Vec3 neckW  = ReadBoneOr(ent, 0x44, spineW);
                                        Vec3 hipW   = ReadBoneOr(ent, 0x80, root);
                                        Vec3 rFootW = ReadBoneOr(ent, 0xB0, ReadBoneOr(ent, 0x98, hipW));
                                        Vec3 lFootW = ReadBoneOr(ent, 0xA4, ReadBoneOr(ent, 0x8C, hipW));
                                        Vec3 rShoulderW = ReadBoneOr(ent, 0xC8, neckW);
                                        Vec3 rElbowW    = ReadBoneOr(ent, 0x104, rShoulderW);
                                        Vec3 rWristW    = ReadBoneOr(ent, 0xEC, ReadBoneOr(ent, 0x50, rElbowW));
                                        Vec3 lShoulderW = ReadBoneOr(ent, 0xD4, neckW);
                                        Vec3 lElbowW    = ReadBoneOr(ent, 0xF8, lShoulderW);
                                        Vec3 lWristW    = ReadBoneOr(ent, 0xE0, ReadBoneOr(ent, 0x5C, lElbowW));
                                        (void)spineW;

                                        ImVec2 headScreenPos   = ToImVec2(pHead);
                                        ImVec2 NeckScreenPos   = ToImVec2(ProjectPoint(matrix, neckW, emulatorWidth, emulatorHeight));
                                        ImVec2 HipScreenPos    = ToImVec2(ProjectPoint(matrix, hipW, emulatorWidth, emulatorHeight));
                                        ImVec2 RightFootScreenPos = ToImVec2(ProjectPoint(matrix, rFootW, emulatorWidth, emulatorHeight));
                                        ImVec2 LeftFootScreenPos  = ToImVec2(ProjectPoint(matrix, lFootW, emulatorWidth, emulatorHeight));
                                        ImVec2 RightShoulderScreenPos = ToImVec2(ProjectPoint(matrix, rShoulderW, emulatorWidth, emulatorHeight));
                                        ImVec2 RightElbowScreenPos    = ToImVec2(ProjectPoint(matrix, rElbowW, emulatorWidth, emulatorHeight));
                                        ImVec2 RightWristScreenPos    = ToImVec2(ProjectPoint(matrix, rWristW, emulatorWidth, emulatorHeight));
                                        ImVec2 LeftShoulderScreenPos  = ToImVec2(ProjectPoint(matrix, lShoulderW, emulatorWidth, emulatorHeight));
                                        ImVec2 LeftElbowScreenPos     = ToImVec2(ProjectPoint(matrix, lElbowW, emulatorWidth, emulatorHeight));
                                        ImVec2 LeftWristScreenPos     = ToImVec2(ProjectPoint(matrix, lWristW, emulatorWidth, emulatorHeight));
                                        ImVec2 bottomScreenPosLine    = headScreenPos;

                                        Vector2 PlayerPosHead((float)(x + headScreenPos.x), (float)(y + headScreenPos.y));
                                        Vector2 PlayerPosBott((float)(x + pRoot.x), (float)(y + pRoot.y));

                                        bool IsTeam = false;
                                        bool isVisible = true;
                                        bool isKnocked = false;
                                        bool hpOk = HostReadT<int16_t>(ent + 0x2C, hp);
                                        int EspHealthInt = (int)hp;
                                        uintptr_t entity = ent;

                    auto vList = ImGui::GetBackgroundDrawList();
                    vList->PushClipRect(ImVec2((float)clientX, (float)clientY), ImVec2((float)clientX + emulatorWidth, (float)clientY + emulatorHeight), true);

                    // This 'screenCenter' is local to the for-loop, for ESP drawing. Uses g_windowWidth/Height (overlay window).
                    ImVec2 esp_screen_center(g_windowWidth / 2.0f, g_windowHeight / 2.0f); // Renamed
                    // POINT esp_middle_pos; // Not used in the provided snippet for this 'screenCenter'

                    // Globals: ESPBoxV1, RgbMode, rgbSpeed, boxColornormalv1, etc.
                    // Custom functions: getCurrentTime, AddShadowRect, AddShadowLineH/V, ImBezierCubicCalc, ReadStringZ2, FindFontForChar
                    // M_PI and std::clamp require <cmath> and <algorithm>
                    // Global color vars: healthcolor, boxColor (if used by ESPBoxV1/V2), lineColorEnemy, bonesColor, boxColorFilled, distanciaColor, nameColor
                    // Global font vars like font::second_font

                    if (ESPBoxV1 && !IsTeam) {
                        // ... (Full ESPBoxV1 drawing logic from your new block) ...
                        // Ensure 'boxColor' variable is defined if used, or replace with boxColornormalv1 directly
                        float XBox = PlayerPosHead.X - (CornerWidth / 2);
                        float YBox = PlayerPosHead.Y - 10.0f;
                        // ... (rest of ESPBoxV1)
                        ImU32 boxColorToUse_v1;
                        if (RgbMode) { /* ... RGB logic ... */ boxColorToUse_v1 = IM_COL32_WHITE; /*placeholder*/ }
                        else { boxColorToUse_v1 = isKnocked ? IM_COL32(255, 0, 0, 255) : ImGui::GetColorU32(boxColornormalv1); }
                        vList->AddRect(ImVec2(XBox, YBox), ImVec2(XBox + CornerWidth, YBox + CornerHeight + 20.0f), boxColorToUse_v1, 0.0f, ImDrawFlags_None, 1.5f);

                    }
                    if (ESPBoxV2 && !IsTeam) {
                        float XBox = PlayerPosHead.X - (CornerWidth / 2);
                        float YBox = PlayerPosHead.Y - 10.0f;
                        float WBox = CornerWidth;
                        float HBox = CornerHeight + 20.0f;

                        float lineLengthH = WBox * 0.30f;
                        float lineLengthV = HBox * 0.35f;
                        float thickness = 2.0f;

                        float shadowPad = 2.0f;
                        float shadowThickness = 10.0f;
                        ImVec2 shadowOffset = ImVec2(1.5f, 1.5f);

                        ImU32 boxColorx = ImGui::ColorConvertFloat4ToU32(boxColornormalv2);

                        if (RgbMode) {
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;
                            float red = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time));
                            float green = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time + 2.0 * M_PI / 3.0));
                            float blue = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time + 4.0 * M_PI / 3.0));
                            boxColorx = ImGui::ColorConvertFloat4ToU32(ImVec4(red, green, blue, 1.0f));
                            boxColor = ImVec4(red, green, blue, 1.0f);
                        }
                        else {
                            boxColorx = isKnocked ? ImGui::GetColorU32(IM_COL32(255, 0, 0, 255)) : ImGui::GetColorU32(boxColornormalv2);
                        }

                        auto AddShadowLineH = [&](float x, float y, float len) {
                            float shadowYMin = y - (shadowPad + thickness) / 2.0f;
                            float shadowYMax = y + (shadowPad + thickness) / 2.0f;
                            vList->AddShadowRect(
                                ImVec2(x - shadowPad / 2.0f, shadowYMin),
                                ImVec2(x + len + shadowPad / 2.0f, shadowYMax),
                                boxColorx, shadowThickness, shadowOffset, 0, 5.0f);
                            vList->AddLine(ImVec2(x, y), ImVec2(x + len, y), boxColorx, thickness);
                            };

                        auto AddShadowLineV = [&](float x, float y, float len) {
                            float shadowXMin = x - (shadowPad + thickness) / 2.0f;
                            float shadowXMax = x + (shadowPad + thickness) / 2.0f;
                            vList->AddShadowRect(
                                ImVec2(shadowXMin, y - shadowPad / 2.0f),
                                ImVec2(shadowXMax, y + len + shadowPad / 2.0f),
                                boxColorx, shadowThickness, shadowOffset, 0, 5.0f);
                            vList->AddLine(ImVec2(x, y), ImVec2(x, y + len), boxColorx, thickness);
                            };

                        AddShadowLineH(XBox, YBox, lineLengthH);
                        AddShadowLineV(XBox, YBox, lineLengthV);

                        AddShadowLineH(XBox + WBox - lineLengthH, YBox, lineLengthH);
                        AddShadowLineV(XBox + WBox, YBox, lineLengthV);

                        AddShadowLineV(XBox, YBox + HBox - lineLengthV, lineLengthV);
                        AddShadowLineH(XBox, YBox + HBox, lineLengthH);

                        AddShadowLineV(XBox + WBox, YBox + HBox - lineLengthV, lineLengthV);
                        AddShadowLineH(XBox + WBox - lineLengthH, YBox + HBox, lineLengthH);
                    }
                    if (ESPLine && !IsTeam) {
                        ImVec2 startPoint;
                        switch (lineType) {
                        case 0: startPoint = ImVec2(clientX + (emulatorWidth / 2), clientY + 33); break;
                        case 1: startPoint = ImVec2(clientX + (emulatorWidth / 2), clientY + (emulatorHeight / 2)); break;
                        case 2: startPoint = ImVec2(clientX + (emulatorWidth / 2), clientY + (emulatorHeight - 20)); break;
                        default: startPoint = ImVec2(clientX + (emulatorWidth / 2), clientY + 33); break;
                        }

                        ImVec2 endPoint = ImVec2(x + bottomScreenPosLine.x, y + bottomScreenPosLine.y);

                        ImU32 lineColor;
                        if (RgbMode) {
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;
                            float red = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * time));
                            float green = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * time + 2.0 * M_PI / 3.0));
                            float blue = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * time + 4.0 * M_PI / 3.0));
                            lineColor = ImGui::ColorConvertFloat4ToU32(ImVec4(red, green, blue, 1.0f));
                        }
                        else {
                            lineColor = isKnocked ? ImGui::GetColorU32(IM_COL32(255, 0, 0, 255)) : ImGui::GetColorU32(lineColorEnemy);
                        }


                        if (lineType1 == 0) {
                            ImVec2 enemyPos = ImVec2(x + headScreenPos.x, y + headScreenPos.y);
                            for (float thickness = EsplineWidth + 2.0f; thickness > EsplineWidth; thickness -= 1.5f) {
                                vList->AddLine(startPoint, enemyPos,
                                    ImColor(ImGui::ColorConvertU32ToFloat4(lineColor).x,
                                        ImGui::ColorConvertU32ToFloat4(lineColor).y,
                                        ImGui::ColorConvertU32ToFloat4(lineColor).z, 0.0f),
                                    thickness);
                            }
                            vList->AddLine(startPoint, enemyPos, lineColor, EsplineWidth);
                        }

                        else if (lineType1 == 1) {

                            ImVec2 control1 = ImVec2(startPoint.x, (startPoint.y + endPoint.y) / 2 - 50);
                            ImVec2 control2 = ImVec2(endPoint.x, (startPoint.y + endPoint.y) / 2 + 50);
                            const int segments = 50;
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;

                            for (int i = 0; i < segments; i++) {
                                float t1 = float(i) / segments;
                                float t2 = float(i + 1) / segments;
                                ImVec2 p1 = ImBezierCubicCalc(startPoint, control1, control2, endPoint, t1);
                                ImVec2 p2 = ImBezierCubicCalc(startPoint, control1, control2, endPoint, t2);

                                float red = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * (time + t1)));
                                float green = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * (time + t1) + 2.0 * M_PI / 3.0));
                                float blue = 0.5f * (1.0f + sin(2.0 * M_PI * frequency * (time + t1) + 4.0 * M_PI / 3.0));

                                ImU32 color = ImGui::ColorConvertFloat4ToU32(ImVec4(red, green, blue, 1.0f));
                                vList->AddLine(p1, p2, color, EsplineWidth);
                            }
                        }

                        else if (lineType1 == 2) {
                            ImVec2 enemyPos = ImVec2(x + headScreenPos.x, y + headScreenPos.y);

                            const int segments = 15;
                            float amplitude = 15.0f;

                            for (int j = 0; j < segments; j++) {
                                float t1 = float(j) / segments;
                                float t2 = float(j + 1) / segments;

                                ImVec2 p1(startPoint.x + t1 * (enemyPos.x - startPoint.x),
                                    startPoint.y + t1 * (enemyPos.y - startPoint.y) + ((j % 2 == 0) ? amplitude : -amplitude));
                                ImVec2 p2(startPoint.x + t2 * (enemyPos.x - startPoint.x),
                                    startPoint.y + t2 * (enemyPos.y - startPoint.y) + ((j % 2 == 0) ? -amplitude : amplitude));

                                ImU32 lineColor = RgbMode ?
                                    ImGui::ColorConvertFloat4ToU32(ImVec4(
                                        0.5f * (1.0f + std::sin(2.0 * 3.14159265 * 0.5f * getCurrentTime())),
                                        0.5f * (1.0f + std::sin(2.0 * 3.14159265 * 0.5f * getCurrentTime() + 2.0 * 3.14159265 / 3.0)),
                                        0.5f * (1.0f + std::sin(2.0 * 3.14159265 * 0.5f * getCurrentTime() + 4.0 * 3.14159265 / 3.0)),
                                        1.0f)) :
                                    (isKnocked ? IM_COL32(255, 0, 0, 255) : ImGui::GetColorU32(lineColorEnemy));

                                for (float thickness = EsplineWidth + 2.0f; thickness > EsplineWidth; thickness -= 1.5f) {
                                    vList->AddLine(p1, p2,
                                        ImColor(ImGui::ColorConvertU32ToFloat4(lineColor).x,
                                            ImGui::ColorConvertU32ToFloat4(lineColor).y,
                                            ImGui::ColorConvertU32ToFloat4(lineColor).z, 0.0f),
                                        thickness);
                                }

                                vList->AddLine(p1, p2, lineColor, EsplineWidth);
                            }
                        }
                    }
                    if (ESPBones && !IsTeam) {
                        ImU32 boneColor;

                        if (isKnocked) {
                            boneColor = IM_COL32(255, 0, 0, 255);
                        }
                        else if (RgbMode) {
                            auto getRGBColor = [&](float offset) -> ImU32 {
                                double time = getCurrentTime();
                                float frequency = rgbSpeed;
                                float red = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * (time + offset)));
                                float green = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * (time + offset) + 2.0 * M_PI / 3.0));
                                float blue = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * (time + offset) + 4.0 * M_PI / 3.0));
                                return IM_COL32(red * 255, green * 255, blue * 255, 255);
                                };

                            if (headScreenPos.x > 0 && NeckScreenPos.x > 0 && HipScreenPos.x > 0 && DistanceA > 1.0f) {
                                float baseCircleSize = 2.f;
                                float distanceFactor = std::clamp(100.0f / DistanceA, 0.5f, 1.5f);
                                float circleSize = baseCircleSize * distanceFactor;

                                const float boneThickness = 2.5f;
                                vList->AddCircle(ImVec2(x + headScreenPos.x, y + headScreenPos.y), circleSize, getRGBColor(0.1f), 0, boneThickness);
                                vList->AddLine(ImVec2(x + headScreenPos.x, y + headScreenPos.y), ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), getRGBColor(0.2f), boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), getRGBColor(0.3f), boneThickness);
                                vList->AddLine(ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), ImVec2(x + RightFootScreenPos.x, y + RightFootScreenPos.y), getRGBColor(0.4f), boneThickness);
                                vList->AddLine(ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), ImVec2(x + LeftFootScreenPos.x, y + LeftFootScreenPos.y), getRGBColor(0.5f), boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + RightShoulderScreenPos.x, y + RightShoulderScreenPos.y), getRGBColor(0.6f), boneThickness);
                                vList->AddLine(ImVec2(x + RightShoulderScreenPos.x, y + RightShoulderScreenPos.y), ImVec2(x + RightElbowScreenPos.x, y + RightElbowScreenPos.y), getRGBColor(0.7f), boneThickness);
                                vList->AddLine(ImVec2(x + RightElbowScreenPos.x, y + RightElbowScreenPos.y), ImVec2(x + RightWristScreenPos.x, y + RightWristScreenPos.y), getRGBColor(0.8f), boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + LeftShoulderScreenPos.x, y + LeftShoulderScreenPos.y), getRGBColor(0.9f), boneThickness);
                                vList->AddLine(ImVec2(x + LeftShoulderScreenPos.x, y + LeftShoulderScreenPos.y), ImVec2(x + LeftElbowScreenPos.x, y + LeftElbowScreenPos.y), getRGBColor(1.0f), boneThickness);
                                vList->AddLine(ImVec2(x + LeftElbowScreenPos.x, y + LeftElbowScreenPos.y), ImVec2(x + LeftWristScreenPos.x, y + LeftWristScreenPos.y), getRGBColor(1.1f), boneThickness);
                            }
                        }
                        else {
                            boneColor = ImGui::GetColorU32(bonesColor);
                            if (headScreenPos.x > 0 && NeckScreenPos.x > 0 && HipScreenPos.x > 0 && DistanceA > 1.0f) {
                                float baseCircleSize = 2.f;
                                float distanceFactor = std::clamp(100.0f / DistanceA, 0.5f, 1.5f);
                                float circleSize = baseCircleSize * distanceFactor;

                                const float boneThickness = 2.5f;
                                vList->AddCircle(ImVec2(x + headScreenPos.x, y + headScreenPos.y), circleSize, boneColor, 0, boneThickness);
                                vList->AddLine(ImVec2(x + headScreenPos.x, y + headScreenPos.y), ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), ImVec2(x + RightFootScreenPos.x, y + RightFootScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + HipScreenPos.x, y + HipScreenPos.y), ImVec2(x + LeftFootScreenPos.x, y + LeftFootScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + RightShoulderScreenPos.x, y + RightShoulderScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + RightShoulderScreenPos.x, y + RightShoulderScreenPos.y), ImVec2(x + RightElbowScreenPos.x, y + RightElbowScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + RightElbowScreenPos.x, y + RightElbowScreenPos.y), ImVec2(x + RightWristScreenPos.x, y + RightWristScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + NeckScreenPos.x, y + NeckScreenPos.y), ImVec2(x + LeftShoulderScreenPos.x, y + LeftShoulderScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + LeftShoulderScreenPos.x, y + LeftShoulderScreenPos.y), ImVec2(x + LeftElbowScreenPos.x, y + LeftElbowScreenPos.y), boneColor, boneThickness);
                                vList->AddLine(ImVec2(x + LeftElbowScreenPos.x, y + LeftElbowScreenPos.y), ImVec2(x + LeftWristScreenPos.x, y + LeftWristScreenPos.y), boneColor, boneThickness);
                            }
                        }
                    }
                    if (ESPBoxFILLED && !IsTeam) {
                        float XBox = PlayerPosHead.X - (CornerWidth / 2);
                        float YBox = PlayerPosHead.Y - 10.0f;
                        float WBox = CornerWidth;
                        float HBox = CornerHeight + 20.0f;
                        float rounding = 0.0f;

                        if (RgbMode) {
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;
                            auto getRGBColor = [&](float offset, int alpha) -> ImU32 {
                                float red = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset)));
                                float green = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset) + 2.0 * 3.14159265 / 3.0));
                                float blue = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset) + 4.0 * 3.14159265 / 3.0));
                                return IM_COL32(red * 255, green * 255, blue * 255, alpha);
                                };

                            vList->AddRectFilled(ImVec2(XBox, YBox), ImVec2(XBox + WBox, YBox + HBox), getRGBColor(0.2f, 80), rounding, ImDrawFlags_RoundCornersNone);
                        }
                        else {
                            ImVec4 currentColor = isVisible ? boxColorFilled : boxColorFilled;
                            ImU32 boxFillColor = IM_COL32(currentColor.x * 255, currentColor.y * 255, currentColor.z * 255, 50);
                            vList->AddRectFilled(ImVec2(XBox, YBox), ImVec2(XBox + WBox, YBox + HBox), boxFillColor, rounding, ImDrawFlags_RoundCornersNone);
                        }
                    }
                    if (ESPInfo && !IsTeam) {
                        std::string strEspNameScan = "[BOT]";

                        uintptr_t nameAddr = 0;
                        if (ReadZ(entity + Player_Name, nameAddr) && nameAddr) {
                            int nameLen = 0;
                            if (ReadZ(nameAddr + StrLenOff(), nameLen) && nameLen > 0 && nameLen < 256) {
                                std::string nm = ReadStringZ2(nameAddr + StrCharsOff(), nameLen);
                                if (!nm.empty()) strEspNameScan = nm; // keep [BOT] when the read fails
                            }
                        }

                        ImVec2 nameTextSize(0.0f, 0.0f);
                        float nameFontHeight = 0.0f;

                        for (size_t i = 0; i < strEspNameScan.size(); ) {
                            unsigned int c = 0;
                            int char_len = ImTextCharFromUtf8(&c, strEspNameScan.c_str() + i, strEspNameScan.c_str() + strEspNameScan.size());
                            if (char_len == 0) break;

                            ImFont* font = FindFontForChar(c);

                            char utf8_char[5] = {};
                            memcpy(utf8_char, strEspNameScan.c_str() + i, char_len);
                            ImVec2 charSize = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, utf8_char);

                            nameTextSize.x += charSize.x;
                            nameFontHeight = ImMax(nameFontHeight, charSize.y);

                            i += char_len;
                        }
                        nameTextSize.y = nameFontHeight;

                        std::string distStr = std::to_string(static_cast<int>(DistanceA)) + "m";
                        ImVec2 distTextSize(0.0f, 0.0f);
                        float distFontHeight = 0.0f;

                        for (size_t i = 0; i < distStr.size(); ) {
                            unsigned int c = 0;
                            int char_len = ImTextCharFromUtf8(&c, distStr.c_str() + i, distStr.c_str() + distStr.size());
                            if (char_len == 0) break;

                            ImFont* font = FindFontForChar(c);

                            char utf8_char[5] = {};
                            memcpy(utf8_char, distStr.c_str() + i, char_len);
                            ImVec2 charSize = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, utf8_char);

                            distTextSize.x += charSize.x;
                            distFontHeight = ImMax(distFontHeight, charSize.y);

                            i += char_len;
                        }
                        distTextSize.y = distFontHeight;

                        float circleDiameter = 10.0f * 2;
                        float paddingLeft = 10.0f;
                        float paddingRight = 25.0f;
                        float distanceRightMargin = 5.0f;
                        float barHeight = 3.0f;
                        float bgHeight = 18.0f;

                        float barWidth = circleDiameter + paddingLeft + nameTextSize.x + paddingRight + distTextSize.x + distanceRightMargin;

                        float barX = PlayerPosHead.X - (barWidth / 2.0f);
                        float barY = PlayerPosHead.Y - bgHeight - 4.0f;

                        float healthPercentage = 1.0f; // ref: unreadable/out-of-range -> 1.0
                        if (hpOk && EspHealthInt >= 0 && EspHealthInt < 1000)
                            healthPercentage = (EspHealthInt < 231) ? (EspHealthInt / 200.0f) : (EspHealthInt / 500.0f);
                        float filledWidth = barWidth * healthPercentage;

                        ImVec4 colorSalud = ImLerp(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), ImVec4(healthcolor), healthPercentage);
                        ImU32 colorSaludU32 = ImGui::ColorConvertFloat4ToU32(colorSalud);

                        vList->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + barWidth, barY + bgHeight), IM_COL32(0, 0, 0, 192), 2.0f);

                        vList->AddShadowRect(ImVec2(barX, barY), ImVec2(barX + filledWidth, barY + barHeight), colorSaludU32, 20.f, ImVec2(0, 0), 0, 5.f);
                        vList->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + filledWidth, barY + barHeight), colorSaludU32, 2.0f);

                        ImVec2 circleCenter = ImVec2(barX + 9, barY + bgHeight / 2.0f + 1.5f);
                        vList->AddCircleFilled(circleCenter, (bgHeight - barHeight) / 2.0f - 2.0f, colorSaludU32);
                        vList->AddShadowCircle(circleCenter, (bgHeight - barHeight) / 2.0f - 2.0f, colorSaludU32, 30.f, ImVec2(0, 0), 0, 20);

                        float textX = barX + circleDiameter + paddingLeft;
                        float textY = barY + (bgHeight - nameTextSize.y) / 2.0f + 3.0f;
                        ImVec2 cursor(textX, textY - 2.0f);

                        for (size_t i = 0; i < strEspNameScan.size(); ) {
                            unsigned int c = 0;
                            int char_len = ImTextCharFromUtf8(&c, strEspNameScan.c_str() + i, strEspNameScan.c_str() + strEspNameScan.size());
                            if (char_len == 0) break;

                            ImFont* font = FindFontForChar(c);
                            ImGui::PushFont(font);

                            char utf8_char[5] = {};
                            memcpy(utf8_char, strEspNameScan.c_str() + i, char_len);

                            ImVec2 charSize = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, utf8_char);
                            vList->AddText(cursor, ImGui::GetColorU32(nameColor), utf8_char);
                            cursor.x += charSize.x;

                            ImGui::PopFont();
                            i += char_len;
                        }

                        ImVec2 distancePosition(barX + barWidth - distTextSize.x - distanceRightMargin, barY + 3.0f);

                        if (RgbMode) {
                            double time = getCurrentTime();
                            float frequency = rgbSpeed;
                            auto getRGBColor = [&](float offset, int alpha) -> ImU32 {
                                float red = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset)));
                                float green = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset) + 2.0 * 3.14159265 / 3.0));
                                float blue = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset) + 4.0 * 3.14159265 / 3.0));
                                return IM_COL32(static_cast<int>(red * 255), static_cast<int>(green * 255), static_cast<int>(blue * 255), alpha);
                                };

                            ImGui::PushFont(font::second_font);
                            vList->AddText(distancePosition, getRGBColor(0.3f, 255), distStr.c_str());
                            ImGui::PopFont();
                        }
                        else {
                            ImGui::PushFont(font::second_font);
                            vList->AddText(distancePosition, ImGui::GetColorU32(distanciaColor), distStr.c_str());
                            ImGui::PopFont();
                        }

                        // v171r: the "HP 100" number under the bar was removed on request;
                        // only the KNOCKED tag stays.
                        if (isKnocked) {
                            ImGui::PushFont(font::second_font);
                            const char* st = "KNOCKED";
                            ImVec2 stSz = ImGui::CalcTextSize(st);
                            vList->AddText(ImVec2(PlayerPosHead.X - stSz.x * 0.5f, barY - stSz.y - 1.0f), IM_COL32(255, 70, 70, 255), st);
                            ImGui::PopFont();
                        }
                    }

                    vList->PopClipRect();

                                    }
                                }
                            }
                        }
                    }
                }
            }
            uintptr_t next = 0;
            HostReadT<uintptr_t>(node + 0x10, next);
            node = next;
        }
    }
}
