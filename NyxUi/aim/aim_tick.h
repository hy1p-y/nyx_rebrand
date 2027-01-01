#pragma once
// Minimal tick-clock shim for the ported mode-5 controller (host GameState build).
// The old panel fed TickClock from a ~1 kHz quat sampler; here there is no guest quat
// readback, so the controller default period is kept and the PLL logs remain harmless.
#include <atomic>
#include <mutex>
#include <cstdint>
#include <Windows.h>
#include "aim_ctrl.h"

namespace aimx {

inline std::mutex             g_tickMu;
inline aimctrl::TickClock     g_tickClk;
inline std::atomic<uintptr_t> g_tickLp{0};
inline std::atomic<bool>      g_tickLive{false};
inline std::atomic<bool>      g_tpOn{false};
inline std::atomic<bool>      g_spOn{false};
inline std::atomic<bool>      g_ipOn{false};

inline uint64_t NowUs() {
    static const uint64_t freq = []() {
        LARGE_INTEGER f{}; QueryPerformanceFrequency(&f);
        return (uint64_t)(f.QuadPart > 0 ? f.QuadPart : 1);
    }();
    LARGE_INTEGER c{}; QueryPerformanceCounter(&c);
    return (uint64_t)((double)c.QuadPart * 1000000.0 / (double)freq);
}

inline void tclkReset() {
    std::lock_guard<std::mutex> lk(g_tickMu);
    g_tickClk.Reset();
}

} // namespace aimx
