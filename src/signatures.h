#pragma once
#include "common.h"
// One entry per signature; 0 when it could not be resolved (the feature is then disabled).
namespace sig {
enum Id {
#define SIG_FUNC(n, p, a) n,
#define SIG_GLOBAL(n, p, o, a) n,
#define SIG_CALL(n, p, o, a) n,
#include "signatures.inc"
#undef SIG_FUNC
#undef SIG_GLOBAL
#undef SIG_CALL
    Count
};
struct Entry { const char* name; uintptr_t addr; uintptr_t expected; bool foreignHook; const char* status; };
extern Entry table[Count];
extern bool exactBuild;
inline uintptr_t At(Id i) { return table[i].addr; }
// file: the executable on disk (scanned instead of memory, so other mods' hooks can't hide a match).
bool ResolveAll(uintptr_t moduleBase, const wchar_t* file);
}
