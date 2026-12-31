// NyxUi — ESP entry + client-thread pump.
//
// The old panel's snapshot-fed drawing path was replaced: NyxEsp_Render now
// delegates to the old panel's whole ESP brain in nyx_old_esp.cpp
// (oldesp/oldesp_frame.inc run verbatim on top of the old guest-memory reader
// in oldesp_mem.cpp), fed from NyxUiState.
//
// What remains here:
//   * NyxEsp_Active            — gate used by the overlay loop + NyxEsp_Render
//   * NyxEsp_Render            — entry shell (old: menu hidden + ESP active keeps
//                                the overlay loop awake; UpdateGameRect keeps
//                                g_gameHwnd fresh for NyxEsp_GameHwnd)
//   * NyxEsp_ClientPump        — runs on the client's own UI thread (igBegin hook):
//                                fetches the client settings ptr, neutralises the
//                                client's own ESP flags (NyxEsp_DisableParaxit),
//                                heals G+0x60 (game HWND) and powers the
//                                RequestConnect handler; also keeps the legacy
//                                per-frame client snapshot used by the pump diag
//                                  (FUN_180001de3 -> GameData [W,H,valid,VP,local]
//                                   FUN_180005b91 -> entity dictionary)
//   * UpdateGameRect / g_gameHwnd / NyxEsp_GameHwnd — emulator client rect and
//     game window handle (overlay focus restore).
//
// The client's managed runtime (NyxCli.dll) crashes with a GC heap fault if any
// of its functions are called from a foreign thread, so every client call lives
// in NyxEsp_ClientPump (igBegin hook, client UI thread).

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <string>

#include "nyx_ui_imgui.h"
#include "nyx_esp.h"
#include "nyx_old_esp.h"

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
// Legacy: feeds the pump diagnostic only (the ESP itself now reads guest memory via the
// old brain in nyx_old_esp.cpp).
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
// ESP render entry. The old panel's whole ESP brain (VMM guest-memory reader +
// oldesp/oldesp_frame.inc) lives in nyx_old_esp.cpp and runs verbatim there.
// ============================================================================
void NyxEsp_Render(const NyxUiState& s)
{
    if (!NyxEsp_Active(s)) return;

    // keep g_gameHwnd fresh for NyxEsp_GameHwnd (overlay focus restore)
    UpdateGameRect();

    {
        static DWORD lastLog = 0;
        DWORD nowLog = GetTickCount();
        if (nowLog - lastLog >= 1000)
        {
            lastLog = nowLog;
            NyxLog("esp: draw (old brain) rect=%.0f,%.0f %.0fx%.0f",
                   g_rect.x, g_rect.y, g_rect.w, g_rect.h);
        }
    }

    NyxOldEsp_Run(s);
}
