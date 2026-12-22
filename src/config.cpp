#include "config.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

Config cfg;
Toggle toggles[T_COUNT] = {
    {"GodMode", "God Mode / infinite HP", "Your character takes no damage and HP stays full.", false, 0},
    {"InfiniteAmmo", "Infinite ammo, no reload", "Firing never uses a round.", false, 0},
    {"InfiniteGrenades", "Infinite grenades", "Sub-weapons are not used up.", false, 0},
    {"InfiniteHerbs", "Infinite herbs", "Healing does not use a herb.", false, 0},
    {"OneHitKill", "One-hit kill", "Any damage to an enemy is lethal. Scripted bosses may misbehave.", false, 0},
    {"RunSpeed", "Movement speed", "Multiplies running speed.", false, 0},
    {"AimSpeed", "Aim movement speed", "Multiplies movement while aiming.", false, 0},
    {"InstantScan", "Instant 100% Genesis scan", "A scan finishes at once and fills the gauge.", false, 0},
    {"FreezeTimer", "Freeze stage timer", "Stops the on-screen countdown.", false, 0},
    {"FreezeEnemies", "Freeze enemies", "Enemies stop, but can still be hurt and killed.", false, 0},
    {"Camera", "Custom camera", "Applies the FOV and distance sliders to the normal gameplay camera.", false, 0},
};
static std::wstring g_path;
static ULONGLONG g_dirty;

static std::wstring W(const char* s) { return std::wstring(s, s + strlen(s)); }
static float GetF(const wchar_t* sec, const wchar_t* key, float def, float lo, float hi) {
    wchar_t b[64]; GetPrivateProfileStringW(sec, key, L"", b, 64, g_path.c_str());
    wchar_t* end; double v = wcstod(b, &end);
    if (end == b || !std::isfinite(v)) return def;
    return std::clamp((float)v, lo, hi);
}
static int GetKey(const wchar_t* key, int def) {
    wchar_t b[32]; GetPrivateProfileStringW(L"Hotkeys", key, L"", b, 32, g_path.c_str());
    if (!b[0]) return def;
    if ((b[0] == L'F' || b[0] == L'f') && b[1] >= L'1' && b[1] <= L'9') {
        int n = _wtoi(b + 1); return n >= 1 && n <= 24 ? VK_F1 + n - 1 : def;
    }
    if (!_wcsicmp(b, L"Insert")) return VK_INSERT;
    if (!_wcsicmp(b, L"Home")) return VK_HOME;
    if (!_wcsicmp(b, L"End")) return VK_END;
    if (!_wcsicmp(b, L"None")) return 0;
    int n = (int)wcstol(b, nullptr, 0);
    return n >= 0 && n < 256 ? n : def;
}
static void PutS(const wchar_t* sec, const wchar_t* key, const wchar_t* v) { WritePrivateProfileStringW(sec, key, v, g_path.c_str()); }
static void PutF(const wchar_t* sec, const wchar_t* key, float v) { wchar_t b[32]; swprintf(b, 32, L"%.2f", v); PutS(sec, key, b); }
static void PutKey(const wchar_t* key, int vk) {
    wchar_t b[16];
    if (!vk) wcscpy_s(b, L"None");
    else if (vk == VK_INSERT) wcscpy_s(b, L"Insert");
    else if (vk == VK_HOME) wcscpy_s(b, L"Home");
    else if (vk == VK_END) wcscpy_s(b, L"End");
    else if (vk >= VK_F1 && vk <= VK_F24) swprintf(b, 16, L"F%d", vk - VK_F1 + 1);
    else swprintf(b, 16, L"0x%02X", vk);
    PutS(L"Hotkeys", key, b);
}

void ConfigLoad(const std::wstring& path) {
    g_path = path;
    cfg.menuKey = GetKey(L"Menu", VK_INSERT);
    if (!cfg.menuKey) cfg.menuKey = VK_INSERT;
    cfg.startOpen = GetPrivateProfileIntW(L"Menu", L"StartOpen", 0, g_path.c_str()) != 0;
    cfg.padMenu = GetPrivateProfileIntW(L"Menu", L"ControllerShortcut", 1, g_path.c_str()) != 0;
    cfg.uiScale = GetF(L"Menu", L"Scale", 1.0f, 0.75f, 2.5f);
    cfg.runSpeed = GetF(L"Values", L"RunSpeed", 1.5f, 0.5f, 3.0f);
    cfg.aimSpeed = GetF(L"Values", L"AimSpeed", 1.5f, 0.5f, 3.0f);
    cfg.fovAdd = GetF(L"Values", L"FovAdd", 0, -20, 45);
    cfg.camDist = GetF(L"Values", L"CameraDistance", 0, -60, 300);
    cfg.bpMult = GetF(L"Values", L"BpMultiplier", 1, 1, 10);
    cfg.xpMult = GetF(L"Values", L"XpMultiplier", 1, 1, 10);
    for (auto& t : toggles) {
        t.on = GetPrivateProfileIntW(L"Toggles", W(t.key).c_str(), 0, g_path.c_str()) != 0;
        t.hotkey = GetKey(W(t.key).c_str(), 0);
    }
}
void ConfigSave() {
    g_dirty = 0;
    PutKey(L"Menu", cfg.menuKey);
    PutF(L"Menu", L"Scale", cfg.uiScale);
    PutS(L"Menu", L"ControllerShortcut", cfg.padMenu ? L"1" : L"0");
    PutF(L"Values", L"RunSpeed", cfg.runSpeed);
    PutF(L"Values", L"AimSpeed", cfg.aimSpeed);
    PutF(L"Values", L"FovAdd", cfg.fovAdd);
    PutF(L"Values", L"CameraDistance", cfg.camDist);
    PutF(L"Values", L"BpMultiplier", cfg.bpMult);
    PutF(L"Values", L"XpMultiplier", cfg.xpMult);
    for (auto& t : toggles) { PutS(L"Toggles", W(t.key).c_str(), t.on ? L"1" : L"0"); PutKey(W(t.key).c_str(), t.hotkey); }
}
void ConfigTouch() { g_dirty = GetTickCount64(); }
void ConfigTick() { if (g_dirty && GetTickCount64() - g_dirty > 1000) ConfigSave(); }
