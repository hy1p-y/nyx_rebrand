#pragma once
// aim/bs_parse.h - BlueStacks keymap + instance settings reader (pure, no Windows.h).
// Keymap: <ProgramData>/BlueStacks_msi5/Engine/UserData/InputMapper/UserFiles/<pkg>.cfg (JSON)
// Conf  : <ProgramData>/BlueStacks_msi5/bluestacks.conf (key="value" lines)
#include <string>
#include <cstdio>
#include <cstdlib>

namespace bsx {

struct Pan {
    bool found = false;
    float sens = 0.0f, ratioY = 0.0f;
    bool mouseAccel = false;
    std::string keyStop, schemeName;
};

struct Instance { int fbW = 3440, fbH = 1440, dpi = 240, maxFps = 60; };

inline bool ReadAll(const char* path, std::string& out) {
    FILE* f = fopen(path, "rb");
    if (!f) return false;
    char buf[8192]; size_t n;
    out.clear();
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) out.append(buf, n);
    fclose(f);
    return !out.empty();
}

// Closing brace index of the JSON object opened at s[open] == '{'. -1 on error.
inline int MatchBrace(const std::string& s, int open) {
    int depth = 0; bool inStr = false;
    for (int i = open; i < (int)s.size(); ++i) {
        char ch = s[i];
        if (inStr) { if (ch == '\\') { ++i; continue; } if (ch == '"') inStr = false; continue; }
        if (ch == '"') { inStr = true; continue; }
        if (ch == '{') ++depth;
        else if (ch == '}') { if (--depth == 0) return i; }
    }
    return -1;
}

// Index just past the ':' that follows "key" (whitespace skipped), or -1.
inline int FindKey(const std::string& s, const char* key) {
    std::string pat = "\""; pat += key; pat += "\"";
    size_t pos = 0;
    while ((pos = s.find(pat, pos)) != std::string::npos) {
        size_t i = pos + pat.size();
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
        if (i < s.size() && s[i] == ':') {
            ++i;
            while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
            return (int)i;
        }
        pos += pat.size();
    }
    return -1;
}

// Scalar value at v: quoted string (unescaped) or bare token up to , } ] or newline.
inline std::string ReadValue(const std::string& s, int v) {
    if (v < 0 || v >= (int)s.size()) return std::string();
    if (s[v] == '"') {
        std::string r;
        for (int i = v + 1; i < (int)s.size(); ++i) {
            if (s[i] == '\\' && i + 1 < (int)s.size()) { r += s[++i]; continue; }
            if (s[i] == '"') break;
            r += s[i];
        }
        return r;
    }
    int i = v;
    while (i < (int)s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' && s[i] != '\r' && s[i] != '\n') ++i;
    std::string r = s.substr(v, i - v);
    while (!r.empty() && (r.back() == ' ' || r.back() == '\t')) r.pop_back();
    return r;
}

inline Pan ParseKeymapJson(const std::string& s) {
    Pan p;
    int k = FindKey(s, "ControlSchemes");
    int arr = (k >= 0) ? (int)s.find('[', k) : -1;
    if (arr < 0) arr = (int)s.find('[');
    if (arr < 0) return p;
    int i = arr + 1;
    while (i < (int)s.size()) {
        char ch = s[i];
        if (ch == ']') break;
        if (ch == '{') {
            int end = MatchBrace(s, i);
            if (end < 0) break;
            std::string scheme = s.substr(i, end - i + 1);
            int selV = FindKey(scheme, "Selected");
            bool selected = (selV >= 0) && (ReadValue(scheme, selV) == "true");
            if (selected) {
                int nv = FindKey(scheme, "Name");
                if (nv >= 0) p.schemeName = ReadValue(scheme, nv);
                size_t pos = 0;
                while ((pos = scheme.find("\"Type\"", pos)) != std::string::npos) {
                    size_t c = pos + 6;
                    while (c < scheme.size() && (scheme[c] == ' ' || scheme[c] == ':' || scheme[c] == '\t')) ++c;
                    std::string type = ReadValue(scheme, (int)c);
                    if (type == "Pan") {
                        int ob = (int)pos;
                        while (ob > 0 && scheme[ob] != '{') --ob;
                        int oe = MatchBrace(scheme, ob);
                        if (oe < 0) { pos += 6; continue; }
                        std::string ctrl = scheme.substr(ob, oe - ob + 1);
                        p.found = true;
                        int v;
                        if ((v = FindKey(ctrl, "Sensitivity")) >= 0)        p.sens = (float)atof(ReadValue(ctrl, v).c_str());
                        if ((v = FindKey(ctrl, "SensitivityRatioY")) >= 0) p.ratioY = (float)atof(ReadValue(ctrl, v).c_str());
                        if ((v = FindKey(ctrl, "MouseAcceleration")) >= 0) p.mouseAccel = (ReadValue(ctrl, v) == "true");
                        if ((v = FindKey(ctrl, "KeyStartStop")) >= 0)      p.keyStop = ReadValue(ctrl, v);
                        return p;
                    }
                    pos += 6;
                }
            }
            i = end + 1;
            continue;
        }
        ++i;
    }
    return p;
}

inline Instance ParseInstance(const std::string& conf, const std::string& name) {
    Instance inst;
    std::string prefix = "bst.instance." + name + ".";
    auto getInt = [&](const char* key, int& dst) {
        std::string pat = prefix + key;
        size_t pos = 0;
        while ((pos = conf.find(pat, pos)) != std::string::npos) {
            size_t i = pos + pat.size();
            while (i < conf.size() && (conf[i] == ' ' || conf[i] == '\t')) ++i;
            if (i >= conf.size() || conf[i] != '=') { pos += pat.size(); continue; }
            size_t q1 = conf.find('"', i);
            if (q1 == std::string::npos) return;
            size_t q2 = conf.find('"', q1 + 1);
            if (q2 == std::string::npos) return;
            dst = atoi(conf.substr(q1 + 1, q2 - q1 - 1).c_str());
            return;
        }
    };
    getInt("fb_width", inst.fbW);
    getInt("fb_height", inst.fbH);
    getInt("dpi", inst.dpi);
    getInt("max_fps", inst.maxFps);
    return inst;
}

} // namespace bsx
