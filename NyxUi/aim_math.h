#pragma once
#include <cmath>

// Pure aim math: no globals, no memory reads, no I/O. Unit-tested in tests/.
namespace aimmath {

inline float AngleDiff(float a, float b) {            // signed shortest a-b, degrees
    float d = a - b;
    while (d >  180.0f) d -= 360.0f;
    while (d < -180.0f) d += 360.0f;
    return d;
}

// Arrival profile: full speed beyond slowRadius, linear inside it, never past the target.
inline float StepDeg(float errDeg, float maxStepDeg, float slowRadiusDeg) {
    float e = std::fabs(errDeg);
    if (e <= 0.0f || maxStepDeg <= 0.0f) return 0.0f;
    float r = (slowRadiusDeg > 0.01f) ? slowRadiusDeg : 0.01f;
    float v = (e > r) ? maxStepDeg : maxStepDeg * (e / r);
    if (v > e) v = e;
    if (v > maxStepDeg) v = maxStepDeg;
    return v;
}

// Deterministic jitter so the turn rate is never metronomic.
inline float Jittered(float stepDeg, float jitterPct, unsigned tick) {
    if (jitterPct <= 0.0f) return stepDeg;
    float r = (float)(tick % 201u) - 100.0f;          // -100..100
    return stepDeg * (1.0f + (jitterPct / 100.0f) * (r / 100.0f));
}

struct Vec3 { float x, y, z; };

inline Vec3 Predict(Vec3 p, Vec3 v, float t, float maxLeadS) {
    if (t < 0.0f) t = 0.0f;
    if (t > maxLeadS) t = maxLeadS;
    return Vec3{ p.x + v.x * t, p.y + v.y * t, p.z + v.z * t };
}

// ---- aimbot spatial + : helpers used by every mode -------------------------
// Yaw/pitch (degrees) of a unit forward vector, Unity convention:
// yaw around +Y, pitch positive looking up.
inline void ForwardToYawPitch(float fx, float fy, float fz, float& yawDeg, float& pitchDeg) {
    yawDeg   = std::atan2(fx, fz) * 57.29577951308232f;
    pitchDeg = -std::asin(fy)          * 57.29577951308232f;
}

// Smallest signed rotation (deg) to get from `cur` to `want`, per axis.
inline float YawError  (float wantYaw,   float curYaw)   { return AngleDiff(wantYaw, curYaw); }
inline float PitchError(float wantPitch, float curPitch) { return AngleDiff(wantPitch, curPitch); }

// Slerp factor for a fixed tick: reach `want` in roughly `timeMs` at `hz`.
inline float SlerpT(float timeMs, float hz) {
    if (timeMs <= 0.0f) return 1.0f;
    float ticks = (timeMs / 1000.0f) * hz;
    if (ticks < 1.0f) ticks = 1.0f;
    float t = 1.0f / ticks;
    return (t > 1.0f) ? 1.0f : t;
}

// Within a cone? `angDeg` is the angle between camera forward and target dir.
inline bool InCone(float angDeg, float fovDeg) { return angDeg <= fovDeg; }

} // namespace aimmath
