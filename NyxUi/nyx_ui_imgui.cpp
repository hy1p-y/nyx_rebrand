// ============================================================================
// Nyx Panel — Crimson Obsidian Fluent UI Implementation (Dear ImGui C++17)
// Requires only standard imgui.h (v1.89.9+ / 1.90 / 1.91; zero addons).
// Byte order: IM_COL32(R, G, B, A) => 0xAABBGGRR.
// ============================================================================

#include "nyx_ui_imgui.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

constexpr float kPi         = 3.14159265358979323846f;
constexpr float kBaseW      = 800.0f;
constexpr float kBaseH      = 600.0f;
constexpr float kTitleBarH  = 44.0f;
constexpr float kTopNavH    = 44.0f;
constexpr float kFooterH    = 32.0f;
constexpr float kWinRound   = 12.0f;
constexpr float kCardRound  = 8.0f;
constexpr float kCtrlRound  = 6.0f;

// Exact labels / enum sets from ui_spec.txt & ui_map.json
const char* const kTabNames[5] = { "Aim", "Esp", "Colors", "Extras", "Misc" };

const char* const kAimModes[6] = {
    "Closest To Crosshair",
    "Target360",
    "Closest To Player",
    "Lowest Health",
    "Silent Aim",
    "Aimbot Rage",
};

const char* const kLinePositions[3] = { "Top", "Center", "Bottom" };
const char* const kLineStyles[3]    = { "Line", "Curved", "Stairs" };
const char* const kBoxStyles[3]     = { "Cornered", "Full", "Rounded" };

const char* const kNyxAnchors[17] = {
    "Top",
    "Center",
    "Bottom",
    "Static",
    "Dynamic",
    "Top of box",
    "Bottom of box",
    "Top left",
    "Top right",
    "Bottom left",
    "Bottom right",
    "Middle left",
    "Middle right",
    "Inside nameplate",
    "Above name (when name at top)",
    "Right side",
    "Left side",
};

const char* const kExtrasFilters[5] = { "All", "Movement", "Teleport", "Camera", "Hooks" };

const ImVec4 kAccentPresets[7] = {
    ImVec4(0.937f, 0.137f, 0.235f, 1.0f), // #EF233C Nyx Crimson
    ImVec4(0.863f, 0.149f, 0.149f, 1.0f), // #DC2626 Blood Ruby
    ImVec4(0.957f, 0.247f, 0.369f, 1.0f), // #F43F5E Sakura Rose
    ImVec4(0.984f, 0.443f, 0.522f, 1.0f), // #FB7185 Ember Coral
    ImVec4(0.753f, 0.149f, 0.827f, 1.0f), // #C026D3 Crimson Violet
    ImVec4(0.392f, 0.580f, 1.000f, 1.0f), // #6494FF Fluent Blue
    ImVec4(0.220f, 0.741f, 0.973f, 1.0f), // #38BDF8 Ice Cyan
};

// ----------------------------------------------------------------------------
// Internal Math / Color / Animation Helpers
// ----------------------------------------------------------------------------
inline float Clamp01(float v) { return std::max(0.0f, std::min(1.0f, v)); }
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
inline float EaseOutExpo(float x) { return x >= 1.0f ? 1.0f : 1.0f - std::pow(2.0f, -10.0f * x); }

inline ImU32 WithAlpha(ImU32 col, float a) {
    const uint32_t alpha = static_cast<uint32_t>(Clamp01(a) * 255.0f);
    return (col & 0x00FFFFFFu) | (alpha << 24);
}

inline ImU32 AccentU32(const NyxUiState& s, float alpha = 1.0f) {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(s.accentColor.x, s.accentColor.y, s.accentColor.z, alpha));
}

inline ImU32 AccentLightU32(const NyxUiState& s, float alpha = 1.0f) {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(
        Lerp(s.accentColor.x, 1.0f, 0.30f),
        Lerp(s.accentColor.y, 1.0f, 0.30f),
        Lerp(s.accentColor.z, 1.0f, 0.30f),
        alpha));
}

inline ImU32 AccentDarkU32(const NyxUiState& s, float alpha = 1.0f) {
    return ImGui::ColorConvertFloat4ToU32(ImVec4(
        s.accentColor.x * 0.72f,
        s.accentColor.y * 0.72f,
        s.accentColor.z * 0.72f,
        alpha));
}

inline ImU32 Vec4ToU32(const ImVec4& c) {
    return ImGui::ColorConvertFloat4ToU32(c);
}

void FormatHex(const ImVec4& c, char out[8]) {
    const int r = static_cast<int>(Clamp01(c.x) * 255.0f + 0.5f);
    const int g = static_cast<int>(Clamp01(c.y) * 255.0f + 0.5f);
    const int b = static_cast<int>(Clamp01(c.z) * 255.0f + 0.5f);
    std::snprintf(out, 8, "#%02X%02X%02X", r, g, b);
}

bool ContainsCaseInsensitive(const char* hay, const char* needle) {
    if (!needle || needle[0] == '\0') return true;
    if (!hay) return false;
    std::string h(hay), n(needle);
    std::transform(h.begin(), h.end(), h.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return h.find(n) != std::string::npos;
}

const char* VkToLabel(int vk) {
    static char buf[16];
    if (vk <= 0) return "Bind";
    if (vk == 0x2D) return "INSERT";
    if (vk == 0x01) return "LMB";
    if (vk == 0x02) return "RMB";
    if (vk == 0x04) return "MMB";
    if (vk == 0x10) return "SHIFT";
    if (vk == 0x11) return "CTRL";
    if (vk == 0x12) return "ALT";
    if (vk == 0x20) return "SPACE";
    if (vk == 0x05) return "MOUSE4";
    if (vk == 0x06) return "MOUSE5";
    if (vk >= 'A' && vk <= 'Z') { buf[0] = static_cast<char>(vk); buf[1] = '\0'; return buf; }
    if (vk >= '0' && vk <= '9') { buf[0] = static_cast<char>(vk); buf[1] = '\0'; return buf; }
    std::snprintf(buf, sizeof(buf), "VK_%02X", vk);
    return buf;
}

// ----------------------------------------------------------------------------
// Internal Runtime Animation & Ember State
// ----------------------------------------------------------------------------
struct EmberParticle {
    float x, y, r, vx, vy, phase, sway, alpha;
    bool hot;
};

struct ToggleAnim {
    float pos     = 0.0f;
    float stretch = 0.0f;
    float pulse   = 0.0f;
};

struct SliderAnim {
    float hoverT  = 0.0f;
    float tiltDeg = 0.0f;
    float lastVal = 0.0f;
    float tickT   = 0.0f;
    bool initialized = false;
};

inline uint32_t FastHash(const char* s) {
    uint32_t h = 2166136261u;
    if (s) {
        while (*s) { h ^= static_cast<uint8_t>(*s++); h *= 16777619u; }
    }
    return h;
}

struct AnimBank {
    float tabPillX    = 0.0f;
    float tabPillW    = 66.0f;
    bool  tabInit     = false;
    float tabFade     = 1.0f;
    int   lastTab     = 0;
    float tabDir      = 1.0f;
    float hookedTimer = 0.0f;
    float rgbHue      = 0.0f;
    float scrollFrac  = 0.0f;

    ImVec2 spotPos    = ImVec2(400.0f, 300.0f);
    bool   spotInit   = false;
    bool   dragging   = false;
    ImVec2 dragOffset = ImVec2(0.0f, 0.0f);

    int* listeningKey = nullptr;
    // Zero-allocation FNV-1a hashed widget animation maps (eliminates per-frame std::string heap churn)
    std::unordered_map<uint32_t, ToggleAnim> toggles;
    std::unordered_map<uint32_t, SliderAnim> sliders;

    std::vector<EmberParticle> embers;
    std::string activeColorKey;
    ImVec4*     activeColorPtr = nullptr;
    float       pickerH = 0.98f, pickerS = 0.85f, pickerV = 0.94f;
};

AnimBank& GetAnim() {
    static AnimBank bank;
    return bank;
}

float SmoothFactor(float speed, float dt) {
    return 1.0f - std::exp(-speed * std::min(dt, 0.05f));
}

void EnsureEmbers(AnimBank& a, float w, float h) {
    if (!a.embers.empty()) return;
    a.embers.resize(38);
    uint32_t seed = 0x4E595831u;
    auto rnd = [&]() {
        seed = seed * 1664525u + 1013904223u;
        return static_cast<float>(seed & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    };
    for (auto& e : a.embers) {
        e.x     = rnd() * w;
        e.y     = rnd() * h;
        e.r     = 0.9f + rnd() * 1.9f;
        e.vx    = (rnd() - 0.5f) * 14.0f;
        e.vy    = -12.0f - rnd() * 24.0f;
        e.phase = rnd() * kPi * 2.0f;
        e.sway  = 6.0f + rnd() * 12.0f;
        e.alpha = 0.22f + rnd() * 0.45f;
        e.hot   = rnd() > 0.68f;
    }
}

// True smooth GPU-interpolated radial gradient (matches CSS radial-gradient with ZERO hard edges!)
void AddRadialGradient(ImDrawList* dl, ImVec2 center, float radius, ImU32 centerCol, int segments = 48) {
    if (radius <= 0.5f || (centerCol >> 24) == 0) return;
    const ImU32 edgeCol = (centerCol & 0x00FFFFFFu); // alpha = 0
    const ImVec2 uv = ImGui::GetIO().Fonts->TexUvWhitePixel;
    dl->PrimReserve(segments * 3, segments + 1);
    const ImDrawIdx vCenter = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);
    dl->PrimWriteVtx(center, uv, centerCol);
    for (int i = 0; i < segments; ++i) {
        const float a = (static_cast<float>(i) / static_cast<float>(segments)) * kPi * 2.0f;
        dl->PrimWriteVtx(ImVec2(center.x + std::cos(a) * radius, center.y + std::sin(a) * radius), uv, edgeCol);
    }
    for (int i = 0; i < segments; ++i) {
        dl->PrimWriteIdx(vCenter);
        dl->PrimWriteIdx(static_cast<ImDrawIdx>(vCenter + 1 + i));
        dl->PrimWriteIdx(static_cast<ImDrawIdx>(vCenter + 1 + ((i + 1) % segments)));
    }
}

void UpdateAndDrawEmbers(ImDrawList* dl, AnimBank& a, ImVec2 origin, ImVec2 size,
                         const NyxUiState& s, float dt, float now, ImVec2 cursorLocal) {
    if (!s.ambientParticles) return;
    EnsureEmbers(a, size.x, size.y);

    const ImU32 accent = AccentU32(s, 1.0f);
    dl->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
    for (auto& e : a.embers) {
        e.x += (e.vx + std::sin(now * 0.9f + e.phase) * e.sway) * dt;
        e.y += e.vy * dt;

        // Subtle cursor push & brightness bloom
        const float dx = e.x - cursorLocal.x;
        const float dy = e.y - cursorLocal.y;
        const float d2 = dx * dx + dy * dy;
        float boost = 1.0f;
        if (d2 < 14400.0f && d2 > 1.0f) {
            const float d = std::sqrt(d2);
            const float push = (1.0f - d / 120.0f) * 32.0f * dt;
            e.x += (dx / d) * push;
            e.y += (dy / d) * push;
            boost = 1.0f + (1.0f - d / 120.0f) * 0.85f;
        }

        if (e.y < -8.0f) { e.y = size.y + 6.0f; e.x = std::fmod(e.x + size.x * 1.37f, size.x); }
        if (e.x < -8.0f) e.x = size.x + 6.0f;
        if (e.x > size.x + 8.0f) e.x = -6.0f;

        const ImVec2 p(origin.x + e.x, origin.y + e.y);
        const float al = Clamp01(e.alpha * boost);
        // Smooth bokeh radial glow halo (zero hard circle edge, 12 tris identical look)
        AddRadialGradient(dl, p, e.r * 4.8f * s.uiScale, WithAlpha(accent, al * 0.34f), 12);
        dl->AddCircleFilled(p, e.r * s.uiScale,
            e.hot ? IM_COL32(255, 224, 230, static_cast<int>(al * 245)) : WithAlpha(accent, al), 10);
    }
    dl->PopClipRect();
}

// ----------------------------------------------------------------------------
// Vector Brand Logo & Minimal Shape Icons (no emoji, no SVG, pure ImDrawList)
// ----------------------------------------------------------------------------
void DrawNyxLogoEmblem(ImDrawList* dl, ImVec2 center, float size, const NyxUiState& s) {
    const float r = size * 0.5f;
    const ImVec2 mn(center.x - r, center.y - r);
    const ImVec2 mx(center.x + r, center.y + r);
    if (s.texLogo) {
        dl->AddImageRounded(s.texLogo, mn, mx, ImVec2(0, 0), ImVec2(1, 1), IM_COL32(255, 255, 255, 255), size * 0.24f);
        dl->AddRect(mn, mx, AccentU32(s, 0.35f), size * 0.24f, 0, 1.0f);
        return;
    }
    dl->AddRectFilled(mn, mx, IM_COL32(0x18, 0x05, 0x08, 0xFF), size * 0.24f);
    dl->AddRect(mn, mx, AccentU32(s, 0.55f), size * 0.24f, 0, 1.2f);
    dl->AddCircle(center, r * 0.72f, AccentLightU32(s, 0.85f), 28, 1.5f);

    // 4 cardinal crosshair ticks
    const float t0 = r * 0.62f, t1 = r * 0.86f;
    dl->AddLine(ImVec2(center.x, center.y - t1), ImVec2(center.x, center.y - t0), AccentLightU32(s), 1.4f);
    dl->AddLine(ImVec2(center.x, center.y + t0), ImVec2(center.x, center.y + t1), AccentLightU32(s), 1.4f);
    dl->AddLine(ImVec2(center.x - t1, center.y), ImVec2(center.x - t0, center.y), AccentLightU32(s), 1.4f);
    dl->AddLine(ImVec2(center.x + t0, center.y), ImVec2(center.x + t1, center.y), AccentLightU32(s), 1.4f);

    // Stylized slanted "N" stroke with crimson glow
    const float nw = r * 0.34f, nh = r * 0.34f, sk = r * 0.12f;
    const ImVec2 p1(center.x - nw - sk * 0.5f, center.y + nh);
    const ImVec2 p2(center.x - nw + sk, center.y - nh);
    const ImVec2 p3(center.x + nw - sk, center.y + nh);
    const ImVec2 p4(center.x + nw + sk * 0.5f, center.y - nh);
    dl->AddLine(p1, p2, AccentU32(s, 0.60f), 3.6f);
    dl->AddLine(p2, p3, AccentU32(s, 0.60f), 3.6f);
    dl->AddLine(p3, p4, AccentU32(s, 0.60f), 3.6f);
    dl->AddLine(p1, p2, IM_COL32(255, 248, 250, 255), 1.7f);
    dl->AddLine(p2, p3, IM_COL32(255, 248, 250, 255), 1.7f);
    dl->AddLine(p3, p4, IM_COL32(255, 248, 250, 255), 1.7f);
}

void DrawTabIcon(ImDrawList* dl, int tabIdx, ImVec2 c, float r, ImU32 col) {
    if (tabIdx == 0) { // Crosshair (Aim)
        dl->AddCircle(c, r * 0.72f, col, 20, 1.4f);
        dl->AddLine(ImVec2(c.x, c.y - r), ImVec2(c.x, c.y - r * 0.45f), col, 1.4f);
        dl->AddLine(ImVec2(c.x, c.y + r * 0.45f), ImVec2(c.x, c.y + r), col, 1.4f);
        dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x - r * 0.45f, c.y), col, 1.4f);
        dl->AddLine(ImVec2(c.x + r * 0.45f, c.y), ImVec2(c.x + r, c.y), col, 1.4f);
        dl->AddCircleFilled(c, 1.4f, col);
    } else if (tabIdx == 1) { // Eye (Esp)
        dl->AddBezierCubic(ImVec2(c.x - r, c.y), ImVec2(c.x - r * 0.4f, c.y - r * 0.9f),
                           ImVec2(c.x + r * 0.4f, c.y - r * 0.9f), ImVec2(c.x + r, c.y), col, 1.4f);
        dl->AddBezierCubic(ImVec2(c.x - r, c.y), ImVec2(c.x - r * 0.4f, c.y + r * 0.9f),
                           ImVec2(c.x + r * 0.4f, c.y + r * 0.9f), ImVec2(c.x + r, c.y), col, 1.4f);
        dl->AddCircle(c, r * 0.30f, col, 16, 1.4f);
    } else if (tabIdx == 2) { // Palette (Colors)
        dl->AddCircle(c, r * 0.85f, col, 20, 1.4f);
        dl->AddCircleFilled(ImVec2(c.x - r * 0.32f, c.y - r * 0.15f), 1.3f, col);
        dl->AddCircleFilled(ImVec2(c.x, c.y - r * 0.42f), 1.3f, col);
        dl->AddCircleFilled(ImVec2(c.x + r * 0.34f, c.y - r * 0.15f), 1.3f, col);
    } else if (tabIdx == 3) { // Spark / Diamond (Extras)
        dl->AddLine(ImVec2(c.x, c.y - r), ImVec2(c.x + r * 0.35f, c.y - r * 0.35f), col, 1.4f);
        dl->AddLine(ImVec2(c.x + r * 0.35f, c.y - r * 0.35f), ImVec2(c.x + r, c.y), col, 1.4f);
        dl->AddLine(ImVec2(c.x + r, c.y), ImVec2(c.x + r * 0.35f, c.y + r * 0.35f), col, 1.4f);
        dl->AddLine(ImVec2(c.x + r * 0.35f, c.y + r * 0.35f), ImVec2(c.x, c.y + r), col, 1.4f);
        dl->AddLine(ImVec2(c.x, c.y + r), ImVec2(c.x - r * 0.35f, c.y + r * 0.35f), col, 1.4f);
        dl->AddLine(ImVec2(c.x - r * 0.35f, c.y + r * 0.35f), ImVec2(c.x - r, c.y), col, 1.4f);
        dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x - r * 0.35f, c.y - r * 0.35f), col, 1.4f);
        dl->AddLine(ImVec2(c.x - r * 0.35f, c.y - r * 0.35f), ImVec2(c.x, c.y - r), col, 1.4f);
    } else { // Gear (Misc)
        dl->AddCircle(c, r * 0.42f, col, 16, 1.4f);
        for (int i = 0; i < 6; ++i) {
            const float a = i * (kPi / 3.0f);
            dl->AddLine(ImVec2(c.x + std::cos(a) * r * 0.56f, c.y + std::sin(a) * r * 0.56f),
                        ImVec2(c.x + std::cos(a) * r * 0.92f, c.y + std::sin(a) * r * 0.92f), col, 1.6f);
        }
    }
}

void DrawFeatureIcon(ImDrawList* dl, const char* key, ImVec2 c, float r, ImU32 col) {
    const char* k = key ? key : "";
    auto has = [&](const char* sub) { return std::strstr(k, sub) != nullptr; };
    if (has("Line") || has("Track")) {
        dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x + r, c.y - r), col, 1.5f);
        dl->AddCircleFilled(ImVec2(c.x - r, c.y + r), 1.6f, col);
        dl->AddCircleFilled(ImVec2(c.x + r, c.y - r), 1.6f, col);
    } else if (has("Box") || has("wall")) {
        const float cr = r * 0.52f;
        dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x - r + cr, c.y - r), col, 1.5f);
        dl->AddLine(ImVec2(c.x - r, c.y - r), ImVec2(c.x - r, c.y - r + cr), col, 1.5f);
        dl->AddLine(ImVec2(c.x + r, c.y - r), ImVec2(c.x + r - cr, c.y - r), col, 1.5f);
        dl->AddLine(ImVec2(c.x + r, c.y - r), ImVec2(c.x + r, c.y - r + cr), col, 1.5f);
        dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x - r + cr, c.y + r), col, 1.5f);
        dl->AddLine(ImVec2(c.x - r, c.y + r), ImVec2(c.x - r, c.y + r - cr), col, 1.5f);
        dl->AddLine(ImVec2(c.x + r, c.y + r), ImVec2(c.x + r - cr, c.y + r), col, 1.5f);
        dl->AddLine(ImVec2(c.x + r, c.y + r), ImVec2(c.x + r, c.y + r - cr), col, 1.5f);
    } else if (has("Skeleton")) {
        dl->AddCircle(ImVec2(c.x, c.y - r * 0.62f), r * 0.28f, col, 10, 1.4f);
        dl->AddLine(ImVec2(c.x, c.y - r * 0.34f), ImVec2(c.x, c.y + r * 0.35f), col, 1.4f);
        dl->AddLine(ImVec2(c.x - r * 0.62f, c.y - r * 0.05f), ImVec2(c.x + r * 0.62f, c.y - r * 0.05f), col, 1.4f);
        dl->AddLine(ImVec2(c.x, c.y + r * 0.35f), ImVec2(c.x - r * 0.48f, c.y + r), col, 1.4f);
        dl->AddLine(ImVec2(c.x, c.y + r * 0.35f), ImVec2(c.x + r * 0.48f, c.y + r), col, 1.4f);
    } else if (has("Health")) {
        dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x - r * 0.45f, c.y), col, 1.5f);
        dl->AddLine(ImVec2(c.x - r * 0.45f, c.y), ImVec2(c.x - r * 0.18f, c.y - r * 0.72f), col, 1.5f);
        dl->AddLine(ImVec2(c.x - r * 0.18f, c.y - r * 0.72f), ImVec2(c.x + r * 0.22f, c.y + r * 0.72f), col, 1.5f);
        dl->AddLine(ImVec2(c.x + r * 0.22f, c.y + r * 0.72f), ImVec2(c.x + r * 0.48f, c.y), col, 1.5f);
        dl->AddLine(ImVec2(c.x + r * 0.48f, c.y), ImVec2(c.x + r, c.y), col, 1.5f);
    } else if (has("Name") || has("Info")) {
        dl->AddCircle(c, r * 0.85f, col, 16, 1.4f);
        dl->AddLine(ImVec2(c.x, c.y - r * 0.1f), ImVec2(c.x, c.y + r * 0.46f), col, 1.5f);
        dl->AddCircleFilled(ImVec2(c.x, c.y - r * 0.4f), 1.3f, col);
    } else if (has("Silent") || has("force") || has("FOV")) {
        dl->AddCircle(c, r * 0.76f, col, 16, 1.4f);
        dl->AddLine(ImVec2(c.x, c.y - r), ImVec2(c.x, c.y - r * 0.42f), col, 1.4f);
        dl->AddLine(ImVec2(c.x, c.y + r * 0.42f), ImVec2(c.x, c.y + r), col, 1.4f);
        dl->AddLine(ImVec2(c.x - r, c.y), ImVec2(c.x - r * 0.42f, c.y), col, 1.4f);
        dl->AddLine(ImVec2(c.x + r * 0.42f, c.y), ImVec2(c.x + r, c.y), col, 1.4f);
    } else if (has("Rapid") || has("speed") || has("Fly") || has("fly")) {
        dl->AddLine(ImVec2(c.x + r * 0.18f, c.y - r), ImVec2(c.x - r * 0.48f, c.y + r * 0.08f), col, 1.6f);
        dl->AddLine(ImVec2(c.x - r * 0.48f, c.y + r * 0.08f), ImVec2(c.x + r * 0.12f, c.y + r * 0.08f), col, 1.6f);
        dl->AddLine(ImVec2(c.x + r * 0.12f, c.y + r * 0.08f), ImVec2(c.x - r * 0.18f, c.y + r), col, 1.6f);
    } else if (has("Stream") || has("Bot") || has("Ignore")) {
        dl->AddCircle(c, r * 0.72f, col, 14, 1.4f);
        dl->AddLine(ImVec2(c.x - r * 0.75f, c.y + r * 0.75f), ImVec2(c.x + r * 0.75f, c.y - r * 0.75f), col, 1.5f);
    } else if (has("Timer")) {
        dl->AddCircle(c, r * 0.85f, col, 16, 1.4f);
        dl->AddLine(c, ImVec2(c.x, c.y - r * 0.52f), col, 1.4f);
        dl->AddLine(c, ImVec2(c.x + r * 0.42f, c.y + r * 0.18f), col, 1.4f);
    } else if (has("Hacker")) {
        dl->AddTriangle(ImVec2(c.x, c.y - r * 0.85f), ImVec2(c.x - r * 0.85f, c.y + r * 0.75f),
                        ImVec2(c.x + r * 0.85f, c.y + r * 0.75f), col, 1.4f);
        dl->AddLine(ImVec2(c.x, c.y - r * 0.25f), ImVec2(c.x, c.y + r * 0.26f), col, 1.5f);
    } else if (has("RGB") || has("rgb")) {
        dl->AddCircle(c, r * 0.82f, col, 16, 1.4f);
        dl->AddCircleFilled(ImVec2(c.x - r * 0.28f, c.y - r * 0.1f), 1.3f, col);
        dl->AddCircleFilled(ImVec2(c.x + r * 0.26f, c.y - r * 0.22f), 1.3f, col);
        dl->AddCircleFilled(ImVec2(c.x, c.y + r * 0.3f), 1.3f, col);
    } else {
        dl->AddRect(ImVec2(c.x - r * 0.65f, c.y - r * 0.65f), ImVec2(c.x + r * 0.65f, c.y + r * 0.65f), col, 2.5f, 0, 1.4f);
        dl->AddCircleFilled(c, 1.8f, col);
    }
}

void DrawSoftShadow(ImDrawList* /*dl*/, ImVec2 /*mn*/, ImVec2 /*mx*/, float /*rounding*/, float /*scale*/) {
    // Removed chunky outer dark rings: on LWA_COLORKEY they formed an ugly black bumper.
    // Window elevation is rendered via crisp 1px specular border inside NyxUi_Render.
}

// ----------------------------------------------------------------------------
// Custom Hand-Drawn Fluent Widgets
// ----------------------------------------------------------------------------
int CountActiveToggles(const NyxUiState& s) {
    const bool flags[] = {
        s.kcsafeSilentAim, s.UnlimitedAmmo, s.RapidFire, s.NoRecoil, s.FastReload,
        s.UpPlayer, s.forceaim, s.IgnoreKnocked, s.FOVEnabled, s.spinbot,
        s.ESPLine, s.ESPBox, s.ESPInformation, s.ESPName, s.ESPHealth, s.ESPHealthText,
        s.ESPSkeleton, s.espdistance, s.EspWeapon, s.ESPRGB, s.AimTrackLine, s.HackerTag,
        s.EspTimer, s.EspShowDragonLogo, s.StreamMode, s.IgnoreBots, s.ShowTeammates,
        s.flyhack, s.FLYHACKINTTTT, s.FlyHack80xx, s.FLYHACKX400, s.FlyHack50x, s.FlyHack,
        s.ClimbUpEnabled, s.ClimbUpV2Enabled, s.speedint, s.speedext, s.cameraleftt,
        s.visionhackkk, s.wallhack, s.tele, s.ShakeKill, s.DownPlayer, s.undergroundkill,
        s.Kcspawnkill, s.teliport, s.teliportwall, s.teleportmap, s.brsutfiree, s.highjumppp,
        s.EnemyPullEnabled, s.SniperScope,
    };
    int n = 0;
    for (bool b : flags) if (b) ++n;
    return n;
}

bool DrawFluentSwitch(const char* id, bool* value, const NyxUiState& s, float widthPx = 40.0f) {
    AnimBank& anim = GetAnim();
    ToggleAnim& ta = anim.toggles[FastHash(id)];
    const float sc = s.uiScale;
    const float dt = ImGui::GetIO().DeltaTime;

    const float h = 20.0f * sc;
    const float w = widthPx * sc;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();
    const bool held    = ImGui::IsItemActive();
    const bool clicked = ImGui::IsItemClicked();

    if (clicked && value) {
        *value = !(*value);
        ta.pulse = *value ? 1.0f : 0.0f;
    }

    const float targetPos = (value && *value) ? 1.0f : 0.0f;
    ta.pos     = Lerp(ta.pos, targetPos, SmoothFactor(16.0f, dt));
    ta.stretch = Lerp(ta.stretch, held ? 1.0f : 0.0f, SmoothFactor(20.0f, dt));
    ta.pulse   = std::max(0.0f, ta.pulse - dt * 1.9f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 mx(p.x + w, p.y + h);

    // Track fill + border
    const ImU32 offBg = hovered ? IM_COL32(255, 255, 255, 26) : IM_COL32(255, 255, 255, 13);
    const ImU32 onBg  = hovered ? AccentLightU32(s) : AccentU32(s);
    const ImVec4 c0   = ImGui::ColorConvertU32ToFloat4(offBg);
    const ImVec4 c1   = ImGui::ColorConvertU32ToFloat4(onBg);
    const ImU32 track = ImGui::ColorConvertFloat4ToU32(ImVec4(
        Lerp(c0.x, c1.x, ta.pos), Lerp(c0.y, c1.y, ta.pos),
        Lerp(c0.z, c1.z, ta.pos), Lerp(c0.w, c1.w, ta.pos)));

    if (ta.pos > 0.05f) {
        dl->AddRectFilled(ImVec2(p.x - 2.0f * sc, p.y - 2.0f * sc),
                          ImVec2(mx.x + 2.0f * sc, mx.y + 2.0f * sc),
                          AccentU32(s, 0.22f * ta.pos), h * 0.6f);
    }
    dl->AddRectFilled(p, mx, track, h * 0.5f);
    dl->AddRect(p, mx, ta.pos > 0.5f ? onBg : IM_COL32(255, 255, 255, 92), h * 0.5f, 0, 1.0f);

    // Thumb with horizontal stretch animation on press (WinUI 3 ToggleSwitch physics)
    const float baseD = (hovered ? 14.0f : 12.0f) * sc;
    const float thumbW = baseD + ta.stretch * 5.0f * sc;
    const float pad = (h - baseD) * 0.5f;
    const float tx = p.x + pad + (w - pad * 2.0f - thumbW) * ta.pos;
    const float ty = p.y + pad;
    const ImU32 thumbCol = IM_COL32(255, 255, 255, hovered ? 255 : 210);
    dl->AddRectFilled(ImVec2(tx, ty), ImVec2(tx + thumbW, ty + baseD), thumbCol, baseD * 0.5f);

    return clicked;
}

bool DrawPremiumSlider(const char* id, float* val, float vmin, float vmax,
                       const char* unit, int decimals, const NyxUiState& s, float widthPx = 152.0f) {
    AnimBank& anim = GetAnim();
    SliderAnim& sa = anim.sliders[FastHash(id)];
    const float sc = s.uiScale;
    const float dt = ImGui::GetIO().DeltaTime;

    if (!sa.initialized) { sa.lastVal = *val; sa.initialized = true; }

    const float w = widthPx * sc;
    const float h = 22.0f * sc;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();
    const bool active  = ImGui::IsItemActive();

    bool changed = false;
    if (active && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        const float rel = Clamp01((ImGui::GetIO().MousePos.x - p.x) / std::max(1.0f, w));
        const float nv = vmin + (vmax - vmin) * rel;
        if (std::fabs(nv - *val) > 0.0001f) {
            const float delta = nv - sa.lastVal;
            const float span = std::max(0.001f, vmax - vmin);
            sa.tiltDeg = std::max(-11.0f, std::min(11.0f, (delta / span) * 140.0f));
            sa.lastVal = nv;
            sa.tickT = 1.0f;
            *val = nv;
            changed = true;
        }
    }

    sa.hoverT  = Lerp(sa.hoverT, (hovered || active) ? 1.0f : 0.0f, SmoothFactor(15.0f, dt));
    sa.tiltDeg = Lerp(sa.tiltDeg, 0.0f, SmoothFactor(12.0f, dt));
    sa.tickT   = std::max(0.0f, sa.tickT - dt * 4.2f);

    const float pct = Clamp01((*val - vmin) / std::max(0.001f, vmax - vmin));
    const float cy = p.y + h * 0.5f;
    const float trackH = Lerp(4.5f, 6.0f, sa.hoverT) * sc;
    const float fillX = p.x + w * pct;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    // Base rail
    dl->AddRectFilled(ImVec2(p.x, cy - trackH * 0.5f), ImVec2(p.x + w, cy + trackH * 0.5f),
                      IM_COL32(255, 255, 255, 46), trackH * 0.5f);
    // Gradient filled rail
    if (pct > 0.001f) {
        dl->AddRectFilledMultiColor(
            ImVec2(p.x, cy - trackH * 0.5f), ImVec2(fillX, cy + trackH * 0.5f),
            AccentDarkU32(s), AccentLightU32(s), AccentLightU32(s), AccentDarkU32(s));
    }

    // Concentric thumb with glowing halo
    const float haloR = Lerp(0.0f, active ? 16.0f : 13.0f, sa.hoverT) * sc;
    if (haloR > 1.0f) {
        dl->AddCircleFilled(ImVec2(fillX, cy), haloR, AccentU32(s, active ? 0.28f : 0.18f), 24);
    }
    const float outerR = Lerp(9.0f, active ? 9.6f : 10.6f, sa.hoverT) * sc;
    const float innerR = Lerp(4.5f, active ? 4.0f : 5.5f, sa.hoverT) * sc;
    dl->AddCircleFilled(ImVec2(fillX, cy), outerR, AccentU32(s), 24);
    dl->AddCircleFilled(ImVec2(fillX, cy), innerR, IM_COL32(255, 255, 255, 255), 24);

    // Floating value bubble above thumb while hovered or dragging
    if (sa.hoverT > 0.04f) {
        char vbuf[32];
        if (decimals == 0) std::snprintf(vbuf, sizeof(vbuf), "%.0f%s", *val, unit);
        else std::snprintf(vbuf, sizeof(vbuf), "%.*f%s", decimals, *val, unit);

        ImFont* fnt = s.fontSmall ? s.fontSmall : ImGui::GetFont();
        const float fs = 11.0f * sc;
        const ImVec2 ts = fnt->CalcTextSizeA(fs, 1000.0f, 0.0f, vbuf);
        const float bx = fillX;
        const float by = cy - (24.0f + sa.hoverT * 4.0f) * sc;
        const ImVec2 bMin(bx - ts.x * 0.5f - 8.0f * sc, by - ts.y * 0.5f - 3.0f * sc);
        const ImVec2 bMax(bx + ts.x * 0.5f + 8.0f * sc, by + ts.y * 0.5f + 3.0f * sc);
        ImDrawList* fg = ImGui::GetForegroundDrawList();
        fg->AddRectFilled(bMin, bMax, WithAlpha(IM_COL32(0x18, 0x0A, 0x0E, 0xFF), sa.hoverT * 0.96f), 6.0f * sc);
        fg->AddRect(bMin, bMax, AccentU32(s, sa.hoverT * 0.58f), 6.0f * sc, 0, 1.0f);
        fg->AddText(fnt, fs, ImVec2(bx - ts.x * 0.5f, by - ts.y * 0.5f), WithAlpha(nyx::colors::TextPrimary, sa.hoverT), vbuf);
    }

    return changed;
}

bool DrawKeybindButton(const char* id, int* vk, const NyxUiState& s) {
    AnimBank& anim = GetAnim();
    const float sc = s.uiScale;
    const bool listening = (anim.listeningKey == vk);
    const char* label = listening ? "Press..." : VkToLabel(*vk);

    const float w = 62.0f * sc;
    const float h = 24.0f * sc;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked();

    if (clicked) {
        anim.listeningKey = listening ? nullptr : vk;
    }

    const bool bound = (vk && *vk > 0);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImU32 bg = bound ? AccentU32(s, 0.16f) : IM_COL32(255, 255, 255, hovered ? 22 : 12);
    ImU32 br = listening ? AccentLightU32(s) : (bound ? AccentU32(s, 0.36f) : IM_COL32(255, 255, 255, 24));
    if (listening) {
        const float pulse = 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 6.0f);
        dl->AddRectFilled(ImVec2(p.x - 2.0f * sc, p.y - 2.0f * sc),
                          ImVec2(p.x + w + 2.0f * sc, p.y + h + 2.0f * sc),
                          AccentU32(s, 0.18f + pulse * 0.16f), 7.0f * sc);
    }
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), bg, 5.0f * sc);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), br, 5.0f * sc, 0, 1.0f);

    ImFont* fnt = s.fontSmall ? s.fontSmall : ImGui::GetFont();
    const float fs = 10.5f * sc;
    const ImVec2 ts = fnt->CalcTextSizeA(fs, 1000.0f, 0.0f, label);
    dl->AddText(fnt, fs, ImVec2(p.x + (w - ts.x) * 0.5f, p.y + (h - ts.y) * 0.5f),
                listening ? IM_COL32(255, 255, 255, 255) : (bound ? AccentLightU32(s) : nyx::colors::TextTertiary), label);
    return clicked;
}

bool DrawFluentCombo(const char* id, int* current, const char* const* items, int count,
                     const NyxUiState& s, float widthPx = 166.0f) {
    const float sc = s.uiScale;
    const float w = widthPx * sc;
    const float h = 30.0f * sc;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hovered = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked();

    char popId[64];
    std::snprintf(popId, sizeof(popId), "##pop_%s", id);
    if (clicked) ImGui::OpenPopup(popId);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h),
                      hovered ? IM_COL32(255, 200, 210, 22) : nyx::colors::InputBg, kCtrlRound * sc);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), nyx::colors::CardStroke, kCtrlRound * sc, 0, 1.0f);
    dl->AddLine(ImVec2(p.x + 2.0f, p.y + h), ImVec2(p.x + w - 2.0f, p.y + h),
                IM_COL32(255, 255, 255, 52), 1.0f);

    const char* curText = (*current >= 0 && *current < count) ? items[*current] : "";
    ImFont* fnt = s.fontBody ? s.fontBody : ImGui::GetFont();
    const float fs = 13.2f * sc;
    dl->PushClipRect(p, ImVec2(p.x + w - 26.0f * sc, p.y + h), true);
    dl->AddText(fnt, fs, ImVec2(p.x + 10.0f * sc, p.y + (h - fs) * 0.5f - 1.0f), nyx::colors::TextPrimary, curText);
    dl->PopClipRect();

    // Single crisp chevron on right
    const ImVec2 cc(p.x + w - 14.0f * sc, p.y + h * 0.5f);
    dl->AddLine(ImVec2(cc.x - 4.0f * sc, cc.y - 2.0f * sc), ImVec2(cc.x, cc.y + 2.0f * sc), nyx::colors::TextSecondary, 1.5f);
    dl->AddLine(ImVec2(cc.x, cc.y + 2.0f * sc), ImVec2(cc.x + 4.0f * sc, cc.y - 2.0f * sc), nyx::colors::TextSecondary, 1.5f);

    bool changed = false;
    ImGui::SetNextWindowPos(ImVec2(p.x, p.y + h + 4.0f * sc));
    ImGui::SetNextWindowSize(ImVec2(w, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(nyx::colors::PopupBg));
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(nyx::colors::CardStroke));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 8.0f * sc);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(5.0f * sc, 5.0f * sc));
    if (ImGui::BeginPopup(popId)) {
        for (int i = 0; i < count; ++i) {
            const bool sel = (*current == i);
            ImVec2 ip = ImGui::GetCursorScreenPos();
            char itemId[80];
            std::snprintf(itemId, sizeof(itemId), "%s_%d", popId, i);
            ImGui::InvisibleButton(itemId, ImVec2(w - 10.0f * sc, 26.0f * sc));
            const bool ihov = ImGui::IsItemHovered();
            ImDrawList* pdl = ImGui::GetWindowDrawList();
            if (sel || ihov) {
                pdl->AddRectFilled(ip, ImVec2(ip.x + w - 10.0f * sc, ip.y + 26.0f * sc),
                                   sel ? AccentU32(s, 0.22f) : IM_COL32(255, 255, 255, 18), 5.0f * sc);
            }
            pdl->AddText(fnt, fs, ImVec2(ip.x + 9.0f * sc, ip.y + 5.0f * sc),
                         sel ? AccentLightU32(s) : nyx::colors::TextPrimary, items[i]);
            if (ImGui::IsItemClicked()) {
                *current = i;
                changed = true;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
    return changed;
}

bool DrawFluentButton(const char* label, ImVec2 size, const NyxUiState& s, bool primary = false, bool danger = false) {
    const float sc = s.uiScale;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(label, size);
    const bool hovered = ImGui::IsItemHovered();
    const bool held    = ImGui::IsItemActive();
    const bool clicked = ImGui::IsItemClicked();

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float shrink = held ? 1.5f * sc : 0.0f;
    const ImVec2 mn(p.x + shrink, p.y + shrink);
    const ImVec2 mx(p.x + size.x - shrink, p.y + size.y - shrink);

    ImU32 bg = primary
        ? (hovered ? AccentLightU32(s) : AccentU32(s))
        : (danger ? IM_COL32(0xF8, 0x71, 0x71, hovered ? 56 : 30)
                  : IM_COL32(255, 255, 255, hovered ? 26 : 17));
    ImU32 br = primary
        ? AccentLightU32(s, 0.45f)
        : (danger ? IM_COL32(0xF8, 0x71, 0x71, 72) : IM_COL32(255, 255, 255, 22));

    if (primary && hovered) {
        dl->AddRectFilled(ImVec2(mn.x - 2.0f * sc, mn.y - 2.0f * sc),
                          ImVec2(mx.x + 2.0f * sc, mx.y + 2.0f * sc),
                          AccentU32(s, 0.25f), (kCtrlRound + 2.0f) * sc);
    }
    dl->AddRectFilled(mn, mx, bg, kCtrlRound * sc);
    dl->AddRect(mn, mx, br, kCtrlRound * sc, 0, 1.0f);

    // Strip "##id" suffix for display
    const char* end = std::strstr(label, "##");
    const std::string text = end ? std::string(label, end) : std::string(label);
    ImFont* fnt = s.fontBody ? s.fontBody : ImGui::GetFont();
    const float fs = 13.2f * sc;
    const ImVec2 ts = fnt->CalcTextSizeA(fs, 1000.0f, 0.0f, text.c_str());
    dl->AddText(fnt, fs, ImVec2(p.x + (size.x - ts.x) * 0.5f, p.y + (size.y - ts.y) * 0.5f),
                primary ? IM_COL32(255, 255, 255, 255)
                        : (danger ? IM_COL32(0xFE, 0xCA, 0xCA, 255) : nyx::colors::TextPrimary),
                text.c_str());
    return clicked;
}

// ----------------------------------------------------------------------------
// Fluent Card & Setting Row Helpers (with proximity border glow & reveal!)
// ----------------------------------------------------------------------------
struct CardScope {
    ImVec2 mn{};
    float  width = 0.0f;
    ImDrawList* dl = nullptr;
};

void DrawPaneHeader(const char* title, const char* subtitle, const NyxUiState& s) {
    const float sc = s.uiScale;
    ImFont* fBold = s.fontBold ? s.fontBold : ImGui::GetFont();
    ImFont* fSmall = s.fontSmall ? s.fontSmall : ImGui::GetFont();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 hp = ImGui::GetCursorScreenPos();
    dl->AddText(fBold, 21.0f * sc, ImVec2(hp.x + 2.0f * sc, hp.y), nyx::colors::TextPrimary, title);
    if (subtitle && subtitle[0]) {
        dl->AddText(fSmall, 12.6f * sc, ImVec2(hp.x + 2.0f * sc, hp.y + 25.0f * sc), nyx::colors::TextSecondary, subtitle);
    }
    ImGui::Dummy(ImVec2(ImGui::GetContentRegionAvail().x, 46.0f * sc));
}

CardScope BeginSectionCard(const char* title, const char* subtitle, const NyxUiState& s) {
    const float sc = s.uiScale;
    ImFont* fBold = s.fontBold ? s.fontBold : ImGui::GetFont();
    ImFont* fSmall = s.fontSmall ? s.fontSmall : ImGui::GetFont();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    const float availW = ImGui::GetContentRegionAvail().x;
    const ImVec2 hp = ImGui::GetCursorScreenPos();
    dl->AddText(fBold, 14.0f * sc, ImVec2(hp.x + 2.0f * sc, hp.y), nyx::colors::TextPrimary, title);
    if (subtitle && subtitle[0]) {
        const ImVec2 ss = fSmall->CalcTextSizeA(12.0f * sc, 1000.0f, 0.0f, subtitle);
        dl->AddText(fSmall, 12.0f * sc, ImVec2(hp.x + availW - ss.x - 2.0f * sc, hp.y + 1.5f * sc),
                    nyx::colors::TextTertiary, subtitle);
    }
    ImGui::Dummy(ImVec2(availW, 23.0f * sc));

    const ImVec2 mn = ImGui::GetCursorScreenPos();
    dl->ChannelsSplit(2);
    dl->ChannelsSetCurrent(1); // foreground rows drawn first so we know exact card height
    return { mn, availW, dl };
}

void EndSectionCard(CardScope& cs, const NyxUiState& s) {
    const float sc = s.uiScale;
    const ImVec2 cur = ImGui::GetCursorScreenPos();
    const ImVec2 mx(cs.mn.x + cs.width, cur.y);

    cs.dl->ChannelsSetCurrent(0); // background card & proximity Fluent border glow
    cs.dl->AddRectFilled(cs.mn, mx, nyx::colors::CardBg, kCardRound * sc);

    // Proximity border reveal highlight
    const ImVec2 mp = ImGui::GetIO().MousePos;
    const float dx = std::max({ cs.mn.x - mp.x, 0.0f, mp.x - mx.x });
    const float dy = std::max({ cs.mn.y - mp.y, 0.0f, mp.y - mx.y });
    const float dist = std::sqrt(dx * dx + dy * dy);
    const float prox = (dist <= 0.0f) ? 1.0f : std::max(0.0f, 1.0f - dist / (140.0f * sc));

    cs.dl->AddRect(cs.mn, mx, nyx::colors::CardStroke, kCardRound * sc, 0, 1.0f);
    if (prox > 0.01f) {
        cs.dl->AddRect(cs.mn, mx, AccentU32(s, prox * 0.48f), kCardRound * sc, 0, 1.2f);
    }
    cs.dl->ChannelsMerge();
    ImGui::Dummy(ImVec2(cs.width, 12.0f * sc));
}

void DrawRowDivider(ImDrawList* dl, float x, float y, float w) {
    dl->AddLine(ImVec2(x, y), ImVec2(x + w, y), nyx::colors::Divider, 1.0f);
}

void RowToggle(const char* key, const char* label, const char* desc, bool* value,
               NyxUiState& s, bool firstInCard, int* keybindPtr = nullptr, const char* badge = nullptr,
               ImU32 badgeCol = 0) {
    const float sc = s.uiScale;
    const float rowH = 54.0f * sc;
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    if (!firstInCard) DrawRowDivider(dl, p.x, p.y, w);

    const ImVec2 mp = ImGui::GetIO().MousePos;
    const bool hov = (mp.x >= p.x && mp.x <= p.x + w && mp.y >= p.y && mp.y <= p.y + rowH);
    if (hov) {
        dl->AddRectFilled(p, ImVec2(p.x + w, p.y + rowH), IM_COL32(255, 210, 220, 8), 0.0f);
        // Smooth diffused surface glow following cursor (zero hard circle edge)
        dl->PushClipRect(p, ImVec2(p.x + w, p.y + rowH), true);
        AddRadialGradient(dl, mp, 165.0f * sc, AccentU32(s, 0.14f), 32);
        dl->PopClipRect();
    }

    // Toggle ripple bloom when flipped on (smooth radial gradient)
    ToggleAnim& ta = GetAnim().toggles[FastHash(key)];
    if (ta.pulse > 0.01f) {
        dl->PushClipRect(p, ImVec2(p.x + w, p.y + rowH), true);
        const float rr = Lerp(20.0f, 360.0f, 1.0f - ta.pulse) * sc;
        AddRadialGradient(dl, ImVec2(p.x + w - 34.0f * sc, p.y + rowH * 0.5f), rr, AccentU32(s, ta.pulse * 0.20f), 32);
        dl->PopClipRect();
    }

    // Icon badge with crisp vector feature icon
    const ImVec2 iMin(p.x + 14.0f * sc, p.y + 12.0f * sc);
    const ImVec2 iMax(iMin.x + 30.0f * sc, iMin.y + 30.0f * sc);
    dl->AddRectFilled(iMin, iMax, (*value) ? AccentU32(s, 0.16f) : IM_COL32(255, 255, 255, 11), 6.0f * sc);
    dl->AddRect(iMin, iMax, (*value) ? AccentU32(s, 0.36f) : IM_COL32(255, 255, 255, 18), 6.0f * sc, 0, 1.0f);
    DrawFeatureIcon(dl, key, ImVec2((iMin.x + iMax.x) * 0.5f, (iMin.y + iMax.y) * 0.5f), 6.6f * sc,
                    (*value) ? AccentLightU32(s) : nyx::colors::TextSecondary);

    ImFont* fBody = s.fontBody ? s.fontBody : ImGui::GetFont();
    ImFont* fSmall = s.fontSmall ? s.fontSmall : ImGui::GetFont();
    const float tx = iMax.x + 12.0f * sc;
    dl->AddText(fBody, 14.5f * sc, ImVec2(tx, p.y + 9.5f * sc), nyx::colors::TextPrimary, label);
    if (badge && badge[0]) {
        const ImVec2 ls = fBody->CalcTextSizeA(14.5f * sc, 1000.0f, 0.0f, label);
        const ImVec2 bs = fSmall->CalcTextSizeA(11.0f * sc, 1000.0f, 0.0f, badge);
        const ImVec2 bMin(tx + ls.x + 8.0f * sc, p.y + 10.5f * sc);
        const ImVec2 bMax(bMin.x + bs.x + 12.0f * sc, bMin.y + 17.5f * sc);
        const ImU32 bc = badgeCol ? badgeCol : AccentLightU32(s);
        dl->AddRectFilled(bMin, bMax, WithAlpha(bc, 0.16f), 8.0f * sc);
        dl->AddText(fSmall, 11.0f * sc, ImVec2(bMin.x + 6.0f * sc, bMin.y + 2.5f * sc), bc, badge);
    }
    if (desc && desc[0]) {
        dl->AddText(fSmall, 12.4f * sc, ImVec2(tx, p.y + 30.0f * sc), nyx::colors::TextTertiary, desc);
    }

    // Right controls (optional keybind + On/Off text + switch)
    float rx = p.x + w - 15.0f * sc - 40.0f * sc;
    ImGui::SetCursorScreenPos(ImVec2(rx, p.y + (rowH - 20.0f * sc) * 0.5f));
    DrawFluentSwitch(key, value, s);

    const char* stTxt = (*value) ? "On" : "Off";
    const ImVec2 ss = fSmall->CalcTextSizeA(12.5f * sc, 1000.0f, 0.0f, stTxt);
    dl->AddText(fSmall, 12.5f * sc, ImVec2(rx - ss.x - 10.0f * sc, p.y + (rowH - ss.y) * 0.5f),
                (*value) ? nyx::colors::TextSecondary : nyx::colors::TextTertiary, stTxt);

    if (keybindPtr) {
        char kId[64];
        std::snprintf(kId, sizeof(kId), "##kb_%s", key);
        ImGui::SetCursorScreenPos(ImVec2(rx - 98.0f * sc, p.y + (rowH - 24.0f * sc) * 0.5f));
        DrawKeybindButton(kId, keybindPtr, s);
    }

    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rowH));
}

void RowSlider(const char* key, const char* label, const char* desc, float* val,
               float vmin, float vmax, const char* unit, int decimals, NyxUiState& s, bool firstInCard, bool isExpander = false) {
    const float sc = s.uiScale;
    const float rowH = (isExpander ? 42.0f : 54.0f) * sc;
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    if (!firstInCard || isExpander) DrawRowDivider(dl, p.x, p.y, w);
    if (isExpander) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + rowH), IM_COL32(0, 0, 0, 38), 0.0f);

    ImFont* fBody = s.fontBody ? s.fontBody : ImGui::GetFont();
    ImFont* fSmall = s.fontSmall ? s.fontSmall : ImGui::GetFont();
    const float tx = p.x + (isExpander ? 56.0f : 16.0f) * sc;
    dl->AddText(fBody, (isExpander ? 13.0f : 14.5f) * sc,
                ImVec2(tx, p.y + (isExpander ? 12.5f : 9.5f) * sc),
                isExpander ? nyx::colors::TextSecondary : nyx::colors::TextPrimary, label);
    if (!isExpander && desc && desc[0]) {
        dl->AddText(fSmall, 12.4f * sc, ImVec2(tx, p.y + 30.0f * sc), nyx::colors::TextTertiary, desc);
    }

    const float slW = 148.0f * sc;
    const float sx = p.x + w - 15.0f * sc - slW;
    ImGui::SetCursorScreenPos(ImVec2(sx, p.y + (rowH - 22.0f * sc) * 0.5f));
    DrawPremiumSlider(key, val, vmin, vmax, unit, decimals, s, 148.0f);

    char vbuf[32];
    if (decimals == 0) std::snprintf(vbuf, sizeof(vbuf), "%.0f%s", *val, unit);
    else std::snprintf(vbuf, sizeof(vbuf), "%.*f%s", decimals, *val, unit);
    ImFont* fMono = s.fontMono ? s.fontMono : fSmall;
    const ImVec2 vs = fMono->CalcTextSizeA(12.5f * sc, 1000.0f, 0.0f, vbuf);
    const SliderAnim& sa = GetAnim().sliders[FastHash(key)];
    dl->AddText(fMono, 12.5f * sc, ImVec2(sx - vs.x - 12.0f * sc, p.y + (rowH - vs.y) * 0.5f),
                sa.tickT > 0.2f ? IM_COL32(255, 255, 255, 255) : nyx::colors::TextSecondary, vbuf);

    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rowH));
}

void RowCombo(const char* key, const char* label, const char* desc, int* cur,
              const char* const* items, int count, NyxUiState& s, bool firstInCard, bool isExpander = false) {
    const float sc = s.uiScale;
    const float rowH = (isExpander ? 44.0f : 54.0f) * sc;
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    if (!firstInCard || isExpander) DrawRowDivider(dl, p.x, p.y, w);
    if (isExpander) dl->AddRectFilled(p, ImVec2(p.x + w, p.y + rowH), IM_COL32(0, 0, 0, 38), 0.0f);

    ImFont* fBody = s.fontBody ? s.fontBody : ImGui::GetFont();
    ImFont* fSmall = s.fontSmall ? s.fontSmall : ImGui::GetFont();
    const float tx = p.x + (isExpander ? 56.0f : 16.0f) * sc;
    dl->AddText(fBody, (isExpander ? 13.0f : 14.5f) * sc,
                ImVec2(tx, p.y + (isExpander ? 13.0f : 9.5f) * sc),
                isExpander ? nyx::colors::TextSecondary : nyx::colors::TextPrimary, label);
    if (!isExpander && desc && desc[0]) {
        dl->AddText(fSmall, 12.4f * sc, ImVec2(tx, p.y + 30.0f * sc), nyx::colors::TextTertiary, desc);
    }

    const float cw = 180.0f * sc;
    ImGui::SetCursorScreenPos(ImVec2(p.x + w - 15.0f * sc - cw, p.y + (rowH - 30.0f * sc) * 0.5f));
    DrawFluentCombo(key, cur, items, count, s, 180.0f);

    ImGui::SetCursorScreenPos(ImVec2(p.x, p.y + rowH));
}

// ----------------------------------------------------------------------------
// HSV Colour Picker Popup
// ----------------------------------------------------------------------------
void DrawColorPickerPopup(NyxUiState& s) {
    AnimBank& anim = GetAnim();
    if (!anim.activeColorPtr) return;
    const float sc = s.uiScale;
    ImVec4& target = *anim.activeColorPtr;

    ImGui::SetNextWindowSize(ImVec2(248.0f * sc, 290.0f * sc), ImGuiCond_Always);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, ImGui::ColorConvertU32ToFloat4(nyx::colors::PopupBg));
    ImGui::PushStyleColor(ImGuiCol_Border, ImGui::ColorConvertU32ToFloat4(nyx::colors::CardStroke));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 10.0f * sc);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f * sc, 12.0f * sc));

    if (ImGui::BeginPopup("##nyx_hsv_picker")) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImFont* fBold = s.fontBold ? s.fontBold : ImGui::GetFont();
        dl->AddText(fBold, 12.5f * sc, ImGui::GetCursorScreenPos(), nyx::colors::TextPrimary, anim.activeColorKey.c_str());
        ImGui::Dummy(ImVec2(0.0f, 20.0f * sc));

        // 2D Saturation/Value Square
        const float svW = 224.0f * sc, svH = 148.0f * sc;
        const ImVec2 svP = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##sv_pad", ImVec2(svW, svH));
        if (ImGui::IsItemActive()) {
            anim.pickerS = Clamp01((ImGui::GetIO().MousePos.x - svP.x) / svW);
            anim.pickerV = Clamp01(1.0f - (ImGui::GetIO().MousePos.y - svP.y) / svH);
            ImGui::ColorConvertHSVtoRGB(anim.pickerH, anim.pickerS, anim.pickerV, target.x, target.y, target.z);
        }
        float hr, hg, hb;
        ImGui::ColorConvertHSVtoRGB(anim.pickerH, 1.0f, 1.0f, hr, hg, hb);
        dl->AddRectFilledMultiColor(svP, ImVec2(svP.x + svW, svP.y + svH),
                                    IM_COL32(255, 255, 255, 255), ImGui::ColorConvertFloat4ToU32(ImVec4(hr, hg, hb, 1)),
                                    ImGui::ColorConvertFloat4ToU32(ImVec4(hr, hg, hb, 1)), IM_COL32(255, 255, 255, 255));
        dl->AddRectFilledMultiColor(svP, ImVec2(svP.x + svW, svP.y + svH),
                                    IM_COL32(0, 0, 0, 0), IM_COL32(0, 0, 0, 0),
                                    IM_COL32(0, 0, 0, 255), IM_COL32(0, 0, 0, 255));
        dl->AddRect(svP, ImVec2(svP.x + svW, svP.y + svH), IM_COL32(255, 255, 255, 34), 4.0f * sc);
        dl->AddCircle(ImVec2(svP.x + anim.pickerS * svW, svP.y + (1.0f - anim.pickerV) * svH), 6.0f * sc,
                      IM_COL32(255, 255, 255, 255), 16, 2.0f);

        ImGui::Dummy(ImVec2(0.0f, 8.0f * sc));

        // Hue Spectrum Bar
        const float hueH = 12.0f * sc;
        const ImVec2 hP = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##hue_bar", ImVec2(svW, hueH));
        if (ImGui::IsItemActive()) {
            anim.pickerH = Clamp01((ImGui::GetIO().MousePos.x - hP.x) / svW);
            ImGui::ColorConvertHSVtoRGB(anim.pickerH, anim.pickerS, anim.pickerV, target.x, target.y, target.z);
        }
        const ImU32 stops[7] = {
            IM_COL32(255, 0, 0, 255), IM_COL32(255, 255, 0, 255), IM_COL32(0, 255, 0, 255),
            IM_COL32(0, 255, 255, 255), IM_COL32(0, 0, 255, 255), IM_COL32(255, 0, 255, 255),
            IM_COL32(255, 0, 0, 255)
        };
        const float segW = svW / 6.0f;
        for (int i = 0; i < 6; ++i) {
            dl->AddRectFilledMultiColor(ImVec2(hP.x + segW * i, hP.y),
                                        ImVec2(hP.x + segW * (i + 1), hP.y + hueH),
                                        stops[i], stops[i + 1], stops[i + 1], stops[i]);
        }
        dl->AddCircleFilled(ImVec2(hP.x + anim.pickerH * svW, hP.y + hueH * 0.5f), 7.5f * sc,
                            IM_COL32(255, 255, 255, 255), 16);

        ImGui::Dummy(ImVec2(0.0f, 10.0f * sc));
        char hex[8];
        FormatHex(target, hex);
        const ImVec2 swP = ImGui::GetCursorScreenPos();
        dl->AddRectFilled(swP, ImVec2(swP.x + 28.0f * sc, swP.y + 24.0f * sc), Vec4ToU32(target), 5.0f * sc);
        dl->AddRect(swP, ImVec2(swP.x + 28.0f * sc, swP.y + 24.0f * sc), IM_COL32(255, 255, 255, 50), 5.0f * sc);
        dl->AddText(fBold, 12.0f * sc, ImVec2(swP.x + 38.0f * sc, swP.y + 5.0f * sc), nyx::colors::TextPrimary, hex);
        ImGui::Dummy(ImVec2(0.0f, 30.0f * sc));

        // 7 quick swatches
        const float qSz = 26.0f * sc;
        for (int i = 0; i < 7; ++i) {
            if (i > 0) ImGui::SameLine(0.0f, 7.0f * sc);
            const ImVec2 qp = ImGui::GetCursorScreenPos();
            char qid[24];
            std::snprintf(qid, sizeof(qid), "##qsw_%d", i);
            ImGui::InvisibleButton(qid, ImVec2(qSz, 20.0f * sc));
            dl->AddRectFilled(qp, ImVec2(qp.x + qSz, qp.y + 20.0f * sc), Vec4ToU32(kAccentPresets[i]), 4.0f * sc);
            if (ImGui::IsItemClicked()) {
                target = kAccentPresets[i];
                ImGui::ColorConvertRGBtoHSV(target.x, target.y, target.z, anim.pickerH, anim.pickerS, anim.pickerV);
            }
        }
        ImGui::EndPopup();
    } else {
        anim.activeColorPtr = nullptr;
    }
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

void ColorTile(const char* id, const char* label, const char* desc, ImVec4* colorPtr, NyxUiState& s, float w) {
    const float sc = s.uiScale;
    const float h = 56.0f * sc;
    const ImVec2 p = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton(id, ImVec2(w, h));
    const bool hov = ImGui::IsItemHovered();
    const bool clicked = ImGui::IsItemClicked();

    if (clicked) {
        AnimBank& anim = GetAnim();
        anim.activeColorKey = label;
        anim.activeColorPtr = colorPtr;
        ImGui::ColorConvertRGBtoHSV(colorPtr->x, colorPtr->y, colorPtr->z, anim.pickerH, anim.pickerS, anim.pickerV);
        ImGui::OpenPopup("##nyx_hsv_picker");
    }

    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(p, ImVec2(p.x + w, p.y + h), hov ? nyx::colors::CardBgHover : nyx::colors::CardBg, kCardRound * sc);
    dl->AddRect(p, ImVec2(p.x + w, p.y + h), hov ? AccentU32(s, 0.46f) : nyx::colors::CardStroke, kCardRound * sc);

    ImFont* fBody = s.fontBody ? s.fontBody : ImGui::GetFont();
    ImFont* fSmall = s.fontSmall ? s.fontSmall : ImGui::GetFont();
    dl->AddText(fBody, 13.8f * sc, ImVec2(p.x + 12.0f * sc, p.y + 10.0f * sc), nyx::colors::TextPrimary, label);
    dl->AddText(fSmall, 11.8f * sc, ImVec2(p.x + 12.0f * sc, p.y + 30.0f * sc), nyx::colors::TextTertiary, desc);

    char hex[8];
    FormatHex(*colorPtr, hex);
    const ImVec2 chMin(p.x + w - 92.0f * sc, p.y + 15.0f * sc);
    const ImVec2 chMax(p.x + w - 11.0f * sc, p.y + 41.0f * sc);
    dl->AddRectFilled(chMin, chMax, IM_COL32(0, 0, 0, 68), 6.0f * sc);
    dl->AddRect(chMin, chMax, IM_COL32(255, 255, 255, 26), 6.0f * sc);
    dl->AddRectFilled(ImVec2(chMin.x + 5.0f * sc, chMin.y + 4.0f * sc),
                      ImVec2(chMin.x + 22.0f * sc, chMax.y - 4.0f * sc), Vec4ToU32(*colorPtr), 4.0f * sc);
    dl->AddText(fSmall, 10.5f * sc, ImVec2(chMin.x + 27.0f * sc, chMin.y + 7.0f * sc), nyx::colors::TextSecondary, hex);
}

// ----------------------------------------------------------------------------
// Tab Content Renderers (All 5 Tabs: Aim, Esp, Colors, Extras, Misc)
// ----------------------------------------------------------------------------
void RenderAimTab(NyxUiState& s) {
    // Aimbot Read Only owns targeting while enabled: force the other aim paths off.
    if (s.aimbotReadOnly) {
        s.aimMode = 0;
        s.kcsafeSilentAim = false;
        s.forceaim = false;
    }

    DrawPaneHeader("Aim", "Targeting priorities, weapon handling, and smoothing curves", s);

    CardScope cro = BeginSectionCard("Aimbot Read Only", "Host mouse-stroke aim - zero guest memory writes", s);
    char roDesc[224];
    const char* roText = "Host input aim via mouse strokes - zero guest memory writes";
    if (s.aimbotReadOnly) {
        if (s.key_aimbotReadOnly <= 0) {
            std::snprintf(roDesc, sizeof(roDesc), "Active - no keybind set (bind a key) | guest writes 0");
        } else if (s.aimReadOnlyPhase == 4) {
            std::snprintf(roDesc, sizeof(roDesc), "Tracking ID %u  ang %.2f  dist %.1f m | %llu strokes | writes 0",
                          s.aimReadOnlyTargetId, s.aimReadOnlyAngle, s.aimReadOnlyDist,
                          s.aimReadOnlyStrokes);
        } else if (s.aimReadOnlyPhase == 5) {
            std::snprintf(roDesc, sizeof(roDesc), "Calibrating - keep F1 look mode on, release fire | writes 0");
        } else if (s.aimReadOnlyPhase == 6) {
            std::snprintf(roDesc, sizeof(roDesc), "Trigger held - turn F1 look mode on | writes 0");
        } else if (s.aimReadOnlyPhase == 3) {
            std::snprintf(roDesc, sizeof(roDesc), "Active - scanning, no target in cone | writes 0");
        } else if (s.aimReadOnlyPhase == 2) {
            std::snprintf(roDesc, sizeof(roDesc), "Active - waiting for game state | writes 0");
        } else if (s.aimReadOnlyCalibrated) {
            std::snprintf(roDesc, sizeof(roDesc), "Ready - hold trigger in F1 look mode | %llu strokes | writes 0",
                          s.aimReadOnlyStrokes);
        } else {
            std::snprintf(roDesc, sizeof(roDesc), "Hold trigger - calibration pending | writes 0");
        }
        roText = roDesc;
    }
    RowToggle("aimbotReadOnly", "Aimbot Read Only", roText, &s.aimbotReadOnly, s, true,
              &s.key_aimbotReadOnly, "Read Only", nyx::colors::Success);
    EndSectionCard(cro, s);

    CardScope c0 = BeginSectionCard("Targeting Mode", "Select how target priority is computed", s);
    RowCombo("##aimMode", "Aim Mode", "Primary target selection strategy", &s.aimMode, kAimModes, 6, s, true);
    EndSectionCard(c0, s);

    CardScope c1 = BeginSectionCard("Combat Core", "Primary aiming and target filtering controls", s);
    RowToggle("kcsafeSilentAim", "Silent Aim (Safe)", "Subtle silent redirect with safe profile", &s.kcsafeSilentAim, s, true, &s.key_kcsafeSilentAim, "Safe", nyx::colors::Success);
    RowToggle("forceaim", "Forced Aim Lock", "Maintain lock onto active target", &s.forceaim, s, false, &s.key_forceaim);
    RowToggle("IgnoreKnocked", "Ignore Knocked", "Exclude downed players from targeting", &s.IgnoreKnocked, s, false);
    RowToggle("UpPlayer", "Up Player", "Elevate target reference offset", &s.UpPlayer, s, false, &s.key_UpPlayer);
    EndSectionCard(c1, s);

    CardScope c2 = BeginSectionCard("Weapon Handling", "Fire rate, stability, and magazine utilities", s);
    RowToggle("UnlimitedAmmo", "Unlimited Ammo", "Bypass ammo depletion counter", &s.UnlimitedAmmo, s, true);
    RowToggle("RapidFire", "Rapid Fire", "Accelerate weapon fire cadence", &s.RapidFire, s, false);
    if (s.RapidFire) RowSlider("RapidFireSpeed", "Rapid Fire Speed", "", &s.RapidFireSpeed, 1.0f, 20.0f, "x", 1, s, false, true);
    RowToggle("NoRecoil", "No Recoil", "Dampen vertical and horizontal kickback", &s.NoRecoil, s, false);
    RowToggle("FastReload", "Fast Reload", "Shorten weapon reload cycle duration", &s.FastReload, s, false);
    EndSectionCard(c2, s);

    CardScope c3 = BeginSectionCard("FOV & Smoothness", "Tune radius and tracking interpolation", s);
    RowToggle("FOVEnabled", "Draw FOV Circle", "Render active acquisition radius", &s.FOVEnabled, s, true);
    RowSlider("FOV", "Field of View", "Maximum pixel radius for capture", &s.FOV, 10.0f, 360.0f, " px", 0, s, false);
    RowSlider("AimMaxDistance", "Aim Max Distance", "Ignore targets beyond this range", &s.AimMaxDistance, 10.0f, 500.0f, " m", 0, s, false);
    RowSlider("AimbotSmoothness", "Aimbot Smoothness", "Higher values create softer curves", &s.AimbotSmoothness, 0.0f, 20.0f, "", 1, s, false);
    EndSectionCard(c3, s);

    CardScope c4 = BeginSectionCard("Spin", "Rotation behavior configuration", s);
    RowToggle("spinbot", "Spin Bot V2", "Continuous yaw rotation mode", &s.spinbot, s, true, nullptr, "V2", AccentLightU32(s));
    if (s.spinbot) RowSlider("SpinSpeed", "Spin Speed", "", &s.SpinSpeed, 1.0f, 100.0f, "%", 0, s, false, true);
    EndSectionCard(c4, s);
}

void RenderEspTab(NyxUiState& s) {
    const float sc = s.uiScale;
    const float w = ImGui::GetContentRegionAvail().x;
    const ImVec2 hp = ImGui::GetCursorScreenPos();
    DrawPaneHeader("Esp", "Visual overlays, player info tags, and live anchor editor", s);
    const ImVec2 afterP = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(hp.x + w - 210.0f * sc, hp.y + 10.0f * sc));
    if (DrawFluentButton("Refresh##esp_ref", ImVec2(92.0f * sc, 28.0f * sc), s)) {
        s.requestRefreshEsp = true;
        NyxUi_Notify(s, "ESP refreshed", "Re-synchronized overlay cache.", NyxToastTone::Success);
    }
    ImGui::SameLine(0.0f, 8.0f * sc);
    if (DrawFluentButton("Esp Editor##open_ed", ImVec2(108.0f * sc, 28.0f * sc), s, true)) {
        s.showEspEditor = true;
        s.ESPEditor = true;
    }
    ImGui::SetCursorScreenPos(afterP);

    CardScope c1 = BeginSectionCard("Geometry & Lines", "2D overlay boxes, snaplines, and skeleton", s);
    RowToggle("ESPLine", "Esp Line", "Snapline connecting origin to target", &s.ESPLine, s, true);
    if (s.ESPLine)
    {
        RowCombo("##ESPLinePosition", "Line Origin", "", &s.ESPLinePosition, kLinePositions, 3, s, false, true);
        RowCombo("##ESPLineStyle", "Line Style", "", &s.ESPLineStyle, kLineStyles, 3, s, false, true);
        RowSlider("ESPLineWidth", "Line Width", "", &s.ESPLineWidth, 0.5f, 6.0f, " px", 1, s, false, true);
    }
    RowToggle("ESPBox", "Esp Box", "Draw bounding box around players", &s.ESPBox, s, false);
    if (s.ESPBox)
    {
        RowCombo("##ESPBoxStyle", "Box Style", "", &s.ESPBoxStyle, kBoxStyles, 3, s, false, true);
        RowToggle("ESPBoxFilled", "Fill Box", "Draw translucent fill inside the box", &s.ESPBoxFilled, s, false);
    }
    RowSlider("EspDrawDistance", "ESP Draw Dist", "Maximum ESP draw range", &s.EspDrawDistance, 10.0f, 100.0f, " m", 0, s, false, true);
    RowToggle("ESPSkeleton", "Esp Skeleton", "Articulated bone structure and joints", &s.ESPSkeleton, s, false);
    RowToggle("AimTrackLine", "Aim Track Line", "Highlight locked target trajectory", &s.AimTrackLine, s, false);
    EndSectionCard(c1, s);

    CardScope c2 = BeginSectionCard("Player Information", "Names, health bars, range, and weapons", s);
    RowToggle("ESPInformation", "Esp Information", "Master toggle for player HUD tags", &s.ESPInformation, s, true);
    RowToggle("ESPName", "Esp Name", "Display player nickname label", &s.ESPName, s, false);
    if (s.ESPName) RowCombo("##EspNameAnchor", "Name Anchor", "", &s.EspNameAnchor, kNyxAnchors, 17, s, false, true);
    RowToggle("ESPHealth", "Esp Health Bar", "Animated health bar beside box", &s.ESPHealth, s, false);
    if (s.ESPHealth) RowCombo("##EspHealthAnchor", "Health Anchor", "", &s.EspHealthAnchor, kNyxAnchors, 17, s, false, true);
    RowToggle("ESPHealthText", "Esp Health Text", "Numeric HP readout next to bar", &s.ESPHealthText, s, false);
    RowToggle("espdistance", "Esp Distance", "Show distance in meters", &s.espdistance, s, false);
    if (s.espdistance) RowCombo("##EspDistanceAnchor", "Distance Anchor", "", &s.EspDistanceAnchor, kNyxAnchors, 17, s, false, true);
    RowToggle("EspWeapon", "Esp Weapon", "Show equipped weapon icon and size", &s.EspWeapon, s, false);
    if (s.EspWeapon) RowSlider("iconsize", "Weapon Icon Size", "", &s.iconsize, 10.0f, 32.0f, " px", 0, s, false, true);
    EndSectionCard(c2, s);

    CardScope c3 = BeginSectionCard("Detection & Overlays", "Timers, branding, and stream visibility", s);
    RowToggle("HackerTag", "Detect Hacker", "Flag anomalous player behavior", &s.HackerTag, s, true, nullptr, "Alert", nyx::colors::Danger);
    RowToggle("ESPRGB", "Esp RGB", "Cycle overlay smoothly through spectrum", &s.ESPRGB, s, false);
    RowToggle("EspTimer", "Count Valid Match (180s)", "Track valid match duration", &s.EspTimer, s, false);
    RowToggle("EspShowDragonLogo", "Show Nyx Logo", "Display emblem badge on HUD", &s.EspShowDragonLogo, s, false);
    RowToggle("StreamMode", "Stream Proof", "Exclude overlay from capture", &s.StreamMode, s, false);
    RowToggle("IgnoreBots", "Ignore Bots", "Filter AI entities from rendering", &s.IgnoreBots, s, false);
    RowToggle("ShowTeammates", "Show Teammates", "Include friendly squad members", &s.ShowTeammates, s, false);
    RowSlider("EspScreenSmooth", "Screen Smooth", "Dampen projection jitter", &s.EspScreenSmooth, 0.1f, 1.0f, "", 2, s, false);
    EndSectionCard(c3, s);
}

void RenderColorsTab(NyxUiState& s) {
    const float sc = s.uiScale;
    const float availW = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* fBody = s.fontBody ? s.fontBody : ImGui::GetFont();
    ImFont* fBold = s.fontBold ? s.fontBold : ImGui::GetFont();
    ImFont* fSmall = s.fontSmall ? s.fontSmall : ImGui::GetFont();
    DrawPaneHeader("Colors", "Customize panel accent theme and every ESP element tint", s);

    // Live Visual Preview banner card (matches HTML preview)
    {
        const float bh = 94.0f * sc;
        const ImVec2 bp = ImGui::GetCursorScreenPos();
        const ImVec2 bx(bp.x + availW, bp.y + bh);
        dl->AddRectFilledMultiColor(bp, bx, AccentU32(s, 0.14f), IM_COL32(255, 255, 255, 7), IM_COL32(255, 255, 255, 7), AccentU32(s, 0.10f));
        dl->AddRect(bp, bx, AccentU32(s, 0.28f), kCardRound * sc);
        dl->AddText(fBold, 14.5f * sc, ImVec2(bp.x + 16.0f * sc, bp.y + 24.0f * sc), nyx::colors::TextPrimary, "Live Visual Preview");
        dl->AddText(fSmall, 12.0f * sc, ImVec2(bp.x + 16.0f * sc, bp.y + 48.0f * sc), nyx::colors::TextSecondary,
                    "Pick an accent swatch or click any tile to open the HSV picker.");

        const float pw = 168.0f * sc, ph = 78.0f * sc;
        const ImVec2 pm(bx.x - pw - 14.0f * sc, bp.y + (bh - ph) * 0.5f);
        const ImVec2 px(pm.x + pw, pm.y + ph);
        dl->AddRectFilled(pm, px, IM_COL32(8, 5, 7, 200), 6.0f * sc);
        dl->AddRect(pm, px, IM_COL32(255, 255, 255, 22), 6.0f * sc);
        dl->PushClipRect(pm, px, true);
        for (float gx = pm.x; gx < px.x; gx += 14.0f * sc) dl->AddLine(ImVec2(gx, pm.y), ImVec2(gx, px.y), IM_COL32(255, 255, 255, 11));
        for (float gy = pm.y; gy < px.y; gy += 14.0f * sc) dl->AddLine(ImVec2(pm.x, gy), ImVec2(px.x, gy), IM_COL32(255, 255, 255, 11));
        const ImVec2 mc((pm.x + px.x) * 0.5f, (pm.y + px.y) * 0.5f + 2.0f * sc);
        dl->AddCircle(mc, 30.0f * sc, WithAlpha(Vec4ToU32(s.FOVColor), 0.55f), 64, 1.2f);
        dl->AddLine(ImVec2(mc.x, pm.y + 2.0f), ImVec2(mc.x, mc.y - 20.0f * sc), Vec4ToU32(s.ESPLineColor), 1.2f);
        dl->AddRect(ImVec2(mc.x - 16.0f * sc, mc.y - 20.0f * sc), ImVec2(mc.x + 16.0f * sc, mc.y + 26.0f * sc), Vec4ToU32(s.ESPBoxColor), 0.0f, 0, 1.4f);
        dl->AddRectFilled(ImVec2(mc.x - 22.0f * sc, mc.y - 16.0f * sc), ImVec2(mc.x - 19.0f * sc, mc.y + 26.0f * sc), Vec4ToU32(s.ESPHealthColor));
        dl->AddText(fSmall, 10.0f * sc, ImVec2(mc.x - 16.0f * sc, pm.y + 6.0f * sc), Vec4ToU32(s.ESPNameColor), "Player");
        const ImU32 sk = Vec4ToU32(s.ESPSkeletonColor);
        dl->AddCircle(ImVec2(mc.x, mc.y - 12.0f * sc), 4.0f * sc, sk, 12, 1.2f);
        dl->AddLine(ImVec2(mc.x, mc.y - 8.0f * sc), ImVec2(mc.x, mc.y + 8.0f * sc), sk, 1.2f);
        dl->AddLine(ImVec2(mc.x - 9.0f * sc, mc.y - 2.0f * sc), ImVec2(mc.x + 9.0f * sc, mc.y - 2.0f * sc), sk, 1.2f);
        dl->AddLine(ImVec2(mc.x, mc.y + 8.0f * sc), ImVec2(mc.x - 7.0f * sc, mc.y + 22.0f * sc), sk, 1.2f);
        dl->AddLine(ImVec2(mc.x, mc.y + 8.0f * sc), ImVec2(mc.x + 7.0f * sc, mc.y + 22.0f * sc), sk, 1.2f);
        dl->PopClipRect();
        ImGui::Dummy(ImVec2(availW, bh + 12.0f * sc));
    }

    // Accent presets strip card
    CardScope ca = BeginSectionCard("Theme & Brand Accent", "Applies live across the whole panel", s);
    const ImVec2 ap = ImGui::GetCursorScreenPos();
    const float rowH = 54.0f * sc;
    dl->AddText(fBody, 14.5f * sc, ImVec2(ap.x + 16.0f * sc, ap.y + 9.5f * sc), nyx::colors::TextPrimary, "Accent Color");
    dl->AddText(fSmall, 12.4f * sc, ImVec2(ap.x + 16.0f * sc, ap.y + 30.0f * sc), nyx::colors::TextTertiary, "Toggles, sliders, tabs, glows & embers");

    const float startX = ap.x + availW - 16.0f * sc - 7.0f * 32.0f * sc;
    for (int i = 0; i < 7; ++i) {
        const ImVec2 cp(startX + i * 32.0f * sc + 12.0f * sc, ap.y + rowH * 0.5f);
        ImGui::SetCursorScreenPos(ImVec2(cp.x - 12.0f * sc, cp.y - 12.0f * sc));
        char aid[24];
        std::snprintf(aid, sizeof(aid), "##acc_%d", i);
        ImGui::InvisibleButton(aid, ImVec2(24.0f * sc, 24.0f * sc));
        const ImU32 pc = Vec4ToU32(kAccentPresets[i]);
        const bool sel = std::fabs(s.accentColor.x - kAccentPresets[i].x) < 0.02f &&
                         std::fabs(s.accentColor.y - kAccentPresets[i].y) < 0.02f;
        if (sel) dl->AddCircleFilled(cp, 14.0f * sc, WithAlpha(pc, 0.30f), 20);
        dl->AddCircleFilled(cp, 11.0f * sc, pc, 20);
        if (sel) dl->AddCircle(cp, 12.5f * sc, IM_COL32(255, 255, 255, 255), 20, 1.8f);
        if (ImGui::IsItemClicked()) { s.accentColor = kAccentPresets[i]; s.rgbMode = false; }
    }
    ImGui::SetCursorScreenPos(ImVec2(ap.x, ap.y + rowH));
    RowToggle("rgbMode", "RGB Cycle Mode", "Animate accent color spectrum", &s.rgbMode, s, false);
    if (s.rgbMode) RowSlider("rgbSpeed", "Cycle Speed", "", &s.rgbSpeed, 0.25f, 4.0f, "x", 2, s, false, true);
    EndSectionCard(ca, s);

    // 2-column ESP Element Palette
    const float gap = 8.0f * sc;
    const float colW = (availW - gap) * 0.5f;
    struct CItem { const char* id; const char* title; const char* desc; ImVec4* ptr; };
    CItem items[9] = {
        { "##c_line",  "ESP Line Color",       "Snapline origin tint",       &s.ESPLineColor },
        { "##c_box",   "ESP Box Color",        "Player bounding box",        &s.ESPBoxColor },
        { "##c_name",  "ESP Name Color",       "Player nickname label",      &s.ESPNameColor },
        { "##c_hp",    "ESP Health Color",     "Full-health bar fill",       &s.ESPHealthColor },
        { "##c_skel",  "ESP Skeleton Color",   "Joints and bones",           &s.ESPSkeletonColor },
        { "##c_track", "Aim Track Color",      "Active lock trajectory",     &s.AimTrackLineColor },
        { "##c_hack",  "Hacker Tag Color",     "Flagged entity alert",       &s.HackerTagColor },
        { "##c_fov",   "FOV Circle Color",     "Crosshair radius ring",      &s.FOVColor },
        { "##c_icon",  "Weapon Icon Color",    "Equipped weapon glyph",      &s.ICONCOLOR },
    };
    for (int i = 0; i < 9; ++i) {
        if (i % 2 == 1) ImGui::SameLine(0.0f, gap);
        ColorTile(items[i].id, items[i].title, items[i].desc, items[i].ptr, s, colW);
        if (i % 2 == 1) ImGui::Dummy(ImVec2(0.0f, gap * 0.6f));
    }
    ImGui::Dummy(ImVec2(0.0f, 6.0f * sc));
    DrawColorPickerPopup(s);
}

void RenderExtrasTab(NyxUiState& s) {
    const float sc = s.uiScale;
    DrawPaneHeader("Extras", "Movement utilities, teleport helpers, camera, and hooks", s);
    const ImVec2 fp = ImGui::GetCursorScreenPos();
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const float pillH = 30.0f * sc;
    float cx = fp.x;
    for (int i = 0; i < 5; ++i) {
        ImFont* fnt = s.fontBody ? s.fontBody : ImGui::GetFont();
        const ImVec2 ts = fnt->CalcTextSizeA(12.0f * sc, 1000.0f, 0.0f, kExtrasFilters[i]);
        const float bw = ts.x + 22.0f * sc;
        ImGui::SetCursorScreenPos(ImVec2(cx, fp.y));
        char eid[24];
        std::snprintf(eid, sizeof(eid), "##ef_%d", i);
        ImGui::InvisibleButton(eid, ImVec2(bw, pillH));
        const bool active = (static_cast<int>(s.extrasFilter) == i);
        const bool hov = ImGui::IsItemHovered();
        dl->AddRectFilled(ImVec2(cx, fp.y), ImVec2(cx + bw, fp.y + pillH),
                          active ? AccentU32(s, 0.22f) : (hov ? IM_COL32(255, 255, 255, 18) : IM_COL32(255, 255, 255, 10)), 6.0f * sc);
        if (active) dl->AddRect(ImVec2(cx, fp.y), ImVec2(cx + bw, fp.y + pillH), AccentU32(s, 0.55f), 6.0f * sc);
        dl->AddText(fnt, 12.0f * sc, ImVec2(cx + 11.0f * sc, fp.y + 7.5f * sc),
                    active ? IM_COL32(255, 255, 255, 255) : nyx::colors::TextSecondary, kExtrasFilters[i]);
        if (ImGui::IsItemClicked()) s.extrasFilter = static_cast<NyxExtrasFilter>(i);
        cx += bw + 6.0f * sc;
    }
    ImGui::SetCursorScreenPos(ImVec2(fp.x, fp.y + pillH + 12.0f * sc));

    const bool showAll = (s.extrasFilter == NyxExtrasFilter::All);
    if (showAll || s.extrasFilter == NyxExtrasFilter::Movement) {
        CardScope c = BeginSectionCard("Movement & Flight", "Altitude, climb assist, and speed", s);
        RowToggle("flyhack", "Flight Patch (AoB)", "Core flight pattern toggle", &s.flyhack, s, true, &s.key_flyhack);
        RowToggle("FLYHACKINTTTT", "Fly X80 (Altitude)", "High-altitude preset level 80", &s.FLYHACKINTTTT, s, false, nullptr, "X80");
        RowToggle("FlyHack80xx", "Fly X80 Matrix", "Matrix-based X80 vertical offset", &s.FlyHack80xx, s, false);
        RowToggle("FLYHACKX400", "Fly X40", "Moderate altitude preset level 40", &s.FLYHACKX400, s, false);
        RowToggle("FlyHack50x", "Invisible Fly (50m)", "Elevated stealth flight preset", &s.FlyHack50x, s, false);
        RowToggle("FlyHack", "Zero-Gravity Fly", "Low-gravity free-floating movement", &s.FlyHack, s, false);
        RowToggle("ClimbUpEnabled", "Climb Assist", "Smooth vertical surface climbing", &s.ClimbUpEnabled, s, false);
        RowToggle("ClimbUpV2Enabled", "Climb Up V2", "Configurable vertical climb height", &s.ClimbUpV2Enabled, s, false, nullptr, "V2");
        if (s.ClimbUpV2Enabled) RowSlider("ClimbUpV2Value", "Climb Height", "", &s.ClimbUpV2Value, 0.5f, 12.0f, " m", 1, s, false, true);
        RowToggle("speedint", "Speed Boost (Timer)", "Timer-based velocity modifier", &s.speedint, s, false, &s.key_speedint);
        RowToggle("speedext", "Speed Boost Normal", "Standard velocity modifier", &s.speedext, s, false);
        EndSectionCard(c, s);
    }
    if (showAll || s.extrasFilter == NyxExtrasFilter::Teleport) {
        CardScope c = BeginSectionCard("Teleport & Positioning", "Proximity jumps and wall traversal", s);
        RowToggle("tele", "Teleport Kill (10m)", "Close-range 10m reposition", &s.tele, s, true, &s.key_tele);
        RowToggle("ShakeKill", "Shake Kill", "Rapid positional jitter profile", &s.ShakeKill, s, false);
        RowToggle("DownPlayer", "Down Player", "Lower target vertical anchor", &s.DownPlayer, s, false);
        RowToggle("undergroundkill", "Underground Kill", "Sub-surface offset positioning", &s.undergroundkill, s, false);
        RowToggle("Kcspawnkill", "Spawn Kill", "Spawn zone positioning helper", &s.Kcspawnkill, s, false);
        RowToggle("teliport", "Quick Teleport", "Instant hotkey jump toggle", &s.teliport, s, false, &s.key_teliport);
        RowToggle("teliportwall", "AI Teleport Wall", "Assisted wall-edge traversal", &s.teliportwall, s, false);
        RowToggle("teleportmap", "Mark Map Teleport", "Jump to map marker waypoint", &s.teleportmap, s, false);
        EndSectionCard(c, s);
    }
    if (showAll || s.extrasFilter == NyxExtrasFilter::Camera) {
        CardScope c = BeginSectionCard("Camera & World", "Perspective offsets and visibility", s);
        RowToggle("cameraleftt", "Camera Left (AoB)", "Shift shoulder camera left", &s.cameraleftt, s, true);
        RowToggle("visionhackkk", "Wide Vision (AoB)", "Expand horizontal perspective", &s.visionhackkk, s, false);
        RowToggle("wallhack", "Wallhack (AoB)", "Entity visibility across occluders", &s.wallhack, s, false, nullptr, "AoB");
        EndSectionCard(c, s);
    }
    if (showAll || s.extrasFilter == NyxExtrasFilter::Hooks) {
        CardScope c = BeginSectionCard("Advanced Hooks", "Experimental modes — review warnings", s);
        RowToggle("brsutfiree", "Nyx Mode", "High-intensity burst profile", &s.brsutfiree, s, true, nullptr, "Exp");
        RowToggle("highjumppp", "Nyx Mode Ultra", "Experimental preset (not recommended)", &s.highjumppp, s, false, nullptr, "Caution", nyx::colors::Warning);
        RowToggle("EnemyPullEnabled", "Pull 360", "Omnidirectional target pull radius", &s.EnemyPullEnabled, s, false);
        RowToggle("SniperScope", "Sniper End Method", "Scope exit optimization", &s.SniperScope, s, false);
        EndSectionCard(c, s);
    }
}

void RenderMiscTab(NyxUiState& s) {
    const float sc = s.uiScale;
    if (s.texBanner) {
        const float hw = ImGui::GetContentRegionAvail().x;
        const float hh = 98.0f * sc;
        const ImVec2 hp = ImGui::GetCursorScreenPos();
        const ImVec2 hx(hp.x + hw, hp.y + hh);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        dl->AddImageRounded(s.texBanner, hp, hx, ImVec2(0.0f, 0.22f), ImVec2(1.0f, 0.72f), IM_COL32(255, 255, 255, 200), kCardRound * sc);
        dl->AddRectFilledMultiColor(hp, hx, IM_COL32(12, 5, 8, 224), IM_COL32(12, 5, 8, 48), IM_COL32(12, 5, 8, 48), IM_COL32(12, 5, 8, 224));
        dl->AddRect(hp, hx, AccentU32(s, 0.34f), kCardRound * sc);
        DrawNyxLogoEmblem(dl, ImVec2(hp.x + 44.0f * sc, hp.y + hh * 0.5f), 50.0f * sc, s);
        ImFont* fDisp = s.fontDisplay ? s.fontDisplay : (s.fontBold ? s.fontBold : ImGui::GetFont());
        ImFont* fSm = s.fontSmall ? s.fontSmall : ImGui::GetFont();
        dl->AddText(fDisp, 20.0f * sc, ImVec2(hp.x + 84.0f * sc, hp.y + 28.0f * sc), IM_COL32(255, 245, 247, 255), "NYX PANEL");
        dl->AddText(fSm, 11.5f * sc, ImVec2(hp.x + 85.0f * sc, hp.y + 54.0f * sc), nyx::colors::TextSecondary, "Crimson Obsidian  |  Fluent v2.0");
        ImGui::Dummy(ImVec2(hw, hh + 12.0f * sc));
    }
    DrawPaneHeader("Misc", "Window material, scale, profiles, and UI flow preview controls", s);
    const char* kBackdrops[3] = { "Mica Dark", "Acrylic Blur", "Solid Obsidian" };
    int bdIdx = static_cast<int>(s.backdrop);

    CardScope c0 = BeginSectionCard("Appearance & Shell", "Crimson Obsidian material & scale", s);
    RowCombo("##backdropMode", "Backdrop Material", "Switch between Mica, Acrylic, and Solid", &bdIdx, kBackdrops, 3, s, true);
    s.backdrop = static_cast<NyxBackdropMode>(bdIdx);
    RowSlider("uiScale", "UI Scale", "Uniform scale multiplier (obj+0x90)", &s.uiScale, 0.80f, 1.60f, "x", 2, s, false);
    RowToggle("AutoLoadConfig", "Auto Load Config", "Restore last active profile at launch", &s.AutoLoadConfig, s, false);
    RowToggle("StreamMode_misc", "Stream Proof", "Exclude overlay from capture", &s.StreamMode, s, false);
    RowToggle("ambientParticles", "Ambient Embers", "Floating glowing particles inside panel", &s.ambientParticles, s, false);
    RowToggle("showWatermark", "Show Watermark", "Compact Nyx Panel pill at top-left", &s.showWatermark, s, false);
    EndSectionCard(c0, s);

    CardScope c1 = BeginSectionCard("Profiles (.profile.cfg)", "Bind save/load/delete callbacks in host", s);
    const ImVec2 pp = ImGui::GetCursorScreenPos();
    const float w = ImGui::GetContentRegionAvail().x;
    ImGui::SetCursorScreenPos(ImVec2(pp.x + 14.0f * sc, pp.y + 12.0f * sc));
    ImGui::PushItemWidth(w - 315.0f * sc);
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::ColorConvertU32ToFloat4(nyx::colors::InputBg));
    ImGui::InputText("##profile_name", s.profileName, sizeof(s.profileName));
    ImGui::PopStyleColor();
    ImGui::PopItemWidth();

    ImGui::SameLine(0.0f, 8.0f * sc);
    if (DrawFluentButton("Save##prof_save", ImVec2(82.0f * sc, 28.0f * sc), s, true)) {
        s.requestSaveProfile = true;
        NyxUi_Notify(s, "Configuration saved.", s.profileName, NyxToastTone::Success);
    }
    ImGui::SameLine(0.0f, 6.0f * sc);
    if (DrawFluentButton("Load##prof_load", ImVec2(82.0f * sc, 28.0f * sc), s)) {
        s.requestLoadProfile = true;
        NyxUi_Notify(s, "Configuration loaded.", s.profileName, NyxToastTone::Info);
    }
    ImGui::SameLine(0.0f, 6.0f * sc);
    if (DrawFluentButton("Delete##prof_del", ImVec2(86.0f * sc, 28.0f * sc), s, false, true)) {
        s.requestDeleteProfile = true;
        NyxUi_Notify(s, "Configuration deleted.", s.profileName, NyxToastTone::Warning);
    }
    ImGui::SetCursorScreenPos(ImVec2(pp.x, pp.y + 52.0f * sc));
    EndSectionCard(c1, s);

    CardScope c2 = BeginSectionCard("UI Screens Preview", "Test cosmetic login & hooked states", s);
    const ImVec2 ap = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(ap.x + 14.0f * sc, ap.y + 12.0f * sc));
    if (DrawFluentButton("Preview Login", ImVec2(140.0f * sc, 30.0f * sc), s)) s.screenMode = NyxScreenMode::Login;
    ImGui::SameLine(0.0f, 8.0f * sc);
    if (DrawFluentButton("Preview Hooked", ImVec2(140.0f * sc, 30.0f * sc), s)) {
        s.screenMode = NyxScreenMode::Hooked;
        GetAnim().hookedTimer = 0.0f;
    }
    ImGui::SameLine(0.0f, 8.0f * sc);
    if (DrawFluentButton("Sample Toast", ImVec2(132.0f * sc, 30.0f * sc), s, true)) {
        NyxUi_Notify(s, "Nyx Panel", "Crimson Obsidian Fluent UI is active.", NyxToastTone::Success);
    }
    ImGui::SetCursorScreenPos(ImVec2(ap.x, ap.y + 54.0f * sc));
    EndSectionCard(c2, s);
}

// ----------------------------------------------------------------------------
// ESP Editor Modal Sheet (ImDrawList Live Preview Canvas)
// ----------------------------------------------------------------------------
void RenderEspEditorSheet(NyxUiState& s, ImVec2 winPos, ImVec2 winSize) {
    const float sc = s.uiScale;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRectFilled(winPos, ImVec2(winPos.x + winSize.x, winPos.y + winSize.y),
                      nyx::colors::EditorBackdrop, kWinRound * sc);

    const ImVec2 sMin(winPos.x + 20.0f * sc, winPos.y + 20.0f * sc);
    const ImVec2 sMax(winPos.x + winSize.x - 20.0f * sc, winPos.y + winSize.y - 20.0f * sc);
    dl->AddRectFilled(sMin, sMax, nyx::colors::EditorSheetBg, 10.0f * sc);
    dl->AddRect(sMin, sMax, AccentU32(s, 0.24f), 10.0f * sc, 0, 1.0f);

    ImFont* fBold = s.fontBold ? s.fontBold : ImGui::GetFont();
    ImFont* fSmall = s.fontSmall ? s.fontSmall : ImGui::GetFont();
    dl->AddText(fBold, 16.0f * sc, ImVec2(sMin.x + 18.0f * sc, sMin.y + 13.0f * sc), nyx::colors::TextPrimary, "ESP Editor");
    dl->AddText(fSmall, 11.2f * sc, ImVec2(sMin.x + 18.0f * sc, sMin.y + 33.0f * sc), nyx::colors::TextSecondary,
                "Live ImDrawList preview — toggles & anchors sync instantly");

    ImGui::SetCursorScreenPos(ImVec2(sMax.x - 94.0f * sc, sMin.y + 15.0f * sc));
    if (DrawFluentButton("Done##ed_done", ImVec2(76.0f * sc, 28.0f * sc), s, true)) {
        s.showEspEditor = false;
        s.ESPEditor = false;
        NyxUi_Notify(s, "ESP Editor saved", "Preview layout updated.", NyxToastTone::Success);
    }
    dl->AddLine(ImVec2(sMin.x, sMin.y + 56.0f * sc), ImVec2(sMax.x, sMin.y + 56.0f * sc), nyx::colors::Divider, 1.0f);

    // Left preview canvas
    const ImVec2 cvMin(sMin.x + 16.0f * sc, sMin.y + 72.0f * sc);
    const ImVec2 cvMax(sMin.x + (sMax.x - sMin.x) * 0.52f, sMax.y - 16.0f * sc);
    dl->AddRectFilled(cvMin, cvMax, IM_COL32(0x09, 0x05, 0x07, 0xFF), 8.0f * sc);
    dl->AddRect(cvMin, cvMax, nyx::colors::CardStroke, 8.0f * sc);
    dl->PushClipRect(cvMin, cvMax, true);
    for (float gx = cvMin.x; gx < cvMax.x; gx += 26.0f * sc) dl->AddLine(ImVec2(gx, cvMin.y), ImVec2(gx, cvMax.y), IM_COL32(255, 255, 255, 10));
    for (float gy = cvMin.y; gy < cvMax.y; gy += 26.0f * sc) dl->AddLine(ImVec2(cvMin.x, gy), ImVec2(cvMax.x, gy), IM_COL32(255, 255, 255, 10));
    const char* previewNote = "Live ESP is rendered in-game";
    const ImVec2 noteSz = fSmall->CalcTextSizeA(12.0f * sc, 1000.0f, 0.0f, previewNote);
    dl->AddText(fSmall, 12.0f * sc, ImVec2((cvMin.x + cvMax.x - noteSz.x) * 0.5f, (cvMin.y + cvMax.y - noteSz.y) * 0.5f),
                nyx::colors::TextTertiary, previewNote);
    dl->PopClipRect();

    // Right controls list
    ImGui::SetCursorScreenPos(ImVec2(cvMax.x + 16.0f * sc, cvMin.y));
    ImGui::BeginChild("##ed_ctrls", ImVec2(sMax.x - cvMax.x - 32.0f * sc, cvMax.y - cvMin.y), false);
    auto miniToggle = [&](const char* lbl, const char* id, bool* ptr) {
        const ImVec2 rp = ImGui::GetCursorScreenPos();
        const float rw = ImGui::GetContentRegionAvail().x;
        dl->AddText(fSmall, 12.0f * sc, ImVec2(rp.x + 2.0f * sc, rp.y + 5.0f * sc), nyx::colors::TextPrimary, lbl);
        ImGui::SetCursorScreenPos(ImVec2(rp.x + rw - 42.0f * sc, rp.y + 3.0f * sc));
        DrawFluentSwitch(id, ptr, s);
        ImGui::SetCursorScreenPos(ImVec2(rp.x, rp.y + 30.0f * sc));
    };
    miniToggle("Snapline", "##ed_line", &s.ESPLine);
    miniToggle("Bounding Box", "##ed_box", &s.ESPBox);
    miniToggle("Skeleton Joints", "##ed_skel", &s.ESPSkeleton);
    miniToggle("Player Name", "##ed_name", &s.ESPName);
    miniToggle("Health Bar", "##ed_hp", &s.ESPHealth);
    miniToggle("Health Text", "##ed_hpt", &s.ESPHealthText);
    miniToggle("Distance Tag", "##ed_dist", &s.espdistance);
    miniToggle("Weapon Icon", "##ed_wpn", &s.EspWeapon);
    miniToggle("Aim Track Line", "##ed_atk", &s.AimTrackLine);
    miniToggle("Hacker Alert", "##ed_hck", &s.HackerTag);
    miniToggle("RGB Overlay", "##ed_rgb", &s.ESPRGB);
    ImGui::EndChild();
}

// ----------------------------------------------------------------------------
// Cosmetic Embedded Login & Hook Success Screens
// ----------------------------------------------------------------------------
void RenderHookSuccessScreen(NyxUiState& s, ImVec2 winPos, ImVec2 winSize) {
    const float sc = s.uiScale;
    AnimBank& anim = GetAnim();
    anim.hookedTimer += ImGui::GetIO().DeltaTime;
    const float t = Clamp01(anim.hookedTimer / 0.85f);

    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 center(winPos.x + winSize.x * 0.5f, winPos.y + winSize.y * 0.5f);
    const ImVec2 cIcon(center.x, center.y - 54.0f * sc);
    const float r = 34.0f * sc;

    dl->AddCircleFilled(cIcon, r, WithAlpha(nyx::colors::Success, 0.14f), 32);
    dl->PathArcTo(cIcon, r, -kPi * 0.5f, -kPi * 0.5f + EaseOutExpo(t) * kPi * 2.0f, 36);
    dl->PathStroke(nyx::colors::Success, 0, 3.0f * sc);

    if (t > 0.45f) {
        const float mt = EaseOutExpo((t - 0.45f) / 0.55f);
        const ImVec2 a(cIcon.x - 13.0f * sc, cIcon.y + 1.0f * sc);
        const ImVec2 b(cIcon.x - 3.0f * sc, cIcon.y + 11.0f * sc);
        const ImVec2 c(cIcon.x + 15.0f * sc, cIcon.y - 10.0f * sc);
        dl->AddLine(a, ImVec2(Lerp(a.x, b.x, Clamp01(mt * 2.0f)), Lerp(a.y, b.y, Clamp01(mt * 2.0f))), nyx::colors::Success, 3.4f * sc);
        if (mt > 0.5f) {
            const float m2 = (mt - 0.5f) * 2.0f;
            dl->AddLine(b, ImVec2(Lerp(b.x, c.x, m2), Lerp(b.y, c.y, m2)), nyx::colors::Success, 3.4f * sc);
        }
    }

    ImFont* fBold = s.fontBold ? s.fontBold : ImGui::GetFont();
    ImFont* fBody = s.fontBody ? s.fontBody : ImGui::GetFont();
    const char* eyebrow = "NOTIFICATION";
    const char* title = "Successfully Hooked!";
    const char* sub = "Nyx Panel overlay is ready. Press INSERT to toggle visibility.";
    const ImVec2 es = fBody->CalcTextSizeA(11.0f * sc, 1000.0f, 0.0f, eyebrow);
    const ImVec2 ts = fBold->CalcTextSizeA(22.0f * sc, 1000.0f, 0.0f, title);
    const ImVec2 ss = fBody->CalcTextSizeA(12.5f * sc, 1000.0f, 0.0f, sub);
    dl->AddText(fBody, 11.0f * sc, ImVec2(center.x - es.x * 0.5f, center.y + 2.0f * sc), nyx::colors::Success, eyebrow);
    dl->AddText(fBold, 22.0f * sc, ImVec2(center.x - ts.x * 0.5f, center.y + 22.0f * sc), nyx::colors::TextPrimary, title);
    dl->AddText(fBody, 12.5f * sc, ImVec2(center.x - ss.x * 0.5f, center.y + 56.0f * sc), nyx::colors::TextSecondary, sub);

    ImGui::SetCursorScreenPos(ImVec2(center.x - 74.0f * sc, center.y + 94.0f * sc));
    if (DrawFluentButton("Open Panel##hook_enter", ImVec2(148.0f * sc, 36.0f * sc), s, true)) {
        s.screenMode = NyxScreenMode::Main;
    }
}

void RenderEmbeddedLoginScreen(NyxUiState& s, ImVec2 winPos, ImVec2 winSize) {
    const float sc = s.uiScale;
    const ImVec2 center(winPos.x + winSize.x * 0.5f, winPos.y + winSize.y * 0.5f);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImFont* fBold = s.fontBold ? s.fontBold : ImGui::GetFont();
    ImFont* fBody = s.fontBody ? s.fontBody : ImGui::GetFont();

    DrawNyxLogoEmblem(dl, ImVec2(center.x, center.y - 118.0f * sc), 56.0f * sc, s);
    const char* title = s.loginRegisterMode ? "Create Account" : "Welcome Back";
    const char* sub = s.loginRegisterMode ? "Register with your license key (cosmetic)" : "Sign in to continue (cosmetic — auth disabled)";
    const ImVec2 ts = fBold->CalcTextSizeA(22.0f * sc, 1000.0f, 0.0f, title);
    const ImVec2 ss = fBody->CalcTextSizeA(12.0f * sc, 1000.0f, 0.0f, sub);
    dl->AddText(fBold, 22.0f * sc, ImVec2(center.x - ts.x * 0.5f, center.y - 78.0f * sc), nyx::colors::TextPrimary, title);
    dl->AddText(fBody, 12.0f * sc, ImVec2(center.x - ss.x * 0.5f, center.y - 48.0f * sc), nyx::colors::TextSecondary, sub);

    const float fw = 300.0f * sc;
    const float fx = center.x - fw * 0.5f;
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImGui::ColorConvertU32ToFloat4(nyx::colors::InputBg));
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f * sc);
    ImGui::PushItemWidth(fw);

    ImGui::SetCursorScreenPos(ImVec2(fx, center.y - 14.0f * sc));
    ImGui::InputText("##UsernameInput", s.loginUserBuf, sizeof(s.loginUserBuf));
    ImGui::SetCursorScreenPos(ImVec2(fx, center.y + 26.0f * sc));
    ImGui::InputText("##PasswordInput", s.loginPassBuf, sizeof(s.loginPassBuf), ImGuiInputTextFlags_Password);
    if (s.loginRegisterMode) {
        ImGui::SetCursorScreenPos(ImVec2(fx, center.y + 66.0f * sc));
        ImGui::InputText("##LicenseKeyInput", s.loginLicenseBuf, sizeof(s.loginLicenseBuf));
    }

    ImGui::PopItemWidth();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    const float by = center.y + (s.loginRegisterMode ? 114.0f : 74.0f) * sc;
    ImGui::SetCursorScreenPos(ImVec2(fx, by));
    if (DrawFluentButton(s.loginRegisterMode ? "Register##login_btn_active" : "Login##login_btn_active", ImVec2(fw, 38.0f * sc), s, true)) {
        s.screenMode = NyxScreenMode::Hooked;
        GetAnim().hookedTimer = 0.0f;
    }
    ImGui::SetCursorScreenPos(ImVec2(fx, by + 46.0f * sc));
    if (DrawFluentButton(s.loginRegisterMode ? "Have an account? Login##toggle_mode_btn" : "No account? Register##toggle_mode_btn", ImVec2(fw, 28.0f * sc), s)) {
        s.loginRegisterMode = !s.loginRegisterMode;
    }
}

} // namespace

// ============================================================================
// Public API Implementations
// ============================================================================
void NyxUi_InitDefaults(NyxUiState& s) {
    s = NyxUiState{};
}

void NyxUi_Notify(NyxUiState& s, const char* title, const char* message, NyxToastTone tone) {
    // Shift existing toasts down, drop oldest if full
    for (int i = 3; i > 0; --i) s.toasts[i] = s.toasts[i - 1];
    NyxToastItem& t = s.toasts[0];
    t = NyxToastItem{};
    std::snprintf(t.title, sizeof(t.title), "%s", title ? title : "");
    std::snprintf(t.message, sizeof(t.message), "%s", message ? message : "");
    t.tone = tone;
    t.elapsed = 0.0f;
    t.duration = 3.6f;
    t.active = true;
}

void NyxUi_DrawWatermark(const NyxUiState& s) {
    if (!s.showWatermark) return;
    const float sc = s.uiScale;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* fBold = s.fontBold ? s.fontBold : ImGui::GetFont();
    ImFont* fSmall = s.fontSmall ? s.fontSmall : ImGui::GetFont();

    char meta[48];
    std::snprintf(meta, sizeof(meta), "Crimson v2.0  |  %.0f FPS", ImGui::GetIO().Framerate);
    const ImVec2 ns = fBold->CalcTextSizeA(13.5f * sc, 1000.0f, 0.0f, "Nyx Panel");
    const ImVec2 ms = fSmall->CalcTextSizeA(12.2f * sc, 1000.0f, 0.0f, meta);
    const float h = 32.0f * sc;
    const float w = 38.0f * sc + ns.x + 16.0f * sc + ms.x + 14.0f * sc;
    const ImVec2 mn(16.0f * sc, 16.0f * sc);
    const ImVec2 mx(mn.x + w, mn.y + h);

    dl->AddRectFilled(mn, mx, IM_COL32(0x10, 0x08, 0x0B, 0xBD), h * 0.5f);
    dl->AddRect(mn, mx, AccentU32(s, 0.30f), h * 0.5f, 0, 1.0f);
    DrawNyxLogoEmblem(dl, ImVec2(mn.x + 17.0f * sc, mn.y + h * 0.5f), 20.0f * sc, s);
    dl->AddText(fBold, 13.5f * sc, ImVec2(mn.x + 33.0f * sc, mn.y + (h - ns.y) * 0.5f), nyx::colors::TextPrimary, "Nyx Panel");
    const float sepX = mn.x + 33.0f * sc + ns.x + 8.0f * sc;
    dl->AddLine(ImVec2(sepX, mn.y + 8.0f * sc), ImVec2(sepX, mx.y - 8.0f * sc), IM_COL32(255, 255, 255, 38), 1.0f);
    dl->AddText(fSmall, 12.2f * sc, ImVec2(sepX + 8.0f * sc, mn.y + (h - ms.y) * 0.5f), nyx::colors::TextSecondary, meta);
}

void NyxUi_DrawToasts(NyxUiState& s) {
    const float sc = s.uiScale;
    const float dt = ImGui::GetIO().DeltaTime;
    const ImVec2 disp = ImGui::GetIO().DisplaySize;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    ImFont* fBold = s.fontBold ? s.fontBold : ImGui::GetFont();
    ImFont* fSmall = s.fontSmall ? s.fontSmall : ImGui::GetFont();

    const float tw = 310.0f * sc;
    const float th = 58.0f * sc;
    float y = disp.y - 24.0f * sc;

    for (int i = 0; i < 4; ++i) {
        NyxToastItem& t = s.toasts[i];
        if (!t.active) continue;
        t.elapsed += dt;
        if (t.elapsed >= t.duration) { t.active = false; continue; }

        const float inT = EaseOutExpo(Clamp01(t.elapsed / 0.28f));
        const float outT = t.elapsed > t.duration - 0.25f ? Clamp01((t.duration - t.elapsed) / 0.25f) : 1.0f;
        const float slideX = (1.0f - inT) * 34.0f * sc + (1.0f - outT) * 34.0f * sc;
        const float al = inT * outT;

        const ImVec2 mx(disp.x - 18.0f * sc + slideX, y);
        const ImVec2 mn(mx.x - tw, mx.y - th);
        const ImU32 accentCol =
            t.tone == NyxToastTone::Success ? nyx::colors::Success :
            t.tone == NyxToastTone::Warning ? nyx::colors::Warning :
            t.tone == NyxToastTone::Error   ? nyx::colors::Danger  : AccentLightU32(s);

        dl->AddRectFilled(mn, mx, WithAlpha(nyx::colors::PopupBg, al), 9.0f * sc);
        dl->AddRect(mn, mx, WithAlpha(nyx::colors::CardStroke, al), 9.0f * sc, 0, 1.0f);
        dl->AddText(fBold, 12.5f * sc, ImVec2(mn.x + 14.0f * sc, mn.y + 11.0f * sc), WithAlpha(nyx::colors::TextPrimary, al), t.title);
        dl->AddText(fSmall, 11.2f * sc, ImVec2(mn.x + 14.0f * sc, mn.y + 30.0f * sc), WithAlpha(nyx::colors::TextSecondary, al), t.message);

        const float drain = Clamp01(1.0f - t.elapsed / t.duration);
        dl->AddRectFilled(ImVec2(mn.x, mx.y - 2.5f * sc),
                          ImVec2(mn.x + tw * drain, mx.y), WithAlpha(accentCol, al), 1.5f);
        y -= (th + 9.0f * sc);
    }
}

void NyxUi_DrawAdbStatus(const NyxUiState& s, int status, float elapsedSec, float resultSec,
                         ImVec2 areaMin, ImVec2 areaMax)
{
    struct AdbAnim { float appear = 0.0f; float progress = 0.0f; int lastStatus = 0; };
    static AdbAnim a;
    if (status == 0) { a = AdbAnim{}; return; }
    if (status != a.lastStatus)
    {
        if (status == 1) { a.appear = 0.0f; a.progress = 0.0f; }
        else if (a.lastStatus == 0) { a.progress = 0.0f; }
        a.lastStatus = status;
    }

    const ImGuiIO& io = ImGui::GetIO();
    const float dt = std::min(std::max(io.DeltaTime, 0.001f), 0.05f);
    const float kAppear = 1.0f - std::exp(-16.0f * dt);
    const float kProg   = 1.0f - std::exp(-6.5f * dt);

    float targetProgress = 0.94f;
    float fade = 1.0f;
    if (status == 1)
    {
        const float t = std::max(elapsedSec, 0.0f);
        targetProgress = 0.94f * (1.0f - std::exp(-t / 4.2f));
    }
    else if (status == 2)
    {
        targetProgress = 1.0f;
        if (resultSec > 1.05f) fade = Clamp01(1.0f - (resultSec - 1.05f) / 0.38f);
    }
    else
    {
        targetProgress = a.progress;
        if (resultSec > 1.9f) fade = Clamp01(1.0f - (resultSec - 1.9f) / 0.38f);
    }
    if (fade <= 0.001f) return;

    a.appear += (1.0f - a.appear) * kAppear;
    a.progress += (targetProgress - a.progress) * kProg;
    if (std::fabs(targetProgress - a.progress) < 0.0006f) a.progress = targetProgress;
    a.progress = Clamp01(a.progress);

    const float sc = s.uiScale;
    if (areaMax.x <= areaMin.x || areaMax.y <= areaMin.y)
    {
        areaMin = ImVec2(0.0f, 0.0f);
        areaMax = io.DisplaySize;
    }
    const float vis = Clamp01(a.appear) * Clamp01(fade);
    if (vis <= 0.002f) return;

    const float W = 330.0f * sc;
    const float H = 56.0f * sc;
    const float cx = (areaMin.x + areaMax.x) * 0.5f;
    const float slide = (1.0f - EaseOutExpo(Clamp01(a.appear))) * 12.0f * sc;
    const float x0 = cx - W * 0.5f;
    const float y0 = areaMin.y + 94.0f * sc - slide;
    const ImVec2 mn(x0, y0), mx(x0 + W, y0 + H);
    const float round = 12.0f * sc;

    const ImU32 accent = status == 2 ? nyx::colors::Success
                       : status == 3 ? nyx::colors::Danger
                                     : AccentU32(s, 1.0f);
    const ImU32 accentLt = status == 2 ? IM_COL32(0x6E, 0xE7, 0xBB, 0xFF)
                         : status == 3 ? IM_COL32(0xFC, 0xA5, 0xA5, 0xFF)
                                       : AccentLightU32(s, 1.0f);
    auto A = [vis](ImU32 c, float mult = 1.0f) { return WithAlpha(c, Clamp01(vis * mult)); };

    ImDrawList* dl = ImGui::GetForegroundDrawList();
    dl->AddRectFilled(ImVec2(mn.x - 4.0f * sc, mn.y - 4.0f * sc), ImVec2(mx.x + 4.0f * sc, mx.y + 4.0f * sc),
                      A(accent, 0.05f), round + 4.0f * sc);
    dl->AddRectFilled(ImVec2(mn.x - 1.0f * sc, mn.y + 1.5f * sc), ImVec2(mx.x + 1.0f * sc, mx.y + 3.0f * sc),
                      A(IM_COL32(0, 0, 0, 0xFF), 0.30f), round + 1.0f * sc);
    dl->AddRectFilled(mn, mx, WithAlpha(IM_COL32(0x11, 0x09, 0x0D, 0xF5), vis), round);
    dl->AddRect(mn, mx, A(accent, 0.32f), round, 0, 1.0f);
    dl->AddLine(ImVec2(mn.x + round, mn.y + 1.0f * sc), ImVec2(mx.x - round, mn.y + 1.0f * sc),
                A(IM_COL32(255, 255, 255, 255), 0.07f), 1.0f);

    const float pad = 13.0f * sc;
    const ImVec2 ic(mn.x + pad + 12.0f * sc, mn.y + 19.0f * sc);
    const float ir = 12.0f * sc;
    dl->AddRectFilled(ImVec2(ic.x - ir, ic.y - ir), ImVec2(ic.x + ir, ic.y + ir), A(accent, 0.14f), 7.0f * sc);
    dl->AddRect(ImVec2(ic.x - ir, ic.y - ir), ImVec2(ic.x + ir, ic.y + ir), A(accent, 0.40f), 7.0f * sc, 0, 1.0f);
    if (status == 1)
    {
        const float ang = static_cast<float>(ImGui::GetTime()) * 4.4f;
        dl->PathArcTo(ic, 5.4f * sc, ang, ang + 4.35f, 20);
        dl->PathStroke(A(accentLt, 1.0f), 0, 1.8f * sc);
    }
    else if (status == 2)
    {
        const ImVec2 pa(ic.x - 5.0f * sc, ic.y + 0.5f * sc);
        const ImVec2 pb(ic.x - 1.3f * sc, ic.y + 4.2f * sc);
        const ImVec2 pc(ic.x + 5.7f * sc, ic.y - 4.6f * sc);
        dl->AddLine(pa, pb, A(accentLt, 1.0f), 2.0f * sc);
        dl->AddLine(pb, pc, A(accentLt, 1.0f), 2.0f * sc);
    }
    else
    {
        dl->AddLine(ImVec2(ic.x - 4.2f * sc, ic.y - 4.2f * sc), ImVec2(ic.x + 4.2f * sc, ic.y + 4.2f * sc), A(accentLt, 1.0f), 1.9f * sc);
        dl->AddLine(ImVec2(ic.x + 4.2f * sc, ic.y - 4.2f * sc), ImVec2(ic.x - 4.2f * sc, ic.y + 4.2f * sc), A(accentLt, 1.0f), 1.9f * sc);
    }

    ImFont* fBold  = s.fontBold  ? s.fontBold  : ImGui::GetFont();
    ImFont* fSmall = s.fontSmall ? s.fontSmall : ImGui::GetFont();
    ImFont* fMono  = s.fontMono  ? s.fontMono  : fSmall;

    const char* title = status == 1 ? "Connecting to emulator"
                      : status == 2 ? "ADB Connected" : "Connection Failed";
    char pct[16];
    if (status == 3) std::snprintf(pct, sizeof(pct), "--");
    else std::snprintf(pct, sizeof(pct), "%d%%", static_cast<int>(std::lround(a.progress * 100.0f)));

    const float tx = mn.x + pad + 24.0f * sc + 9.0f * sc;
    dl->AddText(fBold, 12.4f * sc, ImVec2(tx, mn.y + 10.5f * sc), A(nyx::colors::TextPrimary, 1.0f), title);

    const ImVec2 ps = fMono->CalcTextSizeA(11.8f * sc, 1000.0f, 0.0f, pct);
    dl->AddText(fMono, 11.8f * sc, ImVec2(mx.x - pad - ps.x, mn.y + 11.5f * sc), A(accentLt, 1.0f), pct);

    const float bx0 = mn.x + pad;
    const float bx1 = mx.x - pad;
    const float by  = mn.y + 36.0f * sc;
    const float bh  = 5.0f * sc;
    const float br  = bh * 0.5f;
    const ImVec2 bMin(bx0, by), bMax(bx1, by + bh);
    dl->AddRectFilled(bMin, bMax, A(IM_COL32(255, 255, 255, 255), 0.09f), br);
    dl->AddRect(bMin, bMax, A(IM_COL32(255, 255, 255, 255), 0.05f), br, 0, 1.0f);

    const float p = Clamp01(a.progress);
    const float fillW = (bx1 - bx0) * p;
    if (fillW > bh)
    {
        const ImVec2 fMin(bx0, by), fMax(bx0 + fillW, by + bh);
        dl->AddRectFilled(fMin, fMax, A(accent, 0.92f), br);
        if (status != 3)
        {
            dl->PushClipRect(fMin, fMax, true);
            const float headW = 46.0f * sc;
            const ImU32 white = IM_COL32(255, 255, 255, 255);
            dl->AddRectFilledMultiColor(ImVec2(std::max(fMin.x, fMax.x - headW), by), fMax,
                                        A(accentLt, 0.0f), A(accentLt, 0.85f), A(accentLt, 0.85f), A(accentLt, 0.0f));
            if (status == 1)
            {
                const float bandW = 52.0f * sc;
                const float sweep = std::fmod(static_cast<float>(ImGui::GetTime()) * 0.42f, 1.0f);
                const float sx = fMin.x - bandW + (fillW + bandW) * sweep;
                dl->AddRectFilledMultiColor(ImVec2(sx, by), ImVec2(sx + bandW, by + bh),
                                            A(white, 0.0f), A(white, 0.28f), A(white, 0.28f), A(white, 0.0f));
            }
            dl->PopClipRect();
            const ImVec2 lead(fMax.x - br, by + br);
            const float pulse = status == 1 ? 0.5f + 0.5f * std::sin(static_cast<float>(ImGui::GetTime()) * 4.2f) : 0.0f;
            dl->AddCircleFilled(lead, bh * (1.35f + 0.20f * pulse), A(accentLt, 0.16f), 16);
            dl->AddCircleFilled(lead, bh * 0.60f, A(IM_COL32(255, 255, 255, 255), 0.72f), 12);
        }
    }
}

void NyxUi_Render(NyxUiState& s) {
    AnimBank& anim = GetAnim();
    ImGuiIO& io = ImGui::GetIO();
    const float dt = io.DeltaTime;
    const float now = static_cast<float>(ImGui::GetTime());

    // Live RGB accent cycle when enabled
    if (s.rgbMode) {
        anim.rgbHue = std::fmod(anim.rgbHue + dt * 0.16f * s.rgbSpeed, 1.0f);
        ImGui::ColorConvertHSVtoRGB(anim.rgbHue, 0.72f, 1.0f, s.accentColor.x, s.accentColor.y, s.accentColor.z);
    }

    // Handle active keybind capture (Esc clears)
    if (anim.listeningKey) {
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            *anim.listeningKey = 0;
            anim.listeningKey = nullptr;
        } else {
            for (int k = ImGuiKey_A; k <= ImGuiKey_Z; ++k) {
                if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(k))) {
                    *anim.listeningKey = 'A' + (k - ImGuiKey_A);
                    anim.listeningKey = nullptr;
                    break;
                }
            }
        }
    }

    NyxUi_DrawWatermark(s);
    NyxUi_DrawToasts(s);

    if (!s.open) return;

    const float sc = Clamp01((s.uiScale - 0.5f) / 1.0f) * 1.0f + 0.5f;
    s.uiScale = std::max(0.80f, std::min(1.60f, s.uiScale));
    (void)sc;

    const ImVec2 winSize(kBaseW * s.uiScale, kBaseH * s.uiScale);
    if (!s.windowPosInitialized) {
        s.windowPos = ImVec2((io.DisplaySize.x - winSize.x) * 0.5f, (io.DisplaySize.y - winSize.y) * 0.5f);
        s.windowPosInitialized = true;
    }

    ImGui::SetNextWindowPos(s.windowPos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(winSize, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, kWinRound * s.uiScale);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0));

    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoScrollbar |
                                   ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings;
    if (ImGui::Begin("Overlay", nullptr, flags)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const ImVec2 wp = ImGui::GetWindowPos();
        const ImVec2 wx(wp.x + winSize.x, wp.y + winSize.y);

        // Multi-ring soft outer elevation shadow (no CSS shadows)
        DrawSoftShadow(ImGui::GetBackgroundDrawList(), wp, wx, kWinRound * s.uiScale, s.uiScale);

        // Window backdrop material (REAL Dual-Kawase blur texture when bound!)
        const ImU32 bgCol =
            s.backdrop == NyxBackdropMode::Acrylic ? nyx::colors::WindowAcrylic :
            s.backdrop == NyxBackdropMode::Solid   ? nyx::colors::WindowSolid   : nyx::colors::WindowMica;
        if (s.texBackdropBlur && s.backdrop != NyxBackdropMode::Solid) {
            const ImVec2 ds = io.DisplaySize;
            const ImVec2 uv0(wp.x / std::max(1.0f, ds.x), wp.y / std::max(1.0f, ds.y));
            const ImVec2 uv1(wx.x / std::max(1.0f, ds.x), wx.y / std::max(1.0f, ds.y));
            dl->AddImageRounded(s.texBackdropBlur, wp, wx, uv0, uv1, IM_COL32(255, 255, 255, 255), kWinRound * s.uiScale);
            dl->AddRectFilled(wp, wx, WithAlpha(bgCol, s.backdrop == NyxBackdropMode::Acrylic ? 0.52f : 0.72f), kWinRound * s.uiScale);
        } else {
            dl->AddRectFilled(wp, wx, bgCol, kWinRound * s.uiScale);
        }

        // Exact crimson torii NYX banner wash behind titlebar & topnav — smoothly faded
        // into the obsidian panel colour so there is ZERO hard horizontal cut line!
        const float washH = 112.0f * s.uiScale;
        if (s.texBanner) {
            dl->AddImageRounded(s.texBanner, wp, ImVec2(wx.x, wp.y + washH),
                                ImVec2(0.0f, 0.28f), ImVec2(1.0f, 0.64f),
                                IM_COL32(255, 255, 255, 58), kWinRound * s.uiScale, ImDrawFlags_RoundCornersTop);
        }
        // Seamless vertical fade scrim matching WindowBg (#10090C) so the banner melts away cleanly
        dl->AddRectFilledMultiColor(wp, ImVec2(wx.x, wp.y + washH),
                                    WithAlpha(bgCol, 0.10f), WithAlpha(bgCol, 0.10f),
                                    WithAlpha(bgCol, 1.00f), WithAlpha(bgCol, 1.00f));
        // Delicate top crimson aura
        dl->AddRectFilledMultiColor(wp, ImVec2(wx.x, wp.y + 84.0f * s.uiScale),
                                    AccentU32(s, 0.13f), AccentU32(s, 0.08f),
                                    AccentU32(s, 0.0f), AccentU32(s, 0.0f));

        // True smooth diffused GPU radial cursor spotlight inside the panel (zero hard circles!)
        const ImVec2 mpLocal(io.MousePos.x - wp.x, io.MousePos.y - wp.y);
        if (!anim.spotInit) { anim.spotPos = mpLocal; anim.spotInit = true; }
        anim.spotPos.x = Lerp(anim.spotPos.x, mpLocal.x, SmoothFactor(10.0f, dt));
        anim.spotPos.y = Lerp(anim.spotPos.y, mpLocal.y, SmoothFactor(10.0f, dt));
        const bool mouseInside = (mpLocal.x >= 0 && mpLocal.x <= winSize.x && mpLocal.y >= 0 && mpLocal.y <= winSize.y);
        if (mouseInside) {
            dl->PushClipRect(wp, wx, true);
            AddRadialGradient(dl, ImVec2(wp.x + anim.spotPos.x, wp.y + anim.spotPos.y), 290.0f * s.uiScale, AccentU32(s, 0.12f), 32);
            dl->PopClipRect();
        }

        // Floating glowing crimson ember particles inside the panel!
        UpdateAndDrawEmbers(dl, anim, wp, winSize, s, dt, now, anim.spotPos);

        // Specular crimson top-edge hairline
        dl->AddRect(wp, wx, nyx::colors::CardStroke, kWinRound * s.uiScale, 0, 1.0f);
        dl->AddLine(ImVec2(wp.x + kWinRound * s.uiScale, wp.y + 0.5f),
                    ImVec2(wx.x - kWinRound * s.uiScale, wp.y + 0.5f),
                    nyx::colors::SpecularTop, 1.0f);

        // Allow dragging from top strip on ALL screens (Main, Login, Hooked)
        // while keeping Search & Close button clickable (drawn first / non-overlapping).
        const float tbH = kTitleBarH * s.uiScale;
        auto handleDragFrom = [&](ImVec2 dragMin, ImVec2 dragMax) {
            const ImVec2 mp = io.MousePos;
            const bool inside = (mp.x >= dragMin.x && mp.x <= dragMax.x && mp.y >= dragMin.y && mp.y <= dragMax.y);
            if (inside && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered()) {
                anim.dragging = true;
                anim.dragOffset = ImVec2(mp.x - s.windowPos.x, mp.y - s.windowPos.y);
            }
        };
        if (anim.dragging) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                s.windowPos.x = std::max(-winSize.x + 120.0f, std::min(io.DisplaySize.x - 120.0f, io.MousePos.x - anim.dragOffset.x));
                s.windowPos.y = std::max(0.0f, std::min(io.DisplaySize.y - 60.0f, io.MousePos.y - anim.dragOffset.y));
            } else {
                anim.dragging = false;
            }
        }

        if (s.screenMode == NyxScreenMode::Hooked) {
            RenderHookSuccessScreen(s, wp, winSize);
            handleDragFrom(wp, ImVec2(wx.x, wp.y + tbH));
        } else if (s.screenMode == NyxScreenMode::Login) {
            RenderEmbeddedLoginScreen(s, wp, winSize);
            handleDragFrom(wp, ImVec2(wx.x, wp.y + tbH));
        } else {
            // ---------------- Title Bar (non-overlapping Search / Close / Drag) ----------------
            // Inline Search Box with magnifying glass icon, Ctrl K badge, clear button & live results popover
            const float srW = 248.0f * s.uiScale;
            const ImVec2 srMin(wp.x + (winSize.x - srW) * 0.5f + 28.0f * s.uiScale, wp.y + 8.0f * s.uiScale);
            const ImVec2 srMax(srMin.x + srW, srMin.y + 28.0f * s.uiScale);
            dl->AddRectFilled(srMin, srMax, nyx::colors::InputBg, 6.0f * s.uiScale);
            dl->AddRect(srMin, srMax, nyx::colors::CardStroke, 6.0f * s.uiScale);
            // Magnifying glass vector icon
            const ImVec2 sIc(srMin.x + 14.0f * s.uiScale, srMin.y + 13.5f * s.uiScale);
            dl->AddCircle(sIc, 4.5f * s.uiScale, nyx::colors::TextTertiary, 14, 1.4f);
            dl->AddLine(ImVec2(sIc.x + 3.2f * s.uiScale, sIc.y + 3.2f * s.uiScale),
                        ImVec2(sIc.x + 6.4f * s.uiScale, sIc.y + 6.4f * s.uiScale), nyx::colors::TextTertiary, 1.5f);

            ImGui::SetCursorScreenPos(ImVec2(srMin.x + 24.0f * s.uiScale, srMin.y + 4.0f * s.uiScale));
            ImGui::PushItemWidth(srW - 72.0f * s.uiScale);
            ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
            ImGui::InputText("##global_search", s.searchBuf, sizeof(s.searchBuf));
            const bool searchActive = ImGui::IsItemActive();
            const bool searchHovered = ImGui::IsItemHovered();
            ImGui::PopStyleColor();
            ImGui::PopItemWidth();
            ImFont* fBold = s.fontBold ? s.fontBold : ImGui::GetFont();
            ImFont* fSmall = s.fontSmall ? s.fontSmall : ImGui::GetFont();
            ImFont* fDisplay = s.fontDisplay ? s.fontDisplay : fBold;
            if (s.searchBuf[0] == '\0' && !searchActive) {
                dl->AddText(fSmall, 11.8f * s.uiScale, ImVec2(srMin.x + 26.0f * s.uiScale, srMin.y + 6.5f * s.uiScale), nyx::colors::TextTertiary, "Search settings...");
            }
            if (s.searchBuf[0] == '\0') {
                const ImVec2 kMin(srMax.x - 42.0f * s.uiScale, srMin.y + 6.0f * s.uiScale);
                const ImVec2 kMax(srMax.x - 7.0f * s.uiScale, srMax.y - 6.0f * s.uiScale);
                dl->AddRectFilled(kMin, kMax, IM_COL32(255, 255, 255, 16), 3.5f * s.uiScale);
                dl->AddText(fSmall, 9.5f * s.uiScale, ImVec2(kMin.x + 5.0f * s.uiScale, kMin.y + 2.5f * s.uiScale), nyx::colors::TextTertiary, "Ctrl K");
            } else {
                const ImVec2 clMin(srMax.x - 24.0f * s.uiScale, srMin.y + 4.0f * s.uiScale);
                ImGui::SetCursorScreenPos(clMin);
                ImGui::InvisibleButton("##sr_clear", ImVec2(20.0f * s.uiScale, 20.0f * s.uiScale));
                dl->AddText(fBold, 12.0f * s.uiScale, ImVec2(clMin.x + 6.0f * s.uiScale, clMin.y + 3.0f * s.uiScale), nyx::colors::TextSecondary, "x");
                if (ImGui::IsItemClicked()) s.searchBuf[0] = '\0';
            }

            // Live search results dropdown across all 5 tabs
            if (s.searchBuf[0] != '\0') {
                struct SEntry { const char* name; const char* tabLbl; NyxTab tab; };
                static const SEntry kSearchItems[] = {
                    { "Aim Mode", "Aim", NyxTab::Aim }, { "Silent Aim (Safe)", "Aim", NyxTab::Aim },
                    { "Forced Aim Lock", "Aim", NyxTab::Aim }, { "Rapid Fire", "Aim", NyxTab::Aim },
                    { "No Recoil", "Aim", NyxTab::Aim }, { "Field of View", "Aim", NyxTab::Aim },
                    { "Aimbot Smoothness", "Aim", NyxTab::Aim }, { "Spin Bot V2", "Aim", NyxTab::Aim },
                    { "Esp Line", "Esp", NyxTab::Esp }, { "Esp Box", "Esp", NyxTab::Esp },
                    { "Esp Skeleton", "Esp", NyxTab::Esp }, { "Esp Name", "Esp", NyxTab::Esp },
                    { "Esp Health Bar", "Esp", NyxTab::Esp }, { "Esp Distance", "Esp", NyxTab::Esp },
                    { "Esp Weapon", "Esp", NyxTab::Esp }, { "Esp Editor", "Esp", NyxTab::Esp },
                    { "Detect Hacker", "Esp", NyxTab::Esp }, { "Stream Proof", "Esp", NyxTab::Esp },
                    { "Accent Color", "Colors", NyxTab::Colors }, { "RGB Cycle Mode", "Colors", NyxTab::Colors },
                    { "ESP Line Color", "Colors", NyxTab::Colors }, { "ESP Box Color", "Colors", NyxTab::Colors },
                    { "Flight Patch", "Extras", NyxTab::Extras }, { "Fly X80", "Extras", NyxTab::Extras },
                    { "Climb Up V2", "Extras", NyxTab::Extras }, { "Teleport Kill", "Extras", NyxTab::Extras },
                    { "Wallhack", "Extras", NyxTab::Extras }, { "Nyx Mode Ultra", "Extras", NyxTab::Extras },
                    { "Backdrop Material", "Misc", NyxTab::Misc }, { "UI Scale", "Misc", NyxTab::Misc },
                    { "Profiles", "Misc", NyxTab::Misc }, { "Auto Load Config", "Misc", NyxTab::Misc },
                };
                std::vector<const SEntry*> hits;
                for (const auto& e : kSearchItems) {
                    if (ContainsCaseInsensitive(e.name, s.searchBuf) || ContainsCaseInsensitive(e.tabLbl, s.searchBuf)) {
                        hits.push_back(&e);
                        if (hits.size() >= 7) break;
                    }
                }
                if (!hits.empty()) {
                    const float ph = static_cast<float>(hits.size()) * 28.0f * s.uiScale + 10.0f * s.uiScale;
                    ImDrawList* fg = ImGui::GetForegroundDrawList();
                    const ImVec2 pm(srMin.x, srMax.y + 6.0f * s.uiScale);
                    const ImVec2 px(srMax.x, pm.y + ph);
                    fg->AddRectFilled(pm, px, nyx::colors::PopupBg, 8.0f * s.uiScale);
                    fg->AddRect(pm, px, nyx::colors::CardStroke, 8.0f * s.uiScale);
                    for (size_t i = 0; i < hits.size(); ++i) {
                        const float ry = pm.y + 5.0f * s.uiScale + static_cast<float>(i) * 28.0f * s.uiScale;
                        const ImVec2 mp = io.MousePos;
                        const bool rhov = (mp.x >= pm.x + 4 && mp.x <= px.x - 4 && mp.y >= ry && mp.y <= ry + 26.0f * s.uiScale);
                        if (rhov) {
                            fg->AddRectFilled(ImVec2(pm.x + 4.0f * s.uiScale, ry),
                                              ImVec2(px.x - 4.0f * s.uiScale, ry + 26.0f * s.uiScale),
                                              AccentU32(s, 0.22f), 5.0f * s.uiScale);
                            if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                                s.activeTab = hits[i]->tab;
                                if (std::strcmp(hits[i]->name, "Esp Editor") == 0) s.showEspEditor = true;
                                s.searchBuf[0] = '\0';
                            }
                        }
                        fg->AddText(fSmall, 11.8f * s.uiScale, ImVec2(pm.x + 12.0f * s.uiScale, ry + 5.5f * s.uiScale), nyx::colors::TextPrimary, hits[i]->name);
                        const ImVec2 ts = fSmall->CalcTextSizeA(10.0f * s.uiScale, 1000.0f, 0.0f, hits[i]->tabLbl);
                        fg->AddText(fSmall, 10.0f * s.uiScale, ImVec2(px.x - ts.x - 12.0f * s.uiScale, ry + 6.5f * s.uiScale), AccentLightU32(s), hits[i]->tabLbl);
                    }
                }
            }

            // Minimize (-) and Close (x) caption buttons
            const ImVec2 minBtnMin(wx.x - 78.0f * s.uiScale, wp.y + 7.0f * s.uiScale);
            const ImVec2 minBtnMax(wx.x - 44.0f * s.uiScale, wp.y + 37.0f * s.uiScale);
            ImGui::SetCursorScreenPos(minBtnMin);
            ImGui::InvisibleButton("##min_btn", ImVec2(34.0f * s.uiScale, 30.0f * s.uiScale));
            const bool mhov = ImGui::IsItemHovered();
            if (mhov) dl->AddRectFilled(minBtnMin, minBtnMax, IM_COL32(255, 255, 255, 22), 6.0f * s.uiScale);
            dl->AddLine(ImVec2(minBtnMin.x + 12.0f * s.uiScale, wp.y + 22.0f * s.uiScale),
                        ImVec2(minBtnMax.x - 12.0f * s.uiScale, wp.y + 22.0f * s.uiScale),
                        mhov ? IM_COL32(255, 255, 255, 255) : nyx::colors::TextSecondary, 1.4f);
            if (ImGui::IsItemClicked()) { s.open = false; s.requestClose = true; }

            // Close button
            const ImVec2 closeMin(wx.x - 42.0f * s.uiScale, wp.y + 7.0f * s.uiScale);
            const ImVec2 closeMax(wx.x - 8.0f * s.uiScale, wp.y + 37.0f * s.uiScale);
            ImGui::SetCursorScreenPos(closeMin);
            ImGui::InvisibleButton("##close_btn", ImVec2(34.0f * s.uiScale, 30.0f * s.uiScale));
            const bool chov = ImGui::IsItemHovered();
            if (chov) dl->AddRectFilled(closeMin, closeMax, IM_COL32(0xC4, 0x2B, 0x1C, 255), 6.0f * s.uiScale);
            const ImVec2 cc(wx.x - 25.0f * s.uiScale, wp.y + 22.0f * s.uiScale);
            dl->AddLine(ImVec2(cc.x - 4.5f, cc.y - 4.5f), ImVec2(cc.x + 4.5f, cc.y + 4.5f), chov ? IM_COL32(255, 255, 255, 255) : nyx::colors::TextSecondary, 1.4f);
            dl->AddLine(ImVec2(cc.x + 4.5f, cc.y - 4.5f), ImVec2(cc.x - 4.5f, cc.y + 4.5f), chov ? IM_COL32(255, 255, 255, 255) : nyx::colors::TextSecondary, 1.4f);
            if (ImGui::IsItemClicked()) { s.open = false; s.requestClose = true; }

            // Drag the entire titlebar EXCEPT when hovering search, minimize, or close
            if (!searchActive && !searchHovered && !chov && !mhov) {
                handleDragFrom(wp, ImVec2(minBtnMin.x - 2.0f, wp.y + tbH));
            }

            DrawNyxLogoEmblem(dl, ImVec2(wp.x + 27.0f * s.uiScale, wp.y + tbH * 0.5f), 25.0f * s.uiScale, s);
            dl->AddText(fDisplay, 17.5f * s.uiScale, ImVec2(wp.x + 48.0f * s.uiScale, wp.y + 12.0f * s.uiScale), IM_COL32(255, 240, 244, 255), "NYX");
            dl->AddText(fSmall, 13.5f * s.uiScale, ImVec2(wp.x + 92.0f * s.uiScale, wp.y + 14.5f * s.uiScale), nyx::colors::TextSecondary, "Panel");

            const ImVec2 bdMin(wp.x + 136.0f * s.uiScale, wp.y + 13.5f * s.uiScale);
            const ImVec2 bdMax(bdMin.x + 68.0f * s.uiScale, bdMin.y + 18.0f * s.uiScale);
            dl->AddRectFilled(bdMin, bdMax, AccentU32(s, 0.16f), 4.0f * s.uiScale);
            dl->AddRect(bdMin, bdMax, AccentU32(s, 0.30f), 4.0f * s.uiScale);
            dl->AddText(fSmall, 10.8f * s.uiScale, ImVec2(bdMin.x + 8.0f * s.uiScale, bdMin.y + 2.5f * s.uiScale), AccentLightU32(s), "CRIMSON");

            // ---------------- Top Navigation Bar (5 Tabs + Sliding Underline) ----------------
            const float navY = wp.y + tbH;
            const float navH = kTopNavH * s.uiScale;
            dl->AddRectFilled(ImVec2(wp.x, navY), ImVec2(wx.x, navY + navH), nyx::colors::ChromeTint);
            dl->AddLine(ImVec2(wp.x, navY + navH), ImVec2(wx.x, navY + navH), nyx::colors::Divider, 1.0f);

            float tx = wp.x + 14.0f * s.uiScale;
            float targetX = tx, targetW = 68.0f * s.uiScale;
            for (int i = 0; i < 5; ++i) {
                const ImVec2 ts = fBold->CalcTextSizeA(14.0f * s.uiScale, 1000.0f, 0.0f, kTabNames[i]);
                const float tw = ts.x + 46.0f * s.uiScale;
                if (i == static_cast<int>(s.activeTab)) { targetX = tx; targetW = tw; }
                ImGui::SetCursorScreenPos(ImVec2(tx, navY + 6.0f * s.uiScale));
                char tid[24];
                std::snprintf(tid, sizeof(tid), "##tabh_%d", i);
                ImGui::InvisibleButton(tid, ImVec2(tw, 32.0f * s.uiScale));
                if (ImGui::IsItemClicked() && static_cast<int>(s.activeTab) != i) {
                    anim.tabDir = i > static_cast<int>(s.activeTab) ? 1.0f : -1.0f;
                    anim.tabFade = 0.0f;
                    s.activeTab = static_cast<NyxTab>(i);
                }
                const bool active = (i == static_cast<int>(s.activeTab));
                DrawTabIcon(dl, i, ImVec2(tx + 16.0f * s.uiScale, navY + navH * 0.5f), 6.6f * s.uiScale,
                            active ? AccentLightU32(s) : nyx::colors::TextSecondary);
                dl->AddText(fBold, 14.0f * s.uiScale, ImVec2(tx + 30.0f * s.uiScale, navY + (navH - ts.y) * 0.5f),
                            active ? nyx::colors::TextPrimary : nyx::colors::TextSecondary, kTabNames[i]);
                tx += tw + 4.0f * s.uiScale;
            }

            if (!anim.tabInit) { anim.tabPillX = targetX; anim.tabPillW = targetW; anim.tabInit = true; }
            anim.tabPillX = Lerp(anim.tabPillX, targetX, SmoothFactor(14.0f, dt));
            anim.tabPillW = Lerp(anim.tabPillW, targetW, SmoothFactor(14.0f, dt));
            dl->AddRectFilled(ImVec2(anim.tabPillX, navY + 6.0f * s.uiScale),
                              ImVec2(anim.tabPillX + anim.tabPillW, navY + 38.0f * s.uiScale),
                              IM_COL32(255, 255, 255, 17), 6.0f * s.uiScale);
            const float barW = std::max(22.0f * s.uiScale, anim.tabPillW - 22.0f * s.uiScale);
            const float barX = anim.tabPillX + (anim.tabPillW - barW) * 0.5f;
            dl->AddRectFilled(ImVec2(barX, navY + navH - 2.5f * s.uiScale),
                              ImVec2(barX + barW, navY + navH), AccentU32(s), 2.0f * s.uiScale);

            // Active toggle counter chip
            char cntBuf[24];
            std::snprintf(cntBuf, sizeof(cntBuf), "%d active", CountActiveToggles(s));
            const ImVec2 cs = fSmall->CalcTextSizeA(11.0f * s.uiScale, 1000.0f, 0.0f, cntBuf);
            const ImVec2 cmx(wx.x - 14.0f * s.uiScale, navY + 33.0f * s.uiScale);
            const ImVec2 cmn(cmx.x - cs.x - 28.0f * s.uiScale, navY + 11.0f * s.uiScale);
            dl->AddRectFilled(cmn, cmx, IM_COL32(255, 255, 255, 11), 11.0f * s.uiScale);
            dl->AddCircleFilled(ImVec2(cmn.x + 10.0f * s.uiScale, (cmn.y + cmx.y) * 0.5f), 3.0f * s.uiScale, AccentU32(s));
            dl->AddText(fSmall, 11.0f * s.uiScale, ImVec2(cmn.x + 18.0f * s.uiScale, cmn.y + 4.0f * s.uiScale), nyx::colors::TextSecondary, cntBuf);

            // Scroll progress hairline
            dl->AddRectFilled(ImVec2(wp.x, navY + navH - 1.5f * s.uiScale),
                              ImVec2(wp.x + winSize.x * anim.scrollFrac, navY + navH), AccentLightU32(s, 0.85f));

            // ---------------- Scrollable Content Area ----------------
            anim.tabFade = std::min(1.0f, anim.tabFade + dt * 4.5f);
            const float bodyY = navY + navH;
            const float bodyH = winSize.y - tbH - navH - kFooterH * s.uiScale;
            ImGui::SetCursorScreenPos(ImVec2(wp.x, bodyY));
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f * s.uiScale, 16.0f * s.uiScale));
            ImGui::PushStyleVar(ImGuiStyleVar_Alpha, std::max(0.01f, EaseOutExpo(anim.tabFade)));
            ImGui::BeginChild("##content_cs", ImVec2(winSize.x, bodyH), false, ImGuiWindowFlags_AlwaysUseWindowPadding);
            const float maxScr = ImGui::GetScrollMaxY();
            anim.scrollFrac = (maxScr > 4.0f) ? Clamp01(ImGui::GetScrollY() / maxScr) : 0.0f;

            switch (s.activeTab) {
                case NyxTab::Aim:    RenderAimTab(s);    break;
                case NyxTab::Esp:    RenderEspTab(s);    break;
                case NyxTab::Colors: RenderColorsTab(s); break;
                case NyxTab::Extras: RenderExtrasTab(s); break;
                case NyxTab::Misc:   RenderMiscTab(s);   break;
            }
            ImGui::EndChild();
            ImGui::PopStyleVar(2);

            // ---------------- Status Footer ----------------
            const float ftY = wx.y - kFooterH * s.uiScale;
            dl->AddRectFilled(ImVec2(wp.x, ftY), wx, IM_COL32(0, 0, 0, 42));
            dl->AddLine(ImVec2(wp.x, ftY), ImVec2(wx.x, ftY), nyx::colors::Divider, 1.0f);
            dl->AddCircleFilled(ImVec2(wp.x + 18.0f * s.uiScale, ftY + kFooterH * 0.5f * s.uiScale), 3.0f * s.uiScale, nyx::colors::Success);
            char leftFt[96];
            std::snprintf(leftFt, sizeof(leftFt), "Ready  |  %s%s", s.profileName, s.ProfileFileExt);
            dl->AddText(fSmall, 12.2f * s.uiScale, ImVec2(wp.x + 28.0f * s.uiScale, ftY + 8.5f * s.uiScale), nyx::colors::TextTertiary, leftFt);
            const char* rightFt = "Press INSERT to toggle UI visibility";
            const ImVec2 rs = fSmall->CalcTextSizeA(12.2f * s.uiScale, 1000.0f, 0.0f, rightFt);
            dl->AddText(fSmall, 12.2f * s.uiScale, ImVec2(wx.x - rs.x - 16.0f * s.uiScale, ftY + 8.5f * s.uiScale), nyx::colors::TextTertiary, rightFt);

            if (s.showEspEditor) {
                RenderEspEditorSheet(s, wp, winSize);
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
}


