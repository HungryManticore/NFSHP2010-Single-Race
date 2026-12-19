// ===================================================================== safe cop respawn (16.9)
// The wreck respawn 0x57A880 puts the cop on the race line ~250 m ahead (helper 16.6: ahead of the player) with no
// collision check, so cops can appear on guard rails or inside tunnel walls (claude/single-race-cop-spawns.md).
// Its only placement is `call 0x598770` (the vehicle teleport) at 0x57AC21, followed by `mov al,1` (success). The
// function's failure exit 0x57AC2F returns 0 with nothing changed, and the per-cop state machine (0x57B280) simply
// calls 0x57A880 again on the next frame.
// 16.9: that call goes to SafeRespawnPlace and the `mov al,1` becomes two NOPs, so 0x57A880 returns what
// SafeRespawnPlace returns. The spot is checked against the game's own collision (SEACREST\TRK_UNIT*_GR.BNDL,
// PolygonSoupList - the same data and checks as the Cop Spawn Map tool, world.cpp):
//   ground under the whole car (no drop / edge), not water, no wall / rail / rock / post overlapping the car or
//   closer than 0.3 m (in the band 0.25-2 m above the ground, so kerbs don't count). A roof overhead (tunnel,
//   bridge) is allowed: tunnel walls are caught by the clearance check.
// If the spot fails, sideways shifts of up to 3 m are tried; if none passes, the placement is refused and the game
// tries again on later frames (by then the player - and the spot 250 m ahead of him - has moved on). After
// [HotPursuit] SafeCopRespawnMaxWait seconds of refusals (default 20) the cop is placed where the game wanted, as
// before. On in Single Race racer Hot Pursuit; [HotPursuit] SafeCopRespawn=0 turns it off.
// Collision is read on demand: an index of every unit's bounds (only each PolygonSoupList's 48-byte header is
// inflated) is built at the first Single Race Hot Pursuit, and the units around a spot are loaded when needed
// (about 0.3-0.7 MB each, cached; the game is a 32-bit process, so the whole map isn't kept in memory).
#include "world.h"
#include <zlib.h>

extern "C" volatile int g_safeRespawn;
volatile int g_safeRespawn;
static DWORD g_srMaxWaitMs = 20000;

namespace saferesp {

static bool g_watchdog;
struct UnitInfo { std::string path; float mn[2], mx[2]; };
static std::vector<UnitInfo> g_units;
static bool g_indexTried = false, g_indexOk = false;

struct CachedUnit { int unit; std::vector<uint8_t> psl; DWORD used; };
static std::vector<CachedUnit> g_cache;            // decompressed PolygonSoupLists, up to kCacheMax
static const size_t kCacheMax = 12;
static mt::World* g_world = nullptr;               // the units of the last query, combined
static std::vector<int> g_worldUnits;

struct CopWait { DWORD first, last; int tries; char why[64]; };
static CopWait g_wait[8];

static uint32_t Rd32(const uint8_t* p) { uint32_t v; memcpy(&v, p, 4); return v; }

// Reads the PolygonSoupList (type 0x60) entry of a TRK_UNIT bundle; headerOnly = inflate just the first 0x30 bytes.
static bool ReadPsl(const std::string& path, bool headerOnly, std::vector<uint8_t>& out) {
    FILE* f = fopen(path.c_str(), "rb");
    if (!f) return false;
    bool ok = false;
    uint8_t h[0x30];
    if (fread(h, 1, sizeof h, f) == sizeof h && !memcmp(h, "bnd2", 4)) {
        uint32_t cnt = Rd32(h + 0x10), eoff = Rd32(h + 0x14), blk0 = Rd32(h + 0x18), flags = Rd32(h + 0x28);
        std::vector<uint8_t> ents((size_t)cnt * 0x50);
        if (cnt && cnt < 100000 && !fseek(f, (long)eoff, SEEK_SET) && fread(ents.data(), 1, ents.size(), f) == ents.size()) {
            for (uint32_t i = 0; i < cnt; ++i) {
                const uint8_t* e = &ents[(size_t)i * 0x50];
                if (Rd32(e + 0x44) != 0x60) continue;
                uint32_t usz = Rd32(e + 0x10) & 0x0FFFFFFF, dsz = Rd32(e + 0x20), off = Rd32(e + 0x30);
                if (!usz || usz > (64u << 20)) break;
                bool z = (flags & 1) != 0;
                uint32_t want = headerOnly ? std::min<uint32_t>(0x30, usz) : usz;
                uint32_t readN = z ? (headerOnly ? std::min<uint32_t>(dsz, 4096) : dsz) : want;
                std::vector<uint8_t> raw(readN);
                if (fseek(f, (long)(blk0 + off), SEEK_SET) || fread(raw.data(), 1, raw.size(), f) != raw.size()) break;
                if (!z) { out.swap(raw); ok = true; break; }
                out.assign(want, 0);
                z_stream zs;
                memset(&zs, 0, sizeof zs);
                if (inflateInit(&zs) != Z_OK) break;
                zs.next_in = raw.data(); zs.avail_in = (uInt)raw.size();
                zs.next_out = out.data(); zs.avail_out = (uInt)out.size();
                int r = inflate(&zs, headerOnly ? Z_SYNC_FLUSH : Z_FINISH);
                inflateEnd(&zs);
                ok = zs.avail_out == 0 || r == Z_STREAM_END;
                break;
            }
        }
    }
    fclose(f);
    return ok;
}

static void BuildIndex() {
    if (g_indexTried) return;
    g_indexTried = true;
    DWORD t0 = GetTickCount();
    char exe[MAX_PATH];
    GetModuleFileNameA(nullptr, exe, MAX_PATH);
    if (char* s = strrchr(exe, '\\')) s[1] = 0;
    std::string game = exe;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA((game + "SEACREST\\TRK_UNIT*_GR.BNDL").c_str(), &fd);
    if (h == INVALID_HANDLE_VALUE) { Log("safe cop respawn: no SEACREST\\TRK_UNIT*_GR.BNDL found in %s - off", game.c_str()); return; }
    std::vector<std::string> names;
    do names.push_back(fd.cFileName); while (FindNextFileA(h, &fd));
    FindClose(h);
    int bad = 0;
    for (auto& n : names) {
        std::string upd = game + "update\\SEACREST\\" + n, base = game + "SEACREST\\" + n;
        std::string path = GetFileAttributesA(upd.c_str()) != INVALID_FILE_ATTRIBUTES ? upd : base;
        std::vector<uint8_t> hdr;
        if (!ReadPsl(path, true, hdr) || hdr.size() < 0x20) { ++bad; continue; }
        float mn[3], mx[3];
        memcpy(mn, &hdr[0], 12);
        memcpy(mx, &hdr[0x10], 12);
        UnitInfo u;
        u.path = path;
        u.mn[0] = mn[0]; u.mn[1] = mn[2]; u.mx[0] = mx[0]; u.mx[1] = mx[2];
        g_units.push_back(u);
    }
    g_indexOk = !g_units.empty();
    Log("safe cop respawn: collision index of %d map units (%d unreadable) built in %lu ms", (int)g_units.size(), bad,
        (unsigned long)(GetTickCount() - t0));
}

// Makes g_world hold every unit overlapping the rectangle; false if there is none.
static bool WorldFor(float x0, float z0, float x1, float z1) {
    std::vector<int> need;
    for (int i = 0; i < (int)g_units.size(); ++i) {
        const UnitInfo& u = g_units[i];
        if (u.mx[0] >= x0 && u.mn[0] <= x1 && u.mx[1] >= z0 && u.mn[1] <= z1) need.push_back(i);
    }
    if (need.empty()) return false;
    if (g_world && need == g_worldUnits) return true;
    DWORD t0 = GetTickCount();
    std::vector<const CachedUnit*> parts;
    for (int i : need) {
        CachedUnit* c = nullptr;
        for (auto& k : g_cache) if (k.unit == i) c = &k;
        if (!c) {
            CachedUnit n;
            n.unit = i;
            if (!ReadPsl(g_units[i].path, false, n.psl)) { Log("safe cop respawn: cannot read %s", g_units[i].path.c_str()); continue; }
            if (g_cache.size() >= kCacheMax) {
                size_t old = 0;
                for (size_t k = 1; k < g_cache.size(); ++k) if (g_cache[k].used < g_cache[old].used) old = k;
                g_cache.erase(g_cache.begin() + old);
            }
            g_cache.push_back(std::move(n));
            c = &g_cache.back();
        }
        c->used = GetTickCount();
    }
    for (int i : need)
        for (auto& k : g_cache) if (k.unit == i) parts.push_back(&k);
    delete g_world;
    g_world = new mt::World();
    std::string err;
    for (const CachedUnit* c : parts) g_world->addPsl(c->psl.data(), c->psl.size(), g_units[c->unit].path, err);
    if (g_world->tris.empty()) { delete g_world; g_world = nullptr; g_worldUnits.clear(); return false; }
    g_world->buildGrid();
    g_worldUnits = need;
    DWORD ms = GetTickCount() - t0;
    if (ms > 30) Log("safe cop respawn: collision for %d map unit(s) loaded in %lu ms", (int)parts.size(), (unsigned long)ms);
    return true;
}

// 16.12: another competitor's car within 8 m of (x, z) (and 4 m in height) - in the 16.11 test two respawning cops
// were placed on the same race line point 4 s apart, one on top of the other.
static int g_occSelf = -1;  // the competitor being placed (not counted)
static bool Occupied(float x, float y, float z, int& who) {
    uint32_t R = cops::RdU(cops::kRootPtr);
    if (!R) return false;
    for (int c = 0; c < 8; ++c) {
        if (c == g_occSelf) continue;
        cops::Comp k;
        if (!cops::ReadComp(R, c, k) || !k.posOk || !k.active || k.wrecked) continue;
        float dx = k.x - x, dz = k.z - z;
        if (dx * dx + dz * dz < 8.f * 8.f && std::fabs(k.y - y) < 4.f) { who = c; return true; }
    }
    return false;
}

// Checks the car at (x, y, z) facing (dx, dz). gy = the ground height used.
static bool SpotClear(float x, float y, float z, float dx, float dz, float& gy, char* why, size_t whyN, float minClear = 0.3f) {
    int who;
    if (g_occSelf >= 0 && Occupied(x, y, z, who)) { snprintf(why, whyN, "another car there (competitor %d)", who); return false; }
    mt::CheckParams p;
    p.warnClear = 0.3f;
    mt::Check c = mt::checkSpot(*g_world, {x, y, z, dx, dz}, p);
    gy = c.gy;
    if (!c.ground) { snprintf(why, whyN, "no ground"); return false; }
    if (std::fabs(c.gy - y) > 3.f) { snprintf(why, whyN, "no ground near the race line height"); return false; }
    if ((c.surf & 0xFF) == 0x30) { snprintf(why, whyN, "water"); return false; }
    if (c.fpGround < c.fpSamples) { snprintf(why, whyN, "edge / drop under the car"); return false; }
    if (c.clearance <= 0.f) { snprintf(why, whyN, "overlaps a wall / rail / object"); return false; }
    if (c.clearance < minClear) { snprintf(why, whyN, "%.2f m from a wall / rail / object", c.clearance); return false; }
    return true;
}

}  // namespace saferesp

namespace parked {
static float RaceDistance(uint32_t R);
static bool RouteAt(float s, float rd, float p[3], float t[2]);
}
static bool g_respawnBehind = true;  // [HotPursuit] CopRespawnPosition=Behind|Ahead (16.12)

typedef int(__fastcall* TeleportFn)(void* self, void* edx, int comp, float* pos, float* dir, float f, int a, int b);

static int __fastcall SafeRespawnPlace(void* self, void* edx, int comp, float* pos, float* dir, float f, int a, int b) {
    using namespace saferesp;
    TeleportFn tp = (TeleportFn)0x598770;
    auto place = [&]() {
        tp(self, edx, comp, pos, dir, f, a, b);
        if (comp >= 0 && comp < 8) g_wait[comp].first = 0, g_wait[comp].tries = 0;
        return 1;
    };
    if (!g_safeRespawn || !pos || !dir || comp < 0 || comp >= 8) return place();
    if (!g_indexOk) return place();
    float x = pos[0], y = pos[1], z = pos[2];
    float dx = dir[0], dz = dir[2], L = std::sqrt(dx * dx + dz * dz);
    if (!(L > 1e-4f) || !std::isfinite(x) || !std::isfinite(z)) return place();
    dx /= L; dz /= L;
    {   // while waiting, check at most 4 times a second (the game asks every frame)
        CopWait& w = g_wait[comp];
        DWORD now = GetTickCount();
        if (w.first && now - w.first < g_srMaxWaitMs && now - w.last < 250) return 0;
        w.last = now;
    }
    g_occSelf = comp;
    struct OccReset { ~OccReset() { g_occSelf = -1; } } occReset;
    // 16.12: [HotPursuit] CopRespawnPosition=Behind (default): the cop comes back on the race line 150-350 m BEHIND the
    // player, facing the race, instead of 250 m ahead of him (a cop ahead turns round and drives at the player head-on).
    // The race line is the learned / estimated one (parked_cops.inc); without it, or without a clear spot there, the
    // game's own spot ahead is used.
    if (g_respawnBehind) {
        uint32_t R = cops::RdU(cops::kRootPtr);
        int player = R ? (int)cops::RdU(R + 0x5F04, 0xFFFFFFFF) : -1;
        float rd = R ? parked::RaceDistance(R) : 0, dtf = -1;
        if (rd > 0 && player >= 0 && player < 8 && cops::Rd(R + 0xE9CD0 + 4 * player, dtf) && dtf >= 0 && dtf < rd) {
            float sp = rd - dtf;
            static const float kBack[] = {200.f, 250.f, 150.f, 300.f, 350.f};
            static const float kSide[] = {0.f, 0.75f, -0.75f, 1.5f, -1.5f, 2.25f, -2.25f, 3.f, -3.f};
            char why[64];
            for (float back : kBack) {
                float q[3], t[2], gy;
                if (sp - back < 30.f || !parked::RouteAt(sp - back, rd, q, t)) continue;
                if (!WorldFor(q[0] - 40, q[2] - 40, q[0] + 40, q[2] + 40)) continue;
                for (float sh : kSide) {
                    float bx = q[0] + t[1] * sh, bz = q[2] - t[0] * sh;
                    if (!SpotClear(bx, q[1], bz, t[0], t[1], gy, why, sizeof why)) continue;
                    pos[0] = bx; pos[1] = gy + 0.5f; pos[2] = bz;
                    dir[0] = t[0]; dir[1] = 0.f; dir[2] = t[1];
                    CopWait& w = g_wait[comp];
                    Log("cops: cop %d respawns %.0f m behind the player on the race line at (%.0f, %.0f, %.0f)%s", comp, back,
                        pos[0], pos[1], pos[2], w.first ? " (after waiting)" : "");
                    return place();
                }
            }
            static DWORD lastLog;
            if (GetTickCount() - lastLog > 5000) {
                lastLog = GetTickCount();
                Log("cops: cop %d: no clear spot 150-350 m behind the player on the known race line - the game's spot ahead is used", comp);
            }
        }
    }
    if (!WorldFor(x - 40, z - 40, x + 40, z + 40)) {
        Log("cops: cop %d respawn at (%.0f, %.0f, %.0f): no collision data there - placed unchecked", comp, x, y, z);
        return place();
    }
    // the spot, then sideways shifts (right = (dz, -dx))
    static const float kShift[] = {0.f, 0.75f, -0.75f, 1.5f, -1.5f, 2.25f, -2.25f, 3.f, -3.f};
    char why0[64] = "", why[64];
    float gy0 = y, gy;
    bool first = true;
    for (float s : kShift) {
        float sx = x + dz * s, sz = z - dx * s;
        if (SpotClear(sx, y, sz, dx, dz, gy, why, sizeof why)) {
            if (!first) {
                pos[0] = sx; pos[2] = sz;
                pos[1] = gy + (y - gy0);  // keep the game's height above the ground
            }
            CopWait& w = g_wait[comp];
            if (w.first)
                Log("cops: cop %d respawn placed after %.1f s of waiting (%d refusals; first refused: %s)", comp,
                    (GetTickCount() - w.first) / 1000.f, w.tries, w.why);
            if (s != 0.f) Log("cops: cop %d respawn spot (%.0f, %.0f, %.0f): %s - moved %.2f m sideways to a clear spot", comp,
                              x, y, z, why0, s);
            else if (!w.first) Log("cops: cop %d respawn spot (%.0f, %.0f, %.0f) checked: clear", comp, x, y, z);
            return place();
        }
        if (first) { strcpy(why0, why); gy0 = std::fabs(gy - y) <= 3.f ? gy : y; first = false; }
    }
    // nothing clear: refuse (the game tries again next frame), up to the time limit
    CopWait& w = g_wait[comp];
    DWORD now = GetTickCount();
    if (!w.first) {
        w.first = now ? now : 1;
        w.tries = 0;
        Log("cops: cop %d respawn spot (%.0f, %.0f, %.0f) refused: %s; no clear spot within 3 m sideways - waiting for a "
            "better one (up to %lu s)", comp, x, y, z, why0, (unsigned long)(g_srMaxWaitMs / 1000));
    }
    if (!w.tries) snprintf(w.why, sizeof w.why, "%s", why0);
    ++w.tries;
    if (now - w.first >= g_srMaxWaitMs) {
        Log("cops: cop %d respawn placed anyway after %.1f s (%d refusals) at (%.0f, %.0f, %.0f): %s", comp,
            (now - w.first) / 1000.f, w.tries, x, y, z, why0);
        return place();
    }
    return 0;
}

// Called at every StopTraffic (event start).
static void SafeRespawnEventStart(bool hpSingleRace) {
    memset(saferesp::g_wait, 0, sizeof saferesp::g_wait);
    g_safeRespawn = hpSingleRace && GetPrivateProfileIntA("HotPursuit", "SafeCopRespawn", 1, g_ini) != 0;
    int wait = (int)GetPrivateProfileIntA("HotPursuit", "SafeCopRespawnMaxWait", 20, g_ini);
    g_srMaxWaitMs = (DWORD)(wait < 0 ? 0 : wait > 600 ? 600 : wait) * 1000;
    if (g_safeRespawn) saferesp::BuildIndex();
    saferesp::g_watchdog = GetPrivateProfileIntA("HotPursuit", "StuckCopWatchdog", 1, g_ini) != 0;
    {
        char v[32];
        GetPrivateProfileStringA("HotPursuit", "CopRespawnPosition", "Behind", v, sizeof v, g_ini);
        g_respawnBehind = _stricmp(v, "Ahead") != 0;
    }
    if (hpSingleRace)
        Log("cops: safe respawn %s", !g_safeRespawn ? "off ([HotPursuit] SafeCopRespawn=0)"
                                      : saferesp::g_indexOk ? ("on (spots checked against the collision; wait up to " +
                                                               std::to_string(g_srMaxWaitMs / 1000) + " s)").c_str()
                                                            : "on, but no collision data - spots are not checked");
    if (hpSingleRace && g_safeRespawn)
        Log("cops: stuck-cop watchdog %s", saferesp::g_watchdog ? "on ([HotPursuit] StuckCopWatchdog=0 turns it off)" : "off ([HotPursuit] StuckCopWatchdog=0)");
    if (hpSingleRace && g_safeRespawn)
        Log("cops: wrecked cops come back %s", g_respawnBehind ? "BEHIND the player on the race line ([HotPursuit] CopRespawnPosition=Behind)"
                                                                : "ahead of the player (the game's spot; [HotPursuit] CopRespawnPosition=Ahead)");
}

static void InstallSafeRespawn() {
    // 0x57AC21: E8 rel32 -> 0x598770 (the teleport), 0x57AC26: B0 01 (mov al,1), then pop edi / pop esi / pop ebx
    uint8_t* p = (uint8_t*)0x57AC21;
    bool ok = p[0] == 0xE8 && 0x57AC21 + 5 + *(int32_t*)(p + 1) == 0x598770 && p[5] == 0xB0 && p[6] == 0x01 &&
              p[7] == 0x5F && p[8] == 0x5E && p[9] == 0x5B;
    if (ok) {
        DWORD old;
        VirtualProtect(p, 7, PAGE_EXECUTE_READWRITE, &old);
        *(int32_t*)(p + 1) = (int32_t)((uint32_t)&SafeRespawnPlace - (0x57AC21 + 5));
        p[5] = 0x90;
        p[6] = 0x90;
        VirtualProtect(p, 7, old, &old);
        FlushInstructionCache(GetCurrentProcess(), p, 7);
    }
    Log("safe cop respawn: %s (on in Single Race racer Hot Pursuit; ini [HotPursuit] SafeCopRespawn, SafeCopRespawnMaxWait)",
        ok ? "respawn placement call patched (0x57AC21)" : "NOT patched (code differs)");
}

// ===================================================================== stuck-cop watchdog (16.11)
// Cops also get moved WITHOUT any teleport call: the off-screen AI simulation advances far cops along the route, and
// when the player catches up they become real cars again wherever the simulation left them - in the 16.10 test one
// landed inside a tunnel wall and stayed there (0 km/h, the game's own AI stuck reset didn't free it).
// The per-cop update 0x57C880 (vtable slot 0xC710E0 of the per-cop pursuit object; it runs every frame for every cop
// and is where the wreck respawn state machine 0x57B280 is called from) is wrapped: after the game's update, four
// times a second per cop:
//   - a jump of more than 60 m (no teleport) is logged with the spot and its collision check (within 600 m of the
//     player);
//   - a cop within 500 m of the player that has moved less than 2 m in 3 s, is not wrecked, and whose spot fails the
//     collision check (overlapping a wall / rail / object - merely touching one doesn't count -, off the edge, no
//     ground, water) is re-placed through the
//     teleport 0x598770 at the nearest clear spot: sideways up to 6 m, then up to 30 m along the road, facing the
//     road direction the player is driving. 10 s cooldown per cop; at most 10 re-placements per cop and event.
// A cop that is stopped on a clear spot is left alone. On with the safe respawn in Single Race racer Hot Pursuit;
// [HotPursuit] StuckCopWatchdog=0 turns this part off.
namespace saferesp {
struct Watch {
    DWORD lastSample, stillSince, cooldownUntil;
    float x, y, z, sx, sy, sz;
    bool have;
    int fixes;
    bool gaveUpLogged;
    // 16.21 ping-pong fix: where the last jump of over 60 m came from, the other spot of the pair, how many jumps in a
    // row went back to the spot before
    float jfx, jfz, jtx, jtz;
    DWORD jt;
    int pp;
};
static Watch g_watch[8];
static float g_plx, g_ply, g_plz, g_phx = 0, g_phz = 1;  // player position sample / heading (unit, xz)
static bool g_plHave;
static DWORD g_plt;
static int g_wdEvent = -1;
static LONG g_updCalls;
static DWORD g_wdT0;
static bool g_wdCountLogged;

static uint32_t VehPtr(int veh) {
    using namespace cops;
    if (veh < 0 || veh >= 64) return 0;
    uint32_t M = RdU(RdU(kVehPtr) + 4);
    if (!M || !RdB(M + 0x2E4F + veh * 0x18F0)) return 0;
    uint32_t base = RdU(M + 0x2C7C, 0xFFFFFFFF);
    return base < 0x10000 ? RdU(kVehTable + 4 * (base + veh)) : 0;
}

// heading for the check / placement: the road direction at the spot, signed like the player's heading
static void Heading(float x, float y, float z, float& hx, float& hz) {
    hx = g_phx; hz = g_phz;
    float dx = g_phx, dz = g_phz;
    if (mt::roadDirection(*g_world, x, y, z, dx, dz) || mt::laneDirection(*g_world, x, y, z, dx, dz)) {
        float L = std::sqrt(dx * dx + dz * dz);
        if (L > 1e-4f) { hx = dx / L; hz = dz / L; }
    }
}

// 16.21: the game sometimes moves a far cop back and forth between two spots hundreds of metres apart, twice a second,
// for 5-15 s (16.20 log, route 27: cop 5 for 11 s and cop 7 for 5 s, 500-1100 m from the player). Every jump restarted
// the stuck timer, so the watchdog only freed the cop once the jumping stopped. After three jumps in a row that go back
// to the spot before (each within 2.5 s), the cop is re-placed 150-350 m behind the player on the race line, as a wreck
// respawn is (CopRespawnPosition=Behind). Counts towards the 10 fixes per cop and event; 10 s cooldown.
static void PingPongFix(Watch& w, uint32_t R, int comp, int player, const cops::Comp& c, float dp, DWORD now) {
    float rd = parked::RaceDistance(R), dtf = -1;
    if (rd > 0 && cops::Rd(R + 0xE9CD0 + 4 * player, dtf) && dtf >= 0 && dtf < rd) {
        float sp = rd - dtf;
        static const float kBack[] = {200.f, 250.f, 150.f, 300.f, 350.f};
        static const float kSide[] = {0.f, 0.75f, -0.75f, 1.5f, -1.5f, 2.25f, -2.25f, 3.f, -3.f};
        char why[64];
        g_occSelf = comp;
        struct OccReset { ~OccReset() { g_occSelf = -1; } } occReset;
        for (float back : kBack) {
            float q[3], t[2], gy;
            if (sp - back < 30.f || !parked::RouteAt(sp - back, rd, q, t)) continue;
            if (!WorldFor(q[0] - 40, q[2] - 40, q[0] + 40, q[2] + 40)) continue;
            for (float sh : kSide) {
                float bx = q[0] + t[1] * sh, bz = q[2] - t[0] * sh;
                if (!SpotClear(bx, q[1], bz, t[0], t[1], gy, why, sizeof why)) continue;
                // 16-byte aligned by hand (the game's stack is only 4-byte aligned)
                uint8_t vb[48];
                float* pos = (float*)(((uintptr_t)vb + 15) & ~(uintptr_t)15);
                float* dir = pos + 4;
                pos[0] = bx; pos[1] = gy + 0.5f; pos[2] = bz; pos[3] = 1.f;
                dir[0] = t[0]; dir[1] = 0.f; dir[2] = t[1]; dir[3] = 0.f;
                Log("cops: %6.1f s  cop %d PING-PONG: moved back and forth %d times between (%.0f, %.0f) and (%.0f, %.0f), "
                    "%.0f m from the player - re-placed %.0f m behind the player on the race line at (%.0f, %.0f, %.0f)",
                    cops::Secs(), comp, w.pp + 1, w.jtx, w.jtz, c.x, c.z, dp, back, pos[0], pos[1], pos[2]);
                ((TeleportFn)0x598770)((void*)(R + 0x25C10), nullptr, comp, pos, dir, 0.f, 0, 0);
                ++w.fixes;
                w.pp = 0;
                w.have = false;
                w.cooldownUntil = now + 10000;
                w.stillSince = now;
                return;
            }
        }
    }
    Log("cops: %6.1f s  cop %d PING-PONG: moved back and forth %d times between (%.0f, %.0f) and (%.0f, %.0f), %.0f m from "
        "the player - no clear spot 150-350 m behind the player on the race line, left where it is", cops::Secs(), comp,
        w.pp + 1, w.jtx, w.jtz, c.x, c.z, dp);
    w.pp = 0;
    w.cooldownUntil = now + 5000;
}

static void Watchdog(void* obj) {
    using namespace cops;
    int comp = (int)RdU((uint32_t)obj + 0xC, 0xFFFFFFFF);
    uint32_t R = RdU((uint32_t)obj + 4);
    if (comp < 0 || comp >= 8 || !R) return;
    DWORD now = GetTickCount();
    if (g_wdEvent != E.number) {
        g_wdEvent = E.number;
        memset(g_watch, 0, sizeof g_watch);
        g_plHave = false;
        g_updCalls = 0;
        g_wdT0 = now;
        g_wdCountLogged = false;
    }
    ++g_updCalls;
    if (!g_wdCountLogged && now - g_wdT0 >= 10000) {
        g_wdCountLogged = true;
        Log("cops: stuck-cop watchdog: cop update ran %ld times in the first 10 s of event %d (all cops)", (long)g_updCalls, E.number);
    }
    int player = (int)RdU(R + 0x5F04, 0xFFFFFFFF);
    if (player < 0 || player >= 8) return;
    Comp P;
    if (now - g_plt >= 250) {  // player heading from its movement
        if (ReadComp(R, player, P) && P.posOk) {
            if (g_plHave) {
                float dx = P.x - g_plx, dz = P.z - g_plz, L = std::sqrt(dx * dx + dz * dz);
                if (L > 2.f && L < 60.f) { g_phx = dx / L; g_phz = dz / L; }
            }
            g_plx = P.x; g_ply = P.y; g_plz = P.z; g_plHave = true;
            g_plt = now;
        }
    }
    Watch& w = g_watch[comp];
    if (now - w.lastSample < 250) return;
    w.lastSample = now;
    Comp c;
    if (!ReadComp(R, comp, c) || !c.cop || !c.posOk || !c.active || c.wrecked || !ReadComp(R, player, P) || !P.posOk) {
        w.have = false;
        return;
    }
    bool started = P.dtf >= 0 && P.dtf < 1e9f;
    float dpx = c.x - P.x, dpy = c.y - P.y, dpz = c.z - P.z, dp = std::sqrt(dpx * dpx + dpy * dpy + dpz * dpz);
    bool jumped = false;
    if (w.have) {
        float dx = c.x - w.x, dy = c.y - w.y, dz = c.z - w.z;
        jumped = std::sqrt(dx * dx + dy * dy + dz * dz) > 60.f;
        if (jumped) {  // 16.21: back to the spot before the last jump?
            float bx = c.x - w.jfx, bz = c.z - w.jfz;
            bool backAgain = w.jt && now - w.jt < 2500 && bx * bx + bz * bz < 15.f * 15.f;
            w.pp = backAgain ? w.pp + 1 : 0;
            w.jtx = w.jfx; w.jtz = w.jfz;
            w.jfx = w.x; w.jfz = w.z;
            w.jt = now;
        } else if (w.jt && now - w.jt > 2500) {
            w.pp = 0;
        }
    }
    w.x = c.x; w.y = c.y; w.z = c.z;
    w.have = true;
    if (!started) { w.stillSince = now; w.sx = c.x; w.sy = c.y; w.sz = c.z; return; }
    if (jumped && w.pp >= 3 && (int)(now - w.cooldownUntil) >= 0 && w.fixes < 10) {
        PingPongFix(w, R, comp, player, c, dp, now);
        return;
    }
    if (jumped && dp < 600.f && WorldFor(c.x - 50, c.z - 50, c.x + 50, c.z + 50)) {
        float hx, hz, gy;
        char why[64];
        Heading(c.x, c.y, c.z, hx, hz);
        bool ok = SpotClear(c.x, c.y, c.z, hx, hz, gy, why, sizeof why);
        float m[3][4] = {};
        if (uint32_t vp = VehPtr(c.veh)) { Rd(vp + 0x10, m[0]); Rd(vp + 0x20, m[1]); Rd(vp + 0x30, m[2]); }
        Log("cops: %6.1f s  cop %d jumped (no teleport) to (%.1f, %.1f, %.1f), %.0f m from the player: %s%s "
            "[road dir %.2f %.2f; vehicle rows (%.2f %.2f %.2f) (%.2f %.2f %.2f) (%.2f %.2f %.2f)]", cops::Secs(), comp, c.x, c.y, c.z,
            dp, ok ? "spot clear" : "spot NOT clear: ", ok ? "" : why, hx, hz, m[0][0], m[0][1], m[0][2], m[1][0], m[1][1], m[1][2],
            m[2][0], m[2][1], m[2][2]);
    }
    float mx = c.x - w.sx, my = c.y - w.sy, mz = c.z - w.sz;
    if (std::sqrt(mx * mx + my * my + mz * mz) > 2.f) {
        w.stillSince = now; w.sx = c.x; w.sy = c.y; w.sz = c.z;
        return;
    }
    if (now - w.stillSince < 3000 || (int)(now - w.cooldownUntil) < 0 || dp > 500.f || w.fixes >= 10) return;
    if (!WorldFor(c.x - 50, c.z - 50, c.x + 50, c.z + 50)) return;
    float hx, hz, gy;
    char why[64];
    Heading(c.x, c.y, c.z, hx, hz);
    // stuck = overlapping the geometry (touching a wall after a crash is not enough), off the edge, no ground, water
    if (SpotClear(c.x, c.y, c.z, hx, hz, gy, why, sizeof why, 0.f)) {  // stopped, but not inside anything: leave it
        w.cooldownUntil = now + 5000;
        return;
    }
    // stuck in the geometry: nearest clear spot (sideways first, then along the road)
    static const float kSide[] = {0.f, 0.75f, -0.75f, 1.5f, -1.5f, 2.25f, -2.25f, 3.f, -3.f, 4.f, -4.f, 5.f, -5.f, 6.f, -6.f};
    static const float kAlong[] = {0.f, 6.f, -6.f, 12.f, -12.f, 20.f, -20.f, 30.f, -30.f};
    char why2[64];
    for (float a : kAlong) {
        for (float s : kSide) {
            if (a == 0.f && s == 0.f) continue;
            float x = c.x + hx * a + hz * s, z = c.z + hz * a - hx * s, g2;
            if (!SpotClear(x, c.y, z, hx, hz, g2, why2, sizeof why2)) continue;
            // 16-byte aligned by hand (the game's stack is only 4-byte aligned, so alignas on locals isn't kept)
            uint8_t vb[48];
            float* pos = (float*)(((uintptr_t)vb + 15) & ~(uintptr_t)15);
            float* dir = pos + 4;
            pos[0] = x; pos[1] = g2 + 0.5f; pos[2] = z; pos[3] = 1.f;
            dir[0] = hx; dir[1] = 0.f; dir[2] = hz; dir[3] = 0.f;
            Log("cops: %6.1f s  cop %d STUCK for %.1f s at (%.1f, %.1f, %.1f), %.0f m from the player: %s - re-placed %.1f m along "
                "the road, %.1f m sideways, at (%.1f, %.1f, %.1f)", cops::Secs(), comp, (now - w.stillSince) / 1000.f, c.x, c.y, c.z,
                dp, why, a, s, pos[0], pos[1], pos[2]);
            ((TeleportFn)0x598770)((void*)(R + 0x25C10), nullptr, comp, pos, dir, 0.f, 0, 0);
            ++w.fixes;
            w.cooldownUntil = now + 10000;
            w.stillSince = now;
            w.have = false;
            return;
        }
    }
    if (!w.gaveUpLogged) {
        w.gaveUpLogged = true;
        Log("cops: %6.1f s  cop %d STUCK at (%.1f, %.1f, %.1f): %s - no clear spot within 30 m, left where it is", cops::Secs(),
            comp, c.x, c.y, c.z, why);
    }
    w.cooldownUntil = now + 5000;
}
}  // namespace saferesp

typedef void(__fastcall* CopUpdate_t)(void* self, void* edx);
static CopUpdate_t g_origCopUpdate;
static void __fastcall Hook_CopUpdate(void* self, void* edx) {
    g_origCopUpdate(self, edx);
    if (g_safeRespawn && saferesp::g_watchdog && saferesp::g_indexOk) saferesp::Watchdog(self);
}

static void InstallStuckWatchdog() {
    uint32_t* slot = (uint32_t*)0xC710E0;
    bool ok = *slot == 0x57C880 && ((uint8_t*)0x57C880)[0] == 0x56 && ((uint8_t*)0x57C880)[1] == 0x8B;
    if (ok) {
        g_origCopUpdate = (CopUpdate_t)(uintptr_t)*slot;
        DWORD old;
        VirtualProtect(slot, 4, PAGE_READWRITE, &old);
        *slot = (uint32_t)(uintptr_t)&Hook_CopUpdate;
        VirtualProtect(slot, 4, old, &old);
    }
    Log("stuck-cop watchdog: %s (with the safe respawn; ini [HotPursuit] StuckCopWatchdog)",
        ok ? "cop update hooked (vtable slot 0xC710E0 -> 0x57C880)" : "NOT hooked (code differs)");
}
