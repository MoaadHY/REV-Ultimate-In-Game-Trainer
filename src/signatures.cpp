#include "signatures.h"
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <vector>

namespace sig {
enum Kind { Func, Global, Call };
struct Def { const char* pat; int off; Kind kind; };
static const Def defs[] = {
#define SIG_FUNC(n, p, a) {p, 0, Func},
#define SIG_GLOBAL(n, p, o, a) {p, o, Global},
#define SIG_CALL(n, p, o, a) {p, o, Call},
#include "signatures.inc"
#undef SIG_FUNC
#undef SIG_GLOBAL
#undef SIG_CALL
};
Entry table[Count] = {
#define SIG_FUNC(n, p, a) {#n, 0, a, false, "not scanned"},
#define SIG_GLOBAL(n, p, o, a) {#n, 0, a, false, "not scanned"},
#define SIG_CALL(n, p, o, a) {#n, 0, a, false, "not scanned"},
#include "signatures.inc"
#undef SIG_FUNC
#undef SIG_GLOBAL
#undef SIG_CALL
};
bool exactBuild = false;

static std::vector<int> Parse(const char* s) {
    std::vector<int> v;
    while (*s) {
        if (*s == ' ') { s++; continue; }
        if (*s == '?') { v.push_back(-1); s += 2; continue; }
        v.push_back((int)strtoul(s, nullptr, 16)); s += 2;
    }
    return v;
}

static bool Match(const uint8_t* p, const std::vector<int>& pat, size_t from = 0) {
    for (size_t i = from; i < pat.size(); i++) if (pat[i] >= 0 && p[i] != pat[i]) return false;
    return true;
}

bool ResolveAll(uintptr_t base, const wchar_t* file) {
    HANDLE h = CreateFileW(file, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    if (h == INVALID_HANDLE_VALUE) { LOGE("cannot open the game executable (error %lu)", GetLastError()); return false; }
    std::vector<uint8_t> f(GetFileSize(h, nullptr));
    DWORD got = 0;
    bool ok = !f.empty() && ReadFile(h, f.data(), (DWORD)f.size(), &got, nullptr) && got == f.size();
    CloseHandle(h);
    if (!ok || f.size() < 0x1000) { LOGE("cannot read the game executable"); return false; }

    auto dos = (IMAGE_DOS_HEADER*)f.data();
    if (dos->e_magic != IMAGE_DOS_SIGNATURE || (size_t)dos->e_lfanew + sizeof(IMAGE_NT_HEADERS32) > f.size()) return false;
    auto nt = (IMAGE_NT_HEADERS32*)(f.data() + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE || nt->FileHeader.Machine != IMAGE_FILE_MACHINE_I386) return false;
    const uint32_t imageSize = nt->OptionalHeader.SizeOfImage;
    const uintptr_t delta = base - nt->OptionalHeader.ImageBase;
    exactBuild = nt->FileHeader.TimeDateStamp == 0x65A78E7E && imageSize == 0xE1A000;
    LOGI("game build: timestamp %08lX, image size %X -> %s", nt->FileHeader.TimeDateStamp, imageSize,
         exactBuild ? "verified Steam build" : "UNKNOWN build, relying on signatures only");

    auto sec = IMAGE_FIRST_SECTION(nt);
    const uint32_t tRva = sec->VirtualAddress, tSize = std::min(sec->SizeOfRawData, sec->Misc.VirtualSize);
    if ((size_t)sec->PointerToRawData + tSize > f.size()) return false;
    const uint8_t* text = f.data() + sec->PointerToRawData;

    int good = 0;
    for (int i = 0; i < Count; i++) {
        Entry& e = table[i];
        const Def& d = defs[i];
        auto pat = Parse(d.pat);
        const uint8_t* hit = nullptr; int hits = 0;
        for (const uint8_t* p = text, *end = text + tSize - pat.size(); p < end && hits < 2;) {
            if (pat[0] >= 0) { p = (const uint8_t*)memchr(p, pat[0], end - p); if (!p) break; }
            if (Match(p, pat)) { hit = p; hits++; }
            p++;
        }
        if (hits != 1) { e.status = hits ? "ambiguous" : "not found"; LOGE("signature %-20s %s", e.name, e.status); continue; }
        const uint32_t rva = tRva + (uint32_t)(hit - text);
        uintptr_t addr = base + rva;
        // The running code must still be the same, apart from a jump another mod may have put at its start.
        std::vector<uint8_t> live(pat.size());
        if (!SafeCopy(live.data(), (void*)addr, live.size()) || !Match(live.data(), pat, d.kind == Func ? 5 : 0)) {
            e.status = "changed in memory"; LOGE("signature %-20s %s", e.name, e.status); continue;
        }
        if (d.kind == Func) e.foreignHook = !Match(live.data(), pat);
        if (d.kind == Global) { uint32_t v; memcpy(&v, hit + d.off, 4); addr = v + delta; }
        if (d.kind == Call) { int32_t r; memcpy(&r, hit + d.off, 4); addr = addr + d.off + 4 + r; }
        const bool inside = d.kind == Global ? (addr > base && addr < base + imageSize)
                                             : (addr >= base + tRva && addr < base + tRva + tSize);
        if (!inside) { e.status = "out of bounds"; LOGE("signature %-20s %s", e.name, e.status); continue; }
        e.addr = addr; e.status = e.foreignHook ? "ok (also hooked by another mod)" : "ok"; good++;
        LOGI("signature %-20s %08X %s%s", e.name, (unsigned)addr, e.status,
             exactBuild && addr != e.expected + delta ? " (MOVED from documented address)" : "");
    }
    LOGI("signatures: %d of %d resolved", good, (int)Count);
    return true;
}
}
