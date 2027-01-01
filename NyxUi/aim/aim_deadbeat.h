#pragma once
// aim/aim_deadbeat.h - v74/v75 law 6: one-shot-per-boundary deadbeat controller.
// Pure math header (no Windows.h): included by aim_input.h and tools/d6_sim.cpp.
//
// Control (AimVelLaw=6), once per look boundary (v77 constants derived from live T):
//   window  [NextBoundary-0.6*T, NextBoundary-0.5ms]  (~4.2 ms at T=6.96)
//   t_arr   = NextBoundary + 0.88*T, tau = t_arr - now  (~6.1 ms at T=6.96)
//   T*      = HeadPred at t_arr (optionally scale the velocity lead)
//   anchor  = newest quat sample if it is >= 0.8*T after the previous boundary
//             (ramp finished), else skip this boundary and let law 3 handle the tick
//   target  = OrbitSolve(anchor, T*)
//   need    = wrap180(target - anchor)  (deg)
//   U       = argmin | |U| * g * eta(|U|) - |need| | (inverse eta table), |U| <= 40
//   send    = ceil(|U|/20) MxSend calls in the same tick when |U| > 20, else one
//
// Gain (v75): fixed from ini AimCtrlGainY/P (no online gain update during an episode).
//
// Guards:
//   PLL not locked              -> run law 3 that tick
//   |err| > 3 deg twice in a row -> blend back to law 3 for the episode
//   anchor not settled (ramp)   -> skip boundary, run law 3 that tick
//   |need| > 6 deg              -> skip shot, run law 3 that tick
//   |U| > 40                    -> clamp to 40
#include "aim_pred.h"
#include <cmath>
#include <cstdint>
#include <cstring>

namespace aimdb {

inline double Wrap180(double d) {
    while (d > 180.0) d -= 360.0;
    while (d <= -180.0) d += 360.0;
    return d;
}

inline float ClampF(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

// Measured look-tick rotation gain roll-off by lump size |U| (counts):
// <=20 x1.00, <=52 x0.72, <=100 x0.56, >100 x0.70.
inline double LumpEta(int U) {
    const int a = U < 0 ? -U : U;
    if (a <= 20) return 1.00;
    if (a <= 52) return 0.72;
    if (a <= 100) return 0.56;
    return 0.70;
}

inline void NormalizeQuat(const float in[4], float out[4]) {
    if (!in) { out[0] = out[1] = out[2] = 0.0f; out[3] = 1.0f; return; }
    double n2 = (double)in[0] * in[0] + (double)in[1] * in[1] +
                (double)in[2] * in[2] + (double)in[3] * in[3];
    if (!(n2 > 1e-12) || !std::isfinite(n2)) { out[0] = out[1] = out[2] = 0.0f; out[3] = 1.0f; return; }
    const float inv = (float)(1.0 / std::sqrt(n2));
    for (int k = 0; k < 4; ++k) out[k] = in[k] * inv;
}

// Unity yaw/pitch convention used by RotFromYawPitch/ForwardToYawPitch.
inline void QuatFromYawPitch(float yawDeg, float pitchDeg, float q[4]) {
    const double y = (double)yawDeg * 0.5 * 0.017453292519943295;
    const double p = (double)pitchDeg * 0.5 * 0.017453292519943295;
    const double sy = std::sin(y), cy = std::cos(y);
    const double sp = std::sin(p), cp = std::cos(p);
    q[0] = (float)(cy * sp);
    q[1] = (float)(sy * cp);
    q[2] = (float)(-sy * sp);
    q[3] = (float)(cy * cp);
}

struct QSample {
    uint64_t tUs = 0;
    float q[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
    float yaw = 0.0f, pitch = 0.0f;
};

struct Result {
    int   mode = 0;        // 0 idle / no command, 1 law-6 deadbeat shot, 2 fallback law 3
    int   guard = 0;       // 0 none, 1 PLL unlocked, 2 repeated plateau error, 3 anchor ramp, 4 |need|>6
    bool  boundary = false;
    bool  clamped = false;
    float pbMs = 0.0f;     // NextBoundary - now (ms)
    float tauMs = 0.0f;    // t_arr - now (ms)
    float winLoMs = 0.0f;  // v77: derived capture window low edge (ms before boundary)
    float winHiMs = 0.0f;  // v77: derived capture window high edge (ms before boundary)
    float tauAfterMs = 0.0f; // v77: derived t_arr offset after boundary (ms)
    float tgtY = 0.0f, tgtP = 0.0f;
    float anchorY = 0.0f, anchorP = 0.0f;
    float needY = 0.0f, needP = 0.0f;
    int   Uy = 0, Up = 0;
    float errY = 0.0f, errP = 0.0f;
    float gY = 0.105f, gP = 0.060f;
    float pll = 0.0f;      // diagnostic passed through (PLL last error ms)
};

// Split a signed mouse-count pair into strokes of at most 20 counts per axis.
// The chunks sum to exactly (dx, dy); returns the number of strokes (0 if both 0).
inline int SplitCounts(int dx, int dy, int outX[8], int outY[8]) {
    if (!dx && !dy) return 0;
    const int ax = dx < 0 ? -dx : dx;
    const int ay = dy < 0 ? -dy : dy;
    int nx = ax > 20 ? (ax + 19) / 20 : 1;
    int ny = ay > 20 ? (ay + 19) / 20 : 1;
    int n = nx > ny ? nx : ny;
    if (n > 8) n = 8;   // U is clamped to 40, so ceil(40/20) = 2
    int rx = dx, ry = dy;
    for (int k = 0; k < n; ++k) {
        const int left = n - k;
        const int cx = rx / left;
        const int cy = ry / left;
        outX[k] = cx; outY[k] = cy;
        rx -= cx; ry -= cy;
    }
    return n;
}

struct Deadbeat {
    static const int SN = 256;
    QSample ring[SN];
    int ridx = 0, rn = 0;

    aimpred::HeadPred pred;
    uintptr_t targetEnt = 0;
    bool haveHead = false;
    float lastHead[3] = {};

    // fixed gain from ini AimCtrlGainY/P (deg per mouse count, camera sign); no online update
    float gY = 0.105f, gP = 0.060f;

    // previous shot, consumed at the next boundary's anchor check
    bool  havePrevShot = false;
    uint64_t prevBoundaryUs = 0;
    float prevTgtY = 0.0f, prevTgtP = 0.0f;
    float prevAnchorY = 0.0f, prevAnchorP = 0.0f;   // anchor just before the shot
    int   prevUy = 0, prevUp = 0;

    // one shot per boundary latch
    bool  haveHandled = false;
    uint64_t handledBoundaryUs = 0;

    // guards
    int   errBigY = 0, errBigP = 0;
    bool  blendToLaw3 = false;

    // tunables (v77: window/tau derived from the live period T in OnTick)
    float tauAfterMs = 0.0f;  // 0 = derive 0.88*T; >0 legacy simulator override (d6_sim)
    float leadScale = 1.0f;

    void Clear() {
        pred.Clear();
        ridx = rn = 0;
        targetEnt = 0;
        haveHead = false;
        lastHead[0] = lastHead[1] = lastHead[2] = 0.0f;
        gY = 0.105f; gP = 0.060f;
        havePrevShot = false; prevBoundaryUs = 0;
        prevTgtY = prevTgtP = 0.0f;
        prevAnchorY = prevAnchorP = 0.0f;
        prevUy = prevUp = 0;
        haveHandled = false; handledBoundaryUs = 0;
        errBigY = errBigP = 0; blendToLaw3 = false;
    }

    // v75: fixed per-axis gain from ini AimCtrlGainY/P (no online learning in an episode).
    void SetGain(float gy, float gp) {
        if (gy >= 0.03f && gy <= 0.25f) gY = gy;
        if (gp >= 0.02f && gp <= 0.25f) gP = gp;
    }

    // Reset per-target tracking; gain stays fixed from ini.
    void ResetTarget(uintptr_t ent) {
        if (ent == targetEnt) return;
        pred.Clear();
        targetEnt = ent;
        haveHead = false;
        havePrevShot = false;
        haveHandled = false;
        handledBoundaryUs = 0;
        errBigY = errBigP = 0;
        blendToLaw3 = false;
    }

    void SampleQuat(uint64_t tUs, const float q[4], float yawDeg, float pitchDeg) {
        if (!q) return;
        QSample s;
        s.tUs = tUs;
        NormalizeQuat(q, s.q);
        s.yaw = yawDeg; s.pitch = pitchDeg;
        if (rn > 0) {
            const QSample& last = ring[(ridx - 1 + SN) % SN];
            if (tUs <= last.tUs) return;
        }
        ring[ridx] = s;
        ridx = (ridx + 1) % SN;
        if (rn < SN) ++rn;
    }

    void UpdateHead(uintptr_t ent, const float head[3], uint64_t atUs) {
        if (!head) return;
        if (ent != targetEnt) ResetTarget(ent);
        pred.Update(ent, head, atUs);
        lastHead[0] = head[0]; lastHead[1] = head[1]; lastHead[2] = head[2];
        haveHead = true;
    }

    bool PredictAt(uint64_t tUs, float out[3]) const {
        if (pred.valid && pred.PredictAt(tUs, out)) {
            if (leadScale != 1.0f) {
                // Scale the velocity lead (out - pos) by leadScale.
                for (int k = 0; k < 3; ++k) out[k] = pred.pos[k] + (out[k] - pred.pos[k]) * leadScale;
            }
            return true;
        }
        if (haveHead) {
            out[0] = lastHead[0]; out[1] = lastHead[1]; out[2] = lastHead[2];
            return true;
        }
        return false;
    }

    // v75 anchor: newest quat sample, accepted only once the previous lump's ramp has
    // finished (sample >= 0.8*T after the previous boundary).  No chunk/0.1075 reconstruction.
    bool FindAnchor(uint64_t nowUs, uint64_t nextB, double periodUs,
                    float aq[4], float& ay, float& ap) const {
        const uint64_t P = (uint64_t)std::llround(periodUs);
        uint64_t prevB = nextB > P ? nextB - P : 0;
        if (havePrevShot && prevBoundaryUs > 0 && nextB >= prevBoundaryUs &&
            nextB - prevBoundaryUs <= P + P / 2) {
            prevB = prevBoundaryUs;
        }
        const uint64_t settledUs = prevB + (uint64_t)std::llround(0.8 * periodUs);
        const QSample* newest = nullptr;
        for (int k = 0; k < rn; ++k) {
            const QSample& s = ring[(ridx - 1 - k + SN) % SN];
            if (s.tUs <= nowUs) { newest = &s; break; }
        }
        if (!newest || newest->tUs < settledUs) return false;
        std::memcpy(aq, newest->q, sizeof(float) * 4);
        ay = newest->yaw; ap = newest->pitch;
        return true;
    }

    Result OnTick(uint64_t nowUs, uint64_t nextBoundaryUsIn, double periodUs, bool pllLocked,
                  const float pivot[3], const float camPos[3],
                  const float curQ[4], float curYaw, float curPitch, float pllVal) {
        Result r;
        r.gY = gY; r.gP = gP; r.pll = pllVal;
        (void)curYaw; (void)curPitch;   // v75: anchor is the newest quat sample
        if (!(periodUs > 1000.0 && periodUs < 100000.0)) periodUs = 33000.0;
        // v77: derive the law-6 capture window and arrival horizon from the live T.
        const double periodMs = periodUs * 1e-3;
        const double windowHiMs = 0.5;
        const double windowLoMs = 0.6 * periodMs;
        const double tauAfter = (tauAfterMs > 0.0f) ? (double)tauAfterMs : 0.88 * periodMs;
        r.winLoMs = (float)windowLoMs;
        r.winHiMs = (float)windowHiMs;
        r.tauAfterMs = (float)tauAfter;
        // Free-run the predicted boundary grid across boundaries where the engine did
        // not move (zero-count look ticks produce no PLL edge): if the PLL's predicted
        // boundary is already past, advance by whole periods to the next grid slot.
        const uint64_t P = (uint64_t)std::llround(periodUs);
        uint64_t nextBoundaryUs = nextBoundaryUsIn;
        if (nowUs >= nextBoundaryUs && P > 0) {
            const uint64_t steps = (nowUs - nextBoundaryUs) / P + 1;
            nextBoundaryUs += steps * P;
        }
        const int64_t dNext = (int64_t)nextBoundaryUs - (int64_t)nowUs;
        r.pbMs = (float)((double)dNext * 1e-3);

        if (!pllLocked) {
            // Guard 1: no phase lock -> delegate every tick to law 3.
            havePrevShot = false; haveHandled = false;
            r.mode = 2; r.guard = 1;
            return r;
        }
        if (blendToLaw3) {
            r.mode = 2; r.guard = 2;
            return r;
        }

        // One control shot per look boundary, in [nextB-0.6*T, nextB-0.5ms].
        // dNext = nextB - now, so now in [nextB-windowLoMs, nextB-windowHiMs] means
        // dNext in [+windowHiMs, +windowLoMs] (the boundary is still ahead of us).
        const int64_t loUs = std::llround(windowLoMs * 1000.0);
        const int64_t hiUs = std::llround(windowHiMs * 1000.0);
        if (!(dNext >= hiUs && dNext <= loUs)) return r;
        if (haveHandled && handledBoundaryUs == nextBoundaryUs) return r;
        haveHandled = true; handledBoundaryUs = nextBoundaryUs;
        r.boundary = true;

        // v77: t_arr = nextBoundary + 0.88*T.
        const uint64_t tArrUs = nextBoundaryUs + (uint64_t)std::llround(tauAfter * 1000.0);
        r.tauMs = (float)((double)((int64_t)tArrUs - (int64_t)nowUs) * 1e-3);

        // Anchor: newest quat sample only once it is >= 0.8*T after the previous boundary
        // (ramp finished); otherwise skip this boundary and let law 3 handle the tick.
        float aq[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        float ay = 0.0f, ap = 0.0f;
        if (!FindAnchor(nowUs, nextBoundaryUs, periodUs, aq, ay, ap)) {
            havePrevShot = false;
            r.mode = 2; r.guard = 3;
            return r;
        }

        // Guard: repeated plateau miss -> blend back to law 3 for the episode.
        if (havePrevShot) {
            const bool adjacent = prevBoundaryUs > 0 && nextBoundaryUs >= prevBoundaryUs &&
                                  nextBoundaryUs - prevBoundaryUs <= P + P / 2;
            if (adjacent) {
                const double eY = Wrap180((double)prevTgtY - (double)ay);
                const double eP = Wrap180((double)prevTgtP - (double)ap);
                r.errY = (float)eY; r.errP = (float)eP;

                if (std::fabs(eY) > 3.0) ++errBigY; else errBigY = 0;
                if (std::fabs(eP) > 3.0) ++errBigP; else errBigP = 0;
                if (errBigY >= 2 || errBigP >= 2) {
                    blendToLaw3 = true;
                    havePrevShot = false;
                    r.mode = 2; r.guard = 2; r.gY = gY; r.gP = gP;
                    return r;
                }
            }
            havePrevShot = false;
        }
        r.gY = gY; r.gP = gP;

        // Target head at arrival; exact third-person solve against the plateau anchor.
        float T[3];
        if (!PredictAt(tArrUs, T)) return r;
        if (!pivot || !camPos) return r;
        // The current frame camPos matches the live camera orientation.  If the anchor
        // was extrapolated to the settled plateau of the previous lump, rotate the camera
        // boom into that anchor frame so OrbitSolve sees a consistent (anchor, boom) pair.
        float camAnchor[3] = { camPos[0], camPos[1], camPos[2] };
        if (curQ) {
            float Rcur[9], Ranc[9], boom[3], oc[3], ob[3];
            aimpred::RotFromQuat(curQ, Rcur);
            aimpred::RotFromQuat(aq, Ranc);
            boom[0] = camPos[0] - pivot[0];
            boom[1] = camPos[1] - pivot[1];
            boom[2] = camPos[2] - pivot[2];
            aimpred::MatTvec(Rcur, boom, oc);
            aimpred::MatVec(Ranc, oc, ob);
            camAnchor[0] = pivot[0] + ob[0];
            camAnchor[1] = pivot[1] + ob[1];
            camAnchor[2] = pivot[2] + ob[2];
        }
        float tgtY = 0.0f, tgtP = 0.0f;
        if (!aimpred::OrbitSolveQ(aq, T, pivot, camAnchor, tgtY, tgtP)) return r;
        r.tgtY = tgtY; r.tgtP = tgtP;
        r.anchorY = ay; r.anchorP = ap;
        r.needY = aimmath::AngleDiff(tgtY, ay);
        r.needP = aimmath::AngleDiff(tgtP, ap);

        // v75 guard: a large solve request is outside the one-shot envelope; skip the
        // shot and delegate this boundary to law 3.
        if (std::fabs((double)r.needY) > 6.0 || std::fabs((double)r.needP) > 6.0) {
            havePrevShot = false;
            r.mode = 2; r.guard = 4;
            return r;
        }

        long long Uy = 0, Up = 0;
        auto PickCounts = [](double needDeg, double g) -> long long {
            if (!(g > 1e-6)) g = 0.105;
            const double a = std::fabs(needDeg);
            long long bestU = 0;
            double bestErr = a;
            for (int u = 1; u <= 40; ++u) {
                const double move = (double)u * g * LumpEta(u);
                const double err = std::fabs(move - a);
                if (err < bestErr - 1e-9) { bestErr = err; bestU = u; }
            }
            return needDeg < 0.0 ? -bestU : bestU;
        };
        Uy = PickCounts((double)r.needY, (double)gY);
        Up = PickCounts((double)r.needP, (double)gP);
        if (Uy > 40) { Uy = 40; r.clamped = true; }
        if (Uy < -40) { Uy = -40; r.clamped = true; }
        if (Up > 40) { Up = 40; r.clamped = true; }
        if (Up < -40) { Up = -40; r.clamped = true; }
        r.Uy = (int)Uy; r.Up = (int)Up;

        havePrevShot = true;
        prevBoundaryUs = nextBoundaryUs;
        prevTgtY = tgtY; prevTgtP = tgtP;
        prevAnchorY = ay; prevAnchorP = ap;
        prevUy = r.Uy; prevUp = r.Up;
        r.mode = 1;
        return r;
    }
};

} // namespace aimdb
