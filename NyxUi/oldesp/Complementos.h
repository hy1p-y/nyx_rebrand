#include <type_traits>

ImVec4 colorTop(255, 0, 0, 255);
ImVec4 colorBottom(0, 0, 0, 255);
ImVec4 boxColor(1.f, 1.f, 1.f, 1.0f);
ImVec4 lineColorTeam(0.0f, 1.0f, 0.0f, 1.0f);
ImVec4 lineColorEnemy(1.f, 1.f, 1.f, 1.0f);
ImVec4 nameColor(1.f, 1.f, 1.f, 1.0f);
ImVec4 distanceColor(1.f, 1.f, 1.f, 1.0f);
ImVec4 bonesColor(1.f, 1.f, 1.f, 1.0f);
ImVec4 fovColor(1.0f, 1.0f, 1.0f, 1.0f);
ImVec4 fovColor2(255, 0, 0, 255);
ImVec4 boxColorFilled = ImVec4(1.f, 1.f, 1.f, 1.0f);
ImVec4 healthcolor = ImVec4(0.0f, 1.0f, 0.f, 1.0f); // Verde ne�n de la imagen
ImVec4 lowHealthColor = ImVec4(1.0f, 0.0f, 0.f, 1.0f); // Rojo ne�n de la imagen
static ImVec4 linecolor(1, 0.65f, 0, 1);
static ImVec4 glowcolorfirst(255, 0, 0, 255);
float rgbSpeed = 1.0f;        // Velocidad del Rainbow
float smoothFactor = 0.1f;
int fov = 200;
int fov2 = 100;

static auto lastCleanTime = std::chrono::steady_clock::now();
std::mutex cacheMutex;  // Protecci�n para acceso concurrente al cach�
int entitiesCount = 0;
std::atomic<bool> runningxd2(true);
const size_t MAX_CACHE_SIZE = 11200;  // Tama�o m�ximo del cach� antes de limpieza
int memoryespbyfenix = 6000;
const std::chrono::seconds CACHE_RESET_INTERVAL(1);

std::unordered_map<uintptr_t, uintptr_t> CacheZ;
// Last known physical translation per guest address, used only when the page-table walk
// fails (guest vCPUs busy in other processes): already-resolved mappings stay readable.
// v120d: 20s was long enough to hand back the PREVIOUS match's page (currentMatch/localPlayer
// flapping, ESP rolling on a stale dictionary). A transient miss is a same-frame event, so the
// fallback window is a fraction of a second now.
const std::chrono::milliseconds STALE_PHYS_TTL(500);
std::unordered_map<uintptr_t, std::pair<uintptr_t, std::chrono::steady_clock::time_point>> CacheZLast;

enum class AimKey { RightMouseButton, LeftMouseButton, MiddleMouseButton, ShiftKey, ControlKey, AltKey };
AimKey selectedKey = AimKey::LeftMouseButton;
MatchStatusEnum currentMatchStatus = MATCH_NOT_STARTED;

void* vmPtr = nullptr;

typedef int(__cdecl* PGMPhysReadFunc)(void*, uintptr_t, void*, size_t);
typedef int(__cdecl* PGMPhysSimpleWriteGCPhysFunc)(void*, uintptr_t, void*, size_t);
typedef int(__cdecl* PGMPhysGCPtr2GCPhysFunc)(void*, uintptr_t, uintptr_t*);
typedef void* (__cdecl* VMMGetCpuByIdFunc)(void*, int);

PGMPhysReadFunc ogPhysRead = nullptr;
typedef int(__cdecl* PGMPhysReadGCPtrFunc)(void*, uintptr_t, void*, size_t);
PGMPhysReadGCPtrFunc ogReadGCPtr = nullptr;
extern void* pVMAddr;
extern void* cpuAddr;
VMMGetCpuByIdFunc ogCPU = nullptr;
PGMPhysGCPtr2GCPhysFunc ogCast = nullptr;
PGMPhysSimpleWriteGCPhysFunc ogWrite = nullptr;

size_t WriteCallback(void* contents, size_t size, size_t nmemb, std::string* buffer) {
    buffer->append((char*)contents, size * nmemb);
    return size * nmemb;
}

// v188: HD-Player was crashing (WER: BstkVMM.DLL, access violation inside PGMPhysRead @RVA 0x144930
// and `int3` assertion inside PDMCritSectLeave @RVA 0x12E088; 5 crashes in 30 min of play, the
// "an enemy flashes then everything dies" symptom = emulator process killed). Our reads were
// issued concurrently from the snapshot thread (1 ms), the free-spinning silent worker and the
// render/ESP thread with NO lock (only ConvertZ's walk and WriteZ were locked, and reads never
// took those), while the v185 reference cadence multiplied the call rate. BstkVMM's PGM/PDM
// entry points are not safe to enter concurrently: one VMM call at a time from our threads now.
static std::mutex gVmmCallMutex;
int __cdecl HookedPGMPhysRead(void* pVM, uintptr_t GCPhys, void* pvBuf, size_t cbRead) {
    if (!vmPtr) vmPtr = pVM;
    return ogPhysRead(pVM, GCPhys, pvBuf, cbRead);
}

int zHookWrite(void* pVM, uintptr_t GCPhys, void* pvBuf, size_t cbRead) {
    std::lock_guard<std::mutex> g(gVmmCallMutex);
    return ogWrite(pVM, GCPhys, pvBuf, cbRead);
}

int zHookRead(void* pVM, uintptr_t GCPhys, void* pvBuf, size_t cbRead) {
    std::lock_guard<std::mutex> g(gVmmCallMutex);
    return ogPhysRead(pVM, GCPhys, pvBuf, cbRead);
}

int zHookReadGCPtr(void* pVM, uintptr_t GCPtr, void* pvBuf, size_t cbRead) {
    // v160: disabled. PGMPhysReadGCPtr's real signature differs from this 4-arg assumption;
    // calling it (only reached when ConvertZ fails, e.g. no vCPU currently in the game's
    // page tables) corrupts the stack and crashed HD-Player with an access violation at 0.0
    // (WER "StackHash", 15:29). The CR3 walk in GuestResolveLocked is the only read path now.
    (void)pVM; (void)GCPtr; (void)pvBuf; (void)cbRead;
    static int logs = 0;
    if (logs < 8) { logs++; FFLog("ReadGCPtr disabled (ConvertZ failed) addr=%llX", (unsigned long long)GCPtr); }
    return -1;
}

void* CPU(void* pVM, int cpuId) {
    std::lock_guard<std::mutex> g(gVmmCallMutex);
    return ogCPU(pVM, cpuId);
}

int Cast(void* pVCpu, uintptr_t address, uintptr_t* physAddress) {
    std::lock_guard<std::mutex> g(gVmmCallMutex);
    return ogCast(pVCpu, address, physAddress);
}

void* pVMAddr = nullptr;
void* cpuAddr = nullptr;
void* pVM = nullptr;

// Guest virtual -> guest physical translation.
// PGMPhysGCPtr2GCPhys walks with the calling vCPU's *current* process page tables, so it returns
// -31 whenever that vCPU happens to be in another Android process. Walk the game's own x86_64
// page tables instead (read with PGMPhysRead on host physical GPAs) and latch the game CR3 found
// by validating that it maps Il2Cpp's ELF header. Read-only; zero guest writes.
static std::mutex gGuestWalkMutex;
static uintptr_t gGameCr3 = 0;
static std::unordered_map<uintptr_t, uintptr_t> gWalkTlb;
static std::chrono::steady_clock::time_point gWalkTlbReset = std::chrono::steady_clock::now();
static DWORD gLastCr3Probe = 0;
// v130 diag: why reads fail (walk/convert vs physical read) — printed once per second in main.
static std::atomic<unsigned> gRzConvFail{0}, gRzPhysFail{0}, gRzGcOk{0}, gRzStale{0};
// v184: reference read-path parity. The OB56 reference (AotBst/Client InternalMemory) keeps a
// permanent per-VA phys cache (a .NET Dictionary<ulong,ulong>, never cleared, no lock) and
// calls PGMPhysRead(pVM, gpa, buf, len) on it. Our ConvertZ instead took a global std::mutex +
// std::unordered_map lookup on EVERY read and wiped the map every 1 s (re-walk burst) - at
// ~1 M silent-loop passes/s x 4 reads/s that saturated a core (= the v182 shooting lag).
// This is that permanent per-VA cache: lock-free open addressing, hit = 2 atomic loads.
// Cleared only when the guest page tables change (InitializeZ / ResetGuestMemoryZ / walk fail).
namespace fastmap {
constexpr size_t kSlots = 1u << 17;    // 131072 slots
constexpr size_t kMask = kSlots - 1;
// v187: the v184 table was PERMANENT - fatal. The guest remaps physical pages during play
// (ART GC compaction / native allocator free+madvise, heavily across a match transition),
// after which a cached VA->phys points at a different allocation: reads still SUCCEED but
// return garbage, nothing invalidates the entry, and the whole chain/dict/camera read goes
// dead -> ESP/FOV/aim all vanish after a few minutes or one match. Pre-v184 CacheZ + walk
// TLB were wiped every 1 s so staleness lasted at most a second. Keys now carry a 1 s
// generation (key = va | epoch<<32); entries from an older generation are ignored on read
// and overwritten on write, so the lock-free hit path stays but validity is bounded to 1 s.
struct Slot { std::atomic<uint64_t> key; std::atomic<uint64_t> phys; };
inline uint64_t Epoch() {
    static const auto t0 = std::chrono::steady_clock::now();
    const uint64_t ms = (uint64_t)std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - t0).count();
    return 1ull + ms / 1000ull;     // new generation every second
}
inline uint64_t Key(uintptr_t va) {
    const uint64_t v = (uint64_t)(uint32_t)va;
    return v | (Epoch() << 32);
}
inline Slot* Tab() {
    static Slot* t = []() {
        Slot* p = new Slot[kSlots];
        for (size_t i = 0; i < kSlots; ++i) { p[i].key.store(0, std::memory_order_relaxed); p[i].phys.store(0, std::memory_order_relaxed); }
        return p;
    }();
    return t;
}
inline size_t Hash(uint64_t key) { return (size_t)((key * 11995408973635179863ull) >> 45) & kMask; }
inline bool Get(uintptr_t va, uintptr_t& phys) {
    if (va < 0x10000 || (uint64_t)va > 0xFFFFFFFFull) return false;
    const uint64_t key = Key(va);
    Slot* t = Tab();
    const size_t base = Hash(key);
    for (size_t n = 0; n < 8; ++n) {
        Slot& s = t[(base + n) & kMask];
        const uint64_t k = s.key.load(std::memory_order_acquire);
        if (k == key) { phys = (uintptr_t)s.phys.load(std::memory_order_relaxed); return true; }
        if (k == 0 || (k >> 32) != (key >> 32)) return false;   // empty or expired generation
    }
    return false;
}
inline void Put(uintptr_t va, uintptr_t phys) {
    if (va < 0x10000 || (uint64_t)va > 0xFFFFFFFFull) return;
    const uint64_t key = Key(va);
    Slot* t = Tab();
    const size_t base = Hash(key);
    for (size_t n = 0; n < 8; ++n) {
        Slot& s = t[(base + n) & kMask];
        const uint64_t k = s.key.load(std::memory_order_relaxed);
        if (k == key) { s.phys.store((uint64_t)phys, std::memory_order_relaxed); return; }
        if (k == 0 || (k >> 32) != (key >> 32)) {
            s.phys.store((uint64_t)phys, std::memory_order_relaxed);
            s.key.store(key, std::memory_order_release);
            return;
        }
    }
}
inline void Erase(uintptr_t va) {
    if (va < 0x10000 || (uint64_t)va > 0xFFFFFFFFull) return;
    const uint64_t key = Key(va);
    Slot* t = Tab();
    const size_t base = Hash(key);
    for (size_t n = 0; n < 8; ++n) {
        Slot& s = t[(base + n) & kMask];
        const uint64_t k = s.key.load(std::memory_order_relaxed);
        if (k == key) { s.key.store(0, std::memory_order_release); return; }
        if (k == 0 || (k >> 32) != (key >> 32)) return;
    }
}
inline void Clear() {
    Slot* t = Tab();
    for (size_t i = 0; i < kSlots; ++i) t[i].key.store(0, std::memory_order_release);
}
} // namespace fastmap

static void InvalidateGuestPage(uintptr_t address) {
    uintptr_t page = address & ~(uintptr_t)0xFFF;
    fastmap::Erase(address);   // v184: drop just this VA (never wipe the 131k table here - it runs per bad read)
    { std::lock_guard<std::mutex> g(gGuestWalkMutex); gWalkTlb.erase(page); }
    std::lock_guard<std::mutex> l(cacheMutex);
    for (auto it = CacheZ.begin(); it != CacheZ.end(); ) {
        if ((it->first & ~(uintptr_t)0xFFF) == page) it = CacheZ.erase(it); else ++it;
    }
    CacheZLast.erase(address);
}

static bool GuestReadPhysQword(uintptr_t gpa, uint64_t& val) {
    return zHookRead(pVMAddr, gpa, &val, sizeof(val)) == 0;
}

// v161: page walk for 4-level x86_64 and 3-level 32-bit PAE guests.
//  mode 1 = x86_64 4-level (PML4E->PDPTE->PDE->PTE)
//  mode 2 = 32-bit PAE     (PDPTE(CR3+4*8)->PDE->PTE; directory base is the PDPTE, no PML4E)
static bool GuestWalkWithCr3(uintptr_t cr3, uintptr_t va, uintptr_t& phys) {
    const uint64_t kPhys4k = 0x000FFFFFFFFFF000ULL;
    uint64_t e = 0;
    if (!GuestReadPhysQword(cr3 + (((va >> 39) & 0x1FF) * 8), e) || !(e & 1)) return false;
    uintptr_t table = (uintptr_t)(e & kPhys4k);
    if (!GuestReadPhysQword(table + (((va >> 30) & 0x1FF) * 8), e) || !(e & 1)) return false;
    if (e & 0x80) {  // 1 GiB PDPTE
        phys = (uintptr_t)((e & 0x000FFFFFC0000000ULL) | (va & 0x3FFFFFFFULL));
        return true;
    }
    table = (uintptr_t)(e & kPhys4k);
    if (!GuestReadPhysQword(table + (((va >> 21) & 0x1FF) * 8), e) || !(e & 1)) return false;
    if (e & 0x80) {  // 2 MiB PDE
        phys = (uintptr_t)((e & 0x000FFFFFFFE00000ULL) | (va & 0x1FFFFFULL));
        return true;
    }
    table = (uintptr_t)(e & kPhys4k);
    if (!GuestReadPhysQword(table + (((va >> 12) & 0x1FF) * 8), e) || !(e & 1)) return false;
    phys = (uintptr_t)((e & kPhys4k) | (va & 0xFFF));
    return true;
}

static bool GuestWalkPAE(uintptr_t cr3, uintptr_t va, uintptr_t& phys) {
    const uint64_t kPhys4k = 0x000FFFFFFFFFF000ULL;
    if (va > 0xFFFFFFFFULL) return false;
    uint64_t e = 0;
    if (!GuestReadPhysQword(cr3 + (((va >> 30) & 3) * 8), e) || !(e & 1)) return false;
    if (e & 0x80) {  // 1 GiB PDPTE (x86 PAE 32-bit page; present on modern x86)
        phys = (uintptr_t)((e & 0x000FFFFFC0000000ULL) | (va & 0x3FFFFFFFULL));
        return true;
    }
    uintptr_t table = (uintptr_t)(e & kPhys4k);
    if (!GuestReadPhysQword(table + (((va >> 21) & 0x1FF) * 8), e) || !(e & 1)) return false;
    if (e & 0x80) {  // 2 MiB PDE
        phys = (uintptr_t)((e & 0x000FFFFFFFE00000ULL) | (va & 0x1FFFFFULL));
        return true;
    }
    table = (uintptr_t)(e & kPhys4k);
    if (!GuestReadPhysQword(table + (((va >> 12) & 0x1FF) * 8), e) || !(e & 1)) return false;
    phys = (uintptr_t)((e & kPhys4k) | (va & 0xFFF));
    return true;
}

static bool GuestWalkLegacy32(uintptr_t cr3, uintptr_t va, uintptr_t& phys) {
    // v163: 32-bit non-PAE 2-level paging (BlueStacks Nougat32: CR4=0x40690, PAE bit clear)
    if (va > 0xFFFFFFFFULL) return false;
    uint32_t pde = 0;
    if (zHookRead(pVMAddr, cr3 + (((va >> 22) & 0x3FF) * 4), &pde, sizeof(pde)) != 0 || !(pde & 1)) return false;
    if (pde & 0x80) {  // 4 MiB PSE page
        phys = (uintptr_t)((pde & 0xFFC00000u) | ((uint32_t)va & 0x3FFFFFu));
        return true;
    }
    uint32_t pte = 0;
    if (zHookRead(pVMAddr, (pde & 0xFFFFF000u) + (((va >> 12) & 0x3FF) * 4), &pte, sizeof(pte)) != 0 || !(pte & 1)) return false;
    phys = (uintptr_t)((pte & 0xFFFFF000u) | ((uint32_t)va & 0xFFFu));
    return true;
}

static int gGameWalkMode = 0;   // 1 = x86_64 4-level, 2 = 32-bit PAE, 3 = 32-bit non-PAE (validated by ELF magic)
static bool GuestWalkMode(int mode, uintptr_t cr3, uintptr_t va, uintptr_t& phys) {
    if (mode == 3) return GuestWalkLegacy32(cr3, va, phys);
    return (mode == 2) ? GuestWalkPAE(cr3, va, phys) : GuestWalkWithCr3(cr3, va, phys);
}

static uint32_t GuestCpuCount() {
    uint32_t n = 0; SIZE_T got = 0;
    if (pVMAddr && ReadProcessMemory(GetCurrentProcess(), (const uint8_t*)pVMAddr + 0x3c, &n, sizeof(n), &got) &&
        got == sizeof(n) && n >= 1 && n <= 64) return n;
    return 4;
}

static uintptr_t GuestProbeGameCr3(int* outCpu) {
    if (!pVMAddr || !ogCPU || !Il2Cpp) return 0;
    uint32_t ncpu = GuestCpuCount();
    auto magicOk = [&](int mode, uintptr_t cr3) -> bool {
        uintptr_t phys = 0;
        if (!GuestWalkMode(mode, cr3, Il2Cpp, phys)) return false;
        uint32_t magic = 0;
        return zHookRead(pVMAddr, phys, &magic, sizeof(magic)) == 0 && magic == 0x464C457Fu;
    };
    for (uint32_t i = 0; i < ncpu; ++i) {
        void* c = ogCPU(pVMAddr, (int)i);
        if (!c) continue;
        // v165: layout B = BlueStacks 5.14 Nougat32 (32-bit guest): CPUMCTX @+0x9100,
        // cr0@+0x9120, cr2@+0x9128, cr3@+0x9130, cr4@+0x9138. Probed live: cr0=80050033,
        // cr4=40690 (PAE off -> legacy 2-level), cr3=11722000 -> magic verified.
        uint64_t cr0 = 0, raw3 = 0, cr4 = 0; SIZE_T got = 0;
        if (ReadProcessMemory(GetCurrentProcess(), (const uint8_t*)c + 0x9120, &cr0, 8, &got) && got == 8 &&
            ReadProcessMemory(GetCurrentProcess(), (const uint8_t*)c + 0x9130, &raw3, 8, &got) && got == 8 &&
            ReadProcessMemory(GetCurrentProcess(), (const uint8_t*)c + 0x9138, &cr4, 8, &got) && got == 8) {
            bool looksCtx = (cr0 & 0x80000001ULL) == 0x80000001ULL && (cr4 & 0x280ULL) == 0x280ULL;
            if (looksCtx) {
                uintptr_t cr3 = (uintptr_t)(raw3 & 0xFFFFF000ULL);
                if (cr3 >= 0x100000 && cr3 <= 0xFFFFFFFFULL) {
                    int mode = (cr4 & 0x20) ? 2 : 3;   // PAE bit -> PAE walk, else legacy 2-level
                    if (magicOk(mode, cr3)) {
                        if (outCpu) *outCpu = (int)i;
                        gGameWalkMode = mode;
                        return cr3;
                    }
                }
                continue;   // layout B recognized: never probe the 5.22 offset on this build
            }
        }
        // layout A = BlueStacks 5.22 Pie64 (64-bit guest): cr3 @+0x11020, 4-level / PAE
        uint64_t raw = 0; got = 0;
        if (!ReadProcessMemory(GetCurrentProcess(), (const uint8_t*)c + 0x11020, &raw, 8, &got) || got != 8) continue;
        uintptr_t cr3 = (uintptr_t)(raw & 0x000FFFFFFFFFF000ULL);
        if (cr3 < 0x100000 || cr3 > 0x4000000000ULL) continue;
        for (int mode = 1; mode <= 2; ++mode) {
            if (magicOk(mode, cr3)) {
                if (outCpu) *outCpu = (int)i;
                gGameWalkMode = mode;
                return cr3;
            }
        }
    }
    return 0;
}

static bool GuestResolveLocked(uintptr_t address, uintptr_t& phys) {
    auto now = std::chrono::steady_clock::now();
    if (now - gWalkTlbReset > CACHE_RESET_INTERVAL || gWalkTlb.size() > 4096) {
        gWalkTlb.clear();
        gWalkTlbReset = now;
    }
    uintptr_t page = address & ~(uintptr_t)0xFFF;
    auto it = gWalkTlb.find(page);
    if (it != gWalkTlb.end()) { phys = it->second | (address & 0xFFF); return true; }

    if (!gGameCr3) {
        DWORD t = GetTickCount();
        if (t - gLastCr3Probe < 200) return false;
        gLastCr3Probe = t;
        int cpu = -1;
        uintptr_t cr3 = GuestProbeGameCr3(&cpu);
        if (!cr3) return false;
        gGameCr3 = cr3;
        FFLog("guest walk CR3=%llX cpu=%d mode=%d (Il2Cpp ELF verified)", (unsigned long long)cr3, cpu, gGameWalkMode);
    }

    uintptr_t p = 0;
    if (!GuestWalkMode(gGameWalkMode ? gGameWalkMode : 1, gGameCr3, address, p)) return false;
    gWalkTlb[page] = p & ~(uintptr_t)0xFFF;
    phys = p;
    return true;
}

void InitializeZ(void* pVM) {
    pVMAddr = pVM;
    cpuAddr = CPU(pVM, 0);
    CacheZ.clear();
    CacheZLast.clear();
    fastmap::Clear();   // v184: new pVM / new guest page tables -> drop the permanent cache
    std::lock_guard<std::mutex> g(gGuestWalkMutex);
    gGameCr3 = 0; gGameWalkMode = 0;
    gWalkTlb.clear();
    gWalkTlbReset = std::chrono::steady_clock::now();
    gLastCr3Probe = 0;
}

// Free Fire restarting inside the same emulator process leaves the injected DLL alive but
// swaps both libil2cpp's base and the game's page tables (CR3). Drop Il2Cpp and every
// cached translation so the next read re-probes the new process.
void ResetGuestMemoryZ(uintptr_t newIl2Cpp) {
    Il2Cpp = newIl2Cpp;
    fastmap::Clear();   // v184: game restarted -> new page tables, drop the permanent cache
    { std::lock_guard<std::mutex> lock(cacheMutex); CacheZ.clear(); CacheZLast.clear(); }
    std::lock_guard<std::mutex> g(gGuestWalkMutex);
    gGameCr3 = 0; gGameWalkMode = 0;
    gWalkTlb.clear();
    gWalkTlbReset = std::chrono::steady_clock::now();
    gLastCr3Probe = 0;
}

static int rgbvelocidad = 10;
static int linexd = 2;

bool ConvertZ(uintptr_t address, uintptr_t& phys) {
    if (address < 0x10000) return false;  // never touch null/low guest pages
    // v184: reference-style permanent per-VA cache first - no mutex, no map, no 1 s wipe.
    if (fastmap::Get(address, phys)) return true;
    static auto lastCleanTime = std::chrono::steady_clock::now();
    auto now = std::chrono::steady_clock::now();

    {
        std::lock_guard<std::mutex> lock(cacheMutex);

        if (now - lastCleanTime > CACHE_RESET_INTERVAL || CacheZ.size() > memoryespbyfenix) {
            CacheZ.clear();
            lastCleanTime = now;
        }

        auto it = CacheZ.find(address);
        if (it != CacheZ.end()) {
            phys = it->second;
            return true;
        }
    }

    static std::mutex vmLock;   // QEMU VMM calls are not safe concurrently
    uintptr_t tempPhys = 0;
    int status = -1;
    uintptr_t cr3Used = 0;
    {
        std::lock_guard<std::mutex> g(vmLock);
        std::lock_guard<std::mutex> gw(gGuestWalkMutex);
        status = GuestResolveLocked(address, tempPhys) ? 0 : -1;
        cr3Used = gGameCr3;
    }
    static int okLogged = 0, failLogged = 0;
    if (status == 0 ? okLogged < 6 : failLogged < 6) {
        (status == 0 ? okLogged : failLogged)++;
        FFLog("Walk %s addr=%llX st=%d cr3=%llX phys=%llX", status ? "FAIL" : "OK", (unsigned long long)address, status, (unsigned long long)cr3Used, (unsigned long long)tempPhys);
    }
    if (status != 0) return false;

    {
        std::lock_guard<std::mutex> lock(cacheMutex);
        CacheZ[address] = tempPhys;
        CacheZLast[address] = { tempPhys, now };
        if (CacheZLast.size() > MAX_CACHE_SIZE) CacheZLast.clear(); // bounded memory
    }
    fastmap::Put(address, tempPhys);   // v184: permanent per-VA entry (reference Dictionary)

    phys = tempPhys;
    return true;
}

bool CacheZLastLookup(uintptr_t address, uintptr_t& phys) {
    std::lock_guard<std::mutex> lock(cacheMutex);
    auto it = CacheZLast.find(address);
    if (it == CacheZLast.end()) return false;
    if (std::chrono::steady_clock::now() - it->second.second > STALE_PHYS_TTL) return false;
    phys = it->second.first;
    return true;
}

void ProcessEntities() {
    while (runningxd2) {
        {
            std::lock_guard<std::mutex> lock(cacheMutex);

            if (CacheZ.size() > memoryespbyfenix) {
                size_t toErase = CacheZ.size() - memoryespbyfenix;
                auto it = CacheZ.begin();
                for (size_t i = 0; i < toErase && it != CacheZ.end(); ++i) {
                    it = CacheZ.erase(it);
                }
            }
        }
        std::this_thread::sleep_for(std::chrono::seconds(15)); // Cada 15 Segundos
    }
}

// ---- guest layout: 32-bit armeabi-v7a guest vs the old 64-bit one --------------------
// Free Fire 1.135.1 on BlueStacks 5.14 Nougat32 is armeabi-v7a: guest pointers are 4 bytes
// wide and every managed layout is the 32-bit one. The walk mode decides (2 = PAE,
// 3 = non-PAE legacy = 32-bit paging; 1 = x86_64 4-level).
inline bool GuestIs32() { return gGameWalkMode != 1; }
inline uintptr_t G32(uintptr_t v64, uintptr_t v32) { return GuestIs32() ? v32 : v64; }
inline uintptr_t KlassNameOff()   { return GuestIs32() ? 0x08 : 0x10; }  // Il2CppClass.name
inline uintptr_t KlassParentOff() { return GuestIs32() ? 0x2C : 0x58; }  // Il2CppClass.parent
inline uintptr_t StrLenOff()      { return GuestIs32() ? 0x08 : 0x10; }  // Il2CppString.length
inline uintptr_t StrCharsOff()    { return GuestIs32() ? 0x0C : 0x14; }  // Il2CppString.chars
inline uintptr_t ArrLenOff()      { return GuestIs32() ? 0x0C : 0x18; }  // Il2CppArray.max_length (v7a: 0x0C, probed)
inline uintptr_t ArrDataOff()     { return GuestIs32() ? 0x10 : 0x20; }  // Il2CppArray.data (v7a: 0x10, probed)
inline uintptr_t DictEntriesOff() { return GuestIs32() ? 0x0C : 0x18; }  // Dictionary.entries
inline uintptr_t DictCountOff()   { return GuestIs32() ? 0x10 : 0x20; }  // Dictionary.count
inline uintptr_t DictEntryStride(){ return GuestIs32() ? 0x10 : 0x18; }  // Entry key+value
inline uintptr_t DictEntryKeyOff(){ return 0x08; }
inline uintptr_t DictEntryValOff(){ return GuestIs32() ? 0x0C : 0x10; }
inline uintptr_t CachedPtrOff()   { return GuestIs32() ? 0x08 : 0x10; }  // UnityEngine.Object.m_CachedPtr

// v171c: a read that crosses a 4 KB guest-virtual page must be split - ConvertZ resolves
// only the first page and PGMPhysRead would continue into the PHYSICALLY adjacent page,
// which belongs to a different guest page (garbage tail). Found live on the v7a guest:
// TransformHierarchy TMatrix #40 sits at 0x6A391FF0 (0x6A391FF0+0x30 crosses 0x6A392000);
// its quad got stale bytes -> quaternion blow-up -> 1e16 world positions.
static size_t GuestReadSpan(uintptr_t address, size_t len) {
    size_t inpage = 0x1000 - (size_t)(address & 0xFFF);
    return len < inpage ? len : inpage;
}

static bool GuestReadChunks(uintptr_t address, void* buf, size_t len) {
    uint8_t* out = (uint8_t*)buf;
    size_t off = 0;
    while (off < len) {
        uintptr_t a = address + (uintptr_t)off;
        size_t chunk = GuestReadSpan(a, len - off);
        uintptr_t phys = 0;
        if (!ConvertZ(a, phys)) { ++gRzConvFail; return false; }
        if (zHookRead(pVMAddr, phys, out + off, chunk) != 0) { ++gRzPhysFail; return false; }
        off += chunk;
    }
    return true;
}

template<typename T>
static bool ReadRawZ(uintptr_t address, T& data) {
    // v130: transient VMM misses: retry, and between attempts drop the cached translation of
    // this page (a stale TLB/cache phys yields zeros or a failed read for up to a second).
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (GuestReadChunks(address, &data, sizeof(T))) return true;
        if (zHookReadGCPtr(pVMAddr, address, &data, sizeof(T)) == 0) { ++gRzGcOk; return true; }
        if (attempt == 0) InvalidateGuestPage(address);
    }
    uintptr_t lastPhys = 0;
    if (CacheZLastLookup(address, lastPhys) && zHookRead(pVMAddr, lastPhys, &data, sizeof(T)) == 0) {
        ++gRzStale;
        static int staleLogs = 0;
        if (staleLogs < 8) { ++staleLogs; FFLog("ReadZ stale-phys hit addr=%llX", (unsigned long long)address); }
        return true;
    }
    return false;
}

// 32-bit guest: a managed pointer is 4 bytes; a uintptr_t read must not pull the neighbouring
// field in. Floats, ints, bools, structs and byte arrays are unchanged.
template<typename T>
bool ReadZ(uintptr_t address, T& data) {
    if constexpr (std::is_same_v<T, uintptr_t>) {
        if (GuestIs32()) {
            uint32_t v = 0;
            if (!ReadRawZ<uint32_t>(address, v)) return false;
            data = (uintptr_t)v;
            return true;
        }
    }
    return ReadRawZ<T>(address, data);
}

// Structure reads (dictionary length/entries) must not use the stale-phys fallback:
// a stale page can hand back the previous dictionary's entries array, and its old slots
// draw as ghost players. Content reads keep using ReadZ.
template<typename T>
static bool ReadRawStrictZ(uintptr_t address, T& data) {
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (GuestReadChunks(address, &data, sizeof(T))) return true;
        if (zHookReadGCPtr(pVMAddr, address, &data, sizeof(T)) == 0) { ++gRzGcOk; return true; }
        if (attempt == 0) InvalidateGuestPage(address);
    }
    return false;
}

template<typename T>
bool ReadZStrict(uintptr_t address, T& data) {
    if constexpr (std::is_same_v<T, uintptr_t>) {
        if (GuestIs32()) {
            uint32_t v = 0;
            if (!ReadRawStrictZ<uint32_t>(address, v)) return false;
            data = (uintptr_t)v;
            return true;
        }
    }
    return ReadRawStrictZ<T>(address, data);
}

// Il2CppClass.name (+0x10 on 64-bit, +0x08 on 32-bit), Il2CppClass.parent (+0x58 / +0x2C).
template<size_t N>
static bool ReadClassName(uintptr_t klass, char (&out)[N]) {
    uintptr_t namePtr = 0;
    if (!ReadZ(klass + KlassNameOff(), namePtr) || !namePtr) return false;
    if (!ReadZ(namePtr, out)) return false;
    out[N - 1] = 0;
    return out[0] != 0;
}

// Class objects are stable for the life of the process; read each name once.
static bool ClassNameCached(uintptr_t klass, char* out, size_t cap) {
    static std::unordered_map<uintptr_t, std::string> cache;
    auto it = cache.find(klass);
    if (it != cache.end()) { strncpy_s(out, cap, it->second.c_str(), _TRUNCATE); return !it->second.empty(); }
    char name[64] = {};
    if (!ReadClassName(klass, name)) return false;
    cache.emplace(klass, name);
    strncpy_s(out, cap, name, _TRUNCATE);
    return true;
}

// v193: BlueStacks 5 titles each instance after its display name ("BlueStacks App Player 3"),
// so the classic exact FindWindow("BlueStacks App Player") misses: InjectADB got a NULL
// host window (ESP projected from garbage) and the ESP loop found no emulator window at all.
// Try the classic names first, then accept any visible top-level "BlueStacks App Player*" /
// "MSI App Player*" window, preferring one owned by this process.
struct FindBsCtxZ { HWND hit; DWORD ownPid; };
inline BOOL CALLBACK FindBsTitleProcZ(HWND h, LPARAM lp) {
    FindBsCtxZ* c = (FindBsCtxZ*)lp;
    if (!IsWindowVisible(h)) return TRUE;
    char t[256] = {};
    if (!GetWindowTextA(h, t, sizeof(t))) return TRUE;
    if (strncmp(t, "BlueStacks App Player", 21) != 0 && strncmp(t, "MSI App Player", 14) != 0) return TRUE;
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    if (pid == c->ownPid) { c->hit = h; return FALSE; }   // our own emulator wins
    if (!c->hit) c->hit = h;
    return TRUE;
}

inline HWND FindBlueStacksWindowZ() {
    static const char* kTitles[] = {
        "BlueStacks App Player", "MSI App Player", "BlueStacks",
        "App Player", "BlueStacks 5", "Google Play Beta Emulator"
    };
    for (const char* t : kTitles) { HWND h = FindWindowA(nullptr, t); if (h) return h; }
    FindBsCtxZ ctx{ nullptr, GetCurrentProcessId() };
    EnumWindows(FindBsTitleProcZ, (LPARAM)&ctx);
    return ctx.hit;
}

bool GetBluestacksMiddlePos(POINT& middlePos) {
    HWND HwndEmul = FindBlueStacksWindowZ();
    if (!HwndEmul) return false;

    RECT clientRect;
    if (!GetClientRect(HwndEmul, &clientRect)) return false;

    middlePos.x = (clientRect.right - clientRect.left) / 2;
    middlePos.y = (clientRect.bottom - clientRect.top) / 2;
    ClientToScreen(HwndEmul, &middlePos);
    return true;
}

bool GetBluestacksTopCenterPos(POINT& topCenterPos) {
    HWND HwndEmul = FindBlueStacksWindowZ();
    if (!HwndEmul) return false;

    RECT clientRect;
    if (!GetClientRect(HwndEmul, &clientRect)) return false;

    topCenterPos.x = (clientRect.right - clientRect.left) / 2;
    topCenterPos.y = 0;
    ClientToScreen(HwndEmul, &topCenterPos);
    return true;
}

template<typename T>
bool ReadArrayZ(uintptr_t address, std::vector<T>& array) {
    size_t size = sizeof(T) * array.size();
    if (!size) return true;
    return GuestReadChunks(address, array.data(), size);   // v171c: page-split safe
}

std::string ReadStringZ(uintptr_t address, int size, bool unicode = false) {
    if (size <= 0) return "";

    std::vector<uint8_t> stringBytes(size);
    if (!ReadArrayZ(address, stringBytes)) return "";

    std::string readString;
    if (unicode) {
        readString.assign(stringBytes.begin(), stringBytes.end());
    }
    else {
        readString = std::string(stringBytes.begin(), stringBytes.end());
    }

    size_t nullPos = readString.find('\0');
    if (nullPos != std::string::npos) readString = readString.substr(0, nullPos);
    return readString;
}

template<typename T>
bool ReadArrayZ2(uintptr_t address, std::vector<T>& array) {
    size_t size = sizeof(T) * array.size();
    if (!size) return true;
    // v171c: page-split safe read + one retry after invalidating the page translation.
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (GuestReadChunks(address, array.data(), size)) return true;
        if (attempt == 0) InvalidateGuestPage(address);
    }
    uintptr_t lastPhys = 0;
    return CacheZLastLookup(address, lastPhys) && zHookRead(pVMAddr, lastPhys, array.data(), size) == 0;
}

std::string ReadStringZ2(uintptr_t address, int size, bool unicode = true) {
    if (size <= 0 || size >= 256) return "";

    if (unicode) {
        std::vector<uint8_t> stringBytes(size * 2);
        if (!ReadArrayZ2(address, stringBytes)) return "";

        std::wstring wstr((size_t)size, L'\0');
        memcpy(&wstr[0], stringBytes.data(), (size_t)size * 2);
        size_t nul = wstr.find(L'\0');
        if (nul != std::wstring::npos) wstr.resize(nul);
        if (wstr.empty()) return "";

        int need = WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), (int)wstr.size(), nullptr, 0, nullptr, nullptr);
        if (need <= 0) return "";
        std::string out((size_t)need, '\0');
        WideCharToMultiByte(CP_UTF8, 0, wstr.c_str(), (int)wstr.size(), &out[0], need, nullptr, nullptr);
        return out;
    }
    else {
        std::vector<uint8_t> stringBytes(size);
        if (!ReadArrayZ2(address, stringBytes)) return "";
        return std::string(stringBytes.begin(), stringBytes.end());
    }
}

std::mutex vmWriteMutex;  // the aim worker thread and the render thread both write via WriteZ

#include "write_audit.h"

template<typename T>
void WriteZ(uintptr_t address, const T& value) {
    uintptr_t physAddress;
    if (!ConvertZ(address, physAddress)) {
        static int convFail = 0;                       // silent failure was a real blind spot
        if (++convFail <= 8) FFLog("WriteZ convert FAIL addr=%llX n=%d", (unsigned long long)address, convFail);
        return;
    }
    std::lock_guard<std::mutex> g(vmWriteMutex);
    waudit::BumpTotal();                               // counted at the hook, so total == records written
    int rc = zHookWrite(pVMAddr, physAddress, (void*)&value, sizeof(T));
    if (rc != 0) {
        static int wrFail = 0;
        if (++wrFail <= 8) FFLog("WriteZ hook FAIL addr=%llX rc=%d n=%d", (unsigned long long)address, rc, wrFail);
    }
}
// Write then read back: proves the value actually landed in guest RAM. Returns false
// when the field did not take the value (write dropped, page remapped, wrong offset).
template<typename T>
bool WriteZVerify(uintptr_t address, const T& value) {
    WriteZ(address, value);
    T back{};
    if (!ReadZ(address, back)) return false;
    return std::memcmp(&back, &value, sizeof(T)) == 0;
}

struct TMatrix {
    Vector4 position;
    Quaternion rotation;
    Vector4 scale;
};

struct HealthData {
    float HealthPercentage;
    std::string vidaStr;
};

struct BoxData {
    ImVec2 topLeft;
    ImVec2 bottomRight;
};

// ---- new-build (FF 1.132.1 / Unity 2021 layout) transform math ----
static void FF_QuatMat(const Quaternion& q, float R[3][3]) {
    float x = q.X, y = q.Y, z = q.Z, w = q.W;
    float xx = x*x, yy = y*y, zz = z*z;
    float xy = x*y, xz = x*z, yz = y*z;
    float wx = w*x, wy = w*y, wz = w*z;
    R[0][0] = 1 - 2*(yy+zz); R[0][1] = 2*(xy-wz);     R[0][2] = 2*(xz+wy);
    R[1][0] = 2*(xy+wz);     R[1][1] = 1 - 2*(xx+zz); R[1][2] = 2*(yz-wx);
    R[2][0] = 2*(xz-wy);     R[2][1] = 2*(yz+wx);     R[2][2] = 1 - 2*(xx+yy);
}

static void FF_MatMul(const float A[4][4], const float B[4][4], float Out[4][4]) {
    float T[4][4] = {};
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            for (int k = 0; k < 4; ++k) T[i][j] += A[i][k] * B[k][j];
    memcpy(Out, T, sizeof(T));
}

static void FF_Trs(const TMatrix& m, float M[4][4]) {
    float R[3][3]; FF_QuatMat(m.rotation, R);
    M[0][0] = R[0][0]*m.scale.x; M[0][1] = R[0][1]*m.scale.y; M[0][2] = R[0][2]*m.scale.z; M[0][3] = m.position.x;
    M[1][0] = R[1][0]*m.scale.x; M[1][1] = R[1][1]*m.scale.y; M[1][2] = R[1][2]*m.scale.z; M[1][3] = m.position.y;
    M[2][0] = R[2][0]*m.scale.x; M[2][1] = R[2][1]*m.scale.y; M[2][2] = R[2][2]*m.scale.z; M[2][3] = m.position.z;
    M[3][0] = 0; M[3][1] = 0; M[3][2] = 0; M[3][3] = 1;
}

static bool FF_FiniteTMatrix(const TMatrix& m) {
    return std::isfinite(m.position.x) && std::isfinite(m.position.y) && std::isfinite(m.position.z) &&
           std::isfinite(m.rotation.X) && std::isfinite(m.rotation.Y) && std::isfinite(m.rotation.Z) && std::isfinite(m.rotation.W) &&
           std::isfinite(m.scale.x) && std::isfinite(m.scale.y) && std::isfinite(m.scale.z);
}

// managed UnityEngine.Transform -> world matrix (1.135.1 ARM64 native layout).
// The whole chain uses ReadZStrict (no last-physical-page fallback): a stale TMatrix is
// where NaN head positions came from. Any failed step fails the walk.
bool GetWorldMatrix(uintptr_t managedTransform, float M[4][4]) {
    uintptr_t nat = 0, H = 0, list = 0;
    int32_t idx = 0;
    if (!ReadZStrict(managedTransform + CachedPtrOff(), nat) || !nat) return false;
    if (!ReadZStrict(nat + NatHierarchy, H) || !H) return false;
    if (!ReadZStrict(nat + NatIndex, idx)) return false;
    if (!ReadZStrict(H + NatList, list) || !list) return false;
    if (idx < 0 || idx >= 0x10000) return false;  // corruption guard: transform indices are small
    TMatrix b;
    if (!ReadZStrict(list + (uintptr_t)idx * 0x30, b) || !FF_FiniteTMatrix(b)) return false;
    FF_Trs(b, M);
    if (GuestIs32() && NatParent) {
        // v171e: v7a parents are pointer links in the native Transform (nat+NatParent).
        // The H+NatInds int[] is scene ordering, not a parent tree: on the 2570-transform
        // scene hierarchy it walks 595 bogus levels and scales cascade to 1e111.
        uintptr_t cur = nat;
        bool done = false;
        for (int n = 0; n < 256; ++n) {
            uintptr_t par = 0;
            if (!ReadZStrict(cur + NatParent, par)) return false;
            if (!par || par == cur) { done = true; break; }
            int32_t pidx = 0;
            if (!ReadZStrict(par + NatIndex, pidx)) return false;
            if (pidx < 0 || pidx >= 0x10000) return false;
            TMatrix p;
            if (!ReadZStrict(list + (uintptr_t)pidx * 0x30, p) || !FF_FiniteTMatrix(p)) return false;
            float P[4][4]; FF_Trs(p, P);
            FF_MatMul(P, M, M);
            cur = par;
        }
        if (!done) return false;   // cycle / runaway guard hit: chain not complete
    } else {
        uintptr_t inds = 0;
        if (!ReadZStrict(H + NatInds, inds) || !inds) return false;
        int32_t ti = 0;
        if (!ReadZStrict(inds + (uintptr_t)idx * 4, ti)) return false;
        int n = 0;
        while (ti >= 0 && ti < 0x10000 && n < 128) {
            TMatrix p;
            if (!ReadZStrict(list + (uintptr_t)ti * 0x30, p) || !FF_FiniteTMatrix(p)) return false;
            float P[4][4]; FF_Trs(p, P);
            FF_MatMul(P, M, M);
            int32_t nx = 0;
            if (!ReadZStrict(inds + (uintptr_t)ti * 4, nx)) return false;
            ti = nx;
            ++n;
        }
        if (ti >= 0 && ti < 0x10000) return false;
    }
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c)
            if (!std::isfinite(M[r][c])) return false;
    return true;
}

// v171c diagnostic: re-run the world-matrix read path for one transform and log every step.
// Called from the 3 s self-head trace only - never from the hot path.
// v171e: walk nat+NatParent pointers (same path GetWorldMatrix uses on v7a).
void WMTrace(uintptr_t tv) {
    uintptr_t nat = 0, H = 0, list = 0, p34 = 0;
    int32_t idx = 0;
    bool r1 = ReadZStrict(tv + CachedPtrOff(), nat) && nat;
    bool r2 = r1 && ReadZStrict(nat + NatHierarchy, H) && H;
    bool r3 = r2 && ReadZStrict(nat + NatIndex, idx);
    bool r4 = r3 && ReadZStrict(H + NatList, list) && list;
    bool r6 = r4 && idx >= 0 && idx < 0x10000;
    TMatrix b{};
    if (r6) r6 = ReadZStrict(list + (uintptr_t)idx * 0x30, b);
    int n = 0; bool walk = r6;
    float M[4][4] = {};
    if (walk) {
        FF_Trs(b, M);
        uintptr_t cur = nat;
        walk = false;
        for (int k = 0; k < 256; ++k) {
            uintptr_t par = 0;
            if (!ReadZStrict(cur + NatParent, par)) { walk = false; break; }
            if (!par || par == cur) { walk = true; break; }
            int32_t pidx = 0;
            if (!ReadZStrict(par + NatIndex, pidx)) { walk = false; break; }
            TMatrix p{};
            if (!ReadZStrict(list + (uintptr_t)pidx * 0x30, p)) { walk = false; break; }
            float P[4][4]; FF_Trs(p, P); FF_MatMul(P, M, M);
            cur = par; ++n;
        }
    }
    FFLog("wmtrace tv=%llX nat=%llX H=%llX idx=%d list=%llX p34=%llX b=[%.3f %.3f %.3f|%.4f %.4f %.4f %.4f|%.3f %.3f %.3f] steps=%d walk=%d pos=%.3f,%.3f,%.3f",
         (unsigned long long)tv, (unsigned long long)nat, (unsigned long long)H, idx,
         (unsigned long long)list, (unsigned long long)(nat ? (ReadZStrict(nat + NatParent, p34) ? p34 : 0) : 0),
         b.position.x, b.position.y, b.position.z,
         b.rotation.X, b.rotation.Y, b.rotation.Z, b.rotation.W,
         b.scale.x, b.scale.y, b.scale.z, n, walk ? 1 : 0, M[0][3], M[1][3], M[2][3]);
}

// v72: last native camera (camera + 0x10) from a successful camera P*V read. Used while
// spectating (LocalPlayer == 0) to rebuild VP and derive the camera world position.
static uintptr_t g_cachedCamNat = 0;
uintptr_t CachedCameraNat() { return g_cachedCamNat; }
// v174 diagnostics: why did the camera P*V read fail? (incremented in GetViewProjectionFromCamNat)
inline std::atomic<unsigned> gVpFailRead{0};      // ReadZ(camnat+V/P) failed
inline std::atomic<unsigned> gVpFailUnstable{0};  // V changed between the two reads on all attempts
inline std::atomic<unsigned> gVpFailNonFin{0};    // VP matrix had a non-finite entry
inline std::atomic<unsigned> gVpFailWrow{0};      // VP w row ~ 0 (zero/garbage matrix)

// v172: v7a native camera P*V (restored from 8cf2b20). The live-probed 32-bit Camera layout
// is V at camnat+NatCamView (0x60) and P at camnat+ProjectionMatrix (0xA0); the 64-bit OB56
// blob's single 0xE0 matrix (NyxReadVP64) gives zeros/garbage on this guest (broken since
// v171ak -> ESP and aim mode 7 both lost every target).
inline bool GetViewProjectionFromCamNat(uintptr_t camnat, Matrix4x4& out, float* viewOut = nullptr) {
    if (!camnat) { ++gVpFailRead; return false; }
    float V[16] = {}, P[16] = {};
    bool vpRead = false, readOk = false;
    for (int attempt = 0; attempt < 4 && !vpRead; ++attempt) {
        float V2[16] = {};
        if (!ReadZ(camnat + NatCamView, V) || !ReadZ(camnat + ProjectionMatrix, P) ||
            !ReadZ(camnat + NatCamView, V2)) { readOk = false; continue; }
        readOk = true;
        vpRead = memcmp(V, V2, sizeof(V)) == 0;
    }
    // v174: the old code FAILED the tick when the two V reads mismatched on all 4 tries. With the
    // camera moving fast (plane drop / tracking a target) that happened for whole seconds (v173
    // log: viewProjFail 130/s), and each failure was an ESP blackout + an empty aim frame.
    // Accept the last finite read (count it), so one torn frame never blanks the ESP.
    if (!vpRead) {
        if (!readOk) { ++gVpFailRead; return false; }
        ++gVpFailUnstable;
    }
    float VP[16] = {};
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) {
            float s = 0.0f;
            for (int k = 0; k < 4; ++k) s += P[k * 4 + r] * V[c * 4 + k];
            VP[c * 4 + r] = s;
        }
    for (int k = 0; k < 16; ++k) if (!std::isfinite(VP[k])) { ++gVpFailNonFin; return false; }
    if (fabsf(VP[3]) + fabsf(VP[7]) + fabsf(VP[11]) <= 1e-4f) { ++gVpFailWrow; return false; }
    memcpy(&out, VP, sizeof(VP));
    if (viewOut) memcpy(viewOut, V, sizeof(V));
    g_cachedCamNat = camnat;
    return true;
}

// OB56 reference path: ONE 64-byte matrix at camnat+ViewMatrix (0xE0), read with
// ReadZStrict and used directly as the view*projection matrix (no P*V multiply).
// Returns false on read failure or on any non-finite entry; m is untouched on failure.
inline bool NyxReadVP64(uintptr_t camNat, float m[16]) {
    if (!camNat || !m) return false;
    float vp[16] = {};
    if (!ReadZStrict(camNat + ViewMatrix, vp)) return false;
    for (int k = 0; k < 16; ++k) if (!std::isfinite(vp[k])) return false;
    memcpy(m, vp, sizeof(vp));
    return true;
}

bool GetPosition(uintptr_t transform, Vector3& pos) {
    float M[4][4];
    if (!GetWorldMatrix(transform, M)) return false;
    Vector3 p(M[0][3], M[1][3], M[2][3]);
    if (!std::isfinite(p.X) || !std::isfinite(p.Y) || !std::isfinite(p.Z)) return false;
    pos = p;
    return true;
}

// Strict: the node pointer is read without the stale-page fallback and a failed walk fails
// the bone instead of leaving the caller's Vector3 at its default (0,0,0).
bool GetNodePosition(uintptr_t nodeTransform, Vector3& result) {
    uintptr_t transformValue = 0;
    // GCommon.TransformNode.<transform>k__BackingField: +0x10 on 64-bit, +0x08 on 32-bit.
    if (!ReadZStrict(nodeTransform + G32(0x10, 0x08), transformValue) || !transformValue) return false;
    return GetPosition(transformValue, result);
}

int refreshRateMs = 10000;

std::string uInt_StringsZ(uintptr_t value) {
    std::stringstream stream;
    stream << "0x" << std::setfill('0') << std::setw(16) << std::hex << value;
    return stream.str();
}

BOOL CALLBACK GetPosEmlBS(HWND hWnd, LPARAM lParam) {
    char title[256];
    GetWindowTextA(hWnd, title, sizeof(title));
    std::string windowName(title);

    if (windowName == "HD-Player" || windowName == "_ctl.Window") {
        *reinterpret_cast<HWND*>(lParam) = hWnd;
        return FALSE;
    }
    return TRUE;
}

HWND FindHDPlayerWindow(HWND parent) {
    HWND renderWindow = nullptr;
    EnumChildWindows(parent, GetPosEmlBS, reinterpret_cast<LPARAM>(&renderWindow));
    return renderWindow;
}
std::atomic<bool> running(true);

ID3D11Device* device = nullptr;
ID3D11DeviceContext* device_constext = nullptr;
IDXGISwapChain* swap_chain = nullptr;
ID3D11RenderTargetView* render_target_view = nullptr;
D3D_FEATURE_LEVEL level;

int numLines = 150;
float amplitude = 56.0f;
float frequency9 = 0.031f;
float phaseOffset = 0.4f;
float lineSpacing = 20.0f;
float xOffset = 1000.0f;
const ImU32 lineColor = IM_COL32(255, 255, 0, 10);

std::string ErrorLoadAdb = "NUll";
