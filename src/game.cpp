#include <string>
#include <iterator>
#include "game.h"
#include "config.h"
#include "signatures.h"
#include "MinHook.h"
#include <algorithm>
#include <atomic>
#include <cmath>

namespace game {
struct IdName { uint32_t id; const char* name; };
struct WeaponName { uint32_t id; const char *name, *special; };
#include "names.inc"
const int kPartCount = (int)std::size(kPartNames);
PartInfo partInfo[std::size(kPartNames)];
uint32_t PartId(int i) { return kPartNames[i].id; }
const char* PartName(uint32_t id) { for (auto& p : kPartNames) if (p.id == id) return p.name; return nullptr; }
bool PartValid(uint32_t id) { return PartName(id) != nullptr; }
std::string WeaponDisplayName(uint32_t type, uint32_t variant, int upgrades) {
    std::string out;
    for (auto& w : kWeaponNames) if (w.id == type) {
        out = variant == 0x8009000B ? w.special : w.name;
        for (auto& v : kVariantNames) if (v.id == variant) out += std::string(" ") + v.name;
        if (upgrades > 0) out += " +" + std::to_string(upgrades);
    }
    return out;
}

static uintptr_t Singleton(sig::Id id) { return sig::At(id) ? ReadOr<uintptr_t>(sig::At(id), 0) : 0; }

// ---------------------------------------------------------------- online guard
static const char* g_reason = "waiting for the game";
const char* GuardReason() { return g_reason; }

Guard CheckGuard() {
    if (!sig::At(sig::sNetwork) || !sig::At(sig::sCoopManager) || !sig::At(sig::sPlayer) || !sig::At(sig::IsOnline) || !sig::At(sig::GetSession)) {
        g_reason = "network state could not be located, cheats stay off"; return Guard::Unknown;
    }
    uintptr_t net = 0, coop = 0;
    if (!Read(sig::At(sig::sNetwork), net) || !Read(sig::At(sig::sCoopManager), coop) || !net || !coop) {
        g_reason = "game is still starting"; return Guard::Unknown;
    }
    // Same test as the game's own function: session = [[net+7F0]+8], online when byte [session+AA88] bit 0 is set.
    uintptr_t holder = 0, session = 0; uint8_t flags = 0; int role = 0;
    if (!Read(net + 0x7F0, holder) || (holder && !Read(holder + 8, session)) || (session && !Read(session + 0xAA88, flags)) || !Read(coop + 0xF4, role)) {
        g_reason = "network state could not be read, cheats are off"; return Guard::Unknown;
    }
    if (flags & 1) { g_reason = "online session active"; return Guard::Online; }
    // Role: -1 none chosen (always so in the campaign), 0 solo, 1 host, 2 joined. Raid must be explicitly solo.
    if (role != 0 && role != -1) { g_reason = "co-op role active"; return Guard::Online; }
    // A character driven by a remote machine also means online play.
    uintptr_t list = Singleton(sig::sPlayer), node = 0, end = 0;
    if (list && Read(list + 0x30, node) && Read(list + 0x34, end))
        for (int i = 0; i < 32 && node && node != end; i++) {
            uintptr_t obj = ReadOr<uintptr_t>(node + 0x10, 0);
            if (obj && ReadOr<int>(obj + 0xE30, 0) == 3) { g_reason = "remote player present"; return Guard::Online; }
            node = ReadOr<uintptr_t>(node + 8, 0);
        }
    if (role == -1 && Mode() != 0) { g_reason = "start a solo game first"; return Guard::Unknown; }
    g_reason = "no network session"; return Guard::Offline;
}
bool WritesAllowed() { return CheckGuard() == Guard::Offline; }

// ---------------------------------------------------------------- reads
int Mode() {
    uintptr_t m = Singleton(sig::GameMode), p = m ? ReadOr<uintptr_t>(m + 0x24, 0) : 0;
    int v = p ? ReadOr<int>(p + 0x20, -1) : -1;
    return v == 0 || v == 1 ? v : -1;
}

uint32_t TypeOf(uintptr_t obj) {
    uint32_t t = ReadOr<uint32_t>(obj + 0xE28, 0);
    if (t != 0x80000000) return t;
    // Class default: the vtable's DTI getter is "mov eax, imm32 / ret"; read the immediate instead of calling it.
    uintptr_t vt = ReadOr<uintptr_t>(obj, 0), fn = vt ? ReadOr<uintptr_t>(vt + 0x10, 0) : 0;
    if (!fn || ReadOr<uint8_t>(fn, 0) != 0xB8 || ReadOr<uint8_t>(fn + 5, 0) != 0xC3) return 0;
    uintptr_t dti = ReadOr<uintptr_t>(fn + 1, 0);
    return dti ? ReadOr<uint32_t>(dti + 0x1C, 0) : 0;
}

uintptr_t FindLocalPlayer() {
    uintptr_t list = Singleton(sig::sPlayer), coop = Singleton(sig::sCoopManager);
    if (!list || !coop) return 0;
    int role = ReadOr<int>(coop + 0xF4, 0), index = role == 1 || role == 2 ? ReadOr<int>(coop + 0xF8, 0) : 0;
    uintptr_t node = ReadOr<uintptr_t>(list + 0x30, 0), end = ReadOr<uintptr_t>(list + 0x34, 0);
    for (int i = 0; i < 64 && node && node != end; i++) {
        uintptr_t obj = ReadOr<uintptr_t>(node + 0x10, 0);
        if (obj && ReadOr<int>(obj + 0xE2C, -1) == index) {
            uint32_t st = ReadOr<uint32_t>(obj + 0xC, 0) & 7;
            if (st == 1 || st == 2) return obj;
        }
        node = ReadOr<uintptr_t>(node + 8, 0);
    }
    return 0;
}

uintptr_t CurrentWeapon(uintptr_t player, int* slotOut) {
    uintptr_t pack = player ? ReadOr<uintptr_t>(player + 0xFE8, 0) : 0;
    int slot = pack ? ReadOr<int>(pack + 0xD4, -1) : -1;
    if (slotOut) *slotOut = slot;
    if (slot < 0 || slot >= 15) return 0;
    uintptr_t w = ReadOr<uintptr_t>(pack + 4 + slot * 4, 0);
    return w && (TypeOf(w) & 0xF00F0000) == 0x80050000 ? w : 0;
}

void TakeSnapshot(Snapshot& s) {
    s = {};
    s.slot = s.magazine = s.herbs = s.scanGauge = -1;
    s.mode = Mode();
    if ((s.player = FindLocalPlayer())) {
        s.playerType = TypeOf(s.player);
        s.hp = ReadOr<float>(s.player + 0xE38, 0); s.maxHp = ReadOr<float>(s.player + 0xE40, 0);
        if (uintptr_t pack = ReadOr<uintptr_t>(s.player + 0xFE8, 0)) s.herbs = ReadOr<int>(pack + 0xC8, -1);
        if ((s.weapon = CurrentWeapon(s.player, &s.slot))) {
            s.weaponType = TypeOf(s.weapon);
            s.magazine = ReadOr<int>(s.weapon + 0xF7C, -1);
            s.weaponLevel = ReadOr<int>(s.weapon + 0x111C, 0);
            s.weaponSlots = ReadOr<uint8_t>(s.weapon + 0x1289, 0);
            s.weaponVariant = ReadOr<uint32_t>(s.weapon + 0x1290, 0x80000000);
            s.weaponUpgrades = 0;
            for (int i = 0; i < 3; i++) s.weaponUpgrades += ReadOr<uint8_t>(s.weapon + 0x128B + i, 0);
            for (int i = 0; i < 6; i++) s.parts[i] = ReadOr<uint32_t>(s.weapon + 0x1294 + i * 4, 0);
        }
    }
    if (uintptr_t c = Singleton(sig::sCoopManager))
        s.raidValid = Read(c + 0xCC, s.bp) && Read(c + 0xD0, s.xp) && Read(c + 0xB4, s.level) && s.level >= 0 && s.level < 100, s.level++;
    if (uintptr_t cam = Singleton(sig::sGameCamera))
        if (uintptr_t main = ReadOr<uintptr_t>(cam + 0xCE0, 0)) s.fov = ReadOr<float>(main + 0x3C, 0);
    if (uintptr_t sc = Singleton(sig::sScanningData)) s.scanGauge = ReadOr<int>(sc + 0x74, -1);
}

// ---------------------------------------------------------------- Raid edits
static const int kMaxPoints = 9999999;
static uintptr_t RaidProfile() { return Mode() == 1 && WritesAllowed() ? Singleton(sig::sCoopManager) : 0; }
bool SetBp(int v) { uintptr_t c = RaidProfile(); return c && Write(c + 0xCC, std::clamp(v, 0, kMaxPoints)); }
bool SetXp(int v) { uintptr_t c = RaidProfile(); return c && Write(c + 0xD0, std::clamp(v, 0, kMaxPoints)); }

static int LevelLookup(uintptr_t fn, uintptr_t table, int level) {
    __try { return ((int(__fastcall*)(uintptr_t, void*, int, int))fn)(table, nullptr, level, 2); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
int XpForLevel(int level) {
    uintptr_t t = Singleton(sig::RaidTables);
    return t && sig::At(sig::LevelTableLookup) ? LevelLookup(sig::At(sig::LevelTableLookup), t + 0x674, level) : -1;
}
bool SetLevel(int level) {
    uintptr_t c = RaidProfile();
    if (!c || level < 1 || level > 50) return false;
    int xp = XpForLevel(level);
    if (xp < 0 || (level > 1 && xp == 0)) return false;   // level not in the game's table
    int adjust = ReadOr<int>(c + 0xBC, 0);
    if (level - 1 + adjust < 0) Write(c + 0xBC, 1 - level);
    return Write(c + 0xD0, xp) && Write(c + 0xB4, level - 1);
}

// Weapons without a stats block (+1204) have no level; the game's setter would corrupt their state.
bool WeaponLevelEditable(uintptr_t w) { return ReadOr<uint8_t>(w + 0x114D, 0) == 1 && ReadOr<uintptr_t>(w + 0x1204, 0) != 0; }

static WeaponEdit g_edit; static std::atomic<bool> g_editPending;
void QueueWeaponEdit(const WeaponEdit& e) { if (!g_editPending) { g_edit = e; g_editPending = true; } }

// ---------------------------------------------------------------- hooks
using FnVoid = void(__fastcall*)(uintptr_t, void*);
using FnDamage = int(__fastcall*)(uintptr_t, void*, float);
using FnInt1 = int(__fastcall*)(uintptr_t, void*, int);
using FnInt0 = int(__fastcall*)(uintptr_t, void*);
using FnFloat = float(__fastcall*)(uintptr_t, void*);
static FnVoid oCharaUpdate, oCamera, oScanner, oTimer, oResults;
static FnDamage oPlayerDamage, oCharaDamage;
static FnInt1 oAmmoCurrent, oAmmoSlot, oExpReward;
static FnInt0 oHerb;
static FnFloat oRun, oAimX, oAimZ;

static std::atomic<uintptr_t> g_player;
static std::atomic<int> g_enemies, g_enemiesShown;
static std::atomic<bool> g_inResults;
int EnemiesSeen() { return g_enemiesShown; }
static bool On(ToggleId t) {
    if (!toggles[t].on || !WritesAllowed()) return false;
    static std::atomic<bool> logged[T_COUNT];
    if (!logged[t].exchange(true)) LOGI("first use in game: %s", toggles[t].key);
    return true;
}
static bool IsEnemy(uintptr_t o) { return (TypeOf(o) & 0xF00F0000) == 0x80030000; }

static uintptr_t PartDef(uintptr_t fn, uintptr_t items, uint32_t id) {
    __try { return ((uintptr_t(__fastcall*)(uintptr_t, void*, uint32_t))fn)(items, nullptr, id); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

static bool CallSetLevel(uintptr_t fn, uintptr_t weapon, int level) {
    __try { ((void(__fastcall*)(uintptr_t, void*, int))fn)(weapon, nullptr, level); return true; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

static void LoadPartInfo() {
    static int lastMode = -2;
    int mode = Mode();
    if (mode == lastMode || !sig::At(sig::PartLookup)) return;
    uintptr_t items = Singleton(sig::sItem);
    if (!items || mode < 0) return;
    uintptr_t fallback = PartDef(sig::At(sig::PartLookup), items, 0x80072FFF);   // unknown ids return this entry
    if (!fallback) return;
    // The fallback entry is also the real entry of the first part (Damage 1) in Raid Mode.
    int n = 0;
    for (int i = 0; i < kPartCount; i++) {
        uintptr_t d = PartDef(sig::At(sig::PartLookup), items, PartId(i));
        PartInfo& p = partInfo[i];
        p.ready = d && (d != fallback || PartId(i) == 0x80070000) && Read(d + 4, p.effect) && Read(d + 0xC, p.value);
        n += p.ready;
    }
    lastMode = mode;
    LOGI("custom parts: %d of %d ids have a definition in mode %d", n, kPartCount, mode);
}

static void ApplyWeaponEdit(uintptr_t player) {
    if (!g_editPending) return;
    WeaponEdit e = g_edit;
    if (Mode() == 1 && WritesAllowed() && e.weapon && CurrentWeapon(player) == e.weapon) {
        for (int i = 0; i < 6; i++) if (e.parts[i] == 0x80000000 || PartValid(e.parts[i])) Write(e.weapon + 0x1294 + i * 4, e.parts[i]);
        Write(e.weapon + 0x1289, (uint8_t)std::clamp(e.slots, 0, 6));
        if (sig::At(sig::WeaponSetLevel) && e.level != ReadOr<int>(e.weapon + 0x111C, 0) && WeaponLevelEditable(e.weapon)) {
            // The game's own setter rebuilds damage, fire rate and capacity for the level.
            if (!CallSetLevel(sig::At(sig::WeaponSetLevel), e.weapon, std::clamp(e.level, 1, 50))) LOGW("weapon level setter failed");
        }
        LOGI("weapon edit applied: type %08X level %d slots %d", TypeOf(e.weapon), e.level, e.slots);
    } else LOGW("weapon edit dropped: weapon changed or edits not allowed");
    g_editPending = false;
}

static void PlayerTick(uintptr_t p) {
    if (g_player != p) { g_player = p; LOGI("local player %08X type %08X", (unsigned)p, TypeOf(p)); }
    g_enemiesShown = g_enemies.exchange(0);
    LoadPartInfo();
    ApplyWeaponEdit(p);
    if (On(T_God)) {
        float hp = ReadOr<float>(p + 0xE38, 0), mx = ReadOr<float>(p + 0xE40, 0);
        if (hp > 0 && std::isfinite(mx) && hp < mx) Write(p + 0xE38, mx);
    }
}

static void __fastcall hkCharaUpdate(uintptr_t self, void*) {
    uint32_t kind = TypeOf(self) & 0xF00F0000;
    if (kind == 0x80030000) {
        g_enemies++;
        // Skipping the update freezes AI and animation. Damage arrives from the collision pass, so a frozen
        // enemy can still be hit; once HP reaches zero the update runs again and it dies normally.
        if (On(T_Freeze) && ReadOr<float>(self + 0xE38, 0) > 0) return;
    } else if ((kind == 0x80010000 || kind == 0x80020000) && self == FindLocalPlayer()) PlayerTick(self);
    oCharaUpdate(self, nullptr);
}

static int __fastcall hkPlayerDamage(uintptr_t self, void*, float dmg) {
    if (dmg > 0 && self == FindLocalPlayer() && On(T_God)) dmg = 0;
    return oPlayerDamage(self, nullptr, dmg);
}
static int __fastcall hkCharaDamage(uintptr_t self, void*, float dmg) {
    if (dmg > 0 && IsEnemy(self) && On(T_OneHit)) dmg = std::max(dmg, ReadOr<float>(self + 0xE38, 0) + 1.0f);
    return oCharaDamage(self, nullptr, dmg);
}

static bool OwnPack(uintptr_t pack) { uintptr_t p = FindLocalPlayer(); return p && ReadOr<uintptr_t>(pack + 0xD0, 0) == p; }
static bool KeepAmmo(uintptr_t pack, int slot) {
    if (!toggles[T_Ammo].on && !toggles[T_Grenades].on) return false;
    if (!OwnPack(pack)) return false;
    uintptr_t item = slot >= 0 && slot < 15 ? ReadOr<uintptr_t>(pack + 4 + slot * 4, 0) : 0;
    bool grenade = item && (TypeOf(item) & 0xF00F0F00) == 0x80050900;
    return On(grenade ? T_Grenades : T_Ammo);
}
static int __fastcall hkAmmoCurrent(uintptr_t pack, void*, int n) {
    return KeepAmmo(pack, ReadOr<int>(pack + 0xD4, -1)) ? 1 : oAmmoCurrent(pack, nullptr, n);
}
static int __fastcall hkAmmoSlot(uintptr_t pack, void*, int slot) { return KeepAmmo(pack, slot) ? 1 : oAmmoSlot(pack, nullptr, slot); }
static int __fastcall hkHerb(uintptr_t pack, void*) {
    if (ReadOr<int>(pack + 0xC8, 0) > 0 && OwnPack(pack) && On(T_Herbs)) return 1;
    return oHerb(pack, nullptr);
}

static float __fastcall hkRun(uintptr_t p, void*) { float v = oRun(p, nullptr); return p == FindLocalPlayer() && On(T_Speed) ? v * cfg.runSpeed : v; }
static float __fastcall hkAimX(uintptr_t p, void*) { float v = oAimX(p, nullptr); return p == FindLocalPlayer() && On(T_AimSpeed) ? v * cfg.aimSpeed : v; }
static float __fastcall hkAimZ(uintptr_t p, void*) { float v = oAimZ(p, nullptr); return p == FindLocalPlayer() && On(T_AimSpeed) ? v * cfg.aimSpeed : v; }

// The game rewrites FOV and position on most frames but not all, so remember our own output and never stack changes.
static void AdjustCamera(uintptr_t cam) {
    static uintptr_t lastCam; static float baseFov, outFov, basePos[3], outPos[3];
    uintptr_t arr = ReadOr<uintptr_t>(cam + 0xE4, 0);
    uint32_t idx = ReadOr<uint32_t>(cam + 0xD0, ~0u), n = ReadOr<uint32_t>(cam + 0xD8, 0);
    uintptr_t active = arr && idx < n ? ReadOr<uintptr_t>(arr + idx * 4, 0) : 0;
    if (!active || ReadOr<uintptr_t>(active, 0) != sig::At(sig::TpsCameraVtable)) { lastCam = 0; return; }
    float fov, pos[3], target[3];
    if (!Read(cam + 0x3C, fov) || !Read(cam + 0x40, pos) || !Read(cam + 0x60, target)) return;
    if (cam != lastCam || fov != outFov) baseFov = fov;
    if (cam != lastCam || memcmp(pos, outPos, sizeof pos)) memcpy(basePos, pos, sizeof pos);
    float d[3] = {target[0] - basePos[0], target[1] - basePos[1], target[2] - basePos[2]};
    float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (!std::isfinite(len) || !std::isfinite(baseFov) || baseFov < 5 || baseFov > 150) { lastCam = 0; return; }
    outFov = std::clamp(baseFov + cfg.fovAdd, 10.0f, 130.0f);
    for (int i = 0; i < 3; i++) outPos[i] = basePos[i] - (len > 1 ? d[i] / len * cfg.camDist : 0);
    Write(cam + 0x3C, outFov); Write(cam + 0x40, outPos);
    lastCam = cam;
}
static void __fastcall hkCamera(uintptr_t cam, void*) {
    oCamera(cam, nullptr);
    uintptr_t mgr = Singleton(sig::sGameCamera);
    if (mgr && ReadOr<uintptr_t>(mgr + 0xCE0, 0) == cam && On(T_Camera)) AdjustCamera(cam);
}

static void __fastcall hkScanner(uintptr_t gui, void*) {
    // +28C is the time held on the current target; it is above zero only while a scan is running.
    float held = ReadOr<float>(gui + 0x28C, 0);
    if (held > 0 && On(T_Scan)) {
        Write(gui + 0x28C, 1.0e6f);
        uintptr_t sc = Singleton(sig::sScanningData);
        int gauge = sc ? ReadOr<int>(sc + 0x74, -1) : -1;
        if (gauge >= 0 && gauge < 99) Write(sc + 0x74, 99);   // the scan itself then takes it to 100
    }
    oScanner(gui, nullptr);
}

static void __fastcall hkTimer(uintptr_t gui, void*) {
    // Bit 2 of the timer's flags is the game's own "do not count down" switch.
    uint32_t f = 0; bool set = false;
    if (On(T_Timer) && Read(gui + 0x298, f) && (f & 1) && !(f & 4)) set = Write(gui + 0x298, f | 4);
    oTimer(gui, nullptr);
    if (set && Read(gui + 0x298, f)) Write(gui + 0x298, f & ~4u);
}

static int Scale(int v, float m) { return v <= 0 || m <= 1 ? v : (int)std::min((double)v * m, (double)kMaxPoints); }
static int __fastcall hkExpReward(uintptr_t self, void*, int a) {
    int v = oExpReward(self, nullptr, a);
    return g_inResults && cfg.xpMult > 1 && WritesAllowed() ? Scale(v, cfg.xpMult) : v;
}
static void __fastcall hkResults(uintptr_t self, void*) {
    uintptr_t c = Singleton(sig::sCoopManager);
    int before = c ? ReadOr<int>(c + 0xCC, 0) : 0;
    g_inResults = true; oResults(self, nullptr); g_inResults = false;
    int gain = c ? ReadOr<int>(c + 0xCC, 0) - before : 0;
    if (gain > 0) {
        LOGI("Raid results: BP +%d (x%.1f), XP x%.1f", gain, cfg.bpMult, cfg.xpMult);
        if (cfg.bpMult > 1) SetBp((int)std::min((double)before + (double)gain * cfg.bpMult, (double)kMaxPoints));
    }
}

static bool g_hooked[sig::Count];
template <class F> static void Hook(sig::Id id, F detour, F& orig) {
    uintptr_t a = sig::At(id);
    if (!a) { LOGW("hook %s skipped: signature %s", sig::table[id].name, sig::table[id].status); return; }
    MH_STATUS st = MH_CreateHook((void*)a, (void*)detour, (void**)&orig);
    if (st == MH_OK) st = MH_EnableHook((void*)a);
    g_hooked[id] = st == MH_OK;
    if (st == MH_OK) LOGI("hook %s installed", sig::table[id].name);
    else LOGE("hook %s failed: %s", sig::table[id].name, MH_StatusToString(st));
}
bool InstallHooks() {
    Hook(sig::CharaUpdate, &hkCharaUpdate, oCharaUpdate);
    Hook(sig::PlayerApplyDamage, &hkPlayerDamage, oPlayerDamage);
    Hook(sig::CharaApplyDamage, &hkCharaDamage, oCharaDamage);
    Hook(sig::ConsumeAmmoCurrent, &hkAmmoCurrent, oAmmoCurrent);
    Hook(sig::ConsumeAmmoSlot, &hkAmmoSlot, oAmmoSlot);
    Hook(sig::ConsumeHerb, &hkHerb, oHerb);
    Hook(sig::RunSpeedRate, &hkRun, oRun);
    Hook(sig::AimMoveRateX, &hkAimX, oAimX);
    Hook(sig::AimMoveRateZ, &hkAimZ, oAimZ);
    Hook(sig::CameraUpdate, &hkCamera, oCamera);
    Hook(sig::ScannerUpdate, &hkScanner, oScanner);
    Hook(sig::StageTimerUpdate, &hkTimer, oTimer);
    Hook(sig::RaidExpReward, &hkExpReward, oExpReward);
    Hook(sig::RaidResults, &hkResults, oResults);
    return g_hooked[sig::CharaUpdate];
}
bool HookOk(int t) {
    using namespace sig;
    switch (t) {
    case T_God: return g_hooked[PlayerApplyDamage] && g_hooked[CharaUpdate];
    case T_Ammo: case T_Grenades: return g_hooked[ConsumeAmmoCurrent] && g_hooked[ConsumeAmmoSlot];
    case T_Herbs: return g_hooked[ConsumeHerb];
    case T_OneHit: return g_hooked[CharaApplyDamage];
    case T_Speed: return g_hooked[RunSpeedRate];
    case T_AimSpeed: return g_hooked[AimMoveRateX] && g_hooked[AimMoveRateZ];
    case T_Scan: return g_hooked[ScannerUpdate] && At(sScanningData);
    case T_Timer: return g_hooked[StageTimerUpdate];
    case T_Freeze: return g_hooked[CharaUpdate];
    case T_Camera: return g_hooked[CameraUpdate] && At(TpsCameraVtable) && At(sGameCamera);
    }
    return false;
}
bool RewardHooksOk() { return g_hooked[sig::RaidResults] && g_hooked[sig::RaidExpReward]; }
bool PartEditOk() { return g_hooked[sig::CharaUpdate] && sig::At(sig::PartLookup) && sig::At(sig::sItem); }
}
