#include <cstdint>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <Windows.h>

uintptr_t Il2Cpp = 0x0;
inline bool FFTestMode = false;  // dev only: skips the seller KeyAuth login
// Free Fire 1.135.1 armeabi-v7a (32-bit IL2CPP, metadata v31): 4-byte guest pointers.
// Every value below was measured from the decrypted in-memory field-offset table of the
// 32-bit build (v7a_fields_dump.txt, scratch) and mapped by the 1.135.1 metadata field
// names. The arm64 value each one replaces is in the trailing comment.
// NOTE: BlueStacks 5.14 Nougat32 + FF 1.135.1 armeabi-v7a is the target guest now.
uintptr_t InitBase = 0xA150120;       // OB56 1.135.1 Paraxit blob[0]; silent-aim root RVA, same slot
uintptr_t StaticClass = 0x5C;         // Il2CppClass.static_fields (Paraxit blob[2])
uintptr_t MatchStatus = 0x8C;         // Paraxit blob[5]
uintptr_t LocalPlayer = 0x94;         // HGLGCJPLLHH.LNFBEPBFNDM : COW.GamePlay.Player (arm64 0xD8)
uintptr_t DictionaryEntities = 0x6C;  // COW.MatchGame.m_ReplicationEntitis (arm64 0xC8)

//Player
uintptr_t Player_IsDead = 0x50;         // AttackableEntity.AEPALDBECFK (arm64 0x7C)
uintptr_t Player_Name = 0x35C;          // Player.ELAEOPJOCGD string (arm64 0x508)
uintptr_t Player_Data = 0x48;           // GCommon.ReplicationEntity.m_PRIDataPool (arm64 0x70)
uintptr_t Player_ShadowBase = 0x1DB8;   // Paraxit blob[20] (arm64 0x1A60, OB55 0x1A60)
uintptr_t XPose = 0x78;                 // Paraxit blob[23] (0x78 in OB55 too)
uintptr_t AvatarManager = 0x544;        // Player.BOMCDKLAAPD : COW.GamePlay.AvatarManager (arm64 0x7F0)
uintptr_t Avatar = 0xA8;                // AvatarManager.HCKAJAKHCNJ : UMA.IUmaAvatar (arm64 0x138)
uintptr_t Avatar_IsVisible = 0x99;      // UMA.Simple.UmaAvatarSimple.IsVisible (arm64 0x109)
uintptr_t Avatar_Data = 0x14;           // UMA.UMAAvatarBase.umaData (arm64 0x28)
uintptr_t Avatar_Data_IsTeam = 0x59;    // UMA.UMAData.isTeammate (arm64 0x81)
uintptr_t CurrentMatch = 0x50;          // COW.MatchGame.m_Match (arm64 0x90)

uintptr_t HeadCollider = 0x0;           // TODO v7a: Player cached Collider (candidates 0x528 / 0x65c / 0x1cb0)
uintptr_t AimLockCollider = 0x54;       // AttackableEntity.<FNIIINLKLND>k__BackingField (arm64 0x80); reads only
uintptr_t AimTargetColliderRef = 0x0;   // unverified - guest-write paths stay disabled

// SPATIAL silent aim write path - unverified; disabled (0).
uintptr_t sAim1 = 0x5CC;  // Paraxit blob[31]
uintptr_t sAim2 = 0xA50;  // Paraxit blob[32] silent slot struct (aim+0xA50)
uintptr_t sAim3 = 0x38;   // Paraxit blob[33]
uintptr_t sAim4 = 0x2C;   // Paraxit blob[34] slot A +0x2C
uintptr_t Player_IsAuxAiming = 0x0;     // TODO v7a: Player.IsAuxAiming
uintptr_t Player_ColliderList = 0x0;    // stale/unused
uintptr_t Player_AllColliders = 0x0;    // stale/unused

//Camera
uintptr_t FollowCamera = 0x4D4;         // Player.NPIGAIENJIN : COW.GamePlay.FollowCamera (arm64 0x710)
uintptr_t Camera = 0x18;                // Paraxit blob[10]: FollowCamera -> UnityEngine.Camera
uintptr_t AimRotation = 0x141C;         // Player.m_CurrentAimRotation (arm64 0x1C9C), mode 1 legacy
uintptr_t Player_AimRotation = 0x480;   // v173: v7a <FABFBCAOJLP>k__BackingField (arm64 0x68C). v171y had flipped this to OB56's 0x440, which is a 1-byte field on v7a -> quat read zeros -> mode-7 cone anchored on world +Z. 0x480 restored (valid cur in the 11:47 log); ReadAimQuat also keeps 0x141C as fallback.
// COW.GamePlay.Player.CallSetAimRotationCount. SetAimRotation ++ it (local player, not
// catapult/cannon, flag=1); StopFire reads + zeroes it and ships it in the cmd-0x69 packet.
uintptr_t Player_CallSetAimRotationCount = 0x5B0;  // (arm64 0x890)
// Player.CFGCFOJMDMO : GCommon.UserControlHandler (arm64 0x548 via Player.BNADPKBHBPA).
// m_EnableRotateInputCheck: UserControlHandler+0x18 (arm64 0x30); m_EnableRecordTouchInfo +0x48 (arm64 0x90).
uintptr_t Player_ControlHandler = 0x384;
uintptr_t CH_RotateInputCheck = 0x18;
uintptr_t CH_RecordTouchInfo = 0x48;
uintptr_t MainCameraTransform = 0x2C8;  // Player.MainCameraTransform : UnityEngine.Transform (arm64 0x460)

//Weapon
uintptr_t Weapon = 0x474;               // Player.ActiveUISightingWeapon (arm64 0x678)
uintptr_t WeaponData = 0x58;            // Paraxit blob[26]
uintptr_t WeaponRecoil = 0xC;           // Paraxit blob[27]
uintptr_t ViewMatrix = 0xE0;            // OB56 blob[46]: native Camera view*projection 4x4 (NyxReadVP64 reads 64 bytes here)
uintptr_t NatCamView = 0x60;            // v172: v7a native Camera view 4x4 (live-probed 2026-12-24) - GetViewProjectionFromCamNat
uintptr_t ProjectionMatrix = 0xA0;      // v172: v7a native Camera projection 4x4 (live-probed 2026-12-24)
uintptr_t FovY = 60;  // vertical FOV used by the computed view-projection fallback
uintptr_t FlipZ = 1;  // 1 = GL-style -Z camera space (Unity)
inline char FFIniPath[MAX_PATH] = {};

// Native UnityEngine.Transform hierarchy, read by GetWorldMatrix.
// v7a 32-bit layout (probed live 2026-12-24 from the main camera + head transforms):
//   native Transform (m_CachedPtr): +0x1C = TransformHierarchy*, +0x20 = index (int)
//   TransformHierarchy: +0x10 = count, +0x18 = TMatrix* list, +0x54 = parent-index int[]
//   TMatrix: pos(4f), rot quat(4f), scale(4f) = 0x30 bytes (same as arm64).
uintptr_t NatHierarchy = 0x1C;
uintptr_t NatIndex = 0x20;
uintptr_t NatList = 0x18;
uintptr_t NatInds = 0x54;
// v171e: v7a native Transform parent POINTER (nat+0x34). Probed live: the H+0x54 int[] is a
// scene-order list, not a per-transform parent tree (2570-transform scene hierarchy walks
// 595 bogus levels -> 1e111 matrices); the +0x34 chain is 16 deep for a training target and
// agrees with the array when the array happens to work (local head: 43-array vs 10-pointer).
uintptr_t NatParent = 0x34;

//VISUAL (arm64 data globals; not mapped for v7a - disabled)
uintptr_t Diamantes = 0x0;
uintptr_t Oro = 0x0;

//HACK (arm64 data globals; not mapped for v7a - disabled)
uintptr_t fastreviveZ = 0x0;

uintptr_t Player_FireCheckBool = 0x0;  // TODO v7a
uintptr_t Player_FireCheckUint = 0x0;  // TODO v7a

// Definicion del enum para los estados de la partida
enum MatchStatusEnum {
    MATCH_NOT_STARTED = 0,
    MATCH_RUNNING = 1,
    MATCH_PAUSED = 2,
    MATCH_ENDED = 3
};

// Runtime override hook: values can be updated for a new Free Fire build by
// editing offsets.ini next to dllpanel.dll (no rebuild required).
inline void FF_LoadOffsetOverrides(const char* iniPath) {
    struct Ent { const char* k; uintptr_t* v; };
    Ent ents[] = {
        {"Il2Cpp",&Il2Cpp}, {"InitBase",&InitBase}, {"StaticClass",&StaticClass},
        {"MatchStatus",&MatchStatus}, {"LocalPlayer",&LocalPlayer},
        {"DictionaryEntities",&DictionaryEntities}, {"Player_IsDead",&Player_IsDead},
        {"Player_Name",&Player_Name}, {"Player_Data",&Player_Data},
        {"Player_ShadowBase",&Player_ShadowBase}, {"XPose",&XPose},
        {"AvatarManager",&AvatarManager}, {"Avatar",&Avatar},
        {"Avatar_IsVisible",&Avatar_IsVisible}, {"Avatar_Data",&Avatar_Data},
        {"Avatar_Data_IsTeam",&Avatar_Data_IsTeam}, {"CurrentMatch",&CurrentMatch},
        {"HeadCollider",&HeadCollider}, {"AimLockCollider",&AimLockCollider},
        {"AimTargetColliderRef",&AimTargetColliderRef},
        {"sAim1",&sAim1}, {"sAim2",&sAim2}, {"sAim3",&sAim3}, {"sAim4",&sAim4},
        {"FollowCamera",&FollowCamera},
        {"Player_IsAuxAiming",&Player_IsAuxAiming}, {"Player_ColliderList",&Player_ColliderList},
        {"Player_AllColliders",&Player_AllColliders},
        {"Camera",&Camera}, {"AimRotation",&AimRotation}, {"Player_AimRotation",&Player_AimRotation},
        {"Player_CallSetAimRotationCount",&Player_CallSetAimRotationCount},
        {"Player_ControlHandler",&Player_ControlHandler},
        {"CH_RotateInputCheck",&CH_RotateInputCheck}, {"CH_RecordTouchInfo",&CH_RecordTouchInfo},
        {"MainCameraTransform",&MainCameraTransform}, {"Weapon",&Weapon},
        {"WeaponData",&WeaponData}, {"WeaponRecoil",&WeaponRecoil},
        {"ViewMatrix",&ViewMatrix}, {"NatCamView",&NatCamView}, {"ProjectionMatrix",&ProjectionMatrix}, {"FovY",&FovY}, {"FlipZ",&FlipZ},
        {"NatHierarchy",&NatHierarchy}, {"NatIndex",&NatIndex},
        {"NatList",&NatList}, {"NatInds",&NatInds}, {"NatParent",&NatParent},
        {"Diamantes",&Diamantes}, {"Oro",&Oro}, {"fastreviveZ",&fastreviveZ},
        {"Player_FireCheckBool",&Player_FireCheckBool},
        {"Player_FireCheckUint",&Player_FireCheckUint},
    };
    for (auto& e : ents) {
        char def[32] = {};
        sprintf_s(def, "0x%llX", (unsigned long long)*e.v);
        char out[32] = {};
        GetPrivateProfileStringA("offsets", e.k, def, out, sizeof(out), iniPath);
        *e.v = (uintptr_t)_strtoui64(out, nullptr, 0);
    }
}

inline void FF_LoadOffsetsBesideModule(HMODULE mod) {
    char path[MAX_PATH] = {};
    GetModuleFileNameA(mod, path, MAX_PATH);
    char* slash = strrchr(path, '\\');
    if (slash) {
        strcpy_s(slash + 1, (rsize_t)(MAX_PATH - (slash - path) - 1), "offsets.ini");
        // v171al: restore the aim-config ini path. Without it aimx::LoadFromIni never ran and
        // the panel used compiled defaults instead of the ini (AimMode=7, key, FOV).
        strcpy_s(FFIniPath, path);
        FF_LoadOffsetOverrides(path);
        FFTestMode = GetPrivateProfileIntA("dev", "TestMode", 0, path) != 0;
    }
    char env[8] = {};
    if (GetEnvironmentVariableA("FF_TEST_MODE", env, sizeof(env)) && env[0] != '0') FFTestMode = true;
}