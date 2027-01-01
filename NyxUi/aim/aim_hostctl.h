#pragma once
// Host-input mode 5: v43 quantized relay tracker (AimCtrlVar = 4).
//
// The Free Fire camera turns in discrete steps: while BlueStacks Pan sensitivity is
// fixed, every 2 mouse counts rotate the view by one fixed quantum Q (measured live:
// yaw 0.1831 deg per 2 counts, pitch ~0.0930 deg per 2 counts) and the view readback
// only moves on those grid points.  A continuous PID/kernel around such a plant keeps
// re-commanding during the input latency and walks off the grid in +/-1 count pairs,
// which is the visible left/right shake.
//
// This controller only emits EVEN counts (2 counts = 1 quantum) and tracks the exact
// signed count ledger still in flight:
//   - observed view steps are consumed from the ledger (residual accumulator so
//     smooth / split view updates also settle to the right count total);
//   - predicted post-flight camera = observed unwrapped camera + pending * Q/2;
//   - target aim = unwrapped bearing sample + velocity * (sample age + lead), where
//     the velocity is an EW estimate over the 60 Hz published head samples;
//   - relay decision: when |error| > Q/2 + margin*Q send the nearest integer number
//     of quanta toward the target (bounded by max latency budget and one stroke per
//     ~frame so strokes never batch above the linear gain region).
// Because every command is an even count, one stroke = one grid cell and there is no
// parity chatter; a stationary target settles on the nearest grid point and stays
// there; a moving target steps monotonically along the grid without reversals.
//
// Read-only: this header only does arithmetic; the caller still sends the returned
// counts through Interception (MxSend) and performs no guest memory writes.

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <Windows.h>

namespace aimhc {

struct Tune {
    bool  trace        = false;
    float leadMs       = 43.0f;   // stroke delivery horizon (ms) on top of sample age
    float qy           = 0.1831f; // yaw quantum (deg) per 2 mouse counts
    float qp           = 0.0930f; // pitch quantum (deg) per 2 mouse counts
    float margin       = 0.22f;   // extra deadband as fraction of Q (hysteresis)
    int   maxQuanta    = 3;       // max 6 counts per stroke (linear gain region)
    float maxPending   = 36.0f;   // max signed counts in flight (latency budget)
    float minIntervalMs = 10.0f;  // min gap between strokes on one axis (~game frame)
    float expireMs     = 150.0f;  // drop stale in-flight ledger after this quiet time
    float leadClampY   = 4.0f;    // cap on yaw velocity lead (deg)
    float leadClampP   = 3.0f;    // cap on pitch velocity lead (deg)
    float velTauMs     = 45.0f;   // EW time constant for target bearing rate
    float velDead      = 1.25f;   // bearing-rate deadband (deg/s)
    float velMax       = 160.0f;  // bearing-rate spike gate (deg/s)
};

inline Tune& T() {
    static Tune t;
    return t;
}

inline void LoadTuneFromTemp() {
    char tmp[MAX_PATH] = {};
    GetTempPathA(MAX_PATH, tmp);
    char path[MAX_PATH] = {};
    snprintf(path, sizeof(path), "%snyx_aim_tune.ini", tmp);
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) return;
    Tune d;
    Tune& t = T();
    char buf[64] = {};
    auto readF = [&](const char* key, float def, float lo, float hi) -> float {
        GetPrivateProfileStringA("host", key, "", buf, sizeof(buf), path);
        if (!buf[0]) return def;
        float v = (float)atof(buf);
        if (!(v >= lo && v <= hi)) return def;
        return v;
    };
    auto readI = [&](const char* key, int def, int lo, int hi) -> int {
        GetPrivateProfileStringA("host", key, "", buf, sizeof(buf), path);
        if (!buf[0]) return def;
        int v = atoi(buf);
        if (v < lo || v > hi) return def;
        return v;
    };
    GetPrivateProfileStringA("host", "trace", "", buf, sizeof(buf), path);
    t.trace = buf[0] && atoi(buf) != 0;
    t.leadMs        = readF("leadMs", d.leadMs, 0.0f, 120.0f);
    t.qy            = readF("qy", d.qy, 0.05f, 0.50f);
    t.qp            = readF("qp", d.qp, 0.02f, 0.30f);
    t.margin        = readF("margin", d.margin, 0.0f, 1.50f);
    t.maxQuanta     = readI("maxQuanta", d.maxQuanta, 1, 10);
    t.maxPending    = readF("maxPending", d.maxPending, 4.0f, 100.0f);
    t.minIntervalMs = readF("minIntervalMs", d.minIntervalMs, 0.0f, 40.0f);
    t.expireMs      = readF("expireMs", d.expireMs, 30.0f, 500.0f);
    t.leadClampY    = readF("leadClampY", d.leadClampY, 0.0f, 15.0f);
    t.leadClampP    = readF("leadClampP", d.leadClampP, 0.0f, 15.0f);
    t.velTauMs      = readF("velTauMs", d.velTauMs, 5.0f, 200.0f);
    t.velDead       = readF("velDead", d.velDead, 0.0f, 20.0f);
    t.velMax        = readF("velMax", d.velMax, 20.0f, 400.0f);
}

inline double RoundHalfAway(double x) {
    return x >= 0.0 ? std::floor(x + 0.5) : -std::floor(-x + 0.5);
}

inline double WrapDeg(double d) {
    return std::fmod(d + 540.0, 360.0) - 180.0;
}

struct HostAxis {
    bool   isYaw = true;
    bool   enabled = true;

    HostAxis(bool yaw = true) : isYaw(yaw) {}

    // runtime observation
    bool   qInit = false;
    double qRawLast = 0.0;
    double qUn = 0.0;          // unwrapped observed camera angle (deg)
    double qAccum = 0.0;       // unconsumed observed view delta (deg)
    double pendNet = 0.0;      // signed mouse counts in flight (not yet seen in view)
    uint64_t lastSendUs = 0;
    uint64_t lastMoveUs = 0;

    // target bearing tracking
    bool   bInit = false;
    double bRawLast = 0.0;
    double bUn = 0.0;          // unwrapped target bearing (deg)
    double prevBUn = 0.0;
    double w = 0.0;            // bearing rate estimate (deg/s)
    uint64_t lastSampleUs = 0;

    // diagnostics / last decision
    double lastE = 0.0;
    double lastAim = 0.0;
    double lastQPred = 0.0;
    int    lastN = 0;

    void Reset() {
        qInit = false;
        qRawLast = 0.0;
        qUn = 0.0;
        qAccum = 0.0;
        pendNet = 0.0;
        lastSendUs = 0;
        lastMoveUs = 0;
        bInit = false;
        bRawLast = 0.0;
        bUn = 0.0;
        prevBUn = 0.0;
        w = 0.0;
        lastSampleUs = 0;
        lastE = 0.0;
        lastAim = 0.0;
        lastQPred = 0.0;
        lastN = 0;
    }

    // Target switch: drop bearing/rate history, keep camera ledger (strokes in flight
    // still move the camera and must be credited to the next target).
    void ClearTarget() {
        bInit = false;
        bRawLast = 0.0;
        bUn = 0.0;
        prevBUn = 0.0;
        w = 0.0;
        lastSampleUs = 0;
        lastE = 0.0;
        lastN = 0;
    }

    double Q() const { return isYaw ? T().qy : T().qp; }
    double GainPerCount() const { return Q() * 0.5; }

    // Called after MxSend succeeded with sentCounts (camera-degree sign) on this axis.
    void Commit(uint64_t nowUs, int sentCounts) {
        if (sentCounts == 0) return;
        pendNet += (double)sentCounts;
        lastSendUs = nowUs;
    }

    // Consume observed camera motion into the in-flight ledger (quanta = 2 counts).
    void Observe(double qRaw, uint64_t nowUs) {
        if (!qInit) {
            qInit = true;
            qRawLast = qRaw;
            qUn = qRaw;
            qAccum = 0.0;
            return;
        }
        double dq = isYaw ? WrapDeg(qRaw - qRawLast) : (qRaw - qRawLast);
        qRawLast = qRaw;
        qUn += dq;
        qAccum += dq;
        const double Qv = Q();
        if (std::fabs(qAccum) >= 0.45 * Qv) {
            double nq = RoundHalfAway(qAccum / Qv);
            if (nq != 0.0) {
                pendNet -= 2.0 * nq;
                qAccum -= nq * Qv;
                if (std::fabs(pendNet) < 0.5) pendNet = 0.0;
                lastMoveUs = nowUs;
            }
        }
        // Stale ledger: no view motion long after the last stroke (or a lost stroke).
        const Tune& t = T();
        const uint64_t ref = lastSendUs > lastMoveUs ? lastSendUs : lastMoveUs;
        if (pendNet != 0.0 && ref && nowUs - ref > (uint64_t)(t.expireMs * 1000.0f)) {
            pendNet = 0.0;
        }
    }

    // Feed a target bearing sample (published frame) with its age at this tick.
    void SampleTarget(double bRaw, bool newSample, uint64_t nowUs) {
        if (!newSample) return;
        const Tune& t = T();
        if (!bInit) {
            bInit = true;
            bRawLast = bRaw;
            bUn = qUn + (isYaw ? WrapDeg(bRaw - qUn) : (bRaw - qUn));
            prevBUn = bUn;
            lastSampleUs = nowUs;
            w = 0.0;
            return;
        }
        double db = isYaw ? WrapDeg(bRaw - bRawLast) : (bRaw - bRawLast);
        bUn += db;
        bRawLast = bRaw;
        double dt = lastSampleUs && nowUs > lastSampleUs ? (double)(nowUs - lastSampleUs) * 1e-6 : 0.0;
        if (!(dt >= 0.008 && dt <= 0.050)) dt = 1.0 / 60.0;
        lastSampleUs = nowUs;
        double rawRate = (bUn - prevBUn) / dt;
        prevBUn = bUn;
        if (!(std::fabs(rawRate) < (double)t.velMax)) rawRate = 0.0;
        const double tau = (double)t.velTauMs * 0.001;
        const double k = 1.0 - std::exp(-dt / tau);
        w += k * (rawRate - w);
        if (std::fabs(w) < (double)t.velDead) w = 0.0;
    }

    // Returns counts in camera-degree sign (always even), without committing them.
    // Call Commit(nowUs, n) once MxSend with the mapped counts succeeded.
    int Step(uint64_t nowUs, double qRaw, double bRaw, bool newSample,
             double sampleAgeSec, bool entityChanged) {
        lastN = 0;
        if (!enabled) return 0;
        Observe(qRaw, nowUs);
        if (entityChanged) ClearTarget();
        SampleTarget(bRaw, newSample, nowUs);
        if (!bInit) return 0;

        const Tune& t = T();
        const double Qv = Q();
        const double G = Qv * 0.5;

        // aim point: bearing at now + sample age + delivery horizon
        double leadT = sampleAgeSec + (double)t.leadMs * 0.001;
        if (!(leadT >= 0.0)) leadT = 0.0;
        if (leadT > 0.25) leadT = 0.25;
        double leadOff = w * leadT;
        const double lc = isYaw ? (double)t.leadClampY : (double)t.leadClampP;
        if (leadOff > lc) leadOff = lc;
        if (leadOff < -lc) leadOff = -lc;
        const double bAim = bUn + leadOff;

        // predicted camera after the in-flight counts land
        const double qPred = qUn + pendNet * G;
        const double e = isYaw ? WrapDeg(bAim - qPred) : (bAim - qPred);
        lastE = e;
        lastAim = bAim;
        lastQPred = qPred;

        const double thr = (0.5 + (double)t.margin) * Qv;
        int nq = 0;
        if (std::fabs(e) > thr) {
            nq = (int)RoundHalfAway(e / Qv);
            if (nq == 0) nq = e > 0.0 ? 1 : -1;
            if (nq > t.maxQuanta) nq = t.maxQuanta;
            if (nq < -t.maxQuanta) nq = -t.maxQuanta;
            // never choose a step that moves away from / farther than the current error
            if (std::fabs(e - (double)nq * Qv) >= std::fabs(e)) nq = 0;
        }
        if (nq != 0) {
            const uint64_t minGapUs = (uint64_t)(t.minIntervalMs * 1000.0f);
            if (lastSendUs && nowUs - lastSendUs < minGapUs) nq = 0;
        }
        if (nq != 0) {
            double room = std::floor(((double)t.maxPending - std::fabs(pendNet)) * 0.5);
            if (room <= 0.0) nq = 0;
            else if (std::fabs((double)nq) > room)
                nq = (nq > 0 ? 1 : -1) * (int)room;
        }
        lastN = 2 * nq;
        return lastN;
    }
};

} // namespace aimhc
