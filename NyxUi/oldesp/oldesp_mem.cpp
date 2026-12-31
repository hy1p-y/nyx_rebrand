// ============================================================================
// NyxUi :: old Nyx panel guest-memory reader + VMM (BstkVMM) attach layer
//
// Single TU that compiles the old panel's reader VERBATIM:
//   oldesp/Offset.hpp      - offsets (Il2Cpp, Player_*, Nat*, ...) + MatchStatusEnum
//   oldesp/Unity.hh        - Vector2/3, Vector4, Quaternion, Matrix4x4, WorldToScreen
//   oldesp/Bones.hpp       - 32-bit v7a player bone offsets
//   oldesp/Complementos.h  - pVMAddr/zHookRead/ConvertZ/GuestWalk/ReadZ/ReadZStrict/
//                            ReadStringZ2/ClassNameCached/InitializeZ/ResetGuestMemoryZ/
//                            GetWorldMatrix/WriteZ/... (1023 lines)
//   oldesp/write_audit.h   - write accounting, included by Complementos.h itself
//
// plus the BstkVMM attach extracted from the old main.h:
//   FindPvmZ (UVM magic scan)                     - verbatim
//   HookedPGMPhysWriteZ + gOrigPhysWriteZ         - verbatim
//   InjectADB's VMM bring-up (lines ~656-739)     - verbatim, minus the ADB/maps part
//
// The old headers define non-inline globals, so ONLY this TU may include them.
// Everyone else uses oldesp/oldesp_mem.h.
// ============================================================================

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include <Windows.h>
#include <d3d11.h>

#include "imgui.h"          // ImVec2 / ImVec4 / IM_COL32 used by Complementos.h + Unity.hh

// NyxUi logger (defined in nyx_esp.cpp / nyx_overlay.cpp). The old code calls FFLog(...)
// everywhere, so the shim maps it onto our logger.
extern void NyxLog(const char* fmt, ...);
#define FFLog NyxLog

#include "oldesp/Offset.hpp"
// nyx_esp.cpp already includes oldesp/Unity.hh and Unity.hh defines two NON-inline free
// functions (WorldToScreen / WorldToScreenImVec2). Including it here unmodified would emit
// the same external symbols a second time -> LNK2005 when the NyxUi DLL is linked.
// Rename them in THIS TU only; the types (Vector2/3/4, Quaternion, Matrix4x4) stay the exact
// oldesp headers, so there is no layout/ODR difference for the frame TU.
#define WorldToScreen       NyxOldEsp_tu_WorldToScreen
#define WorldToScreenImVec2 NyxOldEsp_tu_WorldToScreenImVec2
#include "oldesp/Unity.hh"
#undef WorldToScreen
#undef WorldToScreenImVec2
#include "oldesp/Bones.hpp"
#include "oldesp/Complementos.h"

#include "oldesp/MinHook/include/MinHook.h"
#include "oldesp/oldesp_mem.h"

// old main.h global kept for frame compatibility (old main.h: `bool setup_done = false;`)
bool setup_done = false;

// ---------------------------------------------------------------------------
// VMM attach code from the old main.h (verbatim).
// ---------------------------------------------------------------------------
// v171z: reference delivery (AotBst.dll) -- NO inline hook / code patch inside BstkVMM.
// AotBst.dll (Paraxit's bridge, PE exports CPU/Cast/InternalRead/InternalWrite) is four
// one-line `jmp [ptr]` trampolines to BstkVMM's PGMPhysRead / PGMPhysGCPtr2GCPhys /
// PGMPhysSimpleWriteGCPhys / VMMGetCpuById; it resolves them with GetProcAddress and
// CALLS them. Nothing in BstkVMM is modified, so there is nothing to "unhook" on exit.
// The pVM argument is taken from the UVM object: VMR3GetVM(pUVM) is just
//   magic 0x19700823 @ [pUVM] ? *(u64*)(pUVM+8) : 0
// so we scan this process's own committed private memory once for that magic and
// validate the hit with cCpus=pVM+0x38 in [1,64] and VMMGetCpuById(pVM,0)!=0
// (live-verified 2026-12-25 on HD-Player 5.14: exactly one valid UVM, cCpus=8).
static void* FindPvmZ(HMODULE vmm)
{
    typedef void* (*GetCpuByIdFn)(void*, unsigned);
    auto getCpu = (GetCpuByIdFn)GetProcAddress(vmm, "VMMGetCpuById");
    if (!getCpu) return nullptr;
    const uint32_t kUvmMagic = 0x19700823u;
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t a = (uintptr_t)si.lpMinimumApplicationAddress;
    const uintptr_t end = (uintptr_t)si.lpMaximumApplicationAddress;
    if (a < 0x10000) a = 0x10000;
    MEMORY_BASIC_INFORMATION mbi;
    while (a < end && VirtualQuery((void*)a, &mbi, sizeof(mbi)) == sizeof(mbi)) {
        const uintptr_t b = (uintptr_t)mbi.BaseAddress;
        const size_t sz = mbi.RegionSize;
        if (!sz) break;
        const DWORD prot = mbi.Protect & 0xFF;
        const bool readable = prot == PAGE_READONLY || prot == PAGE_READWRITE || prot == PAGE_WRITECOPY ||
                              prot == PAGE_EXECUTE_READ || prot == PAGE_EXECUTE_READWRITE || prot == PAGE_EXECUTE_WRITECOPY;
        if (mbi.State == MEM_COMMIT && mbi.Type == MEM_PRIVATE && readable && !(mbi.Protect & PAGE_GUARD)) {
            const uint8_t* p = (const uint8_t*)b;
            __try {
                for (size_t off = 0; off + 16 <= sz; off += 8) {
                    if (*(const uint32_t*)(p + off) != kUvmMagic) continue;
                    void* pVM = *(void* const*)(p + off + 8);
                    if (!pVM || ((uintptr_t)pVM & 7)) continue;
                    __try {
                        const unsigned ncpu = *(const uint32_t*)((const uint8_t*)pVM + 0x38);
                        if (ncpu >= 1 && ncpu <= 64 && getCpu(pVM, 0) != nullptr) return pVM;
                    } __except (EXCEPTION_EXECUTE_HANDLER) {}
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
        a = b + sz;
    }
    return nullptr;
}

static PGMPhysSimpleWriteGCPhysFunc gOrigPhysWriteZ = nullptr;
static int __cdecl HookedPGMPhysWriteZ(void* pVM, uintptr_t GCPhys, void* pvBuf, size_t cbWrite) {
    if (!vmPtr) vmPtr = pVM;
    return gOrigPhysWriteZ(pVM, GCPhys, pvBuf, cbWrite);
}

// ---------------------------------------------------------------------------
// bool NyxOldEsp_Init()
// The VMM bring-up of the old InjectADB() (main.h lines ~656-739), with the ADB /
// libil2cpp maps part removed (that belongs to the frame). Idempotent, thread-safe.
// ---------------------------------------------------------------------------
static std::mutex gNyxOldEspInitMutex;
static std::atomic<bool> gNyxOldEspReady{ false };

bool NyxOldEsp_Ready()
{
    return gNyxOldEspReady.load(std::memory_order_acquire) &&
           vmPtr != nullptr && pVMAddr != nullptr && ogPhysRead != nullptr;
}

bool NyxOldEsp_Init()
{
    std::lock_guard<std::mutex> initLock(gNyxOldEspInitMutex);
    if (NyxOldEsp_Ready()) return true;

    auto vmm = GetModuleHandleA("BstkVMM.dll");
    if (vmm == nullptr) { FFLog("oldesp: BstkVMM.dll missing"); return false; }

    auto readFunc = (PGMPhysReadFunc)GetProcAddress(vmm, "PGMPhysRead");
    if (readFunc == nullptr) { FFLog("oldesp: BstkVMM!PGMPhysRead missing"); return false; }

    // v171ad: reference bridge parity (AotBst.dll, decomp FUN_1800010c0): MinHook is
    // installed on BOTH BstkVMM!PGMPhysRead and BstkVMM!PGMPhysSimpleWriteGCPhys, and the
    // first call of either captures pVM (minhook detour: if (pVM_global==0) pVM_global=rcx;
    // jmp trampoline). Reference polls <=3000 ms, then disables both hooks. We additionally
    // remove + uninitialize MinHook so the VMM image and trampoline memory are restored, then
    // point ogPhysRead/ogWrite back at the plain functions (never at freed trampolines).
    // FindPvmZ (UVM magic scan) stays only as the timeout fallback.
    if (vmPtr == nullptr) {
        auto writeFunc = (PGMPhysSimpleWriteGCPhysFunc)GetProcAddress(vmm, "PGMPhysSimpleWriteGCPhys");
        bool readHooked = false, writeHooked = false;
        ogPhysRead = readFunc;
        if (writeFunc) ogWrite = writeFunc;
        MH_STATUS mhInit = MH_Initialize();
        bool mhReady = (mhInit == MH_OK || mhInit == MH_ERROR_ALREADY_INITIALIZED);
        if (mhReady) {
            if (MH_CreateHook((LPVOID)readFunc, HookedPGMPhysRead, (LPVOID*)&ogPhysRead) != MH_OK) {
                FFLog("oldesp: MH_CreateHook(read) failed");
                ogPhysRead = readFunc;
            }
            else if (MH_EnableHook((LPVOID)readFunc) != MH_OK) {
                FFLog("oldesp: MH_EnableHook(read) failed");
                MH_RemoveHook((LPVOID)readFunc);
                ogPhysRead = readFunc;
            }
            else {
                readHooked = true;
            }
            if (writeFunc) {
                if (MH_CreateHook((LPVOID)writeFunc, (LPVOID)HookedPGMPhysWriteZ, (LPVOID*)&gOrigPhysWriteZ) != MH_OK) {
                    FFLog("oldesp: MH_CreateHook(write) failed");
                    gOrigPhysWriteZ = writeFunc;
                }
                else if (MH_EnableHook((LPVOID)writeFunc) != MH_OK) {
                    FFLog("oldesp: MH_EnableHook(write) failed");
                    MH_RemoveHook((LPVOID)writeFunc);
                    gOrigPhysWriteZ = writeFunc;
                }
                else {
                    writeHooked = true;
                }
            }
        }
        else {
            FFLog("oldesp: MH_Initialize failed");
        }
        if (readHooked || writeHooked) {
            DWORD t0 = GetTickCount();
            while (vmPtr == nullptr && GetTickCount() - t0 < 3000) Sleep(1);
            if (readHooked) { MH_DisableHook((LPVOID)readFunc); MH_RemoveHook((LPVOID)readFunc); }
            if (writeHooked) { MH_DisableHook((LPVOID)writeFunc); MH_RemoveHook((LPVOID)writeFunc); }
            if (vmPtr) FFLog("oldesp: vmPtr=%p captured by transient read+write hook (<=3000 ms), hooks removed", vmPtr);
        }
        if (mhReady) MH_Uninitialize();
        ogPhysRead = readFunc;
        if (writeFunc) ogWrite = writeFunc;
        gOrigPhysWriteZ = writeFunc;
        if (vmPtr == nullptr) {
            DWORD t0 = GetTickCount();
            vmPtr = FindPvmZ(vmm);
            FFLog("oldesp: vmPtr=%p (UVM scan fallback, no hook) in %ums", vmPtr, GetTickCount() - t0);
            if (vmPtr == nullptr) { FFLog("oldesp: vmPtr lookup failed"); return false; }
        }
    }
    if (ogPhysRead == nullptr) ogPhysRead = readFunc;

    ogCPU = (VMMGetCpuByIdFunc)GetProcAddress(vmm, "VMMGetCpuById");
    if (ogCPU == nullptr) { FFLog("oldesp: VMMGetCpuById missing"); return false; }

    ogCast = (PGMPhysGCPtr2GCPhysFunc)GetProcAddress(vmm, "PGMPhysGCPtr2GCPhys");
    if (ogCast == nullptr) { FFLog("oldesp: PGMPhysGCPtr2GCPhys missing"); return false; }

    ogWrite = (PGMPhysSimpleWriteGCPhysFunc)GetProcAddress(vmm, "PGMPhysSimpleWriteGCPhys");
    if (ogWrite == nullptr) { FFLog("oldesp: PGMPhysSimpleWriteGCPhys missing"); return false; }

    ogReadGCPtr = (PGMPhysReadGCPtrFunc)GetProcAddress(vmm, "PGMPhysReadGCPtr");
    FFLog("oldesp: PGMPhysReadGCPtr=%p", ogReadGCPtr);

    InitializeZ(vmPtr);
    FFLog("oldesp: InitializeZ vm=%p cpu=%p", pVMAddr, cpuAddr);

    gNyxOldEspReady.store(true, std::memory_order_release);
    return pVMAddr != nullptr;
}

// ---------------------------------------------------------------------------
// Public wrappers for callers outside this TU (old templates are TU-local because
// Complementos.h cannot be included twice - it defines non-inline globals).
// ---------------------------------------------------------------------------
bool NyxOldEsp_Read(uintptr_t address, void* out, size_t len, bool strict)
{
    if (!out || !len) return false;
    // Same body as ReadRawZ<T> / ReadRawStrictZ<T> in Complementos.h, generalised from
    // a fixed sizeof(T) to len bytes:
    //   3 attempts: page-split chunk read (GuestReadChunks) or the (disabled) GCPtr path;
    //   on the first miss invalidate the translated page.
    //   Non-strict keeps the old stale-phys fallback; strict does not.
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (GuestReadChunks(address, out, len)) return true;
        if (zHookReadGCPtr(pVMAddr, address, out, len) == 0) { ++gRzGcOk; return true; }
        if (attempt == 0) InvalidateGuestPage(address);
    }
    if (!strict) {
        uintptr_t lastPhys = 0;
        if (CacheZLastLookup(address, lastPhys) && zHookRead(pVMAddr, lastPhys, out, len) == 0) {
            ++gRzStale;
            static int staleLogs = 0;
            if (staleLogs < 8) { ++staleLogs; FFLog("ReadZ stale-phys hit addr=%llX", (unsigned long long)address); }
            return true;
        }
    }
    return false;
}

bool NyxOldEsp_ReadPtr(uintptr_t address, uintptr_t& out, bool strict)
{
    // exact old ReadZ<uintptr_t> / ReadZStrict<uintptr_t>: 4-byte pointer on the 32-bit guest
    if (strict) return ReadZStrict<uintptr_t>(address, out);
    return ReadZ<uintptr_t>(address, out);
}

bool NyxOldEsp_Write(uintptr_t address, const void* data, size_t len)
{
    if (!data || !len) return false;
    // Same shape as WriteZ<T> in Complementos.h: ConvertZ first, then the VMM write under
    // vmWriteMutex, counted through waudit (total == writes that reached the hook).
    uintptr_t physAddress = 0;
    if (!ConvertZ(address, physAddress)) {
        static int convFail = 0;
        if (++convFail <= 8) FFLog("WriteZ convert FAIL addr=%llX n=%d", (unsigned long long)address, convFail);
        return false;
    }
    std::lock_guard<std::mutex> g(vmWriteMutex);
    waudit::BumpTotal();
    int rc = zHookWrite(pVMAddr, physAddress, (void*)data, len);
    if (rc != 0) {
        static int wrFail = 0;
        if (++wrFail <= 8) FFLog("WriteZ hook FAIL addr=%llX rc=%d n=%d", (unsigned long long)address, rc, wrFail);
        return false;
    }
    return true;
}

bool NyxOldEsp_Is32()                { return GuestIs32(); }
uintptr_t NyxOldEsp_G32(uintptr_t v64, uintptr_t v32) { return G32(v64, v32); }
uintptr_t NyxOldEsp_KlassNameOff()   { return KlassNameOff(); }
uintptr_t NyxOldEsp_KlassParentOff() { return KlassParentOff(); }
uintptr_t NyxOldEsp_StrLenOff()      { return StrLenOff(); }
uintptr_t NyxOldEsp_StrCharsOff()    { return StrCharsOff(); }
uintptr_t NyxOldEsp_ArrLenOff()      { return ArrLenOff(); }
uintptr_t NyxOldEsp_ArrDataOff()     { return ArrDataOff(); }
uintptr_t NyxOldEsp_DictEntriesOff() { return DictEntriesOff(); }
uintptr_t NyxOldEsp_DictCountOff()   { return DictCountOff(); }
uintptr_t NyxOldEsp_DictEntryStride(){ return DictEntryStride(); }
uintptr_t NyxOldEsp_DictEntryKeyOff(){ return DictEntryKeyOff(); }
uintptr_t NyxOldEsp_DictEntryValOff(){ return DictEntryValOff(); }
uintptr_t NyxOldEsp_CachedPtrOff()   { return CachedPtrOff(); }

// Exported wrappers for old Complementos.h functions that are `static` (ClassNameCached) or
// `inline` (GetViewProjectionFromCamNat / NyxReadVP64 / FindBlueStacksWindowZ /
// GetBluestacks*Pos): an inline body that this TU never calls is not emitted at /O2, and a
// `static` one has internal linkage, so a caller in another TU cannot link to them directly.
bool NyxOldEsp_ClassNameCached(uintptr_t klass, char* out, size_t cap)
{
    return ClassNameCached(klass, out, cap);
}

bool NyxOldEsp_GetViewProjection(uintptr_t camnat, float vp[16], float* viewOut)
{
    static_assert(sizeof(Matrix4x4) == 16 * sizeof(float), "old Matrix4x4 must stay 16 floats");
    if (!vp) return false;
    Matrix4x4 m{};
    if (!GetViewProjectionFromCamNat(camnat, m, viewOut)) return false;
    memcpy(vp, &m, sizeof(vp[0]) * 16);
    return true;
}

bool NyxOldEsp_ReadVP64(uintptr_t camNat, float m[16])
{
    return NyxReadVP64(camNat, m);
}

HWND NyxOldEsp_FindBlueStacksWindow()
{
    return FindBlueStacksWindowZ();
}

bool NyxOldEsp_BluestacksMiddlePos(POINT& middlePos)
{
    return GetBluestacksMiddlePos(middlePos);
}

bool NyxOldEsp_BluestacksTopCenterPos(POINT& topCenterPos)
{
    return GetBluestacksTopCenterPos(topCenterPos);
}
