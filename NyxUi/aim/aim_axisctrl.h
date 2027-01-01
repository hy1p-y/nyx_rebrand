#pragma once
// aim/aim_axisctrl.h - v70: A5 law-5 controller (110 Hz noisy-bearing, turret_invariant IMM2).
// v70: delay-aligned camera-boom lag compensation (drLag on thetaCont delayed by tauBoomMs,
//      soft Reff inflation from recent camera motion, boom-corrected e_now; no IMM freeze)
//      and log-space Huber scale ID (logSHat, s_hat clamped [0.45, 1.55]).
// Port of turret_final_spec.md section 4 pseudocode as aimctrl::AxisCtl.
//
// Model: the guest consumes one integer lump U (|U| <= 180) sent >= 18.8 ms before its
// 32.3..33.7 ms look boundary, applied as a 58% + 4x10.5% ramp starting at the boundary,
// rotation dtheta = sign(U) * s_hat * lut_f(|U|, lutScale) (s_hat = online curve scale,
// clamped [0.45, 1.55]; lutScale yaw 1.0, pitch 0.6). The guest has a 2-state IDLE/ACTIVE
// deadzone: asleep, |U| < 20 does nothing and |U| >= 20 wakes it; awake (280 ms after any
// motion) |U| = 1 works.
//
// Controller (A5, turret_final_spec.md sections 1-4):
//   * pointing error e_now = wrap180(b - theta) + kappa*(theta - theta_lag) (boom-lag
//     corrected via tauBoomMs), e_lead = e_now + w_hat * lead_time_s (+ rLeadOffsetDeg);
//   * 2-mode IMM velocity on boom-aligned dr_lag = db - kappa*dthLag with soft R_eff
//     inflation from recent camera motion (base R=0.06^2 deg^2, Q={15, 5e5} deg^2/s^3,
//     PI={{0.99,0.01},{0.25,0.75}}, |dr| > 4.5 deg reset, +-350 deg/s);
//   * boundary detector (motion > 0.015 deg) + set-membership interval-intersection PLL
//     (b_lo/b_hi, first lock t_b_ref = obs_lo + 0.40*dt_tick, resnap when intervals miss);
//   * online log-space Huber scale ID with chunk-4 compensation, 0.895 follow factor and
//     0.595 early-snap fraction; chunk-4-compensated latest-active partial-ramp predictor;
//   * static deadband, conditional integrator (e_db 0.09 yaw / 0.06 pitch), gain-scheduled
//     2-DOF law + LUT inverse, IDLE wake-kick (+-20), pending expiry at t_b + 14 ms;
//   * emission window tau in [20.8, 31.4) ms, D_TX 18.8 ms, LEAD_L -7.89 ms, +-180 counts.
//
// Fixed-size state, no heap. Pure (no Windows.h).

#include <cmath>
#include <cstdint>

namespace aimctrl {

struct AxisCtl {
    // ---- spec constants ----------------------------------------------------------------
    static constexpr double PI_D = 3.14159265358979323846;
    static constexpr double T_NOM_MS = 33.0, T_MIN_MS = 32.3, T_MAX_MS = 33.7;
    static constexpr double D_TX_MS = 18.8;                       // delivery latency
    static constexpr double EMIT_TAU_LO_MS = 20.8, EMIT_TAU_HI_MS = 31.4;
    static constexpr double LEAD_L_MS = -7.89;                    // zero-mean plateau lead
    static constexpr int    U_SAT = 180, U_WAKE = 20;
    static constexpr double WAKE_TIMEOUT_MS = 280.0;
    static constexpr double WAKE_ERR_THRESH = 0.45;
    static constexpr double WAKE_RAW_FRAC = 0.55;
    static constexpr double GAMMA_COLD_BIG = 0.70, GAMMA_ACQ = 0.90, GAMMA_TRK = 0.78;
    static constexpr double BETA_TAIL_BLEND = 0.40;
    static constexpr double KI_STATIC = 0.12;
    static constexpr double E_DB_AXIS_LO = 0.80;                  // asc < 0.8 -> pitch deadband 0.06
    static constexpr double E_DB_YAW = 0.09, E_DB_PITCH = 0.06;
    static constexpr double E_INT_ACTIVE_DEG = 1.20, E_INT_CLAMP_DEG = 0.80;
    static constexpr double W_ACTIVE_DEG_S = 12.0;
    static constexpr double W_STATIC_DEAD_DEG_S = 3.0;
    static constexpr double STEP1_ERR_FRAC = 0.55;
    // 2-mode IMM on turret-invariant dr
    static constexpr double IMM_R_STD = 0.060;
    static constexpr double IMM_Q0 = 15.0, IMM_Q1 = 5.0e5;
    static constexpr double IMM_P01 = 0.010, IMM_P10 = 0.250;
    static constexpr double IMM_STEP_GATE_DEG = 4.5;
    static constexpr double IMM_REV_MU = 0.65, IMM_REV_DW = 12.0;
    static constexpr double W_CLAMP_DEG_S = 350.0;
    static constexpr double W_LEAD_CLAMP_DEG = 2.0;              // wHat lead/period clamp
    // boom-lag aligned IMM (v70)
    static constexpr double TAU_BOOM_MIN_MS = 0.0, TAU_BOOM_MAX_MS = 40.0, TAU_BOOM_DEF_MS = 16.0;
    static constexpr int    THETA_HIST_N = 16;
    static constexpr double BOOM_SPAN_LO_MS = 30.0, BOOM_SPAN_HI_MS = 6.0;
    static constexpr double BOOM_SIG_FRAC = 0.45;
    // scale ID (log-space Huber)
    static constexpr double S_HAT_MIN = 0.45, S_HAT_MAX = 1.55;
    static constexpr double S_MEAS_LO = 0.20, S_MEAS_HI = 2.50;
    static constexpr double S_HUBER_CLAMP = 0.35;
    static constexpr double S_CHUNK_FRAC = 0.105;
    static constexpr double S_FOLLOW_FRAC = 0.895;
    static constexpr double S_EARLY_FRAC = 0.595;
    static constexpr double S_EARLY_BLEND = 0.50;
    static constexpr double S_ALPHA_MIN = 0.08;
    static constexpr double IDLE_PHASE_EXPIRE_MS = 2000.0;
    // boundary detector / interval PLL
    static constexpr double MOTION_THRESH_DEG = 0.015;
    static constexpr double BOUNDARY_DT_LONG_MS = 42.5;
    static constexpr double BOUNDARY_DT_SHARP_MS = 22.0;
    static constexpr double BOUNDARY_DT_SHARP_UNLOCKED_MS = 25.0;
    static constexpr double BOUNDARY_FALLBACK_ENTER_MS = 3.5;    // cancel_fallback entrance
    static constexpr double BOUNDARY_FALLBACK_MS = 3.0;          // is_boundary fallback
    static constexpr double PENDING_DUE_SLACK_MS = 2.0;          // t_emit + 18.8 <= t + 2
    static constexpr double PENDING_PROMOTE_MS = 4.0;            // <= tb_use + 4.0
    static constexpr double SHARP_RATIO_JUMP = 2.2;
    static constexpr double QUIET_FINALIZE_MS = 42.5;
    static constexpr double PENDING_EXPIRE_MS = 14.0;            // t_ms > q.t_b + 14.0
    static constexpr double COLD_EMIT_GAP_MS = 45.0;
    static constexpr double PLL_INIT_FRAC = 0.40;
    static constexpr double PLL_FREQ_GAIN = 0.08;
    static constexpr double PLL_DRIFT_MAX_MS = 4.0, PLL_DRIFT_PER_K_MS = 0.75;
    static constexpr double PLL_INTERSECT_SLACK_MS = 0.5;
    static constexpr double PLL_FREEZE_MS = 6.0;
    static constexpr int    PLL_K_MAX = 12;
    static constexpr int    MAXQ = 8;
    static constexpr int    LUT_N = 12;
    static constexpr double LUT_U[LUT_N] = { 0.0, 1.0, 2.0, 5.0, 10.0, 20.0, 35.0, 50.0, 70.0, 100.0, 130.0, 180.0 };
    static constexpr double LUT_F[LUT_N] = { 0.0, 0.17, 0.34, 0.85, 1.60, 3.20, 4.70, 5.00, 5.92, 8.46, 9.20, 13.83 };
    static constexpr double LUT_TAIL_SLOPE = 0.077;

    // ---- runtime inputs (caller sets before Step) ------------------------------------
    double kappa = 0.135;         // live: caller sets every tick (yaw 2.6/dist clamped 0.5, pitch 0)
    double lutScale = 1.0;        // nominal axis curve scale (yaw 1.0, pitch 0.6)
    double leadTimeS = 0.0;       // ballistic lead horizon (s); AimLeadMs/1000, default 0
    double tauBoomMs = 16.0;      // camera-boom lag alignment (ms, clamp 0..40); AimBoomLagMs

    // ---- online scale state ----------------------------------------------------------
    double sHat = 1.0;
    double logSHat = 0.0;         // log-space scale estimate (s_hat = exp(logSHat))
    bool   scaleLocked = false;
    int    scaleN = 0;
    int    prevUC4 = 0;

    // ---- diagnostics read by the caller's TRACE / AXB / SCORE log lines --------------
    double   lastTauMs = 0.0;     // gate tau (ms to t_next_b) on the last Step
    double   lastPPred = 0.0;     // predicted error after in-flight (deg)
    double   lastErrPred = 0.0;   // err_pred (deg)
    double   lastInFlight = 0.0;  // predicted in-flight rotation omk*rem_deg (deg)
    double   lastThLag = 0.0;     // thetaCont interpolated at tMs - tauBoomMs (deg)
    double   lastThSpan = 0.0;    // camera theta span over [tMs-30, tMs-6] (deg)
    double   lastReff = 0.0;      // effective bearing variance R_eff (deg^2)
    double   ePred = 0.0;         // current pointing error e_now (deg), TRACE ey/ep
    uint32_t burstSeq = 0;        // increments per finalized burst
    double   bTb = 0.0, bSLo = 0.0, bSHi = 0.0, bDth = 0.0, bG = 0.0, bDt = 0.0, bDt2 = 0.0;
    int      bU = 0;
    unsigned resnaps = 0;         // interval PLL resnaps
    unsigned snaps = 0;           // IMM reversal detections (t_last_rev)

    // ---- 2-mode IMM state (on turret-invariant unwrapped r_cont) ---------------------
    double rCont = 0.0, wHat = 0.0, wVar = 0.0;
    double mu[2] = { 0.95, 0.05 };
    double mu1 = 0.05;            // telemetry mirror of mu[1] (mode-1 probability)
    double xk[2][2] = { { 0.0, 0.0 }, { 0.0, 0.0 } };
    double Pk[2][3] = { { 0.005, 0.0, 50.0 }, { 0.005, 0.0, 1000.0 } };
    bool   justStepped = false;
    double tLastRev = -1e9;

    // ---- set-membership interval PLL & boundary state --------------------------------
    bool   phaseLocked = false;
    double tBRef = 0.0, tPeriod = T_NOM_MS, bLo = 0.0, bHi = 0.0;
    double lastOnsetT = -1e9, tActiveB = -1e9;
    double thetaPreOnset = 0.0, thetaAtLastOn = 0.0;
    double prevDtheta = 0.0;

    // ---- unwrapped sensor state ------------------------------------------------------
    bool   initialized = false;
    double thetaPrevMeas = 0.0, thetaCont = 0.0;
    double bPrevMeas = 0.0;
    double tPrevCallMs = 0.0; bool havePrevCall = false;
    struct ThetaSample { double t; double theta; };
    ThetaSample thetaHist[THETA_HIST_N] = {};
    int    thetaHistHead = 0, thetaHistCount = 0;
    double thetaLagPrev = 0.0;

    // ---- wake & emission state -------------------------------------------------------
    double tLastMotion = -1e9, tLastEmit = -1e9, tLastEmittedB = -1e9;

    // ---- pulse queue (fixed, no heap) & static integrator ----------------------------
    struct PulseEntry { double tEmit; double tB; int u; bool wasAwake; bool isActive; };
    PulseEntry queue[MAXQ] = {};
    int    qn = 0;
    double eInt = 0.0;

    // ---- telemetry -------------------------------------------------------------------
    double lastErrNow = 0.0, lastELead = 0.0, lastDtDelivery = 0.0, lastSMeas = 1.0;
    int    lastUSent = 0;

    // ---- per-burst AXB snapshot (taken at boundary, emitted at finalize) -------------
    double logTb = 0.0, logTbLo = 0.0, logTbHi = 0.0, logTEmit = 0.0, logDtDeliv = 0.0;
    int    logUProm = 0;
    bool   logMatched = false;

    // ---- clock -----------------------------------------------------------------------
    uint64_t t0Us = 0; bool t0Set = false;

    void Clear() {
        sHat = 1.0; logSHat = 0.0; scaleLocked = false; scaleN = 0; prevUC4 = 0;
        rCont = 0.0; wHat = 0.0; wVar = 0.0;
        mu[0] = 0.95; mu[1] = 0.05; mu1 = 0.05;
        xk[0][0] = xk[0][1] = 0.0; xk[1][0] = xk[1][1] = 0.0;
        Pk[0][0] = 0.005; Pk[0][1] = 0.0; Pk[0][2] = 50.0;
        Pk[1][0] = 0.005; Pk[1][1] = 0.0; Pk[1][2] = 1000.0;
        justStepped = false; tLastRev = -1e9;
        phaseLocked = false; tBRef = 0.0; tPeriod = T_NOM_MS; bLo = 0.0; bHi = 0.0;
        lastOnsetT = -1e9; tActiveB = -1e9;
        thetaPreOnset = 0.0; thetaAtLastOn = 0.0; prevDtheta = 0.0;
        initialized = false;
        thetaPrevMeas = 0.0; thetaCont = 0.0; bPrevMeas = 0.0;
        thetaHistHead = 0; thetaHistCount = 0; thetaLagPrev = 0.0;
        tPrevCallMs = 0.0; havePrevCall = false;
        tLastMotion = -1e9; tLastEmit = -1e9; tLastEmittedB = -1e9;
        qn = 0; eInt = 0.0;
        lastErrNow = 0.0; lastELead = 0.0; lastErrPred = 0.0; lastUSent = 0;
        lastDtDelivery = 0.0; lastSMeas = 1.0;
        lastTauMs = 0.0; lastPPred = 0.0; lastInFlight = 0.0; ePred = 0.0;
        lastThLag = 0.0; lastThSpan = 0.0; lastReff = 0.0;
        bTb = bSLo = bSHi = bDth = bG = bDt = bDt2 = 0.0; bU = 0;
        logTb = logTbLo = logTbHi = logTEmit = logDtDeliv = 0.0; logUProm = 0; logMatched = false;
        resnaps = 0; snaps = 0;
        t0Set = false; t0Us = 0;
    }

    // send failed: the lump never left -> drop it from the queue again
    void Undo(int u) {
        if (qn > 0 && !queue[qn - 1].isActive && queue[qn - 1].u == u) --qn;
    }

    // ---- helpers ---------------------------------------------------------------------
    static double wrap180(double a) { return std::remainder(a, 360.0); }
    static double sgn(double x) { return x >= 0.0 ? 1.0 : -1.0; }
    static double clampd(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }

    // nominal (axis_scale = 1.0) monotone plant LUT: deg raw for |U| counts
    static double lutDeg(double absU) {
        if (absU <= 0.0) return 0.0;
        if (absU >= LUT_U[LUT_N - 1]) return LUT_F[LUT_N - 1] + LUT_TAIL_SLOPE * (absU - LUT_U[LUT_N - 1]);
        for (int i = 1; i < LUT_N; ++i) {
            if (absU <= LUT_U[i]) {
                const double t = (absU - LUT_U[i - 1]) / (LUT_U[i] - LUT_U[i - 1]);
                return LUT_F[i - 1] + t * (LUT_F[i] - LUT_F[i - 1]);
            }
        }
        return LUT_F[LUT_N - 1];
    }

    // spec lut_f(abs_u, lutScale): deg raw for this axis curve
    double lutF(double absU) const { return lutScale * lutDeg(absU); }

    // spec lut_inv(raw_deg, lutScale): counts in [-180, 180] (saturates at U_SAT)
    int lutInvCounts(double rawDeg) const {
        const double sc = lutScale > 1e-6 ? lutScale : 1e-6;
        const double a = std::fabs(rawDeg) / sc;
        if (a < 1e-6) return 0;
        double u = 180.0;
        if (a < LUT_F[LUT_N - 1]) {
            u = 0.0;
            for (int i = 1; i < LUT_N; ++i) {
                if (a <= LUT_F[i]) {
                    const double t = (a - LUT_F[i - 1]) / (LUT_F[i] - LUT_F[i - 1]);
                    u = LUT_U[i - 1] + t * (LUT_U[i] - LUT_U[i - 1]);
                    break;
                }
            }
        }
        int ui = (int)std::llround(u);
        if (ui < 0) ui = 0;
        if (ui > U_SAT) ui = U_SAT;
        return rawDeg >= 0.0 ? ui : -ui;
    }

    // fraction of the lump's rotation still ahead dt_ms after the boundary
    // (chunks 58% at +0, 10.5% each at +8.2/+16.4/+24.6/+32.8 ms)
    static double remFrac(double dtMs) {
        if (dtMs < 0.0) return 1.0;
        if (dtMs < 8.2) return 0.42;
        if (dtMs < 16.4) return 0.315;
        if (dtMs < 24.6) return 0.21;
        if (dtMs < 32.8) return 0.105;
        return 0.0;
    }

    // ---- 2-mode IMM on turret-invariant incremental bearing dr ------------------------
    void updateImm(double tMs, double dtS, double dr, double rMeasVar) {
        const double R_KF = rMeasVar;
        const double Q_M[2] = { IMM_Q0, IMM_Q1 };
        const double PI[2][2] = { { 1.0 - IMM_P01, IMM_P01 }, { IMM_P10, 1.0 - IMM_P10 } };

        rCont += dr;
        justStepped = false;
        if (std::fabs(dr) > IMM_STEP_GATE_DEG) {
            for (int j = 0; j < 2; ++j) {
                xk[j][0] = rCont; xk[j][1] = 0.0;
                Pk[j][0] = 0.005; Pk[j][1] = 0.0; Pk[j][2] = (j == 0 ? 400.0 : 4000.0);
            }
            mu[0] = 0.5; mu[1] = 0.5; mu1 = 0.5; wHat = 0.0; wVar = 1000.0;
            justStepped = true;
            return;
        }

        // 1. mixing
        const double cbar[2] = {
            std::fmax(1e-12, mu[0] * PI[0][0] + mu[1] * PI[1][0]),
            std::fmax(1e-12, mu[0] * PI[0][1] + mu[1] * PI[1][1])
        };
        double x0[2][2], P0[2][3];
        for (int j = 0; j < 2; ++j) {
            const double w0 = PI[0][j] * mu[0] / cbar[j];
            const double w1 = PI[1][j] * mu[1] / cbar[j];
            x0[j][0] = w0 * xk[0][0] + w1 * xk[1][0];
            x0[j][1] = w0 * xk[0][1] + w1 * xk[1][1];
            const double d0p = xk[0][0] - x0[j][0], d0v = xk[0][1] - x0[j][1];
            const double d1p = xk[1][0] - x0[j][0], d1v = xk[1][1] - x0[j][1];
            P0[j][0] = w0 * (Pk[0][0] + d0p * d0p) + w1 * (Pk[1][0] + d1p * d1p);
            P0[j][1] = w0 * (Pk[0][1] + d0p * d0v) + w1 * (Pk[1][1] + d1p * d1v);
            P0[j][2] = w0 * (Pk[0][2] + d0v * d0v) + w1 * (Pk[1][2] + d1v * d1v);
        }

        // 2. mode-matched Kalman updates
        const double dt2 = dtS * dtS, dt3 = dt2 * dtS;
        double lik[2];
        for (int j = 0; j < 2; ++j) {
            const double xp0 = x0[j][0] + dtS * x0[j][1];
            const double xp1 = x0[j][1];
            const double q = Q_M[j];
            const double pp00 = P0[j][0] + 2.0 * dtS * P0[j][1] + dt2 * P0[j][2] + q * dt3 / 3.0;
            const double pp01 = P0[j][1] + dtS * P0[j][2] + q * dt2 / 2.0;
            const double pp11 = P0[j][2] + q * dtS;

            const double innov = rCont - xp0;
            const double S = pp00 + R_KF;
            const double K0 = pp00 / S, K1 = pp01 / S;
            xk[j][0] = xp0 + K0 * innov;
            xk[j][1] = xp1 + K1 * innov;
            Pk[j][0] = pp00 - K0 * pp00;
            Pk[j][1] = pp01 - K0 * pp01;
            Pk[j][2] = pp11 - K1 * pp01;
            lik[j] = std::exp(-0.5 * innov * innov / S) / std::sqrt(2.0 * PI_D * S);
        }

        // 3. mode probabilities and estimate combination
        const double m0 = cbar[0] * lik[0], m1 = cbar[1] * lik[1], ms = m0 + m1;
        mu[0] = (ms > 1e-30) ? (m0 / ms) : 0.5;
        mu[1] = (ms > 1e-30) ? (m1 / ms) : 0.5;
        mu1 = mu[1];
        const double wNew = clampd(mu[0] * xk[0][1] + mu[1] * xk[1][1], -W_CLAMP_DEG_S, W_CLAMP_DEG_S);
        if (mu[1] > IMM_REV_MU && std::fabs(wNew - wHat) > IMM_REV_DW) {
            tLastRev = tMs;
            ++snaps;
        }
        wHat = wNew;
        const double dv0 = xk[0][1] - wHat, dv1 = xk[1][1] - wHat;
        wVar = mu[0] * (Pk[0][2] + dv0 * dv0) + mu[1] * (Pk[1][2] + dv1 * dv1);
    }

    // completed ACTIVE burst: chunk-4-compensated Bayesian scale ID + AXB record
    void finalizeActiveScaleId(double totDtheta, bool nextUFollowed) {
        int nAct = 0;
        PulseEntry act{};
        int keep = 0;
        for (int i = 0; i < qn; ++i) {
            if (queue[i].isActive) { ++nAct; act = queue[i]; }
            else queue[keep++] = queue[i];
        }
        qn = keep;

        double sMeasOut = 0.0;
        if (nAct == 1 && std::abs(act.u) >= 5 && (act.wasAwake || std::abs(act.u) >= U_WAKE)) {
            const double fNom = sgn((double)act.u) * lutF(std::abs((double)act.u));
            const double prevC4 = (prevUC4 != 0)
                ? (S_CHUNK_FRAC * sHat * sgn((double)prevUC4) * lutF(std::abs((double)prevUC4)))
                : 0.0;
            const double dthC = totDtheta - prevC4;
            const double fEff = (nextUFollowed ? S_FOLLOW_FRAC : 1.0) * fNom;
            if (std::fabs(fEff) > 0.3 && dthC * fEff > 0.0 && std::fabs(dthC) > 0.04) {
                const double sMeas = dthC / fEff;
                lastSMeas = sMeas;
                sMeasOut = sMeas;
                if (S_MEAS_LO <= sMeas && sMeas <= S_MEAS_HI) {
                    const double resid = std::log(sMeas) - logSHat;
                    const double hr = clampd(resid, -S_HUBER_CLAMP, S_HUBER_CLAMP);
                    ++scaleN;
                    const double alpha = std::fmax(S_ALPHA_MIN, 1.0 / (scaleN + 2.5));
                    const double logLo = std::log(S_HAT_MIN), logHi = std::log(S_HAT_MAX);
                    logSHat = clampd(logSHat + alpha * hr, logLo, logHi);
                    sHat = std::exp(logSHat);
                    scaleLocked = true;
                }
            }
            prevUC4 = nextUFollowed ? act.u : 0;
        } else {
            prevUC4 = 0;
        }
        bTb = logTb; bSLo = logTbLo; bSHi = logTbHi;
        bU = logUProm; bDth = totDtheta; bG = sMeasOut;
        bDt = logMatched ? (logTb - logTEmit) : 0.0;
        bDt2 = logMatched ? logDtDeliv : 0.0;
        ++burstSeq;
    }

    // One 110 Hz control tick.
    // q = live camera quat angle (deg, may wrap), b = raw world bearing (deg, may wrap).
    int Step(uint64_t nowUs, double q, double b, double rLeadOffsetDeg = 0.0) {
        if (!t0Set) { t0Set = true; t0Us = nowUs; }
        const double tMs = (double)((int64_t)nowUs - (int64_t)t0Us) * 1e-3;
        lastTauMs = 0.0; lastPPred = 0.0; lastErrPred = 0.0; lastInFlight = 0.0;

        double dtTick = 9.16;
        if (havePrevCall) {
            const double d = tMs - tPrevCallMs;
            if (d > 0.1 && d < 100.0) dtTick = d > 4.0 ? d : 4.0;
        }
        tPrevCallMs = tMs; havePrevCall = true;

        const double omk = 1.0 - kappa;

        // --- 0. incremental unwrap + boom-lag aligned IMM on turret-invariant dr -------
        const bool firstTick = !initialized;
        double dtheta = 0.0;
        if (firstTick) {
            initialized = true;
            thetaPrevMeas = wrap180(q);
            thetaCont = thetaPrevMeas;
            bPrevMeas = wrap180(b);
            thetaLagPrev = thetaCont;
        } else {
            dtheta = wrap180(q - thetaPrevMeas);
            thetaPrevMeas = q;
            thetaCont += dtheta;
        }

        // ring buffer of the last 16 (tMs, thetaCont) samples, pushed every tick
        thetaHist[thetaHistHead] = { tMs, thetaCont };
        thetaHistHead = (thetaHistHead + 1) % THETA_HIST_N;
        if (thetaHistCount < THETA_HIST_N) ++thetaHistCount;

        // thLag = linear interpolation of thetaCont at (tMs - tauBoomMs); oldest if short
        double tauBoom = tauBoomMs;
        if (!(tauBoom >= TAU_BOOM_MIN_MS && tauBoom <= TAU_BOOM_MAX_MS)) {
            tauBoom = (tauBoom < TAU_BOOM_MIN_MS) ? TAU_BOOM_MIN_MS
                    : (tauBoom > TAU_BOOM_MAX_MS) ? TAU_BOOM_MAX_MS : TAU_BOOM_DEF_MS;
        }
        const double tLagTarget = tMs - tauBoom;
        const int oldest = (thetaHistHead - thetaHistCount + THETA_HIST_N) % THETA_HIST_N;
        const int newest = (thetaHistHead - 1 + THETA_HIST_N) % THETA_HIST_N;
        double thLag = thetaHist[oldest].theta;
        if (thetaHistCount > 1 && tLagTarget > thetaHist[oldest].t) {
            if (tLagTarget >= thetaHist[newest].t) {
                thLag = thetaHist[newest].theta;
            } else {
                for (int k = 0; k + 1 < thetaHistCount; ++k) {
                    const ThetaSample& s0 = thetaHist[(oldest + k) % THETA_HIST_N];
                    const ThetaSample& s1 = thetaHist[(oldest + k + 1) % THETA_HIST_N];
                    if (tLagTarget <= s1.t) {
                        const double span = s1.t - s0.t;
                        const double fr = span > 1e-12 ? (tLagTarget - s0.t) / span : 0.0;
                        thLag = s0.theta + fr * (s1.theta - s0.theta);
                        break;
                    }
                }
            }
        }
        const double dthLag = thLag - thetaLagPrev;
        thetaLagPrev = thLag;

        // soft boom uncertainty: camera theta span over buffered samples in [tMs-30, tMs-6]
        double thMin = 0.0, thMax = 0.0;
        bool haveSpan = false;
        for (int k = 0; k < thetaHistCount; ++k) {
            const ThetaSample& s = thetaHist[(oldest + k) % THETA_HIST_N];
            if (s.t >= tMs - BOOM_SPAN_LO_MS && s.t <= tMs - BOOM_SPAN_HI_MS) {
                if (!haveSpan) { thMin = thMax = s.theta; haveSpan = true; }
                else {
                    if (s.theta < thMin) thMin = s.theta;
                    if (s.theta > thMax) thMax = s.theta;
                }
            }
        }
        const double thSpan = haveSpan ? (thMax - thMin) : 0.0;
        const double sigBm = BOOM_SIG_FRAC * kappa * thSpan;
        const double reff = IMM_R_STD * IMM_R_STD + sigBm * sigBm;
        lastThLag = thLag; lastThSpan = thSpan; lastReff = reff;

        if (!firstTick) {
            const double db = wrap180(b - bPrevMeas);
            bPrevMeas = b;
            const double drLag = db - kappa * dthLag;   // boom-lag aligned decoupling
            updateImm(tMs, dtTick / 1000.0, drLag, reff);
        }

        // exact boom-corrected pointing error
        const double eNow = wrap180(b - q) + kappa * (thetaCont - thLag);
        const double eLead = eNow + wHat * leadTimeS + rLeadOffsetDeg;
        lastErrNow = eNow; lastELead = eLead;
        ePred = eNow;

        // --- 1. scale-invariant boundary detector + set-membership interval PLL --------
        bool pendingDue = false;
        for (int i = 0; i < qn; ++i) {
            const PulseEntry& p = queue[i];
            if (!p.isActive && p.tEmit + D_TX_MS <= tMs + PENDING_DUE_SLACK_MS) { pendingDue = true; break; }
        }
        const bool moved = std::fabs(dtheta) > MOTION_THRESH_DEG;
        const bool cancelFallback = phaseLocked && pendingDue
                                 && (tMs >= tActiveB + tPeriod + BOUNDARY_FALLBACK_ENTER_MS);

        if (moved || cancelFallback) {
            if (moved) tLastMotion = tMs;
            const double dtOn = tMs - lastOnsetT;
            const bool sharpEdge = moved && ((std::fabs(prevDtheta) <= MOTION_THRESH_DEG)
                                          || (dtheta * prevDtheta < 0.0)
                                          || (std::fabs(dtheta) > SHARP_RATIO_JUMP * std::fabs(prevDtheta)));
            const bool isBoundary = phaseLocked
                ? ((dtOn >= BOUNDARY_DT_LONG_MS && moved)
                   || (dtOn >= BOUNDARY_DT_SHARP_MS && pendingDue && sharpEdge)
                   || ((tMs >= tActiveB + tPeriod + BOUNDARY_FALLBACK_MS) && pendingDue))
                : ((dtOn >= BOUNDARY_DT_LONG_MS && moved)
                   || (dtOn >= BOUNDARY_DT_SHARP_UNLOCKED_MS && pendingDue && sharpEdge));

            if (isBoundary) {
                const double obsLo = tMs - dtTick;
                const double obsHi = tMs;
                const double tbMeas = 0.5 * (obsLo + obsHi);

                if (lastOnsetT > -1e8) finalizeActiveScaleId((thetaCont - dtheta) - thetaAtLastOn, true);
                thetaAtLastOn = thetaCont - dtheta;
                thetaPreOnset = thetaCont - dtheta;
                lastOnsetT = tMs;

                double tbUse;
                if (!phaseLocked) {
                    bLo = obsLo; bHi = obsHi;
                    tBRef = obsLo + PLL_INIT_FRAC * dtTick;
                    tPeriod = T_NOM_MS; phaseLocked = true;
                    tbUse = tBRef;
                } else if (sharpEdge) {
                    const int kf = (int)std::llround((tbMeas - tBRef) / tPeriod);
                    const int k = kf > 1 ? kf : 1;
                    const double drift = std::fmin(PLL_DRIFT_MAX_MS, PLL_DRIFT_PER_K_MS * k);
                    double ilo = std::fmax(bLo + k * tPeriod - drift, obsLo);
                    double ihi = std::fmin(bHi + k * tPeriod + drift, obsHi);
                    if (ilo <= ihi + PLL_INTERSECT_SLACK_MS) {
                        if (ilo > ihi) { const double m = 0.5 * (ilo + ihi); ilo = m - 0.5; ihi = m + 0.5; }
                        const double tbp = tBRef + k * tPeriod;
                        const double mid = 0.5 * (ilo + ihi);
                        const double em = mid - tbp;
                        if (std::fabs(em) < PLL_FREEZE_MS && k <= PLL_K_MAX) {
                            tPeriod = clampd(tPeriod + (PLL_FREQ_GAIN / (double)k) * em, T_MIN_MS, T_MAX_MS);
                        }
                        bLo = ilo; bHi = ihi; tBRef = mid;
                    } else {
                        bLo = obsLo; bHi = obsHi; tBRef = tbMeas;
                        ++resnaps;
                    }
                    tbUse = tBRef;
                } else {
                    const int kf = (int)std::llround((tMs - tBRef) / tPeriod);
                    const int k = kf > 1 ? kf : 1;
                    tbUse = tBRef + k * tPeriod;
                }
                tActiveB = tbUse;

                logTb = tbUse; logTbLo = obsLo; logTbHi = obsHi;
                logUProm = 0; logMatched = false; logTEmit = 0.0; logDtDeliv = 0.0;

                // promote PENDING pulses arriving <= tb_use + 4.0 ms -> ACTIVE
                int nProm = 0;
                PulseEntry fp{};
                for (int i = 0; i < qn; ++i) {
                    PulseEntry& p = queue[i];
                    if (!p.isActive && (p.tEmit + D_TX_MS <= tbUse + PENDING_PROMOTE_MS)) {
                        p.isActive = true;
                        p.tB = tbUse;
                        lastDtDelivery = tbUse - (p.tEmit + D_TX_MS);
                        if (nProm == 0) {
                            fp = p;
                            logTEmit = p.tEmit;
                            logDtDeliv = lastDtDelivery;
                        }
                        ++nProm;
                        logUProm += p.u;
                    }
                }
                logMatched = (nProm > 0);

                // early 1-shot 59.5%-chunk scale snap on first large sharp pulse
                if (!scaleLocked && sharpEdge && nProm == 1 && std::abs(fp.u) >= U_WAKE) {
                    const double fNom = sgn((double)fp.u) * lutF(std::abs((double)fp.u));
                    if (std::fabs(fNom) > 1.0 && dtheta * fNom > 0.0) {
                        const double sEarly = (dtheta / S_EARLY_FRAC) / fNom;
                        if (S_MEAS_LO <= sEarly && sEarly <= S_MEAS_HI) {
                            const double resid = std::log(sEarly) - logSHat;
                            const double hr = clampd(resid, -S_HUBER_CLAMP, S_HUBER_CLAMP);
                            const double logLo = std::log(S_HAT_MIN), logHi = std::log(S_HAT_MAX);
                            logSHat = clampd(logSHat + S_EARLY_BLEND * hr, logLo, logHi);
                            sHat = std::exp(logSHat);
                            scaleLocked = true;
                            scaleN = 1;
                            lastSMeas = sEarly;
                        }
                    }
                }
            }
        }
        prevDtheta = dtheta;

        // isolated burst finalize once the 32.8 ms ramp is past and the axis is quiet
        if (lastOnsetT > -1e8 && (tMs - lastOnsetT) >= QUIET_FINALIZE_MS && !moved) {
            finalizeActiveScaleId(thetaCont - thetaAtLastOn, false);
            lastOnsetT = -1e9;
        }

        // expire silent PENDING pulses past their target boundary + 14 ms
        {
            int keep = 0;
            for (int i = 0; i < qn; ++i) {
                if (!queue[i].isActive && (tMs > queue[i].tB + PENDING_EXPIRE_MS)) {
                    // drop (IDLE deadzone swallowed the command)
                } else {
                    queue[keep++] = queue[i];
                }
            }
            qn = keep;
        }

        // expire phase lock after long idle (> 2 s) while keeping s_hat
        if (phaseLocked && qn == 0 && lastOnsetT < -1e8 && (tMs - tLastMotion > IDLE_PHASE_EXPIRE_MS)) {
            phaseLocked = false;
        }

        const bool isAwake = (tMs - tLastMotion) < WAKE_TIMEOUT_MS;

        // --- 2. emission gate: tau in [20.8, 31.4) ms ----------------------------------
        double tau = 26.0, targetB = tMs + 26.0;
        if (phaseLocked) {
            const double n = std::floor((tMs - tBRef) / tPeriod);
            const double tNext = tBRef + (n + 1.0) * tPeriod;
            tau = tNext - tMs;
            lastTauMs = tau;
            if (tau < EMIT_TAU_LO_MS || tau >= EMIT_TAU_HI_MS) return 0;
            if (std::fabs(tNext - tLastEmittedB) < 0.5 * tPeriod) return 0;
            targetB = tNext;
        } else {
            if (tMs - tLastEmit < COLD_EMIT_GAP_MS) return 0;
            lastTauMs = tau;
        }
        for (int i = 0; i < qn; ++i) {
            if (!queue[i].isActive && std::fabs(queue[i].tB - targetB) < 0.5 * tPeriod) return 0;
        }

        // --- 3. chunk-4-compensated blended partial-ramp + pending predictor -----------
        double remDeg = 0.0;
        int ua = 0;
        for (int i = 0; i < qn; ++i) if (queue[i].isActive) ua = queue[i].u;   // latest active only
        if (ua != 0) {
            const double rem = remFrac(tMs - tActiveB);
            const double fm = sgn((double)ua) * sHat * lutF(std::abs((double)ua));
            const double Fo = 1.0 - rem;
            double dObs = thetaCont - thetaPreOnset;
            if (prevUC4 != 0) {
                dObs -= S_CHUNK_FRAC * sHat * sgn((double)prevUC4) * lutF(std::abs((double)prevUC4));
            }
            if (rem > 0.0 && Fo >= 0.50 && std::fabs(fm) > 0.3 && dObs * fm > 0.0) {
                const double fe = clampd(std::fabs(dObs) / Fo, 0.55 * std::fabs(fm), 1.75 * std::fabs(fm));
                remDeg += rem * (BETA_TAIL_BLEND * sgn((double)ua) * fe + (1.0 - BETA_TAIL_BLEND) * fm);
            } else {
                remDeg += rem * fm;
            }
        }
        for (int i = 0; i < qn; ++i) {
            const PulseEntry& p = queue[i];
            if (!p.isActive && (p.wasAwake || std::abs(p.u) >= U_WAKE)) {
                remDeg += sgn((double)p.u) * sHat * lutF(std::abs((double)p.u));
            }
        }

        const double wLead = clampd(wHat * ((tau + LEAD_L_MS) / 1000.0),
                                    -W_LEAD_CLAMP_DEG, W_LEAD_CLAMP_DEG);
        const double errPred = eLead - omk * remDeg + wLead;
        lastPPred = eLead - omk * remDeg;
        lastErrPred = errPred;
        lastInFlight = omk * remDeg;

        // --- 4. conditional deadbanded static integrator -------------------------------
        const double eDb = (lutScale >= E_DB_AXIS_LO) ? E_DB_YAW : E_DB_PITCH;
        if (isAwake && std::fabs(errPred) < E_INT_ACTIVE_DEG && std::fabs(wHat) < W_ACTIVE_DEG_S && !justStepped) {
            if (std::fabs(errPred) > eDb) {
                if (eInt * errPred < 0.0) eInt *= 0.25;
                eInt = clampd(eInt + KI_STATIC * errPred, -E_INT_CLAMP_DEG, E_INT_CLAMP_DEG);
            }
        } else {
            eInt *= 0.30;
        }

        // --- 5. static deadband + 2-DOF law + LUT inverse + IDLE wake-kick -------------
        int uSend = 0;
        const double step1Err = STEP1_ERR_FRAC * omk * sHat * lutF(1.0);
        if (!(isAwake && std::fabs(wHat) < W_STATIC_DEAD_DEG_S
              && std::fabs(errPred) < std::fmax(eDb, step1Err))) {
            const double gamma = (!scaleLocked && std::fabs(errPred) > 5.0) ? GAMMA_COLD_BIG
                               : (std::fabs(errPred) > 4.0) ? GAMMA_ACQ : GAMMA_TRK;
            const double wPeriod = clampd(wHat * (tPeriod / 1000.0),
                                          -W_LEAD_CLAMP_DEG, W_LEAD_CLAMP_DEG);
            const double yRawDeg = (gamma * errPred + eInt + wPeriod) / (omk * sHat);
            uSend = lutInvCounts(yRawDeg);

            if (!isAwake && uSend != 0 && std::abs(uSend) < U_WAKE) {
                if (std::fabs(errPred) >= WAKE_ERR_THRESH
                    || std::fabs(yRawDeg) >= WAKE_RAW_FRAC * lutF((double)U_WAKE)) {
                    uSend = (uSend > 0) ? U_WAKE : -U_WAKE;
                } else {
                    uSend = 0;
                }
            }
        }
        if (uSend > U_SAT) uSend = U_SAT;
        if (uSend < -U_SAT) uSend = -U_SAT;

        if (uSend != 0) {
            if (qn >= MAXQ) {                    // drop the oldest
                for (int i = 1; i < MAXQ; ++i) queue[i - 1] = queue[i];
                qn = MAXQ - 1;
            }
            queue[qn].tEmit = tMs; queue[qn].tB = targetB; queue[qn].u = uSend;
            queue[qn].wasAwake = isAwake; queue[qn].isActive = false;
            ++qn;
        }
        tLastEmit = tMs;
        if (phaseLocked) tLastEmittedB = targetB;
        lastUSent = uSend;
        return uSend;
    }
};

} // namespace aimctrl
