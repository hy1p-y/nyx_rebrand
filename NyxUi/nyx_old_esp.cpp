// ============================================================================
// NyxUi — old Nyx panel ESP brain
//
// Runs the OLD panel's entire ESP driver, VERBATIM, per frame:
//   oldesp/oldesp_frame.inc  (old main.cpp lines 444..1423, sha1
//                             ada133221af3d491f09bdfac8c3bee47fb6f9fe3)
// Backed by the old guest-memory reader compiled into oldesp_mem.cpp
// (BstkVMM attach, ConvertZ page walk, ReadZ/ReadZStrict semantics, camera
// P*V, transforms, strings, class names).
//
// This TU only provides the SHIMS the frame expects from the old main.cpp /
// main.h: the ESP option globals (fed from NyxUiState once per frame), the
// old reader templates mapped onto NyxOldEsp_ReadT/WriteT, the layout helper
// wrappers, the logger alias, the old FOV-circle/aimx config stub (no aim
// worker in this DLL; pxui::NoRecoil stays false = ZERO guest writes), and
// RefreshIl2CppZ.
//
// DUPLICATE-SYMBOL NOTE: oldesp_mem.cpp compiles oldesp/Complementos.h, which
// defines the old colour/rgbSpeed globals with external linkage (boxColor,
// lineColorTeam, lineColorEnemy, nameColor, distanceColor, bonesColor,
// boxColorFilled, healthcolor, lowHealthColor, fovColor, fovColor2, colorTop,
// colorBottom, rgbSpeed). They are declared `extern` here and ASSIGNED, never
// defined again.
// ============================================================================

// Old ADB headers (Process.hpp) are ANSI-only: they strcmp() TCHAR (PROCESSENTRY32::szExeFile)
// against char* names. build.bat defines /DUNICODE /D_UNICODE, which would type TCHAR as WCHAR;
// this TU only uses A APIs, so undefine them before the first <windows.h> include.
#undef UNICODE
#undef _UNICODE

#define WIN32_LEAN_AND_MEAN
#define _USE_MATH_DEFINES
#include <windows.h>
#include <cmath>
#include <cfloat>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <chrono>
#include <string>
#include <vector>
#include <utility>
#include <unordered_map>
#include <thread>
#include <atomic>
#include <algorithm>
#include <type_traits>
#include <iostream>              // oldesp/Unity.hh (Vector4::print) uses std::cout

#include "imgui_settings.h"      // old fork's namespace font (second_font / noto_*) — reused
#include "imgui.h"
#include "imgui_internal.h"      // ImBezierCubicCalc / ImTextCharFromUtf8 / ImLerp / ImMax / IM_PI
#include "nyx_ui_imgui.h"        // NyxUiState
#include "nyx_old_esp.h"

#include "oldesp/oldesp_mem.h"   // NyxOldEsp_* reader wrappers + old offset globals

// Old panel ADB bridge — copied VERBATIM from the old panel's ESP LINES folder:
//   ADBZapi.hpp (includes Process.hpp; defines AdbShellCmdZ / AdbEnsureDeviceZ /
//   ShellGetAddressZ / ShellGetAddressNoSuZ / ExtraerLibAddressZ / uIntExtrZ / OneLineZ /
//   AdbRunCaptureZ / CambiarDirectoryZ / KillAdbZ ...)
//   PxAdb.hpp   (pxadb::BootstrapArgs / kMapsCmd / Shell; needs AdbShellCmdZ above)
// Single-TU only (they define non-inline globals) — nyx_old_esp.cpp is the only includer.
#include "oldesp/ADBZapi.hpp"
#include "oldesp/PxAdb.hpp"

#pragma warning(push)
#pragma warning(disable: 4312)   // copied oldesp/Vector3.hpp ToChar() casts int -> const char*
#include "oldesp/Unity.hh"       // Vector2/Vector3/Matrix4x4/WorldToScreen/WorldToScreenImVec2 (defines the two non-inline W2S fns ONCE, here)
#pragma warning(pop)

extern void NyxLog(const char* fmt, ...);
#ifndef FFLog
#define FFLog(...) NyxLog(__VA_ARGS__)
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// ---------------------------------------------------------------------------
// Non-ESP stubs
// ---------------------------------------------------------------------------
// Old px_menu.h: the frame only touches the weapon-recoil field when this is
// true. Our design is ZERO guest writes -> keep it false so WriteZ<float> is
// never reached (the WriteZ shim still compiles and would go through
// NyxOldEsp_Write if it ever were).
namespace pxui { inline bool NoRecoil = false; }

// Old aim/aim_config.h (aim worker does not exist in this DLL yet). Values only
// feed: (a) the aimx config init log + 2 s ini reload (both no-ops), (b) the
// ESP max-distance gate `if (!nearEsp && DistanceA > aimx::Get().maxDistM)
// continue;` — nearEsp (<= 80 m) is required again before anything is drawn at
// line ~539, so maxDistM = 198.f matches the old ini and only widens the
// candidate scan, never the draw range. fovDeg only feeds the FOV circle,
// which is gated behind ShowFovCircle = false below.
namespace aimx {
    struct Cfg {
        int   mode     = 0;      // off
        int   dryRun   = 1;
        float fovDeg   = 8.0f;
        float maxDistM = 198.0f;
    };
    inline Cfg& Get() { static Cfg c; return c; }
    inline void LoadFromIni(const char*) {}
    inline void Start() {}
}

// ---------------------------------------------------------------------------
// ESP option globals (old main.cpp 81-119 / Complementos.h top), old names/types.
// Sync'd from NyxUiState at the top of NyxOldEsp_Run().
// ---------------------------------------------------------------------------
bool  ESPLine      = false;
bool  ESPInfo      = false;
bool  ESPBoxV1     = false;
bool  ESPBoxV2     = false;
bool  ESPBoxFILLED = false;
bool  ESPBones     = false;
bool  ShowInvis    = true;
bool  ShowFovCircle = false;
bool  RgbMode      = false;
float fovThickness = 1.5f;
float g_aimPxPerTan = 600.0f;    // refreshed by the frame from the view-projection
float maxDistance  = 80.f;
float EsplineWidth = 1.5f;
int   lineType     = 0;
int   lineType1    = 0;
ImVec4 boxColornormalv1 = ImVec4(1.f, 1.f, 1.f, 1.0f);
ImVec4 boxColornormalv2 = ImVec4(1.f, 1.f, 1.f, 1.0f);
ImVec4 distanciaColor   = ImVec4(1.f, 1.f, 1.f, 1.0f);
int   g_windowWidth  = 0;
int   g_windowHeight = 0;
HWND  hdPlayerWindow = NULL;

// Old Offset.hpp:70 inline variable — same token-identical inline definition so it
// merges with the one compiled into oldesp_mem.cpp (one entity, C++17 inline var).
inline char FFIniPath[MAX_PATH] = {};

// Globals defined in oldesp_mem.cpp by Complementos.h (external linkage there).
extern ImVec4 boxColor, lineColorTeam, lineColorEnemy, nameColor, distanceColor, bonesColor,
              boxColorFilled, healthcolor, lowHealthColor, fovColor, fovColor2, colorTop, colorBottom;
extern float  rgbSpeed;

// v174 diagnostics the frame prints in its 1 s 'esp early' line. In Complementos.h
// gRz* are TU-local `static` and gVpFail* are inline atomics; the read path lives
// in oldesp_mem.cpp now, so the gRz* counters here are frame-local (always 0) and
// the gVpFail* inline definitions merge with the ones the reader increments.
std::atomic<unsigned> gRzConvFail{ 0 }, gRzPhysFail{ 0 }, gRzGcOk{ 0 }, gRzStale{ 0 };
inline std::atomic<unsigned> gVpFailRead{ 0 };
inline std::atomic<unsigned> gVpFailUnstable{ 0 };
inline std::atomic<unsigned> gVpFailNonFin{ 0 };
inline std::atomic<unsigned> gVpFailWrow{ 0 };

// ---------------------------------------------------------------------------
// Reader templates (old Complementos.h ReadZ / ReadZStrict / WriteZ) mapped onto
// the oldesp_mem.cpp reader. 32-bit guest: a uintptr_t read must pull exactly 4
// bytes, like the old GuestIs32 branch.
// ---------------------------------------------------------------------------
template <typename T>
static bool ReadZ(uintptr_t address, T& data)
{
    if constexpr (std::is_same_v<T, uintptr_t>) {
        if (NyxOldEsp_Is32()) {
            uint32_t v = 0;
            if (!NyxOldEsp_Read(address, &v, sizeof(v), false)) return false;
            data = (uintptr_t)v;
            return true;
        }
    }
    return NyxOldEsp_Read(address, &data, sizeof(T), false);
}

template <typename T>
static bool ReadZStrict(uintptr_t address, T& data)
{
    if constexpr (std::is_same_v<T, uintptr_t>) {
        if (NyxOldEsp_Is32()) {
            uint32_t v = 0;
            if (!NyxOldEsp_Read(address, &v, sizeof(v), true)) return false;
            data = (uintptr_t)v;
            return true;
        }
    }
    return NyxOldEsp_Read(address, &data, sizeof(T), true);
}

template <typename T>
static void WriteZ(uintptr_t address, const T& value)
{
    NyxOldEsp_WriteT(address, value);
}

// Old layout helpers (inline in Complementos.h) -> exported wrappers.
static bool      GuestIs32()          { return NyxOldEsp_Is32(); }
static uintptr_t G32(uintptr_t v64, uintptr_t v32) { return NyxOldEsp_G32(v64, v32); }
static uintptr_t KlassNameOff()       { return NyxOldEsp_KlassNameOff(); }
static uintptr_t StrLenOff()          { return NyxOldEsp_StrLenOff(); }
static uintptr_t StrCharsOff()        { return NyxOldEsp_StrCharsOff(); }
static uintptr_t ArrDataOff()         { return NyxOldEsp_ArrDataOff(); }
static uintptr_t DictEntriesOff()     { return NyxOldEsp_DictEntriesOff(); }
static uintptr_t DictCountOff()       { return NyxOldEsp_DictCountOff(); }
static uintptr_t DictEntryStride()    { return NyxOldEsp_DictEntryStride(); }
static uintptr_t DictEntryValOff()    { return NyxOldEsp_DictEntryValOff(); }
static uintptr_t CachedPtrOff()       { return NyxOldEsp_CachedPtrOff(); }

static bool ClassNameCached(uintptr_t klass, char* out, size_t cap)
{
    return NyxOldEsp_ClassNameCached(klass, out, cap);
}

static bool GetViewProjectionFromCamNat(uintptr_t camnat, Matrix4x4& out, float* viewOut = nullptr)
{
    static_assert(sizeof(Matrix4x4) == 16 * sizeof(float), "old Matrix4x4 must stay 16 floats");
    return NyxOldEsp_GetViewProjection(camnat, &out.m00, viewOut);
}

static bool GetBluestacksMiddlePos(POINT& middlePos)
{
    return NyxOldEsp_BluestacksMiddlePos(middlePos);
}

// oldesp_mem.h declares ReadStringZ2 with no default arg; the frame calls the old
// 2-arg form (old default: unicode = true).
static inline std::string ReadStringZ2(uintptr_t address, int size)
{
    return ::ReadStringZ2(address, size, true);
}

// ---------------------------------------------------------------------------
// Old helpers (main.h / main.cpp copies)
// ---------------------------------------------------------------------------
// main.h:1045 — exact copy.
static double getCurrentTime() {
    auto now = std::chrono::high_resolution_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count() / 1000.0;
}

// main.h:568 — exact copy (white FOV ring on the foreground list).
static void DrawSmoothCircle(ImVec2 center, float radius, float thickness, int segments = 64) {
    ImDrawList* vList = ImGui::GetForegroundDrawList();
    float step = 1.0f / segments;
    const ImU32 color = IM_COL32(255, 255, 255, 255);

    for (int i = 0; i < segments; ++i) {
        float t1 = i * step;
        float t2 = (i + 1) * step;

        float angle1 = t1 * 2.0f * IM_PI;
        float angle2 = t2 * 2.0f * IM_PI;

        ImVec2 p1(center.x + cos(angle1) * radius, center.y + sin(angle1) * radius);
        ImVec2 p2(center.x + cos(angle2) * radius, center.y + sin(angle2) * radius);

        vList->AddLine(p1, p2, color, thickness);
    }
}

// main.cpp:212 — same fallback order as the old panel, but null-safe: the new
// panel only loads noto_reg + second_font, the noto_* extras are null pointers.
static ImFont* FindFontForChar(ImWchar c) {
    ImFont* chain[] = {
        font::noto_reg, font::noto_korean, font::noto_khmer, font::noto_arabic,
        font::noto_devanagari, font::noto_sinhala, font::noto_tamil, font::noto_thai,
        font::noto_symbols2, font::unifont,
    };
    for (ImFont* f : chain)
        if (f && f->FindGlyphNoFallback(c)) return f;
    if (font::noto_reg) return font::noto_reg;
    if (font::second_font) return font::second_font;
    return ImGui::GetFont();
}

// HD-Adb.exe is NOT in the panel dir: it ships in BlueStacks' install dir next to
// HD-Player.exe (the exe of our process). AdbShellCmdZ() / AdbRunCaptureZ() invoke
// ".\HD-Adb ..." relative to the process CWD, so CWD must be the dir that holds it.
// Resolution order: (a) CWD, (b) dir of GetModuleFileNameA(NULL) (host exe),
// (c) dir of our own DLL (GetModuleFileNameA(hSelf)), (d) %ProgramFiles%\BlueStacks_nxt,
// (e) %LOCALAPPDATA%\BlueStacks_nxt. First hit wins.
static std::string NyxOldEsp_DirOfPath(const char* full)
{
    std::string s = full ? full : "";
    size_t p = s.find_last_of("\\/");
    return (p == std::string::npos) ? std::string() : s.substr(0, p);
}

static bool NyxOldEsp_HasHdAdb(const std::string& dir)
{
    if (dir.empty()) return false;
    std::string exe = dir;
    if (exe.back() != '\\' && exe.back() != '/') exe += '\\';
    exe += "HD-Adb.exe";
    DWORD a = GetFileAttributesA(exe.c_str());
    return a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY);
}

static std::string NyxOldEsp_FindHdAdbDir()
{
    char buf[MAX_PATH] = {};

    // (a) current directory
    if (GetCurrentDirectoryA(MAX_PATH, buf) > 0 && NyxOldEsp_HasHdAdb(buf))
        return std::string(buf);

    // (b) directory of the host exe (our process: HD-Player.exe)
    if (GetModuleFileNameA(NULL, buf, MAX_PATH)) {
        std::string d = NyxOldEsp_DirOfPath(buf);
        if (NyxOldEsp_HasHdAdb(d)) return d;
    }

    // (c) directory of our own DLL
    HMODULE self = nullptr;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)&NyxOldEsp_FindHdAdbDir, &self) && self &&
        GetModuleFileNameA(self, buf, MAX_PATH)) {
        std::string d = NyxOldEsp_DirOfPath(buf);
        if (NyxOldEsp_HasHdAdb(d)) return d;
    }

    // (d) %ProgramFiles%\BlueStacks_nxt   (e) %LOCALAPPDATA%\BlueStacks_nxt
    static const char* kEnvKeys[2] = { "ProgramFiles", "LOCALAPPDATA" };
    for (const char* key : kEnvKeys) {
        DWORD n = GetEnvironmentVariableA(key, buf, MAX_PATH);
        if (n > 0 && n < MAX_PATH) {
            std::string d = std::string(buf) + "\\BlueStacks_nxt";
            if (NyxOldEsp_HasHdAdb(d)) return d;
        }
    }
    return std::string();
}

// main.h:909 — re-resolve libil2cpp after the game restarts inside the emulator.
// OLD body, verbatim logic: AdbEnsureDeviceZ -> ShellGetAddressZ("cat /proc/$(pidof
// com.dts.freefireth)/maps | grep libil2cpp.so", "exit") -> ShellGetAddressNoSuZ fallback
// -> uIntExtrZ -> ResetGuestMemoryZ (which assigns Il2Cpp and clears the page caches).
bool RefreshIl2CppZ()
{
    static volatile LONG busy = 0;
    if (InterlockedCompareExchange(&busy, 1, 0) != 0) return false;

    // --- locate the dir holding HD-Adb.exe (retry each call until found; log miss / 5 s)
    static bool s_haveDir = false;
    static std::string s_AdbDir;
    if (!s_haveDir) {
        std::string d = NyxOldEsp_FindHdAdbDir();
        if (d.empty()) {
            static DWORD lastMiss = 0;
            DWORD now = GetTickCount();
            if (now - lastMiss >= 5000) {
                lastMiss = now;
                FFLog("oldesp: HD-Adb.exe not found (cwd, exe dir, dll dir, %%ProgramFiles%%\\BlueStacks_nxt, %%LOCALAPPDATA%%\\BlueStacks_nxt)");
            }
            InterlockedExchange(&busy, 0);
            return false;
        }
        s_AdbDir  = d;
        s_haveDir = true;
        FFLog("oldesp: HD-Adb dir=%s", s_AdbDir.c_str());
    }
    CambiarDirectoryZ(s_AdbDir);   // AdbShellCmdZ hardcodes ".\HD-Adb ..." -> CWD must be this dir

    // NOTE: the old InjectADB boot (HD-Adb kill-server + devices + AdbEnsureDeviceZ) is
    // deliberately NOT run here: killing the shared adb server stalls BlueStacks so hard
    // the whole emulator freezes. Just query the maps through the already-running adb
    // server (HD-Adb auto-starts one if none is up, like plain adb).
    const char* kMapsCmd = "cat /proc/$(pidof com.dts.freefireth)/maps | grep libil2cpp.so";
    std::string s = ShellGetAddressZ(kMapsCmd, "exit");
    if (s.empty()) s = ShellGetAddressNoSuZ(kMapsCmd);
    if (s.empty()) {
        FFLog("oldesp: adb maps empty (no libil2cpp.so line)");
        InterlockedExchange(&busy, 0);
        return false;
    }
    uintptr_t base = uIntExtrZ(s);
    if (base == 0) {
        FFLog("oldesp: adb maps parse failed [%s]", OneLineZ(s).c_str());
        InterlockedExchange(&busy, 0);
        return false;
    }
    uintptr_t old = Il2Cpp;
    ResetGuestMemoryZ(base);
    if (old != base) FFLog("reattach: Il2Cpp %p -> %p", (void*)old, (void*)base);
    InterlockedExchange(&busy, 0);
    return true;
}

// ---------------------------------------------------------------------------
// State sync: old globals <- NyxUiState, once per frame before the frame include
// ---------------------------------------------------------------------------
namespace {

void NyxOldEsp_SyncState(const NyxUiState& s)
{
    ESPLine          = s.ESPLine;
    ESPBoxV1         = s.ESPBox && s.ESPBoxStyle == 1;
    ESPBoxV2         = s.ESPBox && s.ESPBoxStyle != 1;
    ESPBoxFILLED     = false;
    ESPBones         = s.ESPSkeleton;
    ESPInfo          = s.ESPInformation || s.ESPHealth || s.espdistance || s.ESPName;
    RgbMode          = s.ESPRGB;
    rgbSpeed         = s.rgbSpeed;
    maxDistance      = 80.f;
    EsplineWidth     = 1.5f;
    lineType         = s.ESPLinePosition;
    lineType1        = 0;
    ShowInvis        = true;
    ShowFovCircle    = false;   // no aim worker / FOV ring in this DLL yet

    boxColornormalv1 = s.ESPBoxColor;
    boxColornormalv2 = s.ESPBoxColor;
    boxColor         = s.ESPBoxColor;
    boxColorFilled   = s.ESPBoxColor;
    lineColorEnemy   = s.ESPLineColor;
    lineColorTeam    = s.ESPLineColor;
    bonesColor       = s.ESPSkeletonColor;
    nameColor        = s.ESPNameColor;
    distanciaColor   = s.ESPNameColor;
    distanceColor    = s.ESPNameColor;
    healthcolor      = s.ESPHealthColor;
    lowHealthColor   = s.ESPHealthColor;
    fovColor         = s.FOVColor;
    fovColor2        = s.FOVColor;

    g_windowWidth    = GetSystemMetrics(SM_CXSCREEN);
    g_windowHeight   = GetSystemMetrics(SM_CYSCREEN);
}

// Old-panel ESP fonts into the fork's font:: globals (name = Noto 16 ->
// noto_reg, distance = Poppins 18 -> second_font). Never leave them null:
// the frame calls ImGui::PushFont(font::second_font) and FindFontForChar.
void NyxOldEsp_SyncFonts(const NyxUiState& s)
{
    ImFont* fb = nullptr;
    if (ImGui::GetIO().Fonts && ImGui::GetIO().Fonts->Fonts.Size > 0)
        fb = ImGui::GetIO().Fonts->Fonts[0];
    font::second_font = s.espFontDist ? s.espFontDist : (s.fontSmall ? s.fontSmall : fb);
    font::noto_reg    = s.espFontName ? s.espFontName : (s.fontBody ? s.fontBody : font::second_font);
    if (!font::second_font) font::second_font = font::noto_reg;
    if (!font::noto_reg)    font::noto_reg    = font::second_font;
    if (!font::second_font) font::second_font = ImGui::GetFont();
    if (!font::noto_reg)    font::noto_reg    = font::second_font;
}

} // namespace

// ---------------------------------------------------------------------------
// Entry — called from NyxEsp_Render (overlay render thread, inside an ImGui frame)
// ---------------------------------------------------------------------------
void NyxOldEsp_Run(const NyxUiState& s)
{
    if (!NyxOldEsp_Ready()) {
        // VMM bring-up (BstkVMM lookup + UVM scan) runs on a detached thread: it touch-scans
        // process memory, and doing that on the render thread froze the whole emulator UI.
        static std::atomic<bool> initing{false};
        if (!initing.load() && !initing.exchange(true)) {
            std::thread([]() {
                bool ok = NyxOldEsp_Init();
                FFLog("oldesp: VMM init %s (ready=%d, vm=%p)", ok ? "ok" : "FAILED", (int)NyxOldEsp_Ready(), vmPtr);
                initing.store(false);
            }).detach();
        }
        static DWORD lastLog = 0;
        DWORD now = GetTickCount();
        if (now - lastLog >= 1000) { lastLog = now; NyxLog("oldesp: not ready (BstkVMM attach %s)", initing.load() ? "running" : "retry"); }
        return;
    }

    // Guest libil2cpp base: resolved via the OLD ADB path (HD-Adb maps grep libil2cpp.so).
    // Without it every guest read fails. Boot on a detached thread so the overlay render
    // thread never stalls behind adb (old panel also did the reattach off-thread).
    if (Il2Cpp == 0) {
        static std::atomic<bool> booting{false};
        static DWORD lastKick = 0;
        DWORD now = GetTickCount();
        if (!booting.load() && now - lastKick >= 5000) {
            lastKick = now;
            if (!booting.exchange(true)) {
                std::thread([]() {
                    if (RefreshIl2CppZ()) FFLog("reattach: ok Il2Cpp=%p", (void*)Il2Cpp);
                    else FFLog("oldesp: Il2Cpp bootstrap failed (adb maps libil2cpp.so empty)");
                    booting.store(false);
                }).detach();
            }
        }
        static DWORD lastLog = 0;
        if (now - lastLog >= 1000) { lastLog = now; NyxLog("oldesp: Il2Cpp unknown (adb bootstrap running=%d)", (int)booting.load()); }
        return;
    }

    // Old hdPlayerWindow = FindHDPlayerWindow(emulator host window); the frame
    // starts with GetWindowRect(hdPlayerWindow, &rect), so never call it with null.
    {
        DWORD wn = GetTickCount();
        static DWORD lastWinTry = 0;
        if ((!hdPlayerWindow || !IsWindow(hdPlayerWindow)) && wn - lastWinTry >= 1000) {
            lastWinTry = wn;
            HWND emu = NyxOldEsp_FindBlueStacksWindow();
            hdPlayerWindow = emu ? FindHDPlayerWindow(emu) : nullptr;
            NyxLog("oldesp: emu=%p hdPlayer=%p", (void*)emu, (void*)hdPlayerWindow);
        }
    }
    if (!hdPlayerWindow || !IsWindow(hdPlayerWindow)) {
        static DWORD lastLog = 0;
        DWORD now = GetTickCount();
        if (now - lastLog >= 1000) { lastLog = now; NyxLog("oldesp: waiting for HD-Player window"); }
        return;
    }

    setup_done = true;
    NyxOldEsp_SyncState(s);
    NyxOldEsp_SyncFonts(s);

    // ========================================================================
    // OLD PANEL ESP BRAIN — VERBATIM INCLUDE, DO NOT EDIT.
    // oldesp/oldesp_frame.inc = old main.cpp lines 444..1423
    // sha1 ada133221af3d491f09bdfac8c3bee47fb6f9fe3
    // ========================================================================
    #include "oldesp/oldesp_frame.inc"
    }   // closes the leading '{' of the old frame (the .inc slice ends at '})();')
}
