#include "menu.h"
#include "game.h"
#include "signatures.h"
#include "imgui.h"
#include <algorithm>
#include <cstdio>

static const ImVec4 kAlert(0.85f, 0.42f, 0.38f, 1), kDim(0.56f, 0.56f, 0.55f, 1);   // the only non-grey is the alert
static game::Snapshot snap;
static game::Guard guard = game::Guard::Unknown;
static int* g_binding;              // hotkey being rebound
static char g_toast[96]; static ULONGLONG g_toastUntil;
static ImFont* g_font;

void MenuInitStyle() {
    ImGuiStyle& s = ImGui::GetStyle();
    ImGui::StyleColorsDark();
    s.WindowRounding = s.ChildRounding = s.FrameRounding = s.PopupRounding = s.GrabRounding = s.TabRounding = s.ScrollbarRounding = 0;
    s.WindowPadding = ImVec2(8, 8); s.FramePadding = ImVec2(5, 2); s.ItemSpacing = ImVec2(8, 4); s.ItemInnerSpacing = ImVec2(5, 4);
    s.IndentSpacing = 16; s.ScrollbarSize = 12; s.GrabMinSize = 9; s.WindowBorderSize = 1; s.FrameBorderSize = 1;
    auto grey = [](float v, float a = 1) { return ImVec4(v, v, v * 0.985f, a); };
    ImVec4* c = s.Colors;
    c[ImGuiCol_Text] = grey(0.86f); c[ImGuiCol_TextDisabled] = grey(0.46f);
    c[ImGuiCol_WindowBg] = grey(0.105f, 0.94f); c[ImGuiCol_PopupBg] = grey(0.13f, 0.98f); c[ImGuiCol_ChildBg] = grey(0, 0);
    c[ImGuiCol_Border] = grey(0.27f); c[ImGuiCol_Separator] = grey(0.25f);
    c[ImGuiCol_TitleBg] = grey(0.13f); c[ImGuiCol_TitleBgActive] = grey(0.19f); c[ImGuiCol_TitleBgCollapsed] = grey(0.13f, 0.8f);
    c[ImGuiCol_FrameBg] = grey(0.16f); c[ImGuiCol_FrameBgHovered] = grey(0.21f); c[ImGuiCol_FrameBgActive] = grey(0.25f);
    c[ImGuiCol_CheckboxSelectedBg] = grey(0.21f);
    c[ImGuiCol_CheckMark] = grey(0.84f); c[ImGuiCol_SliderGrab] = grey(0.45f); c[ImGuiCol_SliderGrabActive] = grey(0.62f);
    c[ImGuiCol_Button] = grey(0.21f); c[ImGuiCol_ButtonHovered] = grey(0.28f); c[ImGuiCol_ButtonActive] = grey(0.34f);
    c[ImGuiCol_Header] = grey(0.19f); c[ImGuiCol_HeaderHovered] = grey(0.25f); c[ImGuiCol_HeaderActive] = grey(0.30f);
    c[ImGuiCol_ScrollbarBg] = grey(0, 0); c[ImGuiCol_ScrollbarGrab] = grey(0.28f); c[ImGuiCol_ScrollbarGrabHovered] = grey(0.36f); c[ImGuiCol_ScrollbarGrabActive] = grey(0.44f);
    c[ImGuiCol_ResizeGrip] = grey(0.25f); c[ImGuiCol_ResizeGripHovered] = grey(0.35f); c[ImGuiCol_ResizeGripActive] = grey(0.45f);
    c[ImGuiCol_NavCursor] = grey(0.6f); c[ImGuiCol_TextSelectedBg] = grey(0.35f);
    c[ImGuiCol_TableRowBg] = c[ImGuiCol_TableRowBgAlt] = grey(0, 0);
    wchar_t win[MAX_PATH]; GetWindowsDirectoryW(win, MAX_PATH);
    char path[MAX_PATH * 3]; WideCharToMultiByte(CP_UTF8, 0, win, -1, path, sizeof path, nullptr, nullptr);
    strcat_s(path, "\\Fonts\\tahoma.ttf");
    if (GetFileAttributesA(path) != INVALID_FILE_ATTRIBUTES) g_font = ImGui::GetIO().Fonts->AddFontFromFileTTF(path, 15.0f);
    if (!g_font) g_font = ImGui::GetIO().Fonts->AddFontDefault();
    s.FontSizeBase = 15.0f;
}

static const char* KeyName(int vk) {
    static char b[32];
    if (!vk) return "None";
    if (vk == VK_INSERT) return "Insert";
    if (vk >= VK_F1 && vk <= VK_F24) { snprintf(b, sizeof b, "F%d", vk - VK_F1 + 1); return b; }
    UINT sc = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    if (vk == VK_HOME || vk == VK_END || vk == VK_DELETE || vk == VK_PRIOR || vk == VK_NEXT || (vk >= VK_LEFT && vk <= VK_DOWN)) sc |= 0x100;
    if (GetKeyNameTextA(sc << 16, b, sizeof b) > 0) return b;
    snprintf(b, sizeof b, "0x%02X", vk); return b;
}

bool MenuIsBindingKey() { return g_binding != nullptr; }
bool MenuHasToast() { return GetTickCount64() < g_toastUntil; }
void MenuToast(const Toggle& t) {
    snprintf(g_toast, sizeof g_toast, "%s: %s%s", t.label, t.on ? "ON" : "OFF", t.on && !game::WritesAllowed() ? " (blocked: not offline)" : "");
    g_toastUntil = GetTickCount64() + 1800;
}
void MenuDrawToast() {
    if (!MenuHasToast()) return;
    ImGui::SetNextWindowPos(ImVec2(24, 24));
    ImGui::Begin("##toast", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav);
    ImGui::TextUnformatted(g_toast);
    ImGui::End();
}

void MenuTick() {
    static ULONGLONG last; static game::Guard shown = (game::Guard)-1; static std::string why; static int lastMode = -2;
    if (GetTickCount64() - last < 100) return;
    last = GetTickCount64();
    guard = game::CheckGuard();
    if (guard != shown || why != game::GuardReason()) {
        shown = guard; why = game::GuardReason();
        LOGI("guard: %s (%s)", guard == game::Guard::Offline ? "OFFLINE, cheats allowed" : guard == game::Guard::Online ? "ONLINE, cheats disabled" : "not ready, cheats disabled", why.c_str());
    }
    int mode = game::Mode();
    if (mode != lastMode) { lastMode = mode; LOGI("mode: %s", mode == 0 ? "campaign" : mode == 1 ? "Raid" : "none"); }
}

static void Help(const char* t) { if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) ImGui::SetTooltip("%s", t); }
static void Gap() { ImGui::Spacing(); ImGui::Separator(); ImGui::Spacing(); }

static void DrawToggle(int id) {
    Toggle& t = toggles[id];
    const bool ok = game::HookOk(id);
    ImGui::BeginDisabled(!ok);
    if (ImGui::Checkbox(t.label, &t.on)) ConfigTouch();
    ImGui::EndDisabled();
    Help(t.help);
    if (!ok) { ImGui::SameLine(); ImGui::TextDisabled("(not available)"); }
    else if (t.hotkey) { ImGui::SameLine(); ImGui::TextDisabled("(%s)", KeyName(t.hotkey)); }
}
static void Slider(const char* label, float* v, float lo, float hi, const char* fmt) {
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 14);
    if (ImGui::SliderFloat(label, v, lo, hi, fmt, ImGuiSliderFlags_AlwaysClamp)) ConfigTouch();
}
static void SubSlider(const char* label, float* v, float lo, float hi, const char* fmt) { ImGui::Indent(); Slider(label, v, lo, hi, fmt); ImGui::Unindent(); }
static void BindButton(const char* id, int* key, bool allowNone) {
    ImGui::PushID(id);
    char text[64]; snprintf(text, sizeof text, "%s###b", g_binding == key ? "Press a key..." : KeyName(*key));
    if (ImGui::Button(text, ImVec2(ImGui::GetFontSize() * 7, 0))) g_binding = key;
    if (allowNone && *key) { ImGui::SameLine(); if (ImGui::SmallButton("Clear")) { *key = 0; ConfigTouch(); } }
    ImGui::PopID();
}
static void PollBinding() {
    if (!g_binding) return;
    static bool armed; static int* last;
    if (last != g_binding) { last = g_binding; armed = false; }
    bool any = false;
    for (int k = 8; k < 255; k++) {
        if (k >= VK_SHIFT && k <= VK_MENU) continue;
        if (!(GetAsyncKeyState(k) & 0x8000)) continue;
        any = true;
        if (!armed) continue;
        if (k != VK_ESCAPE) { *g_binding = k; ConfigTouch(); }
        g_binding = nullptr; last = nullptr; return;
    }
    if (!any && !(GetAsyncKeyState(VK_LBUTTON) & 0x8000)) armed = true;
}

static void TabPlayer() {
    DrawToggle(T_God); DrawToggle(T_Herbs); DrawToggle(T_Ammo); DrawToggle(T_Grenades); DrawToggle(T_OneHit); DrawToggle(T_Scan);
    DrawToggle(T_Speed); SubSlider("Speed", &cfg.runSpeed, 0.5f, 3.0f, "%.2fx");
    DrawToggle(T_AimSpeed); SubSlider("Aim speed", &cfg.aimSpeed, 0.5f, 3.0f, "%.2fx");
}

static std::string WeaponLabel() {
    std::string n = game::WeaponDisplayName(snap.weaponType, snap.weaponVariant, snap.mode == 1 ? snap.weaponUpgrades : 0);
    if (n.empty()) { char t[32]; snprintf(t, sizeof t, "Unknown (%08X)", snap.weaponType); n = t; }
    return n;
}
static void WeaponEditor() {
    static uintptr_t loaded; static game::WeaponEdit e;
    if (!snap.weapon) { loaded = 0; ImGui::TextColored(kDim, "Equip a weapon in a Raid stage to edit it."); return; }
    if (loaded != snap.weapon) {
        loaded = e.weapon = snap.weapon; e.level = snap.weaponLevel; e.slots = snap.weaponSlots;
        std::copy(snap.parts, snap.parts + 6, e.parts);
    }
    ImGui::Text("%s, magazine %d", WeaponLabel().c_str(), snap.magazine);
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
    ImGui::BeginDisabled(!sig::At(sig::WeaponSetLevel) || !game::WeaponLevelEditable(snap.weapon));
    ImGui::SliderInt("Weapon level", &e.level, 1, 50, "%d", ImGuiSliderFlags_AlwaysClamp);
    ImGui::EndDisabled();
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 10);
    ImGui::SliderInt("Custom part slots", &e.slots, 0, 6, "%d", ImGuiSliderFlags_AlwaysClamp);
    for (int i = 0; i < e.slots; i++) {
        const char* name = game::PartName(e.parts[i]);
        char cur[48];
        if (e.parts[i] == 0x80000000) snprintf(cur, sizeof cur, "Empty");
        else if (name) snprintf(cur, sizeof cur, "%s", name);
        else snprintf(cur, sizeof cur, "Unknown (%08X)", e.parts[i]);
        ImGui::PushID(i);
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 15);
        char label[16]; snprintf(label, sizeof label, "Slot %d", i + 1);
        if (ImGui::BeginCombo(label, cur)) {
            if (ImGui::Selectable("Empty", e.parts[i] == 0x80000000)) e.parts[i] = 0x80000000;
            for (int p = 0; p < game::kPartCount; p++) {
                if (!game::partInfo[p].ready) continue;
                const uint32_t id = game::PartId(p);
                if (ImGui::Selectable(game::PartName(id), e.parts[i] == id)) e.parts[i] = id;
                if (e.parts[i] == id && ImGui::IsWindowAppearing()) ImGui::SetScrollHereY();
            }
            ImGui::EndCombo();
        }
        ImGui::PopID();
    }
    if (ImGui::Button("Apply to equipped weapon")) game::QueueWeaponEdit(e);
    ImGui::SameLine(); if (ImGui::Button("Reload values")) loaded = 0;
    ImGui::TextColored(kDim, "Lasts until the stage ends. Your stored weapon is not changed.");
}

static void TabRaid() {
    DrawToggle(T_Timer);
    ImGui::BeginDisabled(!game::RewardHooksOk());
    Slider("BP multiplier", &cfg.bpMult, 1, 10, "%.1fx"); Slider("XP multiplier", &cfg.xpMult, 1, 10, "%.1fx");
    ImGui::EndDisabled();
    Help("Applied once, when a stage's results are awarded.");
    Gap();
    static int bp = 0, xp = 0, level = 1; static bool filled; static const char* result = "";
    if (snap.mode != 1 || !snap.raidValid) { filled = false; ImGui::TextColored(kDim, "Enter Raid Mode to edit BP, level and weapons."); return; }
    if (!filled) { bp = snap.bp; xp = snap.xp; level = snap.level; filled = true; result = ""; }
    ImGui::Text("Now: %d BP, level %d, %d XP", snap.bp, snap.level, snap.xp);
    ImGui::TextDisabled("Saved with your Raid profile. Back up your save first.");
    const float w = ImGui::GetFontSize() * 12;
    ImGui::BeginDisabled(guard != game::Guard::Offline);
    ImGui::SetNextItemWidth(w); ImGui::InputInt("##bp", &bp, 1000, 100000); ImGui::SameLine();
    if (ImGui::Button("Set BP")) result = game::SetBp(bp) ? "BP set." : "BP not changed.";
    ImGui::SetNextItemWidth(w); ImGui::SliderInt("##lvl", &level, 1, 50, "Level %d", ImGuiSliderFlags_AlwaysClamp); ImGui::SameLine();
    if (ImGui::Button("Set level")) result = game::SetLevel(level) ? "Level set, with matching XP. Takes effect in the next stage." : "Level not changed.";
    ImGui::SetNextItemWidth(w); ImGui::InputInt("##xp", &xp, 1000, 100000); ImGui::SameLine();
    if (ImGui::Button("Set XP")) result = game::SetXp(xp) ? "XP set. Level updates after the next stage." : "XP not changed.";
    ImGui::EndDisabled();
    if (*result) ImGui::TextColored(kDim, "%s", result);
    if (ImGui::TreeNode("Equipped weapon")) {
        ImGui::BeginDisabled(guard != game::Guard::Offline || !game::PartEditOk()); WeaponEditor(); ImGui::EndDisabled();
        ImGui::TreePop();
    }
}

static void Row(const char* k, const char* fmt, ...) {
    ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextColored(kDim, "%s", k); ImGui::TableNextColumn();
    va_list ap; va_start(ap, fmt); ImGui::TextV(fmt, ap); va_end(ap);
}
static void Diagnostics() {
    if (ImGui::BeginTable("diag", 2, ImGuiTableFlags_SizingStretchProp)) {
        Row("Game build", "%s", sig::exactBuild ? "Verified Steam build" : "Unknown build");
        Row("Mode", "%s", snap.mode == 0 ? "Campaign" : snap.mode == 1 ? "Raid" : "None");
        Row("Player", snap.player ? "%08X  (type %08X)" : "Not in a stage", (unsigned)snap.player, snap.playerType);
        Row("HP", snap.player ? "%.0f / %.0f" : "-", snap.hp, snap.maxHp);
        Row("Weapon", snap.weapon ? "%s  (%08X, slot %d)" : "-", WeaponLabel().c_str(), snap.weaponType, snap.slot);
        Row("Magazine", snap.weapon ? "%d" : "-", snap.magazine);
        Row("Herbs", snap.player ? "%d" : "-", snap.herbs);
        Row("Raid BP / level / XP", snap.raidValid ? "%d / %d / %d" : "-", snap.bp, snap.level, snap.xp);
        Row("Scanner gauge", snap.scanGauge >= 0 ? "%d%%" : "-", snap.scanGauge);
        Row("Camera FOV", snap.fov > 0 ? "%.1f" : "-", snap.fov);
#ifndef TRAINER_READONLY
        Row("Enemies updated", "%d", game::EnemiesSeen());
#endif
        ImGui::EndTable();
    }
    int good = 0; for (auto& e : sig::table) good += e.addr != 0;
    char h[64]; snprintf(h, sizeof h, "Signatures: %d of %d###sigs", good, (int)sig::Count);
    if (ImGui::TreeNodeEx(h, good == sig::Count ? 0 : ImGuiTreeNodeFlags_DefaultOpen)) {
        if (ImGui::BeginTable("sigs", 3, ImGuiTableFlags_SizingStretchProp)) {
            for (auto& e : sig::table) {
                ImGui::TableNextRow(); ImGui::TableNextColumn(); ImGui::TextUnformatted(e.name);
                ImGui::TableNextColumn(); ImGui::Text("%08X", (unsigned)e.addr);
                ImGui::TableNextColumn(); ImGui::TextColored(e.addr ? kDim : kAlert, "%s", e.status);
            }
            ImGui::EndTable();
        }
        ImGui::TreePop();
    }
}
static void TabWorld() {
    DrawToggle(T_Freeze); DrawToggle(T_Camera);
    ImGui::Indent();
    Slider("Field of view", &cfg.fovAdd, -20, 45, "%+.0f deg"); Slider("Distance", &cfg.camDist, -60, 300, "%+.0f");
    if (ImGui::Button("Reset camera")) { cfg.fovAdd = cfg.camDist = 0; ConfigTouch(); }
    ImGui::Unindent();
}
static void TabSettings() {
    ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted("Open / close menu"); ImGui::SameLine(ImGui::GetFontSize() * 15); BindButton("menu", &cfg.menuKey, false);
    if (ImGui::Checkbox("Open with controller (press both sticks)", &cfg.padMenu)) ConfigTouch();
    static float scale = 0; if (!scale) scale = cfg.uiScale;
    ImGui::SetNextItemWidth(ImGui::GetFontSize() * 13);
    ImGui::SliderFloat("Menu size", &scale, 0.75f, 2.5f, "%.2fx", ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemDeactivatedAfterEdit()) { cfg.uiScale = scale; ConfigTouch(); }
    Gap();
    for (int i = 0; i < T_COUNT; i++) {
        ImGui::AlignTextToFramePadding(); ImGui::TextUnformatted(toggles[i].label); ImGui::SameLine(ImGui::GetFontSize() * 15);
        BindButton(toggles[i].key, &toggles[i].hotkey, true);
    }
    ImGui::Spacing();
    if (ImGui::Button("Turn everything off")) { for (auto& t : toggles) t.on = false; cfg.bpMult = cfg.xpMult = 1; ConfigTouch(); }
    ImGui::TextColored(kDim, "Settings save automatically. Log: scripts\\RERevUltimateTrainer.log");
}

static void StatusLine() {
    const char* what = guard == game::Guard::Offline ? "cheats enabled" : "cheats disabled";
    ImGui::TextUnformatted("OFFLINE / SOLO ONLY"); ImGui::SameLine();
    if (guard == game::Guard::Online) ImGui::TextColored(kAlert, "- %s, %s", what, game::GuardReason());
    else ImGui::TextDisabled("- %s, %s", what, game::GuardReason());
    ImGui::Separator();
}

void MenuDraw(bool& open) {
    game::TakeSnapshot(snap);
    PollBinding();
    ImGuiIO& io = ImGui::GetIO();
    const float s = cfg.uiScale * std::clamp(io.DisplaySize.y / 1080.0f, 0.8f, 2.0f);
    ImGui::GetStyle().FontScaleMain = s;
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.04f, io.DisplaySize.y * 0.08f), ImGuiCond_Appearing);
    ImGui::SetNextWindowSize(ImVec2(std::min(430 * s, io.DisplaySize.x * 0.95f), std::min(620 * s, io.DisplaySize.y * 0.86f)), ImGuiCond_Appearing);
    if (ImGui::Begin(TRAINER_NAME " " TRAINER_VERSION, &open)) {
        StatusLine();
#ifdef TRAINER_READONLY
        Diagnostics();
#else
        struct { const char* n; void (*f)(); bool open; } groups[] = {{"Player & Combat", TabPlayer, true}, {"Raid Mode", TabRaid, false}, {"World & QoL", TabWorld, false}, {"Diagnostics", Diagnostics, false}, {"Settings", TabSettings, false}};
        for (auto& g : groups) if (ImGui::CollapsingHeader(g.n, g.open ? ImGuiTreeNodeFlags_DefaultOpen : 0)) { ImGui::PushID(g.n); ImGui::Indent(6); g.f(); ImGui::Unindent(6); ImGui::Spacing(); ImGui::PopID(); }
#endif
    }
    ImGui::End();
}
