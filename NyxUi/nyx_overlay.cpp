// NyxUi.dll - transparent clickable overlay that renders the Nyx Panel menu
// (nyx_ui_imgui.cpp) inside the emulator process and binds it to the Client.dll
// settings object (FUN_180001dc6() -> Settings*, offsets from rea-work).
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wincodec.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cstdint>
#include <vector>
#include <tlhelp32.h>

#include "imgui.h"
#include "imgui_impl_win32.h"
#include "imgui_impl_dx11.h"
#include "nyx_ui_imgui.h"
#include "nyx_esp.h"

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

// The ESP renderer bakes its (old-panel) shadow textures on this device.
ID3D11Device* NyxOverlay_Device() { return g_dev; }

static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wParam, lParam))
        return true;
    switch (msg)
    {
    // Click-through WITHOUT toggling WS_EX_TRANSPARENT at runtime: re-setting the ex-style
    // on the layered overlay (SetWindowLongPtr + SWP_FRAMECHANGED) made the whole window
    // (ESP included) invisible right after the menu closed. Hit-test is now dynamic.
    case WM_NCHITTEST:
        return g_clickable ? HTCLIENT : HTTRANSPARENT;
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
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
        wc.lpszClassName, L"NyxPanelOverlay", WS_POPUP,
        0, 0, g_w, g_h, nullptr, nullptr, g_self, nullptr);
    if (!g_hwnd) return false;
    // black (RGB 0,0,0) clear colour = fully transparent; everything ImGui draws stays visible
    SetLayeredWindowAttributes(g_hwnd, RGB(0, 0, 0), 0, LWA_COLORKEY);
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
    sd.BufferDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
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
typedef void* (*GetSettingsFn)();
static void*  g_settings = nullptr;
static bool   g_settingsLogged = false;

struct BoolBind { bool NyxUiState::*field; int off; };
static const BoolBind kBoolBinds[] = {
    // Aim tab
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
    // NOTE: the ESP visual toggles (ESPLine/ESPBox/ESPInformation/ESPName/ESPHealth/
    // ESPHealthText/ESPSkeleton/espdistance/EspWeapon/ESPRGB) are NO LONGER written to the
    // client: NyxUi draws the ESP itself in the old panel's style (nyx_esp.cpp) and the
    // client's own ESP flags are zeroed by NyxEsp_DisableParaxit() so the two never overlap.
    { &NyxUiState::ESPEditor,         0xcf }, // Esp Editor
    { &NyxUiState::HackerTag,         0xcd }, // Detect Hacker
    { &NyxUiState::EspTimer,          0xce }, // Count Valid Match (180s)
    { &NyxUiState::AimTrackLine,      0xcc },
    // EspShowDragonLogo (0x59) is NOT written to the client: that flag draws the legacy
    // PARAXiT dragon logo. It is forced off in NyxEsp_DisableParaxit().
    { &NyxUiState::StreamMode,        0x6c }, // Stream Proof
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
    { &NyxUiState::RapidFireSpeed, 0x30 },
    { &NyxUiState::FOV,            0x5c },
    { &NyxUiState::SpinSpeed,      0x94 },
    { &NyxUiState::ClimbUpV2Value, 0x7c },
};
struct IntBind { float NyxUiState::*field; int off; float lo, hi; };
static const IntBind kIntBinds[] = {
    { &NyxUiState::AimMaxDistance,   0x40, 0.0f, 1000.0f },
    { &NyxUiState::AimbotSmoothness, 0x48, 0.0f, 100.0f },
};

static void* GetSettings()
{
    if (g_settings) return g_settings;
    // The client's settings getter (client+0x1DC6) is a managed function: it may only be
    // called from the client's own UI thread. NyxEsp_ClientPump fetches it there and we
    // just read the published pointer (plain memory, no client call from this thread).
    void* s = NyxEsp_Settings();
    if (!s) return nullptr;
    g_settings = s;
    if (!g_settingsLogged)
    {
        g_settingsLogged = true;
        NyxLog("settings ptr = %p (Client.dll=%p)", g_settings, GetModuleHandleA("Client.dll"));
    }
    return g_settings;
}

static void SyncFromSettings(void* st)
{
    uint8_t* p = (uint8_t*)st;
    for (const BoolBind& b : kBoolBinds) g_state.*(b.field) = p[b.off] != 0;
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

static void SyncToSettings(void* st)
{
    uint8_t* p = (uint8_t*)st;
    for (const BoolBind& b : kBoolBinds)
    {
        uint8_t want = g_state.*(b.field) ? 1 : 0;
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

// ------------------------------------------------------------------ WIC texture & font loader
static bool FileExistsA(const char* p)
{
    DWORD attr = GetFileAttributesA(p);
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

static bool ResolveAssetPath(const char* fileName, char outPath[MAX_PATH])
{
    char cand[MAX_PATH];
    // 1) %TEMP%\nyx_ui_assets\ — the panel loader copies the ui assets here on every start
    //    (NyxUi.dll itself is injected from %TEMP%, so this always matches the running exe).
    {
        char tmp[MAX_PATH]{};
        DWORD n = GetTempPathA(MAX_PATH, tmp);
        if (n > 0 && n < MAX_PATH - 32)
        {
            std::snprintf(cand, MAX_PATH, "%snyx_ui_assets\\%s", tmp, fileName);
            if (FileExistsA(cand)) { std::snprintf(outPath, MAX_PATH, "%s", cand); return true; }
        }
    }
    // 2) relative to this DLL and its parent folders (e.g. <repo>\ui\assets\<file>)
    {
        char mod[MAX_PATH]{};
        HMODULE hm = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               (LPCSTR)&ResolveAssetPath, &hm) && hm && GetModuleFileNameA(hm, mod, MAX_PATH))
        {
            char* slash = strrchr(mod, '\\');
            if (slash) *slash = 0;
            for (int up = 0; up < 6 && mod[0]; ++up)
            {
                std::snprintf(cand, MAX_PATH, "%s\\ui\\assets\\%s", mod, fileName);
                if (FileExistsA(cand)) { std::snprintf(outPath, MAX_PATH, "%s", cand); return true; }
                std::snprintf(cand, MAX_PATH, "%s\\%s", mod, fileName);
                if (FileExistsA(cand)) { std::snprintf(outPath, MAX_PATH, "%s", cand); return true; }
                char* s = strrchr(mod, '\\');
                if (!s) break;
                if (s == mod) { mod[1] = 0; break; }
                *s = 0;
            }
        }
    }
    // 3) legacy hard-coded locations
    const char* roots[] = {
        "C:\\Users\\EXO\\Desktop\\nyx panel\\ui\\assets\\",
        "C:\\Users\\EXO\\Desktop\\Nyx panel\\nyx_rebrand\\ui\\assets\\",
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

    // Old-panel ESP fonts (exact same TTFs/sizes the old Nyx panel used):
    //   name      -> Noto Regular 16 px  (FindFontForChar default)
    //   distance  -> Poppins Regular 18 px (font::second_font)
    ImFontConfig ecfg{};
    ecfg.OversampleH = 2;
    ecfg.OversampleV = 1;
    ecfg.PixelSnapH  = true;
    char notoPath[MAX_PATH]{}, popPath[MAX_PATH]{};
    if (ResolveAssetPath("esp-noto-regular.ttf", notoPath))
        g_state.espFontName = io.Fonts->AddFontFromFileTTF(notoPath, 16.0f, &ecfg, io.Fonts->GetGlyphRangesCyrillic());
    if (ResolveAssetPath("esp-poppins-regular.ttf", popPath))
        g_state.espFontDist = io.Fonts->AddFontFromFileTTF(popPath, 18.0f, &ecfg, io.Fonts->GetGlyphRangesCyrillic());
    NyxLog("esp fonts: name=%p dist=%p", (void*)g_state.espFontName, (void*)g_state.espFontDist);

    NyxLog("fonts loaded: scale=%.2f cinzel=%d (%s)", fScale, (int)hasCinzel, uiRegular);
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

// Locate the BlueStacks game window: classic class name first, then any visible
// top-level window owned by HD-Player.exe (BlueStacks 5 uses a different class).
// NOTE: never call GetWindowText inside the EnumWindows callback — it sends WM_GETTEXT to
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
static HWND FindBlueStacksWindow()
{
    HWND w = FindWindowA("BlueStacksApp", nullptr);
    if (w) return w;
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
    return ctx.best;
}

// Auto ADB connect: after the loader login injects us, run the old PARAXiT client's own
// "Connect" action (FUN_180489130, the Connect button handler). It sets the UI state
// (UiState+0x100) to 1 "Connecting...", starts its ADB coroutine and flips to
// 2 "Connected — hooks are active." or 3 "Connection failed.".
static volatile LONG g_adbTriggered = 0;
static volatile LONG g_adbToastPending = 0;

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
    typedef void* (*GetterFn)(void);
    GetterFn getGs = (GetterFn)((uint8_t*)client + 0x1DE3);
    GetterFn getOff = (GetterFn)((uint8_t*)client + 0x1F25);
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
        __try { void* o = getGs(); if (o) gs = *(unsigned char*)((uint8_t*)o + 0x70); }
        __except (EXCEPTION_EXECUTE_HANDLER) { gs = -1; }
        __try { void* p = getOff(); if (p) { base = *(unsigned*)p; aux = *(unsigned*)((uint8_t*)p + 4); } }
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
                void* o = getGs();
                lp = *(unsigned*)((uint8_t*)o + 0xb8);
                px = *(float*)((uint8_t*)o + 0xc0);
                py = *(float*)((uint8_t*)o + 0xc4);
                pz = *(float*)((uint8_t*)o + 0xc8);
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
                typedef void* (*Fn0)(void);
                Fn0 getL = (Fn0)((uint8_t*)client + 0x5BB1);
                void* s1 = getL();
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
                typedef void* (*Fn0)(void);
                Fn0 getT = (Fn0)((uint8_t*)client + 0x5B91);
                void* t1 = getT();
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
                void* o = getGs();
                ghw = *(unsigned long long*)((uint8_t*)o + 0x60);
                gw = *(int*)((uint8_t*)o + 0x68);
                gh = *(int*)((uint8_t*)o + 0x6c);
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
            __try
            {
                typedef void* (*GetSetFn)(void);
                GetSetFn getS = (GetSetFn)((uint8_t*)client + 0x1DC6);
                void* s = getS();
                if (s) { aimDist = *(float*)((uint8_t*)s + 0x64); fovRad = *(float*)((uint8_t*)s + 0x5c); }
            }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
            HWND realBs = FindBlueStacksWindow();
            if (ghw == 0 && realBs != nullptr)
            {
                __try
                {
                    void* o = getGs();
                    *(unsigned long long*)((uint8_t*)o + 0x60) = (unsigned long long)realBs;
                }
                __except (EXCEPTION_EXECUTE_HANDLER) {}
                NyxLog("engine: healed G+0x60 = 0x%llX", (unsigned long long)realBs);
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

    // CRASH FIX: never call the client's managed functions (UiState getter 0x1E74, Connect
    // handler 0x489130) from this thread — that left the client runtime with an untracked
    // thread and its GC died at NyxCli+0x3c0bd ~38 s later. The client-thread pump
    // (NyxEsp_ClientPump, igBegin hook) runs them on the client's own UI thread instead.
    NyxEsp_RequestConnect();

    int last = -1;
    for (int i = 0; i < 240; ++i) // poll up to 120 s
    {
        Sleep(500);
        int s = -1;
        void* ui = NyxEsp_UiState();
        __try { if (ui) s = *(int*)((uint8_t*)ui + 0x100); }
        __except (EXCEPTION_EXECUTE_HANDLER) { s = -1; }
        if (s != last)
        {
            last = s;
            NyxLog("adb: state=%d", s);
            if (s == 2)
            {
                NyxLog("adb: connected");
                InterlockedExchange(&g_adbToastPending, 1);
                break;
            }
            if (s == 3)
            {
                NyxLog("adb: connection failed");
                break;
            }
        }
    }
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

        // Give foreground focus back to the emulator window while the menu is hidden: our
        // overlay only grabs foreground when the menu is clicked, and the client's UI thread
        // (which drives the ESP snapshot pump through the igBegin hook) pauses while its
        // game window is unfocused -> snapshot froze and the ESP stopped updating.
        if (!g_show)
        {
            HWND gh = (HWND)NyxEsp_GameHwnd();
            if (gh && GetForegroundWindow() == g_hwnd) SetForegroundWindow(gh);
        }

        // screen resize (resolution change while running)
        int sw = GetSystemMetrics(SM_CXSCREEN), sh = GetSystemMetrics(SM_CYSCREEN);
        if (sw != g_w || sh != g_h) { NyxLog("screen size changed %d x %d", sw, sh); } // ignore for now

        // Trigger styled top-left Nyx toast notification when ADB connects
        if (InterlockedExchange(&g_adbToastPending, 0) != 0)
        {
            NyxUi_Notify(g_state, "Nyx Panel", "ADB connected  |  Press INSERT to open", NyxToastTone::Success);
        }

        // When menu AND toasts are closed, clear once and idle cheaply instead of presenting 3440x1440 every frame.
        const bool hasToasts = NyxUi_HasActiveToasts(g_state);
        static bool g_wasShown = true;
        if (!g_show && !hasToasts && !NyxEsp_Active(g_state))
        {
            g_clickable = false; // WM_NCHITTEST then reports HTTRANSPARENT (no style change)
            if (g_wasShown)
            {
                g_wasShown = false;
                const float clear[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                g_ctx->OMSetRenderTargets(1, &g_rtv, nullptr);
                g_ctx->ClearRenderTargetView(g_rtv, clear);
                g_swap->Present(0, 0);
            }
            Sleep(10);
            continue;
        }
        g_wasShown = true;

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
        const bool overPanel = g_show &&
            mx >= g_state.windowPos.x - 10.0f && mx <= g_state.windowPos.x + panelW + 10.0f &&
            my >= g_state.windowPos.y - 10.0f && my <= g_state.windowPos.y + panelH + 10.0f;
        const bool lmbDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;

        // Break the WS_EX_TRANSPARENT <-> WantCaptureMouse deadlock:
        // disable click-through as soon as the cursor enters the panel rect
        // (or while dragging / interacting with any popup).
        static bool g_keepClick = false;
        if (g_show && overPanel && lmbDown) g_keepClick = true;
        if (!lmbDown || !g_show) g_keepClick = false;

        bool wantClick = g_show && (overPanel || g_keepClick || g_state.showEspEditor || io.WantCaptureMouse);
        g_clickable = wantClick;   // consumed by WM_NCHITTEST; the ex-style is never re-set
                                   // (SetWindowLongPtr+SWP_FRAMECHANGED on the layered window
                                   // made the overlay invisible after the menu closed)

        if (!g_clickable)
        {
            io.AddMousePosEvent(mx, my);
        }

        ImGui_ImplDX11_NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        void* st = GetSettings();
        // paraxit ESP flags are neutralised by the client-thread pump (NyxEsp_ClientPump).
        if (g_show)
        {
            if (st) SyncFromSettings(st);
            g_state.open = true;
            NyxUi_Render(g_state);
            if (st) SyncToSettings(st);
            if (g_state.requestClose) { g_state.requestClose = false; g_show = false; NyxLog("requestClose -> hidden"); }
        }
        else
        {
            g_state.open = false;
            NyxUi_DrawToasts(g_state);
        }

        // Old-panel-style in-game ESP (always on while any ESP toggle is on)
        NyxEsp_Render(g_state);

        ImGui::Render();

        {
            // diagnostic: overlay visibility / click-through / foreground state once a second
            static DWORD ovlLog = 0;
            DWORD tnow = GetTickCount();
            if (tnow - ovlLog >= 1000)
            {
                ovlLog = tnow;
                HWND fg = GetForegroundWindow();
                ImDrawData* dd = ImGui::GetDrawData();
                NyxLog("ovl: show=%d click=%d fg=%s vtx=%d", (int)g_show, (int)g_clickable,
                       fg == g_hwnd ? "overlay" : "other", dd ? dd->TotalVtxCount : -1);
            }
        }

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
