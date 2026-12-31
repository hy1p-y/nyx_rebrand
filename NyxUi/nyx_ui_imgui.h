#pragma once
// ============================================================================
// Nyx Panel — Crimson Obsidian Fluent UI for Native Dear ImGui (C++17)
// Target Dear ImGui version : 1.89.9+ (compatible with 1.90 / 1.91; imgui.h only)
// Byte order for ImU32      : IM_COL32(R, G, B, A) => 0xAABBGGRR (little-endian)
// Logical base geometry     : 800 x 600 px, uniformly scaled by NyxUiState::uiScale
//
// Notes:
// - Pure UI presentation layer (no injection, no hooks, no game memory access).
// - All field names match Nyx Panel's existing config keys 1:1 (see NOTES.txt).
// - Font pointers are optional; if null, ImGui::GetFont() is used cleanly.
// ============================================================================

#include "imgui.h"
#include <cstdint>

namespace nyx::colors {
    // ImGui native byte order: 0xAABBGGRR = IM_COL32(R, G, B, A)
    constexpr ImU32 Accent          = IM_COL32(0xEF, 0x23, 0x3C, 0xFF); // #EF233C (Nyx Crimson)
    constexpr ImU32 AccentLight     = IM_COL32(0xFF, 0x5C, 0x72, 0xFF); // #FF5C72
    constexpr ImU32 AccentDark      = IM_COL32(0xB0, 0x12, 0x2A, 0xFF); // #B0122A
    constexpr ImU32 AccentHot       = IM_COL32(0xFF, 0x8F, 0xA3, 0xFF); // #FF8FA3

    constexpr ImU32 WindowMica      = IM_COL32(0x10, 0x09, 0x0C, 0xEB); // rgba(16,9,12,0.92) crisp dark obsidian
    constexpr ImU32 WindowAcrylic   = IM_COL32(0x0E, 0x07, 0x0A, 0xC8); // rgba(14,7,10,0.78)
    constexpr ImU32 WindowSolid     = IM_COL32(0x0E, 0x07, 0x09, 0xFF); // #0E0709

    constexpr ImU32 ChromeTint      = IM_COL32(0x0E, 0x06, 0x09, 0x40); // rgba(14,6,9,0.25)
    constexpr ImU32 CardBg          = IM_COL32(0xFF, 0xD7, 0xDE, 0x0B); // rgba(255,215,222,0.042)
    constexpr ImU32 CardBgHover     = IM_COL32(0xFF, 0xC8, 0xD2, 0x12); // rgba(255,200,210,0.072)
    constexpr ImU32 CardStroke      = IM_COL32(0xFF, 0x78, 0x8C, 0x1A); // rgba(255,120,140,0.10)
    constexpr ImU32 Divider         = IM_COL32(0xFF, 0xA0, 0xAF, 0x12); // rgba(255,160,175,0.07)
    constexpr ImU32 SpecularTop     = IM_COL32(0xFF, 0x6E, 0x82, 0x47); // rgba(255,110,130,0.28)
    constexpr ImU32 InputBg         = IM_COL32(0xFF, 0xD2, 0xDA, 0x0D); // rgba(255,210,218,0.052)
    constexpr ImU32 InputBgFocus    = IM_COL32(0x10, 0x08, 0x0B, 0xEB); // rgba(16,8,11,0.92)
    constexpr ImU32 PopupBg         = IM_COL32(0x14, 0x0A, 0x0E, 0xF5); // rgba(20,10,14,0.96)
    constexpr ImU32 EditorBackdrop  = IM_COL32(0x08, 0x03, 0x05, 0xF0); // rgba(8,3,5,0.94)
    constexpr ImU32 EditorSheetBg   = IM_COL32(0x12, 0x09, 0x0D, 0xFF); // #12090D

    constexpr ImU32 TextPrimary     = IM_COL32(0xFF, 0xF8, 0xF9, 0xF5); // rgba(255,248,249,0.96)
    constexpr ImU32 TextSecondary   = IM_COL32(0xF5, 0xDC, 0xE1, 0xAD); // rgba(245,220,225,0.68)
    constexpr ImU32 TextTertiary    = IM_COL32(0xEB, 0xC3, 0xCA, 0x75); // rgba(235,195,202,0.46)

    constexpr ImU32 Success         = IM_COL32(0x34, 0xD3, 0x99, 0xFF); // #34D399
    constexpr ImU32 Warning         = IM_COL32(0xFB, 0xBF, 0x24, 0xFF); // #FBBF24
    constexpr ImU32 Danger          = IM_COL32(0xF8, 0x71, 0x71, 0xFF); // #F87171
}

enum class NyxScreenMode : int {
    Main   = 0,
    Login  = 1,
    Hooked = 2,
};

enum class NyxTab : int {
    Aim    = 0,
    Esp    = 1,
    Colors = 2,
    Extras = 3,
    Misc   = 4,
};

enum class NyxBackdropMode : int {
    Mica    = 0,
    Acrylic = 1,
    Solid   = 2,
};

enum class NyxExtrasFilter : int {
    All      = 0,
    Movement = 1,
    Teleport = 2,
    Camera   = 3,
    Hooks    = 4,
};

enum class NyxToastTone : int {
    Info    = 0,
    Success = 1,
    Warning = 2,
    Error   = 3,
};

struct NyxToastItem {
    char title[64]{};
    char message[128]{};
    NyxToastTone tone = NyxToastTone::Info;
    float elapsed     = 0.0f;
    float duration    = 3.6f;
    bool active       = false;
};

struct NyxUiState {
    // ----------------------------------------------------------------
    // Shell / UI Runtime State
    // ----------------------------------------------------------------
    bool open                   = true;
    bool showEspEditor          = false;
    bool showWatermark          = true;
    bool ambientParticles       = true;
    bool rgbMode                = false;
    float rgbSpeed              = 1.5f;
    float uiScale               = 1.0f;        // 0.80f .. 1.15f (obj+0x90)
    int toggleKey               = 0x2D;        // VK_INSERT default
    NyxScreenMode screenMode    = NyxScreenMode::Main;
    NyxTab activeTab            = NyxTab::Aim;
    NyxBackdropMode backdrop    = NyxBackdropMode::Mica;
    NyxExtrasFilter extrasFilter = NyxExtrasFilter::All;

    ImVec2 windowPos            = ImVec2(120.0f, 90.0f);
    bool windowPosInitialized   = false;
    bool requestClose           = false;
    bool requestRefreshEsp      = false;
    bool requestSaveProfile     = false;
    bool requestLoadProfile     = false;
    bool requestDeleteProfile   = false;

    // Optional custom fonts loaded from TTF in host module
    // Recommended:
    //   fontBody    = C:\Windows\Fonts\SegUIVar.ttf (13px) or tahoma.ttf
    //   fontBold    = C:\Windows\Fonts\segoeuib.ttf (13-20px)
    //   fontSmall   = C:\Windows\Fonts\SegUIVar.ttf (11px)
    //   fontDisplay = assets\fonts\Cinzel-Variable.ttf (16-22px, NYX wordmark)
    //   fontMono    = C:\Windows\Fonts\CascadiaCode.ttf (11px, hex/readouts)
    ImFont* fontBody            = nullptr;
    ImFont* fontBold            = nullptr;
    ImFont* fontSmall           = nullptr;
    ImFont* fontDisplay         = nullptr;
    ImFont* fontMono            = nullptr;
    // Old-panel ESP fonts: name = Noto Regular 16, distance = Poppins Regular 18
    ImFont* espFontName         = nullptr;
    ImFont* espFontDist         = nullptr;

    // Optional GPU textures (when non-null, renders EXACT preview visuals!)
    //   texBanner       : assets\textures\nyx-banner.jpg
    //   texLogo         : assets\textures\nyx-logo-256.png
    //   texBackdropBlur : output SRV from shaders\nyx_blur_ps.hlsl (real Mica/Acrylic blur!)
    ImTextureID texBanner       = nullptr;
    ImTextureID texLogo         = nullptr;
    ImTextureID texBackdropBlur = nullptr;

    // Search & cosmetic embedded login buffers
    char searchBuf[96]{};
    char loginUserBuf[64]{};
    char loginPassBuf[64]{};
    char loginLicenseBuf[64]{};
    bool loginRegisterMode      = false;

    // Accent theme color (defaults to Nyx Crimson #EF233C)
    ImVec4 accentColor          = ImVec4(0.937f, 0.137f, 0.235f, 1.0f);

    // ----------------------------------------------------------------
    // 1:1 Config Toggles (matched to ui_map.json / ui_spec.txt)
    // ----------------------------------------------------------------
    // Aim tab
    bool kcsafeSilentAim        = true;
    bool UnlimitedAmmo          = false;
    bool RapidFire              = false;
    bool NoRecoil               = true;
    bool FastReload             = false;
    bool UpPlayer               = false;
    bool forceaim               = false;
    bool IgnoreKnocked          = true;
    bool FOVEnabled             = true;
    bool spinbot                = false;

    // Esp tab — defaults taken from the old panel's saved profile config.profile.cfg
    // (C:\Users\EXO\AppData\Local\PARAXIT\Profiles\config.profile.cfg, ESP keys only).
    bool EspShowDragonLogo      = true;  // EspShowDragonLogo=true
    bool ESPLine                = true;  // ESPLine=true
    bool ESPBox                 = true;  // ESPBox=true
    bool ESPInformation         = true;  // old panel ESPInfo bar on (name + distance + hp pill, as in the old screenshots)
    bool ESPName                = true;  // old config ESPName=false refers to the client's own tag; the overlay pill always draws the name
    bool ESPHealth              = true;  // ESPHealth=true
    bool ESPHealthText          = false; // ESPHealthText=false
    bool ESPSkeleton            = true;  // old panel screenshots: bones drawn
    bool espdistance            = true;  // espdistance=true
    bool EspWeapon              = false; // espweapon=false
    bool ESPRGB                 = false; // ESPRGB=false
    bool AimTrackLine           = false; // AimTrackLine=false
    bool HackerTag              = false; // HackerTag=false
    bool EspTimer               = false; // EspTimer=false
    bool ESPEditor              = false;
    bool EnemyTimerActive       = false;
    float EnemyTimerStart       = 0.0f;
    bool ResetAfterNoEnemy      = true;
    bool StreamMode             = false;
    int  Esprender              = 80;   // Esprender=80  (old: ESP draw range, m) — was bool=true
    int  espran                 = 200;  // espran=200    — was bool=false
    bool ShowTeammates          = false;
    bool IgnoreBots             = false;
    float EspScreenSmooth       = 1.0f; // old EspScreenSmooth=true (bool) -> fully on
    int EspMatchTimerDurationSec = 180;

    // Extras tab — Movement
    bool flyhack                = false;
    bool FLYHACKINTTTT          = false;
    bool FlyHack80xx            = false;
    bool FLYHACKX400            = false;
    bool FlyHack50x             = false;
    bool FlyHack                = false;
    bool ClimbUpEnabled         = false;
    bool ClimbUpV2Enabled       = false;
    bool speedint               = false;
    bool speedext               = false;

    // Extras tab — Camera / World
    bool cameraleftt            = false;
    bool visionhackkk           = false;
    bool wallhack               = false;

    // Extras tab — Teleport
    bool tele                   = false;
    bool ShakeKill              = false;
    bool DownPlayer             = false;
    bool undergroundkill        = false;
    bool Kcspawnkill            = false;
    bool teliport               = false;
    bool teliportwall           = false;
    bool teleportmap            = false;

    // Extras tab — Hooks
    bool brsutfiree             = false;
    bool highjumppp             = false;
    bool EnemyPullEnabled       = false;
    bool SniperScope            = false;

    // Misc tab
    bool AutoLoadConfig         = true;

    // ----------------------------------------------------------------
    // Sliders (1:1 config keys)
    // ----------------------------------------------------------------
    float RapidFireSpeed        = 4.5f;   // 1.0 .. 20.0
    float FOV                   = 120.0f; // 10 .. 360 px
    float AimMaxDistance        = 240.0f; // 10 .. 500 m
    float AimbotSmoothness      = 6.5f;   // 0.0 .. 20.0
    float SpinSpeed             = 35.0f;  // 1 .. 100 %
    float ClimbUpV2Value        = 3.5f;   // 0.5 .. 12.0 m

    // ----------------------------------------------------------------
    // Combos & Anchors (indices match arrays in nyx_ui_imgui.cpp)
    //   aimMode        : 0=Closest To Crosshair, 1=Target360, 2=Closest To Player,
    //                    3=Lowest Health, 4=Silent Aim, 5=Aimbot Rage
    //   ESPLinePosition: 0=Top, 1=Center, 2=Bottom
    //   ESPBoxStyle    : 0=Cornered, 1=Full, 2=Rounded (plus Static/Dynamic mode)
    //   *Anchor        : index into kNyxAnchors (17 entries from spec)
    // ----------------------------------------------------------------
    int aimMode                 = 0;
    int ESPLinePosition         = 0;  // ESPLinePosition=Top
    int ESPBoxStyle             = 1;  // ESPBox=true in the old config = old "ESP Box" (V1 full rect)
    int ESPBoxMode              = 4; // Dynamic (0..4 mapped below)
    int EspNameAnchor           = 5;  // EspNameAnchor=BoxTopCenter  -> "Top of box"
    int EspDistanceAnchor       = 11; // EspDistanceAnchor=BoxMiddleLeft -> "Middle left"
    int EspHealthAnchor         = 15; // EspHealthAnchor=BoxRight -> "Right side"
    int EspWeaponAnchor         = 6;  // EspWeaponAnchor=BoxBottomCenter -> "Bottom of box"

    // ----------------------------------------------------------------
    // Pixel Offsets & Sizes (1:1 config keys)
    // ----------------------------------------------------------------
    float EspWeaponIconOffsetPx     = 0.0f; // EspWeaponIconOffsetPx=0,0
    float EspNameOffsetPx           = 0.0f; // EspNameOffsetPx=0,0
    float EspBoxOffsetPx            = 0.0f; // EspBoxOffsetPx=0,0
    float EspHealthBarOffsetPx      = 0.0f; // EspHealthBarOffsetPx=0,0
    float EspSnapLineStartOffsetPx  = 0.0f; // EspSnapLineStartOffsetPx=0,0
    float EspSnapLineEndOffsetPx    = 0.0f; // EspSnapLineEndOffsetPx=0,0
    float EspDistanceOffsetPx       = 0.0f; // EspDistanceOffsetPx=0,0
    float iconsize                  = 18.0f; // 10 .. 32 px

    // ----------------------------------------------------------------
    // Colours (1:1 config keys; RGBA 0..1)
    // ----------------------------------------------------------------
    // Old panel rack screenshots (analysis\host_esp.png): ESP elements = mint/turquoise (30,210,128),
    // health strip = pure green (0,248,0), skeleton drawn.
    ImVec4 ESPLineColor         = ImVec4(0.118f, 0.824f, 0.502f, 1.0f);
    ImVec4 ESPBoxColor          = ImVec4(0.118f, 0.824f, 0.502f, 1.0f);
    ImVec4 ESPNameColor         = ImVec4(0.118f, 0.824f, 0.502f, 1.0f);
    ImVec4 ESPHealthColor       = ImVec4(0.0f, 1.0f, 0.0f, 1.0f);
    ImVec4 ESPSkeletonColor     = ImVec4(0.118f, 0.824f, 0.502f, 1.0f);
    // AimTrackLineColor=255,255,0,0 / HackerTagColor=255,255,0,0  -> A,R,G,B = opaque red
    ImVec4 AimTrackLineColor    = ImVec4(1.0f, 0.0f, 0.0f, 1.0f);       // config: 255,255,0,0
    ImVec4 HackerTagColor       = ImVec4(1.0f, 0.0f, 0.0f, 1.0f);       // config: 255,255,0,0
    ImVec4 FOVColor             = ImVec4(0.937f, 0.137f, 0.235f, 1.0f); // #EF233C (config says 255,255,255,255; Aim tab, left alone)
    ImVec4 rgb                  = ImVec4(0.937f, 0.137f, 0.235f, 1.0f);
    ImVec4 ICONCOLOR            = ImVec4(1.0f, 1.0f, 1.0f, 1.0f);       // config: ICONCOLOR=1,1,1,1

    // ----------------------------------------------------------------
    // Keybinds (Win32 VK_* codes; 0 = unbound)
    // ----------------------------------------------------------------
    int key_enableAimBot        = 0;
    int key_AimBotRage          = 0;
    int key_kcbrutasilnetaim    = 0;
    int key_AimbotVisible       = 0;
    int key_SilentBrutal        = 0;
    int key_kcsafeSilentAim     = 0;
    int key_forceaim            = 0x06; // VK_XBUTTON2 (MOUSE5)
    int key_UpPlayer            = 0;
    int key_flyhack             = 0;
    int key_tele                = 0;
    int key_teliport            = 'F';
    int key_speedint            = 0x10; // VK_SHIFT

    // ----------------------------------------------------------------
    // Profiles (1:1 config keys)
    // ----------------------------------------------------------------
    char profileName[64]            = "default";
    char SingleConfigSlotName[32]   = "config";
    char ProfileFileExt[16]         = ".profile.cfg";

    // Toast stack (max 4 visible)
    NyxToastItem toasts[4]{};
};

// Public UI API
void NyxUi_InitDefaults(NyxUiState& s);
void NyxUi_Render(NyxUiState& s);
void NyxUi_Notify(NyxUiState& s, const char* title, const char* message, NyxToastTone tone = NyxToastTone::Info);
void NyxUi_DrawWatermark(const NyxUiState& s);
void NyxUi_DrawToasts(NyxUiState& s);
bool NyxUi_HasActiveToasts(const NyxUiState& s);

// 2D Preview / ImDrawList Visual Helpers (uses the exact anchors & colours above)
void NyxEsp_DrawFOVCircle(ImDrawList* dl, ImVec2 center, float radiusPx, ImU32 color, float thickness = 1.3f);
void NyxEsp_DrawSnapLine(ImDrawList* dl, ImVec2 screenSize, ImVec2 targetPos, int positionEnum,
                         float startOffsetPx, float endOffsetPx, ImU32 color, float thickness = 1.5f);
void NyxEsp_DrawBox(ImDrawList* dl, ImVec2 boxMin, ImVec2 boxMax, int styleEnum, ImU32 color, float thickness = 1.8f);
void NyxEsp_DrawSkeleton(ImDrawList* dl, const ImVec2* joints11, ImU32 color, float thickness = 1.8f);
void NyxEsp_DrawHealthBar(ImDrawList* dl, ImVec2 boxMin, ImVec2 boxMax, float hpRatio,
                          int anchorEnum, float offsetPx, ImU32 fillColor, bool drawText,
                          ImFont* font, float fontSize);
void NyxEsp_DrawAnchoredText(ImDrawList* dl, ImVec2 boxMin, ImVec2 boxMax, const char* text,
                             int anchorEnum, float offsetPx, ImU32 color, ImFont* font, float fontSize);
void NyxEsp_DrawWeaponTag(ImDrawList* dl, ImVec2 boxMin, ImVec2 boxMax, const char* weaponLabel,
                          int anchorEnum, float offsetPx, float iconSizePx, ImU32 color,
                          ImFont* font, float fontSize);
