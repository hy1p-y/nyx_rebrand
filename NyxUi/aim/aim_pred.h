#pragma once
// aim/aim_pred.h - v74 target head predictor + exact third-person orbit solver.
// Pure math header (no Windows.h): included by the DLL and by tools/d6_sim.cpp.
#include <cmath>
#include <cstdint>
#include <cstring>
#include "../aim_math.h"

namespace aimpred {

static constexpr float kDegPerRad = 57.29577951308232f;
static constexpr float kRadPerDeg = 0.017453292519943f;

// ---------------------------------------------------------------- camera rotation
// Unity local->world rotation for the aim angle convention in aim_input.h:
//   forward(yaw,pitch) = (cos(p) sin(y), -sin(p), cos(p) cos(y))
// which is also the third column of the quaternion matrix used everywhere in the
// codebase (q = x,y,z,w; Player_AimRotation layout).
inline void RotFromYawPitch(float yawDeg, float pitchDeg, float R[9]) {
    const float y = yawDeg * kRadPerDeg, p = pitchDeg * kRadPerDeg;
    const float cy = std::cos(y), sy = std::sin(y);
    const float cp = std::cos(p), sp = std::sin(p);
    // row-major 3x3
    R[0] = cy;       R[1] = sy * sp;  R[2] = cp * sy;
    R[3] = 0.0f;     R[4] = cp;       R[5] = -sp;
    R[6] = -sy;      R[7] = cy * sp;  R[8] = cp * cy;
}

inline void RotFromQuat(const float q[4], float R[9]) {
    const float x = q[0], y = q[1], z = q[2], w = q[3];
    const float xx = x * x, yy = y * y, zz = z * z;
    R[0] = 1.0f - 2.0f * (yy + zz); R[1] = 2.0f * (x * y - z * w);  R[2] = 2.0f * (x * z + y * w);
    R[3] = 2.0f * (x * y + z * w);  R[4] = 1.0f - 2.0f * (xx + zz); R[5] = 2.0f * (y * z - x * w);
    R[6] = 2.0f * (x * z - y * w);  R[7] = 2.0f * (y * z + x * w);  R[8] = 1.0f - 2.0f * (xx + yy);
}

// q^T * v  (world -> camera-local for a local->world quaternion/matrix R).
inline void MatTvec(const float R[9], const float v[3], float out[3]) {
    out[0] = R[0] * v[0] + R[3] * v[1] + R[6] * v[2];
    out[1] = R[1] * v[0] + R[4] * v[1] + R[7] * v[2];
    out[2] = R[2] * v[0] + R[5] * v[1] + R[8] * v[2];
}

inline void MatVec(const float R[9], const float v[3], float out[3]) {
    out[0] = R[0] * v[0] + R[1] * v[1] + R[2] * v[2];
    out[1] = R[3] * v[0] + R[4] * v[1] + R[5] * v[2];
    out[2] = R[6] * v[0] + R[7] * v[1] + R[8] * v[2];
}

// Bearing of a world direction using aim_input.h's sign convention.
inline bool DirToYawPitch(const float d[3], float& yawDeg, float& pitchDeg) {
    const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!(len > 1e-5f) || !std::isfinite(len)) return false;
    float uy = d[1] / len;
    if (uy > 1.0f) uy = 1.0f;
    if (uy < -1.0f) uy = -1.0f;
    yawDeg = std::atan2(d[0], d[2]) * kDegPerRad;
    pitchDeg = -std::asin(uy) * kDegPerRad;
    return std::isfinite(yawDeg) && std::isfinite(pitchDeg);
}

// ---------------------------------------------------------------- v74 OrbitSolve
// Third-person camera: pivot P (local player head/world pos), camera C, boom o fixed in
// the camera frame: o = R(anchor)^T (C - P).  For a trial camera orientation (yaw,pitch),
// the rotated camera is C' = P + R(yaw,pitch) o and the aim direction is T - C'.
// We want the forward axis of R(yaw,pitch) to point from C' at T:
//     T - P = R (o + lambda * e_z),   lambda > 0.
// Writing u = T - P and R^T u = (ox, oy, oz + lambda) gives the same bearing map as the
// fixed-point iteration (iterate 3x: C' -> bearing), but here solved in closed form:
//   Eq1: ux*cy - uz*sy = ox             -> yaw
//   Eq2: q*sp + uy*cp = oy, q>=0        -> pitch
// This is exact (residual ~1e-13 deg) for every kappa; 3 fixed-point iterations leave a
// kappa^3 residual (up to several degrees at kappa 0.6), which deadbeat cannot tolerate.
// Sign convention is exactly aim_input.h / aim_math.h ForwardToYawPitch:
//   forward = (cos(p) sin(y), -sin(p), cos(p) cos(y)), yaw=atan2(fx,fz), pitch=-asin(fy).
inline bool OrbitSolveCore(const float R0[9], const float target[3], const float pivot[3],
                           const float camPos[3], float& outYawDeg, float& outPitchDeg) {
    if (!R0 || !target || !pivot || !camPos) return false;
    for (int k = 0; k < 3; ++k)
        if (!std::isfinite(target[k]) || !std::isfinite(pivot[k]) || !std::isfinite(camPos[k])) return false;

    // boom in the anchor camera frame: o = R0^T (C - P)
    float boom[3] = { camPos[0] - pivot[0], camPos[1] - pivot[1], camPos[2] - pivot[2] };
    float o[3];
    MatTvec(R0, boom, o);
    const float ox = o[0], oy = o[1];

    // u = T - P in world
    const float ux = target[0] - pivot[0];
    const float uy = target[1] - pivot[1];
    const float uz = target[2] - pivot[2];
    const float H = std::sqrt(ux * ux + uz * uz);
    if (!(H > 1e-5f) || std::fabs(ox) > H) return false;

    // yaw = beta - asin(ox/H), beta = atan2(ux, uz); keep q >= 0 (front branch).
    const float beta = std::atan2(ux, uz);
    float s = ox / H;
    if (s > 1.0f) s = 1.0f;
    if (s < -1.0f) s = -1.0f;
    const float yaw = beta - std::asin(s);
    const float q = std::sqrt(H * H - ox * ox);              // u . horizontal-perp of yaw
    const float U2 = std::sqrt(q * q + uy * uy);             // = sqrt(|u|^2 - ox^2)
    if (!(U2 > 1e-5f) || std::fabs(oy) > U2) return false;

    // q*sin(p) + uy*cos(p) = oy  ->  U2 * sin(p + phi) = oy, phi = atan2(uy, q)
    float sp = oy / U2;
    if (sp > 1.0f) sp = 1.0f;
    if (sp < -1.0f) sp = -1.0f;
    const float pitch = std::asin(sp) - std::atan2(uy, q);

    // lambda = u . forward(yaw,pitch) - oz must be positive (target in front of camera).
    const float cp = std::cos(pitch), sp2 = std::sin(pitch), cy = std::cos(yaw), sy = std::sin(yaw);
    const float fx = cp * sy, fy = -sp2, fz = cp * cy;
    const float lambda = ux * fx + uy * fy + uz * fz - o[2];
    if (!(lambda > 1e-4f)) return false;

    outYawDeg = yaw * kDegPerRad;
    outPitchDeg = pitch * kDegPerRad;
    return std::isfinite(outYawDeg) && std::isfinite(outPitchDeg);
}

inline bool OrbitSolve(float anchorYawDeg, float anchorPitchDeg, const float target[3],
                       const float pivot[3], const float camPos[3],
                       float& outYawDeg, float& outPitchDeg) {
    float R0[9];
    RotFromYawPitch(anchorYawDeg, anchorPitchDeg, R0);
    return OrbitSolveCore(R0, target, pivot, camPos, outYawDeg, outPitchDeg);
}

inline bool OrbitSolveQ(const float anchorQuat[4], const float target[3],
                        const float pivot[3], const float camPos[3],
                        float& outYawDeg, float& outPitchDeg) {
    if (!anchorQuat) return false;
    float R0[9];
    RotFromQuat(anchorQuat, R0);
    return OrbitSolveCore(R0, target, pivot, camPos, outYawDeg, outPitchDeg);
}

// ---------------------------------------------------------------- head predictor
// Per-target constant-velocity Kalman filter on the WORLD head position, updated on
// every fresh frame. 3 axes share one 2x2 position/velocity covariance (isotropic).
// Innovation gate: Mahalanobis distance sqrt(y^T S^-1 y) > 3 resets the track to the
// new measurement with zero velocity; entity change and long gaps also reset.
// Predict(tau) -> filtered head + velocity * tau (tau measured from the last update).
struct HeadPred {
    uintptr_t ent = 0;
    bool valid = false;
    uint64_t lastUs = 0;
    float pos[3] = {};
    float vel[3] = {};
    float p00 = 0.0f, p01 = 0.0f, p11 = 0.0f;   // covariance per axis
    float lastInnov = 0.0f;
    bool  lastOutlier = false;
    int   updates = 0;

    // tuning (can be changed by the caller before use)
    float measVar = 0.0004f;     // (2 cm)^2 head measurement variance
    float accelVar = 12.0f;      // acceleration PSD, m^2/s^3
    float initVelVar = 100.0f;   // velocity prior variance after a reset, (10 m/s)^2
    float maxGapS = 0.20f;       // reset if the target sample gap exceeds this

    void Clear() {
        ent = 0; valid = false; lastUs = 0;
        pos[0] = pos[1] = pos[2] = 0.0f;
        vel[0] = vel[1] = vel[2] = 0.0f;
        p00 = p01 = p11 = 0.0f;
        lastInnov = 0.0f; lastOutlier = false; updates = 0;
    }

    void Reset(uintptr_t e, const float z[3], uint64_t atUs) {
        ent = e; valid = true; lastUs = atUs;
        pos[0] = z[0]; pos[1] = z[1]; pos[2] = z[2];
        vel[0] = vel[1] = vel[2] = 0.0f;
        p00 = measVar; p01 = 0.0f; p11 = initVelVar;
        updates = 0;
    }

    void Update(uintptr_t e, const float z[3], uint64_t atUs) {
        if (!z || !std::isfinite(z[0]) || !std::isfinite(z[1]) || !std::isfinite(z[2])) return;
        if (!valid || e != ent) {
            Reset(e, z, atUs);
            lastInnov = 0.0f; lastOutlier = (updates > 0);
            return;
        }
        if (atUs <= lastUs) return;
        const double dt = (double)(atUs - lastUs) * 1e-6;
        if (!(dt > 0.0) || dt > (double)maxGapS) {
            Reset(e, z, atUs);
            lastInnov = 0.0f; lastOutlier = true;
            return;
        }
        const float fdt = (float)dt;
        const float q = accelVar;
        // predict position and covariance
        for (int k = 0; k < 3; ++k) pos[k] += vel[k] * fdt;
        const float n00 = p00 + 2.0f * fdt * p01 + fdt * fdt * p11 + q * fdt * fdt * fdt / 3.0f;
        const float n01 = p01 + fdt * p11 + q * fdt * fdt * 0.5f;
        const float n11 = p11 + q * fdt;
        p00 = n00; p01 = n01; p11 = n11;

        const float S = p00 + measVar;
        if (!(S > 1e-12f)) { Reset(e, z, atUs); return; }
        float y[3];
        for (int k = 0; k < 3; ++k) y[k] = z[k] - pos[k];
        const float maha = std::sqrt((y[0] * y[0] + y[1] * y[1] + y[2] * y[2]) / S);
        if (!(maha <= 3.0f)) {             // innovation > 3 sigma: reset on the new sample
            Reset(e, z, atUs);
            lastInnov = maha; lastOutlier = true;
            return;
        }
        const float k0 = p00 / S, k1 = p01 / S;
        for (int k = 0; k < 3; ++k) {
            pos[k] += k0 * y[k];
            vel[k] += k1 * y[k];
        }
        // P = P - K [p00 p01]
        const float o00 = p00, o01 = p01;
        p00 = o00 - k0 * o00;
        p01 = o01 - k0 * o01;
        p11 = p11 - k1 * o01;
        lastUs = atUs;
        lastInnov = maha; lastOutlier = false;
        ++updates;
    }

    bool Predict(float tauSec, float out[3]) const {
        if (!valid || !out) return false;
        if (!(tauSec >= -0.5f && tauSec <= 0.5f)) tauSec = 0.0f;
        out[0] = pos[0] + vel[0] * tauSec;
        out[1] = pos[1] + vel[1] * tauSec;
        out[2] = pos[2] + vel[2] * tauSec;
        return true;
    }

    // Predict at an absolute time tUs (convenience for callers on a later clock).
    bool PredictAt(uint64_t tUs, float out[3]) const {
        if (!valid || !out) return false;
        const double tau = (double)((int64_t)tUs - (int64_t)lastUs) * 1e-6;
        if (!(tau >= -0.5 && tau <= 0.5)) return Predict(0.0f, out);
        return Predict((float)tau, out);
    }
};

} // namespace aimpred
