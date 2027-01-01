#define IMGUI_DEFINE_MATH_OPERATORS
#pragma once
#include <windows.h>
#include "imgui_internal.h"
#include "imgui.h"
#include <string>
#include <vector>
#include <cmath>

namespace font
{
	inline ImFont* icomoon = nullptr;
	inline ImFont* picomoon = nullptr;

	inline ImFont* primary_font = nullptr;
	inline ImFont* second_font = nullptr;
	inline ImFont* icon_font = nullptr;
	inline ImFont* tab_font = nullptr;

	inline ImFont* lexend_bold = nullptr;
	inline ImFont* lexend_regular = nullptr;
	inline ImFont* lexend_general_bold = nullptr;
	inline ImFont* lexend_general_bold2 = nullptr;

	inline ImFont* icomoon_widget = nullptr;
	inline ImFont* icomoon_widget2 = nullptr;
	inline ImFont* icon_font2 = nullptr;
	inline ImFont* Nevan = nullptr;
	inline ImFont* ContiB = nullptr;
	inline ImFont* ContiM = nullptr;
	inline ImColor main_color(168, 35, 155);

    inline ImFont* gff = nullptr;

    inline ImFont* noto_reg = nullptr;
    inline ImFont* noto_symbols2 = nullptr;
    inline ImFont* noto_arabic = nullptr;
    inline ImFont* noto_devanagari = nullptr;
    inline ImFont* noto_japanese = nullptr;
    inline ImFont* noto_khmer = nullptr;
    inline ImFont* noto_korean = nullptr;
    inline ImFont* noto_sc = nullptr;
    inline ImFont* noto_sinhala = nullptr;
    inline ImFont* noto_tamil = nullptr;
    inline ImFont* noto_tc = nullptr;
    inline ImFont* noto_thai = nullptr;
    inline ImFont* unifont = nullptr;


}

inline ImGuiWindow* main_window;
inline char search[64];
inline float anim_speed = 18.f;

inline float SmoothFactor(float speed)
{
    float dt = ImClamp(ImGui::GetIO().DeltaTime, 0.0f, 0.05f);
    return 1.0f - expf(-speed * dt);
}

inline float SmoothDamp(float current, float target, float speed)
{
    return ImLerp(current, target, SmoothFactor(speed));
}

inline ImVec2 SmoothDamp(const ImVec2& current, const ImVec2& target, float speed)
{
    float t = SmoothFactor(speed);
    return ImVec2(ImLerp(current.x, target.x, t), ImLerp(current.y, target.y, t));
}

inline ImVec4 SmoothDamp(const ImVec4& current, const ImVec4& target, float speed)
{
    float t = SmoothFactor(speed);
    return ImVec4(
        ImLerp(current.x, target.x, t),
        ImLerp(current.y, target.y, t),
        ImLerp(current.z, target.z, t),
        ImLerp(current.w, target.w, t)
    );
}

inline ImVec4 MixColor(const ImVec4& a, const ImVec4& b, float t)
{
    t = ImClamp(t, 0.0f, 1.0f);
    return ImVec4(
        a.x + (b.x - a.x) * t,
        a.y + (b.y - a.y) * t,
        a.z + (b.z - a.z) * t,
        a.w + (b.w - a.w) * t
    );
}


namespace c
{

	// Modern red accent (live-mutable via Settings -> Design -> Main Color)
	inline ImVec4 accent = ImColor(239, 68, 68);

	inline ImVec4 white = ImColor(244, 244, 245); // Zinc 100

	namespace background
	{

		inline ImVec4 filling = ImColor(11, 11, 14);   // #0B0B0E deep matte canvas
		inline ImVec4 stroke  = ImColor(38, 38, 46);   // #26262E crisp hairline border
		inline ImVec2 size    = ImVec2(860, 500);
		inline ImVec2 size2   = ImVec2(335, 425);

		inline float rounding = 10.f;

	}

	// Solid matte tonal surface hierarchy (Zinc palette — Antigravity / Linear / Fluent 2 inspired)
	namespace ui
	{
		inline ImVec4 canvas       = ImColor(11, 11, 14);    // #0B0B0E outer window
		inline ImVec4 sidebar      = ImColor(17, 17, 21);    // #111115 left nav rail
		inline ImVec4 header       = ImColor(17, 17, 21);    // #111115 top bar
		inline ImVec4 card         = ImColor(20, 20, 25);    // #141419 section cards
		inline ImVec4 row          = ImColor(25, 25, 31);    // #19191F flat control row
		inline ImVec4 row_hover    = ImColor(32, 32, 39);    // #202027 row hover
		inline ImVec4 row_active   = ImColor(38, 38, 47);    // #26262F pressed/active
		inline ImVec4 control      = ImColor(31, 31, 38);    // #1F1F26 inputs/keycaps/tracks
		inline ImVec4 control_hov  = ImColor(41, 41, 50);    // #292932 control hover
		inline ImVec4 popup        = ImColor(22, 22, 27);    // #16161B dropdowns/pickers
		inline ImVec4 divider      = ImColor(33, 33, 40);    // #212128 hairline inner divider
		inline ImVec4 border       = ImColor(39, 39, 48);    // #272730 default 1px border
		inline ImVec4 border_hi    = ImColor(56, 56, 68);    // #383844 hover/focus border
		inline ImVec4 text_primary = ImColor(244, 244, 245); // #F4F4F5 Zinc 100
		inline ImVec4 text_body    = ImColor(212, 212, 216); // #D4D4D8 Zinc 300
		inline ImVec4 text_muted   = ImColor(161, 161, 170); // #A1A1AA Zinc 400
		inline ImVec4 text_dim     = ImColor(113, 113, 122); // #71717A Zinc 500
		inline ImVec4 success      = ImColor(34, 197, 94);   // #22C55E status green

		inline float card_rounding = 8.f;
		inline float ctrl_rounding = 6.f;
		inline float tag_rounding  = 5.f;
	}

	namespace elements
	{
		inline ImVec4 mark              = ImColor(244, 244, 245);

		inline ImVec4 stroke            = ImColor(39, 39, 48);
		inline ImVec4 background        = ImColor(25, 25, 31);
		inline ImVec4 filled_circle     = ImColor(26, 26, 33);
		inline ImVec4 circle            = ImColor(46, 46, 56);
		inline ImVec4 background_widget = ImColor(36, 36, 44);

		inline ImVec4 text_active       = ImColor(244, 244, 245);
		inline ImVec4 text_hov          = ImColor(228, 228, 231);
		inline ImVec4 text              = ImColor(161, 161, 170);
		inline ImVec4 text1             = ImColor(212, 212, 216);

		inline float rounding           = 6.f;
	}

	namespace child
	{

	}

	namespace tab
	{
		inline ImVec4 tab_active = ImColor(32, 32, 39);
		inline ImVec4 border     = ImColor(17, 17, 21);
	}

}

inline ImColor text_color[2] = { ImColor(244, 244, 245, 255), ImColor(161, 161, 170, 255) };

inline ImColor GetColorWithAlpha(ImColor color, float alpha)
{
	return ImColor(color.Value.x, color.Value.y, color.Value.z, alpha);
}

inline ImVec2 center_text(ImVec2 min, ImVec2 max, const char* text)
{
	return min + (max - min) / 2 - ImGui::CalcTextSize(text) / 2;
}

struct Notification
{
    std::string message, information;
    ImColor color;
    ImRect bb;
    ImVec2 offset = ImVec2(400, 0);
    ImVec2 target_offset = ImVec2(400, 0);
    float timer = 0;
    float shrink_progress = 1.0f;
    float alpha = 0.0f;

    float y_position = 0;
    float target_y_position = 0;
};


class NotificationSystem
{
private:
    std::vector<Notification> notifications;

public:
    void AddNotification(std::string message, std::string information, ImColor color)
    {
        Notification notif;
        notif.message = message;
        notif.information = information;
        notif.color = color;
        notif.timer = 0;

        notif.offset = ImVec2(360.0f, 0);
        notif.target_offset = ImVec2(0.0f, 0);
        notif.shrink_progress = 1.0f;
        notif.alpha = 0.0f;
        notif.y_position = static_cast<float>(GetSystemMetrics(SM_CYSCREEN)) - 20.0f;
        notif.target_y_position = 0.0f;

        notifications.push_back(notif);
    }

    void DrawNotifications()
    {
        float spacing = 66.0f;
        int screenWidth = GetSystemMetrics(SM_CXSCREEN);
        int screenHeight = GetSystemMetrics(SM_CYSCREEN);
        const float card_w = 328.0f;
        const float card_h = 56.0f;
        float startX = static_cast<float>(screenWidth) - card_w - 20.0f;
        float baseY = static_cast<float>(screenHeight) - card_h - 20.0f;

        for (int i = (int)notifications.size() - 1; i >= 0; --i)
        {
            Notification& notif = notifications[i];
            notif.target_y_position = baseY;
            baseY -= spacing;
        }

        ImDrawList* fg = ImGui::GetForegroundDrawList();
        const float dt = ImClamp(ImGui::GetIO().DeltaTime, 0.0f, 0.05f);

        for (int i = 0; i < (int)notifications.size(); )
        {
            Notification& notif = notifications[i];
            notif.timer += dt * 10.0f;

            bool leaving = notif.timer > 30.0f;
            notif.target_offset = leaving ? ImVec2(360.0f, 0.0f) : ImVec2(0.0f, 0.0f);
            notif.offset = SmoothDamp(notif.offset, notif.target_offset, leaving ? 12.0f : 16.0f);
            notif.y_position = SmoothDamp(notif.y_position, notif.target_y_position, 15.0f);
            notif.alpha = SmoothDamp(notif.alpha, leaving ? 0.0f : 1.0f, leaving ? 11.0f : 16.0f);

            notif.bb = ImRect(
                ImVec2(startX + notif.offset.x, notif.y_position),
                ImVec2(startX + card_w + notif.offset.x, notif.y_position + card_h)
            );

            ImVec4 tone = (notif.color.Value.w > 0.05f) ? notif.color.Value : c::accent;
            float a = notif.alpha;

            // Flat matte solid toast card with crisp 1px border
            fg->AddRectFilled(notif.bb.Min, notif.bb.Max, ImGui::GetColorU32(ImVec4(c::ui::popup.x, c::ui::popup.y, c::ui::popup.z, a)), 8.0f);
            fg->AddRect(notif.bb.Min, notif.bb.Max, ImGui::GetColorU32(ImVec4(c::ui::border_hi.x, c::ui::border_hi.y, c::ui::border_hi.z, a)), 8.0f, 0, 1.0f);

            // Clean solid left accent stripe
            fg->AddRectFilled(
                ImVec2(notif.bb.Min.x + 1.0f, notif.bb.Min.y + 10.0f),
                ImVec2(notif.bb.Min.x + 4.0f, notif.bb.Max.y - 10.0f),
                ImGui::GetColorU32(ImVec4(tone.x, tone.y, tone.z, a)),
                2.0f
            );

            // Text hierarchy
            ImGui::PushFont(font::lexend_bold);
            fg->AddText(notif.bb.Min + ImVec2(16.0f, 9.0f), ImGui::GetColorU32(ImVec4(c::ui::text_primary.x, c::ui::text_primary.y, c::ui::text_primary.z, a)), notif.message.c_str());
            ImGui::PopFont();

            ImGui::PushFont(font::lexend_regular);
            fg->AddText(notif.bb.Min + ImVec2(16.0f, 28.0f), ImGui::GetColorU32(ImVec4(c::ui::text_muted.x, c::ui::text_muted.y, c::ui::text_muted.z, a)), notif.information.c_str());
            ImGui::PopFont();

            // Thin flat bottom progress line
            notif.shrink_progress = fmaxf(notif.shrink_progress - dt * 0.35f, 0.0f);
            float track_l = notif.bb.Min.x + 16.0f;
            float track_r = notif.bb.Max.x - 16.0f;
            float track_y = notif.bb.Max.y - 6.0f;
            fg->AddRectFilled(ImVec2(track_l, track_y), ImVec2(track_r, track_y + 2.0f), ImGui::GetColorU32(ImVec4(c::ui::control_hov.x, c::ui::control_hov.y, c::ui::control_hov.z, a)), 1.0f);
            float fill_r = track_l + (track_r - track_l) * notif.shrink_progress;
            if (fill_r > track_l + 1.0f)
                fg->AddRectFilled(ImVec2(track_l, track_y), ImVec2(fill_r, track_y + 2.0f), ImGui::GetColorU32(ImVec4(tone.x, tone.y, tone.z, a)), 1.0f);

            if (notif.timer > 35.0f && notif.offset.x >= 340.0f)
            {
                notifications.erase(notifications.begin() + i);
                continue;
            }

            ++i;
        }
    }
};


inline NotificationSystem notificationSystem;

