// NyxUi — in-game ESP renderer, old Nyx panel style.
//
// The drawing part of NyxEsp_Render is a VERBATIM-style port of the old panel's
// per-player ESP block (D:\free fire panel\Nyx Panel\examples\example_win32_directx11\
// main.cpp lines ~1029-1419). Same variable names, formulas, constants, order of
// operations, per-entity colour logic (knocked -> IM_COL32(255,0,0,255), RgbMode
// sin-colouring with rgbSpeed) and the old ImDrawList shadow calls
// (AddShadowRect / AddShadowCircle from the fork imgui):
//   * ESPBoxV1  : AddRect(..., 1.5f)
//   * ESPBoxV2  : 2.0 px corner strokes, corner H W*0.30 / V H*0.35, AddShadowRect glow
//   * ESPLine   : glow loop + AddLine(startPoint, head, EsplineWidth = 1.5f)
//   * ESPBones  : head circle 2 * clamp(100/dist, .5, 1.5) + 10 links, 2.5 px, per-bone RGB offsets
//   * ESPInfo   : black 18 px bar (rounded 2), 3 px hp strip (AddShadowRect 20.f) + hp dot
//                 (AddShadowCircle 30.f), per-char name, distance in second_font, KNOCKED tag
//
// Data comes from the PARAXiT client's own state (same objects its ESP reads):
//   FUN_180001de3 -> GameData: +0x68 W, +0x6c H, +0x70 valid, +0x74 view-projection (16 f),
//                   +0xb8 local player, +0xc0/+0xc4/+0xc8 local pos
//   FUN_180005b91 -> entity dictionary -> val: +0x28 id, +0x2c hp, +0x2e alive, +0x2f dead,
//                   +0x30 knocked, +0x38..+0x10f 18 bone vec3s (0x38 + i*0xc)
// The client's own ESP draw is switched off by zeroing its per-ESP flags so the two
// renderers never overlap (NyxEsp_DisableParaxit).

#define WIN32_LEAN_AND_MEAN
#define _USE_MATH_DEFINES
#include <windows.h>
#include <tlhelp32.h>
#include <cmath>
#include <cfloat>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <chrono>
#include <string>
#include <algorithm>
#include <vector>

#include "imgui_settings.h"   // old fork's namespace font (second_font / noto_reg) — reused, not redeclared
#include "imgui.h"
#include "imgui_internal.h"   // ImBezierCubicCalc / ImTextCharFromUtf8 / ImLerp / ImMax (old main.h pulled these in too)
#include "nyx_ui_imgui.h"
#include "nyx_esp.h"
#include <iostream>           // oldesp/Unity.hh uses std::cout
#pragma warning(push)
#pragma warning(disable: 4312) // copied oldesp/Vector3.hpp ToChar() casts int -> const char*
#include "oldesp/Unity.hh"    // Vector2, Vector3, Matrix4x4, WorldToScreen, WorldToScreenImVec2 (old panel copies)
#pragma warning(pop)

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

extern void NyxLog(const char* fmt, ...);

namespace {

constexpr int kMaxEnts = 64;
constexpr int kBoneCount = 18;

struct GameInfo {
    bool  ok = false;
    int   W = 0, H = 0;
    float m[16]{};
    float lx = 0, ly = 0, lz = 0;
};

struct BoneEnt {
    float bone[kBoneCount][3];
    int   hp = 0;
    bool  knocked = false;
};

struct EspSnapshot {
    GameInfo g;
    BoneEnt  ents[kMaxEnts];
    int      n = 0;
};

static uint8_t* ClientBase()
{
    static uint8_t* base = nullptr;
    if (base) return base;
    HMODULE m = GetModuleHandleA("NyxCli.dll");
    if (!m) m = GetModuleHandleA("Client.dll");
    base = (uint8_t*)m;
    return base;
}

static bool Finite3(const float* p)
{
    return std::isfinite(p[0]) && std::isfinite(p[1]) && std::isfinite(p[2]);
}

// BlueStacks game window lookup (same logic as nyx_overlay.cpp's FindBlueStacksWindow).
struct EspBsCtx { DWORD pid; HWND best; bool bestQt; };
static BOOL CALLBACK EspBsEnumProc(HWND h, LPARAM lp)
{
    EspBsCtx* c = (EspBsCtx*)lp;
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    if (pid != c->pid || !IsWindowVisible(h)) return TRUE;
    char cls[128] = {0};
    GetClassNameA(h, cls, 128);
    if (lstrcmpiA(cls, "NyxPanelOverlay") == 0 || lstrcmpiA(cls, "Overlay") == 0) return TRUE;
    if (strstr(cls, "QWindow"))
    {
        if (!c->bestQt) { c->best = h; c->bestQt = true; }
        return TRUE;
    }
    if (!c->best && !c->bestQt) c->best = h;
    return TRUE;
}
static HWND EspFindBlueStacksWindow()
{
    HWND w = FindWindowA("BlueStacksApp", nullptr);
    if (w) return w;
    DWORD targetPid = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE)
    {
        PROCESSENTRY32 pe; pe.dwSize = sizeof(pe);
        if (Process32First(snap, &pe))
        {
            do {
                if (lstrcmpiW(pe.szExeFile, L"HD-Player.exe") == 0) { targetPid = pe.th32ProcessID; break; }
            } while (Process32Next(snap, &pe));
        }
        CloseHandle(snap);
    }
    if (!targetPid) return nullptr;
    EspBsCtx ctx = { targetPid, nullptr, false };
    EnumWindows(EspBsEnumProc, (LPARAM)&ctx);
    return ctx.best;
}

// Pull the view matrix, local player and every alive non-dead entity out of the client state.
static bool ReadSnapshot(EspSnapshot& s)
{
    s.n = 0;
    s.g.ok = false;
    uint8_t* c = ClientBase();
    if (!c) return false;

    __try
    {
        typedef void* (*Fn0)();
        void* gs = ((Fn0)(c + 0x1DE3))();
        if (!gs || !*(uint8_t*)((uint8_t*)gs + 0x70)) return false;

        // Heal G+0x60 (game HWND): with it 0 the client's layout fn (FUN_180485530) never
        // computes the screen W/H (G+0x68/0x6c stay 0) -> every ESP draw command is skipped
        // and the client's own aim/W2S clip rect is 0. The working 87fca01 build wrote this
        // from EngineDiagThread ("engine: healed G+0x60"); the ported pump dropped it.
        if (*(unsigned long long*)((uint8_t*)gs + 0x60) == 0)
        {
            static DWORD lastBsTry = 0;
            DWORD nowMs = GetTickCount();
            if (nowMs - lastBsTry >= 500)
            {
                lastBsTry = nowMs;
                HWND bs = EspFindBlueStacksWindow();
                if (bs)
                {
                    *(unsigned long long*)((uint8_t*)gs + 0x60) = (unsigned long long)bs;
                    NyxLog("esp: healed G+0x60 = 0x%llX", (unsigned long long)bs);
                }
            }
        }

        int W = *(int*)((uint8_t*)gs + 0x68);
        int H = *(int*)((uint8_t*)gs + 0x6C);
        if (W <= 0 || H <= 0 || W > 8192 || H > 8192) return false;

        s.g.W = W;
        s.g.H = H;
        memcpy(s.g.m, (const void*)((uint8_t*)gs + 0x74), sizeof(s.g.m));
        s.g.lx = *(float*)((uint8_t*)gs + 0xC0);
        s.g.ly = *(float*)((uint8_t*)gs + 0xC4);
        s.g.lz = *(float*)((uint8_t*)gs + 0xC8);
        s.g.ok = true;

        void* t1 = ((Fn0)(c + 0x5B91))();
        if (!t1) return true;
        void* dict = *(void**)((uint8_t*)t1 + 8);
        if (!dict) return true;
        void* tbl = *(void**)((uint8_t*)dict + 8);
        if (!tbl) return true;
        void* arr = *(void**)((uint8_t*)tbl + 8);
        if (!arr) return true;
        int len = *(int*)((uint8_t*)arr + 8);
        if (len <= 0 || len > 0x100000) return true;

        for (int bi = 0; bi < len && s.n < kMaxEnts; ++bi)
        {
            uint8_t* e = *(uint8_t**)((uint8_t*)arr + 0x10 + (size_t)bi * 8);
            for (int guard = 0; e && guard < 512 && s.n < kMaxEnts; ++guard)
            {
                uint8_t* v = *(uint8_t**)(e + 8);
                if (v)
                {
                    uint32_t id  = *(uint32_t*)(v + 0x28);
                    uint8_t  f2e = *(uint8_t*)(v + 0x2E);
                    uint8_t  f2f = *(uint8_t*)(v + 0x2F);
                    if (id != 0 && f2e != 0 && f2f == 0)
                    {
                        BoneEnt& E = s.ents[s.n];
                        E.hp = (int)*(int16_t*)(v + 0x2C);
                        E.knocked = *(uint8_t*)(v + 0x30) != 0;
                        memcpy(E.bone, v + 0x38, sizeof(E.bone));
                        bool sane = true;
                        for (int i = 0; i < kBoneCount && sane; ++i)
                            sane = Finite3(E.bone[i]) &&
                                   std::fabs(E.bone[i][0]) < 1e5f &&
                                   std::fabs(E.bone[i][1]) < 1e5f &&
                                   std::fabs(E.bone[i][2]) < 1e5f;
                        if (sane) ++s.n;
                    }
                }
                e = *(uint8_t**)(e + 0x10);
            }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        s.n = 0;
        return s.g.ok;
    }
    return s.g.ok;
}

// ---------------------------------------------------------------- emulator client rect
struct GameRect { float x = 0, y = 0, w = 0, h = 0; };
static GameRect g_rect;
static DWORD    g_rectTick = 0;
static HWND     g_gameHwnd = nullptr;

struct RectSearch { DWORD pid; HWND best; long long area; int w, h; };

static BOOL CALLBACK RectEnumProc(HWND hwnd, LPARAM lp)
{
    auto* rs = (RectSearch*)lp;
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid != rs->pid) return TRUE;
    // never pick our own transparent fullscreen overlay as the game rect
    wchar_t cls[64];
    if (GetClassNameW(hwnd, cls, 64) && wcscmp(cls, L"NyxPanelOverlay") == 0) return TRUE;
    if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
    RECT rc{};
    if (!GetClientRect(hwnd, &rc)) return TRUE;
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    long long area = (long long)w * h;
    if (area > rs->area) { rs->area = area; rs->best = hwnd; rs->w = w; rs->h = h; }
    return TRUE;
}

static void UpdateGameRect()
{
    DWORD now = GetTickCount();
    if (now - g_rectTick < 1000 && g_rect.w > 1.0f) return;
    g_rectTick = now;
    RectSearch rs{ GetCurrentProcessId(), nullptr, 0, 0, 0 };
    EnumWindows(RectEnumProc, (LPARAM)&rs);
    if (rs.best && rs.w > 8 && rs.h > 8)
    {
        POINT tl{ 0, 0 };
        ClientToScreen(rs.best, &tl);
        g_rect.x = (float)tl.x;
        g_rect.y = (float)tl.y;
        g_rect.w = (float)rs.w;
        g_rect.h = (float)rs.h;
        g_gameHwnd = rs.best;
    }
}

// ---------------------------------------------------------------- w2s (FUN_180495a30)
//   w = p.z? -- exact port: with the 16-float view-projection at GameData+0x74
static ImVec2 W2S(const float* m, const float* p, int W, int H)
{
    float w = p[0] * m[3] + p[1] * m[7] + p[2] * m[11] + m[15];
    if (w >= 0.001f)
    {
        float x = p[0] * m[0] + p[1] * m[4] + p[2] * m[8] + m[12];
        float y = p[0] * m[1] + p[1] * m[5] + p[2] * m[9] + m[13];
        return ImVec2((float)W * 0.5f + (x * (float)W * 0.5f) / w,
                      (float)H * 0.5f - (y * 0.5f * (float)H) / w);
    }
    return ImVec2(-1.0f, -1.0f);
}

// ---------------------------------------------------------------- old-panel time
// Old panel (main.h): double getCurrentTime() -> seconds from high_resolution_clock.
// Used by every RgbMode branch below, exactly as the old code called it.
static double getCurrentTime() {
    auto now = std::chrono::high_resolution_clock::now().time_since_epoch();
    return std::chrono::duration_cast<std::chrono::milliseconds>(now).count() / 1000.0;
}

} // namespace

void* NyxEsp_GameHwnd() { return (void*)g_gameHwnd; }

// ---------------------------------------------------------------- client-thread pump
// CRASH FIX: NyxCli.dll is a managed (NativeAOT) module. Calling any of its functions from
// one of OUR threads (overlay thread, adb thread, diag thread) leaves the runtime unaware of
// that thread; when its GC next runs (~38 s after ADB connect) root promotion walks a
// corrupted object (null method table) and the process dies with 0xc0000005 at
// NyxCli+0x3c0bd (IGCHeap::Promote). All client calls are therefore made here, on the
// client's own UI thread (the cimgui igBegin hook calls this pump), and the results are
// handed to the overlay thread through plain memory.
static void* g_clientSettings = nullptr;
static void* g_uiState = nullptr;
static volatile LONG g_connectWanted = 0;
static volatile LONG g_connectDone = 0;
static EspSnapshot g_snapBuf[2];
static volatile LONG g_snapSlot = 0;
static volatile LONG g_pumpBusy = 0;
static DWORD g_pumpTick = 0;

void* NyxEsp_Settings() { return g_clientSettings; }
void* NyxEsp_UiState() { return g_uiState; }
void NyxEsp_RequestConnect() { InterlockedExchange(&g_connectWanted, 1); }

void NyxEsp_ClientPump()
{
    DWORD now = GetTickCount();
    if (now - g_pumpTick < 8) return;   // igBegin is called several times per frame
    if (InterlockedCompareExchange(&g_pumpBusy, 1, 0) != 0) return; // one pump at a time
    g_pumpTick = now;
    uint8_t* c = ClientBase();
    if (!c) { InterlockedExchange(&g_pumpBusy, 0); return; }

    typedef void* (*Fn0)();
    if (!g_clientSettings)
    {
        __try { g_clientSettings = ((Fn0)(c + 0x1DC6))(); }
        __except (EXCEPTION_EXECUTE_HANDLER) { g_clientSettings = nullptr; }
    }

    // publish a fresh snapshot into the back buffer, then flip
    {
        LONG slot = InterlockedCompareExchange(&g_snapSlot, 0, 0);
        EspSnapshot& dst = g_snapBuf[slot ^ 1];
        __try { ReadSnapshot(dst); }
        __except (EXCEPTION_EXECUTE_HANDLER) { dst.n = 0; dst.g.ok = false; }
        InterlockedExchange(&g_snapSlot, slot ^ 1);
    }

    if (g_clientSettings) NyxEsp_DisableParaxit(g_clientSettings);

    // 1 Hz diagnostic: prove the ADB connection is real (base != 0) and the ESP data flows
    {
        static DWORD diagTick = 0;
        if (now - diagTick >= 1000)
        {
            diagTick = now;
            __try
            {
                void* off = ((Fn0)(c + 0x1F25))(); // static offsets struct: [0]=module base, [1]=aux
                unsigned b0 = off ? *(unsigned*)off : 0;
                unsigned b1 = off ? *(unsigned*)((uint8_t*)off + 4) : 0;
                LONG sl = InterlockedCompareExchange(&g_snapSlot, 0, 0);
                const EspSnapshot& cur = g_snapBuf[sl];
                int uis = g_uiState ? *(int*)((uint8_t*)g_uiState + 0x100) : -1;
                NyxLog("pump: gsOk=%d %dx%d ents=%d base=0x%08X aux=0x%08X ui=%d",
                       cur.g.ok ? 1 : 0, cur.g.W, cur.g.H, cur.n, b0, b1, uis);
            }
            __except (EXCEPTION_EXECUTE_HANDLER)
            {
                NyxLog("pump: diag exception 0x%08X", GetExceptionCode());
            }
        }
    }

    if (g_connectWanted && !g_connectDone)
    {
        g_uiState = nullptr;
        __try { g_uiState = ((Fn0)(c + 0x1E74))(); }
        __except (EXCEPTION_EXECUTE_HANDLER) { g_uiState = nullptr; }
        NyxLog("adb: ui state ptr = %p", g_uiState);
        NyxLog("adb: invoking client Connect handler at %p", (void*)(c + 0x489130));
        __try
        {
            ((void (*)())(c + 0x489130))();
            InterlockedExchange(&g_connectDone, 1);
        }
        __except (EXCEPTION_EXECUTE_HANDLER)
        {
            NyxLog("adb: Connect handler exception 0x%08X", GetExceptionCode());
            InterlockedExchange(&g_connectDone, 1);
        }
    }
    InterlockedExchange(&g_pumpBusy, 0);
}

// ---------------------------------------------------------------- paraxit ESP off
// The client's own ESP (F_18047e310) keys off these settings bytes. Zero them once so its
// renderer draws nothing and ours is the only ESP on screen. Toggles live in NyxUiState now.
void NyxEsp_DisableParaxit(void* st)
{
    if (!st) return;
    static const int kOffs[] = { 0x58, 0x6e, 0xc4, 0xc6, 0xc7, 0xc8, 0xc9, 0xc5, 0x18, 0xcb,
                                 0x59 /* EspShowDragonLogo: legacy PARAXiT dragon badge */ };
    bool changed = false;
    // Runs on the client UI thread with a cached pointer: if the client recreated the
    // settings object (reconnect) a stale pointer must not fault the UI thread.
    __try
    {
        uint8_t* p = (uint8_t*)st;
        for (int i = 0; i < (int)(sizeof(kOffs) / sizeof(kOffs[0])); ++i)
        {
            int o = kOffs[i];
            if (p[o] != 0) { p[o] = 0; changed = true; }
        }
    }
    __except (EXCEPTION_EXECUTE_HANDLER) { return; }
    static bool logged = false;
    if (changed && !logged) { logged = true; NyxLog("esp: paraxit ESP flags neutralised (old-style overlay owns ESP)"); }
}

bool NyxEsp_Active(const NyxUiState& s)
{
    if (s.StreamMode) return false;
    return s.ESPLine || s.ESPBox || s.ESPInformation || s.ESPName || s.ESPHealth ||
           s.ESPHealthText || s.ESPSkeleton || s.espdistance || s.EspWeapon;
}

// ============================================================================
// OLD-PANEL ESP SHIM
// oldesp/esp_old_block.inc is the byte-identical ESP drawing block of the old
// panel (D:\free fire panel\Nyx Panel\examples\example_win32_directx11\main.cpp
// lines 1029..1419, sha1 a845f5b4334f806c3b97974b7926464bebb67fa9). It is
// compiled unmodified inside the per-entity loop of NyxEsp_Render. This section
// recreates every global / type / helper the old block expects with the OLD
// names and types, fed from NyxUiState + the snapshot once per frame.
// ============================================================================
static bool  ESPLine           = false;
static bool  ESPInfo           = false;
static bool  ESPBoxV1          = false;
static bool  ESPBoxV2          = false;
static bool  ESPBoxFILLED      = false;
static bool  ESPBones          = false;
static bool  RgbMode           = false;
static bool  ShowInvis         = true;
static float maxDistance       = 80.f;
static float EsplineWidth      = 1.5f;
static int   lineType          = 0;
static int   lineType1         = 0;
static float rgbSpeed          = 1.0f;
static ImVec4 boxColornormalv1 = ImVec4(1.f, 1.f, 1.f, 1.0f);
static ImVec4 boxColornormalv2 = ImVec4(1.f, 1.f, 1.f, 1.0f);
static ImVec4 boxColor          = ImVec4(1.f, 1.f, 1.f, 1.0f);
static ImVec4 boxColorFilled    = ImVec4(1.f, 1.f, 1.f, 1.0f);
static ImVec4 lineColorEnemy    = ImVec4(1.f, 1.f, 1.f, 1.0f);
static ImVec4 lineColorTeam     = ImVec4(0.0f, 1.0f, 0.0f, 1.0f);
static ImVec4 bonesColor        = ImVec4(1.f, 1.f, 1.f, 1.0f);
static ImVec4 nameColor         = ImVec4(1.f, 1.f, 1.f, 1.0f);
static ImVec4 distanciaColor    = ImVec4(1.f, 1.f, 1.f, 1.0f);
static ImVec4 healthcolor       = ImVec4(0.0f, 1.0f, 0.0f, 1.0f);
static ImVec4 lowHealthColor    = ImVec4(1.0f, 0.0f, 0.0f, 1.0f);

// Old name-reading chain (Offset.hpp / Complementos.h ReadStringZ2). The snapshot has
// no player names, so ReadZ always fails and the old code keeps its own "[BOT]" default.
static constexpr uintptr_t Player_Name = 0;
template <class T> static bool ReadZ(uintptr_t, T&) { return false; }
static uintptr_t StrLenOff()   { return 0; }
static uintptr_t StrCharsOff() { return 0; }
static std::string ReadStringZ2(uintptr_t, int, bool = false) { return std::string(); }

// Old FindFontForChar: ASCII name chars resolve to noto_reg (our espFontName/body font).
static ImFont* FindFontForChar(ImWchar) {
    return font::noto_reg ? font::noto_reg : font::second_font;
}

void NyxEsp_Render(const NyxUiState& s)
{
    if (!NyxEsp_Active(s)) return;

    // Snapshot is produced on the client's own UI thread (NyxEsp_ClientPump); never read
    // client state from the overlay thread.
    const LONG slot = InterlockedCompareExchange(&g_snapSlot, 0, 0);
    const EspSnapshot& snap = g_snapBuf[slot];
    if (!snap.g.ok || snap.n <= 0) return;

    UpdateGameRect();
    if (g_rect.w < 8.0f || g_rect.h < 8.0f) return;

    {
        static DWORD lastLog = 0;
        DWORD nowLog = GetTickCount();
        if (nowLog - lastLog >= 1000)
        {
            lastLog = nowLog;
            NyxLog("esp: draw ents=%d g=%dx%d rect=%.0f,%.0f %.0fx%.0f",
                   snap.n, snap.g.W, snap.g.H, g_rect.x, g_rect.y, g_rect.w, g_rect.h);
            if (snap.n > 0)
            {
                // temporary geometry probe: joint screen positions of the first entity
                const BoneEnt& E0 = snap.ents[0];
                ImVec2 q[kBoneCount];
                for (int i = 0; i < kBoneCount; ++i)
                    q[i] = W2S(snap.g.m, E0.bone[i], snap.g.W, snap.g.H);
                NyxLog("esp: e0 hp=%d kn=%d hd=%.0f,%.0f nk=%.0f,%.0f hip=%.0f,%.0f f9=%.0f,%.0f f10=%.0f,%.0f sh12=%.0f,%.0f el17=%.0f,%.0f wr15=%.0f,%.0f sh13=%.0f,%.0f el16=%.0f,%.0f wr14=%.0f,%.0f",
                       E0.hp, (int)E0.knocked,
                       q[0].x, q[0].y, q[1].x, q[1].y, q[6].x, q[6].y,
                       q[9].x, q[9].y, q[10].x, q[10].y,
                       q[12].x, q[12].y, q[17].x, q[17].y, q[15].x, q[15].y,
                       q[13].x, q[13].y, q[16].x, q[16].y, q[14].x, q[14].y);
            }
        }
    }

    const GameInfo& g = snap.g;

    // ---- old globals, set from g_state once per frame (same names/types as old main.cpp) ----
    ESPLine          = s.ESPLine;
    ESPBoxV1         = s.ESPBox && s.ESPBoxStyle == 1;
    ESPBoxV2         = s.ESPBox && s.ESPBoxStyle != 1;
    ESPBoxFILLED     = false;
    ESPBones         = s.ESPSkeleton;
    ESPInfo          = s.ESPInformation || s.ESPHealth || s.espdistance || s.ESPName;
    RgbMode          = s.ESPRGB;
    rgbSpeed         = s.rgbSpeed;
    EsplineWidth     = 1.5f;
    lineType         = s.ESPLinePosition;
    lineType1        = 0;
    maxDistance      = 80.f;
    boxColornormalv1 = s.ESPBoxColor;
    boxColornormalv2 = s.ESPBoxColor;
    boxColorFilled   = s.ESPBoxColor;
    lineColorEnemy   = s.ESPLineColor;
    lineColorTeam    = s.ESPLineColor;
    bonesColor       = s.ESPSkeletonColor;
    nameColor        = s.ESPNameColor;
    distanciaColor   = s.ESPNameColor;
    healthcolor      = s.ESPHealthColor;
    lowHealthColor   = s.ESPHealthColor;
    ShowInvis        = true;

    // ---- old fonts: font::second_font (Poppins 18, distance) / font::noto_reg (Noto 16, name) ----
    // (namespace font comes from the old fork's imgui/imgui_settings.h, reused not redeclared)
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

    // ---- per-frame locals the old main.cpp computed before the per-entity block ----
    int width  = snap.g.W;
    int height = snap.g.H;
    int x      = (int)g_rect.x;
    int y      = (int)g_rect.y;
    int clientX = x;
    int clientY = y;
    int emulatorWidth  = width;
    int emulatorHeight = height;
    float g_windowWidth  = (float)width;
    float g_windowHeight = (float)height;
    Matrix4x4 viewMatrix;
    memcpy(&viewMatrix, g.m, sizeof(viewMatrix));   // 16 sequential floats = m00..m33
    Vector3 mainPos(g.lx, g.ly, g.lz);              // local player world position

    for (int ei = 0; ei < snap.n; ++ei)
    {
        const BoneEnt& E = snap.ents[ei];

        bool isKnocked  = E.knocked;   // old: Player_ShadowBase->XPose == 8
        bool IsTeam     = false;       // snapshot carries enemies only
        bool isVisible  = true;        // ShowInvis == true -> old invis gate never skips
        int  EspHealthInt = E.hp;      // old hp chain value (0 = unreadable)
        bool hpOk       = (EspHealthInt != 0);
        uintptr_t entity = 0;          // old entity ptr; ReadZ stub always fails

        struct BonePositions {
            Vector3 RootV3, HeadV3, NeckV3, HipV3, RightShoulderV3, LeftShoulderV3;
            Vector3 RightElbowV3, LeftElbowV3, RightWristV3, LeftWristV3, RightFootV3, LeftFootV3;
        } bonePositions; // Local to for-loop

        // snapshot 18 world-space joints -> the 12 old bone slots:
        // Head=0 Neck=1 Hip=6 RShoulder=12 LShoulder=13 RElbow=17 LElbow=16
        // RWrist=15 LWrist=14 RFoot=10 LFoot=9
        bonePositions.HeadV3          = Vector3(E.bone[0][0],  E.bone[0][1],  E.bone[0][2]);
        bonePositions.NeckV3          = Vector3(E.bone[1][0],  E.bone[1][1],  E.bone[1][2]);
        bonePositions.HipV3           = Vector3(E.bone[6][0],  E.bone[6][1],  E.bone[6][2]);
        bonePositions.RightShoulderV3 = Vector3(E.bone[12][0], E.bone[12][1], E.bone[12][2]);
        bonePositions.LeftShoulderV3  = Vector3(E.bone[13][0], E.bone[13][1], E.bone[13][2]);
        bonePositions.RightElbowV3    = Vector3(E.bone[17][0], E.bone[17][1], E.bone[17][2]);
        bonePositions.LeftElbowV3     = Vector3(E.bone[16][0], E.bone[16][1], E.bone[16][2]);
        bonePositions.RightWristV3    = Vector3(E.bone[15][0], E.bone[15][1], E.bone[15][2]);
        bonePositions.LeftWristV3     = Vector3(E.bone[14][0], E.bone[14][1], E.bone[14][2]);
        bonePositions.RightFootV3     = Vector3(E.bone[10][0], E.bone[10][1], E.bone[10][2]);
        bonePositions.LeftFootV3      = Vector3(E.bone[9][0],  E.bone[9][1],  E.bone[9][2]);
        // SUBSTITUTION: the snapshot has no ground Root joint; the old RootV3 sat at the
        // ground between the feet, so use the midpoint of LeftFootV3/RightFootV3.
        bonePositions.RootV3 = Vector3(
            (bonePositions.LeftFootV3.X + bonePositions.RightFootV3.X) * 0.5f,
            (bonePositions.LeftFootV3.Y + bonePositions.RightFootV3.Y) * 0.5f,
            (bonePositions.LeftFootV3.Z + bonePositions.RightFootV3.Z) * 0.5f);

        // ---- old main.cpp lines 947-1017: per-entity computation before the block ----
        float DistanceA = 0.0f, rectWidth = 150.0f, rectHeight = 30.0f;
        DistanceA = Vector3::Distance(mainPos, bonePositions.HeadV3);
        if (!std::isfinite(DistanceA) || !(DistanceA > 1.5f)) continue; // v172: 1.5 m floor
        const float espMax = (maxDistance < 100.f) ? maxDistance : 100.f;
        const bool nearEsp = (DistanceA <= espMax);

        auto headScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.HeadV3, width, height);
        auto NeckScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.NeckV3, width, height);
        auto HipScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.HipV3, width, height);
        auto RightShoulderScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.RightShoulderV3, width, height);
        auto RightElbowScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.RightElbowV3, width, height);
        auto RightWristScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.RightWristV3, width, height);
        auto LeftShoulderScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.LeftShoulderV3, width, height);
        auto LeftElbowScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.LeftElbowV3, width, height);
        auto LeftWristScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.LeftWristV3, width, height);
        auto RightFootScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.RightFootV3, width, height);
        auto LeftFootScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.LeftFootV3, width, height);
        auto bottomScreenPos = WorldToScreenImVec2(viewMatrix, bonePositions.RootV3, width, height);
        auto bottomScreenPosLine = WorldToScreenImVec2(viewMatrix, bonePositions.HeadV3, width, height);

        ImVec2 rectTopLeft = ImVec2(x + headScreenPos.x - rectWidth / 2, y + headScreenPos.y - rectHeight - 10);
        ImVec2 rectBottomRight = ImVec2(x + headScreenPos.x + rectWidth / 2, y + headScreenPos.y - 10);

        Vector2 PlayerPosHead(x + headScreenPos.x, y + headScreenPos.y);
        Vector2 PlayerPosBott(x + bottomScreenPos.x, y + bottomScreenPos.y);
        float CornerHeight = std::abs(PlayerPosHead.Y - PlayerPosBott.Y);
        float CornerWidth = CornerHeight * 0.65f;

        if (!nearEsp) continue; // ESP box only up to the draw range
        if (ShowInvis == false && !isVisible) continue;

        // this 'isOnScreen' is local to the for-loop, checks if head is within emulator client area
        bool esp_is_on_screen = (headScreenPos.x > 0 && headScreenPos.y > 0 &&
            (x + headScreenPos.x) >= clientX && (x + headScreenPos.x) <= clientX + emulatorWidth &&
            (y + headScreenPos.y) >= clientY && (y + headScreenPos.y) <= clientY + emulatorHeight);
        if (!esp_is_on_screen) continue;

        // old used ImGui::GetBackgroundDrawList(); our overlay stays on the foreground list.
        auto vList = ImGui::GetForegroundDrawList();
        vList->PushClipRect(ImVec2((float)clientX, (float)clientY), ImVec2((float)clientX + emulatorWidth, (float)clientY + emulatorHeight), true);

        ImVec2 esp_screen_center(g_windowWidth / 2.0f, g_windowHeight / 2.0f);

        // ====================================================================
        // OLD PANEL ESP DRAWING BLOCK — BYTE-IDENTICAL INCLUDE, DO NOT EDIT.
        // oldesp/esp_old_block.inc sha1 a845f5b4334f806c3b97974b7926464bebb67fa9
        // ====================================================================
        #include "oldesp/esp_old_block.inc"
    }
}
