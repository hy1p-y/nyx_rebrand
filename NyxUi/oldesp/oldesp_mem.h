#pragma once
// ============================================================================
// NyxUi :: old Nyx panel guest-memory reader + VMM (BstkVMM) attach layer
//
// WHAT THIS IS
//   The whole guest-memory reader of the old panel, compiled verbatim from
//   ESP\ESP LINES\Complementos.h (+ Offset.hpp, Unity.hh, write_audit.h) together
//   with the BstkVMM.dll attach code from the old main.h (FindPvmZ, transient
//   MinHook capture of pVM, InitializeZ). The old headers define non-inline
//   globals, so they are compiled in exactly ONE TU: oldesp_mem.cpp.
//   Every other TU (nyx_esp.cpp / the old ESP frame block) includes THIS header.
//
// BOOT (old InjectADB order, ADB/il2cpp map parsing stripped - that is the frame's job):
//   bool ok = NyxOldEsp_Init();
//     -> GetModuleHandleA("BstkVMM.dll") + GetProcAddress("PGMPhysRead")
//     -> MinHook on PGMPhysRead + PGMPhysSimpleWriteGCPhys, wait <=3000 ms for the
//        first VMM call to capture vmPtr, remove + uninitialize MinHook
//     -> fallback: FindPvmZ (scan own committed private memory for UVM magic 0x19700823,
//        validate VMMGetCpuById(pVM,0)!=0)
//     -> resolve VMMGetCpuById / PGMPhysGCPtr2GCPhys / PGMPhysSimpleWriteGCPhys /
//        PGMPhysReadGCPtr into ogCPU/ogCast/ogWrite/ogReadGCPtr/ogPhysRead
//     -> InitializeZ(vmPtr)  (sets pVMAddr + cpuAddr, clears the VA->phys caches)
//   The caller must still set Il2Cpp (guest base of libil2cpp) - see extern below -
//   before GetWorldMatrix/ConvertZ can resolve anything (GuestProbeGameCr3 validates
//   the game CR3 against the ELF header at Il2Cpp).
// ============================================================================

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <Windows.h>

struct Vector3;
struct Matrix4x4;

// ---------------------------------------------------------------------------
// Boot / state
// ---------------------------------------------------------------------------
bool NyxOldEsp_Init();      // idempotent, callable from any thread; logs via NyxLog
bool NyxOldEsp_Ready();     // true once Init succeeded and the bridge pointers are live

// ---------------------------------------------------------------------------
// Guest reads / writes - identical semantics to the old ReadZ<T> / ReadZStrict<T>
// / WriteZ<T> (page-split at 4 KB, 3 attempts, invalidate on miss, stale-phys
// fallback only when strict == false; 4-byte guest pointers on the 32-bit guest).
// ---------------------------------------------------------------------------
bool NyxOldEsp_Read(uintptr_t address, void* out, size_t len, bool strict = false);
bool NyxOldEsp_ReadPtr(uintptr_t address, uintptr_t& out, bool strict = false);
bool NyxOldEsp_Write(uintptr_t address, const void* data, size_t len);

template <typename T>
inline bool NyxOldEsp_ReadT(uintptr_t address, T& data, bool strict = false) {
    return NyxOldEsp_Read(address, &data, sizeof(T), strict);
}
template <typename T>
inline bool NyxOldEsp_WriteT(uintptr_t address, const T& value) {
    return NyxOldEsp_Write(address, &value, sizeof(T));
}
template <typename T>
inline bool NyxOldEsp_WriteVerify(uintptr_t address, const T& value) {
    if (!NyxOldEsp_Write(address, &value, sizeof(T))) return false;
    T back{};
    if (!NyxOldEsp_Read(address, &back, sizeof(T), false)) return false;
    return std::memcmp(&back, &value, sizeof(T)) == 0;
}

// ---------------------------------------------------------------------------
// Old reader functions, compiled verbatim from oldesp/Complementos.h
// ---------------------------------------------------------------------------
bool ConvertZ(uintptr_t address, uintptr_t& phys);
void InitializeZ(void* pVM);
void ResetGuestMemoryZ(uintptr_t newIl2Cpp);
bool CacheZLastLookup(uintptr_t address, uintptr_t& phys);

std::string ReadStringZ(uintptr_t address, int size, bool unicode);
std::string ReadStringZ2(uintptr_t address, int size, bool unicode);

bool GetWorldMatrix(uintptr_t managedTransform, float M[4][4]);
bool GetPosition(uintptr_t transform, Vector3& pos);
bool GetNodePosition(uintptr_t nodeTransform, Vector3& result);
uintptr_t CachedCameraNat();
void WMTrace(uintptr_t tv);
HWND FindHDPlayerWindow(HWND parent);
std::string uInt_StringsZ(uintptr_t value);

// The old Complementos.h defines these `static` / `inline`, so they have no external symbol
// (MSVC drops unused inline bodies and `static` is TU-local). Exported wrappers:
bool NyxOldEsp_ClassNameCached(uintptr_t klass, char* out, size_t cap);
bool NyxOldEsp_GetViewProjection(uintptr_t camnat, float vp[16], float* viewOut = nullptr);
bool NyxOldEsp_ReadVP64(uintptr_t camNat, float m[16]);
HWND NyxOldEsp_FindBlueStacksWindow();
bool NyxOldEsp_BluestacksMiddlePos(POINT& middlePos);
bool NyxOldEsp_BluestacksTopCenterPos(POINT& topCenterPos);

// Low-level bridge (verbatim old helpers; take the gVmmCallMutex where the old code did)
int zHookRead(void* pVM, uintptr_t GCPhys, void* pvBuf, size_t cbRead);
int zHookWrite(void* pVM, uintptr_t GCPhys, void* pvBuf, size_t cbRead);
void* CPU(void* pVM, int cpuId);
int Cast(void* pVCpu, uintptr_t address, uintptr_t* physAddress);

// ---------------------------------------------------------------------------
// Guest layout helpers (old Complementos.h inline helpers -> exported wrappers,
// they read the internal gGameWalkMode detected by the CR3 probe)
// ---------------------------------------------------------------------------
bool NyxOldEsp_Is32();
uintptr_t NyxOldEsp_G32(uintptr_t v64, uintptr_t v32);
uintptr_t NyxOldEsp_KlassNameOff();
uintptr_t NyxOldEsp_KlassParentOff();
uintptr_t NyxOldEsp_StrLenOff();
uintptr_t NyxOldEsp_StrCharsOff();
uintptr_t NyxOldEsp_ArrLenOff();
uintptr_t NyxOldEsp_ArrDataOff();
uintptr_t NyxOldEsp_DictEntriesOff();
uintptr_t NyxOldEsp_DictCountOff();
uintptr_t NyxOldEsp_DictEntryStride();
uintptr_t NyxOldEsp_DictEntryKeyOff();
uintptr_t NyxOldEsp_DictEntryValOff();
uintptr_t NyxOldEsp_CachedPtrOff();

// ---------------------------------------------------------------------------
// Globals defined in oldesp_mem.cpp (old Complementos.h / Offset.hpp)
// ---------------------------------------------------------------------------
extern void* vmPtr;         // pVM captured from BstkVMM (UVM object)
extern void* pVMAddr;       // set by InitializeZ (= vmPtr)
extern void* cpuAddr;       // VMMGetCpuById(pVM, 0)
extern void* pVM;
extern uintptr_t Il2Cpp;    // guest base of libil2cpp; the frame sets this
extern bool setup_done;     // (old main.h global, defined here as false; frame owns it)

// Offset.hpp values (runtime-overridable via offsets.ini / FF_LoadOffsetOverrides)
extern uintptr_t InitBase, StaticClass, MatchStatus, LocalPlayer, DictionaryEntities;
extern uintptr_t Player_IsDead, Player_Name, Player_Data, Player_ShadowBase, XPose;
extern uintptr_t AvatarManager, Avatar, Avatar_IsVisible, Avatar_Data, Avatar_Data_IsTeam, CurrentMatch;
extern uintptr_t HeadCollider, AimLockCollider, AimTargetColliderRef;
extern uintptr_t sAim1, sAim2, sAim3, sAim4;
extern uintptr_t Player_IsAuxAiming, Player_ColliderList, Player_AllColliders;
extern uintptr_t FollowCamera, Camera, AimRotation, Player_AimRotation;
extern uintptr_t Player_CallSetAimRotationCount, Player_ControlHandler;
extern uintptr_t CH_RotateInputCheck, CH_RecordTouchInfo, MainCameraTransform;
extern uintptr_t Weapon, WeaponData, WeaponRecoil, ViewMatrix, NatCamView, ProjectionMatrix;
extern uintptr_t FovY, FlipZ;
extern uintptr_t NatHierarchy, NatIndex, NatList, NatInds, NatParent;
extern uintptr_t Diamantes, Oro, fastreviveZ, Player_FireCheckBool, Player_FireCheckUint;

// NPC bone offsets (oldesp/Bones.hpp)
extern uintptr_t Head, Root, Neck, Hip;
extern uintptr_t RightShoulder, LeftShoulder, RightElbow, LeftElbow, RightWrist, LeftWrist;
extern uintptr_t RightFoot, LeftFoot;
