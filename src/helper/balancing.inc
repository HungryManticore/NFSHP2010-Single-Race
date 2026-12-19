// ===================================================================== balancing values in the ini (16.8)
// The difficulty presets' BALANCINGDATA records are shown in the ini as their values, not ids (user request
// 2026-11-29). Per mode / difficulty section the record ids are fixed (the presets' defaults, kept as containers);
// the ini holds every field ([Difficulty.<mode>.<D>] Racers.* / Shortcuts.* / Cops.*; per-slot lists = AI cars in
// grid order, 1 value = all). Defaults: BalancingDefaults.h (generated from BALANCINGDATA v1).
// Applied in memory: when the race script's IsRaceBalancingManagerReady first returns true in a Single Race event,
// the loaded records are found (the balancing manager M = R+0xE98F0 keeps pointers at +0x7C..+0xA0 after loading;
// fallback: a memory scan for the instance header) and the values written. Every header and entry type is checked
// first. The original values are saved and restored at the next non-Single-Race event, so career events never see
// them.
#include "BalancingDefaults.h"
#include <map>

enum BalKind { kKRacer, kKProfile, kKShortcut, kKCop, kKHpCop, kBalKindCount };
struct BalField { const char* name; uint8_t off; char type; };
struct BalKindDesc { uint32_t recHash, entryHash; int slotsOff; int nTop; BalField top[2]; int nEnt; BalField ent[8]; const char* prefix; };
static const BalKindDesc kBalKinds[kBalKindCount] = {
    {0xDDE4138D, 0x9C79B668, 8, 2, {{"Unknown_63ad8760", 0, 'f'}, {"Unknown_5c4d040f", 4, 'f'}}, 8,
     {{"AheadDistance", 0x00, 'f'}, {"BehindDistance", 0x04, 'f'}, {"Unknown_b11db112", 0x08, 'f'}, {"EndSpeedValueAhead", 0x0C, 'f'},
      {"EndSpeedValueBehind", 0x10, 'f'}, {"Unknown_871a887d", 0x14, 'f'}, {"StartSpeedValueAhead", 0x18, 'f'}, {"StartSpeedValueBehind", 0x1C, 'f'}},
     "Racers"},
    {0xEA1D92BA, 0, -1, 2, {{"MaxSpeed", 0, 'f'}, {"MinSpeed", 4, 'f'}}, 0, {}, "Racers"},
    {0x2AFD918D, 0xC291F65C, 0, 0, {}, 2, {{"MinTime", 0, 'f'}, {"TakingPercentage", 4, 'f'}}, "Shortcuts"},
    {0xB5E6B6F1, 0x4E5ADE66, 0, 0, {}, 5,
     {{"AggressionDelay", 0x00, 'f'}, {"Unknown_4efc142b", 0x04, 'f'}, {"Unknown_ce85c0ee", 0x08, 'f'}, {"Unknown_60f63364", 0x0C, 'f'},
      {"UseShortcuts", 0x10, 'b'}},
     "Cops"},
    {0x2AFD918D, 0x8F7D97D5, 0, 0, {}, 7,
     {{"Unknown_ceeeb89f", 0x00, 'i'}, {"AggressionDelay", 0x04, 'f'}, {"Unknown_806a918b", 0x08, 'f'}, {"Unknown_35c78063", 0x0C, 'f'},
      {"Unknown_60f63364", 0x10, 'f'}, {"WeaponAvoidancePercentage", 0x14, 'f'}, {"Aggressive", 0x18, 'b'}},
     "Racers"},
};
enum BalRole { kRoleRace, kRoleProfile, kRoleShortcuts, kRoleCops, kRoleHpCops, kBalRoleCount };
static const char* kBalRoleNames[kBalRoleCount] = {"racer balancing", "racer speed profile", "shortcuts", "cops", "cop-HP racers"};
struct BalValues { bool used; uint32_t id; int kind, slots; float top[2]; float ent[7][8]; };
static BalValues g_bal[3][kDifficultyCount][kBalRoleCount];  // [Race / HotPursuit / CopHotPursuit][difficulty][role]

static const BalRecDefault* FindBalDefault(uint32_t id) {
    for (const auto& r : kBalDefaults) if (r.id == id) return &r;
    return nullptr;
}

// 16.22 (port of NFSHPR helper 61, claude/single-race-cop-tuning.md): racer Hot Pursuit cop defaults tuned from
// tester feedback, in place of the career records' values: AggressionDelay (s), Unknown_4efc142b (aim / ramming
// accuracy; near 0 is best), Unknown_ce85c0ee (how fast a cop may close in; low = a "dead zone" around the player),
// Unknown_60f63364 (how soon cops start pressing and ramming; low = they pace alongside). Same values as NFSHPR, all
// within the career records' ranges. UseShortcuts stays the record's.
static const float kTunedCops[kDifficultyCount][4][7] = {
    {{2.5f, 2.5f, 2.5f, 2.5f, 2.5f, 2.5f, 2.5f},
     {40, 40, 30, 30, 40, 40, 40},
     {200, 200, 200, 200, 200, 200, 200},
     {35, 35, 40, 40, 35, 35, 35}},
    {{2, 2, 1.5f, 1.5f, 2, 2, 2},
     {20, 20, 10, 10, 20, 20, 20},
     {230, 230, 230, 250, 230, 230, 230},
     {45, 45, 45, 55, 45, 45, 45}},
    {{1.5f, 1.5f, 1.5f, 1.5f, 1.5f, 1.5f, 1.5f},
     {10, 10, 0, 0, 10, 10, 10},
     {250, 250, 270, 270, 270, 250, 250},
     {50, 50, 55, 55, 50, 50, 50}},
};

// 16.22: the tuned cop defaults replace the record values in an ini, once ([Updates] CopTuning1622=1), but only keys
// that still hold the old (record) values; a key the player changed stays.
static void MigrateCopTuning(const uint32_t* copIds) {
    if (GetPrivateProfileIntA("Updates", "CopTuning1622", 0, g_ini)) return;
    int changed = 0;
    const BalKindDesc& k = kBalKinds[kKCop];
    for (int d = 0; d < kDifficultyCount; ++d) {
        const BalRecDefault* r = FindBalDefault(copIds[d]);
        if (!r || r->slots <= 0) continue;
        char sec[64], key[80];
        snprintf(sec, sizeof sec, "Difficulty.HotPursuit.%s", kDifficultyNames[d]);
        for (int f = 0; f < 4; ++f) {
            snprintf(key, sizeof key, "%s.%s", k.prefix, k.ent[f].name);
            std::string s = IniString(sec, key, "\x01");
            if (s == "\x01") continue;  // no key: it gets the new default anyway
            float x[8];
            if (ParseF(s, x[0])) { for (int i = 1; i < r->slots; ++i) x[i] = x[0]; }
            else if (!ParseList(s, x, r->slots)) continue;
            bool old = true;
            for (int i = 0; i < r->slots && old; ++i) old = std::fabs(x[i] - r->entry[i][f]) < 0.001f;
            if (!old) continue;
            std::string nv = FmtList(kTunedCops[d][f], r->slots);
            WritePrivateProfileStringA(sec, key, nv.c_str(), g_ini);
            Log("ini: [%s] %s %s (the old default) -> %s", sec, key, s.c_str(), nv.c_str());
            ++changed;
        }
    }
    WritePrivateProfileStringA("Updates", "CopTuning1622", "1", g_ini);
    Log("ini: tuned cop defaults (helper 16.22): %d key(s) updated", changed);
}

// ini: one section's balancing keys; returns values changed, counts bad ones. tuned: 16.22 cop defaults (4 fields)
static int LoadBalancingSection(const char* sec, BalValues& v, uint32_t id, int& bad, const float (*tuned)[7] = nullptr) {
    v.used = false;
    if (!id) return 0;
    const BalRecDefault* d = FindBalDefault(id);
    if (!d) { Log("balancing: record %u has no built-in values - not configurable", id); return 0; }
    v.used = true;
    v.id = id;
    v.kind = d->kind;
    v.slots = d->slots;
    memcpy(v.top, d->top, sizeof v.top);
    memcpy(v.ent, d->entry, sizeof v.ent);
    if (tuned && d->kind == kKCop)
        for (int f = 0; f < 4; ++f)
            for (int i = 0; i < v.slots && i < 7; ++i) v.ent[i][f] = tuned[f][i];
    const BalKindDesc& k = kBalKinds[d->kind];
    int changed = 0;
    char key[80];
    for (int t = 0; t < k.nTop; ++t) {
        snprintf(key, sizeof key, "%s.%s", k.prefix, k.top[t].name);
        EnsureKey(sec, key, FmtF(v.top[t]).c_str());
        std::string s = IniString(sec, key, "");
        float x;
        if (!ParseF(s, x)) { Log("ini [%s] %s=%s is not a number - %g used", sec, key, s.c_str(), v.top[t]); ++bad; continue; }
        if (x != v.top[t]) ++changed;
        v.top[t] = x;
    }
    for (int f = 0; f < k.nEnt && v.slots > 0; ++f) {
        snprintf(key, sizeof key, "%s.%s", k.prefix, k.ent[f].name);
        float cur[7];
        for (int i = 0; i < v.slots; ++i) cur[i] = v.ent[i][f];
        EnsureKey(sec, key, FmtList(cur, v.slots).c_str());
        std::string s = IniString(sec, key, "");
        float x[8];
        if (ParseF(s, x[0])) { for (int i = 1; i < v.slots; ++i) x[i] = x[0]; }
        else if (!ParseList(s, x, v.slots)) {
            Log("ini [%s] %s=%s needs 1 or %d numbers - defaults used", sec, key, s.c_str(), v.slots);
            ++bad;
            continue;
        }
        for (int i = 0; i < v.slots; ++i) {
            if (k.ent[f].type != 'f') x[i] = (float)(int)(x[i] + 0.5f);  // whole numbers for int / on-off fields
            if (k.ent[f].type == 'b' && x[i] > 1) x[i] = 1;
            if (x[i] != v.ent[i][f]) ++changed;
            v.ent[i][f] = x[i];
        }
    }
    return changed;
}

// ---- in memory
template <class T> static bool BRd(uint32_t a, T& v) {
    SIZE_T got = 0;
    return a >= 0x10000 && ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(uintptr_t)a, &v, sizeof v, &got) && got == sizeof v;
}
static bool BWr(uint32_t a, const void* p, size_t n) {
    SIZE_T got = 0;
    return a >= 0x10000 && WriteProcessMemory(GetCurrentProcess(), (LPVOID)(uintptr_t)a, p, n, &got) && got == n;
}
static bool IsBalRecord(uint32_t P, uint32_t hash, uint32_t id) {
    uint32_t h[3];
    SIZE_T n = 0;
    return P >= 0x10000 && ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(uintptr_t)(P + 8), h, 12, &n) && n == 12 &&
           h[0] == P + 0x20 && h[1] == hash && h[2] == id;
}
static uint32_t ScanBalRecord(uint32_t hash, uint32_t id) {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    uint8_t* a = (uint8_t*)si.lpMinimumApplicationAddress;
    static uint8_t buf[1 << 20];
    while (a < (uint8_t*)si.lpMaximumApplicationAddress) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(a, &mi, sizeof mi)) break;
        uint8_t* next = (uint8_t*)mi.BaseAddress + mi.RegionSize;
        if (mi.State == MEM_COMMIT && (mi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY)) && !(mi.Protect & PAGE_GUARD) && mi.Type == MEM_PRIVATE) {
            for (uint8_t* p = (uint8_t*)mi.BaseAddress; p < next; p += sizeof buf - 16) {
                size_t len = (size_t)(next - p) < sizeof buf ? (size_t)(next - p) : sizeof buf;
                SIZE_T got = 0;
                if (!ReadProcessMemory(GetCurrentProcess(), p, buf, len, &got) || got < 12) continue;
                for (size_t i = 0; i + 8 <= got; i += 4)
                    if (*(uint32_t*)(buf + i) == hash && *(uint32_t*)(buf + i + 4) == id) {
                        uint32_t P = (uint32_t)(p + i) - 0xC;
                        if (IsBalRecord(P, hash, id)) return P;
                    }
                if (len < sizeof buf) break;
            }
        }
        a = next;
    }
    return 0;
}
static uint32_t FindBalRecord(uint32_t R, uint32_t hash, uint32_t id, const char** how) {
    uint32_t M = R + 0xE98F0;
    for (uint32_t o = 0x7C; o <= 0xA0; o += 4) {
        uint32_t v;
        if (!BRd(M + o, v) || !v) continue;
        if (IsBalRecord(v, hash, id)) { *how = "manager"; return v; }
        if (IsBalRecord(v - 0x20, hash, id)) { *how = "manager (data)"; return v - 0x20; }
    }
    *how = "memory scan";
    return ScanBalRecord(hash, id);
}

struct SavedBal { uint32_t rec, hash, id, addr; uint8_t size; uint8_t bytes[4]; };
static std::vector<SavedBal> g_balSaved;
static void SaveAndWrite(uint32_t rec, uint32_t hash, uint32_t id, uint32_t addr, const void* p, uint8_t size) {
    bool have = false;
    for (const auto& s : g_balSaved) if (s.addr == addr && s.rec == rec) { have = true; break; }
    if (!have) {
        SavedBal s = {rec, hash, id, addr, size, {}};
        SIZE_T got = 0;
        if (ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(uintptr_t)addr, s.bytes, size, &got) && got == size) g_balSaved.push_back(s);
    }
    BWr(addr, p, size);
}

// returns the number of values written
static int WriteBalValues(uint32_t P, const BalValues& v) {
    const BalKindDesc& k = kBalKinds[v.kind];
    uint32_t D = P + 0x20;
    int n = 0;
    for (int t = 0; t < k.nTop; ++t) { SaveAndWrite(P, k.recHash, v.id, D + k.top[t].off, &v.top[t], 4); ++n; }
    if (k.slotsOff < 0) return n;
    for (int i = 0; i < v.slots; ++i) {
        uint32_t sub = 0, sh = 0, sd = 0;
        if (!BRd(D + k.slotsOff + 4 * i, sub) || !BRd(sub + 0xC, sh) || !BRd(sub + 8, sd) || sh != k.entryHash || sd != sub + 0x20) {
            Log("balancing: record %u slot %d is not a %08X entry - left as it is", v.id, i + 1, k.entryHash);
            continue;
        }
        for (int f = 0; f < k.nEnt; ++f) {
            float x = v.ent[i][f];
            uint32_t a = sd + k.ent[f].off;
            if (k.ent[f].type == 'f') SaveAndWrite(P, k.recHash, v.id, a, &x, 4);
            else if (k.ent[f].type == 'i') { int32_t iv = (int32_t)x; SaveAndWrite(P, k.recHash, v.id, a, &iv, 4); }
            else { uint8_t bv = x != 0; SaveAndWrite(P, k.recHash, v.id, a, &bv, 1); }
            ++n;
        }
    }
    return n;
}

static volatile LONG g_balPendingMode = -1, g_balPendingDiff = -1;
static const char* kBalModeNames[3] = {"Race", "Hot Pursuit", "Cop Hot Pursuit"};
static void ApplyBalancing() {
    int m = g_balPendingMode, df = g_balPendingDiff;
    if (m < 0 || m > 2 || df < 0 || df >= kDifficultyCount) return;
    uint32_t R = *(uint32_t*)0xE2E66C;
    if (!R) return;
    DWORD t0 = GetTickCount();
    for (int r = 0; r < kBalRoleCount; ++r) {
        const BalValues& v = g_bal[m][df][r];
        if (!v.used) continue;
        const char* how = "";
        uint32_t P = FindBalRecord(R, kBalKinds[v.kind].recHash, v.id, &how);
        if (!P) { Log("balancing: %s %s - %s record %u not found in memory, ini values not applied", kBalModeNames[m], kDifficultyNames[df], kBalRoleNames[r], v.id); continue; }
        int n = WriteBalValues(P, v);
        Log("balancing: %s %s - %s record %u at %08X (%s): %d values from the ini written", kBalModeNames[m], kDifficultyNames[df],
            kBalRoleNames[r], v.id, P, how, n);
    }
    Log("balancing: applied in %lu ms", GetTickCount() - t0);
}
static void RestoreBalancing() {
    if (g_balSaved.empty()) return;
    int ok = 0, gone = 0;
    for (const auto& s : g_balSaved) {
        if (IsBalRecord(s.rec, s.hash, s.id) && BWr(s.addr, s.bytes, s.size)) ++ok; else ++gone;
    }
    Log("balancing: original values restored for the non-Single-Race event (%d values, %d already unloaded)", ok, gone);
    g_balSaved.clear();
}

// IsRaceBalancingManagerReady (the race script waits on it after SetupRaceBalancing): the first true in a Single Race
// event writes the ini values into the just-loaded records, before the race starts.
static lua_CFunction g_origIsBalReady;
static int __cdecl Hook_IsBalReady(lua_State* L) {
    int n = g_origIsBalReady(L);
    if (g_balPendingMode >= 0 && n >= 1 && lua_type(L, -1) == 1 /* boolean */) {
        uint32_t R = *(uint32_t*)0xE2E66C;
        if (R && *(int*)(R + 0xE99A8) == 3) {
            ApplyBalancing();
            g_balPendingMode = -1;
        }
    }
    return n;
}
