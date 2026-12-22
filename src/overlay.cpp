// Dear ImGui overlay: Direct3D 9 EndScene/Reset hooks, window procedure and input blocking.
#define DIRECTINPUT_VERSION 0x0800
#include "overlay.h"
#include "config.h"
#include "menu.h"
#include "MinHook.h"
#include "imgui.h"
#include "imgui_impl_dx9.h"
#include "imgui_impl_win32.h"
#include <d3d9.h>
#include <dinput.h>
#include <xinput.h>
#include <cstring>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND, UINT, WPARAM, LPARAM);

static HRESULT(WINAPI* oEndScene)(IDirect3DDevice9*);
static HRESULT(WINAPI* oReset)(IDirect3DDevice9*, D3DPRESENT_PARAMETERS*);
static HRESULT(WINAPI* oPresent)(IDirect3DDevice9*, const RECT*, const RECT*, HWND, const RGNDATA*);
static HRESULT(WINAPI* vEndScene)(IDirect3DDevice9*);      // table entry before patching
static ULONGLONG g_lastPresent;
static SHORT(WINAPI* oAsyncKey)(int);
static BOOL(WINAPI* oClipCursor)(const RECT*);
static BOOL(WINAPI* oCursorPos)(POINT*);
static DWORD(WINAPI* oPadState)(DWORD, XINPUT_STATE*);
static HRESULT(WINAPI* oDiStateW)(IDirectInputDevice8W*, DWORD, void*);
static HRESULT(WINAPI* oDiStateA)(IDirectInputDevice8A*, DWORD, void*);

static CRITICAL_SECTION g_cs;       // ImGui is used from the render thread and the window thread
static IDirect3DDevice9* g_dev;
static HWND g_wnd;
static WNDPROC g_origProc;
static volatile bool g_open;
static bool g_drawnThisFrame;
static volatile bool g_padToggle;                  // the controller shortcut was pressed
static volatile bool g_padDrain, g_mouseDrain;     // after closing: stay blocked until buttons are let go
static POINT g_frozenCursor;

struct Lock { Lock() { EnterCriticalSection(&g_cs); } ~Lock() { LeaveCriticalSection(&g_cs); } };

static bool IsInput(UINT m) {
    return (m >= WM_MOUSEFIRST && m <= WM_MOUSELAST) || (m >= WM_KEYFIRST && m <= WM_KEYLAST) || m == WM_INPUT;
}
static LRESULT CALLBACK HookedProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (g_open) {
        { Lock lk; if (ImGui::GetCurrentContext()) ImGui_ImplWin32_WndProcHandler(h, m, w, l); }
        // Releases still reach the game so a key held while opening the menu does not stick.
        const bool release = m == WM_KEYUP || m == WM_SYSKEYUP || m == WM_LBUTTONUP || m == WM_RBUTTONUP || m == WM_MBUTTONUP || m == WM_XBUTTONUP;
        const bool systemKey = m == WM_SYSKEYDOWN || m == WM_SYSCHAR || m == WM_SYSCOMMAND;   // Alt+Tab, Alt+F4
        if (IsInput(m) && !release && !systemKey) return m == WM_INPUT ? DefWindowProcW(h, m, w, l) : 0;
    }
    return IsWindowUnicode(h) ? CallWindowProcW(g_origProc, h, m, w, l) : CallWindowProcA(g_origProc, h, m, w, l);
}

static void SetOpen(bool open) {
    if (open && !g_open) GetCursorPos(&g_frozenCursor);
    if (!open && g_open) g_padDrain = g_mouseDrain = true;
    g_open = open;
    ImGui::GetIO().MouseDrawCursor = open;
    if (open) ClipCursor(nullptr);
    if (!open) { ImGui::GetIO().ClearInputKeys(); ImGui::GetIO().ClearInputMouse(); ConfigSave(); }
}
void OverlaySetOpen(bool open) { Lock lk; if (ImGui::GetCurrentContext() && open != g_open) SetOpen(open); }

static void Detach() {
    if (!g_dev) return;
    ImGui_ImplDX9_Shutdown();
    ImGui_ImplWin32_Shutdown();
    if (g_origProc && IsWindow(g_wnd)) SetWindowLongPtrW(g_wnd, GWLP_WNDPROC, (LONG_PTR)g_origProc);
    g_dev = nullptr; g_wnd = nullptr; g_origProc = nullptr;
}

static bool Attach(IDirect3DDevice9* dev) {
    D3DDEVICE_CREATION_PARAMETERS cp{};
    if (FAILED(dev->GetCreationParameters(&cp))) return false;
    HWND wnd = cp.hFocusWindow;
    IDirect3DSwapChain9* sc = nullptr; D3DPRESENT_PARAMETERS pp{};
    if (SUCCEEDED(dev->GetSwapChain(0, &sc)) && sc) {
        if (SUCCEEDED(sc->GetPresentParameters(&pp)) && pp.hDeviceWindow) wnd = pp.hDeviceWindow;
        sc->Release();
    }
    if (!wnd) return false;
    if (!ImGui::GetCurrentContext()) {
        ImGui::CreateContext();
        ImGui::GetIO().IniFilename = nullptr;
        ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange | ImGuiConfigFlags_NavEnableGamepad | ImGuiConfigFlags_NavEnableKeyboard;
        MenuInitStyle();
        SetOpen(cfg.startOpen);
    }
    if (!ImGui_ImplWin32_Init(wnd)) return false;
    if (!ImGui_ImplDX9_Init(dev)) { ImGui_ImplWin32_Shutdown(); return false; }
    g_origProc = (WNDPROC)SetWindowLongPtrW(wnd, GWLP_WNDPROC, (LONG_PTR)HookedProc);
    g_dev = dev; g_wnd = wnd;
    LOGI("overlay attached: device %p, window %p, back buffer %ux%u %s", dev, wnd, pp.BackBufferWidth, pp.BackBufferHeight, pp.Windowed ? "windowed" : "fullscreen");
    return true;
}

static void PollKeys() {
    static bool was[256];
    const bool focus = GetForegroundWindow() == g_wnd;
    auto pressed = [&](int vk) {
        if (vk <= 0 || vk > 255) return false;
        bool now = focus && (GetAsyncKeyState(vk) & 0x8000), hit = now && !was[vk];
        was[vk] = now; return hit;
    };
    if (MenuIsBindingKey()) { for (int k = 0; k < 256; k++) was[k] = (GetAsyncKeyState(k) & 0x8000) != 0; return; }
    if (pressed(cfg.menuKey) || (g_padToggle && focus)) SetOpen(!g_open);
    g_padToggle = false;
    for (auto& t : toggles) if (t.hotkey && t.hotkey != cfg.menuKey && pressed(t.hotkey)) { t.on = !t.on; ConfigTouch(); MenuToast(t); }
}

static bool OnBackBuffer(IDirect3DDevice9* dev) {
    IDirect3DSurface9 *rt = nullptr, *bb = nullptr;
    dev->GetRenderTarget(0, &rt); dev->GetBackBuffer(0, 0, D3DBACKBUFFER_TYPE_MONO, &bb);
    bool same = rt && rt == bb;
    if (rt) rt->Release();
    if (bb) bb->Release();
    return same;
}

static void Frame(IDirect3DDevice9* dev) {
    Lock lk;
    if (dev != g_dev) { Detach(); if (!Attach(dev)) return; }
    PollKeys();
    ConfigTick();
    MenuTick();
    if (!g_open && !MenuHasToast()) return;
    ImGui_ImplDX9_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
    bool open = g_open;
    if (open) MenuDraw(open);
    MenuDrawToast();
    ImGui::Render();
    DWORD srgb = 0, mask = 0;
    dev->GetRenderState(D3DRS_SRGBWRITEENABLE, &srgb);
    dev->GetRenderState(D3DRS_COLORWRITEENABLE, &mask);
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, FALSE);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, 0xF);
    ImGui_ImplDX9_RenderDrawData(ImGui::GetDrawData());
    dev->SetRenderState(D3DRS_SRGBWRITEENABLE, srgb);
    dev->SetRenderState(D3DRS_COLORWRITEENABLE, mask);
    if (open != g_open) SetOpen(open);
}

// RTSS, Steam and similar overlays keep rewriting the first bytes of Present and Reset, which silently removes
// inline hooks there. So only EndScene is hooked inline, to catch the game's device; the device's own function
// table is then patched, which those overlays leave alone and which chains into their hooks normally.
static HRESULT WINAPI vtEndScene(IDirect3DDevice9* dev) {
    // Without a Present in the last 250 ms the game presents some other way: then draw on every pass.
    if (GetTickCount64() - g_lastPresent > 250) g_drawnThisFrame = false;
    if (!g_drawnThisFrame && OnBackBuffer(dev)) { g_drawnThisFrame = true; Frame(dev); }
    return vEndScene(dev);
}
static HRESULT WINAPI hkPresent(IDirect3DDevice9* dev, const RECT* a, const RECT* b, HWND c, const RGNDATA* d) {
    g_drawnThisFrame = false; g_lastPresent = GetTickCount64();
    return oPresent(dev, a, b, c, d);
}
static HRESULT WINAPI hkReset(IDirect3DDevice9* dev, D3DPRESENT_PARAMETERS* pp) {
    Lock lk;
    if (dev == g_dev) ImGui_ImplDX9_InvalidateDeviceObjects();
    HRESULT hr = oReset(dev, pp);
    if (dev == g_dev && SUCCEEDED(hr)) ImGui_ImplDX9_CreateDeviceObjects();
    LOGI("device reset: %ux%u %s -> %08lX", pp ? pp->BackBufferWidth : 0, pp ? pp->BackBufferHeight : 0, pp && pp->Windowed ? "windowed" : "fullscreen", hr);
    g_drawnThisFrame = false;
    return hr;
}

template <class F> static bool PatchSlot(void** slot, F detour, F& orig) {
    if (*slot == (void*)detour) return true;
    DWORD old;
    if (!VirtualProtect(slot, sizeof *slot, PAGE_READWRITE, &old)) return false;
    orig = (F)*slot; *slot = (void*)detour;
    VirtualProtect(slot, sizeof *slot, old, &old);
    return true;
}
static HRESULT WINAPI hkEndScene(IDirect3DDevice9* dev) {
    void** vt = *(void***)dev;
    if (vt[42] != (void*)&vtEndScene) {
        Lock lk;
        bool ok = PatchSlot(&vt[17], &hkPresent, oPresent) && PatchSlot(&vt[16], &hkReset, oReset) && PatchSlot(&vt[42], &vtEndScene, vEndScene);
        static int n; if (n++ < 5) { if (ok) LOGI("device %p function table patched", dev); else LOGE("device function table could not be patched"); }
    }
    return oEndScene(dev);
}

// ---- keep the game from reacting to input while the menu is open
// Only the game's own import table is changed, so the menu itself (and other programs' overlays) see real input.
static bool MouseBlocked() {
    if (g_open) return true;
    if (g_mouseDrain && !((GetAsyncKeyState(VK_LBUTTON) | GetAsyncKeyState(VK_RBUTTON) | GetAsyncKeyState(VK_MBUTTON)) & 0x8000)) g_mouseDrain = false;
    return g_mouseDrain;
}
static SHORT WINAPI hkAsyncKey(int vk) {
    const bool mouse = vk == VK_LBUTTON || vk == VK_RBUTTON || (vk >= VK_MBUTTON && vk <= VK_XBUTTON2);
    return (mouse ? MouseBlocked() : g_open) ? 0 : oAsyncKey(vk);
}
static BOOL WINAPI hkClipCursor(const RECT* r) { return oClipCursor(g_open ? nullptr : r); }
static BOOL WINAPI hkCursorPos(POINT* p) {
    if (!g_open || !p) return oCursorPos(p);
    *p = g_frozenCursor; return TRUE;
}
static DWORD WINAPI hkPadState(DWORD user, XINPUT_STATE* st) {
    DWORD r = oPadState(user, st);
    if (r != ERROR_SUCCESS || !st) return r;
    static bool held[4];
    const WORD combo = XINPUT_GAMEPAD_LEFT_THUMB | XINPUT_GAMEPAD_RIGHT_THUMB;
    const bool now = cfg.padMenu && (st->Gamepad.wButtons & combo) == combo;
    if (user < 4) { if (now && !held[user]) g_padToggle = true; held[user] = now; }
    if (!g_open && g_padDrain && !st->Gamepad.wButtons && st->Gamepad.bLeftTrigger < 30 && st->Gamepad.bRightTrigger < 30) g_padDrain = false;
    if (g_open || g_padDrain) memset(&st->Gamepad, 0, sizeof st->Gamepad);   // still connected, nothing pressed, sticks centred
    return r;
}
// Older controllers: a zeroed state would mean "stick fully up-left", so replay the resting state seen earlier.
static void FilterDirectInput(void* dev, HRESULT hr, DWORD size, void* data) {
    if (FAILED(hr) || !data) return;
    if (size == 256) { if (g_open) memset(data, 0, size); return; }
    if (size == sizeof(DIMOUSESTATE) || size == sizeof(DIMOUSESTATE2)) { if (MouseBlocked()) memset(data, 0, size); return; }
    if (size != sizeof(DIJOYSTATE) && size != sizeof(DIJOYSTATE2)) return;
    static struct { void* dev; DIJOYSTATE2 rest; } pads[8];
    auto st = (DIJOYSTATE*)data;
    for (auto& p : pads) {
        if (p.dev == dev || !p.dev) {
            if (!p.dev) {
                memcpy(&p.rest, data, size); p.dev = dev;
                memset(p.rest.rgbButtons, 0, sizeof st->rgbButtons);
                for (auto& pov : p.rest.rgdwPOV) pov = 0xFFFFFFFF;
            }
            if (g_open) memcpy(data, &p.rest, size);
            return;
        }
    }
}
static HRESULT WINAPI hkDiStateW(IDirectInputDevice8W* d, DWORD n, void* p) { HRESULT hr = oDiStateW(d, n, p); FilterDirectInput(d, hr, n, p); return hr; }
static HRESULT WINAPI hkDiStateA(IDirectInputDevice8A* d, DWORD n, void* p) { HRESULT hr = oDiStateA(d, n, p); FilterDirectInput(d, hr, n, p); return hr; }

// Replaces one entry of the game's import table. dll is a lower-case prefix; name may be null when ordinal is used.
template <class F> static bool HookImport(const char* dll, const char* name, WORD ordinal, F detour, F& orig) {
    auto base = (uint8_t*)GetModuleHandleW(nullptr);
    auto& dir = ((IMAGE_NT_HEADERS*)(base + ((IMAGE_DOS_HEADER*)base)->e_lfanew))->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (dir.VirtualAddress)
        for (auto d = (IMAGE_IMPORT_DESCRIPTOR*)(base + dir.VirtualAddress); d->Name; d++) {
            if (_strnicmp((char*)base + d->Name, dll, strlen(dll)) || !d->OriginalFirstThunk) continue;
            auto names = (IMAGE_THUNK_DATA*)(base + d->OriginalFirstThunk); auto slots = (IMAGE_THUNK_DATA*)(base + d->FirstThunk);
            for (; names->u1.AddressOfData; names++, slots++) {
                const bool byOrd = IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal);
                if (byOrd ? (!ordinal || IMAGE_ORDINAL(names->u1.Ordinal) != ordinal)
                          : (!name || strcmp(((IMAGE_IMPORT_BY_NAME*)(base + names->u1.AddressOfData))->Name, name))) continue;
                const bool ok = PatchSlot((void**)&slots->u1.Function, detour, orig);
                LOGI("input filter %s %s", name, ok ? "installed" : "FAILED");
                return ok;
            }
        }
    LOGW("input filter %s: not imported by this program", name);
    return false;
}

template <class F> static bool Hook(const char* name, void* target, F detour, F& orig) {
    MH_STATUS st = MH_CreateHook(target, (void*)detour, (void**)&orig);
    if (st == MH_OK) st = MH_EnableHook(target);
    if (st == MH_OK) LOGI("hook %s installed", name);
    else LOGE("hook %s failed: %s", name, MH_StatusToString(st));
    return st == MH_OK;
}

static void HookDirectInput() {
    HMODULE dll = GetModuleHandleW(L"dinput8.dll");
    using Create = HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, void**, IUnknown*);
    auto create = dll ? (Create)GetProcAddress(dll, "DirectInput8Create") : nullptr;
    if (!create) { LOGW("DirectInput not loaded, menu cannot block it"); return; }
    // The interface tables come from a keyboard device object; it is never acquired.
    IDirectInput8W* w = nullptr; IDirectInputDevice8W* dw = nullptr;
    if (SUCCEEDED(create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8W, (void**)&w, nullptr)) && w) {
        if (SUCCEEDED(w->CreateDevice(GUID_SysKeyboard, &dw, nullptr)) && dw) { LOGI("input filter DirectInput (W) %s", PatchSlot(&(*(void***)dw)[9], &hkDiStateW, oDiStateW) ? "installed" : "FAILED"); dw->Release(); }
        w->Release();
    }
    IDirectInput8A* a = nullptr; IDirectInputDevice8A* da = nullptr;
    if (SUCCEEDED(create(GetModuleHandleW(nullptr), DIRECTINPUT_VERSION, IID_IDirectInput8A, (void**)&a, nullptr)) && a) {
        if (SUCCEEDED(a->CreateDevice(GUID_SysKeyboard, &da, nullptr)) && da) { LOGI("input filter DirectInput (A) %s", PatchSlot(&(*(void***)da)[9], &hkDiStateA, oDiStateA) ? "installed" : "FAILED"); da->Release(); }
        a->Release();
    }
}

bool OverlayInstall() {
    InitializeCriticalSection(&g_cs);
    HMODULE d3d = GetModuleHandleW(L"d3d9.dll");
    auto create = d3d ? (IDirect3D9 * (WINAPI*)(UINT)) GetProcAddress(d3d, "Direct3DCreate9") : nullptr;
    IDirect3D9* d9 = create ? create(D3D_SDK_VERSION) : nullptr;
    if (!d9) { LOGE("Direct3D 9 is not available"); return false; }
    HWND wnd = CreateWindowExW(0, L"STATIC", L"", WS_OVERLAPPED, 0, 0, 8, 8, nullptr, nullptr, GetModuleHandleW(nullptr), nullptr);
    D3DPRESENT_PARAMETERS pp{}; pp.Windowed = TRUE; pp.SwapEffect = D3DSWAPEFFECT_DISCARD; pp.hDeviceWindow = wnd; pp.BackBufferFormat = D3DFMT_UNKNOWN;
    IDirect3DDevice9* dev = nullptr;
    HRESULT hr = d9->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_HAL, wnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING | D3DCREATE_DISABLE_DRIVER_MANAGEMENT, &pp, &dev);
    if (FAILED(hr)) hr = d9->CreateDevice(D3DADAPTER_DEFAULT, D3DDEVTYPE_NULLREF, wnd, D3DCREATE_SOFTWARE_VERTEXPROCESSING, &pp, &dev);
    bool ok = false;
    if (SUCCEEDED(hr) && dev) {
        void** vt = *(void***)dev;
        HookImport("user32", "GetAsyncKeyState", 0, &hkAsyncKey, oAsyncKey);
        HookImport("user32", "ClipCursor", 0, &hkClipCursor, oClipCursor);
        HookImport("user32", "GetCursorPos", 0, &hkCursorPos, oCursorPos);
        HookImport("xinput", "XInputGetState", 2, &hkPadState, oPadState);
        HookDirectInput();
        ok = Hook("EndScene", vt[42], &hkEndScene, oEndScene);
        dev->Release();
    } else LOGE("cannot create the helper Direct3D device: %08lX", hr);
    d9->Release();
    DestroyWindow(wnd);
    return ok;
}
