#pragma once
#include <Windows.h>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <cstdarg>
#include <atomic>
#include <string>
#include <vector>
#include <algorithm>
#include "aim_cfg.h"
#include "aim_types.h"
#include "bs_parse.h"
#include "aim_ctrl.h"
#include "aim_axisctrl.h"
#include "aim_tick.h"
#include "aim_deadbeat.h"
#include "aim_pred.h"
#include "aim_hostctl.h"
#include "../aim_math.h"

// Host-side log/trace adapters. NyxAimVLog is implemented in nyx_aim_readonly.cpp and
// forwards formatted lines to the shared NyxLog. FFTrace is intentionally a no-op here:
// the old per-tick trace flood is not wanted in the new overlay log.
void NyxAimVLog(const char* fmt, va_list ap);
inline void FFLog(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    NyxAimVLog(fmt, ap);
    va_end(ap);
}
inline bool FFLogEnabled() { return true; }
inline void FFTrace(const char* fmt, ...) { (void)fmt; }

// Stubs for the old guest-memory law-6 pivot (AimVelLaw=6 is not used by this build).
struct Vector3 { float X = 0.0f, Y = 0.0f, Z = 0.0f; };
inline bool ReadZStrict(uintptr_t, uintptr_t&) { return false; }
inline bool GetNodePosition(uintptr_t, Vector3&) { return false; }
constexpr uintptr_t Head = 0;

// Mode 5 (input): the aim correction is delivered as HOST MOUSE STROKES through the
// Interception kernel filter driver (github.com/oblitum/Interception v1.0.1).
//
//   our process --interception_send()--> \Device\Interception10 (mouse class filter)
//     --> mouclass --> BlueStacks RawInput (real device handle, no LLMHF_INJECTED)
//     --> F1 "Pan" look control --> guest touch --> camera
//
// At the Windows input stack the stroke is indistinguishable from a physical mouse
// move: real RawInput device, no injected flag, no extra .so, no guest memory write,
// no touch protocol, no adb. The camera only ever changes because the OS mouse moved
// (the FFANTI rail: "camera rotated without input" is never triggered).
//
// NO FILTER IS SET: only the driver's send side (interception_send) is used. The user's
// own mouse keeps working untouched, nothing is ever blocked or forwarded, and there is
// no receive thread that could crash and freeze the pointer.
//
// F1 GATE: mode 5 only emits while BlueStacks look mode ("F1 Aim, pan and shoot") is on
// (foreground window is our emulator AND CURSOR_SHOWING cleared). With F1 off nothing is
// ever sent, so ordinary clicking / UI / cursor movement and manual look are untouched.
//
// FEEDBACK (v13): the control loop reads the fresh camera quaternion (0x440, cur[4]);
// the view-projection matrix (Frame::view) lags it by one frame and is kept only for
// viewOk/camPos and as fallback. ONE correction in flight at a time, resolved on the
// fresh quat; never two strokes computed from the same stale readback.
//
// SELF-CALIBRATION (v2, see aim/aim_ctrl.h): BlueStacks settings are read from disk
// (aim/bs_parse.h -> Pan Sensitivity, SensitivityRatioY, MouseAcceleration) and seed
// the calibration pulse sizes and the Y-axis prior. The camera is then measured in-game
// while NOT firing: pulse X -> first visible response tick = latency -> settle ->
// gain+sign -> undo -> pulse Y (flipped if a pitch limit swallows it) -> gain+sign ->
// undo -> persist AimPxPerDeg / AimPxPerDegP / AimDirX / AimDirY / AimLatTicks /
// AimCalibVer=2. A later BlueStacks sensitivity change rescales the stored gains
// analytically (counts/deg is proportional to 1/Sensitivity).
namespace aimx {

inline HWND  PlayerWnd = nullptr;
inline DWORD LastFind  = 0;
inline DWORD LastLogAt = 0;
inline DWORD LastIdleLog = 0;
inline unsigned Emits  = 0;
inline std::atomic<bool> g_inputCalDirty{false};

struct FindCtx { LONG area; HWND wnd; };

inline BOOL CALLBACK EnumPlayerProc(HWND h, LPARAM lp) {
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h)) return TRUE;
    wchar_t cls[128] = {}; GetClassNameW(h, cls, 128);
    if (wcsncmp(cls, L"Qt", 2) != 0) return TRUE;          // HD-Player main window: Qt672QWindowIcon
    RECT r{}; GetClientRect(h, &r);
    LONG a = (r.right - r.left) * (r.bottom - r.top);
    FindCtx* ctx = (FindCtx*)lp;
    if (a > ctx->area) { ctx->area = a; ctx->wnd = h; }
    return TRUE;
}

inline void UpdateWnd() {
    DWORD now = GetTickCount();
    if (PlayerWnd && IsWindow(PlayerWnd)) { LastFind = now; return; }   // keep the cached window
    if (now - LastFind < 1000) return;                                  // re-scan at most 1/s while not found
    FindCtx ctx{ 0, nullptr };
    EnumWindows(EnumPlayerProc, (LPARAM)&ctx);
    PlayerWnd = ctx.wnd; LastFind = now;
    if (PlayerWnd) {
        RECT r{}; GetClientRect(PlayerWnd, &r);
        FFLog("aim+ input: host window %p client=%ldx%ld", (void*)PlayerWnd, r.right - r.left, r.bottom - r.top);
    }
}

// F1 look mode detector. True only while our emulator window owns the foreground (it
// or a child/owner root) AND the OS cursor is hidden (CURSOR_SHOWING cleared) - which
// is exactly the state BlueStacks enters with F1 "Aim, pan and shoot".
inline bool LookActive(int* fgOut, int* visOut, POINT* posOut) {
    int fg = 0, vis = -1; POINT p{};
    HWND fgw = GetForegroundWindow();
    if (fgw && PlayerWnd) {
        HWND fr = GetAncestor(fgw, GA_ROOT), pr = GetAncestor(PlayerWnd, GA_ROOT);
        fg = (fgw == PlayerWnd || fr == PlayerWnd || (pr && fr == pr)) ? 1 : 0;
    }
    CURSORINFO ci{}; ci.cbSize = sizeof(ci);
    if (GetCursorInfo(&ci)) { vis = (ci.flags & CURSOR_SHOWING) ? 1 : 0; p = ci.ptScreenPos; }
    if (fgOut) *fgOut = fg; if (visOut) *visOut = vis; if (posOut) *posOut = p;
    return fg == 1 && vis == 0;
}

// Camera forward from the view-projection matrix (column-major floats, clip = M * [X Y Z 1]).
// clip.x row = (v0,v4,v8,v12), clip.y row = (v1,v5,v9,v13), clip.w row = (v3,v7,v11,v15).
// Any world direction orthogonal to the x and y clip rows is the view axis; the sign is
// fixed so clip.w grows along it (points in front of the camera have w > 0).
inline bool CamFwdVP(const float* v, float out[3]) {
    if (!v) return false;
    const float* rw = &v[3];   // w row: v[3], v[7], v[11]
    float ax = v[0], ay = v[4], az = v[8];
    float bx = v[1], by = v[5], bz = v[9];
    float d[3] = { ay*bz - az*by, az*bx - ax*bz, ax*by - ay*bx };
    float len = std::sqrt(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
    if (!(len > 1e-6f)) return false;
    for (int i = 0; i < 3; ++i) d[i] /= len;
    float wdot = rw[0]*d[0] + rw[4]*d[1] + rw[8]*d[2];
    if (wdot < 0.0f) { d[0] = -d[0]; d[1] = -d[1]; d[2] = -d[2]; }
    out[0] = d[0]; out[1] = d[1]; out[2] = d[2];
    return true;
}

inline bool CamYawPitch(const float* view, const float cur[4], float& yawDeg, float& pitchDeg) {
    float f[3];
    if (CamFwdVP(view, f)) { aimmath::ForwardToYawPitch(f[0], f[1], f[2], yawDeg, pitchDeg); return true; }
    // fallback: 0x440 quaternion (only if the view matrix is missing)
    if (cur) {
        float fx = 2.0f*(cur[0]*cur[2] + cur[3]*cur[1]);
        float fy = 2.0f*(cur[1]*cur[2] - cur[3]*cur[0]);
        float fz = 1.0f - 2.0f*(cur[0]*cur[0] + cur[1]*cur[1]);
        aimmath::ForwardToYawPitch(fx, fy, fz, yawDeg, pitchDeg);
        return false;
    }
    return false;
}

// ============================ Interception mouse driver ============================
// Minimal ABI of library/interception.h v1.0.1, resolved from interception.dll that
// ships next to dllpanel.dll (no import lib, no header dependency).
inline const int MX_MAX_DEVICE = 20;
inline const int MX_MOUSE0     = 11;        // INTERCEPTION_MOUSE(0) = INTERCEPTION_MAX_KEYBOARD + 0 + 1

struct MxStroke { unsigned short state, flags; short rolling; int x, y; unsigned int information; };
inline const unsigned MX_SELF_INFO = 0x4E595841u;   // "NYXA" tag on our own strokes

struct MxApi {
    HMODULE dll = nullptr;
    void*  (*createCtx)() = nullptr;
    void   (*destroyCtx)(void*) = nullptr;
    int    (*send)(void*, int, const void*, unsigned int) = nullptr;
    int    (*receive)(void*, int, void*, unsigned int) = nullptr;
    int    (*wait)(void*) = nullptr;
    // Interception 1.0.1 filter API: set_filter(context, PREDICATE, filter) - the 2nd
    // argument is a function pointer (interception_is_mouse), NOT a device number.
    int    (*setFilter)(void*, int(*)(int), unsigned short) = nullptr;
    int    (*isMouse)(int) = nullptr;
    unsigned short (*getFilter)(void*, int) = nullptr;
    bool   ok = false;
};
inline MxApi  MxA;
inline void*  MxCtx = nullptr;
inline int    MxDev = MX_MOUSE0;
inline DWORD  MxTryAt = 0;
inline unsigned MxSentOk = 0, MxSentFail = 0;
inline DWORD  MxLastFailLog = 0;

inline std::string MxDir() {
    char mod[MAX_PATH] = {}; HMODULE hm = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            (LPCSTR)&MxDir, &hm)) return std::string();
    if (!GetModuleFileNameA(hm, mod, MAX_PATH)) return std::string();
    std::string s(mod); size_t sl = s.find_last_of("\\/");
    return sl == std::string::npos ? std::string() : s.substr(0, sl + 1);
}

// Load interception.dll once, create one context (kept for the process lifetime), pick
// the first mouse device that accepts a zero-length probe stroke (moves nothing).
inline bool MxInit() {
    static bool logged = false;
    if (!MxA.dll) {
        std::string path = MxDir() + "interception.dll";
        MxA.dll = LoadLibraryA(path.c_str());
        if (!MxA.dll) {
            if (!logged) { logged = true; FFLog("aim+ mx: cannot load %s (err=%lu)", path.c_str(), GetLastError()); }
            return false;
        }
        MxA.createCtx  = (void*(*)())GetProcAddress(MxA.dll, "interception_create_context");
        MxA.destroyCtx = (void(*)(void*))GetProcAddress(MxA.dll, "interception_destroy_context");
        MxA.send       = (int(*)(void*, int, const void*, unsigned int))GetProcAddress(MxA.dll, "interception_send");
        MxA.receive    = (int(*)(void*, int, void*, unsigned int))GetProcAddress(MxA.dll, "interception_receive");
        MxA.wait       = (int(*)(void*))GetProcAddress(MxA.dll, "interception_wait");
        MxA.setFilter  = (int(*)(void*, int(*)(int), unsigned short))GetProcAddress(MxA.dll, "interception_set_filter");
        MxA.isMouse    = (int(*)(int))GetProcAddress(MxA.dll, "interception_is_mouse");
        MxA.getFilter  = (unsigned short(*)(void*, int))GetProcAddress(MxA.dll, "interception_get_filter");
        if (!MxA.createCtx || !MxA.send) {
            if (!logged) { logged = true; FFLog("aim+ mx: interception.dll exports missing"); }
            return false;
        }
    }
    if (!MxCtx) {
        MxCtx = MxA.createCtx();
        if (!MxCtx) {
            if (!logged) { logged = true; FFLog("aim+ mx: interception_create_context failed"); }
            return false;
        }
    }
    for (int d = MX_MOUSE0; d <= MX_MAX_DEVICE; ++d) {
        MxStroke z{};
        if (MxA.send(MxCtx, d, &z, 1) > 0) {
            MxDev = d;
            FFLog("aim+ mx ready: device=%d ctx=%p", MxDev, MxCtx);
            return true;
        }
    }
    if (!logged) { logged = true; FFLog("aim+ mx: no live Interception mouse device (driver not loaded / reboot pending)"); }
    return false;
}

inline bool MxEnsure(DWORD now) {
    if (MxA.ok) return true;
    if (MxTryAt && (DWORD)(now - MxTryAt) < 1000) return false;
    MxTryAt = now ? now : 1;
    MxA.ok = MxInit();
    return MxA.ok;
}

// Relative stroke: x/y are mouse counts; flags 0 = MOUSE_MOVE_RELATIVE, state 0 = no button.
inline bool MxSend(int dx, int dy) {
    if (!MxA.ok || !MxCtx) return false;
    if (dx == 0 && dy == 0) return true;
    if (dx > 32767) dx = 32767; if (dx < -32767) dx = -32767;
    if (dy > 32767) dy = 32767; if (dy < -32767) dy = -32767;
    MxStroke s{}; s.x = dx; s.y = dy; s.information = MX_SELF_INFO;
    if (MxA.send(MxCtx, MxDev, &s, 1) > 0) { ++MxSentOk; ++Emits; return true; }
    ++MxSentFail;
    DWORD now = GetTickCount();
    if (now - MxLastFailLog >= 1000) {
        MxLastFailLog = now;
        FFLog("aim+ mx send FAILED dx=%d dy=%d dev=%d ok=%u fail=%u", dx, dy, MxDev, MxSentOk, MxSentFail);
    }
    return false;
}

// ---- v9: physical mouse suppression while locked --------------------------------------
// A second Interception context sets INTERCEPTION_FILTER_MOUSE_MOVE (0x0001) on every
// mouse device. Movement strokes come to the filter thread: with a target locked
// (g_mxDrop = 1) they are swallowed, otherwise forwarded untouched. Buttons and wheel
// are NOT in the filter mask, so fire / ADS / everything else pass straight through.
// Our own aim strokes DO come back through this filter (v10 log: 5 dropped -> camera
// frozen); they are tagged MX_SELF_INFO and forwarded. v15: an unanswered-stroke stretch
// no longer latches the filter off (v14 log line 748 froze the camera 300 ms during a
// round transition and permanently re-enabled the user's hand for the rest of the run;
// the 120 ms ping TTL already hands the mouse back whenever steering stops).
inline volatile LONG g_mxDrop = 0;
inline volatile LONG g_mxDropAt = 0;          // tick of the last "locked" ping - drop expires in 120 ms
inline void*  MxFCtx = nullptr;
inline HANDLE MxFThr = nullptr;
inline bool   MxFStarted = false, g_mxFilterOn = false;
inline unsigned MxDropCnt = 0;
// Interception 1.0.1 masks: 0x0001 = LEFT_BUTTON_DOWN, 0x1000 = MOUSE_MOVE !
// (v9 first shipped 0x0001 -> it captured left clicks: the mouse could not click anywhere.)
static const unsigned short MX_FILTER_MOVE = 0x1000;

inline DWORD WINAPI MxFilterProc(LPVOID) {
    for (;;) {
        int dev = (MxA.wait && MxFCtx) ? MxA.wait(MxFCtx) : 0;
        if (dev <= 0) { Sleep(1); continue; }
        MxStroke st{};
        if (MxA.receive(MxFCtx, dev, &st, 1) > 0) {
            // v11: our own aim strokes carry MX_SELF_INFO in ExtraInformation and loop
            // back through this filter (v10: the filter dropped them while dropping ->
            // camera froze and the watchdog killed the filter). Always forward self strokes.
            // v12: MouseStroke.state carries the HELD button bits (fire = LMB, ADS = RMB),
            // so the v11 `state == 0` test never matched while firing and the user's hand
            // movement passed straight through into the camera. This filter's mask is
            // MOUSE_MOVE only, so every packet here is a movement stroke: zero its x/y
            // while the lock is actively pinging (TTL keeps a stalled loop from freezing
            // the hand), and forward the rest untouched.
            bool self = (st.information == MX_SELF_INFO);
            if (!self && g_mxDrop != 0 && (st.x || st.y) &&
                (DWORD)(GetTickCount() - (DWORD)g_mxDropAt) < 120) {
                st.x = 0; st.y = 0; ++MxDropCnt;
            }
            MxA.send(MxFCtx, dev, &st, 1);                  // pass the move on
        }
    }
    return 0;
}

// Mouse-move filter (physical hand suppression while locked) disabled for the first
// host-input build: send-only strokes keep the user's mouse stream untouched and avoid
// any wedge risk in the Interception filter. Keep the hooks as no-ops so the ported
// controller/calibration code stays unchanged.
inline void MxFilterStart() {}
inline void MxFilterEnable(bool) {}

inline void MxFilterSet(bool drop) {
    g_mxDrop = drop ? 1 : 0;
    if (drop) g_mxDropAt = (LONG)GetTickCount();
}

inline void InputIdle(int fg, int vis, const POINT& p, const char* why) {
    DWORD now = GetTickCount();
    if (now - LastIdleLog < 1500) return;
    LastIdleLog = now;
    FFLog("aim+ input idle (%s) fg=%d vis=%d cur=%ld,%ld emits=%u", why, fg, vis, p.x, p.y, Emits);
    Emits = 0;
}

// ---- v2 self-calibration + BlueStacks settings glue (brain in aim/aim_ctrl.h) ----
inline aimctrl::Calib  Cal;
inline bool            CalStarted = false;
inline DWORD           CalRetryAt = 0;
inline uint32_t        CalLastGen = 0;

inline bool CalRunning() {
    return CalStarted && Cal.ph != aimctrl::Calib::Done && Cal.ph != aimctrl::Calib::Fail;
}

inline void CalCancel() {
    if (!CalRunning()) { CalStarted = false; return; }
    if (Cal.ph == aimctrl::Calib::XGo || Cal.ph == aimctrl::Calib::XSettle) MxSend(-Cal.pulseX, 0);
    if (Cal.ph == aimctrl::Calib::YGo || Cal.ph == aimctrl::Calib::YSettle) MxSend(0, -Cal.pulseY);
    Cal = aimctrl::Calib{};
    CalStarted = false;
    CalRetryAt = GetTickCount() + 300;
}

// BlueStacks keymap file for the Free Fire package: the SELECTED scheme's Pan control is
// the only thing that turns Interception mouse counts into degrees (Sensitivity = X,
// SensitivityRatioY = Y/X). Read fresh from disk, cached on file stamp.
inline std::string BssRoot() {
    char pd[MAX_PATH] = {};
    if (!GetEnvironmentVariableA("ProgramData", pd, MAX_PATH)) return std::string();
    std::string a = std::string(pd) + "\\BlueStacks_nxt";
    std::string k = a + "\\Engine\\UserData\\InputMapper\\UserFiles\\com.dts.freefireth.cfg";
    if (GetFileAttributesA(k.c_str()) != INVALID_FILE_ATTRIBUTES) return a;
    return std::string(pd) + "\\BlueStacks_msi5";
}

inline std::string BssKeymapPath() {
    return BssRoot() + "\\Engine\\UserData\\InputMapper\\UserFiles\\com.dts.freefireth.cfg";
}

inline int BssMetaStamp() {
    std::string k = BssKeymapPath();
    uint64_t a = FileStamp(k.c_str());
    uint64_t b = FileStamp((BssRoot() + "\\bluestacks.conf").c_str());
    return (int)(((a >> 20) ^ (b >> 7)) & 0x7FFFFFFF);
}

inline bool BssMeta(float& sens, float& ratioY, bool& accel, char* schemeOut, size_t n) {
    std::string js;
    if (!bsx::ReadAll(BssKeymapPath().c_str(), js)) return false;
    bsx::Pan p = bsx::ParseKeymapJson(js);
    if (!p.found || !(p.sens > 0.05f)) return false;
    sens = p.sens;
    ratioY = p.ratioY >= 0.1f ? p.ratioY : 0.7407407f;
    accel = p.mouseAccel;
    if (schemeOut && n) strncpy_s(schemeOut, n, p.schemeName.c_str(), _TRUNCATE);
    return true;
}

inline bool BsMetaCached(float& sens, float& ratioY) {
    static std::string lastPath;
    static int   stamp = 0;
    static float sSens = 0.0f, sRatio = 0.0f;
    static bool  sOk = false;
    std::string kp = BssKeymapPath();
    int st = BssMetaStamp();
    if (st != stamp || lastPath != kp) {
        stamp = st; lastPath = kp; sOk = false;
        bool accel = false; char scheme[64] = {};
        sOk = BssMeta(sSens, sRatio, accel, scheme, sizeof(scheme));
        if (sOk) FFLog("aim+ mx BS: scheme=%s sens=%.3f ratioY=%.4f accel=%d", scheme, sSens, sRatio, accel ? 1 : 0);
    }
    if (sOk) { sens = sSens; ratioY = sRatio; }
    return sOk;
}

// BlueStacks sensitivity changed after a calibration: counts/deg is proportional to
// 1/Sensitivity on both axes, and pitch counts/deg additionally to 1/SensitivityRatioY.
inline void BsSensRescale(Cfg& g, float sensNew, float ratioNew) {
    if (!(sensNew > 0.05f)) return;
    if (!(g.sensCal > 0.0f)) { g.sensCal = sensNew; g.ratioCal = ratioNew; return; }  // first run: record only
    float k = g.sensCal / sensNew;
    if (std::fabs(k - 1.0f) > 0.004f && g.pxPerDeg > 0.3f) {
        g.pxPerDeg  *= k;
        g.pxPerDegP *= k;
        FFLog("aim+ mx BS sens %.3f->%.3f: gains x%.4f -> %.2f/%.2f", g.sensCal, sensNew, k, g.pxPerDeg, g.pxPerDegP);
    }
    if (g.ratioCal > 0.05f && ratioNew > 0.05f) {
        float r = g.ratioCal / ratioNew;
        if (std::fabs(r - 1.0f) > 0.004f && g.pxPerDegP > 0.3f) {
            g.pxPerDegP *= r;
            FFLog("aim+ mx BS ratioY %.4f->%.4f: pitch gain x%.4f -> %.2f", g.ratioCal, ratioNew, r, g.pxPerDegP);
        }
    }
    g.sensCal = sensNew; g.ratioCal = ratioNew;
}

// Deterministic self-calibration. Runs on the worker key-up path (LMB released, F1 look
// mode on) once per new rendered frame. BlueStacks values seed pulse sizes + Y prior;
// the camera itself is the oracle for gain, sign and latency. Undoes its own pulses.
inline void InputCalib(const float view[16], const float cur[4]) {
    Cfg& g = Get();
    if (g.mode != 5 || (g.calib == 1 && g.calibVer >= 3)) { if (CalStarted) CalCancel(); return; }
    UpdateWnd(); if (!PlayerWnd) return;
    int fg = 0, vis = -1; POINT pt{};
    bool lookOn = LookActive(&fg, &vis, &pt);
    float cy = 0.0f, cp = 0.0f;
    bool okView = CamYawPitch(view, cur, cy, cp);
    DWORD now = GetTickCount();
    if (CalStarted && !lookOn) { FFLog("aim+ mx CAL canceled: F1 look mode off (phase %d)", (int)Cal.ph); CalCancel(); return; }
    if (!lookOn || !okView) return;
    if (GetAsyncKeyState(VK_LBUTTON) & 0x8000) {
        if (CalStarted) { FFLog("aim+ mx CAL canceled: fire held (phase %d)", (int)Cal.ph); CalCancel(); }
        return;
    }
    if (!MxEnsure(now)) { InputIdle(fg, vis, pt, "calib: waiting for interception driver"); return; }
    // v20: keep the hand's mouse swallowed while the calibration pulses run. v18 ran
    // with the filter OFF and the live residual was -57.9/+6.7 deg (the hand turned the
    // camera between pulse and undo); the pulses are self-tagged so they pass the filter.
    MxFilterStart();
    MxFilterSet(true);
    MxFilterEnable(true);

    float bSens = 0.0f, bRatio = 0.0f;
    bool bsOk = BsMetaCached(bSens, bRatio);

    if (!CalStarted) {
        if ((LONG)(now - CalRetryAt) < 0) return;
        Cal = aimctrl::Calib{};
        CalStarted = true; CalLastGen = 0;
        FFLog("aim+ mx CAL v3 start: bs=%d sens=%.3f ratioY=%.4f prior=%.2f yaw=%.2f pitch=%.2f",
              bsOk ? 1 : 0, bSens, bRatio, g.pxPerDeg, cy, cp);
    }
    if (!CalRunning()) return;

    aimctrl::CalibCfg cfg;
    cfg.priorGainYaw = (g.calib == 1 && g.pxPerDeg >= 1.0f) ? g.pxPerDeg : 10.0f;
    cfg.ratioY = bsOk ? bRatio : 0.7407407f;

    aimctrl::Calib::Phase prevPh = Cal.ph;
    aimctrl::CalibOut o = aimctrl::CalibStep(Cal, cfg, cy, cp);
    if (o.dx || o.dy) MxSend(o.dx, o.dy);

    if (Cal.ph == aimctrl::Calib::Done) {
        g.pxPerDeg = Cal.res.gainYaw; g.pxPerDegP = Cal.res.gainPitch;
        g.dirX = Cal.res.dirX; g.dirY = Cal.res.dirY;
        g.latTicks = Cal.res.latTicks;
        g.calib = 1; g.calibVer = 3;
        if (bsOk) { g.sensCal = bSens; g.ratioCal = bRatio; }
        g_inputCalDirty.store(true);
        float ratio = Cal.res.gainPitch > 0.05f ? Cal.res.gainYaw / Cal.res.gainPitch : 0.0f;
        float pred  = bsOk ? 1.0f / bRatio : 0.0f;
        FFLog("aim+ mx CAL OK countPerDeg=%.2f pitch=%.2f dir=%d/%d lat=%d resid=%.2f/%.2f ratio=%.3f",
              g.pxPerDeg, g.pxPerDegP, g.dirX, g.dirY, g.latTicks, Cal.res.residYaw, Cal.res.residPitch, ratio);
        FFLog("aim+ mx CAL check: measuredRatioY=%.4f bsPredicted=%.4f %s",
              g.pxPerDegP > 0.05f ? g.pxPerDeg / g.pxPerDegP : 0.0f, pred,
              (pred > 0.0f && std::fabs((g.pxPerDegP / g.pxPerDeg) * bRatio - 1.0f) <= 0.12f) ? "OK" : "WARN");
        CalStarted = false;
        return;
    }
    if (Cal.ph == aimctrl::Calib::Fail) {
        FFLog("aim+ mx CAL FAILED at phase %d: xTries=%d yTries=%d yaw=%.2f pitch=%.2f fg=%d vis=%d",
              (int)prevPh, Cal.triesX, Cal.triesY, cy, cp, fg, vis);
        CalStarted = false;
        CalRetryAt = now + 1000;
    }
}

// ---- v37 episode score: one SCORE line per lock (see aimctrl::EpScore) -----------------
inline aimctrl::EpScore g_ep;
inline void EpFlush(aimctrl::EpScore& s, const char* why) {
    if (!s.active) return;
    FFTrace("aim+ mx SCORE ep=%d ent=%llX why=%s dur=%lu n=%d e0=%.2f,%.2f settle=%d st_n=%d st_mae=%.3f mv_n=%d mv_mae=%.3f tr_y=%.3f tr_p=%.3f tr_n=%d,%d nst=%d rev=%d",
            s.id, (unsigned long long)s.ent, why, s.DurMs(), s.n, s.e0y, s.e0p, s.SettleMs(),
            s.nSt, s.nSt ? s.sumSt / s.nSt : 0.0, s.nMv, s.nMv ? s.sumMv / s.nMv : 0.0,
            s.nTy ? s.sumTy / s.nTy : 0.0, s.nTp ? s.sumTp / s.nTp : 0.0, s.nTy, s.nTp, s.nStrokes, s.nRev);
    s.active = false;
}

// v20: set whenever the aim loop lets go (key up / no target). InputTick consumes it to
// drop the pending stroke and camera history; v19 kept a stale `awaiting` across the
// release window, so the next target resolved it against hand-moved camera motion.
inline volatile LONG g_inputReset = 0;

// Mode 5 has nothing to lift: relative strokes leave no button or contact pressed and
// the user's own mouse stream is never intercepted. Interface kept for the worker.
inline void InputRelease() {
    Cfg& g = Get();
    if (CalRunning()) {                                         // v20: keep the hand swallowed while calibrating
        MxFilterSet(true); MxFilterEnable(true);
        return;
    }
    EpFlush(g_ep, "release");                                   // v37: close the score episode
    MxFilterSet(false);                                         // hand back the user's mouse
    MxFilterEnable(false);                                      // and remove the filter from the driver
    g_inputReset = 1;
    if (g.mode == 5 && !MxA.ok) MxEnsure(GetTickCount());  // bring the driver up in the background
}

// ---- mode 5 head lock v6: v5 loop + per-axis integral + quat readback logging --------
// v5 log (535 trace lines, training dummies) - yaw tracking is fine: lead saturates at
// 2.0 deg on a ~22 deg/s strafe and the true gap stays ~0.4 deg. Pitch is the whole
// story: the pitch error ep (ForwardToYawPitch: positive pitch = looking DOWN) is
// negative almost all session - median -0.84 deg, only 46/535 lines within 0.15 deg -
// while the loop pushes sy = -3..-5 counts every tick and the camera still drifts
// ~+0.37 deg/tick further down. Something active while firing (recoil kick / torso
// aim-assist) drags the aim down; the P loop settles 0.8-1.0 deg LOW = chest, and when
// the burst ends the loop recovers to the head for a moment (locked=1) until the next
// burst. That is exactly "locks on body, briefly reaches the head".
// v6 adds a slow per-axis integral (smoothed error, ki 5/s, i-term capped +-2 deg, reset
// on entity switch) so a persistent push is cancelled and the aim stays on the head
// while firing. Also logs the 0x440 quaternion yaw/pitch beside the view-matrix
// readback and the LMB state, to settle which readback the shots follow.
// v10: per-axis math moved to aimctrl::AxisStep (pure, unit-tested). The v9 stale-error
// integrator (KI=5, cap +-0.8 deg/tick) and the residual count accumulator caused the
// left/right shake: in a trace at t=14625 locked=1 (ey=0.02) the old integral alone
// commanded a -1 stroke, kicking the camera off the head; the loop then chased it back.
// v13: feedback is the FRESH camera quaternion (qy,qp); the view matrix lags it by one
// frame (v12 log: 486/492 frame changes had view == previous frame's quat). v12 steered
// and gated on the stale view, so the gate resolved on the view's catch-up frame and
// fired the next stroke while the previous one was still landing, and AxisLearn ran
// away (G 8->14/21) into +-10 deg swings. The history now stores the required aim
// angles (yaw unwrapped, pitch) and fits their deg/s slope: the lead then covers the
// target's motion AND the player's own translation, which the old world-space head
// velocity ignored (a fast mover kept a ~4 deg steady lag).
// 24 slots; the rate fit uses the newest <=80 ms at tau 20 ms (v35: 80 ms at a 4 ms tick
// is 20 samples, the old 12-slot ring truncated the window).
struct AimHist {
    static const int N = 24;
    uintptr_t ent = 0; uint64_t t[N]{}; float a[N][2]{}; int n = 0, i = 0;
};

// v53: AimVelKp override accepted by the input clamp: 0 / out of range = law preset,
// 0..1 snaps to 1, otherwise 1..30. Shared by the vel config block and the CFG log line.
inline float VelKpAccepted(float raw, int law) {
    if (!(raw >= 0.0f && raw <= 30.0f)) raw = 0.0f;
    return raw > 0.0f ? (raw < 1.0f ? 1.0f : raw) : aimctrl::VelPresetKp(law);
}

inline void InputTick(uintptr_t lp, const float cur[4], const float view[16], uint32_t gen,
                      const TargetRec& tr, const Cfg& c, const float camPos[3],
                      int scrW = 0, int scrH = 0) {
    UpdateWnd(); if (!PlayerWnd) return;
    int fg = 0, vis = -1; POINT pt{};
    bool lookOn = LookActive(&fg, &vis, &pt);
    float cy = 0.0f, cp = 0.0f;
    bool viewOk = CamYawPitch(view, cur, cy, cp);
    DWORD now = GetTickCount();
    uint64_t nowUs = NowUs();           // v18: QPC microseconds (GetTickCount ticks every 15.6 ms)
    Cfg& g = Get();
    // v74 Gate 1: 1/s PLL state line.
    {
        static DWORD lastPllLog = 0;
        if (now - lastPllLog >= 1000) {
            lastPllLog = now;
            aimctrl::TickPLL& pll = aimctrl::AimPll();
            const uint64_t nextUs = pll.NextBoundaryUs();
            const double nextMs = ((double)nextUs - (double)nowUs) * 1e-3;
            FFLog("aim+ mx PLL ok=%d T=%.2f n=%d err=%.2f next=%.1f pollHz=%.0f",
                  pll.Locked() ? 1 : 0, pll.PeriodMs(), pll.Edges(), pll.LastErrMs(), nextMs,
                  pll.SamplerHz());
        }
    }
    bool lmb = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;

    // the player's live aim rotation (0x440) - fresh; this is the control feedback (v13)
    float qy = 0.0f, qp = 0.0f;
    {
        float fx = 2.0f*(cur[0]*cur[2] + cur[3]*cur[1]);
        float fy = 2.0f*(cur[1]*cur[2] - cur[3]*cur[0]);
        float fz = 1.0f - 2.0f*(cur[0]*cur[0] + cur[1]*cur[1]);
        aimmath::ForwardToYawPitch(fx, fy, fz, qy, qp);
    }
    float qn = cur[0]*cur[0] + cur[1]*cur[1] + cur[2]*cur[2] + cur[3]*cur[3];
    bool quatOk = (qn > 0.9f && qn < 1.1f);
    float fyaw = quatOk ? qy : cy, fpitch = quatOk ? qp : cp;

    // v36 streaming controller state (see aim/aim_ctrl.h Accum / EnemyTrack)
    static aimctrl::Accum accY, accP;
    static aimctrl::Snap  snap;       // v38 snap-then-hold state (AimCtrlVar=2)
    static aimctrl::Kern  kernY, kernP;   // v40 kernel-predictor stream (AimCtrlVar=3)
    static aimctrl::Vel   velY, velP;     // v42 velocity law (AimVelLaw 1..3)
    static aimctrl::VelQ  velQY, velQP;   // v43 pending-queue P/I law (AimVelLaw 4)
    static aimctrl::AxisCtl axiY, axiP;   // v64 reference two-axis tracker (AimVelLaw 5)
    static aimhc::HostAxis hostY(true), hostP(false);   // v43 quantized relay (AimCtrlVar=4)
    static aimdb::Deadbeat db;            // v74 law 6 one-shot-per-boundary deadbeat
    static aimpred::HeadPred hp;          // v78 law 3 CV-Kalman head filter (AimHeadFilt)
    static uint64_t lastVelUs = 0;
    static aimctrl::EnemyTrack track;
    static bool     accInit = false;
    static float    accPriorY = 0.0f, accPriorP = 0.0f;
    static uintptr_t lastEntity = 0; static uint32_t lastGen = 0;
    static DWORD    lastLoopLog = 0;
    static uint64_t lastAtUs = 0, tRefUs = 0;
    static AimHist  hh;
    static float    smWy0 = 0.0f, smWp0 = 0.0f, smRateY = 0.0f, smRateP = 0.0f;
    static int      traceBudget = 0, lastLocked = -1;
    static uint64_t lastTraceUs = 0;
    // v89 press snap: on the press edge (g_inputReset) the raw bearing error goes out as ONE
    // raw stroke per axis (SnapCounts: linear on the live per-axis yield, count-capped) and
    // ONLY the snapped axis is held off the velocity law until its own delivery lands
    // (SnapAxisRelease: 70% / overshoot / reversed / 70 ms timeout). v87.1 held both axes
    // until both hit 70% (120 ms cap) and pitch under-delivery froze the yaw overshoot.
    static bool     snapPending = true, snapHoldY = false, snapHoldP = false;
    static uint64_t snapHoldStartUs = 0;
    static float    snapQy0 = 0.0f, snapQp0 = 0.0f, snapExpY = 0.0f, snapExpP = 0.0f;
    static float    snapErrY = 0.0f, snapErrP = 0.0f;

    if (!tRefUs) tRefUs = nowUs;        // v25 debug: episode clock for the trace lines
    {   // v37: log the effective controller tuning once and on every ini-reload change
        static Cfg pc{}; static bool have = false;
        if (!have || pc.ctrlVar != g.ctrlVar || pc.ctrlLeadMs != g.ctrlLeadMs || pc.ctrlDead != g.ctrlDead ||
            pc.ctrlExpireMs != g.ctrlExpireMs || pc.ctrlStallMs != g.ctrlStallMs || pc.ctrlMaxYaw != g.ctrlMaxYaw ||
            pc.ctrlMaxPitch != g.ctrlMaxPitch || pc.ctrlLeadAdapt != g.ctrlLeadAdapt || pc.ctrlLeadMaxMs != g.ctrlLeadMaxMs ||
            pc.kp != g.kp ||
            pc.snapStep != g.snapStep || pc.snapQuietMs != g.snapQuietMs || pc.snapGainY != g.snapGainY ||
            pc.snapGainP != g.snapGainP || pc.snapTrack != g.snapTrack ||
            pc.snapFrac != g.snapFrac || pc.snapCap != g.snapCap || pc.snapHoldMs != g.snapHoldMs ||
            pc.kernGainY != g.kernGainY || pc.kernGainP != g.kernGainP || pc.kernLeadMs != g.kernLeadMs ||
            pc.velLaw != g.velLaw || pc.velKp != g.velKp || pc.velSlewMax != g.velSlewMax ||
            pc.headFilt != g.headFilt) {
            have = true; pc = g;
            FFLog("aim+ mx CFG var=%d leadMs=%.1f dead=%.3f expMs=%.0f stallMs=%.0f maxYaw=%d maxPitch=%d adapt=%.2f leadMaxMs=%.0f kp=%.2f snap=%d,%.0f,%.4f,%.4f,%d snap2=%.2f,%d,%.0f kern=%.4f,%.4f,%.1f vel=%d,%.1f slewMax=%d filt=%d",
                  g.ctrlVar, g.ctrlLeadMs, g.ctrlDead, g.ctrlExpireMs, g.ctrlStallMs, g.ctrlMaxYaw, g.ctrlMaxPitch,
                  g.ctrlLeadAdapt, g.ctrlLeadMaxMs, g.kp,
                  g.snapStep, g.snapQuietMs, g.snapGainY, g.snapGainP, g.snapTrack,
                  g.snapFrac, g.snapCap, g.snapHoldMs,
                  g.kernGainY, g.kernGainP, g.kernLeadMs, g.velLaw, VelKpAccepted(g.velKp, g.velLaw), g.velSlewMax,
                  g.headFilt);
        }
    }
    // live debug (logging only): one X line per InputTick call with its exit reason.
    // x: 0 control tick, 1 look off, 2 no driver, 3 calibrating, 4 no view, 5 invalid camera
    //    quat (no steering), 6 input-rate gate, 7 bad target distance, 8 bad bearing,
    //    12 stale target sample.
    // aw = pending yaw strokes in the ledger.
    struct TickExit {
        uint64_t q, tMs, dtUs; uint32_t gen, lg; int x, lk, fg, vis, vw, qk, lm, aw;
        float cy, cp, qy, qp;
        ~TickExit() {
            FFTrace("aim+ mx X q=%llu t=%lu gen=%u lg=%u x=%d dt=%lld lk=%d fg=%d vis=%d vw=%d qk=%d lm=%d aw=%d cy=%.3f cp=%.3f qy=%.3f qp=%.3f",
                    (unsigned long long)q, (unsigned long)tMs, gen, lg, x, (long long)dtUs, lk, fg, vis, vw, qk, lm, aw, cy, cp, qy, qp);
        }
    } tx{nowUs, (unsigned long)((nowUs - tRefUs) / 1000ull), lastAtUs && nowUs > lastAtUs ? nowUs - lastAtUs : 0ull,
         gen, lastGen, 0, lookOn ? 1 : 0, fg, vis, viewOk ? 1 : 0, quatOk ? 1 : 0, lmb ? 1 : 0, accY.n, cy, cp, qy, qp};

    if (!lookOn) {
        tx.x = 1;
        EpFlush(g_ep, "lookoff");
        hh = AimHist{}; lastEntity = 0;
        lastLocked = -1; lastGen = 0; lastAtUs = 0; tRefUs = 0; lastTraceUs = 0;
        accY.Clear(); accP.Clear(); snap.Clear(); kernY.Clear(); kernP.Clear(); velY.Clear(); velP.Clear(); velQY.Clear(); velQP.Clear(); axiY.Clear(); axiP.Clear(); track.Reset(); db.Clear(); hp.Clear(); hostY.Reset(); hostP.Reset(); g_inputReset = 0;
        snapPending = false; snapHoldY = snapHoldP = false;   // v87: look off = not a press edge
        tclkReset();
        MxFilterSet(false); MxFilterEnable(false);
        InputIdle(fg, vis, pt, "F1 look mode off - mode 5 idle"); return;
    }
    if (g_inputReset) {                 // fresh episode after key-up / target loss
        g_inputReset = 0;
        snapPending = true; snapHoldY = snapHoldP = false;    // v87: press edge -> instant snap
        EpFlush(g_ep, "reset");
        hh = AimHist{}; lastEntity = 0;
        lastLocked = -1; lastGen = 0; lastAtUs = 0; tRefUs = 0; lastTraceUs = 0;
        accY.Clear(); accP.Clear(); snap.Clear(); kernY.Clear(); kernP.Clear(); velY.Clear(); velP.Clear(); velQY.Clear(); velQP.Clear(); axiY.Clear(); axiP.Clear(); track.Reset(); db.Clear(); hp.Clear(); hostY.Reset(); hostP.Reset();
        tclkReset();
    }
    if (!MxEnsure(now)) {
        tx.x = 2; MxFilterSet(false); MxFilterEnable(false); InputIdle(fg, vis, pt, "interception driver not ready"); return; }
    MxFilterStart();
    if (g.calib != 1 || g.calibVer < 3) {
        tx.x = 3; MxFilterSet(false); MxFilterEnable(false); InputIdle(fg, vis, pt, "calibrating: keep F1 on, release fire"); return; }
    if (!quatOk) {
        // v37: the camera quat readback is dead (0 on death / match end). Never steer on
        // the view-yaw fallback: the old fallback turned garbage targets into +282 deg
        // spins. Release the hand and re-anchor when a valid quat returns.
        tx.x = 5;
        EpFlush(g_ep, "badq");
        hh = AimHist{}; lastEntity = 0; lastLocked = -1; lastGen = 0; lastAtUs = 0;
        accY.Clear(); accP.Clear(); snap.Clear(); kernY.Clear(); kernP.Clear(); velY.Clear(); velP.Clear(); velQY.Clear(); velQP.Clear(); axiY.Clear(); axiP.Clear(); track.Reset(); db.Clear(); hp.Clear(); hostY.Reset(); hostP.Reset(); smRateY = smRateP = 0.0f;
        MxFilterSet(false); MxFilterEnable(false);
        static DWORD lastBadQ = 0;
        if (now - lastBadQ >= 2000) { lastBadQ = now; FFLog("aim+ mx quat invalid (q=0): steering off"); }
        return;
    }
    if (!viewOk) { tx.x = 4; InputIdle(fg, vis, pt, "no view matrix yet"); return; }
    // v78: CV-Kalman head filter for law 3 (AimHeadFilt). Feed every fresh head sample
    // (head + the same headUp Y offset the raw bearing uses) with its read stamp, before
    // the input-rate gate so the predictor sees every published frame.
    {
        float huC = g.headUp;
        if (!(huC >= -0.5f && huC <= 0.5f)) huC = 0.1f;
        const float zh[3] = { tr.head[0], tr.head[1] + huC, tr.head[2] };
        hp.Update(tr.entity, zh, tr.atUs ? tr.atUs : nowUs);
    }
    // v74 law 6: feed the head predictor from every fresh published target frame and
    // record the live quat for the plateau anchor.  Done before the input-rate gate so
    // the predictor sees every frame (~145 Hz) and the quat ring covers the 26..31 ms
    // plateau window even when a control tick lands elsewhere.
    if (g.velLaw == 6) {
        db.UpdateHead(tr.entity, tr.head, tr.atUs ? tr.atUs : nowUs);
        db.SampleQuat(nowUs, cur, qy, qp);
    }
    MxFilterSet(true);      // v9: target locked -> the physical mouse movement is ignored
    MxFilterEnable(true);   // install the MOVE-only filter (0x1000) while actually steering

    // ---- v31 tick-phase clock ---------------------------------------------------
    // The tick instants are stamped by the dedicated ~1 kHz sampler thread (aim_tick.h):
    // this worker's ~5 ms poll aliases the 120 Hz look tick the game runs with
    // "High FPS = High" + "Experimental Frame Rate Boost", so the phase would be
    // garbage if it were detected here.

    // BlueStacks keymap sensitivity: read once, then re-read when the file changes and
    // rescale the calibrated gains analytically (no recalibration needed).
    float bSens = 0.0f, bRatio = 0.0f;
    if (BsMetaCached(bSens, bRatio)) BsSensRescale(g, bSens, bRatio);

    // v32 streaming tick: control on EVERY call (AimInputHz cap 240, period floor 4 ms).
    int hz = g.inputHz; if (hz < 10) hz = 10; if (hz > 240) hz = 240;
    uint64_t periodUs = 1000000ull / (uint64_t)hz; if (periodUs < 4000ull) periodUs = 4000ull;
    if (lastAtUs && nowUs - lastAtUs < periodUs) { tx.x = 6; return; }
    lastAtUs = nowUs;

    // target sample age: the published frame refreshes every few ms; a stale sample
    // (pipeline stalled) must not steer the camera.
    uint64_t ageUs = (tr.atUs && nowUs > tr.atUs) ? (nowUs - tr.atUs) : 0ull;
    if (ageUs > 150000ull) { tx.x = 12; return; }

    // ---- one target sample per new published frame --------------------------------
    // Raw (unled) bearing from the camera position to the head (+0.1 m). The EW slope
    // fit of the bearing angles gives the line-of-sight rate (deg/s), covering the
    // target's motion AND the player's own translation; it is the fallback lead and a
    // live diagnostic beside the v32 kinematic rate (wk=).
    bool newGen = (gen != lastGen);
    float wy0 = smWy0, wp0 = smWp0;
    float rateY = smRateY, rateP = smRateP;  // deg/s
    if (newGen) {
        lastGen = gen;
        float dxw = tr.head[0] - camPos[0];
        float hu = g.headUp;
        if (!(hu >= -0.5f && hu <= 0.5f)) hu = 0.1f;
        float dyw = tr.head[1] + hu - camPos[1];
        float dzw = tr.head[2] - camPos[2];
        float len = std::sqrt(dxw*dxw + dyw*dyw + dzw*dzw);
        if (!(len > 1e-4f)) { tx.x = 7; return; }
        aimmath::ForwardToYawPitch(dxw / len, dyw / len, dzw / len, wy0, wp0);
        if (!(wy0 == wy0) || !(wp0 == wp0)) { tx.x = 8; return; }

        if (tr.entity != hh.ent) { hh = AimHist{}; hh.ent = tr.entity; rateY = 0.0f; rateP = 0.0f; }   // v35: no lead from the old target
        if (hh.n > 0) {                          // unwrap yaw so the slope crosses +-180
            float prevYaw = hh.a[(hh.i + AimHist::N - 1) % AimHist::N][0];
            wy0 = prevYaw + aimmath::AngleDiff(wy0, prevYaw);
        } else {                                 // v35: first sample lands in the accumulator's unwrapped frame
            float ref = accY.haveC ? accY.C : fyaw;
            wy0 = ref + aimmath::AngleDiff(wy0, ref);
        }
        hh.t[hh.i] = nowUs; hh.a[hh.i][0] = wy0; hh.a[hh.i][1] = wp0;
        hh.i = (hh.i + 1) % AimHist::N; if (hh.n < AimHist::N) ++hh.n;
        smWy0 = wy0; smWp0 = wp0;
    }
    {
        uint64_t newest = hh.t[(hh.i + AimHist::N - 1) % AimHist::N];
        double st = 0, sy = 0, sp = 0, stt = 0, sty = 0, stp = 0, sw = 0;
        int m = 0;
        for (int k = 0; k < hh.n; ++k) {
            int idx = (hh.i - 1 - k + AimHist::N) % AimHist::N;
            if (newest - hh.t[idx] > 80000ull) break; // v35: 80 ms/tau 20 ms (replay: mean|e| 0.220 vs 0.230 at 60/15)
            double dt = (double)((int64_t)hh.t[idx] - (int64_t)newest) * 1e-6;
            double w = std::exp(dt / 0.020);   // dt <= 0: newest weighs 1, older decays
            sw += w; st += w * dt; stt += w * dt * dt;
            sy += w * hh.a[idx][0]; sp += w * hh.a[idx][1];
            sty += w * dt * hh.a[idx][0]; stp += w * dt * hh.a[idx][1];
            ++m;
        }
        if (m >= 3) {
            double den = sw * stt - st * st;
            if (den > 1e-6) {
                rateY = (float)((sw * sty - st * sy) / den);
                rateP = (float)((sw * stp - st * sp) / den);
                // v35: a bearing-rate spike is a sample glitch / target switch, never a
                // real strafe (160 deg/s clamp, replay-validated ceiling for the lead)
                if (!(std::fabs(rateY) < 160.0f)) rateY = 0.0f;
                if (!(std::fabs(rateP) < 160.0f)) rateP = 0.0f;
            }
        }
    }

    // v30 reversal guard: the EW slope lags a direction change by ~tau; if the newest
    // sample secant (>= 10 ms span) opposes the fit, predict with the fresh secant.
    float secBy = 0.0f, secBp = 0.0f; bool hasSecB = false;
    if (hh.n >= 3) {
        int inew = (hh.i + AimHist::N - 1) % AimHist::N, ip = inew;
        for (int k = 1; k <= 4 && k < hh.n; ++k) {
            int idx = (hh.i + 2 * AimHist::N - 1 - k) % AimHist::N;
            ip = idx;
            if ((int64_t)hh.t[inew] - (int64_t)hh.t[idx] >= 10000) break;
        }
        double sdt = (double)((int64_t)hh.t[inew] - (int64_t)hh.t[ip]) * 1e-6;
        if (sdt >= 0.010) {
            float sy = (float)((hh.a[inew][0] - hh.a[ip][0]) / sdt);
            float sp = (float)((hh.a[inew][1] - hh.a[ip][1]) / sdt);
            secBy = sy; secBp = sp; hasSecB = true;
            if (std::fabs(sy) < 160.0f) rateY = aimctrl::ReversalRate(rateY, sy);
            if (std::fabs(sp) < 160.0f) rateP = aimctrl::ReversalRate(rateP, sp);
        }
    }

    // ---- v78: CV-Kalman filtered bearing + rate for law 3 (AimHeadFilt) ---------------
    // hp was fed every fresh head sample above. Filtered bearing is the Kalman prediction
    // at nowUs (camPos -> fp), unwrapped into the accY.C frame like wy0; filtered rate is
    // the +/-5 ms bearing difference over 0.01 s (deg/s).
    const bool headFiltCfg = (g.headFilt != 0);
    float filtYaw = 0.0f, filtPitch = 0.0f, filtRateY = 0.0f, filtRateP = 0.0f;
    bool filtOk = false;
    if (headFiltCfg) {
        float fp[3], fm[3], fpp[3];
        const uint64_t tM = (nowUs > 5000ull) ? (nowUs - 5000ull) : 0ull;
        if (hp.PredictAt(nowUs, fp) && hp.PredictAt(tM, fm) && hp.PredictAt(nowUs + 5000ull, fpp)) {
            auto bearingOf = [&](const float wp[3], float& yd, float& pd) -> bool {
                float dx = wp[0] - camPos[0], dy = wp[1] - camPos[1], dz = wp[2] - camPos[2];
                float len = std::sqrt(dx*dx + dy*dy + dz*dz);
                if (!(len > 1e-4f)) return false;
                aimmath::ForwardToYawPitch(dx / len, dy / len, dz / len, yd, pd);
                return std::isfinite(yd) && std::isfinite(pd);
            };
            float y0 = 0.0f, p0 = 0.0f, ym = 0.0f, pm = 0.0f, y1 = 0.0f, p1 = 0.0f;
            if (bearingOf(fp, y0, p0) && bearingOf(fm, ym, pm) && bearingOf(fpp, y1, p1)) {
                const float fref = accY.haveC ? accY.C : fyaw;
                filtYaw = fref + aimmath::AngleDiff(y0, fref);
                filtPitch = p0;
                filtRateY = aimmath::AngleDiff(y1, ym) / 0.01f;
                filtRateP = (p1 - pm) / 0.01f;
                if (!(std::isfinite(filtRateY) && std::fabs(filtRateY) < 160.0f)) filtRateY = 0.0f;
                if (!(std::isfinite(filtRateP) && std::fabs(filtRateP) < 160.0f)) filtRateP = 0.0f;
                filtOk = true;
            }
        }
    }

    // ---- gains: prior counts/deg from the ini (blue-stacks-scaled) -> ledger G seed ----
    float gy = (g.pxPerDeg  > 0.05f) ? g.pxPerDeg  : 5.2f;
    float gp = (g.pxPerDegP > 0.05f) ? g.pxPerDegP : 7.5f;
    int dirX = (g.dirX < 0 ? -1 : 1), dirY = (g.dirY < 0 ? -1 : 1);
    if (!accInit || std::fabs(gy - accPriorY) > 1e-3f || std::fabs(gp - accPriorP) > 1e-3f) {
        accY.SetPrior(1.0f / gy);
        accP.SetPrior(1.0f / gp);
        accY.Clear(); accP.Clear();
        hostY.Reset(); hostP.Reset();
        accInit = true; accPriorY = gy; accPriorP = gp;
    }
    const int  rawVelLaw = (g.velLaw >= 1 && g.velLaw <= 6) ? g.velLaw : 0;   // v42: 1..5; v74: 6 deadbeat
    const bool law6   = (rawVelLaw == 6);
    const int  velLaw = law6 ? 3 : rawVelLaw;   // law 6 fallback uses the law 3 path
    const bool velOn  = (velLaw != 0);
    static int dbLawPrev = 0;
    if (dbLawPrev != rawVelLaw) {
        if (rawVelLaw == 6 || dbLawPrev == 6) db.Clear();
        dbLawPrev = rawVelLaw;
    }
    // v37: runtime controller tuning from [aim] AimCtrl* (hot reload, clamped sane). Defaults
    // reproduce v36: credit ledger, lead 39 ms, dead 0.08, expire 150, stall 60, 52/56 counts.
    // v38: AimCtrlVar=2 selects the snap controller and its AimCtrlSnap* keys (AimCtrlSnapGain*=0
    // falls back to the calibrated 1/AimPxPerDeg, 1/AimPxPerDegP); v39 makes it per-axis with
    // a pending-credited motion stream (AimCtrlLeadMs is the stream P-term horizon).
    {
        float dth = g.ctrlDead;      if (!(dth >= 0.0f && dth <= 5.0f))          dth = 0.08f;
        float expm = g.ctrlExpireMs; if (!(expm >= 10.0f && expm <= 5000.0f))    expm = 150.0f;
        float stm = g.ctrlStallMs;   if (!(stm >= 5.0f && stm <= 2000.0f))       stm = 60.0f;
        int mcy = g.ctrlMaxYaw;      if (mcy < 1 || mcy > 400)                   mcy = 52;
        int mcp = g.ctrlMaxPitch;    if (mcp < 1 || mcp > 400)                   mcp = 56;
        bool noPend = (g.ctrlVar == 1);
        accY.dead = accP.dead = dth;
        accY.expireMs = accP.expireMs = expm;
        accY.stallMs = accP.stallMs = stm;
        accY.maxCounts = mcy; accP.maxCounts = mcp;
        accY.noPending = accP.noPending = noPend;
        int sStep = g.snapStep;       if (sStep < 1 || sStep > 26) sStep = 10;
        float sQuiet = g.snapQuietMs; if (!(sQuiet >= 5.0f && sQuiet <= 500.0f)) sQuiet = 30.0f;
        snap.deadY = snap.deadP = (dth > 0.0f ? dth : 0.08f);
        snap.gainY = (g.snapGainY > 0.0f) ? g.snapGainY : (1.0f / gy);
        snap.gainP = (g.snapGainP > 0.0f) ? g.snapGainP : (1.0f / gp);
        snap.step = sStep; snap.maxY = mcy; snap.maxP = mcp;
        snap.quietMs = sQuiet; snap.track = (g.snapTrack != 0) ? 1 : 0;
        // v40 kernel stream: fixed FRB-ON kernel (see Kern), gain priors AimCtrlGainY/P, lead
        // = kernel mean (unbiased) unless AimCtrlKernLeadMs overrides.
        float kgY = g.kernGainY; if (!(kgY >= 0.03f && kgY <= 0.25f)) kgY = 0.105f;
        float kgP = g.kernGainP; if (!(kgP >= 0.02f && kgP <= 0.25f)) kgP = 0.06f;
        float klm = g.kernLeadMs; if (!(klm >= 0.0f && klm <= 150.0f)) klm = 0.0f;
        kernY.dead = kernP.dead = (dth > 0.0f ? dth : 0.12f);   // v41: ~1 stroke quantum
        kernY.maxCounts = mcy; kernP.maxCounts = mcp;
        kernY.leadMs = kernP.leadMs = klm;
        static float kPriorY = 0.0f, kPriorP = 0.0f;
        if (kPriorY != kgY || kPriorP != kgP) {
            kernY.G0 = kgY; kernP.G0 = kgP;
            kernY.Clear(); kernP.Clear();
            kPriorY = kgY; kPriorP = kgP;
        }
        // v42 velocity law: kp from the AimVelLaw preset; gain prior = AimCtrlGainY/P
        // v48: AimVelKp > 0 overrides the preset kp (v53: input clamp 1..30); AimVelKi (default 60,
        // clamp 0..500) and AimVelGateMs (default 83, clamp 10..500) are applied per tick.
        velY.kp = velP.kp = VelKpAccepted(g.velKp, velLaw);
        if (velOn) {
            velY.G = kgY; velP.G = kgP;
            // v43: G0 = gain prior (G itself is learned from landed episodes); dead = AimCtrlDead
            // (0.12 live), lead = AimCtrlLeadMs (39 ms live)
            velQY.G0 = kgY; velQP.G0 = kgP;
            velQY.kp = velQP.kp = 7.5f;                    // robust preset: P on the un-commanded residual
            velQY.dead = velQP.dead = (dth > 0.02f ? dth : 0.08f);
            float lqm = g.ctrlLeadMs; if (!(lqm >= 0.0f && lqm <= 150.0f)) lqm = 39.0f;
            velQY.lead = velQP.lead = lqm * 0.001f;
            // v47 gated tuning (no-op at defaults: AimCtrlDead 0.06, AimPredMs 0,
            // AimRateDead 1.5, AimHyst 0 == the v46 behaviour). Read every tick from the
            // hot-reloaded ini, so law 3 can be tuned and reverted without a rebuild.
            float predMs = (float)g.predMs; if (!(predMs >= 0.0f && predMs <= 200.0f)) predMs = 0.0f;
            float rdead  = g.rateDead;      if (!(rdead  >= 0.0f && rdead  <= 160.0f)) rdead = 1.5f;
            float hyst   = g.hyst;          if (!(hyst   >= 0.0f && hyst   <= 5.0f))   hyst = 0.0f;
            float vki    = g.velKi;         if (!(vki    >= 0.0f && vki    <= 500.0f)) vki = 60.0f;
            float vgate  = g.velGateMs;     if (!(vgate  >= 10.0f && vgate <= 500.0f)) vgate = 83.0f;
            float headRad = (tr.dist > 0.5f) ? std::atan(0.14f / tr.dist) * 57.29578f : 1.0f;
            float kyD = (tr.dist > 0.5f) ? (2.6f / tr.dist) : 0.0f;
            if (kyD > 0.5f) kyD = 0.5f;
            velY.dead = aimctrl::VelDeadband(dth, headRad, kgY * (1.0f - kyD));
            velP.dead = aimctrl::VelDeadband(dth, headRad, kgP);
            velY.lead = velP.lead = predMs * 0.001f;
            velY.ki = velP.ki = vki;
            velY.gateSec = velP.gateSec = vgate * 0.001f;
            velY.rateDead = velP.rateDead = rdead;
            velY.hyst = velP.hyst = hyst;
            float vkpBig = g.velKpBig;      if (!(vkpBig >= 0.0f && vkpBig <= 10.0f)) vkpBig = 0.0f;
            velY.kpBig = velP.kpBig = vkpBig;
            bool vpendOn = (g.velPend != 0);     // v49: law 3 pending ledger (r = ep - pend)
            velY.pendOn = velP.pendOn = vpendOn;
            static bool vPendPrev = false;
            if (vPendPrev != vpendOn) { velY.pend = velP.pend = 0.0f; velY.lastDqUs = velP.lastDqUs = nowUs; vPendPrev = vpendOn; }
            bool vpaceOn = (g.velPace != 0);     // v52: cap trailing look-tick counts to 20 (linear gain region)
            velY.pace = velP.pace = vpaceOn;
            velQY.pace = velQP.pace = vpaceOn;
            float tickPaceUs = 33000.0f;
            {
                std::lock_guard<std::mutex> lk(g_tickMu);
                float pUs = g_tickClk.periodUs;
                if (pUs >= 4000.0f && pUs <= 50000.0f) tickPaceUs = pUs;
            }
            const uint64_t paceWinUs = (uint64_t)std::llround((double)tickPaceUs);
            velY.pr.windowUs = velP.pr.windowUs = paceWinUs;
            velQY.pr.windowUs = velQP.pr.windowUs = paceWinUs;
            int vslew = g.velSlewMax;            // v75: law-3 PaceRing cap per look tick (20 = v52)
            if (vslew < 20) vslew = 20;
            if (vslew > 100) vslew = 100;
            velY.pr.cap = velP.pr.cap = vslew;
            static bool vPacePrev = false;
            static int  vSlewPrev = 20;
            if (vPacePrev != vpaceOn || vSlewPrev != vslew) {
                velY.pr.Clear(); velP.pr.Clear(); velQY.pr.Clear(); velQP.pr.Clear();
                velY.slewT = velP.slewT = 0;
                vPacePrev = vpaceOn; vSlewPrev = vslew;
            }
            velQY.hyst = velQP.hyst = hyst;
            velQY.rateDead = velQP.rateDead = rdead;
            static int vLawPrev = 0; static float vPriorY = 0.0f, vPriorP = 0.0f;
            if (vLawPrev != rawVelLaw || vPriorY != kgY || vPriorP != kgP) {
                velY.Clear(); velP.Clear(); velQY.Clear(); velQP.Clear(); axiY.Clear(); axiP.Clear();
                velQY.G = kgY; velQP.G = kgP; velQY.gCal = velQP.gCal = false;
                vLawPrev = rawVelLaw; vPriorY = kgY; vPriorP = kgP;
            }
        }
    }

    // ---- v36 credit ledger: committed landing position + undelivered travel ----------
    // Update credits the quat movement against pending (oldest first, same sign), drops
    // pending that stalled or aged out, and sets C = quat + P (see Accum).
    if (newGen) {
        smRateY = rateY; smRateP = rateP;
        track.Push(tr.atUs ? tr.atUs : nowUs, tr.entity, tr.head, camPos);
        if (g.trace) FFTrace("aim+ mx CAM t=%lu cy=%.3f cp=%.3f qy=%.3f qp=%.3f f=%d gen=%u q=%llu",
                (unsigned long)((nowUs - tRefUs) / 1000ull), cy, cp, qy, qp, lmb ? 1 : 0, gen, (unsigned long long)nowUs);
    }
    accY.Update(fyaw, nowUs); accP.Update(fpitch, nowUs);

    // ---- v36 lead: bearing now + sample age + fixed stroke delivery horizon ------------
    // 39 ms = live trailing fit of a stroke sent now (L ~ 38.6-39 ms); v35 used 35 ms
    // and its +0.076 deg ey steady offset added to the lag -> movers tracked behind.
    float ageSec = (float)ageUs * 1e-6f; if (ageSec > 0.08f) ageSec = 0.08f;
    uint32_t ageMs = (uint32_t)((ageUs + 500ull) / 1000ull);
    float tickPeriodMs = 0.0f; double tickLastMs = -1.0;   // trace only (tick clock)
    {
        std::lock_guard<std::mutex> lk(g_tickMu);
        tickPeriodMs = g_tickClk.periodUs * 0.001f;
        tickLastMs   = g_tickClk.lastUs && nowUs >= g_tickClk.lastUs
                       ? (double)(nowUs - g_tickClk.lastUs) * 0.001 : -1.0;
    }
    // v37: lead horizon from [aim] AimCtrlLeadMs (39 ms = v36); with AimCtrlLeadAdapt > 0 the
    // horizon grows with the age of the oldest undelivered ledger entry (a backed-up queue
    // means the next stroke lands later), capped at AimCtrlLeadMaxMs.
    float leadV = g.ctrlLeadMs * 0.001f;
    if (!(leadV >= 0.0f && leadV <= 0.15f)) leadV = 0.039f;
    float leadAdapt = g.ctrlLeadAdapt; if (!(leadAdapt >= 0.0f && leadAdapt <= 2.0f)) leadAdapt = 0.0f;
    if (leadAdapt > 0.0f && accY.n > 0) {
        float lvMs = leadV * 1000.0f + leadAdapt * accY.OldestAgeMs(nowUs);
        float lmax = g.ctrlLeadMaxMs; if (!(lmax >= 0.0f && lmax <= 200.0f)) lmax = 90.0f;
        if (lvMs > lmax) lvMs = lmax;
        leadV = lvMs * 0.001f;
    }
    float leadT = ageSec + leadV; if (leadT > 0.20f) leadT = 0.20f;

    // ---- aim point: bearing rate * leadT, clamped --------------------------------------
    // v35 drops the kinematic EnemyTrack::Predict from aiming: one bad sample pair gave
    // lead = -31 deg live (r = -589 deg/s) and swept the camera off the target. The EW
    // bearing-rate fit (80/20, reversal guard, +-160 deg/s gate, 2 deg/s dead band) is
    // bounded by the lead clamp, so a glitch can move the aim at most 3.5 / 2.5 deg.
    float ry = rateY, rp = rateP;
    if (std::fabs(ry) < 2.0f) ry = 0.0f;
    if (std::fabs(rp) < 2.0f) rp = 0.0f;
    float ly = ry * leadT, lpv = rp * leadT;
    if (ly > 3.5f) ly = 3.5f; if (ly < -3.5f) ly = -3.5f;
    if (lpv > 2.5f) lpv = 2.5f; if (lpv < -2.5f) lpv = -2.5f;
    float wy = wy0 + ly, wp = wp0 + lpv;
    if (wp > 89.0f) wp = 89.0f; if (wp < -89.0f) wp = -89.0f;
    bool kin = false;                         // v35: kinematics are log-only (C-row schema)

    if (tr.entity != lastEntity) {
        lastEntity = tr.entity;
        traceBudget = 800; lastLocked = -1; lastTraceUs = 0;
        if (g.ctrlVar == 2) snap.Retarget(nowUs, accY.C, accP.C);   // v38: settle in-flight travel, then chase the new head
        if (g.ctrlVar == 4) { hostY.ClearTarget(); hostP.ClearTarget(); }   // v43: new bearing history, keep camera ledger
        if (velOn) { velY.Switch(); velP.Switch(); }                // v42: reset integral / frac / gate on switch
        if (velLaw == 4) { velQY.Switch(); velQP.Switch(); }          // v43: same, keeps the queued pend
        if (law6) db.ResetTarget(tr.entity);                        // v74: fresh deadbeat episode (keeps learned gain)
    }

    float kp = c.kp; if (!(kp >= 0.15f && kp <= 1.0f)) kp = 0.9f;   // v37: 1.0 = full deadbeat
    if (velOn) kp = (velLaw == 4) ? velQY.kp : velY.kp;
    // v35: error against the COMMITTED camera position C (not the stale quat)
    float ey = wy - accY.C;
    float ep = wp - accP.C;
    float eyF = 0.0f;          // v78: filtered yaw error (AimHeadFilt=1)
    bool  filtUsed = false;    // v78: CV-Kalman filtered path used this tick (C line f=1)
    int sx = 0, sy = 0;
    // v74 law 6: one deadbeat shot per PLL boundary.  Outside the boundary window the
    // generic controller is bypassed entirely; guards delegate the tick to law 3.
    bool law6Fallback = false;
    int  law6ShotUy = 0, law6ShotUp = 0;
    if (law6) {
        float pivot[3] = {};
        bool havePivot = false;
        if (lp) {
            uintptr_t hn = 0; Vector3 hw;
            if (ReadZStrict(lp + Head, hn) && hn && GetNodePosition(hn, hw)) {
                pivot[0] = hw.X; pivot[1] = hw.Y; pivot[2] = hw.Z; havePivot = true;
            }
        }
        aimctrl::TickPLL& pll = aimctrl::AimPll();
        {
            float g6Y = g.kernGainY; if (!(g6Y >= 0.03f && g6Y <= 0.25f)) g6Y = 0.105f;
            float g6P = g.kernGainP; if (!(g6P >= 0.02f && g6P <= 0.25f)) g6P = 0.060f;
            db.SetGain(g6Y, g6P);   // v75: fixed AimCtrlGainY/P from ini (no online gain update)
        }
        if (!havePivot) {
            law6Fallback = true;   // no self pivot -> cannot orbit-solve; law 3 this tick
        } else {
            aimdb::Result r = db.OnTick(nowUs, pll.NextBoundaryUs(),
                                        (double)pll.PeriodMs() * 1000.0, pll.Locked(),
                                        pivot, camPos, cur, qy, qp, pll.LastErrMs());
            if (r.boundary) {
                FFLog("aim+ mx D6 pb=%.1f tau=%.1f need=%.2f,%.2f U=%d,%d err=%.2f,%.2f g=%.3f,%.3f pll=%.1f winLo=%.2f winHi=%.2f tauAfter=%.2f",
                      r.pbMs, r.tauMs, r.needY, r.needP, r.Uy, r.Up,
                      r.errY, r.errP, r.gY, r.gP, r.pll,
                      r.winLoMs, r.winHiMs, r.tauAfterMs);
            }
            if (r.mode == 2) law6Fallback = true;
            else if (r.mode == 1) { law6ShotUy = r.Uy; law6ShotUp = r.Up; }
        }
    }
    if (law6 && !law6Fallback) {
        sx = law6ShotUy; sy = law6ShotUp;
    } else if (velOn) {
        // v42 velocity law (see aimctrl::Vel): w = bearing rate - kappa*quat rate, e pred by
        // sample age, motion-gated integral, frac-accumulated counts. dt = measured control step.
        float ky = 0.0f;
        if (tr.dist > 0.5f) { ky = 2.6f / tr.dist; if (ky > 0.5f) ky = 0.5f; }
        velY.kappa = ky; velP.kappa = 0.0f;
        float dtV = (lastVelUs && nowUs > lastVelUs && nowUs - lastVelUs <= 60000ull)
                    ? (float)(nowUs - lastVelUs) * 1e-6f : (float)periodUs * 1e-6f;
        lastVelUs = nowUs;
        if (velLaw == 4) {
            // v43 pending-queue law (see aimctrl::VelQ): aim the quat plus the rotation still
            // queued in the guest at the bearing predicted for arrival; never re-commands it.
            velQY.kappa = ky; velQP.kappa = 0.0f;
            sx = velQY.Step(nowUs, fyaw, smWy0, ageSec, rateY, dtV);
            sy = velQP.Step(nowUs, fpitch, smWp0, ageSec, rateP, dtV);
            ly = velQY.wExt * ageSec; lpv = velQP.wExt * ageSec;
            wy = wy0 + ly; wp = wp0 + lpv; ey = velQY.ePred; ep = velQP.ePred;
        } else if (velLaw == 5) {
            // v68 A5 law-5 controller (aimctrl::AxisCtl, aim_axisctrl.h):
            // IMM2 on dr = db-kappa*dtheta, interval PLL, chunk-4 scale ID, wake-kick.
            axiY.kappa = ky; axiP.kappa = 0.0;
            axiY.lutScale = 1.0; axiP.lutScale = 0.6;
            float al = g.aimLeadMs; if (!(al >= -500.0f && al <= 500.0f)) al = 0.0f;
            axiY.leadTimeS = axiP.leadTimeS = (double)al * 0.001;
            float bl = g.aimBoomLagMs;
            if (!(bl >= 0.0f && bl <= 40.0f)) {
                if (bl < 0.0f) bl = 0.0f;
                else if (bl > 40.0f) bl = 40.0f;
                else bl = 16.0f;
            }
            axiY.tauBoomMs = axiP.tauBoomMs = (double)bl;
            sx = axiY.Step(nowUs, fyaw, smWy0);
            sy = axiP.Step(nowUs, fpitch, smWp0);
            static uint32_t axbSeqY = 0, axbSeqP = 0;
            if (axiY.burstSeq != axbSeqY) {
                axbSeqY = axiY.burstSeq;
                FFTrace("aim+ mx AXB tb=%.1f sLo=%.1f sHi=%.1f U=%d dth=%.3f s=%.4f dt=%.1f dt2=%.1f ax=y",
                        axiY.bTb, axiY.bSLo, axiY.bSHi, axiY.bU, axiY.bDth, axiY.bG, axiY.bDt, axiY.bDt2);
            }
            if (axiP.burstSeq != axbSeqP) {
                axbSeqP = axiP.burstSeq;
                FFTrace("aim+ mx AXB tb=%.1f sLo=%.1f sHi=%.1f U=%d dth=%.3f s=%.4f dt=%.1f dt2=%.1f ax=p",
                        axiP.bTb, axiP.bSLo, axiP.bSHi, axiP.bU, axiP.bDth, axiP.bG, axiP.bDt, axiP.bDt2);
            }
            ly = 0.0f; lpv = 0.0f;
            wy = wy0; wp = wp0; ey = axiY.ePred; ep = axiP.ePred;
        } else {
            // v78: AimHeadFilt=1 feeds Vel the CV-Kalman predicted bearing for nowUs with
            // ageSec=0 and the filtered bearing rate; law 6 fallback stays on the raw path.
            // v87: a static target (track.state 0) gets no bearing-rate feedforward at all —
            // the rate estimate is noise there and drove the left/right hunting.
            velY.noFeed = velP.noFeed = (track.state == 0);
            const bool useHeadFilt = headFiltCfg && filtOk && (rawVelLaw != 6);
            if (useHeadFilt) {
                sx = velY.Step(nowUs, fyaw, filtYaw, 0.0f, filtRateY, dtV);
                sy = velP.Step(nowUs, fpitch, filtPitch, 0.0f, filtRateP, dtV);
            } else {
                sx = velY.Step(nowUs, fyaw, smWy0, ageSec, rateY, dtV);
                sy = velP.Step(nowUs, fpitch, smWp0, ageSec, rateP, dtV);
            }
            ly = velY.wExt * ageSec; lpv = velP.wExt * ageSec;   // logging: age-compensated lead
            wy = wy0 + ly; wp = wp0 + lpv;
            if (useHeadFilt) {
                filtUsed = true;
                eyF = velY.ePred;   // filtered controller yaw error (predicted, same schema as ey)
                // Raw-bearing predicted yaw error (v77 baseline) kept in ey for comparison.
                float wRaw = rateY - ky * velY.rateQ;
                if (!(std::fabs(wRaw) < velY.maxRate)) wRaw = 0.0f;
                if (std::fabs(wRaw) < velY.rateDead) wRaw = 0.0f;
                ey = aimmath::AngleDiff(smWy0, velY.qUn) + wRaw * (ageSec + velY.lead);
            } else {
                ey = velY.ePred;
            }
            ep = velP.ePred;
        }
    } else if (g.ctrlVar == 2) {
        // v39 per-axis snap + pending stream: static axes burst-then-settle, moving axes
        // stream with pending-credited travel; raw (un-deadbanded) rates so SnapAxis can
        // subtract the orbit term before deciding motion.
        snap.leadV = leadV;
        float eNowY = (wy0 + ry * ageSec) - accY.C;
        float eNowP = (wp0 + rp * ageSec) - accP.C;
        snap.Step(nowUs, accY.C, accP.C, eNowY, eNowP, rateY, rateP, sx, sy);
    } else if (g.ctrlVar == 3) {
        // v40 kernel stream (FRB ON): committed aim = quat + kernel-weighted pending travel.
        // Orbit coupling kappa = R/dist on yaw (camera boom ~2.6 m), 0 on pitch.
        float ky = 0.0f;
        if (tr.dist > 0.5f) { ky = 2.6f / tr.dist; if (ky > 0.5f) ky = 0.5f; }
        kernY.kappa = ky; kernP.kappa = 0.0f;
        sx = kernY.Step(nowUs, fyaw, smWy0, ageSec, rateY, secBy, hasSecB, kp);
        sy = kernP.Step(nowUs, fpitch, smWp0, ageSec, rateP, secBp, hasSecB, kp);
        ly = kernY.wExt * (ageSec + kernY.H); lpv = kernP.wExt * (ageSec + kernP.H);   // logging
        wy = wy0 + ly; wp = wp0 + lpv; ey = wy - accY.C; ep = wp - accP.C;
    } else if (g.ctrlVar == 4) {
        // v43 host quantized relay (aim_hostctl.h): even-count strokes on the camera
        // quantum grid, exact in-flight ledger, sample-age + delivery lead.
        sx = hostY.Step(nowUs, fyaw, smWy0, newGen, ageSec + 0.004f, false);
        sy = hostP.Step(nowUs, fpitch, smWp0, newGen, ageSec + 0.004f, false);
        wy = (float)hostY.lastAim; wp = (float)hostP.lastAim;
        ly = wy - wy0; lpv = wp - wp0;
        ey = (float)hostY.lastE; ep = (float)hostP.lastE;
    } else {
        sx = accY.Plan(wy, kp);              // counts in camera-degree sign
        sy = accP.Plan(wp, kp);
    }
    // ---- v89 press snap: one-shot teleport on the LMB/aim press edge ------------------
    // The first tick after the key-down sends the raw bearing error as one raw stroke per
    // axis (SnapCounts: linear inverse on G x AimSnapFrac, count-capped), then ONLY the
    // snapped axis is held off the velocity law until its own delivery lands (per-axis
    // release: 70% / overshoot / reversed / AimSnapHoldMs timeout). Runtime-only: laws 1..3.
    bool snapShotThisTick = false;
    if (velOn && !law6 && velLaw >= 1 && velLaw <= 3) {
        float snapHoldMs = g.snapHoldMs; if (!(snapHoldMs >= 20.0f && snapHoldMs <= 150.0f)) snapHoldMs = 80.0f;
        if (snapHoldY || snapHoldP) {
            const float dY = velY.qUn - snapQy0, dP = velP.qUn - snapQp0;
            const uint64_t heldUs = (snapHoldStartUs && nowUs > snapHoldStartUs) ? nowUs - snapHoldStartUs : 0ull;
            if (snapHoldY && aimctrl::SnapAxisRelease(dY, snapExpY, heldUs, snapHoldMs)) snapHoldY = false;
            if (snapHoldP && aimctrl::SnapAxisRelease(dP, snapExpP, heldUs, snapHoldMs)) snapHoldP = false;
            if (snapHoldY) {                             // yaw held: no output, clear yaw funnel state
                if (sx) velY.Undo(sx);                   // refund the pacing budget Step charged
                sx = 0;
                velY.I = 0.0f; velY.frac = 0.0f; velY.movT = 0.0f; velY.pend = 0.0f;
            }
            if (snapHoldP) {                             // pitch held
                if (sy) velP.Undo(sy);
                sy = 0;
                velP.I = 0.0f; velP.frac = 0.0f; velP.movT = 0.0f; velP.pend = 0.0f;
            }
        } else if (snapPending) {
            snapPending = false;
            const float eY = aimmath::AngleDiff(wy0, fyaw);   // raw bearing error (no lead)
            const float eP = wp0 - fpitch;
            float kyS = velY.kappa; if (!(kyS >= 0.0f && kyS <= 0.6f)) kyS = 0.0f;
            float fracS = g.snapFrac; if (!(fracS >= 0.10f && fracS <= 1.50f)) fracS = 0.75f;
            int   capS = g.snapCap;  if (capS < 20) capS = 20; if (capS > 200) capS = 200;
            const int nx = aimctrl::SnapCounts(eY, velY.G, kyS, fracS, capS);
            const int ny = aimctrl::SnapCounts(eP, velP.G, 0.0f, fracS, capS);
            if (nx || ny) {
                if (sx) velY.Undo(sx);                   // the Step stroke is replaced by the snap
                if (sy) velP.Undo(sy);
                sx = nx; sy = ny;
                snapShotThisTick = true;
                snapHoldStartUs = nowUs;
                snapQy0 = velY.qUn; snapQp0 = velP.qUn;
                snapErrY = eY; snapErrP = eP;
                snapExpY = eY / (1.0f - kyS);           // camera quat travel that closes the bearing error
                snapExpP = eP;
                snapHoldY = (nx != 0) && std::fabs(snapExpY) > 0.20f;   // tiny travel: let the law do it
                snapHoldP = (ny != 0) && std::fabs(snapExpP) > 0.20f;
                velY.I = 0.0f; velY.frac = 0.0f; velY.movT = 0.0f; velY.pend = 0.0f;
                velP.I = 0.0f; velP.frac = 0.0f; velP.movT = 0.0f; velP.pend = 0.0f;
                velY.lastDir = (nx > 0) ? 1 : (nx < 0 ? -1 : 0);
                velP.lastDir = (ny > 0) ? 1 : (ny < 0 ? -1 : 0);
            }
        }
    }
    int sndOk = -1; uint64_t sndDur = 0;
    int mdx = sx * dirX, mdy = sy * dirY;    // calibrated mouse counts
    const bool law6ShotMode = law6 && !law6Fallback;
    if (law6ShotMode) {
        // v74 law 6: split a lump into <=20-count strokes in the same control tick.
        int cxs[8], cys[8];
        const int ns = aimdb::SplitCounts(mdx, mdy, cxs, cys);
        if (ns > 0) {
            uint64_t s0 = NowUs();
            bool sok = true;
            for (int k = 0; k < ns; ++k)
                if (!MxSend(cxs[k], cys[k])) sok = false;
            sndDur = NowUs() - s0; sndOk = sok ? 1 : 0;
            if (traceBudget > 0) --traceBudget;
        }
    } else if (mdx || mdy) {
        uint64_t s0 = NowUs();
        bool sok = MxSend(mdx, mdy);
        sndDur = NowUs() - s0; sndOk = sok ? 1 : 0;
        if (!sok) {
            if (velLaw == 5) { axiY.Undo(sx); axiP.Undo(sy); }    // v54: lump never left -> dequeue
            else if (velLaw == 4) { velQY.Undo(sx); velQP.Undo(sy); }   // failed send: not in the guest queue
            else if (velOn)  { velY.Undo(sx); velP.Undo(sy); }     // v49: law 3 pend ledger (no-op unless AimVelPend)
        }
        if (sok && g.ctrlVar != 2 && g.ctrlVar != 3 && g.ctrlVar != 4 && !velOn) { accY.Commit(nowUs, sx); accP.Commit(nowUs, sy); }   // commit only a sent stroke
        if (sok && g.ctrlVar == 4 && !velOn) { hostY.Commit(nowUs, sx); hostP.Commit(nowUs, sy); }   // v43: even-count ledger, only sent strokes
        if (traceBudget > 0) --traceBudget;
    }
    if (snapShotThisTick) {                  // v87: snap diagnostic + failed-send recovery
        if (sndOk == 0) snapHoldY = snapHoldP = false;
        FFTrace("aim+ mx SNAP q=%llu ey=%.3f ep=%.3f qExp=%.3f,%.3f cmd=%d,%d snd=%d hold=%d",
                (unsigned long long)nowUs, snapErrY, snapErrP, snapExpY, snapExpP, mdx, mdy, sndOk,
                (snapHoldY ? 1 : 0) | (snapHoldP ? 2 : 0));
    }
    if (g.ctrlVar == 3 && !velOn) {          // record the tick (counts that actually went out)
        bool okx = !(mdx || mdy) || sndOk == 1;
        kernY.Commit(nowUs, okx ? sx : 0);
        kernP.Commit(nowUs, okx ? sy : 0);
    }
    bool locked = (mdx == 0 && mdy == 0);
    const bool kv3 = (g.ctrlVar == 3) && !velOn;
    const bool kv4 = (g.ctrlVar == 4) && !velOn;
    if (aimhc::T().trace) {
        FFLog("aim+ mx HC t=%llu qy=%.4f qp=%.4f by=%.4f bp=%.4f wy=%.4f wp=%.4f ey=%.4f ep=%.4f py=%.2f pp=%.2f ny=%d np=%d sx=%d sy=%d snd=%d gen=%u new=%d age=%.1f qacc=%.4f,%.4f",
              (unsigned long long)nowUs, fyaw, fpitch, hostY.bUn, hostP.bUn,
              hostY.lastAim, hostP.lastAim, hostY.lastE, hostP.lastE,
              hostY.pendNet, hostP.pendNet, hostY.lastN, hostP.lastN, mdx, mdy, sndOk,
              gen, newGen ? 1 : 0, ageSec * 1000.0f, hostY.qAccum, hostP.qAccum);
    }
    // v49: with AimVelPend=1 the P column of laws 1-3 logs the in-flight ledger pend (like law 4);
    // with AimVelPend=0 it still logs the integral I (v48).
    const bool vPendLog = velOn && velLaw != 4 && g.velPend != 0;
    const float logPY = velOn ? (velLaw == 4 ? velQY.pend : (vPendLog ? velY.pend : velY.I)) : (kv4 ? (float)hostY.pendNet : (kv3 ? kernY.P : accY.P)),
                logPP = velOn ? (velLaw == 4 ? velQP.pend : (vPendLog ? velP.pend : velP.I)) : (kv4 ? (float)hostP.pendNet : (kv3 ? kernP.P : accP.P));
    const float logGY = velOn ? (velLaw == 4 ? velQY.G : velY.G) : (kv4 ? (float)hostY.GainPerCount() : (kv3 ? kernY.G : accY.G)),
                logGP = velOn ? (velLaw == 4 ? velQP.G : velP.G) : (kv4 ? (float)hostP.GainPerCount() : (kv3 ? kernP.G : accP.G));
    const int   logNP = velOn ? 0 : (kv3 ? kernY.rn : accY.n);
    const float logLat = velOn ? ((velLaw == 4 ? velQY.lead : velY.lead) * 1000.0f) : (kv4 ? aimhc::T().leadMs : (kv3 ? kernY.H * 1000.0f : leadV * 1000.0f));
    const float logDeadY = velOn ? (velLaw == 4 ? velQY.dead : velY.dead) : (kv4 ? (float)((0.5 + aimhc::T().margin) * aimhc::T().qy) : accY.dead);
    const float logDeadP = velOn ? (velLaw == 4 ? velQP.dead : velP.dead) : (kv4 ? (float)((0.5 + aimhc::T().margin) * aimhc::T().qp) : accP.dead);
    const float logKi    = velOn ? (velLaw == 4 ? velQY.ki : velY.ki) : 0.0f;
    const float logGateMs = velOn ? (velLaw == 4 ? velQY.gateSec : velY.gateSec) * 1000.0f : 0.0f;

    // v37 episode score: one SCORE line per lock (entity change / release / look off)
    if (g_ep.active && g_ep.ent != tr.entity) EpFlush(g_ep, "switch");
    if (!g_ep.active) g_ep.Begin(tr.entity, nowUs);
    g_ep.Tick(nowUs, wy0, wp0, qy, qp, rateY, rateP, ageSec, sx, (mdx || mdy));

    // ---- live debug (logging only): full control-tick state, every tick -----------------
    // px,py = pixel offset of the head bone from the screen centre through the (one
    // frame older) view matrix; raw = bearing minus fresh quat before the lead;
    // Gdeg = deg/count, lat = lead horizon ms, esp/rvs = enemy/relative speed
    // m/s, mv = movement state (0 static, 1 walk/run, 2 sprint), hd = velocity heading
    // deg, va = angle between enemy velocity and player->enemy LOS, wk = kinematic LOS
    // rate deg/s, np = in-flight yaw strokes in the accumulator ring.
    {
        float hpx = 0.0f, hpy = 0.0f;
        const float* m = view;
        float hx = tr.head[0], hy = tr.head[1], hzw = tr.head[2];
        float cxv = hx*m[0] + hy*m[4] + hzw*m[8]  + m[12];
        float cyv = hx*m[1] + hy*m[5] + hzw*m[9]  + m[13];
        float cwv = hx*m[3] + hy*m[7] + hzw*m[11] + m[15];
        if (cwv > 0.001f) { hpx = (float)scrW * 0.5f * cxv / cwv; hpy = -(float)scrH * 0.5f * cyv / cwv; }
        else { hpx = 9999.0f; hpy = 9999.0f; }
        // v82 diagnostics: head height above root, horizontal head-root offset, head-neck
        // gap (m), and target azimuth vs the camera yaw (deg, wrapped to [-180,180]).
        const float hR = tr.head[1] - tr.root[1];
        const float hdx = tr.head[0] - tr.root[0], hdz = tr.head[2] - tr.root[2];
        const float hH = std::sqrt(hdx*hdx + hdz*hdz);
        const float nkx = tr.head[0] - tr.neck[0], nky = tr.head[1] - tr.neck[1], nkz = tr.head[2] - tr.neck[2];
        const float nk = std::sqrt(nkx*nkx + nky*nky + nkz*nkz);
        const float az = aimmath::AngleDiff(wy0, fyaw);
        FFTrace("aim+ mx C q=%llu t=%lu gen=%u ent=%llX d=%.1f hR=%.2f hH=%.2f nk=%.2f az=%.1f cam=%.2f,%.2f,%.2f head=%.2f,%.2f,%.2f px=%.1f,%.1f cy=%.3f cp=%.3f qy=%.3f qp=%.3f wy0=%.3f wp0=%.3f wy=%.3f wp=%.3f raw=%.3f,%.3f lead=%.2f,%.2f leadT=%.4f leadV=%.4f age=%lu r=%.1f,%.1f wk=%.1f,%.1f ey=%.3f ep=%.3f P=%.3f,%.3f cmd=%d,%d snd=%d,%.0f Gd=%.4f,%.4f lat=%.1f kp=%.2f lk=%d esp=%.2f rvs=%.2f mv=%d hd=%.1f va=%.1f kin=%d np=%d drop=%u tp=%.2f tl=%.1f deadY=%.3f deadP=%.3f ki=%.1f gateMs=%.1f f=%d eyF=%.3f hpu=%d",
                (unsigned long long)nowUs, (unsigned long)((nowUs - tRefUs) / 1000ull), gen, (unsigned long long)tr.entity, tr.dist,
                hR, hH, nk, az,
                camPos[0], camPos[1], camPos[2], tr.head[0], tr.head[1], tr.head[2], hpx, hpy,
                cy, cp, qy, qp, wy0, wp0, wy, wp, aimmath::AngleDiff(wy0, fyaw), wp0 - fpitch,
                ly, lpv, leadT, kv4 ? (aimhc::T().leadMs * 0.001f) : (kv3 ? kernY.H : leadV), (unsigned long)ageMs, rateY, rateP, track.omegaYawDegS, track.omegaPitchDegS,
                ey, ep, logPY, logPP, mdx, mdy, sndOk, (double)sndDur, logGY, logGP, logLat, kp, locked ? 1 : 0,
                track.speed, track.relSpeed, track.state, track.headingDeg, track.vaDeg, kin ? 1 : 0, logNP, MxDropCnt,
                tickPeriodMs, tickLastMs, logDeadY, logDeadP, logKi, logGateMs,
                filtUsed ? 1 : 0, eyF, hp.updates);

        // v80: shot logging (AimFireVk, default 1 = VK_LBUTTON; 0 = off). One FIRE
        // line per control tick while down, one FIREEND summary per burst.
        int fvk = (g.fireVk >= 0 && g.fireVk < 256) ? g.fireVk : 1;
        bool down = fvk && (GetAsyncKeyState(fvk) & 0x8000) != 0;
        static int shotN = 0, prevDown = 0; static uint64_t burstQ = 0; static int burstN = 0;
        static std::vector<float> burstEy;
        bool firePress = (prevDown == 0 && down);
        if (firePress) {
            ++shotN; burstQ = nowUs; burstN = 0;
            burstEy.clear();
        }
        if (down) {
            float dRad = tr.dist;
            float rad = (dRad > 1e-3f) ? std::atan(0.14f / dRad) * 57.2958f : 0.0f;
            FFTrace("aim+ mx FIRE q=%llu shot=%d press=%d ey=%.3f ep=%.3f d=%.1f mv=%d r=%.1f,%.1f cmd=%d,%d snd=%d rad=%.2f",
                    (unsigned long long)nowUs, shotN, firePress ? 1 : 0, ey, ep, tr.dist,
                    track.state, rateY, rateP, mdx, mdy, sndOk, rad);
            burstEy.push_back(std::fabs(ey));
            ++burstN;
        }
        if (prevDown == 1 && !down) {
            float eyMed = 0.0f, eyP90 = 0.0f;
            if (!burstEy.empty()) {
                std::sort(burstEy.begin(), burstEy.end());
                const size_t n = burstEy.size();
                eyMed = (n & 1) ? burstEy[n / 2]
                                : 0.5f * (burstEy[n / 2 - 1] + burstEy[n / 2]);
                eyP90 = burstEy[(size_t)std::floor(0.90 * (double)(n - 1))];
            }
            FFTrace("aim+ mx FIREEND q=%llu shot=%d n=%d eyMed=%.3f eyP90=%.3f",
                    (unsigned long long)burstQ, shotN, burstN, eyMed, eyP90);
        }
        prevDown = down;
    }

    // ---- trace: every stroke / lock change, plus a heartbeat line every >= 30 ms ------
    bool changed = (mdx || mdy || (int)locked != lastLocked);
    bool due = (!lastTraceUs || nowUs - lastTraceUs >= 30000ull);
    if (g.trace && traceBudget > 0 && (changed || due)) {
        lastTraceUs = nowUs;
        FFTrace("aim+ mx TRACE t=%lu ent=%llX d=%.1f cy=%.3f cp=%.3f qy=%.3f qp=%.3f ey=%.2f ep=%.2f raw=%.3f,%.3f lead=%.2f,%.2f cmd=%d,%d Gd=%.4f/%.4f P=%.3f/%.3f kp=%.2f r=%.1f,%.1f wk=%.1f,%.1f mv=%d esp=%.2f va=%.1f f=%d locked=%d age=%lu q=%llu axs=%.4f axlk=%d axph=%d axtau=%.1f axpf=%.2f axef=%.2f axif=%.2f axw=%.1f axmu=%.2f axlg=%.2f axsp=%.3f axre=%.3f",
              (unsigned long)((nowUs - tRefUs) / 1000ull), (unsigned long long)tr.entity, tr.dist,
              cy, cp, qy, qp, ey, ep, aimmath::AngleDiff(wy0, fyaw), wp0 - fpitch, ly, lpv, mdx, mdy,
              logGY, logGP, logPY, logPP, kp, rateY, rateP, track.omegaYawDegS, track.omegaPitchDegS,
              track.state, track.speed, track.vaDeg, lmb ? 1 : 0, locked ? 1 : 0, (unsigned long)ageMs, (unsigned long long)nowUs,
              axiY.sHat, axiY.scaleLocked ? 1 : 0, axiY.phaseLocked ? 1 : 0, axiY.lastTauMs,
              axiY.lastPPred, axiY.lastErrPred, axiY.lastInFlight, axiY.wHat, axiY.mu1,
              axiY.lastThLag, axiY.lastThSpan, std::sqrt(axiY.lastReff));
    }
    lastLocked = (int)locked;

    if (locked) {
        if (now - lastLoopLog >= 1000) {
            lastLoopLog = now;
            FFLog("aim+ mx LOOP locked ey=%.2f ep=%.2f Gdeg=%.4f/%.4f lat=%.1fms mv=%d esp=%.2f dir=%d/%d kp=%.2f kd=%.2f ok=%u fail=%u drop=%u",
                  ey, ep, logGY, logGP, logLat, track.state, track.speed, g.dirX, g.dirY, kp, c.kd, MxSentOk, MxSentFail, MxDropCnt);
        }
    }
}

} // namespace aimx
