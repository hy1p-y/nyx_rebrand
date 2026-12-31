#pragma once
// Central accounting for guest-memory writes.
//
// Every WriteZ call in this module is tagged and counted, so "input mode performs zero
// guest writes" becomes a measured number in the log instead of a grep of the source.
// Classification comes from AC-EVASION/EVASION-PLAN.md section 4 (canonical allowlist):
//
//   Allow  - the one field that turns the view, written at a human rate. Permitted.
//   Off    - permitted only behind an explicit power-mode switch (second written field).
//   BAN    - collider refs. ACE has named kick reasons for these (Cheating_AimAssist class).
//   SILENT - weapon-space aim vector. Leaves input and camera inconsistent by construction,
//            which is the first anomaly class a behavioural check looks for.
//
// Header-only and dependency-free on purpose: it is compiled into main.cpp's single TU and
// can also be linked into a host-side test without any Windows or engine symbols.
//
// All state is `static` rather than `inline` because this project targets C++14 by default,
// where inline variables are not available. That is safe here: main.cpp is the only TU that
// includes this header, so there is exactly one instance of every counter.

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace waudit {

enum Cls { Cls_Allow = 0, Cls_Off, Cls_Ban, Cls_Silent };

struct Entry {
    const char* tag;
    Cls         cls;
    std::atomic<uint64_t> n;
};

// The complete write surface of the module. Any new WriteZ call site must be added here
// BEFORE it ships - the periodic report prints an UNTAGGED counter otherwise.
static Entry g_entries[] = {
    { "aim.0x440",       Cls_Allow  },   // main.cpp     legacy memory vector (blocked in this build)
    { "aimlock.0x440",   Cls_Allow  },   // spatial_port Aimlock.cs - player rotation
    { "aim.0x12C4",      Cls_Off    },   // main.cpp     weapon copy, DerivedCopy only
    { "aimlock.0x12C4",  Cls_Off    },   // spatial_port DerivedCopy only
    { "aim.0x54",        Cls_Ban    },   // main.cpp     ColliderLock, must stay 0
    { "legit.0x4A8",     Cls_Ban    },   // spatial_port Aimbot.cs collider ref swap
    { "silent.wpn+0x2C", Cls_Silent },   // spatial_port Slient.cs / Silent360.cs
    { "silent.px",       Cls_Silent },   // v160a mode 7: Paraxit Silent Aim (Safe) slot A/B write
};
static const size_t g_count = sizeof(g_entries) / sizeof(g_entries[0]);

static std::atomic<uint64_t> g_total{ 0 };     // every WriteZ that reached the hook
static std::atomic<uint64_t> g_untagged{ 0 };  // writes whose call site was never tagged

inline void BumpTotal() { g_total.fetch_add(1, std::memory_order_relaxed); }
inline uint64_t Total() { return g_total.load(std::memory_order_relaxed); }
inline uint64_t Untagged() { return g_untagged.load(std::memory_order_relaxed); }

inline void Note(const char* tag) {
    for (size_t i = 0; i < g_count; ++i) {
        if (std::strcmp(g_entries[i].tag, tag) == 0) {
            g_entries[i].n.fetch_add(1, std::memory_order_relaxed);
            return;
        }
    }
    g_untagged.fetch_add(1, std::memory_order_relaxed);
}

inline uint64_t CountOf(const char* tag) {
    for (size_t i = 0; i < g_count; ++i)
        if (std::strcmp(g_entries[i].tag, tag) == 0)
            return g_entries[i].n.load(std::memory_order_relaxed);
    return 0;
}

inline const char* ClsName(Cls c) {
    switch (c) {
        case Cls_Allow:  return "allow";
        case Cls_Off:    return "off";
        case Cls_Ban:    return "BAN";
        default:         return "SILENT";
    }
}

// Sum of every write whose class is not Allow - the number the shipping policy wants at 0.
inline uint64_t NonAllowedWrites() {
    uint64_t s = 0;
    for (size_t i = 0; i < g_count; ++i)
        if (g_entries[i].cls != Cls_Allow)
            s += g_entries[i].n.load(std::memory_order_relaxed);
    return s;
}

// One-shot startup line: the entire write surface, classified, before a single write happens.
inline std::string StartupLine() {
    char buf[128];
    std::snprintf(buf, sizeof buf, "write audit: sites=%u total=%llu",
                  (unsigned)g_count, (unsigned long long)Total());
    std::string s = buf;
    for (size_t i = 0; i < g_count; ++i) {
        std::snprintf(buf, sizeof buf, " %s[%s]", g_entries[i].tag, ClsName(g_entries[i].cls));
        s += buf;
    }
    return s;
}

// Periodic line. Returns "" when nothing has moved since the previous call, so the caller
// can log it unconditionally on a timer without spamming an idle match.
inline std::string TickLine(bool force = false) {
    static uint64_t seen = 0;
    const uint64_t t = Total();
    if (!force && t == seen) return std::string();
    seen = t;

    char buf[128];
    std::string s;
    for (size_t i = 0; i < g_count; ++i) {
        const uint64_t n = g_entries[i].n.load(std::memory_order_relaxed);
        if (!n) continue;
        std::snprintf(buf, sizeof buf, "%s=%llu ", g_entries[i].tag, (unsigned long long)n);
        s += buf;
    }
    if (g_untagged.load()) {
        std::snprintf(buf, sizeof buf, "UNTAGGED=%llu ", (unsigned long long)g_untagged.load());
        s += buf;
    }
    std::snprintf(buf, sizeof buf, "total=%llu nonallow=%llu",
                  (unsigned long long)t, (unsigned long long)NonAllowedWrites());
    s += buf;
    return "write audit: " + s;
}

} // namespace waudit
