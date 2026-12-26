#include "config.h"
#include <windows.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>

double g_fpsLimitSeen;

static std::string Trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

bool IEquals(const std::string& a, const std::string& b) {
    return a.size() == b.size() && _stricmp(a.c_str(), b.c_str()) == 0;
}

static std::vector<std::string> SplitLines(const std::string& text) {
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos < text.size()) {
        size_t e = text.find('\n', pos);
        if (e == std::string::npos) e = text.size();
        std::string l = text.substr(pos, e - pos);
        if (!l.empty() && l.back() == '\r') l.pop_back();
        lines.push_back(l);
        pos = e + 1;
    }
    return lines;
}

static bool ParseSection(const std::string& line, std::string& name) {
    std::string t = Trim(line);
    if (t.size() < 2 || t.front() != '[' || t.back() != ']') return false;
    name = t.substr(1, t.size() - 2);
    return true;
}

static bool ParseKey(const std::string& line, std::string& key, std::string& value) {
    size_t eq = line.find('=');
    std::string t = Trim(line);
    if (eq == std::string::npos || t.empty() || t[0] == ';') return false;
    key = Trim(line.substr(0, eq));
    value = Trim(line.substr(eq + 1));
    return !key.empty();
}

bool DecodeText(std::string& s, TextForm& form) {
    form = TEXT_PLAIN;
    if (s.size() >= 3 && !memcmp(s.data(), "\xEF\xBB\xBF", 3)) { form = TEXT_UTF8; s.erase(0, 3); return true; }
    if (s.size() >= 2 && !memcmp(s.data(), "\xFE\xFF", 2)) return false;      // big endian: nothing on Windows writes it
    if (s.size() < 2 || memcmp(s.data(), "\xFF\xFE", 2)) return true;
    form = TEXT_UTF16;
    std::wstring w((s.size() - 2) / 2, 0);
    memcpy(&w[0], s.data() + 2, w.size() * 2);
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    if (n <= 0 && !w.empty()) return false;
    s.assign(n, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), &s[0], n, nullptr, nullptr);
    return true;
}

void EncodeText(std::string& s, TextForm form) {
    if (form == TEXT_UTF8) s.insert(0, "\xEF\xBB\xBF");
    if (form != TEXT_UTF16) return;
    std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0), 0);
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], (int)w.size());
    s.assign("\xFF\xFE");
    s.append((const char*)w.data(), w.size() * 2);
}

void SetOverride(std::vector<Override>& ov, const char* section, const char* key, const char* value) {
    bool found = false;
    for (Override& o : ov) if (IEquals(o.section, section) && IEquals(o.key, key)) { o.value = value; found = true; }
    if (!found) ov.push_back({section, key, value});
}

unsigned FitTexturePool(std::vector<Override>& ov, unsigned videoMB, unsigned ramMB) {
    unsigned most = 2047;
    if (videoMB) most = std::min(most, videoMB / 2);
    if (ramMB) most = std::min(most, ramMB / 4);
    most = std::max(most, 256u);
    unsigned used = 0;
    for (Override& o : ov) {
        if (!IEquals(o.section, "TextureStreaming") || !IEquals(o.key, "PoolSize")) continue;
        unsigned v = (unsigned)strtoul(o.value.c_str(), nullptr, 10);
        if (v > most) o.value = std::to_string(v = most);
        used = v;
    }
    return used;
}

Config ParseConfig(const std::string& text) {
    Config c;
    std::string section, k, v;
    const char prefix[] = "Override:";
    for (auto& line : SplitLines(text)) {
        if (ParseSection(line, section)) continue;
        if (!ParseKey(line, k, v)) continue;
        if (_strnicmp(section.c_str(), prefix, sizeof(prefix) - 1) == 0) {
            c.overrides.push_back({section.substr(sizeof(prefix) - 1), k, v});
            continue;
        }
        if (!IEquals(section, "Main")) continue;
        unsigned n = (unsigned)strtoul(v.c_str(), nullptr, 10);
        if (IEquals(k, "DX11")) c.dx11 = n != 0;
        else if (IEquals(k, "Renderer")) c.renderer = IEquals(v, "dxvk") ? Config::DXVK : IEquals(v, "windows") ? Config::WINDOWS : Config::AUTO;
        else if (IEquals(k, "Prefetch")) c.prefetch = n != 0;
        else if (IEquals(k, "PrefetchMaxMB")) c.prefetchMaxMB = n;
        else if (IEquals(k, "MemoryCache")) c.memoryCache = n != 0;
        else if (IEquals(k, "MemoryCacheMB")) c.memoryCacheMB = n > 512 ? 512 : n;
        else if (IEquals(k, "GamepadFix")) c.gamepadFix = n != 0;
        else if (IEquals(k, "AffinityFix")) c.affinityFix = n != 0;
        else if (IEquals(k, "Precompile")) c.precompile = n != 0;
        else if (IEquals(k, "AsyncPipelines")) c.asyncPipelines = n != 0;
        else if (IEquals(k, "FpsCap")) c.fpsCap = n;
        else if (IEquals(k, "VrrMargin")) c.vrrMargin = n;
        else if (IEquals(k, "EvenFrames")) c.evenFrames = n != 0;
        else if (IEquals(k, "DirectMouse")) c.directMouse = n != 0;
        else if (IEquals(k, "OwnCores")) c.ownCores = n != 0;
        else if (IEquals(k, "GcThreads")) c.gcThreads = n > 0 ? n : 0;
        else if (IEquals(k, "LoadSliceUs")) c.loadSliceUs = n ? (n < 500 ? 500 : n) : 0;
        else if (IEquals(k, "ObjectDistance")) c.objectDistance = n > 400 ? 400 : n;
        else if (IEquals(k, "PhysXFix")) c.physxFix = n != 0;
        else if (IEquals(k, "CodeStudy")) c.codeStudy = n != 0;
        else if (IEquals(k, "VSync")) c.vsync = n != 0;
        else if (IEquals(k, "FastEvents")) c.fastEvents = n != 0;
        else if (IEquals(k, "Log")) c.log = n != 0;
    }
    c.overrides.push_back({"SystemSettings", "AllowD3D11", c.dx11 ? "True" : "False"});
    if (c.directMouse) c.inputOverrides.push_back({"Engine.PlayerInput", "bEnableMouseSmoothing", "False"});
    if (!c.vsync) c.overrides.push_back({"SystemSettings", "UseVsync", "False"});
    return c;
}

std::string PatchIni(const std::string& text, const std::vector<Override>& ov, bool insertMissing, bool ownLimiter) {
    std::vector<std::string> out;
    std::vector<bool> done(ov.size(), false);
    std::string section, name, k, v;
    for (auto& line : SplitLines(text)) {
        if (ParseSection(line, name)) section = name;
        else if (ParseKey(line, k, v)) {
            bool replaced = false;
            for (size_t i = 0; i < ov.size() && !replaced; i++) {
                if (IEquals(ov[i].section, section) && IEquals(ov[i].key, k)) {
                    out.push_back(ov[i].key + "=" + ov[i].value);
                    done[i] = replaced = true;
                }
            }
            if (replaced) continue;
            if (insertMissing && IEquals(k, "MaxSmoothedFrameRate") && IEquals(section, "Engine.GameEngine"))
                g_fpsLimitSeen = atof(v.c_str());
            if (ownLimiter && IEquals(k, "bSmoothFrameRate")) {
                out.push_back(k + "=FALSE");
                continue;
            }
        }
        out.push_back(line);
    }
    if (insertMissing) {
        for (size_t i = 0; i < ov.size(); i++) {
            if (done[i]) continue;
            std::string entry = ov[i].key + "=" + ov[i].value;
            size_t at = 0;
            for (; at < out.size(); at++)
                if (ParseSection(out[at], name) && IEquals(name, ov[i].section)) break;
            if (at < out.size()) out.insert(out.begin() + at + 1, entry);
            else {
                out.push_back("");
                out.push_back("[" + ov[i].section + "]");
                out.push_back(entry);
            }
        }
    }
    std::string r;
    for (auto& l : out) { r += l; r += "\r\n"; }
    return r;
}
