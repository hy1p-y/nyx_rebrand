// NyxUi — in-game ESP renderer, old Nyx panel style.
//
// Everything drawn here reproduces the old (pre-rebuild) Nyx panel ESP:
//   * cornered box with glow: 2.0 px lines, corner length H*0.30 / V*0.35, 10 px shadow halo
//   * snapline 1.5 px from screen center-top (or mid/bottom) to the head
//   * skeleton 2.5 px + head circle (radius 2 * clamp(100/dist, .5, 1.5)), 18-bone layout
//   * info card: black 18 px bar (rounded 2), 3 px health strip with glow, 20 px health circle,
//     name in Noto Regular 16, distance in Poppins 18, "KNOCKED" in red above the card
//
// Data comes from the PARAXiT client's own state (same objects its ESP reads):
//   FUN_180001de3 -> GameData: +0x68 W, +0x6c H, +0x70 valid, +0x74 view-projection (16 f),
//                   +0xb8 local player, +0xc0/+0xc4/+0xc8 local pos
//   FUN_180005b91 -> entity dictionary -> val: +0x28 id, +0x2c hp, +0x2e alive, +0x2f dead,
//                   +0x30 knocked, +0x38..+0x10f 18 bone vec3s (0x38 + i*0xc)
// The client's own ESP draw is switched off by zeroing its per-ESP flags so the two
// renderers never overlap (NyxEsp_DisableParaxit).

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <tlhelp32.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>

#include "imgui.h"
#include "nyx_ui_imgui.h"
#include "nyx_esp.h"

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

// ---------------------------------------------------------------- colours / glow
static ImU32 Vec4U32(const ImVec4& c, float aMul = 1.0f)
{
    float a = c.w * aMul;
    if (a < 0.0f) a = 0.0f; else if (a > 1.0f) a = 1.0f;
    return IM_COL32((int)(c.x * 255.0f + 0.5f), (int)(c.y * 255.0f + 0.5f),
                    (int)(c.z * 255.0f + 0.5f), (int)(a * 255.0f + 0.5f));
}

static ImU32 WithAlpha(ImU32 c, int a)
{
    return (c & 0x00FFFFFFu) | ((ImU32)(a < 0 ? 0 : (a > 255 ? 255 : a)) << 24);
}

// Old panel rainbow: 0.5*(1+sin(2*pi*f*(t+off)+phase))
static ImU32 RgbColor(float off, float freq, int alpha)
{
    double t = ImGui::GetTime();
    float r = 0.5f * (1.0f + (float)std::sin(2.0 * 3.14159265358979 * freq * (t + off)));
    float g = 0.5f * (1.0f + (float)std::sin(2.0 * 3.14159265358979 * freq * (t + off) + 2.0 * 3.14159265358979 / 3.0));
    float b = 0.5f * (1.0f + (float)std::sin(2.0 * 3.14159265358979 * freq * (t + off) + 4.0 * 3.14159265358979 / 3.0));
    return IM_COL32((int)(r * 255.0f), (int)(g * 255.0f), (int)(b * 255.0f), alpha);
}

// Soft halo shaped like the old ImDrawList::AddShadowRect.
// (1.90.6 has no AddShadowRect, so we emulate the glow with expanding rounded strokes.)
static void GlowRect(ImDrawList* dl, ImVec2 mn, ImVec2 mx, ImU32 col, float thick,
                     ImVec2 off, float rounding)
{
    int a0 = (int)((col >> 24) & 0xFF);
    const int steps = 5;
    for (int i = steps; i >= 1; --i)
    {
        float t = (float)i / (float)steps;
        float grow = thick * 0.5f * t;
        int a = (int)(a0 * 0.35f * (1.0f - t) + a0 * 0.10f);
        ImU32 c = WithAlpha(col, a);
        dl->AddRect(ImVec2(mn.x - grow + off.x, mn.y - grow + off.y),
                    ImVec2(mx.x + grow + off.x, mx.y + grow + off.y),
                    c, rounding + grow, 0, thick * 0.35f);
    }
}

static void GlowCircle(ImDrawList* dl, ImVec2 center, float radius, ImU32 col, float thick)
{
    int a0 = (int)((col >> 24) & 0xFF);
    const int steps = 5;
    for (int i = steps; i >= 1; --i)
    {
        float t = (float)i / (float)steps;
        float grow = thick * 0.5f * t;
        int a = (int)(a0 * 0.35f * (1.0f - t) + a0 * 0.10f);
        dl->AddCircle(center, radius + grow, WithAlpha(col, a), 0, thick * 0.35f);
    }
}

// ---------------------------------------------------------------- old-panel drawing
// Old ESP skeleton is an 18-joint stick figure. The client stores the 18 joint vec3s at
// entity +0x38 + i*0xc; the link list below is the same limb topology the client's own
// skeleton draws (F_1804829b0), rendered in the old panel's style.
static const int kSkelLinks[][2] = {
    { 0, 12 }, { 12, 17 }, { 17, 15 }, { 15, 1 }, { 1, 11 },   // right arm
    { 0, 13 }, { 13, 16 }, { 16, 14 }, { 14, 9 },              // left arm
    { 2, 4 },  { 4, 7 },   { 7, 8 },                           // right leg
    { 4, 6 },  { 6, 9 },                                       // left leg
};

// Old cornered box (ESPBoxV2) — 2 px corner strokes + glow halo.
static void DrawOldBoxV2(ImDrawList* dl, float XBox, float YBox, float WBox, float HBox, ImU32 col)
{
    const float lineLengthH = WBox * 0.30f;
    const float lineLengthV = HBox * 0.35f;
    const float thickness   = 2.0f;
    const float shadowPad   = 2.0f;
    const float shadowThick = 10.0f;
    const ImVec2 shadowOffset(1.5f, 1.5f);

    auto HLine = [&](float x, float y, float len)
    {
        float yMin = y - (shadowPad + thickness) * 0.5f;
        float yMax = y + (shadowPad + thickness) * 0.5f;
        GlowRect(dl, ImVec2(x - shadowPad * 0.5f, yMin), ImVec2(x + len + shadowPad * 0.5f, yMax),
                 col, shadowThick, shadowOffset, 5.0f);
        dl->AddLine(ImVec2(x, y), ImVec2(x + len, y), col, thickness);
    };
    auto VLine = [&](float x, float y, float len)
    {
        float xMin = x - (shadowPad + thickness) * 0.5f;
        float xMax = x + (shadowPad + thickness) * 0.5f;
        GlowRect(dl, ImVec2(xMin, y - shadowPad * 0.5f), ImVec2(xMax, y + len + shadowPad * 0.5f),
                 col, shadowThick, shadowOffset, 5.0f);
        dl->AddLine(ImVec2(x, y), ImVec2(x, y + len), col, thickness);
    };

    HLine(XBox, YBox, lineLengthH);
    VLine(XBox, YBox, lineLengthV);
    HLine(XBox + WBox - lineLengthH, YBox, lineLengthH);
    VLine(XBox + WBox, YBox, lineLengthV);
    VLine(XBox, YBox + HBox - lineLengthV, lineLengthV);
    HLine(XBox, YBox + HBox, lineLengthH);
    VLine(XBox + WBox, YBox + HBox - lineLengthV, lineLengthV);
    HLine(XBox + WBox - lineLengthH, YBox + HBox, lineLengthH);
}

} // namespace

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
        }
    }

    const GameInfo& g = snap.g;
    const float sx = g_rect.w / (float)g.W;
    const float sy = g_rect.h / (float)g.H;

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->PushClipRect(ImVec2(g_rect.x, g_rect.y), ImVec2(g_rect.x + g_rect.w, g_rect.y + g_rect.h), true);

    const bool rgb = s.ESPRGB;
    const float rgbFreq = s.rgbSpeed > 0.0f ? s.rgbSpeed : 0.5f;

    const ImU32 kRed = IM_COL32(255, 0, 0, 255);

    ImFont* fName = s.espFontName ? s.espFontName : s.fontBody;
    ImFont* fDist = s.espFontDist ? s.espFontDist : s.fontSmall;

    for (int ei = 0; ei < snap.n; ++ei)
    {
        const BoneEnt& E = snap.ents[ei];

        // world -> screen for all 18 joints
        ImVec2 pt[kBoneCount];
        bool   ok[kBoneCount];
        float  minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
        int    okCount = 0;
        for (int i = 0; i < kBoneCount; ++i)
        {
            ImVec2 w = W2S(g.m, E.bone[i], g.W, g.H);
            pt[i] = ImVec2(g_rect.x + w.x * sx, g_rect.y + w.y * sy);
            ok[i] = (w.x > 0.0f && w.y > 0.0f);
            if (ok[i])
            {
                ++okCount;
                if (pt[i].x < minX) minX = pt[i].x;
                if (pt[i].y < minY) minY = pt[i].y;
                if (pt[i].x > maxX) maxX = pt[i].x;
                if (pt[i].y > maxY) maxY = pt[i].y;
            }
        }
        if (okCount < 2) continue;

        const float dx = E.bone[0][0] - g.lx, dy = E.bone[0][1] - g.ly, dz = E.bone[0][2] - g.lz;
        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
        if (!std::isfinite(dist) || dist < 1.5f || dist > 100.0f) continue;

        const ImVec2 head((minX + maxX) * 0.5f, minY);
        const float CornerHeight = maxY - minY;
        const float CornerWidth  = CornerHeight * 0.65f;
        if (CornerHeight < 4.0f) continue;

        // ---- box (old ESPBoxV2)
        if (s.ESPBox)
        {
            float XBox = head.x - CornerWidth * 0.5f;
            float YBox = head.y - 10.0f;
            float WBox = CornerWidth;
            float HBox = CornerHeight + 20.0f;
            ImU32 col = rgb ? RgbColor(0.0f, rgbFreq, 255)
                            : (E.knocked ? kRed : Vec4U32(s.ESPBoxColor));
            DrawOldBoxV2(dl, XBox, YBox, WBox, HBox, col);
        }

        // ---- snapline
        if (s.ESPLine)
        {
            ImVec2 start;
            switch (s.ESPLinePosition)
            {
            case 1:  start = ImVec2(g_rect.x + g_rect.w * 0.5f, g_rect.y + g_rect.h * 0.5f); break;
            case 2:  start = ImVec2(g_rect.x + g_rect.w * 0.5f, g_rect.y + g_rect.h - 20.0f); break;
            default: start = ImVec2(g_rect.x + g_rect.w * 0.5f, g_rect.y + 33.0f); break;
            }
            ImU32 col = rgb ? RgbColor(0.0f, rgbFreq, 255)
                            : (E.knocked ? kRed : Vec4U32(s.ESPLineColor));
            dl->AddLine(start, head, col, 1.5f); // old EsplineWidth default 1.5
        }

        // ---- skeleton (old ESPBones)
        if (s.ESPSkeleton && dist > 1.0f && ok[0])
        {
            const float boneThickness = 2.5f;
            for (const auto& L : kSkelLinks)
            {
                if (!ok[L[0]] || !ok[L[1]]) continue;
                ImU32 col = E.knocked ? kRed
                           : (rgb ? RgbColor(0.1f + 0.1f * (float)L[1], rgbFreq, 255)
                                  : Vec4U32(s.ESPSkeletonColor));
                dl->AddLine(pt[L[0]], pt[L[1]], col, boneThickness);
            }
            float distFactor = 100.0f / dist;
            if (distFactor < 0.5f) distFactor = 0.5f; else if (distFactor > 1.5f) distFactor = 1.5f;
            float circleSize = 2.0f * distFactor;
            ImU32 hcol = E.knocked ? kRed
                       : (rgb ? RgbColor(0.1f, rgbFreq, 255) : Vec4U32(s.ESPSkeletonColor));
            dl->AddCircle(head, circleSize, hcol, 0, boneThickness);
        }

        // ---- info card (old ESPInfo): bar + hp strip + hp circle + name + distance + KNOCKED
        if (s.ESPInformation || s.ESPName || s.ESPHealth || s.espdistance)
        {
            const char* nm = "[BOT]";
            char distBuf[32];
            std::snprintf(distBuf, sizeof(distBuf), "%dm", (int)dist);

            const ImVec2 nameSz = fName->CalcTextSizeA(fName->FontSize, FLT_MAX, 0.0f, nm);
            const ImVec2 distSz = fDist->CalcTextSizeA(fDist->FontSize, FLT_MAX, 0.0f, distBuf);

            const float circleDiameter = 20.0f;
            const float paddingLeft = 10.0f;
            const float paddingRight = 25.0f;
            const float distanceRightMargin = 5.0f;
            const float barHeight = 3.0f;
            const float bgHeight = 18.0f;

            const float barWidth = circleDiameter + paddingLeft + nameSz.x + paddingRight +
                                   distSz.x + distanceRightMargin;
            const float barX = head.x - barWidth * 0.5f;
            const float barY = head.y - bgHeight - 4.0f;

            float hpPct = 1.0f;
            if (E.hp >= 0 && E.hp < 1000)
                hpPct = (E.hp < 231) ? (E.hp / 200.0f) : (E.hp / 500.0f);
            if (hpPct < 0.0f) hpPct = 0.0f; else if (hpPct > 1.0f) hpPct = 1.0f;
            const float filledWidth = barWidth * hpPct;

            // red -> health colour lerp
            const float r = 1.0f + (s.ESPHealthColor.x - 1.0f) * hpPct;
            const float gg = 0.0f + s.ESPHealthColor.y * hpPct;
            const float b = 0.0f + s.ESPHealthColor.z * hpPct;
            const ImU32 hpCol = IM_COL32((int)(r * 255.0f), (int)(gg * 255.0f), (int)(b * 255.0f), 255);

            dl->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + barWidth, barY + bgHeight),
                              IM_COL32(0, 0, 0, 192), 2.0f);

            GlowRect(dl, ImVec2(barX, barY), ImVec2(barX + filledWidth, barY + barHeight),
                     hpCol, 20.0f, ImVec2(0, 0), 5.0f);
            dl->AddRectFilled(ImVec2(barX, barY), ImVec2(barX + filledWidth, barY + barHeight),
                              hpCol, 2.0f);

            const ImVec2 circleCenter(barX + 9.0f, barY + bgHeight * 0.5f + 1.5f);
            const float circleR = (bgHeight - barHeight) * 0.5f - 2.0f;
            dl->AddCircleFilled(circleCenter, circleR, hpCol);
            GlowCircle(dl, circleCenter, circleR, hpCol, 30.0f);

            const float textX = barX + circleDiameter + paddingLeft;
            const float textY = barY + (bgHeight - nameSz.y) * 0.5f + 3.0f;
            ImU32 nameCol = rgb ? RgbColor(0.3f, rgbFreq, 255) : Vec4U32(s.ESPNameColor);
            dl->AddText(fName, fName->FontSize, ImVec2(textX, textY - 2.0f), nameCol, nm);

            const ImVec2 distPos(barX + barWidth - distSz.x - distanceRightMargin, barY + 3.0f);
            ImU32 distCol = rgb ? RgbColor(0.3f, rgbFreq, 255) : Vec4U32(s.ESPNameColor);
            dl->AddText(fDist, fDist->FontSize, distPos, distCol, distBuf);

            if (E.knocked)
            {
                const char* ks = "KNOCKED";
                const ImVec2 ksz = fDist->CalcTextSizeA(fDist->FontSize, FLT_MAX, 0.0f, ks);
                dl->AddText(fDist, fDist->FontSize,
                            ImVec2(head.x - ksz.x * 0.5f, barY - ksz.y - 1.0f),
                            IM_COL32(255, 70, 70, 255), ks);
            }
        }
    }

    dl->PopClipRect();
}
