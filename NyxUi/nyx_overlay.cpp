// NyxUi.dll - transparent clickable overlay that renders the Nyx Panel menu
// (nyx_ui_imgui.cpp) inside the emulator process and binds it to the Client.dll
// settings object (FUN_180001dc6() -> Settings*, offsets from rea-work).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <dwmapi.h>
#include <wincodec.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cstdint>
#include <vector>
#include <atomic>
#include <tlhelp32.h>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "nyx_ui_imgui.h"
#include "nyx_esp_render.h"
#include "nyx_aim_readonly.h"

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);
extern "C" bool NyxHook_Install();

// ------------------------------------------------------------------ logging
void NyxLog(const char* fmt, ...)
{
    char path[MAX_PATH];
    GetTempPathA(MAX_PATH, path);
    strcat_s(path, "nyxui.log");
    FILE* f = nullptr;
    if (fopen_s(&f, path, "a") == 0 && f)
    {
        SYSTEMTIME t; GetLocalTime(&t);
        fprintf(f, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
        va_list ap; va_start(ap, fmt);
        vfprintf(f, fmt, ap);
        va_end(ap);
        fputc('\n', f);
        fclose(f);
    }
}

// ------------------------------------------------------------------ d3d / window
static ID3D11Device*           g_dev = nullptr;
static ID3D11DeviceContext*    g_ctx = nullptr;
static IDXGISwapChain*         g_swap = nullptr;
static ID3D11RenderTargetView* g_rtv = nullptr;
static HWND                    g_hwnd = nullptr;
static int  g_w = 0, g_h = 0;
static bool g_show = false;
static bool g_clickable = false;
static bool g_running = true;
static HMODULE g_self = nullptr;
static NyxUiState g_state;

static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;
    switch (msg)
    {
    case WM_LBUTTONDOWN:
    case WM_RBUTTONDOWN:
        SetForegroundWindow(hWnd);
        break;
    case WM_DESTROY:
        g_running = false;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hWnd, msg, wParam, lParam);
}

static bool CreateOverlayWindow()
{
    WNDCLASSEXW wc{ sizeof(wc) };
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = g_self;
    wc.hCursor = LoadCursor(nullptr, IDC_ARROW);
    wc.lpszClassName = L"NyxPanelOverlay";
    RegisterClassExW(&wc); // ok if already registered

    g_w = GetSystemMetrics(SM_CXSCREEN);
    g_h = GetSystemMetrics(SM_CYSCREEN);
    g_hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | WS_EX_LAYERED,
        wc.lpszClassName, L"NyxPanelOverlay", WS_POPUP,
        0, 0, g_w, g_h, nullptr, nullptr, g_self, nullptr);
    if (!g_hwnd) return false;
    // Match the old panel's per-pixel-alpha overlay window. LWA_COLORKEY turns every
    // antialiased edge / soft shadow pixel into a solid dark pixel, which makes the ESP
    // look bold and ragged; DWM glass + LWA_ALPHA 255 preserves the ImGui alpha channel.
    SetLayeredWindowAttributes(g_hwnd, RGB(0, 0, 0), 255, LWA_ALPHA);
    MARGINS margins = { -1 };
    DwmExtendFrameIntoClientArea(g_hwnd, &margins);
    ShowWindow(g_hwnd, SW_SHOWNOACTIVATE);
    UpdateWindow(g_hwnd);
    return true;
}

static bool CreateDeviceD3D()
{
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = g_w;
    sd.BufferDesc.Height = g_h;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 0;   // native monitor refresh rate (e.g. 144 Hz / 240 Hz)
    sd.BufferDesc.RefreshRate.Denominator = 0;
    sd.Flags = 0;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = g_hwnd;
    sd.SampleDesc.Count = 1;
    sd.SampleDesc.Quality = 0;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
        &level, 1, D3D11_SDK_VERSION, &sd, &g_swap, &g_dev, nullptr, &g_ctx);
    if (FAILED(hr))
    {
        NyxLog("D3D11CreateDeviceAndSwapChain failed 0x%08lX", (unsigned long)hr);
        return false;
    }
    ID3D11Texture2D* back = nullptr;
    hr = g_swap->GetBuffer(0, IID_PPV_ARGS(&back));
    if (FAILED(hr) || !back) return false;
    hr = g_dev->CreateRenderTargetView(back, nullptr, &g_rtv);
    back->Release();
    return SUCCEEDED(hr);
}

// ------------------------------------------------------------------ settings binding
// Client.dll (NativeAOT) settings object: FUN_180001dc6() returns Settings* pointer.
// Field offsets: rea-work/decomp/Client (getter/setter pairs, menu drawer call sites).
// NOTE: never call the NativeAOT getters (0x1DC6/0x1DE3/0x1E74/0x1F25/0x5B91/0x5BB1) from
// our Win32 threads: if a class constructor has not run yet, the getter enters the
// class-init helper on an unmanaged thread and corrupts the client's GC state
// (intermittent NyxCli.dll+0x3c0bd GC crash). Instead, mirror the getter's own check:
// cctor state dword at <ctx>+8 must already be 1, then read the static storage directly.
static bool HostReadBytes(uintptr_t address, void* out, size_t len)
{
    if (!address || !out || !len) return false;
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), (const void*)address, out, len, &got) && got == len;
}

static bool NxCctorReady(HMODULE client, uintptr_t ctxRva)
{
    int32_t state = 0;
    return client && HostReadBytes((uintptr_t)client + ctxRva + 8, &state, sizeof(state)) && state == 1;
}

// Direct static-storage equivalents of the client getters.
static uint8_t* NxGetGameState(HMODULE client)         // getter 0x1DE3 -> 0x17D90F0 (cctor ctx 0x17D90E0)
{
    return NxCctorReady(client, 0x17D90E0) ? (uint8_t*)client + 0x17D90F0 : nullptr;
}
static uint8_t* NxGetSettingsStorage(HMODULE client)   // getter 0x1DC6 -> 0x17D8F90 (cctor ctx 0x17D8F80)
{
    return NxCctorReady(client, 0x17D8F80) ? (uint8_t*)client + 0x17D8F90 : nullptr;
}
static uint8_t* NxGetUiState(HMODULE client)           // getter 0x1E74 -> 0x17D92A0 (cctor ctx 0x17D9290)
{
    return NxCctorReady(client, 0x17D9290) ? (uint8_t*)client + 0x17D92A0 : nullptr;
}
static uint8_t* NxGetOffsets(HMODULE client)           // getter 0x1F25 -> 0x17D94E4 (no cctor check)
{
    return (uint8_t*)client + 0x17D94E4;
}
static uint8_t* NxGetEntityTable(HMODULE client)       // getter 0x5B91 -> *(void**)(base+0x17DFCB8), cctor ctx 0x17D90E0
{
    if (!NxCctorReady(client, 0x17D90E0)) return nullptr;
    uintptr_t p = 0;
    return HostReadBytes((uintptr_t)client + 0x17DFCB8, &p, sizeof(p)) ? (uint8_t*)p : nullptr;
}
static uint8_t* NxGetEntityList(HMODULE client)        // getter 0x5BB1 -> *(void**)(base+0x17DFCC0), cctor ctx 0x17D91C0
{
    if (!NxCctorReady(client, 0x17D91C0)) return nullptr;
    uintptr_t p = 0;
    return HostReadBytes((uintptr_t)client + 0x17DFCC0, &p, sizeof(p)) ? (uint8_t*)p : nullptr;
}

// NativeAOT reverse P/Invoke prologue/epilogue helpers (pair 0x14990 / 0x14B30,
// also emitted at the start/end of the exported Load entry point). They register the
// calling thread with the runtime and put it into cooperative GC mode, so calling a
// managed method from one of our CreateThread threads is safe. Without them, doing
// managed allocations/UI work while a GC is in progress lets our unsuspended thread
// mutate the heap under the collector (the NyxCli.dll+0x3c0bd GC walk crash).
struct ReversePInvokeFrame { uintptr_t savedTransitionFrame; uintptr_t savedThread; };
typedef void (*ReversePInvokeFn)(ReversePInvokeFrame*);

static bool NxEnterManaged(HMODULE client, ReversePInvokeFrame* frame)
{
    if (!client || !frame) return false;
    ReversePInvokeFn enter = (ReversePInvokeFn)((uint8_t*)client + 0x14990);
    frame->savedTransitionFrame = 0;
    frame->savedThread = 0;
    enter(frame);
    return true;
}
static void NxLeaveManaged(HMODULE client, ReversePInvokeFrame* frame)
{
    if (!client || !frame) return;
    ReversePInvokeFn leave = (ReversePInvokeFn)((uint8_t*)client + 0x14B30);
    leave(frame);
}

static void*  g_settings = nullptr;
static bool   g_settingsLogged = false;

struct BoolBind { bool NyxUiState::*field; int off; };
static const BoolBind kBoolBinds[] = {
    // Aim tab
    // Aimbot Read Only persists in reserved padding byte 0xd1 of the client settings
    // struct (gap between bool 0xd0 and qword 0xd8; verified unused by client code).
    { &NyxUiState::aimbotReadOnly,    0xd1 }, // Aimbot Read Only (mode 1 dry-run read/log)
    { &NyxUiState::kcsafeSilentAim,   0x2d }, // Silent Aim (Safe)
    { &NyxUiState::UnlimitedAmmo,     0x39 },
    { &NyxUiState::RapidFire,         0x2f },
    { &NyxUiState::NoRecoil,          0x46 },
    { &NyxUiState::FastReload,        0x34 },
    { &NyxUiState::UpPlayer,          0x35 },
    { &NyxUiState::forceaim,          0x8f },
    { &NyxUiState::IgnoreKnocked,     0x44 },
    { &NyxUiState::FOVEnabled,        0xf0 },
    { &NyxUiState::spinbot,           0x93 },
    // Esp tab
    { &NyxUiState::ESPEditor,         0xcf }, // Esp Editor
    { &NyxUiState::HackerTag,         0xcd }, // Detect Hacker
    { &NyxUiState::ESPRGB,            0xcb },
    { &NyxUiState::EspTimer,          0xce }, // Count Valid Match (180s)
    { &NyxUiState::AimTrackLine,      0xcc },
    { &NyxUiState::EspShowDragonLogo, 0x59 }, // Show Nyx Logo
    { &NyxUiState::StreamMode,        0x6c }, // Stream Proof
    { &NyxUiState::ESPLine,           0x58 },
    { &NyxUiState::ESPBox,            0x6e },
    { &NyxUiState::ESPInformation,    0xc4 },
    { &NyxUiState::ESPName,           0xc6 },
    { &NyxUiState::ESPHealth,         0xc7 },
    { &NyxUiState::ESPHealthText,     0xc8 },
    { &NyxUiState::ESPSkeleton,       0xc9 },
    { &NyxUiState::espdistance,       0xc5 },
    { &NyxUiState::EspWeapon,         0x18 },
    // Extras - movement
    { &NyxUiState::flyhack,           0x38 },
    { &NyxUiState::FLYHACKINTTTT,     0x86 },
    { &NyxUiState::FlyHack80xx,       0x85 },
    { &NyxUiState::FLYHACKX400,       0x88 },
    { &NyxUiState::FlyHack50x,        0x81 },
    { &NyxUiState::FlyHack,           0x92 },
    { &NyxUiState::ClimbUpEnabled,    0x79 },
    { &NyxUiState::ClimbUpV2Enabled,  0x7a },
    { &NyxUiState::speedint,          0x50 },
    // Extras - camera
    { &NyxUiState::cameraleftt,       0x99 },
    { &NyxUiState::visionhackkk,      0x9a },
    { &NyxUiState::wallhack,          0x76 },
    // Extras - teleport
    { &NyxUiState::tele,              0x36 },
    { &NyxUiState::ShakeKill,         0x37 },
    { &NyxUiState::DownPlayer,        0x80 },
    { &NyxUiState::undergroundkill,   0x90 },
    { &NyxUiState::Kcspawnkill,       0x78 },
    { &NyxUiState::teliport,          0x77 },
    { &NyxUiState::teliportwall,      0x3a },
    { &NyxUiState::teleportmap,       0x9c },
    // Extras - hooks
    { &NyxUiState::speedext,          0x75 },
    { &NyxUiState::brsutfiree,        0x9d },
    { &NyxUiState::highjumppp,        0x98 },
    { &NyxUiState::EnemyPullEnabled,  0x8c },
    { &NyxUiState::SniperScope,       0x8e },
    // Misc
    { &NyxUiState::AutoLoadConfig,    0x28 },
};

struct FloatBind { float NyxUiState::*field; int off; };
static const FloatBind kFloatBinds[] = {
    { &NyxUiState::RapidFireSpeed,   0x30 },
    { &NyxUiState::FOV,              0x5c },
    { &NyxUiState::EspDrawDistance,  0x64 },
    { &NyxUiState::SpinSpeed,        0x94 },
    { &NyxUiState::ClimbUpV2Value,   0x7c },
};
struct IntBind { float NyxUiState::*field; int off; float lo, hi; };
static const IntBind kIntBinds[] = {
    { &NyxUiState::AimMaxDistance,   0x40, 0.0f, 1000.0f },
    { &NyxUiState::AimbotSmoothness, 0x48, 0.0f, 100.0f },
};

static void* GetSettings()
{
    if (g_settings) return g_settings;
    HMODULE client = GetModuleHandleA("NyxCli.dll");
    if (!client) client = GetModuleHandleA("Client.dll");
    if (!client) return nullptr;
    // Read the static storage directly once the client has run its own cctor.
    void* st = NxGetSettingsStorage(client);
    if (!st) return nullptr;
    g_settings = st;
    if (!g_settingsLogged)
    {
        g_settingsLogged = true;
        NyxLog("settings ptr = %p (Client.dll=%p)", g_settings, client);
    }
    return g_settings;
}

static constexpr int kOffEspInfo = 0xc4;
static constexpr int kOffEspName = 0xc6;

static void SyncFromSettings(void* st)
{
    uint8_t* p = (uint8_t*)st;
    for (const BoolBind& b : kBoolBinds)
    {
        // 0xc6 is driven by SyncToSettings/EnsureNameRead (the client must keep
        // reading Player_Name while the info pill is shown); do not pull it back
        // into the UI toggle.
        if (b.off == kOffEspName) continue;
        g_state.*(b.field) = p[b.off] != 0;
    }
    for (const FloatBind& f : kFloatBinds) g_state.*(f.field) = *(float*)(p + f.off);
    for (const IntBind& i : kIntBinds)
    {
        float v = (float)*(int32_t*)(p + i.off);
        if (v < i.lo) v = i.lo;
        if (v > i.hi) v = i.hi;
        g_state.*(i.field) = v;
    }
    static bool snap = false;
    if (!snap)
    {
        snap = true;
        NyxLog("sync: silent=%d norecoil=%d fovEnabled=%d espLine=%d rapid=%d | fov=%.1f aimDist=%.0f smooth=%.1f rapidSpeed=%.1f spin=%.1f",
            (int)g_state.kcsafeSilentAim, (int)g_state.NoRecoil, (int)g_state.FOVEnabled,
            (int)g_state.ESPLine, (int)g_state.RapidFire, g_state.FOV, g_state.AimMaxDistance,
            g_state.AimbotSmoothness, g_state.RapidFireSpeed, g_state.SpinSpeed);
    }
}

// Aimbot Read Only owns the aim path while enabled: force the competing Aim tab
// features off in UI state and settings (aimMode is UI-only; the other two bind
// to client settings 0x2d / 0x8f).
static void EnforceAimReadOnlyOverrides(NyxUiState& s)
{
    if (!s.aimbotReadOnly) return;
    s.aimMode = 0;
    s.kcsafeSilentAim = false;
    s.forceaim = false;
}

static void SyncToSettings(void* st)
{
    uint8_t* p = (uint8_t*)st;
    for (const BoolBind& b : kBoolBinds)
    {
        uint8_t want = g_state.*(b.field) ? 1 : 0;
        // The client's sync loop only reads Player_Name into entity+0x08 while
        // its Config.ESPName byte (0xc6) is non-zero. The old ESP info pill always
        // shows the player name whenever ESP Information is enabled, and the
        // client's own renderer is disabled, so keep that read enabled.
        if (b.off == kOffEspName) want = (g_state.ESPInformation || g_state.ESPName) ? 1 : 0;
        else if (g_state.aimbotReadOnly &&
                 (b.field == &NyxUiState::kcsafeSilentAim || b.field == &NyxUiState::forceaim))
            want = 0;
        if (p[b.off] != want) { NyxLog("set off=0x%x = %d", b.off, (int)want); p[b.off] = want; }
    }
    for (const FloatBind& f : kFloatBinds)
    {
        float want = g_state.*(f.field);
        float* dst = (float*)(p + f.off);
        if (*dst != want) { NyxLog("set off=0x%x = %.2f", f.off, want); *dst = want; }
    }
    for (const IntBind& i : kIntBinds)
    {
        int32_t want = (int32_t)(g_state.*(i.field) + 0.5f);
        int32_t* dst = (int32_t*)(p + i.off);
        if (*dst != want) { NyxLog("set off=0x%x = %d", i.off, (int)want); *dst = want; }
    }
}

// Keep the client's Player_Name read enabled even while the panel is closed
// (SyncToSettings only runs when the menu is visible).
static void EnsureNameRead(void* st)
{
    if (!st) return;
    uint8_t* p = (uint8_t*)st;
    if ((g_state.ESPInformation || g_state.ESPName) && p[kOffEspName] == 0)
    {
        NyxLog("force off=0x%x = 1 (name read)", kOffEspName);
        p[kOffEspName] = 1;
    }
}

// ------------------------------------------------------------------ WIC texture & font loader
static bool FileExistsA(const char* p)
{
    DWORD attr = GetFileAttributesA(p);
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static bool ResolveAssetPath(const char* fileName, char outPath[MAX_PATH])
{
    const char* roots[] = {
        "C:\\Users\\EXO\\Desktop\\nyx panel\\ui\\assets\\",
        "C:\\Users\\EXO\\Desktop\\nyx panel\\bin\\x64\\Release\\net472\\ui\\assets\\",
        "C:\\Users\\EXO\\Desktop\\nyx ui\\nyx_ui_imGUI\\assets\\textures\\",
        "C:\\Users\\EXO\\Desktop\\nyx ui\\nyx_ui_imGUI\\assets\\fonts\\",
    };
    for (const char* root : roots)
    {
        std::snprintf(outPath, MAX_PATH, "%s%s", root, fileName);
        if (FileExistsA(outPath)) return true;
    }
    return false;
}

static ID3D11ShaderResourceView* LoadTextureWIC(const char* pathA)
{
    if (!g_dev || !pathA) return nullptr;
    wchar_t pathW[MAX_PATH]{};
    MultiByteToWideChar(CP_UTF8, 0, pathA, -1, pathW, MAX_PATH);

    IWICImagingFactory* factory = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))))
        return nullptr;

    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* conv = nullptr;
    ID3D11ShaderResourceView* srv = nullptr;

    if (SUCCEEDED(factory->CreateDecoderFromFilename(pathW, nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder)) &&
        SUCCEEDED(decoder->GetFrame(0, &frame)) &&
        SUCCEEDED(factory->CreateFormatConverter(&conv)) &&
        SUCCEEDED(conv->Initialize(frame, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
    {
        UINT w = 0, h = 0;
        conv->GetSize(&w, &h);
        if (w > 0 && h > 0)
        {
            std::vector<uint8_t> pixels(static_cast<size_t>(w) * h * 4);
            if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(pixels.size()), pixels.data())))
            {
                D3D11_TEXTURE2D_DESC td{};
                td.Width = w;
                td.Height = h;
                td.MipLevels = 1;
                td.ArraySize = 1;
                td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
                td.SampleDesc.Count = 1;
                td.Usage = D3D11_USAGE_DEFAULT;
                td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

                D3D11_SUBRESOURCE_DATA init{};
                init.pSysMem = pixels.data();
                init.SysMemPitch = w * 4;

                ID3D11Texture2D* tex = nullptr;
                if (SUCCEEDED(g_dev->CreateTexture2D(&td, &init, &tex)) && tex)
                {
                    D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
                    srvd.Format = td.Format;
                    srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
                    srvd.Texture2D.MipLevels = 1;
                    g_dev->CreateShaderResourceView(tex, &srvd, &srv);
                    tex->Release();
                }
            }
        }
    }
    if (conv) conv->Release();
    if (frame) frame->Release();
    if (decoder) decoder->Release();
    factory->Release();
    return srv;
}

static void SetupFonts()
{
    ImGuiIO& io = ImGui::GetIO();
    ImFontConfig cfg{};
    cfg.OversampleH = 3;
    cfg.OversampleV = 2;
    cfg.PixelSnapH  = true;

    // Exact Windows 11 fonts + bundled Cinzel display font, rasterized crisp for 1080p/1440p/4K.
    const float fScale = g_state.uiScale;
    const char* uiRegular = FileExistsA("C:\\Windows\\Fonts\\SegUIVar.ttf")
        ? "C:\\Windows\\Fonts\\SegUIVar.ttf" : "C:\\Windows\\Fonts\\segoeui.ttf";
    const char* uiBold = "C:\\Windows\\Fonts\\segoeuib.ttf";
    const char* uiMono = FileExistsA("C:\\Windows\\Fonts\\CascadiaCode.ttf")
        ? "C:\\Windows\\Fonts\\CascadiaCode.ttf" : "C:\\Windows\\Fonts\\consola.ttf";

    char cinzelPath[MAX_PATH]{};
    const bool hasCinzel = ResolveAssetPath("Cinzel-Variable.ttf", cinzelPath);

    ImFont* fBody    = io.Fonts->AddFontFromFileTTF(uiRegular, 14.5f * fScale, &cfg);
    ImFont* fBold    = io.Fonts->AddFontFromFileTTF(uiBold,    15.0f * fScale, &cfg);
    ImFont* fSmall   = io.Fonts->AddFontFromFileTTF(uiRegular, 12.6f * fScale, &cfg);
    ImFont* fDisplay = io.Fonts->AddFontFromFileTTF(hasCinzel ? cinzelPath : uiBold, 20.0f * fScale, &cfg);
    ImFont* fMono    = io.Fonts->AddFontFromFileTTF(uiMono,    12.5f * fScale, &cfg);
    if (!fBody) fBody = io.Fonts->AddFontDefault();

    g_state.fontBody    = fBody;
    g_state.fontBold    = fBold ? fBold : fBody;
    g_state.fontSmall   = fSmall ? fSmall : fBody;
    g_state.fontDisplay = fDisplay ? fDisplay : g_state.fontBold;
    g_state.fontMono    = fMono ? fMono : g_state.fontSmall;

    // Map the old-fork widget slots used by the new menu to the new UI fonts, then
    // add the old panel's embedded ESP fonts (Poppins 20/18, NotoRegular 16) unchanged.
    NyxEsp_SetFonts(g_state.fontBody, g_state.fontSmall);
    NyxEsp_LoadOldFonts(io.Fonts);

    NyxLog("fonts loaded: scale=%.2f cinzel=%d (%s) oldEspFonts=1", fScale, (int)hasCinzel, uiRegular);
}

static void SetupTextures()
{
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    char bannerPath[MAX_PATH]{}, logoPath[MAX_PATH]{};
    if (ResolveAssetPath("nyx-banner.jpg", bannerPath))
    {
        g_state.texBanner = (ImTextureID)LoadTextureWIC(bannerPath);
        NyxLog("texBanner=%p (%s)", g_state.texBanner, bannerPath);
    }
    if (ResolveAssetPath("nyx-logo-256.png", logoPath))
    {
        g_state.texLogo = (ImTextureID)LoadTextureWIC(logoPath);
        NyxLog("texLogo=%p (%s)", g_state.texLogo, logoPath);
    }
}

// ------------------------------------------------------------------ main loop
static DWORD WINAPI HookThread(LPVOID) { NyxHook_Install(); return 0; }

// The rebranded NativeAOT client (NyxCli.dll) still has its own ImGui ESP renderer at
// RVA 0x47e310, called once per frame from its frame/render routine (0x48229b). The
// old panel's render block in NyxEsp_Render already draws all ESP from the same client
// data, so neutralize the client's own renderer to avoid double boxes/lines/skeletons.
static DWORD WINAPI DisableRebrandEspThread(LPVOID)
{
    HMODULE client = nullptr;
    for (int i = 0; i < 200 && !client; ++i)
    {
        client = GetModuleHandleA("NyxCli.dll");
        if (!client) client = GetModuleHandleA("Client.dll");
        if (!client) Sleep(100);
    }
    if (!client) { NyxLog("rebrand-esp: client module not found"); return 0; }

    // Expected prologue: push rbp; push r15; push r14; push r13; push r12; push rdi; push rsi; push rbx
    static const unsigned char kExpected[12] = {
        0x55, 0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x57, 0x56, 0x53
    };
    unsigned char* fn = (unsigned char*)client + 0x47E310;
    unsigned char head[12] = {};
    SIZE_T got = 0;
    if (!ReadProcessMemory(GetCurrentProcess(), fn, head, sizeof(head), &got) || got != sizeof(head))
    {
        NyxLog("rebrand-esp: cannot read 0x47e310");
        return 0;
    }
    if (head[0] == 0xC3)
    {
        NyxLog("rebrand-esp: already disabled (%p)", (void*)fn);
        return 0;
    }
    if (memcmp(head, kExpected, sizeof(kExpected)) != 0)
    {
        NyxLog("rebrand-esp: unexpected prologue at %p: %02X %02X %02X %02X %02X %02X %02X %02X",
               (void*)fn, head[0], head[1], head[2], head[3], head[4], head[5], head[6], head[7]);
        return 0;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(fn, 1, PAGE_EXECUTE_READWRITE, &oldProt))
    {
        NyxLog("rebrand-esp: VirtualProtect failed %lu", GetLastError());
        return 0;
    }
    *fn = 0xC3; // ret: skip client's own ESP drawing, keep caller/frame logic intact
    FlushInstructionCache(GetCurrentProcess(), fn, 1);
    VirtualProtect(fn, 1, oldProt, &oldProt);
    NyxLog("rebrand-esp: disabled client ESP renderer at %p (Client=%p)", (void*)fn, (void*)client);
    return 0;
}

// Map the new NyxUi state/settings onto the old panel's ESP globals.
static void PushEspConfig(const NyxUiState& s)
{
    NyxEspConfig cfg{};
    cfg.line       = s.ESPLine;
    cfg.info       = s.ESPInformation;
    cfg.boxV1      = s.ESPBox && (s.ESPBoxStyle != 0); // Full / Rounded -> V1 box
    cfg.boxV2      = s.ESPBox && (s.ESPBoxStyle == 0); // Cornered -> V2 corner box
    cfg.boxFilled  = s.ESPBoxFilled;
    cfg.bones      = s.ESPSkeleton;
    cfg.showInvis  = false;
    cfg.rgb        = s.ESPRGB;
    cfg.lineType   = s.ESPLinePosition;
    cfg.lineType1  = s.ESPLineStyle;
    cfg.maxDistance = s.EspDrawDistance;
    cfg.lineWidth  = s.ESPLineWidth;
    cfg.rgbSpeed   = 1.0f;
    cfg.boxColorV1    = s.ESPBoxColor;
    cfg.boxColorV2    = s.ESPBoxColor;
    cfg.distanceColor = s.ESPNameColor;
    cfg.lineColor     = s.ESPLineColor;
    cfg.nameColor     = s.ESPNameColor;
    cfg.bonesColor    = s.ESPSkeletonColor;
    cfg.boxFillColor  = s.ESPBoxColor;
    cfg.healthColor   = s.ESPHealthColor;
    NyxEsp_SetConfig(cfg);
}

// Locate the BlueStacks game window: classic class name first, then any visible
// top-level window owned by HD-Player.exe (BlueStacks 5 uses a different class).
// NOTE: never call GetWindowText inside the EnumWindows callback â€” it sends WM_GETTEXT to
// other processes and hangs on a wedged window (that's what killed the previous diag run).
struct BsFindCtx { DWORD pid; HWND best; bool bestQt; };
static BOOL CALLBACK BsFindProc(HWND h, LPARAM lp)
{
    BsFindCtx* c = (BsFindCtx*)lp;
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    if (pid != c->pid || !IsWindowVisible(h)) return TRUE;
    char cls[128] = {0};
    GetClassNameA(h, cls, 128);
    if (lstrcmpiA(cls, "NyxPanelOverlay") == 0 || lstrcmpiA(cls, "Overlay") == 0) return TRUE;
    if (strstr(cls, "QWindow"))
    {
        if (!c->bestQt) { c->best = h; c->bestQt = true; }
        return TRUE;
    }
    if (!c->best && !c->bestQt) c->best = h;
    return TRUE;
}
static HWND FindBlueStacksGameWindow(HWND top)
{
    if (!top) return nullptr;
    // Old panel used the child "HD-Player" render window (its rect is the game
    // viewport, excluding the BlueStacks title bar / window borders). In BlueStacks 5
    // the child is class "BlueStacksApp" / title "HD-Player" inside the Qt top-level.
    HWND child = FindWindowExA(top, nullptr, "BlueStacksApp", nullptr);
    if (!child) child = FindWindowExA(top, nullptr, nullptr, "HD-Player");
    if (!child)
    {
        char cls[128] = {0};
        GetClassNameA(top, cls, sizeof(cls) - 1);
        if (strstr(cls, "BlueStacksApp")) return top;
    }
    return child ? child : top;
}
static HWND FindBlueStacksWindow()
{
    DWORD targetPid = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE)
    {
        PROCESSENTRY32 pe; pe.dwSize = sizeof(pe);
        if (Process32First(snap, &pe))
        {
            do {
                if (lstrcmpiW(pe.szExeFile, L"HD-Player.exe") == 0) { targetPid = pe.th32ProcessID; break; }
            } while (Process32Next(snap, &pe));
        }
        CloseHandle(snap);
    }
    if (!targetPid) return nullptr;
    BsFindCtx ctx = { targetPid, nullptr, false };
    EnumWindows(BsFindProc, (LPARAM)&ctx);
    return FindBlueStacksGameWindow(ctx.best);
}

// Auto ADB connect: after the loader login injects us, run the old PARAXiT client's own
// "Connect" action (FUN_180489130, the Connect button handler). It sets the UI state
// (UiState+0x100) to 1 "Connecting...", starts its ADB coroutine and flips to
// 2 "Connected â€” hooks are active." or 3 "Connection failed.".
static volatile LONG g_adbTriggered = 0;

// On-screen ADB progress card state: 0 hidden, 1 connecting, 2 connected, 3 failed.
static std::atomic<int> g_adbUiState{ 0 };
static std::atomic<unsigned long long> g_adbUiStart{ 0 };
static std::atomic<unsigned long long> g_adbUiDone{ 0 };
static void SetAdbUiState(int st)
{
    unsigned long long now = GetTickCount64();
    if (st == 1) { g_adbUiStart.store(now); g_adbUiDone.store(0); }
    else if (st >= 2) { g_adbUiDone.store(now); }
    g_adbUiState.store(st);
}

// Diagnostic: after ADB connect, watch the client's game-data state.
//   FUN_180001de3() -> GameData object, byte +0x70 = "valid pointer chain / in game"
//   FUN_180001f25() -> static offsets struct: dword[0] = module base from ADB maps, dword[1] = aux
static DWORD WINAPI EngineDiagThread(LPVOID)
{
    HMODULE client = nullptr;
    for (int i = 0; i < 40 && !client; ++i)
    {
        client = GetModuleHandleA("NyxCli.dll");
        if (!client) client = GetModuleHandleA("Client.dll");
        if (!client) Sleep(250);
    }
    if (!client) return 0;
    int lastGs = -2;
    unsigned lastBase = 0, lastAux = 0;
    unsigned lastLp = 0; float lastPx = 0, lastPy = 0, lastPz = 0;
    int lastEc = -2; unsigned lastFirst = 0;
    int lastTe = -1, lastS0 = -1, lastS1 = -1, lastS2 = -1, lastF2e = -1, lastF2f = -1, lastEsp = -1;
    unsigned long long lastGhW = 0; int lastGw = -1, lastGh = -1; float lastAimDist = -1;
    for (int i = 0; i < 150; ++i)
    {
        Sleep(2000);
        int gs = -1;
        unsigned base = 0, aux = 0;
        __try
        {
            uint8_t* o = NxGetGameState(client);
            if (o) gs = *(unsigned char*)(o + 0x70);
        }
        __except (EXCEPTION_EXECUTE_HANDLER) { gs = -1; }
        __try
        {
            uint8_t* p = NxGetOffsets(client);
            if (p) { base = *(unsigned*)p; aux = *(unsigned*)(p + 4); }
        }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
        if (gs != lastGs || base != lastBase || aux != lastAux)
        {
            lastGs = gs; lastBase = base; lastAux = aux;
            NyxLog("engine: gameState=%d base=0x%08X aux=0x%08X", gs, base, aux);
        }
        if (gs == 1)
        {
            static int wndDumped = 0;
            if (!wndDumped)
            {
                wndDumped = 1;
                EnumWindows([](HWND h, LPARAM) -> BOOL {
                    char cls[128] = {0};
                    GetClassNameA(h, cls, 128);
                    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
                    NyxLog("engine: wnd 0x%p vis=%d pid=%u class='%s'",
                           (void*)h, (int)IsWindowVisible(h), pid, cls);
                    return TRUE;
                }, 0);
                NyxLog("engine: wnd FindWindow(Overlay)=0x%p FindWindow(BlueStacksApp)=0x%p",
                       (void*)FindWindowA(nullptr, "Overlay"), (void*)FindWindowA("BlueStacksApp", nullptr));
                HWND fbw = FindBlueStacksWindow();
                char fcls[128] = {0}, fttl[128] = {0};
                if (fbw) { GetClassNameA(fbw, fcls, 128); GetWindowTextA(fbw, fttl, 128); }
                NyxLog("engine: wnd FindBlueStacksWindow=0x%p class='%s' title='%s'", (void*)fbw, fcls, fttl);
            }
            unsigned lp = 0;
            float px = 0, py = 0, pz = 0;
            __try
            {
                uint8_t* o = NxGetGameState(client);
                lp = *(unsigned*)(o + 0xb8);
                px = *(float*)(o + 0xc0);
                py = *(float*)(o + 0xc4);
                pz = *(float*)(o + 0xc8);
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
            if (lp != lastLp || px != lastPx || py != lastPy || pz != lastPz)
            {
                lastLp = lp; lastPx = px; lastPy = py; lastPz = pz;
                NyxLog("engine: localPlayer=0x%08X pos=(%.1f,%.1f,%.1f)", lp, px, py, pz);
            }
            // Entity array built by FUN_18047b920(world, piVar9[8]) in the poll thread:
            //   singleton = FUN_180005bb1(); builder = *(singleton+8); count = *(int*)(builder+0x10);
            //   storage = *(builder+8) (NativeAOT int[] -> elements start at +0x10)
            int ec = -1; unsigned first = 0;
            __try
            {
                void* s1 = NxGetEntityList(client);
                if (s1)
                {
                    void* b1 = *(void**)((uint8_t*)s1 + 8);
                    if (b1)
                    {
                        ec = *(int*)((uint8_t*)b1 + 0x10);
                        void* arr = *(void**)((uint8_t*)b1 + 8);
                        if (arr) first = *(unsigned*)((uint8_t*)arr + 0x10);
                    }
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) { ec = -1; }
            if (ec != lastEc || first != lastFirst)
            {
                lastEc = ec; lastFirst = first;
                NyxLog("engine: entityList count=%d first=0x%08X", ec, first);
            }
            // Entity table = *(FUN_180005b91()+8): D+8 -> B (tables); B+8 -> buckets array
            // (len int32 @+8, slots @+0x10, 8B each); Node: +8 value*, +0x10 next*, +0x18 key (low32=entity), +0x20 hash.
            // Value: +0x20 state (0/1/2), +0x28 id, +0x2e alive, +0x2f dead, +0x38/+0x3c/+0x40 pos.
            // ESP filter (F_18047e310): id != 0 && +0x2f == 0 && +0x2e != 0  (== state==1 && id!=0 && !dead)
            int te = -1, s0 = 0, s1 = 0, s2 = 0, sOther = 0, f2e = 0, f2f = 0, esp = 0, nb = 0;
            unsigned skey = 0, sid = 0;
            int sst = 0, sf2e = 0, sf2f = 0;
            float sx = 0, sy = 0, sz = 0;
            bool haveSample = false, sampleEligible = false;
            __try
            {
                void* t1 = NxGetEntityTable(client);
                void* dict = t1 ? *(void**)((uint8_t*)t1 + 8) : nullptr;
                void* tbl = dict ? *(void**)((uint8_t*)dict + 8) : nullptr;
                void* arr = tbl ? *(void**)((uint8_t*)tbl + 8) : nullptr;
                if (arr)
                {
                    int len = *(int*)((uint8_t*)arr + 8);
                    if (len >= 0 && len <= 0x100000)
                    {
                        nb = len;
                        te = 0;
                        for (int bi = 0; bi < nb && te < 100000; ++bi)
                        {
                            void* e = *(void**)((uint8_t*)arr + 0x10 + (size_t)bi * 8);
                            for (int guard = 0; e && guard < 4096 && te < 100000; ++guard)
                            {
                                void* val = *(void**)((uint8_t*)e + 8);
                                if (val)
                                {
                                    int st = *(int*)((uint8_t*)val + 0x20);
                                    unsigned id = *(unsigned*)((uint8_t*)val + 0x28);
                                    unsigned char b2e = *(unsigned char*)((uint8_t*)val + 0x2e);
                                    unsigned char b2f = *(unsigned char*)((uint8_t*)val + 0x2f);
                                    if (st == 0) ++s0; else if (st == 1) ++s1;
                                    else if (st == 2) ++s2; else ++sOther;
                                    if (b2e) ++f2e;
                                    if (b2f) ++f2f;
                                    bool eligible = (id != 0 && b2f == 0 && b2e != 0);
                                    if (eligible) ++esp;
                                    if (!haveSample || (eligible && !sampleEligible))
                                    {
                                        haveSample = true;
                                        sampleEligible = eligible;
                                        skey = (unsigned)(*(unsigned long long*)((uint8_t*)e + 0x18) & 0xFFFFFFFFull);
                                        sid = id; sst = st; sf2e = b2e; sf2f = b2f;
                                        sx = *(float*)((uint8_t*)val + 0x38);
                                        sy = *(float*)((uint8_t*)val + 0x3c);
                                        sz = *(float*)((uint8_t*)val + 0x40);
                                    }
                                    ++te;
                                }
                                e = *(void**)((uint8_t*)e + 0x10);
                            }
                        }
                    }
                }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) { te = -1; }
            if (te != lastTe || s0 != lastS0 || s1 != lastS1 || s2 != lastS2 ||
                f2e != lastF2e || f2f != lastF2f || esp != lastEsp)
            {
                lastTe = te; lastS0 = s0; lastS1 = s1; lastS2 = s2;
                lastF2e = f2e; lastF2f = f2f; lastEsp = esp;
                NyxLog("engine: table n=%d s0=%d s1=%d s2=%d oth=%d f2e=%d f2f=%d esp=%d nb=%d sample key=%08X id=%08X st=%d f2e=%d f2f=%d pos=(%.1f,%.1f,%.1f)",
                       te, s0, s1, s2, sOther, f2e, f2f, esp, nb,
                       skey, sid, sst, sf2e, sf2f, sx, sy, sz);
            }
            // Layout gates: game HWND (G+0x60) and screen W/H (G+0x68/0x6c) are written only by
            // FUN_180485530, which needs G+0x60 valid. If 0 -> ESP clip rect (param_1+0x218/0x220) and
            // w2s size stay 0 -> every ESP draw command skipped. Also settings[0x64] esp max dist, [0x5c] fov.
            unsigned long long ghw = 0; int gw = 0, gh = 0; float aimDist = 0, fovRad = 0;
            __try
            {
                uint8_t* o = NxGetGameState(client);
                ghw = *(unsigned long long*)(o + 0x60);
                gw = *(int*)(o + 0x68);
                gh = *(int*)(o + 0x6c);
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
            __try
            {
                uint8_t* s = NxGetSettingsStorage(client);
                if (s) { aimDist = *(float*)(s + 0x64); fovRad = *(float*)(s + 0x5c); }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
            HWND realBs = FindBlueStacksWindow();
            if (realBs != nullptr && ghw != (unsigned long long)(uintptr_t)realBs)
            {
                __try
                {
                    uint8_t* o = NxGetGameState(client);
                    if (o) *(unsigned long long*)(o + 0x60) = (unsigned long long)(uintptr_t)realBs;
                }
                __except (EXCEPTION_EXECUTE_HANDLER) {}
                NyxLog("engine: healed G+0x60 = 0x%llX (was 0x%llX)", (unsigned long long)(uintptr_t)realBs, ghw);
            }
            if ((unsigned long long)realBs != lastGhW || gw != lastGw || gh != lastGh || aimDist != lastAimDist)
            {
                lastGhW = (unsigned long long)realBs; lastGw = gw; lastGh = gh; lastAimDist = aimDist;
                NyxLog("engine: layout ghwnd=0x%llX realBs=0x%llX gw=%d gh=%d aimDist=%.1f fov=%.1f",
                       ghw, (unsigned long long)realBs, gw, gh, aimDist, fovRad);
            }
        }
    }
    return 0;
}

static DWORD WINAPI AdbConnectThread(LPVOID)
{
    HMODULE client = nullptr;
    for (int i = 0; i < 120 && !client; ++i) // up to 30 s
    {
        client = GetModuleHandleA("NyxCli.dll");
        if (!client) client = GetModuleHandleA("Client.dll");
        if (!client) Sleep(250);
    }
    if (!client) { NyxLog("adb: client module not found, auto connect skipped"); return 0; }
    Sleep(4000); // let the client finish its startup before starting ADB
    if (InterlockedCompareExchange(&g_adbTriggered, 1, 0) != 0) return 0;

    typedef void  (*ConnectFn)(void);
    ConnectFn fn = (ConnectFn)((uint8_t*)client + 0x489130);        // Connect button handler

    void* ui = nullptr;
    if (NxCctorReady(client, 0x17D9290)) ui = (uint8_t*)client + 0x17D92A0; // UiState static storage (getter 0x1E74)
    NyxLog("adb: ui state ptr = %p", ui);

    // Enter managed mode before invoking the client's managed Connect handler from this
    // native thread (see NxEnterManaged); leave on every exit path.
    ReversePInvokeFrame revFrame{};
    NxEnterManaged(client, &revFrame);

    NyxLog("adb: invoking client Connect handler at %p", fn);
    SetAdbUiState(1);
    __try { fn(); }
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        NxLeaveManaged(client, &revFrame);
        SetAdbUiState(3);
        NyxLog("adb: Connect handler exception 0x%08X", GetExceptionCode());
        return 0;
    }
    NxLeaveManaged(client, &revFrame);

    int last = -1;
    for (int i = 0; i < 120; ++i) // poll up to 60 s
    {
        Sleep(500);
        int s = -1;
        __try { if (ui) s = *(int*)((uint8_t*)ui + 0x100); }
        __except (EXCEPTION_EXECUTE_HANDLER) { s = -1; }
        if (s != last)
        {
            last = s;
            NyxLog("adb: state=%d", s);
            if (s == 2)
            {
                NyxLog("adb: connected");
                SetAdbUiState(2);
                DWORD tid = 0;
                HANDLE h = CreateThread(nullptr, 0, EngineDiagThread, nullptr, 0, &tid);
                if (h) CloseHandle(h);
                MessageBoxA(nullptr, "ADB connected", "Nyx Panel",
                    MB_OK | MB_ICONINFORMATION | MB_TOPMOST | MB_SETFOREGROUND);
                NyxLog("adb: connected popup dismissed");
                break;
            }
            if (s == 3)
            {
                NyxLog("adb: connection failed");
                SetAdbUiState(3);
                break;
            }
        }
    }
    if (g_adbUiState.load() == 1) SetAdbUiState(3); // timed out while connecting
    return 0;
}

static DWORD WINAPI MainThread(LPVOID)
{
    NyxLog("NyxUi overlay starting (Client.dll=%p)", GetModuleHandleA("Client.dll"));

    if (!CreateOverlayWindow()) { NyxLog("CreateOverlayWindow failed %lu", GetLastError()); return 0; }
    if (!CreateDeviceD3D())     { NyxLog("CreateDeviceD3D failed"); return 0; }
    NyxLog("overlay window %p %dx%d", g_hwnd, g_w, g_h);

    // cimgui hook waits for cimgui.dll on its own thread (never blocks the overlay)
    CreateThread(nullptr, 0, HookThread, nullptr, 0, nullptr);
    // Stop the client's built-in ESP renderer so only the old panel ESP draws.
    CreateThread(nullptr, 0, DisableRebrandEspThread, nullptr, 0, nullptr);
    // auto ADB connect (login -> inject -> client BeginAdbConnect)
    CreateThread(nullptr, 0, AdbConnectThread, nullptr, 0, nullptr);

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    ImGui_ImplWin32_Init(g_hwnd);
    ImGui_ImplDX11_Init(g_dev, g_ctx);

    NyxUi_InitDefaults(g_state);
    // Resolution-aware default UI scale so the panel & fonts match the browser preview
    // visually on 1080p, 1440p ultrawide (3440x1440), and 4K screens.
    if (g_h >= 2000)      g_state.uiScale = 1.55f;
    else if (g_h >= 1350) g_state.uiScale = 1.30f;
    else if (g_h >= 1000) g_state.uiScale = 1.12f;
    else                  g_state.uiScale = 1.00f;
    SetupFonts();
    SetupTextures();

    bool prevDown = false;
    // initial visibility = closed; INSERT opens
    g_show = false;

    while (g_running)
    {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }

        // INSERT (or state.toggleKey) edges toggle menu visibility
        int vk = g_state.toggleKey ? g_state.toggleKey : 0x2D;
        bool down = (GetAsyncKeyState(vk) & 0x8000) != 0;
        if (down && !prevDown)
        {
            g_show = !g_show;
            NyxLog("toggle -> %d", (int)g_show);
        }
        prevDown = down;

        // screen resize (resolution change while running)
        int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
        if (sw != g_w || sh != g_h) { NyxLog("screen size changed %d x %d", sw, sh); } // ignore for now

        // While the menu is closed keep the overlay click-through, but still render/present
        // every frame so the real ESP stays visible on the transparent background draw list.
        if (!g_show)
        {
            if (g_clickable)
            {
                g_clickable = false;
                LONG_PTR ex = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
                ex |= WS_EX_TRANSPARENT;
                SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, ex);
                SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            }
        }
        else
        {
            // Always update ImGui mouse position from real screen cursor so hover /
            // reveal glow and hit-testing work even while WS_EX_TRANSPARENT is set.
            POINT curPt{};
            GetCursorPos(&curPt);
            ScreenToClient(g_hwnd, &curPt);
            const float mx = static_cast<float>(curPt.x);
            const float my = static_cast<float>(curPt.y);

            const float sc = g_state.uiScale;
            const float panelW = 800.0f * sc;
            const float panelH = 600.0f * sc;
            const bool overPanel =
                mx >= g_state.windowPos.x - 10.0f && mx <= g_state.windowPos.x + panelW + 10.0f &&
                my >= g_state.windowPos.y - 10.0f && my <= g_state.windowPos.y + panelH + 10.0f;
            const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;

            // Break the WS_EX_TRANSPARENT <-> WantCaptureMouse deadlock:
            // disable click-through as soon as the cursor enters the panel rect
            // (or while dragging / interacting with any popup).
            static bool g_keepClick = false;
            if (overPanel && lmbDown) g_keepClick = true;
            if (!lmbDown) g_keepClick = false;

            bool wantClick = (overPanel || g_keepClick || g_state.showEspEditor || io.WantCaptureMouse);
            if (wantClick != g_clickable)
            {
                g_clickable = wantClick;
                LONG_PTR ex = GetWindowLongPtrW(g_hwnd, GWL_EXSTYLE);
                if (g_clickable) ex &= ~WS_EX_TRANSPARENT;
                else             ex |= WS_EX_TRANSPARENT;
                SetWindowLongPtrW(g_hwnd, GWL_EXSTYLE, ex);
                SetWindowPos(g_hwnd, HWND_TOPMOST, 0, 0, 0, 0,
                    SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
            }

            if (!g_clickable)
            {
                io.AddMousePosEvent(mx, my);
            }
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        void* st = GetSettings();
        if (st) SyncFromSettings(st);
        EnforceAimReadOnlyOverrides(g_state);
        EnsureNameRead(st);
        PushEspConfig(g_state);

        HMODULE client = GetModuleHandleA("NyxCli.dll");
        if (!client) client = GetModuleHandleA("Client.dll");

        // Aimbot Read Only: read/log-only Mode 1 telemetry (zero memory writes).
        NyxAimReadOnly_Tick(client, g_state.aimbotReadOnly, g_state.key_aimbotReadOnly);
        {
            const NyxAimReadOnlyStatus& ro = NyxAimReadOnly_GetStatus();
            g_state.aimReadOnlyPhase = ro.phase;
            g_state.aimReadOnlyTargetId = ro.targetId;
            g_state.aimReadOnlyAngle = ro.angleDeg;
            g_state.aimReadOnlyDist = ro.distM;
            g_state.aimReadOnlyCalibrated = ro.calibrated;
            g_state.aimReadOnlyStrokes = ro.strokes;
        }

        if (g_show)
        {
            g_state.open = true;
            NyxUi_Render(g_state);
            EnforceAimReadOnlyOverrides(g_state);
            if (st) SyncToSettings(st);
            if (g_state.requestClose) { g_state.requestClose = false; g_show = false; NyxLog("requestClose -> hidden"); }
            PushEspConfig(g_state);
        }

        NyxEsp_Render(client, g_w, g_h);

        // On-screen ADB connection progress card (visible even with the menu closed).
        {
            const int adbState = g_adbUiState.load();
            if (adbState != 0)
            {
                const unsigned long long now = GetTickCount64();
                const unsigned long long t0 = g_adbUiStart.load();
                const unsigned long long t1 = g_adbUiDone.load();
                const float elapsed = t0 ? (float)((now - t0) / 1000.0) : 0.0f;
                const float resultElapsed = (adbState >= 2 && t1) ? (float)((now - t1) / 1000.0) : 0.0f;
                ImVec2 areaMin(0.0f, 0.0f), areaMax(0.0f, 0.0f);
                RECT wr{};
                HWND gameWin = FindBlueStacksWindow();
                if (gameWin && GetWindowRect(gameWin, &wr) && wr.right > wr.left && wr.bottom > wr.top)
                {
                    areaMin = ImVec2((float)wr.left, (float)wr.top);
                    areaMax = ImVec2((float)wr.right, (float)wr.bottom);
                }
                NyxUi_DrawAdbStatus(g_state, adbState, elapsed, resultElapsed, areaMin, areaMax);
                if (adbState >= 2 && resultElapsed > 2.6f) g_adbUiState.store(0);
            }
        }

        ImGui::Render();

        const float clear[4] = { 0.0f, 0.0f, 0.0f, 0.0f }; // = colour key -> transparent
        g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
        g_ctx->ClearRenderTargetView(g_rtv, clear);
        ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
        // No Sleep(1) after Present(1, 0): Windows' coarse 15.6 ms timer granularity turns
        // 60 Hz into ~30 FPS stutter. Present(1, 0) already paces cleanly to native VSync!
        g_swap->Present(1, 0);
    }
    NyxLog("overlay loop exit");
    return 0;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH)
    {
        g_self = hModule;
        DisableThreadLibraryCalls(hModule);
        NyxLog("DllMain attach");
        CreateThread(nullptr, 0, MainThread, nullptr, 0, nullptr);
    }
    return TRUE;
}
