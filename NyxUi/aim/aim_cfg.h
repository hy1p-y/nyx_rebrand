#pragma once
// Minimal AIM+ config for the ported mode-5 host-input controller.
// Struct layout copied from old panel v193 aim/aim_config.h; values are fixed here.
#include <cstdint>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <string>
#include <Windows.h>

namespace aimx {

struct Cfg {
    int   mode        = 0;      // 0 off, 1 rot, 5 input, 6 brutal, 7 aimbot silent (Paraxit safe)
    int   dryRun      = 1;      // 1 = log only, never write  (>1 = disabled)
    int   keyVk       = 1;      // 1 = VK_LBUTTON (LMB), 2 = VK_RBUTTON (RMB)
    int   toggle      = 0;      // 0 hold, 1 toggle
    float fovDeg      = 8.0f;   // cone half-angle around camera forward
    float maxDistM    = 120.0f;
    float smoothMs    = 90.0f;  // 0 = instant
    float maxRateDeg  = 540.0f; // AimMaxRateDeg: mode 1 camera-rate clamp deg/s (0 = off)
    int   writeSyncCopy = 1;    // AimWriteSyncCopy: mode 1 also writes m_CurrentAimRotation (0x1C9C) = same quat
    int   killInputCheck = 1;   // AimKillInputCheck: mode 1 zeroes UserControlHandler rotate-input-check (+0x30) & record-touch (+0x90)
    int   countBump = 2;        // AimCountBump: 0 off, 1 per write (v88.1), 2 paced = at most once per 16ms (~60/s, game frame rate)
    int   ignoreDead  = 1;
    int   ignoreTeam  = 1;
    int   requireVisible = 1;   // 1 = only targets in front of the camera, on screen, and flagged visible (AimVisOnly)
    int   visOffset   = 0x109;  // bool offset on the avatar object (VisibleOffset, hex ok); fail-open when dead
    int   bone        = 0;      // 0 head, 1 neck, 2 chest(approx: head - 0.25m)
    float pxPerDeg    = 10.77f; // mode 5: host-mouse counts per degree of YAW (v33: live streaming travel 0.093 deg/count)
    float pxPerDegP   = 16.5f;  // mode 5: host-mouse counts per degree of PITCH (v33: live streaming travel 0.060 deg/count)
    int   dirX        = 1;      // mode 5: measured sign  (+1: +dx turns view right / yaw +)
    int   dirY        = 1;      // mode 5: measured sign  (+1: +dy makes pitch counter grow)
    int   calib       = 0;      // mode 5: 0 = needs calibration pulse walk, 1 = gains measured and stored
    int   inputHz     = 240;    // mode 5 streaming control rate cap (10..240 Hz)
    // --- mode 5 head-lock v2 (see aim/aim_ctrl.h) ---------------------------
    int   calibVer     = 0;      // 2 = v2 state-machine calibration done (0/1 forces recalibration)
    int   latTicks     = 2;      // measured input latency in rendered frames (1..5)
    float sensCal      = 0.0f;   // BlueStacks Pan Sensitivity at calibration time
    float ratioCal     = 0.0f;   // BlueStacks Pan SensitivityRatioY at calibration time
    int   trace        = 0;      // 1 = log 60 controller ticks per new lock
    float kp           = 0.85f;  // controller P gain (per new frame)
    float kd           = 0.12f;  // controller D gain (per new frame)
    int   strokeProbe  = 0;      // v32 diagnostic: AimStrokeProbe=1 runs the stroke plant probe once on key-up
    // --- v37 runtime controller tuning (hot-reloaded, no rebuild) ---
    int   ctrlVar       = 4;      // AimCtrlVar: 0 = v36 credit ledger, 1 = direct (C = quat, no pending), 2 = v38 snap-then-hold, 3 = v41 kernel stream (FRB ON), 4 = v43 host quantized relay (default)
    float ctrlLeadMs    = 39.0f;  // AimCtrlLeadMs: stroke delivery horizon (ms)
    float ctrlDead      = 0.12f;  // AimCtrlDead: deadband (deg); var 3: ~1 stroke quantum
    float ctrlExpireMs  = 150.0f; // AimCtrlExpireMs: ledger entry age backstop (ms)
    float ctrlStallMs   = 60.0f;  // AimCtrlStallMs: motionless = pending lost (ms)
    int   ctrlMaxYaw    = 12;     // AimCtrlMaxYaw: yaw counts per tick
    int   ctrlMaxPitch  = 12;     // AimCtrlMaxPitch: pitch counts per tick
    float ctrlLeadAdapt = 0.0f;   // AimCtrlLeadAdapt: extra lead per ms of oldest pending age
    float ctrlLeadMaxMs = 90.0f;  // AimCtrlLeadMaxMs: cap of the adaptive lead (ms)
    int   touchProbe    = 0;      // AimTouchProbe: 1 = probe-only quat-change logger (publishes lp, aim off; TickSampler logs TPQ lines)
    int   inputProbe    = 0;      // AimInputProbe: 1 = probe-only logger of the rotate-input check buffer ([UserControlHandler+0x28] float[18], indices 2/3 -> ACE) + flags (+0x30/+0x90)
    int   inputShadow   = 0;      // AimInputShadow: 1 = mode 1 also adds the equivalent touch-axis pixels for each rotation write into the check buffer [2]/[3] (fits measured yaw/pitch curves)
    int   inputDrive    = 0;      // AimInputDrive: 1 = mode 1 rotates ONLY by writing that buffer (the game itself consumes it as input = real input path); no quaternion write at all
    int   winShadow     = 0;      // AimWinShadow: v118 = frame-synchronous shadow: axes flags stay 1, V is injected after the frame's consume (flag ch+0x100) so the game applies f(V) itself every frame, the direct write only trims the remainder (see aim_winshadow.h)
    int   winTrace      = 0;      // AimWinTrace: 1 = per-tick WINT line from the win-shadow thread (diagnostic)
    int   vaProbe       = 0;      // AimVAProbe: v122 read-only probe of the CrossPlatformInputManager look axes (mapping[2/3] names -> activeInput -> m_VirtualAxes[name].m_Value @+0x18)
    int   vaDrive       = 0;      // AimVADrive: 1 = v122 inject V into those VirtualAxis.m_Value (game's own UpdateAxis accumulate fills buffer[2]/[3] -> natural Verify/Set stream), 0 = v121 buffer write
    int   sampleProbe   = 0;      // AimSampleProbe: v124 read-only probe of the aim-input sampler (SampleAimInput ring ch+0xa8/0xb0/+0xb8/+0xbc/+0xc0, cfg gates +0x48b5/+0x48b8/+0x48bc), right-axis touch state (axis1+0x4b/+0x74..0x7c) and Player_CallSetAimRotationCount +0x890
    int   slotMirror    = 0;      // AimSlotMirror: v125 after each direct AimRotation write mirror the same 16 bytes into GGP's id-1 check slot (slot table = 0x7ec293211000 + (fn0 - 0x7ec29320963c), entry stride 0x88, inline data at +0, len at +0x80) so the game's Verify (f1 id=1) compares equal = no mask bit
    int   maskClear     = 0;      // AimMaskClear: v126 clear GGP's mismatch mask (GGP+0x133f68) every loop tick (~5 kHz while active, 1 kHz idle) so the sticky "saw mismatch" record stays 0 for any reader
    float shLeadMs   = 30.0f;   // AimShLeadMs: v101 target-head lead (ms) for the input-drive path. Writes land once per game tick (~18 ms) so the aim has to point at where the head WILL be, not where it was.
    // --- v44 tick-sync probe (AimShotProbe): read-only memory-change logger ----------
    int   shotProbe     = 0;      // AimShotProbe: 1 = probe-only (publishes lp, aim off; TickSampler logs SV/SW/SP change lines)
    int   shotPtr       = 0x678;  // AimShotPtr: Player offset of the object pointer dereferenced by watch obj 'w'
    char  shotBlock[256] = "";    // AimShotBlock: ';' list of "obj:offHex:lenHex" u32 block scans (e.g. "w:0:850")
    char  shotFields[512] = "";   // AimShotFields: ',' list of "obj:offHex:type" scalar watches (type u8/u16/u32/u64/f32)
    // --- v44 Phase-1 prototype: direct-touch closed-loop servo + fire gate (AimTouchServo=1, probe-only) ---
    int   touchServo     = 0;       // AimTouchServo: 1 = prototype on (aim bypassed; servo thread owns the touch node)
    int   tsTarget       = 0;       // AimTSTarget: target dictionary key to lock (0 = wait)
    int   tsFire         = 0;       // AimTSFire: 1 = fire gate armed (T1o tap when predicted |e| <= tol)
    float tsLeadMs       = 30.0f;   // AimTSLeadMs: look-step lead (ms) on the target head prediction (calibrate to plant latency)
    float tsFireLeadMs   = 30.0f;   // AimTSFireLeadMs: horizon (ms) of the predicted error at the fire tick (keep = tsLeadMs)
    float tsMaxRate      = 0.0f;    // AimTSMaxRate: mover gate: max |target angular rate| (deg/s) at fire time (0 = off)
    float tsFreshMs      = 0.0f;    // AimTSFreshMs: mover gate: max age (ms) of the target head sample at fire time (0 = off)
    float tsMaxDist      = 0.0f;    // AimTSMaxDist: max camera->head range (m) to fire at (0 = off; hip-fire spread grows with range)
    float tsTolY         = 0.15f;   // AimTSTolY: fire gate |predicted yaw error| bound (deg)
    float tsTolP         = 0.15f;   // AimTSTolP: fire gate |predicted pitch error| bound (deg)
    float tsFireTolY     = 0.04f;   // AimTSFireTolY: tight |predicted yaw error| bound to open the gate (deg; 0 = off)
    float tsFireTolP     = 0.03f;   // AimTSFireTolP: tight |predicted pitch error| bound to open the gate (deg; 0 = off)
    float tsReshotM      = 0.8f;    // AimTSReshotM: min target displacement (m) since the last shot before another shot is allowed (0 = off)
    float tsMoverV       = 1.0f;    // AimTSMoverV: |target speed| (m/s) that marks the target as a mover (the one-shot-per-episode rule only applies to movers)
    float tsGateNear     = 1.0f;    // AimTSGateNear: fire gate also needs |current error| <= this (deg)
    int   tsRateHz       = 120;     // AimTSRateHz: (v44 stream servo; unused by the v45 step servo)
    int   tsCooldownMs   = 140;     // AimTSCooldownMs: min time between tap release and next tap
    int   tsHoldMs       = 55;      // AimTSHoldMs: T1o tap hold (ms) before the f_xy release
    float tsTrim         = 0.0f;    // AimTSTrim: (v44 integral trim; unused by the v45 step servo)
    float tsGainY        = 0.0f;    // AimTSGainY: yaw deg/raw (0 = auto-calibrate each takeover)
    float tsGainP        = 0.0f;    // AimTSGainP: pitch deg/raw (0 = auto-calibrate)
    int   tsShots        = 0;       // AimTSShots: max taps per episode (0 = unlimited)
    int   tsTraceHz      = 15;      // AimTSTraceHz: TS tick log rate
    float tsVelTauMs     = 60.0f;   // AimTSVelTauMs: head-velocity EWMA time constant (ms)
    int   tsMaxStepX     = 300;     // AimTSMaxStepX: max raw yaw per macro move (single frame / pair)
    int   tsMaxStepY     = 300;     // AimTSMaxStepY: max raw pitch per macro move (single frame / pair)
    float tsVelMax       = 20.0f;   // AimTSVelMax: clamp on target head speed (m/s)
    int   tsVerifyMs     = 600;     // AimTSVerifyMs: post-tap window for the read-only fire/hit oracle
    // --- v38 snap-then-hold controller (AimCtrlVar=2, hot-reloaded) ----------
    int   snapStep      = 10;     // AimCtrlSnapStep: counts per axis per tick inside a burst (1..26)
    float snapQuietMs   = 30.0f;  // AimCtrlSnapQuietMs: quat still this long after motion -> settled
    float snapGainY     = 0.0f;   // AimCtrlSnapGainY: deg per count yaw (0 = calibrated 1/AimPxPerDeg)
    float snapGainP     = 0.0f;   // AimCtrlSnapGainP: deg per count pitch (0 = calibrated 1/AimPxPerDegP)
    int   snapTrack     = 1;      // AimCtrlSnapTrack: 1 = stream + pending on moving axes, 0 = pure snap-hold
    // --- v89 press-snap (AimVelLaw 1..3 press edge): linear inverse x SnapFrac, cap, hold ----
    float snapFrac      = 0.75f;  // AimSnapFrac: fraction of the error the press stroke aims to close
    int   snapCap       = 100;    // AimSnapCap: max raw counts in one press snap stroke per axis (20..200)
    float snapHoldMs    = 80.0f;  // AimSnapHoldMs: per-axis snap-hold timeout (ms, 20..150)
    float headUp        = 0.1f;   // AimHeadUp: metres added to the head-bone Y before bearing (0 = raw bone)
    int   headFilt      = 0;      // AimHeadFilt: 1 = CV-Kalman head filter + bearing rate for law 3; 0 = raw bearing (v77)
    int   fireVk        = 1;      // AimFireVk: shot logging key (GetAsyncKeyState VK; default 1 = LMB, 0 = off)
    // --- v40 kernel stream controller (AimCtrlVar=3, hot-reloaded) -----------
    float kernGainY     = 0.105f; // AimCtrlGainY: yaw deg per count prior (FRB-ON streaming; adapted live)
    float kernGainP     = 0.06f;  // AimCtrlGainP: pitch deg per count prior (adapted live)
    float kernLeadMs    = 0.0f;   // AimCtrlKernLeadMs: aim lead override (0 = kernel mean, unbiased)
    // --- v42 velocity law (mode 5, overrides AimCtrlVar when > 0) -------------
    int   velLaw        = 0;      // AimVelLaw: 0 = off (AimCtrlVar), 1 = balanced kp 8.5, 2 = fast kp 9.8, 3 = robust kp 7.5, 4 = v43 pending-queue P/I (lead + ledger + gain learning)
    float aimLeadMs     = 0.0f;   // AimLeadMs: law-5 ballistic lead horizon (ms); 0 = direct pointing
    float aimBoomLagMs  = 16.0f;  // AimBoomLagMs: law-5 camera-boom lag alignment (ms, clamp 0..40)
    // --- v47 gated velocity-law tuning (all no-op at defaults) ----------------
    int   predMs        = 0;      // AimPredMs: velocity-law lead horizon (ms); 0 = today's behaviour (lead 0)
    float hyst          = 0.0f;   // AimHyst: opposite-stroke hysteresis (deg added to dead); 0 = off
    float rateDead      = 1.5f;   // AimRateDead: velocity-law rate deadband (deg/s); 1.5 = today's value
    // --- v48 gated velocity-law gains/gate (no-op at defaults) ----------------
    float velKp         = 0.0f;   // AimVelKp: 0 = VelPresetKp(velLaw); > 0 overrides kp for velY/velP (input clamp 1..30)
    float velKi         = 60.0f;  // AimVelKi: velocity-law integral gain (clamp 0..500); 60 = today's ki
    float velGateMs     = 83.0f;  // AimVelGateMs: velocity-law motion gate (ms, clamp 10..500); 83 = today's gateSec
    // --- v49 gated velocity-law pending ledger (no-op at defaults) ----------
    int   velPend       = 0;      // AimVelPend: law 3 Vel acts on r = ep - pend (1 = on); 0 = off (v48 behaviour)
    // --- v50 gated velocity-law large-error boost (no-op at default) --------
    float velKpBig      = 0.0f;   // AimVelKpBig: kpEff = kp*(1 + kpBig*s), s=clamp((|e|-2.5)/(6-2.5),0,1); 0 = off
    // --- v52 gated velocity-law pacing (no-op at default) -------------------
    int   velPace       = 0;      // AimVelPace: 1 = cap |counts| sent in any trailing look tick to 20 (linear gain region); 0 = off
    // --- v73/v75 gated velocity-law slew boost (20 = v52 behaviour) ---------
    int   velSlewMax    = 20;     // AimVelSlewMax: law-3 PaceRing cap counts per look tick (clamp 20..100); 20 = linear cap
    // --- mode 5 input plumbing (optional ini keys, sane defaults) -----------
    char  adbExe[260] = "C:/Program Files/BlueStacks_msi5/HD-Adb.exe";
    char  serial[64]  = "";
    char  dev[64]     = "/dev/input/event4";
    int   devX        = 32767;  // ABS_MT_POSITION_X max (getevent -pl)
    int   devY        = 32767;  // ABS_MT_POSITION_Y max
};

inline uint64_t FileStamp(const char* path) {
    WIN32_FILE_ATTRIBUTE_DATA fa{};
    if (!path || !path[0] || !GetFileAttributesExA(path, GetFileExInfoStandard, &fa)) return 0;
    return ((uint64_t)fa.ftLastWriteTime.dwHighDateTime << 32) | (uint64_t)fa.ftLastWriteTime.dwLowDateTime;
}

inline Cfg& Get() { static Cfg c = []() { Cfg x; x.mode = 5; x.dryRun = 0; x.keyVk = 1; x.toggle = 0; x.inputHz = 240; x.ctrlVar = 4; x.ctrlLeadMs = 39.0f; x.ctrlDead = 0.12f; x.ctrlExpireMs = 150.0f; x.ctrlStallMs = 60.0f; x.ctrlMaxYaw = 12; x.ctrlMaxPitch = 12; x.ctrlLeadAdapt = 0.0f; x.ctrlLeadMaxMs = 90.0f; x.kp = 0.6f; x.kd = 0.12f; x.kernGainY = 0.105f; x.kernGainP = 0.06f; x.kernLeadMs = 0.0f; x.velLaw = 0; x.headFilt = 0; x.predMs = 35.0f; x.rateDead = 1.5f; x.hyst = 0.0f; x.velKp = 16.0f; x.velKi = 0.0f; x.velGateMs = 83.0f; x.velPend = 0; x.velPace = 1; x.velSlewMax = 70; x.snapFrac = 0.75f; x.snapCap = 100; x.snapHoldMs = 80.0f; x.headUp = 0.1f; x.fovDeg = 8.0f; x.maxDistM = 120.0f; x.ignoreDead = 1; x.ignoreTeam = 1; x.requireVisible = 1; x.bone = 0; x.pxPerDeg = 10.77f; x.pxPerDegP = 16.5f; x.dirX = 1; x.dirY = 1; x.calib = 0; x.calibVer = 0; x.latTicks = 2; x.sensCal = 0.0f; x.ratioCal = 0.0f; x.trace = 0; x.fireVk = 1; x.aimLeadMs = 0.0f; x.aimBoomLagMs = 16.0f; x.writeSyncCopy = 0; x.killInputCheck = 0; x.countBump = 0; x.touchServo = 0; x.strokeProbe = 0; x.winShadow = 0; x.inputShadow = 0; x.inputDrive = 0; return x; }(); return c; }

} // namespace aimx

