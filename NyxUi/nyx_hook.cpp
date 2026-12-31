// NyxUi - cimgui igBegin hook (discovery + optional suppression of the old menu window)
// cimgui.dll exports are 5-byte `E9 rel32` jump stubs, so patching the rel32 is safe
// (the original target is saved and called from the hook).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cstdint>

extern void NyxLog(const char* fmt, ...);
// Client-thread pump (nyx_esp.cpp): all calls into the client's managed functions happen
// here, on the client's own UI thread, never from our own threads (see nyx_esp.h).
extern void NyxEsp_ClientPump(void);

typedef bool (*igBegin_t)(const char* name, bool* p_open, int flags);
static igBegin_t g_origBegin = nullptr;
static volatile long g_installed = 0;

// Used to hide a suppressed window the proper ImGui way: the old client ignores
// igBegin's false return and draws its widgets anyway, so we must let Begin run
// (keeping its stack balanced) and then mark the window hidden for this frame.
typedef void* (*igGetCurrentWindow_t)(void);
typedef void  (*igSetWindowHidden_t)(void* window);
static igGetCurrentWindow_t g_getCurrentWindow = nullptr;
static igSetWindowHidden_t  g_hideWindow = nullptr;

static char  g_names[48][128];
static int   g_nameCount = 0;

static char  g_suppress[16][128];
static int   g_suppressCount = 0;
static char  g_suppressedLogged[16][128];
static int   g_suppressedLoggedCount = 0;

static void AddSuppress(const char* name)
{
    if (!name || !name[0]) return;
    for (int i = 0; i < g_suppressCount; ++i)
        if (strcmp(g_suppress[i], name) == 0) return;
    if (g_suppressCount < 16)
        strncpy_s(g_suppress[g_suppressCount++], sizeof(g_suppress[0]), name, _TRUNCATE);
}

static void LoadSuppressList(bool verbose)
{
    g_suppressCount = 0;
    char path[MAX_PATH];
    GetTempPathA(MAX_PATH, path);
    strcat_s(path, "nyxui_suppress.txt");
    FILE* f = nullptr;
    if (fopen_s(&f, path, "rb") == 0 && f)
    {
        char line[256];
        while (fgets(line, sizeof(line), f))
        {
            size_t n = strlen(line);
            while (n > 0 && (line[n - 1] == '\n' || line[n - 1] == '\r')) line[--n] = 0;
            if (n == 0 || line[0] == ';') continue; // ';' = comment; '#' is a valid ImGui name prefix
            AddSuppress(line);
        }
        fclose(f);
    }
    // Built-in defaults: the old PARAXiT client menu window must never reach the screen,
    // even if the optional %TEMP%\nyxui_suppress.txt file is missing.
    AddSuppress("##External");
    if (verbose) NyxLog("suppress list loaded: %d entries", g_suppressCount);
}

// Legacy PARAXiT top-left "Successfully Hooked!" toast lives in numbered ImGui windows
// (##notif<N>, built in the client's F_1804995a0), so suppress them by prefix.
// NyxUi draws its own Crimson Obsidian toast instead.
static bool IsSuppressedName(const char* name)
{
    if (!name) return false;
    if (strncmp(name, "##notif", 7) == 0) return true;
    for (int i = 0; i < g_suppressCount; ++i)
        if (strcmp(name, g_suppress[i]) == 0) return true;
    return false;
}

static void RememberName(const char* name)
{
    if (!name || !name[0]) return;
    for (int i = 0; i < g_nameCount; ++i)
        if (strcmp(g_names[i], name) == 0) return;
    if (g_nameCount < 48)
    {
        strncpy_s(g_names[g_nameCount++], sizeof(g_names[0]), name, _TRUNCATE);
        NyxLog("igBegin name: [%s]", name);
    }
}

static DWORD g_lastListLoad = 0;
static volatile LONG g_igbCount = 0;   // igBegin hit counter (diagnostic)
static DWORD g_igbLastLog = 0;

static bool Hooked_igBegin(const char* name, bool* p_open, int flags)
{
    // We are on the client's own UI thread here: safe place to touch its managed state.
    NyxEsp_ClientPump();

    {
        InterlockedIncrement(&g_igbCount);
        DWORD tn = GetTickCount();
        if (tn - g_igbLastLog >= 1000) { g_igbLastLog = tn; NyxLog("hook: igBegin hits=%ld", g_igbCount); }
    }
    DWORD now = GetTickCount();
    if (now - g_lastListLoad > 2000)
    {
        g_lastListLoad = now;
        LoadSuppressList(false); // hot-reload the suppress list every 2 s
    }
    RememberName(name);
    if (IsSuppressedName(name))
    {
        bool seen = false;
        for (int k = 0; k < g_suppressedLoggedCount; ++k)
            if (strcmp(g_suppressedLogged[k], name) == 0) { seen = true; break; }
        if (!seen && g_suppressedLoggedCount < 16)
        {
            strncpy_s(g_suppressedLogged[g_suppressedLoggedCount++], 128, name, _TRUNCATE);
            NyxLog("suppressed: [%s]", name);
        }
        bool ret = g_origBegin(name, p_open, flags);
        if (g_hideWindow && g_getCurrentWindow)
        {
            void* w = g_getCurrentWindow();
            if (w) g_hideWindow(w); // Hidden + SkipItems for this frame -> not rendered
        }
        return ret;
    }
    return g_origBegin(name, p_open, flags);
}

// Returns true when the hook is installed.
static unsigned char* AllocTrampolineNear(unsigned char* stub)
{
    const uintptr_t step = 0x10000;
    uintptr_t lo = ((uintptr_t)stub & ~(uintptr_t)0xFFFF) - 0x40000000ULL;
    uintptr_t hi = ((uintptr_t)stub & ~(uintptr_t)0xFFFF) + 0x40000000ULL;
    for (uintptr_t a = lo; a < hi; a += step)
    {
        void* p = VirtualAlloc((void*)a, 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
        if (p) return (unsigned char*)p;
    }
    return nullptr;
}

extern "C" bool NyxHook_Install()
{
    for (int i = 0; i < 300 && !GetModuleHandleA("cimgui.dll"); ++i) Sleep(100);
    HMODULE hm = GetModuleHandleA("cimgui.dll");
    if (!hm)
    {
        NyxLog("hook: cimgui.dll not loaded");
        return false;
    }
    FARPROC p = GetProcAddress(hm, "igBegin");
    if (!p)
    {
        NyxLog("hook: igBegin export not found");
        return false;
    }
    unsigned char* stub = (unsigned char*)p;
    if (stub[0] != 0xE9)
    {
        NyxLog("hook: unexpected igBegin stub byte %02X", stub[0]);
        return false;
    }
    int32_t rel = 0;
    memcpy(&rel, stub + 1, 4);
    g_origBegin = (igBegin_t)(stub + 5 + rel);

    g_getCurrentWindow = (igGetCurrentWindow_t)GetProcAddress(hm, "igGetCurrentWindow");
    if (!g_getCurrentWindow)
        g_getCurrentWindow = (igGetCurrentWindow_t)GetProcAddress(hm, "igGetCurrentWindowRead");
    g_hideWindow = (igSetWindowHidden_t)GetProcAddress(hm, "igSetWindowHiddenAndSkipItemsForCurrentFrame");
    NyxLog("hook: hide api getCurrentWindow=%p hideWindow=%p", (void*)g_getCurrentWindow, (void*)g_hideWindow);

    intptr_t delta = (intptr_t)&Hooked_igBegin - (intptr_t)(stub + 5);
    if (delta > 0x7FFFFFFFLL || delta < -0x7FFFFFFFLL)
    {
        // our module landed >2GB away: place a mov rax,imm64;jmp rax thunk next to cimgui
        unsigned char* thunk = AllocTrampolineNear(stub);
        if (!thunk)
        {
            NyxLog("hook: no memory near cimgui.dll for trampoline");
            return false;
        }
        uint8_t* target = (uint8_t*)&Hooked_igBegin;
        unsigned char code[12] = { 0x48, 0xB8 };
        memcpy(code + 2, &target, 8);
        code[10] = 0xFF; code[11] = 0xE0;
        memcpy(thunk, code, 12);
        FlushInstructionCache(GetCurrentProcess(), thunk, 12);
        delta = (intptr_t)thunk - (intptr_t)(stub + 5);
        NyxLog("hook: trampoline at %p", thunk);
    }
    if (delta > 0x7FFFFFFFLL || delta < -0x7FFFFFFFLL)
    {
        NyxLog("hook: still out of rel32 range");
        return false;
    }

    DWORD old = 0;
    if (!VirtualProtect(stub, 5, PAGE_EXECUTE_READWRITE, &old))
    {
        NyxLog("hook: VirtualProtect failed %lu", GetLastError());
        return false;
    }
    int32_t nd = (int32_t)delta;
    memcpy(stub + 1, &nd, 4);
    VirtualProtect(stub, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), stub, 5);

    LoadSuppressList(true);
    InterlockedExchange(&g_installed, 1);
    NyxLog("hook: igBegin hooked (orig=%p)", (void*)g_origBegin);
    return true;
}
