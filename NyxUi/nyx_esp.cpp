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

#include "imgui.h"
#include "imgui_internal.h"   // ImBezierCubicCalc / ImTextCharFromUtf8 / ImLerp / ImMax (old main.h pulled these in too)
#include "nyx_ui_imgui.h"
#include "nyx_esp.h"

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
    const float sx = g_rect.w / (float)g.W;
    const float sy = g_rect.h / (float)g.H;

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->PushClipRect(ImVec2(g_rect.x, g_rect.y), ImVec2(g_rect.x + g_rect.w, g_rect.y + g_rect.h), true);
    ImDrawList* vList = dl;   // the old block's name for its ImDrawList

    // ================================================================================
    // VERBATIM port of the OLD panel's per-player ESP block
    // (D:\free fire panel\Nyx Panel\examples\example_win32_directx11\main.cpp
    //  lines ~1029-1419). The old globals are mapped onto NyxUiState here and every old
    //  local name is kept, so the drawing code below is line-for-line the old code.
    // ================================================================================
    const bool  ESPLine      = s.ESPLine;                              // old global ESPLine
    const bool  ESPBoxV1     = s.ESPBox && s.ESPBoxStyle == 1;         // old ESPBoxV1 ("ESP Box" = plain 1.5 px rect)
    const bool  ESPBoxV2     = s.ESPBox && s.ESPBoxStyle != 1;         // old ESPBoxV2 (cornered box + shadow glow)
    const bool  ESPBones     = s.ESPSkeleton;                          // old ESPBones
    const bool  ESPInfo      = s.ESPInformation || s.ESPName || s.espdistance || s.ESPHealth; // old ESPInfo
    const bool  RgbMode      = s.ESPRGB;                               // old RgbMode
    const float rgbSpeed     = s.rgbSpeed;                             // old float rgbSpeed
    const float EsplineWidth = 1.5f;                                   // old static float EsplineWidth = 1.5f
    const int   lineType     = s.ESPLinePosition;                      // old int lineType (0 top, 1 center, 2 bottom)
    const int   lineType1    = 0;                                      // old int lineType1 = 0 (straight snap line)
    const float maxDistance  = 80.f;                                   // old static float maxDistance (config Esprender)
    const ImVec4 boxColornormalv1 = s.ESPBoxColor;                     // old boxColornormalv1
    const ImVec4 boxColornormalv2 = s.ESPBoxColor;                     // old boxColornormalv2
    const ImVec4 lineColorEnemy   = s.ESPLineColor;                    // old lineColorEnemy
    const ImVec4 bonesColor       = s.ESPSkeletonColor;                // old bonesColor
    const ImVec4 nameColor        = s.ESPNameColor;                    // old nameColor
    const ImVec4 distanciaColor   = s.ESPNameColor;                    // old distanciaColor (state has no separate distance colour)
    const ImVec4 healthcolor      = s.ESPHealthColor;                  // old healthcolor
    const bool  ESPBoxFILLED      = false;                             // old ESPBoxFILLED (no state field; see note below)
    ImVec4 boxColor = ImVec4(1.f, 1.f, 1.f, 1.0f);                     // old global boxColor (written by the ESPBoxV2 RGB branch)

    ImFont* fName = s.espFontName ? s.espFontName : s.fontBody;   // old: FindFontForChar(ascii) -> font::noto_reg (16)
    ImFont* fDist = s.espFontDist ? s.espFontDist : s.fontSmall;  // old: font::second_font (Poppins 18)

    for (int ei = 0; ei < snap.n; ++ei)
    {
        const BoneEnt& E = snap.ents[ei];

        // old: DistanceA = Vector3::Distance(mainPos, bonePositions.HeadV3);
        const float dx = E.bone[0][0] - g.lx, dy = E.bone[0][1] - g.ly, dz = E.bone[0][2] - g.lz;
        const float DistanceA = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(DistanceA) || !(DistanceA > 1.5f)) continue;   // old: v172 1.5 m floor

        // old: WorldToScreenImVec2(viewMatrix, bonePositions.<bone>V3, width, height) per bone.
        // The snapshot already holds screen-space joints (W2S), sx/sy maps them onto the
        // emulator client rect exactly like the old x/y pixel offsets did.
        ImVec2 pt[kBoneCount];
        bool   ok[kBoneCount];
        for (int i = 0; i < kBoneCount; ++i)
        {
            ImVec2 w = W2S(g.m, E.bone[i], g.W, g.H);
            pt[i] = ImVec2(w.x * sx, w.y * sy);
            ok[i] = (w.x > 0.0f && w.y > 0.0f);
        }
        // old: Head and Root bones must both have been read (root ~= the feet)
        if (!ok[0] || (!ok[9] && !ok[10])) continue;

        auto headScreenPos          = pt[0];   // old: W2S(HeadV3)          new joint 0   (0x38)
        auto NeckScreenPos          = pt[1];   // old: W2S(NeckV3)          new joint 1   (0x44)
        auto HipScreenPos           = pt[6];   // old: W2S(HipV3)           new joint 6   (0x80)
        auto RightShoulderScreenPos = pt[12];  // old: W2S(RightShoulderV3) new joint 12  (0xc8)
        auto RightElbowScreenPos    = pt[17];  // old: W2S(RightElbowV3)    new joint 17  (0x104)
        auto RightWristScreenPos    = pt[15];  // old: W2S(RightWristV3)    new joint 15  (0xec)
        auto LeftShoulderScreenPos  = pt[13];  // old: W2S(LeftShoulderV3)  new joint 13  (0xd4)
        auto LeftElbowScreenPos     = pt[16];  // old: W2S(LeftElbowV3)     new joint 16  (0xf8)
        auto LeftWristScreenPos     = pt[14];  // old: W2S(LeftWristV3)     new joint 14  (0xe0)
        auto RightFootScreenPos     = pt[10];  // old: W2S(RightFootV3)     new joint 10  (0xb0)
        auto LeftFootScreenPos      = pt[9];   // old: W2S(LeftFootV3)      new joint 9   (0xa4)
        // old: bottomScreenPos = W2S(RootV3) - the snapshot has no Root joint; Root ~= the
        // feet, so take the lower foot (max y), which is where the old Root bone sat.
        ImVec2 bottomScreenPos = RightFootScreenPos;
        if (LeftFootScreenPos.y > bottomScreenPos.y) bottomScreenPos = LeftFootScreenPos;
        auto bottomScreenPosLine = headScreenPos;   // old: W2S(HeadV3) again

        // old: 'x'/'y' = emulator client top-left; clientX/clientY/emulatorWidth/Height = its rect
        const float x = g_rect.x;
        const float y = g_rect.y;
        const float clientX = g_rect.x;
        const float clientY = g_rect.y;
        const float emulatorWidth  = g_rect.w;
        const float emulatorHeight = g_rect.h;

        ImVec2 PlayerPosHead(x + headScreenPos.x, y + headScreenPos.y);
        ImVec2 PlayerPosBott(x + bottomScreenPos.x, y + bottomScreenPos.y);
        float CornerHeight = std::abs(PlayerPosHead.y - PlayerPosBott.y);
        float CornerWidth = CornerHeight * 0.65f;

        const float espMax = (maxDistance < 100.f) ? maxDistance : 100.f;
        const bool nearEsp = (DistanceA <= espMax);
        if (!nearEsp) continue;             // old: ESP box only up to the draw range
        bool isKnocked = E.knocked;         // old: isKnocked
        const bool IsTeam = false;          // old: !IsTeam gate - the snapshot carries no team flag (enemies only)
        const bool isVisible = true;        // old: isVisible (only read by the ESPBoxFILLED block)
        int EspHealthInt = E.hp;            // old: EspHealthInt / hpOk (0 = hp chain unreadable -> 1.0)
        const bool hpOk = (EspHealthInt != 0);

        if (ESPBoxV1 && !IsTeam) {
            float XBox = PlayerPosHead.x - (CornerWidth / 2);
            float YBox = PlayerPosHead.y - 10.0f;
            ImU32 boxColorToUse_v1;
            if (RgbMode) {
                // old comment: "/* ... RGB logic ... */ placeholder" - the old build left this
                // branch as IM_COL32_WHITE; it uses the same sin-rainbow as ESPBoxV2 here.
                double time = getCurrentTime();
                float frequency = rgbSpeed;
                float red = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time));
                float green = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time + 2.0 * M_PI / 3.0));
                float blue = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time + 4.0 * M_PI / 3.0));
                boxColorToUse_v1 = ImGui::ColorConvertFloat4ToU32(ImVec4(red, green, blue, 1.0f));
            }
            else { boxColorToUse_v1 = isKnocked ? IM_COL32(255, 0, 0, 255) : ImGui::GetColorU32(boxColornormalv1); }
            vList->AddRect(ImVec2(XBox, YBox), ImVec2(XBox + CornerWidth, YBox + CornerHeight + 20.0f), boxColorToUse_v1, 0.0f, ImDrawFlags_None, 1.5f);
        }
        if (ESPBoxV2 && !IsTeam) {
            float XBox = PlayerPosHead.x - (CornerWidth / 2);
            float YBox = PlayerPosHead.y - 10.0f;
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
                float red = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time));
                float green = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time + 2.0 * M_PI / 3.0));
                float blue = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * time + 4.0 * M_PI / 3.0));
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

                    float red = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * (time + t1)));
                    float green = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * (time + t1) + 2.0 * M_PI / 3.0));
                    float blue = 0.5f * (1.0f + std::sin(2.0 * M_PI * frequency * (time + t1) + 4.0 * M_PI / 3.0));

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
            // NOTE: ESPBoxFILLED is false: NyxUiState has no filled-box toggle (ESPBoxStyle 2
            // is "Rounded" and keeps drawing ESPBoxV2). The block is kept verbatim.
            ImVec4 boxColorFilled = ImVec4(1.f, 1.f, 1.f, 1.0f);   // old global boxColorFilled
            float XBox = PlayerPosHead.x - (CornerWidth / 2);
            float YBox = PlayerPosHead.y - 10.0f;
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
            // The old block read the player's real name here; the snapshot has no name, so
            // the old fallback string "[BOT]" is always used (old: "keep [BOT] when the read fails").
            std::string strEspNameScan = "[BOT]";

            ImVec2 nameTextSize(0.0f, 0.0f);
            float nameFontHeight = 0.0f;

            for (size_t i = 0; i < strEspNameScan.size(); ) {
                unsigned int c = 0;
                int char_len = ImTextCharFromUtf8(&c, strEspNameScan.c_str() + i, strEspNameScan.c_str() + strEspNameScan.size());
                if (char_len == 0) break;

                ImFont* font = fName;   // old: ImFont* font = FindFontForChar(c);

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

                ImFont* font = fDist;   // old: ImFont* font = FindFontForChar(c);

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

            float barX = PlayerPosHead.x - (barWidth / 2.0f);
            float barY = PlayerPosHead.y - bgHeight - 4.0f;

            float healthPercentage = 1.0f; // ref: unreadable/out-of-range -> 1.0
            if (hpOk && EspHealthInt >= 0 && EspHealthInt < 1000)
                healthPercentage = (EspHealthInt < 231) ? (EspHealthInt / 200.0f) : (EspHealthInt / 500.0f);
            float filledWidth = barWidth * healthPercentage;

            ImVec4 colorSalud = ImLerp(ImVec4(1.0f, 0.0f, 0.0f, 1.0f), ImVec4(healthcolor), healthPercentage);
            ImU32 colorSaludU32 = ImGui::ColorConvertFloat4ToU32(colorSalud);

            vList->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + barWidth, barY + bgHeight), IM_COL32(0, 0, 0, 192), 2.0f);

            const bool showHp = s.ESPInformation || s.ESPHealth;   // new-state sub-gate (old ESPInfo drew it always)
            if (showHp) {
                vList->AddShadowRect(ImVec2(barX, barY), ImVec2(barX + filledWidth, barY + barHeight), colorSaludU32, 20.f, ImVec2(0, 0), 0, 5.f);
                vList->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + filledWidth, barY + barHeight), colorSaludU32, 2.0f);

                ImVec2 circleCenter = ImVec2(barX + 9, barY + bgHeight / 2.0f + 1.5f);
                vList->AddCircleFilled(circleCenter, (bgHeight - barHeight) / 2.0f - 2.0f, colorSaludU32);
                vList->AddShadowCircle(circleCenter, (bgHeight - barHeight) / 2.0f - 2.0f, colorSaludU32, 30.f, ImVec2(0, 0), 0, 20);
            }

            float textX = barX + circleDiameter + paddingLeft;
            float textY = barY + (bgHeight - nameTextSize.y) / 2.0f + 3.0f;
            ImVec2 cursor(textX, textY - 2.0f);

            const bool showName = s.ESPInformation || s.ESPName;   // new-state sub-gate
            if (showName) {
                for (size_t i = 0; i < strEspNameScan.size(); ) {
                    unsigned int c = 0;
                    int char_len = ImTextCharFromUtf8(&c, strEspNameScan.c_str() + i, strEspNameScan.c_str() + strEspNameScan.size());
                    if (char_len == 0) break;

                    ImFont* font = fName;   // old: ImFont* font = FindFontForChar(c); ImGui::PushFont(font);

                    char utf8_char[5] = {};
                    memcpy(utf8_char, strEspNameScan.c_str() + i, char_len);

                    ImVec2 charSize = font->CalcTextSizeA(font->FontSize, FLT_MAX, 0.0f, utf8_char);
                    vList->AddText(font, font->FontSize, cursor, ImGui::GetColorU32(nameColor), utf8_char);
                    cursor.x += charSize.x;

                    i += char_len;
                }
            }

            ImVec2 distancePosition(barX + barWidth - distTextSize.x - distanceRightMargin, barY + 3.0f);

            const bool showDist = s.ESPInformation || s.espdistance;   // new-state sub-gate
            if (showDist) {
                if (RgbMode) {
                    double time = getCurrentTime();
                    float frequency = rgbSpeed;
                    auto getRGBColor = [&](float offset, int alpha) -> ImU32 {
                        float red = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset)));
                        float green = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset) + 2.0 * 3.14159265 / 3.0));
                        float blue = 0.5f * (1.0f + std::sin(2.0 * 3.14159265 * frequency * (time + offset) + 4.0 * 3.14159265 / 3.0));
                        return IM_COL32(static_cast<int>(red * 255), static_cast<int>(green * 255), static_cast<int>(blue * 255), alpha);
                        };

                    vList->AddText(fDist, fDist->FontSize, distancePosition, getRGBColor(0.3f, 255), distStr.c_str());
                }
                else {
                    vList->AddText(fDist, fDist->FontSize, distancePosition, ImGui::GetColorU32(distanciaColor), distStr.c_str());
                }
            }

            // v171r: the "HP 100" number under the bar was removed on request;
            // only the KNOCKED tag stays.
            if (isKnocked) {
                const char* st = "KNOCKED";
                ImVec2 stSz = fDist->CalcTextSizeA(fDist->FontSize, FLT_MAX, 0.0f, st);
                vList->AddText(fDist, fDist->FontSize, ImVec2(PlayerPosHead.x - stSz.x * 0.5f, barY - stSz.y - 1.0f), IM_COL32(255, 70, 70, 255), st);
            }
        }
    }

    dl->PopClipRect();
}
