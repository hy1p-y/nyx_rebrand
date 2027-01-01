// Host-input aim: port of old Nyx Panel AIM+ mode 5 (aim_input.h + aim_ctrl.h) adapted
// to the new NyxCli.dll host GameState / entity table.
//
// Read path: host GameState view-projection matrix, camera position, game dimensions,
// entity table (head +0x38, alive +0x2E, dead +0x2F, team +0x30, id +0x28).
// Output: relative mouse strokes through the Interception driver -> BlueStacks RawInput
// -> the game's own F1 look/pan control -> camera rotation. ZERO guest memory writes.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdarg>
#include <atomic>
#include <mutex>
#include <string>

#include "nyx_aim_readonly.h"
#include "aim_math.h"

// Shared overlay log (%TEMP%\nyxui.log), defined in nyx_overlay.cpp.
void NyxLog(const char* fmt, ...);

void NyxAimVLog(const char* fmt, va_list ap)
{
    char buf[768];
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    if (n <= 0) return;
    buf[sizeof(buf) - 1] = 0;
    NyxLog("%s", buf);
}

#include "aim/aim_input.h"

namespace {

using aimx::Cfg;
using aimx::TargetRec;
using aimx::kMaxTargets;

struct Cand {
    float angDeg;
    float distM;
    uintptr_t id;
    unsigned key;
};

// ---------------------------------------------------------------------------
// Host-memory read helpers (same layout used by nyx_esp_render.cpp)
// ---------------------------------------------------------------------------
struct Vec3 { float x, y, z; };

bool HostRead(uintptr_t address, void* out, size_t len)
{
    if (!address || !out || len == 0 || len > 0x10000) return false;
    SIZE_T got = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), (const void*)address, out, len, &got)) return false;
    return got == len;
}

template <typename T>
bool ReadHost(uintptr_t address, T& out)
{
    return HostRead(address, &out, sizeof(T));
}

// Inverse of LookQuat's convention: build a quaternion from a camera forward vector.
void QuatFromForward(const float f[3], float q[4])
{
    float nx = f[0], ny = f[1], nz = f[2];
    float yawRad   = std::atan2(nx, nz);
    float pitchRad = -std::asin(ny);
    float cy = std::cos(yawRad * 0.5f),  sy = std::sin(yawRad * 0.5f);
    float cp = std::cos(pitchRad * 0.5f), sp = std::sin(pitchRad * 0.5f);
    q[0] = cy * sp;
    q[1] = sy * cp;
    q[2] = -sy * sp;
    q[3] = cy * cp;
}

// Old aim_select.h scoring (verbatim).
inline float Score(const Cand& c) { return c.angDeg + c.distM * 0.001f; }
inline int Pick(const Cand* c, int n, uintptr_t curId, float stickBonus) {
    int best = -1; float bestScore = 0.0f;
    for (int i = 0; i < n; ++i) {
        float s = Score(c[i]);
        if (c[i].id == curId) s -= stickBonus;
        if (best < 0 || s < bestScore) { best = i; bestScore = s; }
    }
    return best;
}

// ---------------------------------------------------------------------------
// Shared state between overlay MainThread and the aim control thread
// ---------------------------------------------------------------------------
std::atomic<uintptr_t> g_clientBase{0};
std::atomic<int>       g_enabled{0};
std::atomic<int>       g_keyVk{1};
std::atomic<bool>      g_threadStarted{false};

std::mutex             g_pubMu;
NyxAimReadOnlyStatus   g_pub;
NyxAimReadOnlyStatus   g_snap; // MainThread copy returned by GetStatus()

void PublishStatus(int phase, uintptr_t target, uint32_t id, float ang, float dist,
                   int cands, int scanned, int calibrated, int look, int held,
                   unsigned long long strokes)
{
    std::lock_guard<std::mutex> lk(g_pubMu);
    g_pub.phase = phase;
    g_pub.target = target;
    g_pub.targetId = id;
    g_pub.angleDeg = ang;
    g_pub.distM = dist;
    g_pub.candidates = cands;
    g_pub.scanned = scanned;
    g_pub.calibrated = calibrated;
    g_pub.lookActive = look;
    g_pub.keyHeld = held;
    g_pub.strokes = strokes;
    g_pub.writes = 0;
}

// ---------------------------------------------------------------------------
// Calibration persistence (%TEMP%\nyx_aim_cal.ini) so a new injection reuses the
// measured gain instead of running calibration pulses again.
// ---------------------------------------------------------------------------
void CalFilePath(char path[MAX_PATH])
{
    char tmp[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmp);
    snprintf(path, MAX_PATH, "%snyx_aim_cal.ini", tmp);
}

void LoadAimCal()
{
    aimhc::LoadTuneFromTemp();
    {
        const aimhc::Tune& ht = aimhc::T();
        NyxLog("aim+ mx HOST tune trace=%d leadMs=%.1f qy=%.4f qp=%.4f margin=%.2f maxQ=%d maxPend=%.0f minIntMs=%.1f expMs=%.0f",
               ht.trace ? 1 : 0, ht.leadMs, ht.qy, ht.qp, ht.margin, ht.maxQuanta,
               ht.maxPending, ht.minIntervalMs, ht.expireMs);
    }
    Cfg& g = aimx::Get();
    char path[MAX_PATH]; CalFilePath(path);
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) return;
    int cal = GetPrivateProfileIntA("cal", "calib", 0, path);
    int ver = GetPrivateProfileIntA("cal", "calibVer", 0, path);
    if (cal != 1 || ver < 3) return;
    char buf[64] = {};
    GetPrivateProfileStringA("cal", "pxPerDeg", "0", buf, sizeof(buf), path);
    float gy = (float)atof(buf);
    GetPrivateProfileStringA("cal", "pxPerDegP", "0", buf, sizeof(buf), path);
    float gp = (float)atof(buf);
    if (!(gy > 0.5f && gy < 500.0f) || !(gp > 0.5f && gp < 500.0f)) return;
    g.calib = 1; g.calibVer = 3;
    g.pxPerDeg = gy; g.pxPerDegP = gp;
    g.dirX = GetPrivateProfileIntA("cal", "dirX", 1, path);
    g.dirY = GetPrivateProfileIntA("cal", "dirY", 1, path);
    g.latTicks = GetPrivateProfileIntA("cal", "latTicks", 2, path);
    GetPrivateProfileStringA("cal", "sensCal", "0", buf, sizeof(buf), path);
    g.sensCal = (float)atof(buf);
    GetPrivateProfileStringA("cal", "ratioCal", "0", buf, sizeof(buf), path);
    g.ratioCal = (float)atof(buf);
    NyxLog("aim+ mx cal loaded: pxPerDeg=%.2f pxPerDegP=%.2f dir=%d/%d lat=%d",
           g.pxPerDeg, g.pxPerDegP, g.dirX, g.dirY, g.latTicks);
}

void SaveAimCal()
{
    Cfg& g = aimx::Get();
    char path[MAX_PATH]; CalFilePath(path);
    char buf[64];
    WritePrivateProfileStringA("cal", "calib", "1", path);
    WritePrivateProfileStringA("cal", "calibVer", "3", path);
    snprintf(buf, sizeof(buf), "%.4f", g.pxPerDeg);  WritePrivateProfileStringA("cal", "pxPerDeg", buf, path);
    snprintf(buf, sizeof(buf), "%.4f", g.pxPerDegP); WritePrivateProfileStringA("cal", "pxPerDegP", buf, path);
    snprintf(buf, sizeof(buf), "%d", g.dirX);        WritePrivateProfileStringA("cal", "dirX", buf, path);
    snprintf(buf, sizeof(buf), "%d", g.dirY);        WritePrivateProfileStringA("cal", "dirY", buf, path);
    snprintf(buf, sizeof(buf), "%d", g.latTicks);    WritePrivateProfileStringA("cal", "latTicks", buf, path);
    snprintf(buf, sizeof(buf), "%.4f", g.sensCal);   WritePrivateProfileStringA("cal", "sensCal", buf, path);
    snprintf(buf, sizeof(buf), "%.4f", g.ratioCal);  WritePrivateProfileStringA("cal", "ratioCal", buf, path);
}

// ---------------------------------------------------------------------------
// Entity scan / sticky-lock selection (old aim_worker.impl.h mode 5 path)
// ---------------------------------------------------------------------------
struct ScanOut {
    bool     have = false;
    TargetRec tr{};
    uintptr_t sel = 0;
    float    ang = 0.0f;
    float    dist = 0.0f;
    int      candidates = 0;
    int      scanned = 0;
};

uintptr_t g_lockedEntity = 0;
uint32_t  g_lockedKey    = 0;
DWORD     g_lockSeenAt   = 0;

void ResetLock()
{
    g_lockedEntity = 0;
    g_lockedKey = 0;
    g_lockSeenAt = 0;
}

bool ScanAndSelect(uint8_t* base, const float view[16], const float camPos[3],
                   const float fwd[3], uint32_t selfId, int gameW, int gameH,
                   DWORD nowMs, uint64_t nowUs, ScanOut& out)
{
    out = ScanOut{};
    const Cfg& c = aimx::Get();

    uintptr_t t1 = 0, dict = 0, tbl = 0, arr = 0;
    if (!ReadHost<uintptr_t>((uintptr_t)base + 0x17DFCB8, t1) || !t1 ||
        !ReadHost<uintptr_t>(t1 + 0x08, dict) || !dict ||
        !ReadHost<uintptr_t>(dict + 0x08, tbl) || !tbl ||
        !ReadHost<uintptr_t>(tbl + 0x08, arr) || !arr) {
        return false;
    }
    int bucketCount = 0;
    if (!ReadHost<int>(arr + 0x08, bucketCount) || bucketCount <= 0 || bucketCount > 0x100000)
        return false;

    Cand cand[kMaxTargets];
    float candHead[kMaxTargets][3];
    int n = 0;
    int totalTargets = 0;
    bool lockInPlay = false, lockDead = false, lockKeyGone = false;
    TargetRec holdTr{};
    bool holdHave = false;

    const float fx = fwd[0], fy = fwd[1], fz = fwd[2];

    int visited = 0;
    for (int bi = 0; bi < bucketCount && visited < 100000; ++bi)
    {
        uintptr_t node = 0;
        if (!ReadHost<uintptr_t>(arr + 0x10 + (size_t)bi * 8, node)) continue;
        for (int guard = 0; node && guard < 4096 && visited < 100000; ++guard)
        {
            ++visited;
            uintptr_t ent = 0;
            ReadHost<uintptr_t>(node + 0x08, ent);
            if (ent)
            {
                int id = 0; uint8_t alive = 0, dead = 0, team = 0;
                if (ReadHost<int>(ent + 0x28, id) && id != 0 &&
                    ReadHost<uint8_t>(ent + 0x2E, alive) &&
                    ReadHost<uint8_t>(ent + 0x2F, dead) &&
                    ReadHost<uint8_t>(ent + 0x30, team))
                {
                    ++totalTargets;
                    // Hard self filter: entity id is the player object pointer on this host.
                    if (selfId && (uint32_t)id == selfId) goto next_node;

                    const bool isLockEnt = (g_lockedEntity && ent == g_lockedEntity);
                    if (isLockEnt) {
                        if (g_lockedKey && (unsigned)id != g_lockedKey) lockKeyGone = true;
                        else if (dead || !alive) lockDead = true;
                        else { lockInPlay = true; g_lockSeenAt = nowMs; }
                    }

                    // Read the head once: also needed for the mode-5 hold target when
                    // the locked player is momentarily filtered by cone/team/visible.
                    {
                        Vec3 head{};
                        bool headOk = ReadHost<Vec3>(ent + 0x38, head) &&
                                      std::isfinite(head.x) && std::isfinite(head.y) && std::isfinite(head.z);
                        float dx = head.x - camPos[0];
                        float dy = head.y - camPos[1];
                        float dz = head.z - camPos[2];
                        float dist = std::sqrt(dx*dx + dy*dy + dz*dz);
                        bool distOk = std::isfinite(dist) && dist > 1e-3f;

                        if (isLockEnt && !lockKeyGone && !lockDead && alive && !dead &&
                            headOk && distOk) {
                            holdTr = TargetRec{};
                            holdTr.entity = ent;
                            holdTr.key = (uint32_t)id;
                            holdTr.head[0] = head.x; holdTr.head[1] = head.y; holdTr.head[2] = head.z;
                            holdTr.root[0] = holdTr.neck[0] = head.x;
                            holdTr.root[1] = holdTr.neck[1] = head.y;
                            holdTr.root[2] = holdTr.neck[2] = head.z;
                            holdTr.dist = dist;
                            holdTr.atUs = nowUs;
                            holdTr.dead = dead; holdTr.team = team;
                            holdTr.knocked = 0;
                            holdHave = true;
                        }

                        if (c.ignoreDead && (dead || !alive)) goto next_node;
                        if (c.ignoreTeam && team != 0) goto next_node;
                        if (!alive) goto next_node;
                        if (!headOk || !distOk) goto next_node;
                        if (!(dist <= c.maxDistM)) goto next_node;

                        bool isLocked = (g_lockedEntity && ent == g_lockedEntity &&
                                         (!g_lockedKey || (unsigned)id == g_lockedKey));
                        float dot = (dx*fx + dy*fy + dz*fz) / dist;
                        if (dot > 1.0f) dot = 1.0f;
                        if (dot < -1.0f) dot = -1.0f;
                        float ang = std::acos(dot) * 57.29577951308232f;
                        float lim = c.fovDeg;
                        if (isLocked) lim += 6.0f;
                        if (!(ang <= lim)) goto next_node;

                        if (c.requireVisible) {
                            const float* m = view;
                            float cx = head.x*m[0] + head.y*m[4] + head.z*m[8]  + m[12];
                            float cy = head.y*m[5] + head.x*m[1] + head.z*m[9]  + m[13];
                            float cw = head.x*m[3] + head.y*m[7] + head.z*m[11] + m[15];
                            if (cw < 0.001f) goto next_node;
                            if (gameW > 1 && gameH > 1) {
                                float hw = gameW * 0.5f, hh = gameH * 0.5f;
                                float sx = hw + hw * cx / cw;
                                float sy = hh - hh * cy / cw;
                                if (sx < 0.0f || sx > (float)gameW || sy < 0.0f || sy > (float)gameH)
                                    goto next_node;
                            }
                        }

                        cand[n] = Cand{ ang, dist, ent, (unsigned)id };
                        candHead[n][0] = head.x; candHead[n][1] = head.y; candHead[n][2] = head.z;
                        ++n;
                        if (n >= kMaxTargets) goto scan_done;
                    }
                }
            }
        next_node:
            uintptr_t next = 0;
            ReadHost<uintptr_t>(node + 0x10, next);
            node = next;
        }
    }
scan_done:

    int pick = -1;
    bool hold = false;
    if (g_lockedEntity) {
        bool lockGone = lockDead || lockKeyGone;
        if (!lockGone) {
            for (int i = 0; i < n; ++i)
                if (cand[i].id == g_lockedEntity && (!g_lockedKey || cand[i].key == g_lockedKey)) { pick = i; break; }
            if (pick < 0 && (lockInPlay || (g_lockSeenAt && nowMs - g_lockSeenAt < 400))) hold = true;
        }
        if (pick < 0 && !hold) {
            ResetLock();
        }
    }
    if (!g_lockedEntity && pick < 0 && !hold) {
        pick = Pick(cand, n, (uintptr_t)0, 0.0f);
        if (pick >= 0) {
            g_lockedEntity = cand[pick].id;
            g_lockedKey = cand[pick].key;
            g_lockSeenAt = nowMs;
        }
    }

    out.candidates = n;
    out.scanned = totalTargets;

    if (pick >= 0) {
        out.have = true;
        out.sel = cand[pick].id;
        out.ang = cand[pick].angDeg;
        out.dist = cand[pick].distM;
        out.tr.entity = cand[pick].id;
        out.tr.key = cand[pick].key;
        out.tr.head[0] = candHead[pick][0]; out.tr.head[1] = candHead[pick][1]; out.tr.head[2] = candHead[pick][2];
        out.tr.root[0] = out.tr.neck[0] = out.tr.head[0];
        out.tr.root[1] = out.tr.neck[1] = out.tr.head[1];
        out.tr.root[2] = out.tr.neck[2] = out.tr.head[2];
        out.tr.dist = cand[pick].distM;
        out.tr.atUs = nowUs;
    } else if (hold && c.mode == 5 && g_lockedEntity && holdHave) {
        // Mode 5 keeps steering to the held target while momentarily filtered.
        out.have = true;
        out.sel = g_lockedEntity;
        out.tr = holdTr;
        out.dist = holdTr.dist;
        float dx = holdTr.head[0] - camPos[0];
        float dy = holdTr.head[1] - camPos[1];
        float dz = holdTr.head[2] - camPos[2];
        float len = std::sqrt(dx*dx + dy*dy + dz*dz);
        float dot = len > 1e-4f ? (dx*fx + dy*fy + dz*fz) / len : 1.0f;
        if (dot > 1.0f) dot = 1.0f; if (dot < -1.0f) dot = -1.0f;
        out.ang = std::acos(dot) * 57.29577951308232f;
    } else {
        out.have = false;
        out.sel = 0;
    }
    return true;
}

// ---------------------------------------------------------------------------
// Aim control thread (240 Hz timer-paced, 60 Hz virtual frame scan/calibration)
// ---------------------------------------------------------------------------
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

DWORD WINAPI AimThreadProc(LPVOID)
{
    LoadAimCal();
    aimx::UpdateWnd();

    HANDLE hTimer = CreateWaitableTimerExW(nullptr, nullptr,
                                           CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    uint64_t nextTickUs = aimx::NowUs();
    uint64_t lastFrameUs = 0;
    uint64_t lastCalUs = 0;
    DWORD lastWndCheck = GetTickCount();
    DWORD lastLogMs = 0;
    uint32_t gen = 0;

    bool wasEnabled = false;
    bool wasKeyHeld = false;
    bool wasLook = false;
    bool wasCalibrated = false;
    uint64_t gsBadSinceUs = 0;
    bool gsLostLogged = false;

    ScanOut scan{};
    bool haveTr = false;
    bool lastKeyHeld = false;

    for (;;)
    {
        bool en = g_enabled.load(std::memory_order_relaxed) != 0;
        int keyVk = g_keyVk.load(std::memory_order_relaxed);
        uint64_t nowUs = aimx::NowUs();
        DWORD nowMs = GetTickCount();

        if (!en) {
            if (wasEnabled) {
                aimx::InputRelease();
                ResetLock();
                haveTr = false;
                NyxLog("aim+ read-only idle (mode 5 input, guest writes=0)");
                PublishStatus(0, 0, 0, 0.0f, 0.0f, 0, 0, 0, 0, 0, aimx::MxSentOk);
                wasEnabled = false;
                wasKeyHeld = false; wasLook = false; wasCalibrated = false;
                gsBadSinceUs = 0; gsLostLogged = false;
            }
            Sleep(8);
            nextTickUs = aimx::NowUs();
            continue;
        }

        if (!wasEnabled) {
            wasEnabled = true;
            wasKeyHeld = false; wasLook = false; wasCalibrated = false;
            gsBadSinceUs = 0; gsLostLogged = false;
            lastFrameUs = 0; lastCalUs = 0; gen = 0; haveTr = false;
            NyxLog("aim+ read-only active (mode 5 input strokes, keyVk=%d, guest writes=0)", keyVk);
        }

        HMODULE client = (HMODULE)g_clientBase.load(std::memory_order_relaxed);
        uint8_t* base = (uint8_t*)client;

        if (nowMs - lastWndCheck >= 1000) {
            lastWndCheck = nowMs;
            aimx::UpdateWnd();
        }
        int fg = 0, vis = -1; POINT pt{};
        bool lookOn = aimx::PlayerWnd ? aimx::LookActive(&fg, &vis, &pt) : false;

        const bool keyHeld = (keyVk > 0) && ((GetAsyncKeyState(keyVk) & 0x8000) != 0);

        // ---- GameState read (host read-only) ---------------------------------
        bool gsOk = false;
        float view[16] = {};
        float camPos[3] = {};
        int gameW = 0, gameH = 0;
        uint32_t selfId = 0;
        if (base) {
            int32_t cctorState = 0;
            if (ReadHost<int32_t>((uintptr_t)base + 0x17D90E8, cctorState) && cctorState == 1) {
                uint8_t* gs = base + 0x17D90F0;
                uint8_t valid = 0;
                if (ReadHost<uint8_t>((uintptr_t)gs + 0x70, valid) && valid) {
                    uint32_t lp32 = 0;
                    ReadHost<uint32_t>((uintptr_t)gs + 0xB8, lp32);
                    selfId = lp32;
                    Vec3 lp{};
                    if (HostRead((uintptr_t)gs + 0x74, view, sizeof(view)) &&
                        ReadHost<Vec3>((uintptr_t)gs + 0xC0, lp) &&
                        std::isfinite(lp.x) && std::isfinite(lp.y) && std::isfinite(lp.z)) {
                        camPos[0] = lp.x; camPos[1] = lp.y; camPos[2] = lp.z;
                        ReadHost<int>((uintptr_t)gs + 0x68, gameW);
                        ReadHost<int>((uintptr_t)gs + 0x6C, gameH);
                        gsOk = true;
                    }
                }
            }
        }

        float fwd[3] = {0.0f, 0.0f, 1.0f};
        float cur[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        bool fwdOk = false;
        if (gsOk) {
            fwdOk = aimx::CamFwdVP(view, fwd);
            if (fwdOk) QuatFromForward(fwd, cur);
        }

        Cfg& c = aimx::Get();
        bool calibrated = (c.calib == 1 && c.calibVer >= 3);

        // virtual ~60 Hz frame for entity scan / calibration step
        bool newFrame = (lastFrameUs == 0) || (nowUs - lastFrameUs >= 16000ull);
        if (newFrame) {
            lastFrameUs = nowUs;
            ++gen;
        }

        if (!gsOk || !fwdOk) {
            // The client briefly flips the GameState valid byte while refreshing the
            // struct (~0.3% of reads at 240 Hz). Treat a short invalid window as a torn
            // read and skip the tick instead of releasing/logging on every refresh.
            if (gsBadSinceUs == 0) gsBadSinceUs = nowUs;
            if (nowUs - gsBadSinceUs >= 200000ull) {
                if (!gsLostLogged) {
                    gsLostLogged = true;
                    NyxLog("aim+ input waiting for game state");
                }
                aimx::InputRelease();
                haveTr = false;
                PublishStatus(2, 0, 0, 0.0f, 0.0f, 0, 0, calibrated ? 1 : 0,
                              lookOn ? 1 : 0, keyHeld ? 1 : 0, aimx::MxSentOk);
            }
        } else {
            gsBadSinceUs = 0;
            gsLostLogged = false;
            if (newFrame) {
                if (keyHeld) {
                    scan = ScanOut{};
                    ScanAndSelect(base, view, camPos, fwd, selfId, gameW, gameH, nowMs, nowUs, scan);
                    haveTr = scan.have;
                } else {
                    ResetLock();
                    haveTr = false;
                    scan = ScanOut{};
                }
            }

            if (!keyHeld) {
                // key up path: release any steering, run self-calibration when needed
                ResetLock();
                haveTr = false;
                aimx::InputRelease();
                if (!calibrated && lookOn && newFrame && (nowUs - lastCalUs >= 16000ull)) {
                    lastCalUs = nowUs;
                    aimx::InputCalib(view, cur);
                    if (aimx::g_inputCalDirty.exchange(false)) {
                        SaveAimCal();
                        NyxLog("aim+ mx CAL saved");
                    }
                }
                calibrated = (c.calib == 1 && c.calibVer >= 3);
                PublishStatus(calibrated ? 1 : 5, 0, 0, 0.0f, 0.0f,
                              scan.candidates, scan.scanned, calibrated ? 1 : 0,
                              lookOn ? 1 : 0, 0, aimx::MxSentOk);
            } else if (!haveTr || !scan.have) {
                aimx::InputRelease();
                PublishStatus(3, 0, 0, 0.0f, 0.0f,
                              scan.candidates, scan.scanned, calibrated ? 1 : 0,
                              lookOn ? 1 : 0, 1, aimx::MxSentOk);
            } else if (!calibrated) {
                aimx::InputRelease();
                PublishStatus(5, scan.sel, scan.tr.key, scan.ang, scan.dist,
                              scan.candidates, scan.scanned, 0,
                              lookOn ? 1 : 0, 1, aimx::MxSentOk);
            } else if (!lookOn) {
                // Keep the controller reset while BlueStacks is not in F1 look mode; mouse
                // strokes would otherwise only move the desktop cursor.
                aimx::InputTick(0, cur, view, gen, scan.tr, c, camPos, gameW, gameH);
                PublishStatus(6, scan.sel, scan.tr.key, scan.ang, scan.dist,
                              scan.candidates, scan.scanned, 1,
                              0, 1, aimx::MxSentOk);
            } else {
                aimx::InputTick(0, cur, view, gen, scan.tr, c, camPos, gameW, gameH);
                PublishStatus(4, scan.sel, scan.tr.key, scan.ang, scan.dist,
                              scan.candidates, scan.scanned, 1,
                              lookOn ? 1 : 0, 1, aimx::MxSentOk);
                if (nowMs - lastLogMs >= 1000) {
                    lastLogMs = nowMs;
                    NyxLog("aim+ mode=5 tgts=%d/%d sel=%llX lock=%llX ang=%.2f pd=%.1f strokes=%u wrote=0 guest writes=0 look=%d",
                           scan.candidates, scan.scanned, (unsigned long long)scan.sel,
                           (unsigned long long)g_lockedEntity, scan.ang, scan.dist,
                           aimx::MxSentOk, lookOn ? 1 : 0);
                }
            }
        }

        // periodic transition logs for visibility / calibration
        if (lookOn != wasLook) {
            wasLook = lookOn;
            NyxLog("aim+ input look mode %s (fg=%d vis=%d)", lookOn ? "ON" : "OFF", fg, vis);
        }
        if (calibrated != wasCalibrated) {
            wasCalibrated = calibrated;
            if (calibrated)
                NyxLog("aim+ input calibrated pxPerDeg=%.2f pxPerDegP=%.2f dir=%d/%d lat=%d",
                       c.pxPerDeg, c.pxPerDegP, c.dirX, c.dirY, c.latTicks);
        }
        if (keyHeld != wasKeyHeld) {
            wasKeyHeld = keyHeld;
        }

        // 240 Hz pacing with a high-resolution waitable timer (4 ms tick; InputTick
        // applies its own AimInputHz gate too).
        nextTickUs += 4000ull;
        uint64_t tn = aimx::NowUs();
        if (tn >= nextTickUs) { nextTickUs = tn; continue; }
        if (hTimer) {
            LARGE_INTEGER due;
            due.QuadPart = -(LONGLONG)((nextTickUs - tn) * 10ull);
            SetWaitableTimerEx(hTimer, &due, 0, 0, nullptr, nullptr, 0);
            WaitForSingleObject(hTimer, 5);
        } else {
            Sleep(1);
        }
    }
    if (hTimer) CloseHandle(hTimer);
    return 0;
}

} // namespace

void NyxAimReadOnly_Tick(HMODULE client, bool enabled, int keyVk)
{
    g_clientBase.store((uintptr_t)client, std::memory_order_relaxed);
    g_keyVk.store(keyVk, std::memory_order_relaxed);
    g_enabled.store(enabled ? 1 : 0, std::memory_order_relaxed);
    if (!g_threadStarted.exchange(true, std::memory_order_acq_rel)) {
        HANDLE th = CreateThread(nullptr, 0, AimThreadProc, nullptr, 0, nullptr);
        if (th) CloseHandle(th);
    }
    std::lock_guard<std::mutex> lk(g_pubMu);
    g_snap = g_pub;
}

const NyxAimReadOnlyStatus& NyxAimReadOnly_GetStatus()
{
    return g_snap;
}
