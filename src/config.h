#pragma once
#include "common.h"
struct Toggle { const char* key; const char* label; const char* help; bool on; int hotkey; };
enum ToggleId { T_God, T_Ammo, T_Grenades, T_Herbs, T_OneHit, T_Speed, T_AimSpeed, T_Scan, T_Timer, T_Freeze, T_Camera, T_COUNT };
struct Config {
    int menuKey = VK_INSERT;
    bool startOpen = false;
    bool padMenu = true;                          // L3 + R3 opens the menu
    float uiScale = 1.0f;
    float runSpeed = 1.5f, aimSpeed = 1.5f;       // 0.5 - 3.0
    float fovAdd = 0.0f, camDist = 0.0f;          // degrees, game units (cm)
    float bpMult = 1.0f, xpMult = 1.0f;           // 1 - 10
};
extern Config cfg;
extern Toggle toggles[T_COUNT];
void ConfigLoad(const std::wstring& path);
void ConfigSave();
void ConfigTouch();   // marks dirty
void ConfigTick();    // saves about a second after the last change
