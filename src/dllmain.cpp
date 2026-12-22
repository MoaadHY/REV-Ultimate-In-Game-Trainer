#include "common.h"
#include "config.h"
#include "game.h"
#include "overlay.h"
#include "signatures.h"
#include "MinHook.h"

static HMODULE g_self;
#ifdef TRAINER_READONLY
static const char* kBuildNote = " [read-only diagnostics build]";
#else
static const char* kBuildNote = "";
#endif

static DWORD WINAPI Init(void*) {
    wchar_t self[MAX_PATH], exe[MAX_PATH];
    GetModuleFileNameW(g_self, self, MAX_PATH);
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring base(self); base.resize(base.find_last_of(L'.'));
    logx::Open(base + L".log");
    LOGI("%s %s, offline / solo use only%s", TRAINER_NAME, TRAINER_VERSION, kBuildNote);
    ConfigLoad(base + L".ini");

    // The game's code is wrapped until its launcher stub has run, so wait for Direct3D to be loaded and settled.
    for (int i = 0; i < 600 && !GetModuleHandleW(L"d3d9.dll"); i++) Sleep(100);
    Sleep(1500);
    if (MH_Initialize() != MH_OK) { LOGE("MinHook failed to start"); return 0; }
    sig::ResolveAll((uintptr_t)GetModuleHandleW(nullptr), exe);
#ifndef TRAINER_READONLY
    game::InstallHooks();
#endif
    if (OverlayInstall()) LOGI("ready"); else LOGE("overlay not installed");
    return 0;
}

BOOL APIENTRY DllMain(HMODULE h, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_self = h;
        DisableThreadLibraryCalls(h);
        if (HANDLE t = CreateThread(nullptr, 0, Init, nullptr, 0, nullptr)) CloseHandle(t);
    }
    return TRUE;
}
