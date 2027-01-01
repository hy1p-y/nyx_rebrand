#pragma once
// aim/aim_ctrl.h - pure (no Windows.h) mode-5 head-lock brain.
// Compiled into dllpanel.dll and into tests/aim_ctrl_test.cpp.
//   Step()      latency-compensated PD controller with a pending-command ring
//   Lead*()     target angular-velocity lead (cancels dead-time lag on movers)
//   CalibStep() calibration state machine: pulse -> latency -> settle -> gain+sign -> undo -> Y -> check
#include <cmath>
#include <cstdint>
#include <mutex>
#include "../aim_math.h"

namespace aimctrl {

// ---------------------------------------------------------------- v74/v75 TickPLL
// Measurement-only PLL on the engine's look-input boundary.  The head-bearing
// frame loop samples the local player quaternion every frame; a boundary shows up as
// a sharp +-yaw/pitch step after a quiet interval.  Edge time is the midpoint between
// the last flat sample and the first moved sample.  Type-II loop (proportional phase
// + frequency) predicts the next boundary for one-shot deadbeat aiming.
// v75: seed period from TickClock, unlock/re-acquire when |err| > 6 ms, edge spacing/clamp
// scaled to the measured period (supports 33 ms and 8.33 ms look ticks).
// v77: smooth T slowly from edge-to-edge intervals (alpha 0.05, no 0.004*e frequency
// jitter), lock when mean |e| of last 8 edges < 2 ms.
struct TickPLL {
    mutable std::mutex mu;
    bool havePrev = false;
    bool haveEdge = false;
    bool hasLastEdge = false;
    bool locked = false;
    float prevYaw = 0.0f, prevPitch = 0.0f;
    double prevD = 0.0;
    uint64_t prevT = 0, lastEdgeT = 0;
    double predUs = 0.0;        // predicted next boundary
    double TUs = 33000.0;       // period estimate
    double seedUs = 33000.0;    // nominal period seed (TickClock)
    double lastErrUs = 0.0;
    double errHist[8] = {};     // v77: last 8 loop phase errors (mean |e| lock gate)
    int errN = 0, errIdx = 0;
    int edges = 0;
    double prevEdgeUs = 0.0;    // v77: previous accepted edge time (edge-to-edge T)
    bool haveT = false;         // v77: TUs has been initialised from a measured seed
    uint64_t rateT0 = 0;        // v76: poll-rate window start (Sample calls)
    uint32_t rateN = 0;
    double rateHz = 0.0;        // v76: measured PLL sample (poll) rate

    static double wrapPeriod(double e, double T) {
        while (e >  T * 0.5) e -= T;
        while (e <= -T * 0.5) e += T;
        return e;
    }

    void Clear() {
        std::lock_guard<std::mutex> g(mu);
        havePrev = false; haveEdge = false; hasLastEdge = false; locked = false;
        prevYaw = prevPitch = 0.0f; prevD = 0.0; prevT = lastEdgeT = 0;
        predUs = 0.0; lastErrUs = 0.0; edges = 0;
        prevEdgeUs = 0.0;
        errN = errIdx = 0;
        for (int k = 0; k < 8; ++k) errHist[k] = 0.0;
    }

    // v75: seed the period estimate from the measured look-tick clock (g_tickClk.periodUs).
    // Updates the nominal period and resets acquisition if the measured tick rate changed.
    // v77: do not snap TUs to the noisy seed on every clear/burst; smooth only across edges.
    void Seed(double us) {
        std::lock_guard<std::mutex> g(mu);
        if (!(us >= 4000.0 && us <= 50000.0)) return;
        const bool rateChange = haveT && std::fabs(us - TUs) > 0.25 * TUs;
        if (rateChange) {
            haveEdge = false; hasLastEdge = false; locked = false;
            predUs = 0.0; lastErrUs = 0.0; edges = 0; errN = errIdx = 0;
            prevEdgeUs = 0.0; TUs = us; haveT = true;
        } else if (!haveT) {
            TUs = us; haveT = true;
        }
        seedUs = us;
        if (!haveEdge) {
            // keep the smoothed TUs across quat-zero bursts
        } else {
            if (TUs < 0.5 * us) TUs = 0.5 * us;
            if (TUs > 1.5 * us) TUs = 1.5 * us;
        }
    }

    void Sample(uint64_t tUs, float yawDeg, float pitchDeg) {
        std::lock_guard<std::mutex> g(mu);
        // v76: measure the actual sampler rate (polls/sec) over ~0.5 s windows.
        if (rateT0 == 0 || tUs < rateT0) {
            rateT0 = tUs; rateN = 0;
        } else {
            ++rateN;
            const uint64_t dtUs = tUs - rateT0;
            if (dtUs >= 500000ull) {
                rateHz = (double)rateN * 1e6 / (double)dtUs;
                rateT0 = tUs; rateN = 0;
            }
        }
        if (!havePrev) {
            havePrev = true; prevYaw = yawDeg; prevPitch = pitchDeg; prevT = tUs; prevD = 0.0;
            return;
        }
        const float dy = aimmath::AngleDiff(yawDeg, prevYaw);
        const float dp = aimmath::AngleDiff(pitchDeg, prevPitch);
        const double d = (double)std::fabs(dy) + (double)std::fabs(dp);
        bool edge = false;
        const bool spacingOk = !hasLastEdge ||
            (tUs > lastEdgeT && (double)(tUs - lastEdgeT) > 0.6 * TUs);
        if (d > 0.25 && prevD < 0.75 * d && spacingOk) {
            edge = true;
        }
        if (edge) {
            const double edgeUs = 0.5 * ((double)prevT + (double)tUs);
            hasLastEdge = true; lastEdgeT = tUs;
            if (!haveEdge) {
                haveEdge = true; edges = 1; predUs = edgeUs + TUs; lastErrUs = 0.0;
                prevEdgeUs = edgeUs;
                locked = false; errN = errIdx = 0;
            } else {
                const double e = wrapPeriod(edgeUs - predUs, TUs);
                lastErrUs = e;
                if (std::fabs(e) > 6000.0) {
                    // v75/v77: > 6 ms phase miss -> unlock and re-acquire from this edge.
                    locked = false; edges = 1; errN = errIdx = 0;
                    prevEdgeUs = edgeUs;
                    predUs = edgeUs + TUs;
                } else {
                    const double a = (edges < 4) ? 0.6 : 0.22;
                    predUs += a * e;
                    // v77: smooth T slowly from the measured edge-to-edge period
                    // (alpha 0.05) instead of the jittery 0.004*e frequency kick.
                    const double intervalUs = edgeUs - prevEdgeUs;
                    prevEdgeUs = edgeUs;
                    if (intervalUs > 0.5 * TUs && intervalUs < 1.5 * TUs)
                        TUs += 0.05 * (intervalUs - TUs);
                    const double lo = 0.75 * seedUs, hi = 1.25 * seedUs;
                    if (TUs < lo) TUs = lo;
                    if (TUs > hi) TUs = hi;
                    predUs += TUs;
                    ++edges;
                    errHist[errIdx] = e;
                    errIdx = (errIdx + 1) % 8;
                    if (errN < 8) ++errN;
                    bool ok = (errN >= 8);
                    if (ok) {
                        double sumAbs = 0.0;
                        for (int k = 0; k < 8; ++k) sumAbs += std::fabs(errHist[k]);
                        ok = (sumAbs / 8.0 < 2000.0);
                    }
                    // v77: enter lock when the mean |e| of the last 8 edges is < 2 ms;
                    // stay locked until the > 6 ms unlock/re-acquire guard above fires.
                    if (ok) locked = true;
                }
            }
        }
        prevYaw = yawDeg; prevPitch = pitchDeg; prevT = tUs; prevD = d;
    }

    bool Locked() const { std::lock_guard<std::mutex> g(mu); return locked; }
    uint64_t NextBoundaryUs() const { std::lock_guard<std::mutex> g(mu); return (uint64_t)(predUs + 0.5); }
    float PeriodMs() const { std::lock_guard<std::mutex> g(mu); return (float)(TUs * 1e-3); }
    float LastErrMs() const { std::lock_guard<std::mutex> g(mu); return (float)(lastErrUs * 1e-3); }
    int Edges() const { std::lock_guard<std::mutex> g(mu); return edges; }
    float SamplerHz() const { std::lock_guard<std::mutex> g(mu); return (float)rateHz; }
};

inline TickPLL& AimPll() { static TickPLL p; return p; }

// ---------------------------------------------------------------- controller
static const int RING = 8;

struct Params {
    float gainYaw = 10.0f;       // mouse counts per degree, yaw
    float gainPitch = 10.0f;     // mouse counts per degree, pitch
    int   dirX = 1, dirY = 1;    // +1: positive counts raise camera yaw/pitch
    int   inflight = 1;          // previously issued commands not yet visible (latTicks-1)
    float kp = 0.85f, kd = 0.12f;
    float maxDegYaw = 6.0f, maxDegPitch = 4.0f;
    float dbYaw = 0.03f, dbPitch = 0.03f;   // deadband in degrees (caller: max(0.02, 0.6/gain))
};

struct Out { int dx = 0, dy = 0; bool locked = false; };

struct State {
    float pendDegY[RING] = {};   // degrees each in-flight command will move the camera
    float pendDegP[RING] = {};
    int   head = 0, filled = 0;
    float prevErrY = 0.0f, prevErrP = 0.0f;
    bool  hasPrev = false;
    float accY = 0.0f, accP = 0.0f;   // sub-count residuals
};

inline void Reset(State& s) { s = State{}; }

inline float PendingSum(const float* ring, int head, int filled, int n) {
    float sum = 0.0f;
    for (int i = 0; i < n && i < filled; ++i) sum += ring[(head - i + RING) % RING];
    return sum;
}

inline long RoundI(float v) { return v >= 0.0f ? (long)std::floor(v + 0.5f) : -(long)std::floor(-v + 0.5f); }

inline Out Step(const Params& p, State& s, float tgtYaw, float tgtPitch, float camYaw, float camPitch) {
    Out o;
    int n = p.inflight; if (n < 0) n = 0; if (n > RING - 1) n = RING - 1;
    const float gy = p.gainYaw   > 1e-3f ? p.gainYaw   : 1e-3f;
    const float gp = p.gainPitch > 1e-3f ? p.gainPitch : 1e-3f;
    const float sx = p.dirX < 0 ? -1.0f : 1.0f;
    const float sp = p.dirY < 0 ? -1.0f : 1.0f;

    const float py = PendingSum(s.pendDegY, s.head, s.filled, n);
    const float pp = PendingSum(s.pendDegP, s.head, s.filled, n);
    const float ey = aimmath::AngleDiff(tgtYaw, camYaw) - py;      // error vs PREDICTED camera
    const float ep = aimmath::AngleDiff(tgtPitch, camPitch) - pp;
    const float dY = s.hasPrev ? aimmath::AngleDiff(ey, s.prevErrY) : 0.0f;
    const float dP = s.hasPrev ? (ep - s.prevErrP) : 0.0f;
    s.prevErrY = ey; s.prevErrP = ep; s.hasPrev = true;

    const bool inY = std::fabs(ey) <= p.dbYaw;
    const bool inP = std::fabs(ep) <= p.dbPitch;
    o.locked = inY && inP && std::fabs(py) < 1e-4f && std::fabs(pp) < 1e-4f;

    float uy = 0.0f, up = 0.0f;
    if (!inY) {
        uy = p.kp * ey + p.kd * dY;
        if (uy >  p.maxDegYaw) uy =  p.maxDegYaw;
        if (uy < -p.maxDegYaw) uy = -p.maxDegYaw;
    }
    if (!inP) {
        up = p.kp * ep + p.kd * dP;
        if (up >  p.maxDegPitch) up =  p.maxDegPitch;
        if (up < -p.maxDegPitch) up = -p.maxDegPitch;
    }

    long nx = 0, ny = 0;
    if (!inY) {
        float cy = uy * gy * sx + s.accY;
        nx = RoundI(cy);
        if (nx > 32000) nx = 32000; if (nx < -32000) nx = -32000;
        s.accY = cy - (float)nx;
        if (s.accY > 1.0f) s.accY = 1.0f; if (s.accY < -1.0f) s.accY = -1.0f;
    } else s.accY = 0.0f;
    if (!inP) {
        float cp = up * gp * sp + s.accP;
        ny = RoundI(cp);
        if (ny > 32000) ny = 32000; if (ny < -32000) ny = -32000;
        s.accP = cp - (float)ny;
        if (s.accP > 1.0f) s.accP = 1.0f; if (s.accP < -1.0f) s.accP = -1.0f;
    } else s.accP = 0.0f;

    // record what the camera WILL move because of this command (advance ring every tick)
    const float appliedY = (float)nx * sx / gy;
    const float appliedP = (float)ny * sp / gp;
    s.head = (s.head + 1) % RING;
    s.pendDegY[s.head] = appliedY; s.pendDegP[s.head] = appliedP;
    if (s.filled < RING) ++s.filled;

    o.dx = (int)nx; o.dy = (int)ny;
    return o;
}

// ---------------------------------------------------------------- v10 quantized axis
// One call per answered game frame with the current angular error (deg). The v9 path
// kept a stale smoothed error in an integrator (KI=5, cap +-0.8 deg/tick): after a
// flick it commanded the camera the wrong way for many frames, and a residual count
// accumulator fired +-1 strokes inside the deadband -> left/right shake. Here the
// correction is rounded once from the fresh error: below half a count it is 0 (no
// chatter), above it the camera moves toward the head and the next frame re-reads
// the real camera (no predicted state to go stale). No D term: the camera answers
// each stroke as a discrete jump, so -kd*de just adds a second stroke in the same
// direction (the test below caught that).
// v13: fixed gain + explicit deadband. v12's online gain learning (AxisLearn) measured
// through a stale readback + mis-timed gate and ran away to 8-21 counts/deg, producing
// +-10 deg swings. The v12 log measured the real plant cleanly instead: yaw ~8 c/deg
// with a ~0.46 deg minimum step for 1-3 counts, so a fixed-ini gain and db = half that
// minimum step (0.25 deg) stops the +-1 ping-pong with no learned state.
struct AxisState {};   // kept so call sites/tests stay unchanged
inline void AxisReset(AxisState&) {}

// v17 predictive lead time. Deadbeat loop lead is ctrlPer/k, plus the target sample age.
// v25: v17-v24 also added a full ctrlPer (32 ms). Live v24 trace proved that over-leads:
// a mover at 10-30 deg/s kept the camera 1.2-2 deg AHEAD while r = -30 deg/s (steady
// error = -omega*ctrlPer), so the loop kept firing back and forth on a mover. The real
// landing horizon is ctrlPer/k minus the tick detection delay (~3.5 ms: quat changes only
// per guest frame and the first ~7 ms tick sees it): the stroke sent at the fresh quat
// lands on the next guest frame, ctrlPer after the quat sample, and its answer is read
// at ctrlPer + det. Sim: mover bias -0.36/-0.55/-0.73 deg (v24) -> 0.00 deg (v25).
// v26 added +ctrlPer/2 to center the staircase over the hold. Live v26 (2256 s, 1987
// control ticks) disproved that for real strafing targets: the camera sat AHEAD of
// movers 52% of ticks (v25 32%), reversal overshoot rose (peak ahead p50 0.95 / p90
// 2.75 deg vs v25 0.63 / 2.13) and after a reversal raw = -lead left ey ~ 0, so the
// loop parked 1.5-2 deg ahead of the head with no corrective stroke. v27: land ON the
// head at every answer (lead = measured landing latency) - the camera never leads.
// v28: the camera is a zero-order hold: a stroke answered at ctrlPer lands, then the quat
// is frozen for the next ctrlPer while the head keeps moving, so landing ON the head
// (v27) makes the error run 0 -> omega*ctrlPer over every hold - one-sided trailing.
// Live v27 training log (776 ticks; 43 mover stretches at 10-45 deg/s, LMB held): landing
// error along motion p50 +0.19 / p90 +1.37 deg, hold-time-mean error p50 +0.49 / mean
// +0.68 deg (+0.94 on fast movers), quat frozen ~34 ms per stroke. The single position
// minimizing the worst/L2 error over a hold is its midpoint: land half a hold past the
// head (lead = ctrlPer/k + ctrlPer/2 - det), so the error runs -omega*ctrlPer/2 ->
// +omega*ctrlPer/2 and averages 0. Linear mid-hold prediction on the same log: bias
// -0.08 deg (1.0*ctrlPer: -0.18, 1.75*ctrlPer: -0.03). For a stationary target (rate 0)
// the extra term vanishes, so static fine lock is unchanged.
inline float LeadTime(float ctrlPer, float kbase, float ageSec) {
    if (!(ctrlPer > 0.0f)) ctrlPer = 0.032f;
    if (!(kbase >= 0.15f)) kbase = 0.9f;
    float t = ctrlPer / kbase - 0.0035f + 0.5f * ctrlPer;
    if (t < 0.0f) t = 0.0f;
    if (t > 0.12f) t = 0.12f;
    if (!(ageSec > 0.0f)) ageSec = 0.0f;
    if (ageSec > 0.08f) ageSec = 0.08f;
    t += ageSec;
    if (t > 0.20f) t = 0.20f;
    return t;
}

// v30 tick-phase clock: the camera quat only advances on the game's ~30 Hz state tick.
// Timestamping each observed quat change gives the tick period and phase directly, so
// the lead horizon is built from the predicted landing instant and the measured hold
// length instead of the stroke-pacing EMA (ctrlPer) - jittery or late answers no longer
// bias the horizon, and missed ticks fold instead of doubling the period.
// HorizonSec: a stroke sent now lands on the next tick, L ahead; the hold it then owns
// is frozen for T and its midpoint is half a hold after landing; the P loop needs L/k
// of extra lead (camera' = cam + k*(aim - cam) reaches the centered fixed point when
// aim = theta(now) + omega*(L/k + T/2), the v11/v28 result). detectLag is the mean poll
// delay between the true tick and its observation (half the ~4 ms worker loop).
struct TickClock {
    static const uint64_t kMinGapUs = 4000ull;    // < 250 Hz is not a state tick
    static const uint64_t kMaxGapUs = 90000ull;   // > 11 Hz gap: resync, keep period
    static const int      kWin = 16;              // intervals kept for the mean
    uint64_t lastUs = 0;                          // detection time of the last tick
    float    periodUs = 33333.0f;                 // robust tick period
    int      n = 0;                               // intervals learned since reset/gap
    float    win[kWin] = {0};                     // recent folded intervals
    float    sum = 0.0f;                          // their sum
    int      wi = 0, wc = 0;                      // ring cursor / fill

    void Reset() { lastUs = 0; periodUs = 33333.0f; n = 0; wi = wc = 0; sum = 0.0f; }

    static float ClampP(float p) { return std::fmin(50000.0f, std::fmax(4000.0f, p)); }

    // A quat change observed at tUs. Returns ticks covered: 0 ignored/gap, 1, or 2..3
    // when a missed tick made the gap > 1.75 periods.
    // v31: the game's look tick is 30 Hz by default but 120 Hz (8.3 ms) with the
    // in-game DISPLAY settings "High FPS = High" + "Experimental Frame Rate Boost".
    // The old 12 ms floor threw every 8.3 ms gap away, so the clock kept a 33 ms
    // period and the lead overshot by 4 ticks. The period is now the MEAN of the last
    // 16 folded intervals (stable under the +-1 ms poll quantization of an 8.3 ms tick
    // and robust to a single missed tick); an interval that differs from the current
    // period by more than half snaps the period (the game changed tick rate), and a
    // gap shorter than the floor is a torn read - it must NOT move the phase anchor.
    int OnTick(uint64_t tUs) {
        if (!lastUs) { lastUs = tUs; return 1; }
        if (tUs <= lastUs) return 0;
        float dt = (float)(tUs - lastUs);
        if (dt < (float)kMinGapUs) return 0;      // torn/spurious read: keep the anchor
        lastUs = tUs;
        if (dt > (float)kMaxGapUs) { n = 0; wi = wc = 0; sum = 0.0f; return 0; }
        int mult = 1;
        if (dt > 1.75f * periodUs) {
            float ratio = dt / periodUs;
            if (ratio > 3.0f) {      // the game changed tick rate (120 Hz -> 30 Hz): resync
                periodUs = ClampP(dt); n = 1; wi = 0; wc = 1; sum = dt; win[0] = dt; return 1;
            }
            mult = (int)(ratio + 0.5f);
            if (mult < 2) mult = 2;
            if (mult > 3) { n = 0; wi = wc = 0; sum = 0.0f; return 0; }   // long stall
        }
        float iv = dt / (float)mult;
        if (std::fabs(iv - periodUs) > 0.5f * periodUs) {   // the game changed tick rate
            periodUs = ClampP(iv); n = 1; wi = 0; wc = 1; sum = iv; win[0] = iv; return mult;
        }
        if (wc == kWin) sum -= win[wi]; else ++wc;
        win[wi] = iv; sum += iv; wi = (wi + 1) % kWin;
        periodUs = ClampP(sum / (float)wc);
        ++n;
        return mult;
    }

    float HorizonSec(uint64_t nowUs, float k, float detectLagSec) const {
        if (!(k >= 0.15f)) k = 0.15f;
        if (k > 0.95f) k = 0.95f;
        float T = periodUs * 1e-6f;
        float L = T;
        if (lastUs) {
            double m = std::floor(((double)nowUs - (double)lastUs) / (double)periodUs) + 1.0;
            if (m < 1.0) m = 1.0;
            double due = (double)lastUs + m * (double)periodUs;
            L = (float)((due - (double)nowUs) * 1e-6);
        }
        L -= detectLagSec;
        if (L < 0.0f) L = 0.0f;
        float h = L / k + 0.5f * T;
        if (h > 0.20f) h = 0.20f;
        return h;
    }
};

// v30 reversal guard: at a direction change the EW slope (tau 30 ms) keeps the old
// sign for 1-2 ticks, which leads the aim ~omega*H the wrong way. When the newest
// sample secant clearly opposes the fit (>= 1/4 of its size), use the fresh secant,
// capped at the fitted magnitude so a coarse sample jump cannot over-lead.
inline float ReversalRate(float fit, float secant) {
    if (fit * secant < 0.0f && std::fabs(secant) >= 0.25f * std::fabs(fit)) {
        float lim = std::fabs(fit);
        return secant > lim ? lim : (secant < -lim ? -lim : secant);
    }
    return fit;
}

// v25 fine strokes: near the head the error is 0.05-0.3 deg, i.e. 1-4 counts. The v24
// min-5 clamp + 5-count-sized deadband (0.29 deg yaw live) left the camera parked up to
// ~0.3 deg off the head; live v19 proved 1-4 count strokes work (pitch cell 0.094 deg,
// 1-count answers in 49% of strokes, the rest carried into the next cell). Fine strokes
// therefore run on a fixed 0.05 deg deadband and resolve as paced as soon as ANY
// commanded axis answers >= 0.02 deg in its direction (a banked stroke resolves on the
// fine timeout). Coarse strokes keep the v24 55% rule and 70 ms timeout.
// v26 cut the timeout to 42 ms; live fine paced answers resolve at rdt p90 41 ms and
// late fine answers rose 10% -> 15% (a timed-out fine stroke re-fired before the first
// one landed = double move), so v27 restores the 50 ms wait.
static const int   kFineMaxCounts = 4;
static const float kFineDeadband = 0.05f;
static const uint64_t kFineTimeoutUs = 50000ull;

inline int AxisStep(float gain, int dir, float kp, float maxDeg, AxisState&, float e, float db = 0.0f) {
    if (!(gain > 0.05f)) gain = 5.0f;
    if (!(kp >= 0.15f && kp <= 0.95f)) kp = 0.9f;
    if (std::fabs(e) <= db) return 0;              // inside deadband: emit nothing
    float cmd = kp * e;
    if (cmd >  maxDeg) cmd =  maxDeg;
    if (cmd < -maxDeg) cmd = -maxDeg;
    long n = RoundI(cmd * gain);
    if (n > 32000) n = 32000; if (n < -32000) n = -32000;
    return (int)n * (dir < 0 ? -1 : 1);
}

// v20 pacing gate: resolve as soon as the DOMINANT commanded axis has moved in the
// commanded direction by at least 40% of its expected response (and >=0.04 deg).
// The other axis is ignored for pacing: live v19 log showed 240/267 timed-out strokes
// had a pitch command masked by firing recoil for >80 ms, while the yaw axis had
// already answered; requiring both axes stalled the loop for the full timeout.
// v24: threshold raised to 55%. Live v23 trace showed large strokes landing a partial
// first chunk (~35-50% of the response) and the 40% gate firing the next stroke while
// the first was still arriving, so successive strokes overlapped and the loop
// oscillated around the head. 55% still accepts the slowest measured plant
// (0.034/0.060 ~= 0.57x the prior); true outliers are handled by the timeout path.
inline bool DominantAxisYaw(int sx, int sy, float degPerCountY, float degPerCountP) {
    if (!(degPerCountY > 0.02f && degPerCountY < 0.8f)) degPerCountY = 0.055f;
    if (!(degPerCountP > 0.02f && degPerCountP < 0.8f)) degPerCountP = 0.043f;
    if (sx != 0 && sy != 0)
        return std::fabs((float)sx) * degPerCountY >= std::fabs((float)sy) * degPerCountP;
    return sx != 0;
}

inline bool StrokeIsFine(int sx, int sy, float degPerCountY, float degPerCountP) {
    if (!(degPerCountY > 0.02f && degPerCountY < 0.8f)) degPerCountY = 0.055f;
    if (!(degPerCountP > 0.02f && degPerCountP < 0.8f)) degPerCountP = 0.043f;
    int c = DominantAxisYaw(sx, sy, degPerCountY, degPerCountP) ? sx : sy;
    return c != 0 && c >= -kFineMaxCounts && c <= kFineMaxCounts;
}

inline bool StrokePaced(int sx, int sy, float dcy, float dcp, float degPerCountY, float degPerCountP) {
    if (!(degPerCountY > 0.02f && degPerCountY < 0.8f)) degPerCountY = 0.055f;
    if (!(degPerCountP > 0.02f && degPerCountP < 0.8f)) degPerCountP = 0.043f;
    if (StrokeIsFine(sx, sy, degPerCountY, degPerCountP)) {
        // a fine stroke runs on a quantized carry plant: 0 or one cell on either axis
        return (sx != 0 && dcy * (float)sx >= 0.02f) || (sy != 0 && dcp * (float)sy >= 0.02f);
    }
    bool useY = DominantAxisYaw(sx, sy, degPerCountY, degPerCountP);
    int c = useY ? sx : sy;
    if (c == 0) return true;
    float d = useY ? dcy : dcp;
    float g = useY ? degPerCountY : degPerCountP;
    if (d * (float)c <= 0.0f) return false;
    float thr = std::fmax(0.04f, 0.55f * std::fabs((float)c) * g);
    return std::fabs(d) >= thr;
}

// v21: the deadband must cover the smallest emitted stroke. AxisStep rounds once and the
// caller clamps any nonzero yaw/pitch stroke to >= 5 counts; at a slow plant (live
// 0.081 deg/count) that is 0.40 deg, so a 0.18 deg deadband let the stroke overshoot the
// head and flip sign every frame (the live left/right snap). db = 3 deg/count guarantees
// the 5-count stroke launched from just above db lands inside db (overshoot <= 2*g < db).
inline float MinStrokeDeadband(float degPerCount, float cellDeadband, float floorDeg = 0.18f) {
    if (!(degPerCount > 0.02f && degPerCount < 0.8f)) degPerCount = 0.0607f;
    float d = 3.0f * degPerCount;
    if (cellDeadband > d) d = cellDeadband;
    if (d < floorDeg) d = floorDeg;
    return d;
}

// v23: whether a paced stroke's measured fresh-quat response is a trustworthy plant-gain
// sample. Live trace showed v21's wide gate poisoned GainEst (G swung 10..39 counts/deg):
// the pacing gate resolves at >=40% of expected, so a response split over two game frames
// reads as 0.3..0.5x the true ratio, and 5..11 count strokes are quantized high. So the
// stroke must be linear and large (12..48 counts; the 5-count min stroke is a valid
// answer but only for QEst's cell/deadband estimate, not for the gain), in the physical
// range (0.025..0.35 deg/count) and within ~0.7..1.5x the current estimate so a partial
// or glitch sample cannot pull the gain away. Pitch is skipped while firing (recoil).
// shortcut: gain adapts only within ~1.5x of the prior; live plant measured 0.044..0.091
// deg/count, anything beyond needs the ini counts/deg recalibrated.
inline bool LearnableAxisSample(bool yawDom, int cmd, float dv, bool fireHeld, float curDegPerCount) {
    int a = cmd < 0 ? -cmd : cmd;
    if (a < 12 || a > 48) return false;
    if (dv * (float)cmd <= 0.0f) return false;
    if (!yawDom && fireHeld) return false;
    float r = std::fabs(dv) / (float)a;
    if (!(r >= 0.025f && r <= 0.35f)) return false;
    if (curDegPerCount > 0.02f && curDegPerCount < 0.8f) {
        if (r < 0.70f * curDegPerCount || r > 1.50f * curDegPerCount) return false;
    }
    return true;
}

// ---------------------------------------------------------------- v15 adaptive plant
// v14/v15 live logs: the yaw plant is NOT constant (4..11 counts/deg across normal/ADS/
// zoom episodes), the camera moves in quantized cells (0.3..1.0 deg), and per-stroke
// ratios are noisy (cells + residual + splits). v16 live log: the old signed-sum over a
// 6-stroke window poisoned the gain to 187 counts/deg on a 3-count/+2.7 deg glitch
// (residual of +2.685 and -2.728 over 3 and -11 counts divided to 0.005 deg/count), and
// then froze there because alternating saturated strokes were rejected (>48) and signed
// sums cancel under back-and-forth oscillation. GainEst now keeps the median of the last
// 5 valid per-stroke ratios: a single glitch cannot move the median, alternating
// directions still update it, and saturated strokes (up to 96) can pull a bad gain back
// down. Ratios are bounded to the physically measured plant range (1.25..50 counts/deg).
// QEst learns the cell size from 1..3 count responses, but a stroke can legitimately
// land 2 cells on carried residual, so it needs 3 consistent samples to validate/switch
// and never feeds the gain (counts-per-cell varies with FOV).
struct GainEst {
    static const int WIN = 5;
    float g = 0.192f;                    // deg per count
    float r[WIN] = {};
    uint32_t t[WIN] = {};
    int   n = 0, i = 0;

    void Reset(float prior) {
        g = (prior > 0.02f && prior < 0.8f) ? prior : 0.192f;
        n = 0; i = 0;
    }
    void Add(float dv, int cmd, uint32_t rdtMs, uint32_t nowMs) {
        int a = cmd < 0 ? -cmd : cmd;
        if (a < 3 || a > 96) return;
        if (rdtMs < 8u || rdtMs > 64u) return;
        if (dv * (float)cmd <= 0.0f) return;
        float ad = std::fabs(dv);
        if (ad < 0.05f) return;
        float ratio = ad / (float)a;       // deg per count
        if (ratio < 0.02f || ratio > 0.8f) return;
        r[i] = ratio; t[i] = nowMs;
        i = (i + 1) % WIN; if (n < WIN) ++n;
        float a2[WIN]; int m = 0;
        for (int k = 0; k < n; ++k) {
            if ((uint32_t)(nowMs - t[k]) > 1500u) continue;
            a2[m++] = r[k];
        }
        if (m < 3) return;
        for (int x = 1; x < m; ++x) {
            float v = a2[x]; int j = x - 1;
            while (j >= 0 && a2[j] > v) { a2[j + 1] = a2[j]; --j; }
            a2[j + 1] = v;
        }
        float med = a2[m / 2];
        if (med > 0.02f && med < 0.8f) g = med;
    }
};

struct QEst {
    float buf[5] = {};
    int   n = 0;
    float cand = 0.0f;
    int   candN = 0;
    uint32_t candAt = 0, lastAt = 0;
    bool  valid = false;

    void Reset() { n = 0; cand = 0.0f; candN = 0; candAt = 0; lastAt = 0; valid = false; }
    void Push(float v, uint32_t t) {
        if (n < 5) buf[n++] = v;
        else { for (int i = 1; i < 5; ++i) buf[i - 1] = buf[i]; buf[4] = v; }
        float a[5];
        for (int i = 0; i < n; ++i) a[i] = buf[i];
        for (int i = 1; i < n; ++i) {
            float x = a[i]; int j = i - 1;
            while (j >= 0 && a[j] > x) { a[j + 1] = a[j]; --j; }
            a[j + 1] = x;
        }
        cand = 0.0f; candN = 0;
        lastAt = t; valid = true;
    }
    float Med() const {
        if (!n) return 0.0f;
        float a[5];
        for (int i = 0; i < n; ++i) a[i] = buf[i];
        for (int i = 1; i < n; ++i) {
            float x = a[i]; int j = i - 1;
            while (j >= 0 && a[j] > x) { a[j + 1] = a[j]; --j; }
            a[j + 1] = x;
        }
        return a[n / 2];
    }
    bool Add(float d, int cmd, uint32_t rdtMs, uint32_t nowMs) {
        int a = cmd < 0 ? -cmd : cmd;
        if (a != 5) return false;            // v24: deadband quantum is the 5-count min stroke
        if (rdtMs < 8u || rdtMs > 64u) return false;
        if (d * (float)cmd <= 0.0f || std::fabs(d) < 0.02f) return false;
        float v = std::fabs(d);
        if (v < 0.02f || v > 2.0f) return false;
        if (valid) {
            float m = Med();
            if (v >= 0.62f * m && v <= 1.6f * m) { Push(v, nowMs); return false; }
        }
        if (candN > 0 && (uint32_t)(nowMs - candAt) > 600u) { candN = 0; cand = 0.0f; }
        if (candN > 0 && v >= 0.70f * cand && v <= 1.40f * cand) {
            cand = 0.5f * (cand + v);
            if (++candN >= 3) { n = 0; Push(cand, nowMs); return true; }
        } else { cand = v; candN = 1; candAt = nowMs; }
        return false;
    }
};

// v24: robust sliding-window least-squares plant estimator (deg per count).
// Live v23 trace: the 5-stroke median GainEst stayed frozen at the 16.7-17.5 counts/deg
// prior through episodes whose true plant was 12.5 counts/deg (26% overshoot + chatter
// preserved by the deadband) or 26-29 counts/deg (slow settlement, mover lag), because
// it only accepted >=12-count strokes and needed 3 of them in 1.5 s. Every paced stroke
// carries gain information, so fit through the origin with magnitude weights:
//   g = (sum cmd*dv + lambda*prior) / (sum cmd^2 + lambda)
// over the last 12 samples / 700 ms (lambda 150 = prior equivalent of ~5 strokes of 5
// counts). Small 5-count answers are quantized noisy (+-30-50%), large split answers
// can be partial, so one trimmed pass around the window median ratio rejects samples
// outside 0.55..1.8x the median before the fit. Samples need the commanded sign and a
// plausible physical ratio (0.012..0.25 deg/count); the result is clamped to
// 0.35..2.5x the calibrated prior. Reset() restores the prior; stale samples age out.
// v26: live v25 match trace: G swung 3-5x inside episodes (ent=7: one timed-out partial
// answer, 0.013 deg/count, was the only fresh sample and pulled G 0.06->0.02; the late
// remainder then inflated the next paced answers to 0.108-0.149 and G jumped to 0.10).
// Now the fit needs >= 3 fresh samples and each update is slew-limited to 1.15x /
// 1/1.15 of the previous gain (true 0.083 plant: 4 strokes instead of 2; a 50-count
// partial no longer jumps the gain 2x).
// v27: when < 3 fresh samples the fit now KEEPS the learned gain (v26 reset it to the
// prior, so every burst after a >700 ms pause snapped G back to prior and relearned);
// the per-update slew is 1.30x so a real plant shift (0.0607 -> 0.034 ADS live)
// converges in 2-3 fits, still blocking a single bad answer.
struct PlantEst {
    static const int WIN = 12;
    float u[WIN] = {}, d[WIN] = {};
    uint32_t t[WIN] = {};
    int   n = 0, i = 0;
    float g = 0.0607f, prior = 0.0607f;

    void Reset(float priorDegPerCount) {
        prior = (priorDegPerCount > 0.02f && priorDegPerCount < 0.8f) ? priorDegPerCount : 0.0607f;
        g = prior; n = 0; i = 0;
    }
    void Add(float dv, int cmd, uint32_t nowMs) {
        int a = cmd < 0 ? -cmd : cmd;
        if (a < 5 || a > 64) return;           // v25: 1-4 are quantized fine strokes; not gain samples
        if (dv * (float)cmd <= 0.0f) return;
        float ratio = std::fabs(dv) / (float)a;
        if (!(ratio >= 0.012f && ratio <= 0.25f)) return;
        u[i] = (float)cmd; d[i] = dv; t[i] = nowMs;
        i = (i + 1) % WIN; if (n < WIN) ++n;
        float us[WIN], ds[WIN], rs[WIN], sr[WIN];
        int m = 0;
        for (int k = 0; k < n; ++k) {
            if ((uint32_t)(nowMs - t[k]) > 700u) continue;
            us[m] = u[k]; ds[m] = d[k]; rs[m] = std::fabs(d[k] / u[k]); sr[m] = rs[m]; ++m;
        }
        if (m < 3) return;                       // v27: keep the learned gain (no snap to prior)
        for (int x = 1; x < m; ++x) {
            float v = sr[x]; int j = x - 1;
            while (j >= 0 && sr[j] > v) { sr[j + 1] = sr[j]; --j; }
            sr[j + 1] = v;
        }
        float med = sr[m / 2];
        float suu = 0.0f, sud = 0.0f;
        for (int k = 0; k < m; ++k) {
            if (rs[k] < 0.55f * med || rs[k] > 1.80f * med) continue;
            suu += us[k] * us[k];
            sud += us[k] * ds[k];
        }
        if (suu <= 0.0f) { g = prior; return; }
        const float lam = 150.0f;
        float est = (sud + lam * prior) / (suu + lam);
        float lo = std::fmax(0.012f, 0.35f * prior);
        float hi = std::fmin(0.25f, 2.5f * prior);
        if (!(est >= lo && est <= hi)) est = est < lo ? lo : hi;
        if (est > g * 1.30f) est = g * 1.30f;     // v27 slew limit
        if (est < g / 1.30f) est = g / 1.30f;
        g = est;
    }
    float Gain() const { return g; }
};

struct AxisLearn {
    PlantEst pe;
    QEst     qe;

    void Reset(float priorDegPerCount, bool = true) {
        pe.Reset(priorDegPerCount); qe.Reset();
    }
    // fullPaced=false: late/partial answer from the timeout path - still usable as
    // gain evidence, but never trusted to size the deadband quantum. v26: a timed-out
    // stroke's measured response is often partial (remainder still in flight) or
    // inflated by the previous stroke's late remainder, so only accept it into the gain
    // when it agrees with the current gain within 0.55..1.8x (live: partial 0.21x,
    // remainder-inflated 1.84x).
    void Add(float d, int cmd, uint32_t rdtMs, uint32_t nowMs, bool fullPaced = true) {
        if (!fullPaced) {
            int a = cmd < 0 ? -cmd : cmd;
            if (a < 5 || a > 64) return;
            if (d * (float)cmd <= 0.0f) return;
            float r = std::fabs(d) / (float)a;
            float cg = pe.Gain();
            if (!(r >= 0.55f * cg && r <= 1.80f * cg)) return;
        }
        pe.Add(d, cmd, nowMs);
        if (fullPaced) qe.Add(d, cmd, rdtMs, nowMs);
    }
    float Gain() const { return pe.Gain(); }    // deg per count (window estimate)
    float Deadband() const {                     // half the 5-count quantum + margin
        if (qe.valid) {
            float q = qe.Med();
            if (q > 0.02f && q < 2.0f) return 0.55f * q;
        }
        return 2.75f * Gain();                   // 5-count stroke / 2 + margin
    }
};

// ---------------------------------------------------------------- target lead
struct LeadState {
    bool  has = false;
    float prevYaw = 0.0f, prevPitch = 0.0f;
    float vYaw = 0.0f, vPitch = 0.0f;      // deg/s, EMA-smoothed
    uint32_t lastMs = 0;
};

inline void LeadReset(LeadState& l) { l = LeadState{}; }

// Call once per new frame with the RAW target bearing (world-space aim yaw/pitch).
inline void LeadUpdate(LeadState& l, float tgtYaw, float tgtPitch, uint32_t nowMs) {
    if (!l.has) { l.has = true; l.prevYaw = tgtYaw; l.prevPitch = tgtPitch; l.lastMs = nowMs; return; }
    uint32_t dtm = nowMs - l.lastMs;
    if (dtm == 0 || dtm > 200) {          // stale or same-ms sample: reset velocity tracking
        l.prevYaw = tgtYaw; l.prevPitch = tgtPitch; l.lastMs = nowMs;
        l.vYaw = 0.0f; l.vPitch = 0.0f;
        return;
    }
    float dt = (float)dtm * 0.001f;
    float ny = aimmath::AngleDiff(tgtYaw, l.prevYaw) / dt;
    float np = (tgtPitch - l.prevPitch) / dt;
    l.vYaw   = l.vYaw   * 0.5f + ny * 0.5f;
    l.vPitch = l.vPitch * 0.5f + np * 0.5f;
    if (l.vYaw > 400.0f) l.vYaw = 400.0f; if (l.vYaw < -400.0f) l.vYaw = -400.0f;
    if (l.vPitch > 300.0f) l.vPitch = 300.0f; if (l.vPitch < -300.0f) l.vPitch = -300.0f;
    l.prevYaw = tgtYaw; l.prevPitch = tgtPitch; l.lastMs = nowMs;
}

// Advances tgtYaw/tgtPitch by velocity * deadTime (clamped to +/-maxLeadDeg).
inline void LeadAim(const LeadState& l, float latSec, float& tgtYaw, float& tgtPitch, float maxLeadDeg = 2.5f) {
    float ly = l.vYaw * latSec, lp = l.vPitch * latSec;
    if (ly >  maxLeadDeg) ly =  maxLeadDeg; if (ly < -maxLeadDeg) ly = -maxLeadDeg;
    if (lp >  maxLeadDeg) lp =  maxLeadDeg; if (lp < -maxLeadDeg) lp = -maxLeadDeg;
    tgtYaw += ly; tgtPitch += lp;
}

// ---------------------------------------------------------------- v36 credit ledger
// Live v35 trace: C followed the kernel model Cobs = quat + P, but the plant delivers
// big strokes lumpily (18-45 ms first chunk, the rest dribbling over 150-250 ms), so
// after ~50 ms the kernel's P was already ~0 while the camera was still short: C got
// pulled back to the camera, Plan emitted -1..-8 count trickle strokes for 200+ ms and
// the head switch became a smooth glide. Steady movers also trailed by r*(L-leadV) +
// ey with L ~ 39 ms and ey +0.076 (v35 drift/deadband equilibrium). v36 keeps the same
// committed landing position C = quat + P, but P is a CREDIT LEDGER: each sent stroke
// adds G*x, observed quat movement credits pending oldest-first (same sign only - the
// camera only ever shows net travel), and opposing pending is netted at commit.
// Nothing pulls C back while the plant is still delivering: the camera rides to C and
// stops there with zero strokes (still = full lock). Two backstops drop pending that
// never shows up: stall (camera motionless for stallMs with |P| > stallMinP = lost
// travel) and age (expireMs). Replay on live tracks (6 seeds, yaw): mean|e| nominal
// 0.202 vs v35 0.174, leak2 0.210 vs 0.186, slow-burst plant 0.237 vs 0.265 (switch
// late-window error 0.50 vs 0.73, p90 0.58 vs 0.70), lossy-burst worst case 0.368 vs
// 0.191; switch settle-to-0.3 deg 81 ms vs 87 ms.
struct Accum {
    struct Entry { uint64_t tsUs; float amt; };   // sent at tsUs, still undelivered (deg)
    static const int CAP = 64;
    Entry s[CAP] = {};
    int   n = 0;                           // oldest first
    float G = 0.06f;                       // deg per count (camera degrees), fixed prior
    float dead = 0.08f;                    // deg: no stroke inside this error
    float moveEps = 0.006f;                // deg: quat step counted as camera movement
    float stallMs = 60.0f;                 // motionless this long with |P| > stallMinP ...
    float stallMinP = 0.25f;               // ... = old pending travel was lost
    float expireMs = 150.0f;               // age backstop for the whole ledger
    int   maxCounts = 52;
    bool  noPending = false;               // v37 AimCtrlVar=1: C = quat, no pending accounting
    float C = 0.0f;                        // predicted landing camera position (deg, quat frame)
    bool  haveC = false;
    float qUn = 0.0f;                      // quat unwrapped across +-180 (same frame as C)
    float P = 0.0f;                        // total undelivered travel (deg, logging)
    uint64_t lastMoveUs = 0;

    void Clear() { n = 0; haveC = false; qUn = 0.0f; P = 0.0f; lastMoveUs = 0; }
    void SetPrior(float g) { if (g >= 0.02f && g <= 0.2f) G = g; }

    // Per control tick, before aiming: credit observed camera movement, drop lost
    // pending, C = quat + P.
    void Update(float q, uint64_t nowUs) {
        if (!haveC) { haveC = true; qUn = q; C = q; n = 0; P = 0.0f; lastMoveUs = nowUs; return; }
        float dq = aimmath::AngleDiff(q, qUn);
        qUn += dq;
        if (std::fabs(dq) > moveEps) lastMoveUs = nowUs;
        if (noPending) { n = 0; P = 0.0f; C = qUn; return; }   // v37 direct feedback: C = quat
        // credit oldest-first, same sign only
        float rem = dq;
        for (int i = 0; i < n && std::fabs(rem) > 1e-7f; ++i) {
            float o = s[i].amt;
            if (o > 0.0f && rem > 0.0f) { float tk = o < rem ? o : rem; s[i].amt -= tk; rem -= tk; }
            else if (o < 0.0f && rem < 0.0f) { float tk = o > rem ? o : rem; s[i].amt -= tk; rem -= tk; }
        }
        float P0 = 0.0f;
        for (int i = 0; i < n; ++i) P0 += s[i].amt;
        bool still = nowUs >= lastMoveUs && (float)((double)(nowUs - lastMoveUs) * 1e-3) >= stallMs;
        int k = 0; float Pm = 0.0f;
        for (int i = 0; i < n; ++i) {
            float ageMs = nowUs > s[i].tsUs ? (float)((double)(nowUs - s[i].tsUs) * 1e-3) : 0.0f;
            if (ageMs >= expireMs) continue;
            if (still && std::fabs(P0) > stallMinP && ageMs >= stallMs) continue;
            if (std::fabs(s[i].amt) > 1e-4f) { s[k++] = s[i]; Pm += s[i].amt; }
        }
        n = k; P = Pm; C = qUn + P;
    }

    // Age (ms) of the oldest undelivered entry: 0 when the ledger is empty (v37).
    float OldestAgeMs(uint64_t nowUs) const {
        if (n <= 0 || nowUs <= s[0].tsUs) return 0.0f;
        return (float)((double)(nowUs - s[0].tsUs) * 1e-3);
    }

    // Mouse counts for the aim point (deg, same frame as C; + = camera must increase).
    // Deadbeat round(kp*e/G), clamped. Caller applies the calibrated dir sign, sends,
    // and calls Commit only if the send succeeded.
    int Plan(float aim, float kp) const {
        if (!(kp >= 0.15f && kp <= 1.0f)) kp = 0.9f;   // v37: kp 1.0 = full deadbeat (burst once)
        float e = aim - C;
        if (std::fabs(e) <= dead) return 0;
        float xf = kp * e / G;
        if (xf > (float)maxCounts) xf = (float)maxCounts;
        if (xf < -(float)maxCounts) xf = -(float)maxCounts;
        return (int)RoundI(xf);
    }

    // After a successful send: the travel becomes pending; opposing pending is netted
    // first because the camera only ever moves the net amount.
    void Commit(uint64_t nowUs, int x) {
        if (x == 0 || noPending) return;
        float amt = G * (float)x;
        int k = 0;
        for (int i = 0; i < n; ++i) {
            if (std::fabs(amt) > 1e-7f && s[i].amt * amt < 0.0f) {
                float tk = std::fabs(s[i].amt) < std::fabs(amt) ? std::fabs(s[i].amt) : std::fabs(amt);
                s[i].amt += s[i].amt < 0.0f ? tk : -tk;
                amt += amt > 0.0f ? -tk : tk;
            }
            if (std::fabs(s[i].amt) > 1e-4f) s[k++] = s[i];
        }
        n = k;
        if (std::fabs(amt) > 1e-4f) {
            if (n >= CAP) { for (int i = 1; i < n; ++i) s[i - 1] = s[i]; --n; }
            s[n].tsUs = nowUs; s[n].amt = amt; ++n;
        }
        float Pm = 0.0f;
        for (int i = 0; i < n; ++i) Pm += s[i].amt;
        P = Pm; C = qUn + P;
    }
};

// ---------------------------------------------------------------- v39 per-axis snap + pending stream
// v38 live trace (36 episodes, 2611 ticks): static holds parked 0.2-0.3 deg off the aim
// point - dead was 0.25 and snaps were sized with the raw quat gain (0.126/cnt) while the
// camera sits off the player and orbits as it turns, so rotating by dq moves the aim bearing
// by only (1-kappa)*dq (kappa ~ 0.14 measured): every snap undershot ~15%, and the 1-4
// count trims left over are delivered erratically (2-count strokes dropped 3/5, gains
// 0.03-0.26 deg/cnt). Movers trailed 0.5-1.7 deg: Burst/Wait was one shared state machine
// so a pitch snap froze the yaw trickle ~100 ms (ep34 t=252-350: cmdY 0 with rY +18..26
// deg/s), a moving axis kept doing snap-wait cycles (burst only once errNow > 2 deg), and
// the trickle P term (errNow/leadV, 60 ms horizon on a 40-70 ms round trip) limit-cycled:
// quat stalls 40-77 ms, counts pile up, the lump overshoots.
// v39: independent state per axis.
// Static: burst sized on the error-basis gain gErr = kOrbit*gain (kOrbit = 0.85 = 1-kappa)
// with the quat-basis gain adapted from every delivered burst of >= 8 counts; Wait settles
// on motion+quiet, or retries after retryMs when a burst never shows up.
// Moving: never waits; commands rateW/kOrbit + (errNow-P)/leadV (error-basis) through a
// pending scalar P (sent gErr*counts, credited same-sign by kOrbit*quat travel, leaked with
// kPendLeakS, dropped after kPendStallS without motion) so in-flight travel is not commanded
// twice; a burst fires when the pending-adjusted error |errNow-P| exceeds snap, and the
// stream resumes once the burst's ticks are sent. The controller is a velocity loop: it
// holds the camera ON the present bearing (no aim lead - a lead with rate feedforward makes
// the camera sit permanently ahead by rate*leadV; test sim), so leadV is only the P-term
// horizon. rateW = caller bearing rate minus kOrbitShift*quat velocity: the camera orbits
// the player, so the measured bearing moves by kappa*q' when the camera itself turns;
// feeding that back made every snap's delivery look like target motion (camera crept past).
struct SnapAxis {
    enum Phase { Idle = 0, Burst = 1, Wait = 2 };
    // config (copied from Snap every Step; Step clamps again)
    float dead = 0.08f;          // deg: static axis bursts only outside this
    float snap = 1.2f;           // deg: moving axis bursts when |errNow - P| exceeds this
    float gain = 0.126f;         // deg per count (quat basis) prior
    int   step = 10;             // max counts per tick
    int   maxC = 200;            // max counts in one burst
    float quietMs = 30.0f, settleMaxMs = 120.0f, retryMs = 80.0f, leadV = 0.06f, stillEps = 0.01f;
    int   track = 1;
    // state
    int   ph = Idle, rem = 0, burstN = 0;   // burstN: signed counts queued in the static burst
    float acc = 0.0f;
    float P = 0.0f;              // pending error-basis travel (deg), moving axis
    float qVel = 0.0f;           // quat EW-LS slope (deg/s), same fit as the caller's rate
    float gEst = 0.0f; bool gInit = false;
    float qPrev = 0.0f, qStart = 0.0f, qLast = 0.0f;
    bool  haveQ = false, moved = false, wasMov = false;
    uint64_t stillUs = 0, burstEndUs = 0, lastUs = 0, lastMoveUs = 0;
    static const int HN = 24;
    uint64_t ht[HN] = {}; float hq[HN] = {}; int hh = 0, hn = 0;
    float mC = 0.0f, mQ = 0.0f; uint64_t mT0 = 0;   // moving-window gain estimate

    static constexpr float kOrbit = 0.85f;       // 1 - kappa: error-basis travel per quat degree
    static constexpr float kOrbitShift = 0.15f;  // kappa: bearing drift per quat degree
    static constexpr float kPendLeakS = 0.16f;
    static constexpr float kPendStallS = 0.11f;
    static constexpr float kPendMax = 2.5f;

    void Clear() {
        ph = Idle; rem = 0; burstN = 0; acc = 0.0f; P = 0.0f; qVel = 0.0f;
        haveQ = false; moved = false; wasMov = false;
        stillUs = burstEndUs = lastUs = lastMoveUs = 0;
        hh = 0; hn = 0; mC = 0.0f; mQ = 0.0f; mT0 = 0;
    }
    float GainQ() const { return (gInit && gEst > 0.0f) ? gEst : gain; }

    // Same EW least-squares slope fit as the caller's bearing rate (80 ms window, tau 20 ms):
    // being the same linear operator, slope(bearing) - kappa*slope(quat) cancels the orbit
    // term exactly, whatever the delivery shape.
    void PushQ(uint64_t t, float q) {
        ht[hh] = t; hq[hh] = q; hh = (hh + 1) % HN; if (hn < HN) ++hn;
        double sw = 0, st = 0, stt = 0, sy = 0, sty = 0; int m = 0;
        for (int k = 0; k < hn; ++k) {
            const int idx = (hh - 1 - k + 2 * HN) % HN;
            if (t - ht[idx] > 80000ull) break;
            const double dt = (double)((int64_t)ht[idx] - (int64_t)t) * 1e-6;
            const double w = std::exp(dt / 0.020);
            sw += w; st += w * dt; stt += w * dt * dt; sy += w * hq[idx]; sty += w * dt * hq[idx]; ++m;
        }
        if (m >= 3) {
            const double den = sw * stt - st * st;
            if (den > 1e-9) qVel = (float)((sw * sty - st * sy) / den);
        }
    }

    // Target switched (entity change): a static burst in flight keeps settling in Wait; a
    // queued moving burst is dropped and the new head gets a fresh look next tick.
    void Retarget(uint64_t nowUs, float q) {
        acc = 0.0f; P = 0.0f;
        if (ph == Burst) {
            rem = 0; burstN = 0;
            if (wasMov) ph = Idle;
            else {
                ph = Wait; moved = false; burstEndUs = stillUs = nowUs;
                qStart = qLast = q; haveQ = true; qPrev = q;
            }
        }
    }

    void Step(uint64_t nowUs, float q, float errNow, float rate, int& out) {
        out = 0;
        float dt = 0.004f;
        if (lastUs && nowUs > lastUs) dt = (float)((double)(nowUs - lastUs) * 1e-6);
        lastUs = nowUs;
        if (dt > 0.05f) dt = 0.05f;
        float dq = 0.0f;
        if (haveQ) dq = q - qPrev;
        qPrev = q; haveQ = true;
        PushQ(nowUs, q);
        const float rateW = rate - kOrbitShift * qVel;
        const bool mov = track && std::fabs(rateW) >= 2.0f;
        if (mov != wasMov) {
            ph = Idle; rem = 0; burstN = 0; acc = 0.0f; P = 0.0f; moved = false; wasMov = mov;
            lastMoveUs = nowUs; mC = 0.0f; mQ = 0.0f; mT0 = 0;
        }
        const float gQ = GainQ();
        const float gErr = kOrbit * gQ;

        if (mov) {
            if (P * dq > 0.0f) {
                float tk = kOrbit * std::fabs(dq);
                const float ap = std::fabs(P);
                if (tk > ap) tk = ap;
                P += (P > 0.0f) ? -tk : tk;
            }
            if (std::fabs(dq) > 0.006f) lastMoveUs = nowUs;
            if (P != 0.0f && nowUs > lastMoveUs &&
                (double)(nowUs - lastMoveUs) * 1e-6 >= (double)kPendStallS) P = 0.0f;
            P *= 1.0f - dt / kPendLeakS;
            if (P > kPendMax) P = kPendMax; else if (P < -kPendMax) P = -kPendMax;

            int c = 0;
            if (ph == Burst) {
                c = rem; if (c > step) c = step; else if (c < -step) c = -step;
                rem -= c;
                if (rem == 0) ph = Idle;
                if (c != 0) P += gErr * (float)c;
            } else {
                const float eNow = errNow - P;
                if (std::fabs(eNow) > snap) {
                    int t = (int)RoundI(eNow / gErr);
                    if (t > maxC) t = maxC; else if (t < -maxC) t = -maxC;
                    if (t == 0) t = (eNow >= 0.0f) ? 1 : -1;
                    c = t; if (c > step) c = step; else if (c < -step) c = -step;
                    rem = t - c;
                    ph = (rem != 0) ? Burst : Idle;
                    if (c != 0) P += gErr * (float)c;
                } else {
                    acc += (rateW / kOrbit + eNow / leadV) * dt / gErr;
                    c = (int)acc;
                    if (c > step) c = step; else if (c < -step) c = -step;
                    acc -= (float)c;
                    if (acc > 2.0f) acc = 2.0f; else if (acc < -2.0f) acc = -2.0f;
                    if (c != 0) P += gErr * (float)c;
                }
            }
            out = c;
            // The live streaming gain is not the isolated-burst gain (v38 rows: ~0.10/cnt
            // trickle vs 0.13-0.14 bursts), and the pending term integrates any error: adapt
            // the quat-basis gain from delivered quat travel per commanded count over 0.5 s
            // streaming windows, clamped to the prior's range.
            if (mT0 == 0) mT0 = nowUs;
            mC += (float)c; mQ += dq;
            if (nowUs > mT0 && (double)(nowUs - mT0) * 1e-6 >= 0.5) {
                if (std::fabs(mC) >= 20.0f && std::fabs(mQ) >= 1.0f) {
                    const float gm = mQ / mC;
                    if (gm > gain * 0.55f && gm < gain * 1.6f && gm > 0.02f && gm < 0.4f) {
                        if (!gInit) { gEst = gain; gInit = true; }
                        gEst = 0.85f * gEst + 0.15f * gm;
                    }
                }
                mT0 = nowUs; mC = 0.0f; mQ = 0.0f;
            }
            return;
        }

        // ---- static axis: burst, settle, trim ----
        if (ph == Wait) {
            const float d = q - qLast;
            if (!moved) {
                if (std::fabs(q - qStart) > stillEps) { moved = true; stillUs = nowUs; }
            } else if (std::fabs(d) > stillEps) stillUs = nowUs;
            qLast = q;
            const double sinceEnd = (nowUs > burstEndUs) ? (double)(nowUs - burstEndUs) * 1e-6 : 0.0;
            const double still = (nowUs > stillUs) ? (double)(nowUs - stillUs) * 1e-6 : 0.0;
            const bool quiet = moved && still >= (double)quietMs * 1e-3;
            const bool retry = !moved && sinceEnd >= (double)retryMs * 1e-3;
            const bool forced = moved && sinceEnd >= (double)settleMaxMs * 1e-3;
            if (!quiet && !retry && !forced) return;
            if (moved && (burstN >= 8 || burstN <= -8)) {
                const float gm = (q - qStart) / (float)burstN;
                if (gm > gain * 0.55f && gm < gain * 1.6f && gm > 0.02f && gm < 0.4f) {
                    if (!gInit) { gEst = gain; gInit = true; }
                    gEst = 0.5f * gEst + 0.5f * gm;
                }
            }
            ph = Idle; moved = false; burstN = 0; acc = 0.0f;
        }
        if (ph == Burst) {
            int c = rem; if (c > step) c = step; else if (c < -step) c = -step;
            rem -= c;
            if (rem == 0) { ph = Wait; moved = false; burstEndUs = nowUs; stillUs = nowUs; qLast = q; }
            out = c;
            return;
        }
        // Idle
        if (std::fabs(errNow) <= dead) return;
        const float gErrS = kOrbit * GainQ();
        int t = (int)RoundI(errNow / gErrS);
        if (t > maxC) t = maxC; else if (t < -maxC) t = -maxC;
        if (t == 0) t = (errNow >= 0.0f) ? 1 : -1;
        burstN = t; qStart = q; qLast = q;
        int c = t; if (c > step) c = step; else if (c < -step) c = -step;
        rem = t - c;
        if (rem != 0) ph = Burst;
        else { ph = Wait; moved = false; burstEndUs = nowUs; stillUs = nowUs; }
        out = c;
    }
};

struct Snap {
    enum Phase { Idle = 0, Burst = 1, Wait = 2 };
    // config (InputTick writes these every tick from the hot-reloaded ini; Step clamps
    // them again so a bad value never divides by zero)
    float deadY = 0.08f, deadP = 0.08f;   // deg: static axis snaps only outside this
    float snapY = 1.2f, snapP = 1.0f;     // deg: moving axis bursts when |errNow-P| exceeds this
    float gainY = 0.126f, gainP = 0.06f;  // deg per count (quat basis)
    int   step = 10;                      // max counts per axis per tick inside a burst
    int   maxY = 200, maxP = 200;         // max counts in one burst per axis
    float quietMs = 30.0f;                // quat still this long after motion -> settled
    float settleMaxMs = 120.0f;           // ... or this long after the last send tick anyway
    float retryMs = 80.0f;                // static burst that never moved the quat -> resend
    int   track = 1;                      // 1 = stream + pending on moving axes
    float leadV = 0.06f;                  // s: moving-axis P-term horizon (loop time constant)
    float stillEps = 0.01f;               // deg quat change counted as motion
    SnapAxis ay, ap;

    void Clear() { ay.Clear(); ap.Clear(); }
    void Retarget(uint64_t nowUs, float qy, float qp) { ay.Retarget(nowUs, qy); ap.Retarget(nowUs, qp); }

    // One control tick. errNowY/P = target bearing minus camera (deg, + = camera must
    // grow; caller passes the live bearing and the unwrapped quat in qy/qp); rateY/P =
    // bearing rate (deg/s, caller deadbands |rate| < 2 to 0). Outputs signed counts in
    // camera-degree sign (0,0 = send nothing this tick).
    void Step(uint64_t nowUs, float qy, float qp, float errNowY, float errNowP,
              float rateY, float rateP, int& sx, int& sy) {
        if (!(gainY >= 0.02f && gainY <= 0.8f)) gainY = 0.126f;
        if (!(gainP >= 0.02f && gainP <= 0.8f)) gainP = 0.06f;
        if (step < 1) step = 1; if (step > 26) step = 26;
        if (maxY < 1) maxY = 1; if (maxY > 1000) maxY = 1000;
        if (maxP < 1) maxP = 1; if (maxP > 1000) maxP = 1000;
        if (!(quietMs >= 1.0f && quietMs <= 500.0f)) quietMs = 30.0f;
        if (!(settleMaxMs >= 50.0f && settleMaxMs <= 1000.0f)) settleMaxMs = 120.0f;
        if (!(retryMs >= 20.0f && retryMs <= 500.0f)) retryMs = 80.0f;
        if (!(leadV >= 0.02f && leadV <= 0.2f)) leadV = 0.06f;
        if (!(stillEps >= 0.002f && stillEps <= 0.2f)) stillEps = 0.01f;
        if (!(deadY >= 0.0f && deadY <= 5.0f)) deadY = 0.08f;
        if (!(deadP >= 0.0f && deadP <= 5.0f)) deadP = 0.08f;
        if (!(snapY >= 0.1f && snapY <= 10.0f)) snapY = 1.2f;
        if (!(snapP >= 0.1f && snapP <= 10.0f)) snapP = 1.0f;
        ay.dead = deadY; ay.snap = snapY; ay.gain = gainY; ay.step = step; ay.maxC = maxY;
        ay.quietMs = quietMs; ay.settleMaxMs = settleMaxMs; ay.retryMs = retryMs; ay.leadV = leadV;
        ay.stillEps = stillEps; ay.track = track;
        ap.dead = deadP; ap.snap = snapP; ap.gain = gainP; ap.step = step; ap.maxC = maxP;
        ap.quietMs = quietMs; ap.settleMaxMs = settleMaxMs; ap.retryMs = retryMs; ap.leadV = leadV;
        ap.stillEps = stillEps; ap.track = track;
        ay.Step(nowUs, qy, errNowY, rateY, sx);
        ap.Step(nowUs, qp, errNowP, rateP, sy);
    }
};

// ---------------------------------------------------------------- v41 zero-added-latency stream (AimCtrlVar=3)
// Built for "High FPS = High" + "Experimental Frame Rate Boost" ON (look tick ~118.7 Hz).
// Live FRB-ON plant (v38 probe, 36 trials): a stroke is fully delivered by 16-71 ms
// (55% at L ~ U(16,54) ms, 4 x 11.25% at +4.2..16.8 ms; t50 41.6 ms, max 100 ms, zero
// overshoot). v40 added a +12 ms shift and a 20% +80 ms queued tail to that kernel; the
// live v40 log showed the model outlasting real delivery (strokes land 28-37 ms after
// send), so after a stroke landed P still reported it pending and the deep deadbeat
// (kp 0.9, dead 0.06) fired equal-and-opposite cancel strokes -> +/-0.4 deg left-right
// chatter at ~15 Hz and +/-20 count flips when approaching. v41 model: the probe kernel
// shifted +9 ms only (K = 0 by ~80 ms, mean 48.7 ms; slightly conservative so pending
// overhang stops a stroke rather than causing overshoot):
//   S = sum over strokes sent in the last 80 ms of x * K(age)       (counts still in flight)
//   P = G * S                                                       (degrees)
//   e_aim = (b - q) + w * (age + H),   w = bearing rate - kappa * quat rate (orbit-corrected)
//   need  = e_aim / (1 - kappa) - P,   x = round(kp * need / G) clamped to maxCounts
// v41 anti-chatter rules:
//   - deadband applies to the visible (lead-corrected) error e_aim AND to need; dead 0.12 deg
//     is one stroke quantum (1 count ~ 0.1 deg), so a settled aim sends nothing.
//   - sign guard: need is zeroed when it opposes e_aim. The controller never reverses on
//     pending-model overhang alone; it waits for the real error to cross zero, so a wrong
//     (too slow/strong) pending estimate undershoots instead of oscillating.
//   - kp 0.6 (was 0.9) and maxCounts ~12 (was 20): smaller lumps, larger stability margin
//     for the stochastic stroke latency (sim: overshoot <= 0.2 deg over 6 plant variants).
//   - gain window: alpha 0.15 and only when commands are coherent (|dX| >= 0.6 sum|x|),
//     so oscillating commands cannot corrupt G.
//   - no-response guard: strokes streamed for >150 ms with the quat not moving at all
//     (frozen/stale quat, look mode gone) stop until the quat moves again (retry 400 ms).
// The committed aim (quat + pending travel) is driven onto the predicted bearing on EVERY
// tick, so the controller adds no latency of its own. Fixed point: e_ss = w * (E[u] - H) = 0
// with H = kernel mean, for ANY plant delay; the kernel only sets damping/stability.
// Gain G adapts from the conservation identity dq = G * (dX + S0 - S) over 200 ms windows.
// Validated in %TEMP%\nyx_exp\sim41*.py against trace-lumpy / probe / gain-mismatch plants.
struct Kern {
    static const int RN = 300;          // tick ring: 1.2 s at 250 Hz
    static const int QN = 24;           // quat history for the rate fit (80 ms)
    static const int KN = 192;          // kernel table, 1 ms steps 0..191 ms
    struct Ent { uint64_t tUs; short x; float q; float S; };
    Ent   r[RN] = {}; int rn = 0, ri = 0;
    uint64_t qt[QN] = {}; float qv[QN] = {}; int qn = 0, qi = 0;
    float kt[KN] = {}; float kMean = 0.049f; bool kInit = false;
    float G0 = 0.105f;                  // deg per count prior (quat basis)
    float G  = 0.105f;                  // adapted deg per count
    float dead = 0.12f;                 // deg: no stroke inside this error
    int   maxCounts = 20;               // counts per tick clamp
    float kappa = 0.0f;                 // orbit coupling (yaw R/dist, pitch 0)
    float leadMs = 0.0f;                // 0 = kernel mean (unbiased); >0 overrides (ms)
    float H = 0.049f;                   // s: aim lead used this tick
    float P = 0.0f, S = 0.0f;           // pending travel (deg) / counts at this tick (logging)
    float wExt = 0.0f;                  // orbit-corrected bearing rate (deg/s, logging)
    float qUn = 0.0f; bool haveQ = false;
    float rateQ = 0.0f, secQ = 0.0f; bool secQok = false;
    float tickQ = 0.0f, tickS = 0.0f;
    uint64_t nextGUs = 0;
    uint64_t blkUs = 0; float blkQ = 0.0f; int blkX = 0; bool blkOn = false;   // v41 no-response guard

    // pending fraction of the probe kernel at tau ms (L 16..54 ms + 4.2 ms x 4 tail)
    static float Base(float t) {
        static const float tl[5] = { 0.0f, 4.2f, 8.4f, 12.6f, 16.8f };
        static const float tw[5] = { 0.55f, 0.1125f, 0.1125f, 0.1125f, 0.1125f };
        float s = 0.0f;
        for (int i = 0; i < 5; ++i) {
            float x = t - tl[i];
            float p = x <= 16.0f ? 1.0f : (x >= 54.0f ? 0.0f : (54.0f - x) / 38.0f);
            s += tw[i] * p;
        }
        return s;
    }
    void Build() {
        if (kInit) return;
        kInit = true;
        double sum = 0.0;
        for (int ms = 0; ms < KN; ++ms) {
            kt[ms] = Base((float)ms - 9.0f);   // v41: probe kernel, -9 ms shift, no +80 ms tail
            sum += kt[ms];
        }
        kMean = (float)(sum * 0.001);
    }
    void Clear() {
        Build();
        rn = 0; ri = 0; qn = 0; qi = 0; haveQ = false; qUn = 0.0f;
        P = S = 0.0f; G = G0; nextGUs = 0; rateQ = secQ = 0.0f; secQok = false;
        wExt = 0.0f; H = kMean;
        blkUs = 0; blkQ = 0.0f; blkX = 0; blkOn = false;
    }
    // EW-LS slope of the unwrapped quat (80 ms / tau 20 ms, same operator as the bearing
    // fit) + 10 ms secant for the reversal guard
    void SlopeQ(uint64_t nowUs) {
        rateQ = 0.0f; secQ = 0.0f; secQok = false;
        if (qn >= 3) {
            double sw = 0, st = 0, stt = 0, sy = 0, sty = 0; int m = 0;
            for (int k = 0; k < qn; ++k) {
                int idx = (qi - 1 - k + 2 * QN) % QN;
                if (nowUs - qt[idx] > 80000ull) break;
                double d = (double)((int64_t)qt[idx] - (int64_t)nowUs) * 1e-6;
                double w = std::exp(d / 0.020);
                sw += w; st += w * d; stt += w * d * d; sy += w * qv[idx]; sty += w * d * qv[idx]; ++m;
            }
            if (m >= 3) {
                double den = sw * stt - st * st;
                if (den > 1e-12) {
                    float rr = (float)((sw * sty - st * sy) / den);
                    if (rr == rr && std::fabs(rr) < 400.0f) rateQ = rr;
                }
            }
        }
        if (qn >= 2) {
            int inew = (qi - 1 + QN) % QN;
            for (int k = 1; k < 5 && k < qn; ++k) {
                int idx = (qi - 1 - k + 2 * QN) % QN;
                int64_t span = (int64_t)(qt[inew] - qt[idx]);
                if (span >= 10000) {
                    float s = (float)((double)(qv[inew] - qv[idx]) * 1e6 / (double)span);
                    if (s == s) { secQ = s; secQok = true; }
                    break;
                }
            }
        }
    }
    // One control tick, before planning. q = live camera quat (deg); b = newest raw head
    // bearing sample (same unwrapped frame as q); ageSec = age of that sample; rateB/secB =
    // caller's bearing rate fit (deg/s) and its 10 ms secant. Returns counts in camera-degree
    // sign (+ = quat must grow). Call Commit(nowUs, sentCounts) after the send attempt.
    int Step(uint64_t nowUs, float q, float b, float ageSec, float rateB, float secB, bool hasSecB, float kpIn) {
        Build();
        if (!haveQ) { haveQ = true; qUn = q; }
        qUn += aimmath::AngleDiff(q, qUn);
        qt[qi] = nowUs; qv[qi] = qUn; qi = (qi + 1) % QN; if (qn < QN) ++qn;
        SlopeQ(nowUs);
        // v41 no-response guard: strokes streamed while the quat has not moved at all
        // (frozen/stale quat or look mode gone) -> stop steering; retry every 400 ms.
        if (blkUs && std::fabs(qUn - blkQ) >= 0.05f) { blkUs = 0; blkX = 0; blkOn = false; }
        if (blkOn && nowUs - blkUs > 400000ull) { blkUs = 0; blkX = 0; blkOn = false; }
        if (blkOn) { S = 0.0f; P = 0.0f; tickQ = qUn; tickS = 0.0f; wExt = 0.0f; return 0; }
        float Ssum = 0.0f;
        for (int k = 0; k < rn; ++k) {
            int j = (ri - 1 - k + 2 * RN) % RN;
            uint64_t age = nowUs > r[j].tUs ? nowUs - r[j].tUs : 0ull;
            if (age >= (uint64_t)KN * 1000ull) break;
            if (r[j].x) {
                uint64_t ms = (age + 500ull) / 1000ull;
                Ssum += (float)r[j].x * kt[ms < (uint64_t)KN ? (int)ms : KN - 1];
            }
        }
        float w = rateB - kappa * rateQ;
        if (hasSecB && secQok && std::fabs(secB) < 160.0f && std::fabs(secQ) < 160.0f)
            w = ReversalRate(w, secB - kappa * secQ);
        if (!(std::fabs(w) <= 160.0f)) w = 0.0f;
        if (std::fabs(w) < 1.5f) w = 0.0f;
        wExt = w;
        float kp = kpIn; if (!(kp >= 0.15f && kp <= 1.0f)) kp = 1.0f;
        if (!(dead >= 0.0f && dead <= 5.0f)) dead = 0.12f;
        if (maxCounts < 1) maxCounts = 1; if (maxCounts > 400) maxCounts = 400;
        if (!(G >= 0.03f && G <= 0.25f)) G = 0.105f;
        if (!(kappa >= 0.0f && kappa <= 0.6f)) kappa = 0.0f;
        H = leadMs > 0.0f ? leadMs * 0.001f : kMean;
        if (!(H >= 0.0f && H <= 0.2f)) H = kMean;
        if (!(ageSec >= 0.0f)) ageSec = 0.0f; if (ageSec > 0.2f) ageSec = 0.2f;
        S = Ssum; P = G * Ssum;
        tickQ = qUn; tickS = Ssum;
        float e = b - qUn;
        float eAim = e + w * (ageSec + H);
        float ok = 1.0f - kappa;
        float need = eAim / ok - P;
        if (need * eAim < 0.0f) need = 0.0f;   // v41: never reverse on pending-model overhang alone
        int x = 0;
        if (std::fabs(eAim) > dead && std::fabs(need) > dead) {
            float xf = kp * need / G;
            if (xf > (float)maxCounts) xf = (float)maxCounts;
            if (xf < -(float)maxCounts) xf = -(float)maxCounts;
            x = (int)RoundI(xf);
        }
        return x;
    }
    // After the send attempt (x = counts actually delivered to the driver, 0 if none/failed):
    // record the tick for the pending sum and run the gain window.
    void Commit(uint64_t nowUs, int x) {
        if (x > 30000) x = 30000; if (x < -30000) x = -30000;
        r[ri].tUs = nowUs; r[ri].x = (short)x; r[ri].q = tickQ; r[ri].S = tickS;
        ri = (ri + 1) % RN; if (rn < RN) ++rn;
        if (x != 0) {
            if (!blkUs) { blkUs = nowUs; blkQ = tickQ; blkX = 0; }
            blkX += (x < 0 ? -x : x);
            if (!blkOn && blkX >= 8 && nowUs - blkUs > 150000ull) { blkOn = true; rn = 0; }
        }
        if (nowUs < nextGUs || rn <= 5) return;
        nextGUs = nowUs + 50000ull;
        uint64_t t0 = nowUs > 200000ull ? nowUs - 200000ull : 0ull;
        int a = -1;
        for (int k = 0; k < rn; ++k) {
            int j = (ri - 1 - k + 2 * RN) % RN;
            if (r[j].tUs <= t0) { a = j; break; }
        }
        if (a < 0 || t0 - r[a].tUs >= 30000ull) return;
        float dX = 0.0f, sX = 0.0f;
        for (int k = 0; k < rn; ++k) {
            int j = (ri - 1 - k + 2 * RN) % RN;
            if (r[j].tUs <= t0) break;
            dX += (float)r[j].x;
            sX += std::fabs((float)r[j].x);
        }
        float den = dX + r[a].S - tickS;
        float dqw = tickQ - r[a].q;
        if (std::fabs(dX) < 12.0f || std::fabs(dX) < 0.6f * sX || std::fabs(den) < 0.6f * std::fabs(dX) || std::fabs(dqw) < 0.25f || den * dqw <= 0.0f) return;
        float gm = dqw / den;
        if (gm > 0.03f && gm < 0.25f) {
            G += 0.15f * (gm - G);
            if (G < 0.03f) G = 0.03f;
            if (G > 0.25f) G = 0.25f;
        }
    }
};

// ---------------------------------------------------------------- v42 velocity-form relock (AimVelLaw 1..3)
// Task 2 sim winner (tasks/aim-relock-plan.md): follow the measured head rate, trim with P,
// integrate ONLY while the target is moving. No kernel, no pending ledger, no gain learning,
// no lead bias. Per control tick (dt = measured step, ~8.3 ms at 120 Hz; 240 Hz identical):
//   e     = b - q                       (deg; b = newest raw bearing sample, q = unwrapped quat)
//   w     = rateB - kappa * rateQ       (deg/s; orbit-corrected head rate; 1.5 deadband, 160 -> 0)
//   ePred = e + w * (age + lead)        (lead = 0: age compensation only)
//   gate  : |w| != 0 for gateSec (83 ms) continuously -> "moving" (timer rises/falls with dt)
//   I    += ki*ePred*dt - I*dt/tauI     while moving, else I -= I*dt/tauStatic; |I| <= Icap
//   v     = w + kp*ePred + I
//   xf    = v*dt/(G*(1-kappa)) + frac; x = round(xf) clamped +-maxCounts; frac = clamp(xf - x, +-1)
//   dead  : |ePred| < dead && w == 0 && |I| < kp*dead -> x = 0, frac = 0
// The gate keeps static steps pure P (an always-on integral wound up on steps: over 0.27-2.35 deg)
// while movers lose the gain-prior error (mover 30/60 deg/s steady |e| 0.26/0.54 vs pure P 0.77/1.52).
// Sim kp presets (cap 20, dead 0.06): 1 balanced 8.5 (over 0.04 deg, settle 0.31 s med, holds
// gain prior +18% under 0.15 deg), 2 fast 9.8 (over 0.08, settle 0.24 s, prior must be within ~5%),
// 3 robust 7.5 (over 0.04 up to +25% low prior, settle 0.38 s). 30 Hz (dt > 25 ms): NOT valid.
inline float VelPresetKp(int law) {
    return law == 1 ? 8.5f : (law == 2 ? 9.8f : (law == 3 ? 7.5f : 0.0f));
}

// v75 slew boost: measured batch gain eta(U) relative to the linear <=20-count region.
// Inverse used by Vel::Step to pick the raw stroke U whose delivered rotation matches the
// requested effective count: U * eta(U) * G ~= wanted angle.
inline float VelSlewEta(int a) {
    if (a <= 20) return 1.0f;
    if (a <= 52) return 0.72f;
    if (a <= 100) return 0.56f;
    return 0.70f;
}

// v86 distance-aware stop band for the velocity laws. A settled crosshair must stay
// inside the head sphere (angular radius atan(0.14 m / dist)), but a deadband below half
// a stroke quantum re-triggers the quantized limit cycle. Take min(cfg, 0.20*headRad)
// with a half-quantum floor, never exceeding the configured deadband.
inline float VelDeadband(float cfgDeg, float headRadDeg, float quantumDeg) {
    if (!(cfgDeg > 0.0f)) return 0.0f;
    float lo = 0.5f * quantumDeg;
    if (!(lo >= 0.0f)) lo = 0.0f;
    if (lo > cfgDeg) lo = cfgDeg;
    float d = (headRadDeg == headRadDeg) ? 0.20f * headRadDeg : cfgDeg;
    if (d < lo) d = lo;
    if (d > cfgDeg) d = cfgDeg;
    return d;
}

// v89 press-snap sizing (deg -> raw counts in one stroke). v87 inverted a simulated batch
// yield table (VelSlewEta: 1.0/0.72/0.56/0.70) for both axes; live v87.1 showed the real
// stroke gain sits near G (median 0.91*G yaw, pitch slow/variable) with outliers up to
// 1.6*G, so the table inversion mis-sized the stroke. v89 inverts linearly on G and aims
// to close only SnapFrac (0.75) of the error; the velocity law closes the rest without
// overshooting:
//   U = round(|err| * frac / (G * (1 - kappa)))
// The stroke is count-capped so a mis-modeled lump cannot throw a huge outlier.
inline int SnapCounts(float errDeg, float Gdeg, float kappa, float frac = 0.75f, int cap = 100) {
    if (!(errDeg == errDeg) || !(Gdeg >= 0.03f && Gdeg <= 0.25f)) return 0;
    if (!(frac >= 0.10f && frac <= 1.50f)) frac = 0.75f;
    if (!(kappa >= 0.0f && kappa <= 0.6f)) kappa = 0.0f;
    if (cap < 1) cap = 1;
    if (cap > 600) cap = 600;
    const float ax = std::fabs(errDeg);
    const float eff = ax * frac / (Gdeg * (1.0f - kappa));
    if (!(eff == eff) || eff < 0.5f) return 0;
    int u = (int)(eff + 0.5f);
    if (u < 1) u = 1;
    if (u > cap) u = cap;
    return (errDeg >= 0.0f) ? u : -u;
}

// v89 press-snap per-axis hold release. v87.1 released the hold only when BOTH axes reached
// 70% of the expected quat travel (or overshot), with a 120 ms timeout; live pitch reached
// its 70% before the timeout in only 7 of 18 presses (6 never got there, 5 arrived after
// it), so 11 of 18 holds ran the full 120 ms and the yaw overshoot sat frozen while the law
// was held off. Each axis now releases on its own evidence (d = quat travel this axis moved
// since the snap, expQ = quat travel that closes the bearing error):
//   delivered: same direction and |d| >= 70% of |expQ|
//   overshoot: |d| > |expQ| + 0.05 deg
//   reversed : moved the wrong way by > 0.10 deg (live: a pitch-only stroke steers yaw)
//   timeout  : holdMs elapsed since the stroke was sent (pump lag + up to ~33 ms tick wait
//              + 26 ms ramp -> 80 ms default covers the normal delivery)
inline bool SnapAxisRelease(float d, float expQ, uint64_t elapsedUs, float holdMs) {
    const float ae = std::fabs(expQ);
    if (!(ae > 0.02f)) return true;                      // nothing worth holding
    if (!(d == d)) return true;
    const bool same = (d * expQ) > 0.0f;
    if ((same && std::fabs(d) >= 0.70f * ae) || std::fabs(d) > ae + 0.05f) return true;
    if (!same && std::fabs(d) > 0.10f) return true;
    if (!(holdMs >= 5.0f && holdMs <= 300.0f)) holdMs = 80.0f;
    return elapsedUs > (uint64_t)(holdMs * 1000.0f);
}

// v52 pacing limiter (AimVelPace=1, off by default): the guest consumes everything queued at
// its look tick and drops the rotation gain once that lump exceeds 20 counts (velsim
// plant: <=20 x1.0, <=52 x0.72, <=100 x0.56, >100 x0.70). Capping the counts we send in any
// trailing look-tick window (TickClock period; 33 ms fallback) to 20 keeps every look tick
// inside the linear x1.0 region, so the simple pending ledger (x*G*(1-kappa)) is exact and
// no batch/eta modelling is needed.
struct PaceRing {
    static const int N = 128;             // up to 100 non-zero sends per look tick at cap 100 (each >= 1 count)
    uint64_t windowUs = 33000ull;         // v75: measured look-tick period (fallback 33 ms)
    int cap = 20;                         // v75: counts per look tick (AimVelSlewMax; 20 = v52)
    uint64_t t[N] = {}; int c[N] = {}; int i = 0, n = 0;
    void Clear() { i = 0; n = 0; }
    int Budget(uint64_t nowUs) const {
        int spent = 0;
        for (int k = 0; k < n; ++k) {
            int idx = (i - 1 - k + 2 * N) % N;
            if (nowUs >= t[idx] && nowUs - t[idx] <= windowUs) spent += c[idx];
        }
        int b = cap - spent;
        return b > 0 ? b : 0;
    }
    void Add(uint64_t nowUs, int x) {
        if (x == 0) return;
        t[i] = nowUs; c[i] = x < 0 ? -x : x; i = (i + 1) % N; if (n < N) ++n;
    }
    void Undo(int x) {                    // failed send: the stroke never left, refund the budget
        if (x == 0 || n <= 0) return;
        int last = (i - 1 + N) % N;
        if (c[last] == (x < 0 ? -x : x)) { i = last; --n; }
    }
};

struct Vel {
    static const int QN = 24;             // quat history for the rate fit (80 ms at 120-240 Hz)
    uint64_t qt[QN] = {}; float qv[QN] = {}; int qn = 0, qi = 0;
    bool  haveQ = false;
    float qUn = 0.0f;                     // unwrapped quat (deg)
    float rateQ = 0.0f;                   // deg/s at nowUs
    // tuning (InputTick writes these from the hot-reloaded ini; Step clamps them again)
    float G = 0.105f;                     // deg per count prior
    float kp = 8.5f;                      // deg/s per deg
    float ki = 60.0f;                     // 1/s^2
    float tauI = 0.6f;                    // s, integral leak (time constant)
    float Icap = 25.0f;                   // deg/s
    float tauStatic = 0.05f;              // s, bleed when the target is not moving
    float gateSec = 0.083f;               // s of continuous motion before I integrates
    float dead = 0.06f;                   // deg, static deadband
    int   maxCounts = 20;                 // counts per tick (linear gain regime <= 20)
    float rateDead = 1.5f, maxRate = 160.0f;
    bool  noFeed = false;                 // v87: static target -> suppress bearing-rate feedforward
    float kappa = 0.0f;                   // orbit coupling (yaw R/dist, pitch 0)
    float lead = 0.0f;                    // s extra lead (0; only for tests/tuning)
    float hyst = 0.0f;                    // deg, opposite-stroke hysteresis (0 = off; v47 AimHyst)
    int   lastDir = 0;                    // last non-zero stroke direction (+1/-1)
    // v49 in-flight pending ledger (AimVelPend=1, off by default): the guest queues strokes and
    // lands them a look tick later, so Vel re-commands the same raw error 3-4 times per look tick
    // tick. With pendOn the P/I/deadband/hyst act on the residual r = ep - pend (error still
    // in flight), pend drains on quat change dq*(1-kappa) like VelQ, with the same stuck leak.
    // v86: only meaningful quat motion (> dqNoise) counts as delivery or refreshes the watchdog;
    // sub-noise quaternion jitter used to keep lastDqUs fresh forever and freeze the loop inside
    // the deadband when a stroke was dropped. New strokes also refresh the watchdog; a stalled
    // ledger now leaks after 200 ms (tau 150 ms) instead of hiding the raw error indefinitely.
    bool  pendOn = false;
    float stuckMs = 200.0f, tauStuck = 0.15f;
    // state (also logging)
    float I = 0.0f, frac = 0.0f, movT = 0.0f;
    float wExt = 0.0f, ePred = 0.0f;
    float pend = 0.0f;                    // error deg, commanded but not yet seen in the quat
    uint64_t lastDqUs = 0;
    // v50 large-error gain boost (AimVelKpBig, 0 = off): slew a big switch error faster while
    // the near-target band (|e| <= 2.5 deg) keeps plain kp, so overshoot is unchanged there.
    float kpBig = 0.0f;                   // boost factor; kpEff = kp*(1 + kpBig*s)
    float kpEff = 0.0f;                   // last effective kp used (0 before first Step)
    // v52 pacing (AimVelPace): <= 20 counts in any trailing look-tick window (linear gain region).
    bool  pace = false;
    PaceRing pr;
    uint64_t slewT = 0;                   // v75: last boosted slew shot time (one lump per look tick)

    void Clear() { qn = 0; qi = 0; haveQ = false; qUn = 0.0f; rateQ = 0.0f; I = 0.0f; frac = 0.0f; movT = 0.0f; wExt = 0.0f; ePred = 0.0f; lastDir = 0; pend = 0.0f; lastDqUs = 0; slewT = 0; pr.Clear(); }
    void Switch() { I = 0.0f; frac = 0.0f; movT = 0.0f; lastDir = 0; }   // target switch: sim on_switch(), keep pend (queued rotation lands regardless)
    void Undo(int x) {                    // send failed: take the stroke back (and refund pacing)
        if (pace) pr.Undo(x);
        if (pr.cap > 20) slewT = 0;
        if (pendOn && x) {
            const int ax = x < 0 ? -x : x;
            const float eff = (pace && pr.cap > 20) ? (float)x * VelSlewEta(ax) : (float)x;
            pend -= eff * G * (1.0f - kappa);
        }
    }

    // EW-LS slope of the unwrapped quat (80 ms / tau 20 ms, same operator as Kern::SlopeQ)
    void SlopeQ(uint64_t nowUs) {
        rateQ = 0.0f;
        if (qn < 3) return;
        double sw = 0, st = 0, stt = 0, sy = 0, sty = 0; int m = 0;
        for (int k = 0; k < qn; ++k) {
            int idx = (qi - 1 - k + 2 * QN) % QN;
            if (qt[idx] > nowUs || nowUs - qt[idx] > 80000ull) break;
            double d = (double)((int64_t)qt[idx] - (int64_t)nowUs) * 1e-6;
            double w = std::exp(d / 0.020);
            sw += w; st += w * d; stt += w * d * d; sy += w * qv[idx]; sty += w * d * qv[idx]; ++m;
        }
        if (m >= 3) {
            double den = sw * stt - st * st;
            if (den > 1e-12) {
                float rr = (float)((sw * sty - st * sy) / den);
                if (rr == rr && std::fabs(rr) < 400.0f) rateQ = rr;
            }
        }
    }

    // One control tick. q = live camera quat (deg, may wrap); b = newest raw head bearing
    // sample (same unwrapped frame as q); ageSec = age of that sample; rateB = caller's
    // bearing rate fit (deg/s); dtSec = measured time since the previous control tick.
    // Returns counts in camera-degree sign (+ = quat must grow).
    int Step(uint64_t nowUs, float q, float b, float ageSec, float rateB, float dtSec) {
        if (!(G >= 0.03f && G <= 0.25f)) G = 0.105f;
        if (!(stuckMs >= 50.0f && stuckMs <= 5000.0f)) stuckMs = 200.0f;
        if (!(tauStuck >= 0.02f && tauStuck <= 5.0f)) tauStuck = 0.15f;
        if (!(kp >= 1.0f && kp <= 20.0f)) kp = 8.5f;
        if (!(ki >= 0.0f && ki <= 500.0f)) ki = 60.0f;
        if (!(tauI >= 0.05f && tauI <= 5.0f)) tauI = 0.6f;
        if (!(Icap >= 0.0f && Icap <= 200.0f)) Icap = 25.0f;
        if (!(tauStatic >= 0.005f && tauStatic <= 1.0f)) tauStatic = 0.05f;
        if (!(gateSec >= 0.01f && gateSec <= 0.5f)) gateSec = 0.083f;
        if (!(dead >= 0.0f && dead <= 5.0f)) dead = 0.06f;
        if (maxCounts < 1) maxCounts = 1; if (maxCounts > 400) maxCounts = 400;
        if (!(kappa >= 0.0f && kappa <= 0.6f)) kappa = 0.0f;
        if (!(lead >= 0.0f && lead <= 0.2f)) lead = 0.0f;
        if (!(hyst >= 0.0f && hyst <= 5.0f)) hyst = 0.0f;
        if (!(ageSec >= 0.0f)) ageSec = 0.0f; if (ageSec > 0.2f) ageSec = 0.2f;
        if (!(dtSec >= 0.001f)) dtSec = 0.001f; if (dtSec > 0.05f) dtSec = 0.05f;
        if (!haveQ) { haveQ = true; qUn = b + aimmath::AngleDiff(q, b); lastDqUs = nowUs; }   // first tick: join b's unwrapped frame
        float prevQ = qUn;
        qUn += aimmath::AngleDiff(q, qUn);
        qt[qi] = nowUs; qv[qi] = qUn; qi = (qi + 1) % QN; if (qn < QN) ++qn;
        SlopeQ(nowUs);
        if (pendOn) {
            // deliveries: a meaningful quat change dq closes the aim error by (1-kappa)*dq;
            // drain the queue. Sub-noise jitter must neither drain pend nor refresh the watchdog.
            float dq = qUn - prevQ;
            float dqe = dq * (1.0f - kappa);
            const float dqNoise = 0.004f;            // deg: < 1/10 of a pitch count, > quat jitter
            const bool moved = std::fabs(dq) > dqNoise;
            if (moved) lastDqUs = nowUs;
            if (pend != 0.0f && moved) {
                float before = pend;
                pend -= dqe;
                if (before * dqe > 0.0f && before * pend < 0.0f) pend = 0.0f;   // over-delivered: queue empty, excess stays in r
            }
            // stuck guard: a stroke that never lands must not hold the crosshair off target forever
            if (pend != 0.0f && (!lastDqUs || (nowUs >= lastDqUs && nowUs - lastDqUs > (uint64_t)(stuckMs * 1000.0f)))) {
                float k = dtSec / tauStuck; if (k > 1.0f) k = 1.0f;
                pend -= pend * k;
                if (std::fabs(pend) < 1e-4f) pend = 0.0f;
            }
            if (!(pend == pend) || std::fabs(pend) > 60.0f) pend = 0.0f;
        }
        float w = rateB - kappa * rateQ;
        if (!(std::fabs(w) < maxRate)) w = 0.0f;          // spike / NaN
        if (std::fabs(w) < rateDead) w = 0.0f;
        if (noFeed) w = 0.0f;                             // v87: static target: P-only, no rate lead
        float ep = (b - qUn) + w * (ageSec + lead);
        float err = pendOn ? (ep - pend) : ep;            // residual aim error once the queue lands
        if (w != 0.0f) movT = std::fmin(gateSec, movT + dtSec);
        else           movT = std::fmax(0.0f, movT - dtSec);
        if (movT >= gateSec) I += (ki * err - I / tauI) * dtSec;
        else                 I -= I * (dtSec / tauStatic);
        if (I > Icap) I = Icap; if (I < -Icap) I = -Icap;
        // v50: error-dependent gain for large switch errors (AimVelKpBig, 0 = off).
        if (!(kpBig >= 0.0f && kpBig <= 20.0f)) kpBig = 0.0f;
        kpEff = kp;
        if (kpBig > 0.0f) {
            const float kbLo = 2.5f, kbHi = 6.0f;          // constants: boost ramps over 2.5..6 deg
            float s = (std::fabs(err) - kbLo) / (kbHi - kbLo);
            if (s < 0.0f) s = 0.0f; if (s > 1.0f) s = 1.0f;
            kpEff = kp * (1.0f + kpBig * s);
        }
        float v = w + kpEff * err + I;
        if (pr.cap < 20) pr.cap = 20;
        if (pr.cap > 100) pr.cap = 100;
        const bool slew = pace && pr.cap > 20;   // v75: boosted law-3 pace cap (default 20 = v52)
        if (slew) {
            if (!(pr.windowUs >= 1000ull && pr.windowUs <= 200000ull)) pr.windowUs = 33000ull;
            const float winSec = (float)pr.windowUs * 1e-6f;
            const float xfWin = v * winSec / (G * (1.0f - kappa)) + frac;
            if (std::fabs(xfWin) > 20.0f) {
                int x = 0;
                const bool inWin = slewT != 0 && nowUs >= slewT && nowUs - slewT <= pr.windowUs;
                const int budget = pr.Budget(nowUs);
                if (!inWin && budget >= pr.cap) {
                    const float want = std::fabs(xfWin);
                    int bestU = 0; float bestErr = 1e30f;
                    for (int u = 1; u <= budget; ++u) {
                        const float d = std::fabs((float)u * VelSlewEta(u) - want);
                        if (d < bestErr - 1e-6f) { bestErr = d; bestU = u; }
                    }
                    if (bestU > 0) {
                        x = (xfWin > 0.0f) ? bestU : -bestU;
                        const int ax = x < 0 ? -x : x;
                        frac = xfWin - (float)x * VelSlewEta(ax);
                        if (frac > 1.0f) frac = 1.0f; if (frac < -1.0f) frac = -1.0f;
                        if (std::fabs(err) < dead && w == 0.0f && std::fabs(I) < kp * dead) { x = 0; frac = 0.0f; }
                        if (hyst > 0.0f && x != 0 && lastDir != 0 && (x > 0) != (lastDir > 0) &&
                            std::fabs(err) <= dead + hyst) { x = 0; frac = 0.0f; }
                        if (x != 0) {
                            lastDir = (x > 0) ? 1 : -1;
                            slewT = nowUs;
                            pr.Add(nowUs, x);
                        }
                    }
                }
                if (pendOn && x != 0) {
                    const int ax = x < 0 ? -x : x;
                    pend += (float)x * VelSlewEta(ax) * G * (1.0f - kappa);
                    lastDqUs = nowUs;                // fresh stroke: start a new delivery window
                }
                wExt = w; ePred = ep;
                return x;
            }
        }
        float xf = v * dtSec / (G * (1.0f - kappa)) + frac;
        int x = (int)RoundI(xf);
        if (x > maxCounts) x = maxCounts; if (x < -maxCounts) x = -maxCounts;
        frac = xf - (float)x;
        if (frac > 1.0f) frac = 1.0f; if (frac < -1.0f) frac = -1.0f;
        if (std::fabs(err) < dead && w == 0.0f && std::fabs(I) < kp * dead) { x = 0; frac = 0.0f; }
        // v47 hysteresis (AimHyst > 0): a stroke opposite to the last one needs |err| beyond
        // dead + hyst; inside the band no counts go out and frac is cleared. 0 = off.
        if (hyst > 0.0f && x != 0 && lastDir != 0 && (x > 0) != (lastDir > 0) &&
            std::fabs(err) <= dead + hyst) { x = 0; frac = 0.0f; }
        if (x != 0) lastDir = (x > 0) ? 1 : -1;
        if (pace) {                       // v52: cap the trailing look-tick total to 20 counts
            int budget = pr.Budget(nowUs);
            if (slew) {                   // linear requests keep the v52 20-count window
                int spent = pr.cap - budget;
                int b20 = 20 - spent;
                if (b20 < 0) b20 = 0;
                if (budget > b20) budget = b20;
            }
            if (x > budget || x < -budget) {
                x = (x > 0) ? budget : -budget;
                frac = xf - (float)x;     // keep frac consistent with the trimmed stroke
                if (frac > 1.0f) frac = 1.0f; if (frac < -1.0f) frac = -1.0f;
            }
            pr.Add(nowUs, x);
        }
        if (pendOn && x != 0) {
            pend += (float)x * G * (1.0f - kappa);
            lastDqUs = nowUs;                    // fresh stroke: start a new delivery window
        }
        wExt = w; ePred = ep;
        return x;
    }
};

// ---------------------------------------------------------------- v43 pending-aware velocity law (AimVelLaw 4)
// Live v42 trace (examples/EXE/dllpanel.log): the guest delays sent counts by a random latency
// (1-count trims 40-170 ms, strokes 16-54 ms + 4 ramp chunks; cmd->dq cross-correlation peaks at
// 25-50 ms with a long tail) and applies whatever is queued when it lands. Vel re-commands on the
// raw error while the queue has not moved, so trims pile up and land as one lump past the head
// (left/right snap) and movers trail. Here P and I act on the residual AFTER the queue:
//   dq   = quat change this tick; dqe = dq*(1-kappa)      (error closed by the delivery)
//   pend -= dqe   (pend = error-deg commanded, not yet seen; an over-delivery that crosses zero
//                  empties the queue and leaves the excess in the residual: no double-count)
//   r     = e + w*(age + lead) - pend                    (residual aim error once pend lands)
//   I    += ki*r*dt - I*dt/tauI while w != 0 for gateSec, else leak;  v = w + kp*r + I
//   xf    = v*dt/(G*(1-kappa)) + frac -> round, clamp +-maxCounts (same rate/rounding as Vel)
// A stroke that never lands (no quat change for stuckMs) leaks pend so the law re-aims.
// The ledger needs the true gain (live pooled dq/cmd 0.090 vs 0.105 prior, 0.8-1.15x across
// sessions): G starts at the prior G0 and is learned from completed episodes. A quiet gap
// (no command sent and no quat change for 200 ms > the 170 ms observed max latency) means
// every stroke has landed, so sum(dq)/sum(x) over that episode is the plant gain with no
// pend bias. Streaming windows were tried and are biased whenever pend changes (step
// responses read +40% gain). The command-quiet part matters: with a wrong gain the loop
// cycles through the stuck guard every ~250 ms and only rests between commands.
struct VelQ {
    static const int QN = 24;             // quat history for the orbit rate fit (80 ms at 120-240 Hz)
    uint64_t qt[QN] = {}; float qv[QN] = {}; int qn = 0, qi = 0;
    // tuning (InputTick writes these from the hot-reloaded ini; Step clamps them again)
    float G0 = 0.105f;                    // deg per count prior (on-axis)
    float G = 0.105f;                     // effective deg per count (learned from deliveries)
    float kp = 7.5f;                      // deg/s per deg of un-commanded residual (robust preset)
    float ki = 60.0f, tauI = 0.6f, Icap = 25.0f, tauStatic = 0.05f, gateSec = 0.083f;
    float dead = 0.12f;                   // deg, residual stop band
    float rateDead = 1.5f, maxRate = 160.0f;
    int   maxCounts = 20;                 // counts per tick (linear gain regime <= 20)
    float kappa = 0.0f;                   // orbit coupling (yaw R/dist)
    float lead = 0.039f;                  // s, arrival horizon added to the sample age
    float stuckMs = 250.0f, tauStuck = 0.25f;   // leak pend if nothing lands for stuckMs
    float quietMs = 200.0f;               // no command / no quat change this long = queue empty
    float hyst = 0.0f;                    // deg, opposite-stroke hysteresis (0 = off; v47 AimHyst)
    int   lastDir = 0;                    // last non-zero stroke direction (+1/-1)
    bool  pace = false;                   // v52 AimVelPace limiter (same as Vel::pace)
    PaceRing pr;
    // state (also logging: P = pend, ey = ePred, rLog = r)
    bool  haveQ = false;
    float qUn = 0.0f, rateQ = 0.0f;
    float pend = 0.0f;                    // error deg, commanded but not yet seen in the quat
    float I = 0.0f, frac = 0.0f, movT = 0.0f;
    float wExt = 0.0f, ePred = 0.0f, rLast = 0.0f;
    uint64_t lastDqUs = 0, lastCmdUs = 0, actUs = 0;
    float mC = 0.0f, mQ = 0.0f;           // gain episode: counts commanded, quat travel delivered
    bool  hadDq = false, gCal = false;

    void Clear() {                        // keeps the learned G (session-stable across releases)
        qn = 0; qi = 0; haveQ = false; qUn = rateQ = 0.0f;
        pend = I = frac = movT = 0.0f; wExt = ePred = rLast = 0.0f; lastDqUs = lastCmdUs = 0;
        actUs = 0; mC = mQ = 0.0f; hadDq = false; lastDir = 0; pr.Clear();
    }
    void Switch() { I = 0.0f; frac = 0.0f; movT = 0.0f; lastDir = 0; }   // keep pend: queued rotation lands regardless
    void Undo(int x) {                    // send failed: take the stroke back (and refund pacing)
        if (pace) pr.Undo(x);
        if (x) pend -= (float)x * G * (1.0f - kappa);
    }

    // EW-LS slope of the unwrapped quat (80 ms / tau 20 ms, same operator as Vel::SlopeQ)
    void SlopeQ(uint64_t nowUs) {
        rateQ = 0.0f;
        if (qn < 3) return;
        double sw = 0, st = 0, stt = 0, sy = 0, sty = 0; int m = 0;
        for (int k = 0; k < qn; ++k) {
            int idx = (qi - 1 - k + 2 * QN) % QN;
            if (qt[idx] > nowUs || nowUs - qt[idx] > 80000ull) break;
            double d = (double)((int64_t)qt[idx] - (int64_t)nowUs) * 1e-6;
            double wt = std::exp(d / 0.020);
            sw += wt; st += wt * d; stt += wt * d * d; sy += wt * qv[idx]; sty += wt * d * qv[idx]; ++m;
        }
        if (m >= 3) {
            double den = sw * stt - st * st;
            if (den > 1e-12) {
                float rr = (float)((sw * sty - st * sy) / den);
                if (rr == rr && std::fabs(rr) < 400.0f) rateQ = rr;
            }
        }
    }

    int Step(uint64_t nowUs, float q, float b, float ageSec, float rateB, float dtSec) {
        if (!(G0 >= 0.03f && G0 <= 0.25f)) G0 = 0.105f;
        if (!(G >= G0 * 0.5f && G <= G0 * 1.6f)) { G = G0; gCal = false; }
        if (!(kp >= 1.0f && kp <= 20.0f)) kp = 7.5f;
        if (!(ki >= 0.0f && ki <= 500.0f)) ki = 60.0f;
        if (!(tauI >= 0.05f && tauI <= 5.0f)) tauI = 0.6f;
        if (!(Icap >= 0.0f && Icap <= 200.0f)) Icap = 25.0f;
        if (!(tauStatic >= 0.005f && tauStatic <= 1.0f)) tauStatic = 0.05f;
        if (!(gateSec >= 0.01f && gateSec <= 0.5f)) gateSec = 0.083f;
        if (!(dead >= 0.0f && dead <= 5.0f)) dead = 0.12f;
        if (!(kappa >= 0.0f && kappa <= 0.6f)) kappa = 0.0f;
        if (!(lead >= 0.0f && lead <= 0.2f)) lead = 0.039f;
        if (!(stuckMs >= 50.0f && stuckMs <= 5000.0f)) stuckMs = 250.0f;
        if (!(tauStuck >= 0.02f && tauStuck <= 5.0f)) tauStuck = 0.25f;
        if (!(quietMs >= 50.0f && quietMs <= 5000.0f)) quietMs = 200.0f;
        if (!(hyst >= 0.0f && hyst <= 5.0f)) hyst = 0.0f;
        if (maxCounts < 1) maxCounts = 1; if (maxCounts > 400) maxCounts = 400;
        if (!(ageSec >= 0.0f)) ageSec = 0.0f; if (ageSec > 0.2f) ageSec = 0.2f;
        if (!(dtSec >= 0.001f)) dtSec = 0.001f; if (dtSec > 0.05f) dtSec = 0.05f;
        if (!haveQ) { haveQ = true; qUn = b + aimmath::AngleDiff(q, b); lastDqUs = nowUs; }   // first tick: join b's frame
        float prevQ = qUn;
        qUn += aimmath::AngleDiff(q, qUn);
        qt[qi] = nowUs; qv[qi] = qUn; qi = (qi + 1) % QN; if (qn < QN) ++qn;
        SlopeQ(nowUs);
        // deliveries: a quat change dq closes the aim error by (1-kappa)*dq; drain the queue
        float dq = qUn - prevQ;
        float dqe = dq * (1.0f - kappa);
        if (std::fabs(dq) > 5e-4f) { lastDqUs = nowUs; hadDq = true; }
        if (pend != 0.0f && dq != 0.0f) {
            float before = pend;
            pend -= dqe;
            if (before * dqe > 0.0f && before * pend < 0.0f) pend = 0.0f;   // over-delivered: queue empty, excess stays in r
        }
        // stuck guard: a stroke that never lands must not hold the crosshair off target forever
        if (pend != 0.0f && nowUs - lastDqUs > (uint64_t)(stuckMs * 1000.0f)) {
            float k = dtSec / tauStuck; if (k > 1.0f) k = 1.0f;
            pend -= pend * k;
            if (std::fabs(pend) < 1e-4f) pend = 0.0f;
        }
        float w = rateB - kappa * rateQ;
        if (!(std::fabs(w) < maxRate)) w = 0.0f;             // spike / NaN
        if (std::fabs(w) < rateDead) w = 0.0f;
        float ep = (b - qUn) + w * (ageSec + lead);
        float r = ep - pend;                                 // residual aim error once the queue lands
        if (w != 0.0f) movT = std::fmin(gateSec, movT + dtSec);
        else           movT = std::fmax(0.0f, movT - dtSec);
        if (movT >= gateSec) I += (ki * r - I / tauI) * dtSec;
        else                 I -= I * (dtSec / tauStatic);
        if (I > Icap) I = Icap; if (I < -Icap) I = -Icap;
        float v = w + kp * r + I;
        float xf = v * dtSec / (G * (1.0f - kappa)) + frac;
        int x = (int)RoundI(xf);
        if (x > maxCounts) x = maxCounts; if (x < -maxCounts) x = -maxCounts;
        frac = xf - (float)x;
        if (frac > 1.0f) frac = 1.0f; if (frac < -1.0f) frac = -1.0f;
        if (std::fabs(r) < dead && w == 0.0f && std::fabs(I) < kp * dead) { x = 0; frac = 0.0f; }
        // v47 hysteresis (AimHyst > 0): opposite-direction stroke only when |r| > dead + hyst.
        if (hyst > 0.0f && x != 0 && lastDir != 0 && (x > 0) != (lastDir > 0) &&
            std::fabs(r) <= dead + hyst) { x = 0; frac = 0.0f; }
        if (x != 0) lastDir = (x > 0) ? 1 : -1;
        if (pace) {                       // v52: cap the trailing look-tick total to 20 counts
            int budget = pr.Budget(nowUs);
            if (x > budget || x < -budget) {
                x = (x > 0) ? budget : -budget;
                frac = xf - (float)x;     // keep frac consistent with the trimmed stroke
                if (frac > 1.0f) frac = 1.0f; if (frac < -1.0f) frac = -1.0f;
            }
            pr.Add(nowUs, x);
        }
        if (x != 0) pend += (float)x * G * (1.0f - kappa);
        // gain: quiet gap = every stroke landed -> episode ratio is the true plant gain
        mC += (float)x; mQ += dq;
        if (x != 0) { lastCmdUs = nowUs; actUs = nowUs; }
        else if (std::fabs(dq) > 5e-4f) actUs = nowUs;
        if (hadDq || mC != 0.0f || mQ != 0.0f) {
            if (nowUs - actUs > (uint64_t)(quietMs * 1000.0f) && nowUs - lastCmdUs > (uint64_t)(quietMs * 1000.0f)) {
                pend = 0.0f;   // confirmed quiet: everything sent has landed, whatever the model thought
                if (hadDq && std::fabs(mC) >= 6.0f && std::fabs(mQ) >= 0.25f) {
                    float gm = mQ / mC;
                    if (gm > G0 * 0.55f && gm < G0 * 1.6f && gm > 0.02f && gm < 0.4f) {
                        if (!gCal) { G = gm; gCal = true; } else G = 0.6f * G + 0.4f * gm;
                    }
                }
                mC = mQ = 0.0f; hadDq = false;
            }
        }
        wExt = w; ePred = ep; rLast = r;
        return x;
    }
};

// ---------------------------------------------------------------- v32 enemy track
// Frame-sampled kinematics of the locked enemy for the lead prediction and live
// verification: d(head)/dt (world velocity, speed, movement state, heading),
// d(head - camPos)/dt (relative velocity), distance, the angle between the enemy's
// movement and the player->enemy LOS, and the LOS angular rate implied by those.
// EW least-squares slope over the last 60 ms (tau 15 ms), same fit as the bearing rate.
struct EnemyTrack {
    static const int N = 12;
    uint64_t t[N] = {};
    float head[N][3] = {}, cam[N][3] = {};
    int n = 0, i = 0;
    uintptr_t ent = 0;
    float vHead[3] = {}, vRel[3] = {};
    float speed = 0.0f, relSpeed = 0.0f;
    int   state = 0;                 // 0 static, 1 walk/run, 2 sprint
    float headingDeg = 0.0f;         // world yaw of the enemy velocity (atan2(vx, vz))
    float vaDeg = 0.0f;              // 0 = moving away from the player, 180 = toward
    float distM = 0.0f;
    float omegaYawDegS = 0.0f, omegaPitchDegS = 0.0f;
    uint64_t lastUs = 0;
    bool  valid = false;
    // speed bands (m/s) with hysteresis; raw speed is logged for live verification
    // shortcut: thresholds from typical FF run/sprint speeds; adjust from the logged esp=
    static constexpr float kStaticOn = 0.35f, kStaticOff = 0.60f, kSprintOn = 4.80f, kSprintOff = 4.20f;

    void Reset() {
        n = 0; i = 0; valid = false; lastUs = 0;
        for (int k = 0; k < 3; ++k) { vHead[k] = 0.0f; vRel[k] = 0.0f; }
        speed = relSpeed = 0.0f; state = 0; headingDeg = vaDeg = distM = 0.0f;
        omegaYawDegS = omegaPitchDegS = 0.0f;
    }

    float Slope(const float v[N][3], int c, uint64_t newest) const {
        double sw = 0, st = 0, stt = 0, sy = 0, sty = 0; int m = 0;
        for (int k = 0; k < n; ++k) {
            int idx = (i - 1 - k + 2 * N) % N;
            if (newest - t[idx] > 60000ull) break;   // v34: 60 ms/tau 15 ms cuts rate lag
            double dt = (double)((int64_t)t[idx] - (int64_t)newest) * 1e-6;
            double w = std::exp(dt / 0.015);
            sw += w; st += w * dt; stt += w * dt * dt; sy += w * v[idx][c]; sty += w * dt * v[idx][c]; ++m;
        }
        if (m < 3) return 0.0f;
        double den = sw * stt - st * st;
        if (!(den > 1e-6)) return 0.0f;
        float r = (float)((sw * sty - st * sy) / den);
        return (r == r) ? r : 0.0f;
    }

    void Push(uint64_t nowUs, uintptr_t entity, const float h[3], const float c3[3]) {
        if (entity != ent) { Reset(); ent = entity; }
        if (n > 0) {
            uint64_t last = t[(i + N - 1) % N];
            if (nowUs <= last) return;
            if (nowUs - last > 200000ull) { Reset(); ent = entity; }
        }
        t[i] = nowUs;
        for (int k = 0; k < 3; ++k) { head[i][k] = h[k]; cam[i][k] = c3[k]; }
        i = (i + 1) % N; if (n < N) ++n;
        lastUs = nowUs;
        for (int k = 0; k < 3; ++k) { vHead[k] = 0.0f; vRel[k] = 0.0f; }
        valid = (n >= 4);
        if (n < 3) return;
        uint64_t newest = t[(i + N - 1) % N];
        for (int k = 0; k < 3; ++k) {
            vHead[k] = Slope(head, k, newest);
            vRel[k] = vHead[k] - Slope(cam, k, newest);
        }
        speed = std::sqrt(vHead[0]*vHead[0] + vHead[1]*vHead[1] + vHead[2]*vHead[2]);
        relSpeed = std::sqrt(vRel[0]*vRel[0] + vRel[1]*vRel[1] + vRel[2]*vRel[2]);
        if (state == 0) { if (speed > kStaticOff) state = speed >= kSprintOn ? 2 : 1; }
        else if (state == 1) { if (speed < kStaticOn) state = 0; else if (speed >= kSprintOn) state = 2; }
        else { if (speed < kSprintOff) state = speed < kStaticOn ? 0 : 1; }
        int nw = (i + N - 1) % N;
        float rx = head[nw][0] - cam[nw][0], ry = head[nw][1] - cam[nw][1], rz = head[nw][2] - cam[nw][2];
        float L = std::sqrt(rx*rx + ry*ry + rz*rz);
        distM = L;
        headingDeg = speed > 0.1f ? std::atan2(vHead[0], vHead[2]) * 57.2957795f : 0.0f;
        if (speed > 0.1f && L > 0.05f) {
            float cs = (vHead[0]*rx + vHead[1]*ry + vHead[2]*rz) / (speed * L);
            cs = cs > 1.0f ? 1.0f : (cs < -1.0f ? -1.0f : cs);
            vaDeg = std::acos(cs) * 57.2957795f;
        } else vaDeg = 0.0f;
        float h2 = rx*rx + rz*rz;
        omegaYawDegS = h2 > 1e-3f ? (rz*vRel[0] - rx*vRel[2]) / h2 * 57.2957795f : 0.0f;
        float s = L > 1e-3f ? ry / L : 0.0f;
        float c2 = 1.0f - s*s;
        if (L > 1e-3f && c2 > 1e-3f) {
            float ds = (vRel[1]*L*L - ry*(rx*vRel[0] + ry*vRel[1] + rz*vRel[2])) / (L*L*L);
            omegaPitchDegS = -ds / std::sqrt(c2) * 57.2957795f;
        } else omegaPitchDegS = 0.0f;
    }

    // First-order aim point r + vRel*t (deg, wrapped).
    bool Predict(const float r[3], float tSec, float& yawDeg, float& pitchDeg) const {
        if (!valid) return false;
        float px = r[0] + vRel[0]*tSec, py = r[1] + vRel[1]*tSec, pz = r[2] + vRel[2]*tSec;
        float l = std::sqrt(px*px + py*py + pz*pz);
        if (!(l > 1e-4f)) return false;
        aimmath::ForwardToYawPitch(px/l, py/l, pz/l, yawDeg, pitchDeg);
        return true;
    }
};

// ---------------------------------------------------------------- v37 episode score
// Per-lock quality metrics (one SCORE line per episode from aim_input.h). Errors compare
// the predicted target bearing at "now" (sample bearing + rate*age) with the fresh camera
// quat: ty > 0 = camera behind a +yaw target. e0 = |err| on the first tick; settle = ms
// until 0.5*(|ty|+|tp|) <= 0.5 deg; quiet rows (|rate| < 2 deg/s both axes) -> st_mae,
// the rest -> mv_mae (mean 0.5*(|ty|+|tp|)); tr_y / tr_p = mean sign(rate)*err on rows
// where that axis' |rate| >= 2 (positive = camera behind the mover).
struct EpScore {
    bool  active = false, settled = false;
    int   id = 0, n = 0, nSt = 0, nMv = 0, nStrokes = 0, nRev = 0, nTy = 0, nTp = 0, lastSign = 0;
    uintptr_t ent = 0;
    uint64_t startUs = 0, lastUs = 0, settleUs = 0;
    float e0y = 0.0f, e0p = 0.0f;
    double sumSt = 0.0, sumMv = 0.0, sumTy = 0.0, sumTp = 0.0;

    void Begin(uintptr_t e, uint64_t nowUs) {
        int keep = id;
        *this = EpScore{};
        id = keep + 1;
        active = true; ent = e; startUs = nowUs; lastUs = nowUs;
    }
    void Tick(uint64_t nowUs, float wy0, float wp0, float qy, float qp, float rateY, float rateP,
              float ageSec, int sx, bool sent) {
        if (!active) return;
        float ty = aimmath::AngleDiff(wy0, qy) + rateY * ageSec;
        float tp = (wp0 - qp) + rateP * ageSec;
        float ay = std::fabs(ty), ap = std::fabs(tp), ae = 0.5f * (ay + ap);
        if (n == 0) { e0y = ay; e0p = ap; }
        ++n; lastUs = nowUs;
        if (std::fabs(rateY) < 2.0f && std::fabs(rateP) < 2.0f) { ++nSt; sumSt += ae; }
        else {
            ++nMv; sumMv += ae;
            if (std::fabs(rateY) >= 2.0f) { sumTy += (rateY > 0.0f ? ty : -ty); ++nTy; }
            if (std::fabs(rateP) >= 2.0f) { sumTp += (rateP > 0.0f ? tp : -tp); ++nTp; }
        }
        if (!settled && ae <= 0.5f) { settled = true; settleUs = nowUs - startUs; }
        if (sent && sx != 0) {
            ++nStrokes;
            int sg = sx > 0 ? 1 : -1;
            if (lastSign && sg != lastSign) ++nRev;
            lastSign = sg;
        }
    }
    int SettleMs() const { return settled ? (int)((settleUs + 500ull) / 1000ull) : -1; }
    unsigned long DurMs() const { return lastUs >= startUs ? (unsigned long)((lastUs - startUs + 500ull) / 1000ull) : 0ul; }
};

// ---------------------------------------------------------------- calibration
struct CalibCfg {
    float priorGainYaw = 10.0f;     // counts/deg guess used only to size the pulses
    float ratioY = 0.7407407f;      // BlueStacks Pan SensitivityRatioY
    int   maxWait = 60;             // ticks (~1 s at 60 fps) per wait phase
};

struct CalibResult {
    bool  done = false, failed = false;
    float gainYaw = 0.0f, gainPitch = 0.0f;
    int   dirX = 1, dirY = 1;
    int   latTicks = 1;
    float residYaw = 0.0f, residPitch = 0.0f;
};

struct Calib {
    enum Phase { Init = 0, XGo, XSettle, XBack, YGo, YSettle, YBack, Done, Fail };
    Phase ph = Init;
    int   tick = 0, still = 0;
    int   pulseX = 0, pulseY = 0;
    float baseYaw = 0.0f, basePitch = 0.0f, prevYaw = 0.0f, prevPitch = 0.0f;
    int   latX = -1, latY = -1, triesX = 0, triesY = 0;
    bool  yNeg = false;
    CalibResult res;
};

struct CalibOut { int dx = 0, dy = 0; };

inline CalibOut CalibStep(Calib& c, const CalibCfg& cfg, float yaw, float pitch) {
    CalibOut o;
    ++c.tick;
    switch (c.ph) {
    case Calib::Init: {
        float g = cfg.priorGainYaw >= 1.0f ? cfg.priorGainYaw : 10.0f;
        // v20: keep the pulse inside the linear response range. Live v18 calibration
        // sent 452 counts on Y (10*g/ratioY): the game clamps a stroke near ~240 counts,
        // so it measured 42 counts/deg instead of the live ~23.3 and over-drove pitch
        // 1.8x (vertical hopping). <=48 counts on X and <=64 on Y stay linear.
        int p = (int)std::lround(6.0f * g);
        if (p < 24) p = 24; if (p > 48) p = 48;   // live yaw response drops above ~55 counts
        c.pulseX = p; c.baseYaw = yaw; c.basePitch = pitch; c.prevYaw = yaw; c.prevPitch = pitch;
        o.dx = p; c.ph = Calib::XGo; c.tick = 0; c.still = 0;
        return o;
    }
    case Calib::XGo: {
        float d = aimmath::AngleDiff(yaw, c.baseYaw);
        if (std::fabs(d) >= 0.03f) {
            c.latX = c.tick; c.ph = Calib::XSettle; c.tick = 0; c.still = 0; c.prevYaw = yaw;
        } else if (c.tick > cfg.maxWait) {
            if (++c.triesX < 2) {
                c.pulseX *= 2; if (c.pulseX > 64) c.pulseX = 64;
                c.baseYaw = yaw; c.prevYaw = yaw; c.tick = 0; c.still = 0;
                o.dx = c.pulseX;
            } else { c.ph = Calib::Fail; c.res.failed = true; }
        }
        return o;
    }
    case Calib::XSettle: {
        float d = aimmath::AngleDiff(yaw, c.baseYaw);
        float mv = std::fabs(aimmath::AngleDiff(yaw, c.prevYaw)); c.prevYaw = yaw;
        if (mv < 0.02f) ++c.still; else c.still = 0;
        if ((c.still >= 3 && c.tick >= 4) || c.tick > cfg.maxWait) {
            if (std::fabs(d) < 0.03f) { c.ph = Calib::Fail; c.res.failed = true; return o; }
            c.res.gainYaw = (float)c.pulseX / std::fabs(d);
            c.res.dirX = (d * (float)c.pulseX >= 0.0f) ? 1 : -1;
            o.dx = -c.pulseX;                       // undo
            c.ph = Calib::XBack; c.tick = 0; c.still = 0;
        }
        return o;
    }
    case Calib::XBack: {
        float d = aimmath::AngleDiff(yaw, c.baseYaw);
        if (std::fabs(d) < 0.05f || c.tick > cfg.maxWait) {
            c.res.residYaw = d;
            float g = c.res.gainYaw > 0.5f ? c.res.gainYaw : cfg.priorGainYaw;
            // v20: pitch sensitivity is ~0.8x yaw (live 0.043 vs 0.055 deg/count), not the
            // 1/ratioY 2.5x hint; 4*g counts gives ~3 deg and never reaches the clamp.
            int p = (int)std::lround(4.0f * g);
            if (p < 24) p = 24; if (p > 64) p = 64;   // linear through 64 counts
            c.pulseY = c.yNeg ? -p : p;
            c.basePitch = pitch; c.prevPitch = pitch; c.tick = 0; c.still = 0;
            o.dy = c.pulseY;
            c.ph = Calib::YGo;
        }
        return o;
    }
    case Calib::YGo: {
        float d = aimmath::AngleDiff(pitch, c.basePitch);
        if (std::fabs(d) >= 0.03f) {
            c.latY = c.tick; c.ph = Calib::YSettle; c.tick = 0; c.still = 0; c.prevPitch = pitch;
        } else if (c.tick > cfg.maxWait) {
            if (++c.triesY < 3) {                   // flip direction to escape a pitch limit
                c.yNeg = !c.yNeg;
                int mag = c.pulseY < 0 ? -c.pulseY : c.pulseY;
                c.pulseY = c.yNeg ? -mag : mag;
                c.basePitch = pitch; c.prevPitch = pitch; c.tick = 0; c.still = 0;
                o.dy = c.pulseY;
            } else { c.ph = Calib::Fail; c.res.failed = true; }
        }
        return o;
    }
    case Calib::YSettle: {
        float d = aimmath::AngleDiff(pitch, c.basePitch);
        float mv = std::fabs(pitch - c.prevPitch); c.prevPitch = pitch;
        if (mv < 0.02f) ++c.still; else c.still = 0;
        if ((c.still >= 3 && c.tick >= 4) || c.tick > cfg.maxWait) {
            if (std::fabs(d) < 0.03f) { c.ph = Calib::Fail; c.res.failed = true; return o; }
            int mag = c.pulseY < 0 ? -c.pulseY : c.pulseY;
            c.res.gainPitch = (float)mag / std::fabs(d);
            c.res.dirY = (d * (float)c.pulseY >= 0.0f) ? 1 : -1;
            o.dy = -c.pulseY;                       // undo
            c.ph = Calib::YBack; c.tick = 0; c.still = 0;
        }
        return o;
    }
    case Calib::YBack: {
        float dp = aimmath::AngleDiff(pitch, c.basePitch);
        if (std::fabs(dp) < 0.05f || c.tick > cfg.maxWait) {
            c.res.residPitch = dp;
            int lx = c.latX > 0 ? c.latX : 1, ly = c.latY > 0 ? c.latY : 1;
            int lt = (lx + ly + 1) / 2;
            if (lt < 1) lt = 1; if (lt > 5) lt = 5;
            c.res.latTicks = lt;
            c.res.done = true; c.ph = Calib::Done;
        }
        return o;
    }
    default: return o;
    }
}

} // namespace aimctrl
