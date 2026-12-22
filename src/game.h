#pragma once
#include <string>
#include "common.h"
// Reads and edits of game state.
namespace game {
enum class Guard { Unknown, Offline, Online };
Guard CheckGuard();              // evaluated fresh from the game's own session state
bool WritesAllowed();            // true only when CheckGuard() says Offline
const char* GuardReason();

int Mode();                      // -1 unknown, 0 campaign, 1 Raid
uint32_t TypeOf(uintptr_t obj);  // 0x8001xxxx player, 0x8003xxxx enemy, 0x8005xxxx weapon ...
uintptr_t FindLocalPlayer();
uintptr_t CurrentWeapon(uintptr_t player, int* slot = nullptr);

struct Snapshot {
    uintptr_t player, weapon; uint32_t playerType, weaponType;
    float hp, maxHp; int slot, magazine, herbs, mode;
    bool raidValid; int bp, xp, level; float fov; int scanGauge;
    int weaponLevel, weaponSlots, weaponUpgrades; uint32_t weaponVariant; uint32_t parts[6];
};
void TakeSnapshot(Snapshot& s);

bool SetBp(int value);
bool SetLevel(int level);        // also sets matching XP from the game's level table
bool SetXp(int value);
int XpForLevel(int level);

// Weapon edits are queued here and applied by the game thread.
struct WeaponEdit { uintptr_t weapon; int level, slots; uint32_t parts[6]; };
bool WeaponLevelEditable(uintptr_t weapon);
void QueueWeaponEdit(const WeaponEdit& e);

bool InstallHooks();
bool HookOk(int toggleId);       // whether the hook(s) behind a toggle are installed
bool RewardHooksOk();
bool PartEditOk();
int EnemiesSeen();
bool PartValid(uint32_t id);     // id is in the executable's part list
extern const int kPartCount;
uint32_t PartId(int i);
const char* PartName(uint32_t id);   // null when unknown
std::string WeaponDisplayName(uint32_t type, uint32_t variant, int upgrades);   // empty when unknown
struct PartInfo { bool ready; int effect[2]; float value[2]; };
extern PartInfo partInfo[];
}
