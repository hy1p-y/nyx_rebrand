#pragma once
// Host-input aim (old Nyx Panel AIM+ mode 5, Interception mouse strokes).
// Reads host-side GameState + entity table only; never writes guest or client memory.
// The aim correction is delivered as relative host mouse strokes through Interception,
// so the game rotates the camera through its own normal input path.
#include <windows.h>
#include <cstdint>

struct NyxAimReadOnlyStatus {
    int      phase        = 0;  // 0 off, 1 ready/key up, 2 no game state, 3 no target, 4 tracking, 5 calibrating
    uint32_t targetId     = 0;  // entity +0x28 id
    uintptr_t target      = 0;
    float    angleDeg     = 0.0f;
    float    distM        = 0.0f;
    int      candidates   = 0;
    int      scanned      = 0;
    int      calibrated   = 0;
    int      lookActive   = 0;
    int      keyHeld      = 0;
    unsigned long long strokes = 0; // successful host mouse strokes sent
    unsigned long long writes  = 0; // guest memory writes (always 0)
};

// Call once per frame from the overlay thread. Wakes/starts the aim thread and publishes
// the current UI toggle + hold keybind.
void NyxAimReadOnly_Tick(HMODULE client, bool enabled, int keyVk);
const NyxAimReadOnlyStatus& NyxAimReadOnly_GetStatus();
