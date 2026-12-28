// ===================================================================== parked cops (16.12, points per route since 16.13)
// Single Race racer Hot Pursuit: up to [HotPursuit] ParkedCops cops ("Parked cops" in Race Settings) wait parked along
// the route instead of starting behind the racers, like the career's trigger cops.
//
// How the game does it (LUA.BNDL, Primitive_AI.UpdateDeployAI / the start spawner, checked 2026-12-12):
//   - a cop whose OpponentData has a spawn trigger (+8, read by GetMidRaceJoinTrigger) or a percentage (+4) is not
//     spawned at the start ("NOT SPAWNING AS IS MID-RACE JOIN!");
//   - its deploy task then asks GetTriggerDistanceFromPlayer(trigger) and, once that is below DeployDistance (350 in
//     the racer HP script), spawns it with SpawnVehicle at GetTriggerPosition / GetTriggerDirection of
//     GetFirstTriggerIndex(trigger), speed nil (standing), then OnCopAddedToHotPursuit.
// The helper uses exactly that:
//   - at launch, the last N cop entries of the event record get placeholder spawn triggers 911000000 + j (j = 0..N-1);
//     every other cop entry gets 0 (it starts behind the racers as before);
//   - the four trigger natives answer for the placeholders (fake trigger indices 30000 + j) and pass anything else on;
//   - the first time a deploy task asks (the race distance is known by then), the spots are chosen on the learned race
//     line (see "route knowledge" below) from the route's own points, scripts\routes\route<n>_cops.csv (placed with the
//     Cop Spawn Map tool 1.4+; 16.12 used one shared list plus the career cop spawns). A point qualifies when it is
//     within 30 m sideways (8 m in height) of the race line, faces the race direction (cos > 0.7), is at least 200 m
//     after the start and 200 m before the finish, and at least 50 m ahead of the player (the tool's rules). Points
//     closer than 50 m along the route count as one spot. N spots are picked spread evenly over the usable stretch, nearest-first to their targets.
//   - the parked cops' OpponentData +0x18 (HasToActivateOnPlayer) and +0x19 (DoIntroCutScene) are set to 1, as most
//     career trigger cops have them: the "new unit" intro instead of a silent join;
//   - the deploy task's 15 s wait between checks is set to 1 s in Single Race Hot Pursuit (DeployPollPatch);
//   - a placeholder answers its route distance ahead of the player; it answers 0 (= deploy now) once the player is
//     within 350 m plus the distance he covers between two polls of the deploy task (measured), so a fast player can't
//     skip the spot between two polls. A spot the player has passed without the cop being deployed is replaced by the
//     next free spot ahead.
//   - placeholders without a spot (fewer qualifying points than N) deploy at once at the cop's own grid slot
//     (GetCutsceneStartPosition / Direction), i.e. behind the racers.

namespace parked {
const uint32_t kIdBase = 911000000;
const int kIdxBase = 30000, kMax = 6;
static const NativeReg kDistReg = {"GetTriggerDistanceFromPlayer", 0x53F630, 0x54C20B};
static const NativeReg kFirstReg = {"GetFirstTriggerIndex", 0x53F750, 0x54C21C};
static const NativeReg kPosReg = {"GetTriggerPosition", 0x548120, 0x54C23E};
static const NativeReg kDirReg = {"GetTriggerDirection", 0x5481C0, 0x54C24F};
static lua_CFunction g_origDist, g_origFirst, g_origPos, g_origDir;
static const lua_CFunction kAlongRoute = (lua_CFunction)0x543CA0;  // GetPositionAlongRoute(competitor, distance)
static const lua_CFunction kCutPos = (lua_CFunction)0x5489C0;      // GetCutsceneStartPosition(competitor)
static const lua_CFunction kCutDir = (lua_CFunction)0x548A20;      // GetCutsceneStartDirection(competitor)
static void(__cdecl* const lua_getfield_)(lua_State*, int, const char*) = (void(__cdecl*)(lua_State*, int, const char*))0xB426E0;

struct Cand { float x, y, z, dx, dz; uint32_t id; bool career; };
struct Spot { float x, y, z, dx, dz, s, lat; int cand; };
struct Slot {
    bool bound, fallback, deployed;
    Spot sp;
    DWORD lastPoll;
    float pollS;  // seconds between the deploy task's polls (measured; 15 until known)
    int comp;
    uint8_t* od;  // the cop's OpponentData (flags +0x18 / +0x19)
};
static int g_n, g_racers, g_cops;
static bool g_bindDone;
static Slot g_slot[kMax];
static std::vector<Cand> g_cands;
static std::vector<Spot> g_spots;
static std::vector<char> g_used;
static float g_raceDist;
static DWORD g_vT;
static float g_vS = -1, g_v = 40.f;  // player speed along the route (m/s), measured between polls
static int g_srcUser, g_srcCareer;
static bool g_hooked;  // all four trigger natives hooked
static bool g_pollFast;  // the deploy check interval is 1 s (DeployPollPatch)
static int g_bindEvent = -1;  // E.number the spots were chosen for (a restart loads the event again)

static int SlotOf(double v, double base) {
    double j = v - base;
    if (j < 0 || j >= g_n || j != (double)(int)j) return -1;
    return (int)j;
}

static float RaceDistance(uint32_t R) {
    float rd = 0;
    uint32_t ri = cops::RdU(R + 0xE9AD8 + 0xA8, 0xFFFFFFFF);
    if (ri < 64 && cops::Rd(R + 0xE9AD8 + 4 + 20 * ri, rd) && rd > 50.f && rd < 200000.f) return rd;
    return 0;
}
// the player's route distance from the start (race distance - distance to finish), -1 = unknown
static float PlayerS(uint32_t R, int player) {
    float dtf;
    if (!cops::Rd(R + 0xE9CD0 + 4 * player, dtf) || !(dtf >= 0 && dtf < 1e9f) || g_raceDist <= 0) return -1;
    return g_raceDist - dtf;
}

// Calls a vector-returning native with numeric arguments; reads the first two returned tables' x, y, z.
static bool CallVec(lua_State* L, lua_CFunction f, double a1, const double* a2, float out1[3], float out2[3], int a3 = -1) {
    lua_settop(L, 0);
    lua_pushnumber(L, a1);
    if (a2) lua_pushnumber(L, *a2);
    if (a3 >= 0) lua_pushboolean(L, a3);
    int n = f(L);
    int top = lua_gettop(L), first = top - n + 1;  // the results are the top n values (some natives clear the stack first)
    bool ok = n >= 1 && first >= 1;
    static const char* const kXyz[3] = {"x", "y", "z"};
    for (int r = 0; ok && r < 2; ++r) {
        float* o = r == 0 ? out1 : out2;
        if (!o) continue;
        int idx = first + r;
        if (n < r + 1 || lua_type(L, idx) != 5 /* LUA_TTABLE */) { ok = r > 0 ? (o[0] = o[1] = o[2] = 0, true) : false; continue; }
        for (int k = 0; k < 3; ++k) {
            lua_getfield_(L, idx, kXyz[k]);
            o[k] = (float)lua_tonumber(L, -1);
            lua_settop(L, -2);
        }
    }
    lua_settop(L, 0);
    return ok;
}


// ---- route knowledge. The game keeps no full race line that the helper can read in one go (GetPositionAlongRoute only
// reaches a short way ahead, and from the player often not at all), so the route is learned: the positions of the player
// and the AI racers, binned every 20 m of route distance (race distance - distance to finish), are recorded while racing
// (4 times a second, own thread) and kept in scripts\routes\route<n>.csv. Race, Hot Pursuit and Cop Hot Pursuit of the
// same Single Race route n (events 2100000 / 2200000 / 2400000 + n) share the file, so a Race with 7 AI racers on it
// teaches the route too. The first race on a route learns it; after that the whole route is known when the spots are
// chosen. GetPositionAlongRoute samples (each racer and the player as reference, while their steps look sane) add what
// they can.
const float kBin = 20.f;
struct Bin { float x, y, z; uint8_t have; };
static std::vector<Bin> g_bins;
static CRITICAL_SECTION g_routeLock;
static LONG g_routeKey = -1;
static bool g_routeDirty;
static DWORD g_routeSaved;
static float g_recX[8], g_recZ[8];
static DWORD g_recT[8];
static int g_recFilled;
struct EstPt { float s, x, y, z; };
static std::vector<EstPt> g_est;  // scripts\routes\route<n>_est.csv: the route estimated from the AI road network
static float g_estTotal;           // its length (its route distances are scaled to the race distance when used)
static float g_estGame;            // the game's route length from its header ("game length G"; 0 = not given)
struct RouteLock { RouteLock() { EnterCriticalSection(&g_routeLock); } ~RouteLock() { LeaveCriticalSection(&g_routeLock); } };

static LONG RouteKey(LONG ev) { return ev > 0 ? ev % 100000 : -1; }
static std::string RoutePath(LONG key) {
    char path[MAX_PATH];
    snprintf(path, sizeof path, "%s", g_ini);
    if (char* sl = strrchr(path, '\\')) sl[1] = 0;
    std::string dir = std::string(path) + "routes";
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir + "\\route" + std::to_string((long)key) + ".csv";
}
// 16.25: the length of an event's route in metres from the header of route<n>_est.csv, 0 = unknown (time progression)
static float Metres(LONG ev) {
    LONG key = RouteKey(ev);
    if (key < 0) return 0;
    std::string ep = RoutePath(key);
    ep.insert(ep.size() - 4, "_est");
    float total = 0, game = 0;
    if (FILE* f = fopen(ep.c_str(), "r")) {
        char line[256];
        while (fgets(line, sizeof line, f) && line[0] == '#') {
            if (const char* t = strstr(line, "total=")) total = (float)atof(t + 6);
            if (const char* t = strstr(line, "game length ")) game = (float)atof(t + 12);
        }
        fclose(f);
    }
    return game > 0 ? game : total;
}
// (lock held)
static void RouteLoad(LONG key) {
    g_bins.clear();
    g_routeKey = key;
    g_routeDirty = false;
    g_recFilled = 0;
    memset(g_recT, 0, sizeof g_recT);
    if (FILE* f = fopen(RoutePath(key).c_str(), "r")) {
        char line[160];
        while (fgets(line, sizeof line, f)) {
            float sv, x, y, z;
            if (line[0] == '#' || sscanf(line, "%f,%f,%f,%f", &sv, &x, &y, &z) != 4 || sv < 0 || sv > 200000.f) continue;
            size_t b = (size_t)(sv / kBin);
            if (b >= g_bins.size()) g_bins.resize(b + 1, Bin{0, 0, 0, 0});
            g_bins[b] = {x, y, z, 1};
            ++g_recFilled;
        }
        fclose(f);
    }
    g_est.clear();
    g_estTotal = g_estGame = 0;
    std::string ep = RoutePath(key);
    ep.insert(ep.size() - 4, "_est");
    if (FILE* f = fopen(ep.c_str(), "r")) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            if (line[0] == '#') {
                if (const char* t = strstr(line, "total=")) g_estTotal = (float)atof(t + 6);
                if (const char* t = strstr(line, "game length ")) g_estGame = (float)atof(t + 12);
                continue;
            }
            EstPt e;
            if (sscanf(line, "%f,%f,%f,%f", &e.s, &e.x, &e.y, &e.z) == 4) g_est.push_back(e);
        }
        fclose(f);
        if (!(g_estTotal > 100.f)) g_est.clear();
    }
}
static void RouteSave() {
    if (g_routeKey < 0 || !g_routeDirty) return;
    if (FILE* f = fopen(RoutePath(g_routeKey).c_str(), "w")) {
        fprintf(f, "# NFS11 Single Race helper: learned race line of Single Race route %ld (route distance m, x, y, z; every %.0f m)\n",
                (long)g_routeKey, kBin);
        for (size_t b = 0; b < g_bins.size(); ++b)
            if (g_bins[b].have) fprintf(f, "%.0f,%.2f,%.2f,%.2f\n", (b + 0.5f) * kBin, g_bins[b].x, g_bins[b].y, g_bins[b].z);
        fclose(f);
    }
    g_routeDirty = false;
    g_routeSaved = GetTickCount();
}
static void RouteUse(LONG key) {  // (lock held)
    if (key != g_routeKey) { RouteSave(); RouteLoad(key); }
}
static bool RoutePut(float sv, float x, float y, float z) {  // (lock held)
    if (!(sv >= 0 && sv < 200000.f)) return false;
    size_t b = (size_t)(sv / kBin);
    if (b >= g_bins.size()) g_bins.resize(b + 1, Bin{0, 0, 0, 0});
    if (g_bins[b].have) return false;
    g_bins[b] = {x, y, z, 1};
    g_routeDirty = true;
    ++g_recFilled;
    return true;
}
// A point on the race line at route distance sv (and the race direction there): the learned line where it has the
// point and its neighbours, else the estimated one (scaled to the race distance rd). Takes the lock.
// v16.19: the learned line has seams where neighbouring bins were recorded by competitors with a different lag (the
// line jumps back 60-1400 m between two bins); the direction across a seam points backwards, so a cop respawned behind
// the player there faced against the race. A learned point is used only when both steps to its neighbours are under
// 45 m and its direction agrees with the estimated line (cos >= 0.5); else the estimated point is used.
static bool RouteAt(float sv, float rd, float p[3], float t[2]) {
    RouteLock lk;
    LONG ev = g_srEventId;
    if (ev <= 0) return false;
    RouteUse(RouteKey(ev));
    float ep[3] = {0, 0, 0}, et[2] = {0, 0};
    bool estOk = false;
    if (g_est.size() >= 3 && rd > 0) {
        float se = sv * g_estTotal / rd;
        size_t i = 1;
        while (i + 1 < g_est.size() && g_est[i].s < se) ++i;
        if (i + 1 < g_est.size()) {
            float tx = g_est[i + 1].x - g_est[i - 1].x, tz = g_est[i + 1].z - g_est[i - 1].z, tl = std::sqrt(tx * tx + tz * tz);
            if (tl > 5.f) {
                ep[0] = g_est[i].x; ep[1] = g_est[i].y; ep[2] = g_est[i].z;
                et[0] = tx / tl; et[1] = tz / tl;
                estOk = true;
            }
        }
    }
    long b = (long)(sv / kBin);
    if (b >= 1 && b + 1 < (long)g_bins.size() && g_bins[b].have && g_bins[b - 1].have && g_bins[b + 1].have) {
        const Bin &a = g_bins[b - 1], &m = g_bins[b], &n = g_bins[b + 1];
        float s1x = m.x - a.x, s1z = m.z - a.z, s2x = n.x - m.x, s2z = n.z - m.z;
        float tx = n.x - a.x, tz = n.z - a.z, tl = std::sqrt(tx * tx + tz * tz);
        bool ok = tl > 5.f && s1x * s1x + s1z * s1z < 45.f * 45.f && s2x * s2x + s2z * s2z < 45.f * 45.f;
        if (ok && estOk && (tx * et[0] + tz * et[1]) / tl < 0.5f) ok = false;
        if (ok) {
            p[0] = m.x; p[1] = m.y; p[2] = m.z;
            t[0] = tx / tl; t[1] = tz / tl;
            return true;
        }
    }
    if (!estOk) return false;
    p[0] = ep[0]; p[1] = ep[1]; p[2] = ep[2];
    t[0] = et[0]; t[1] = et[1];
    return true;
}
static DWORD WINAPI RouteThread(LPVOID) {
    for (;;) {
        Sleep(250);
        LONG ev = g_srEventId;
        if (!E.singleRace || ev <= 0 || SR_PickerVisible()) {
            RouteLock lk;
            if (g_routeDirty) RouteSave();
            continue;
        }
        uint32_t R = cops::RdU(cops::kRootPtr);
        if (!R) continue;
        float rd = RaceDistance(R);
        if (rd <= 0) continue;
        DWORD now = GetTickCount();
        RouteLock lk;
        RouteUse(RouteKey(ev));
        for (int c = 0; c < 8; ++c) {
            cops::Comp k;
            if (!cops::ReadComp(R, c, k) || k.cop || !k.active || !k.posOk || !(k.dtf >= 0 && k.dtf < rd)) { g_recT[c] = 0; continue; }
            bool ok = true;
            if (g_recT[c] && now - g_recT[c] < 1000) {  // skip jumps (resets, teleports)
                float dx = k.x - g_recX[c], dz = k.z - g_recZ[c];
                if (dx * dx + dz * dz > 60.f * 60.f) ok = false;
            }
            g_recX[c] = k.x; g_recZ[c] = k.z; g_recT[c] = now;
            if (ok) RoutePut(rd - k.dtf, k.x, k.y, k.z);
        }
        if (g_routeDirty && now - g_routeSaved > 20000) RouteSave();
    }
}
static std::string g_candPath;
static const char* FileNameOf(const std::string& p) { size_t k = p.find_last_of('\\'); return p.c_str() + (k == std::string::npos ? 0 : k + 1); }
static void LoadCandidates(LONG key) {
    g_cands.clear();
    g_srcUser = g_srcCareer = 0;
    std::string p = RoutePath(key);  // ...\routes\route<n>.csv -> route<n>_cops.csv
    g_candPath = p.substr(0, p.size() - 4) + "_cops.csv";
    const char* path = g_candPath.c_str();
    if (FILE* f = fopen(path, "r")) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            if (line[0] == '#') continue;
            unsigned id;
            float x, y, z, dx, dy, dz;
            if (sscanf(line, "%u,%f,%f,%f,%f,%f,%f", &id, &x, &y, &z, &dx, &dy, &dz) != 7) continue;
            float L = std::sqrt(dx * dx + dz * dz);
            if (!(L > 1e-3f)) continue;
            g_cands.push_back({x, y, z, dx / L, dz / L, id, false});
            ++g_srcUser;
        }
        fclose(f);
    } else {
        Log("parked cops: no cop spawn points for this route (%s) - every parked cop starts behind the racers", path);
    }
}

// Samples the race line ahead of the player and picks the spots; binds the placeholders.
struct Smp { float x, y, z, s; };
// The route's points (g_cands) that fit the race line rs: within 30 m sideways and 8 m in height, facing the race,
// route distance in [sMin, sMax]; one spot per 50 m. (lock held)
static std::vector<Spot> MatchSpots(const std::vector<Smp>& rs, float sMin, float sMax, int& nNear, int& nDir, int& nRange) {
    std::vector<Spot> spots;
    for (int ci = 0; ci < (int)g_cands.size(); ++ci) {
        const Cand& c = g_cands[ci];
        int best = -1;
        float bd = 1e9f;
        for (int i = 0; i < (int)rs.size(); ++i) {
            float dx = rs[i].x - c.x, dz = rs[i].z - c.z, d2 = dx * dx + dz * dz;
            if (d2 < bd && std::fabs(rs[i].y - c.y) < 8.f) { bd = d2; best = i; }
        }
        if (best < 0) continue;
        // distance to the line itself (the segments to the neighbouring bins), not to the nearest bin point
        float lat2 = bd;
        for (int nb = best - 1; nb <= best; ++nb) {
            if (nb < 0 || nb + 1 >= (int)rs.size() || rs[nb + 1].s - rs[nb].s > 70.f) continue;
            float ax = rs[nb].x, az = rs[nb].z, ex = rs[nb + 1].x - ax, ez = rs[nb + 1].z - az, el = ex * ex + ez * ez;
            if (el < 1e-3f) continue;
            float t = ((c.x - ax) * ex + (c.z - az) * ez) / el;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            float qx = ax + ex * t - c.x, qz = az + ez * t - c.z, q2 = qx * qx + qz * qz;
            if (q2 < lat2) lat2 = q2;
        }
        bd = lat2;
        if (bd > 30.f * 30.f) continue;
        ++nNear;
        int a = best > 0 && rs[best].s - rs[best - 1].s < 70.f ? best - 1 : best;
        int b = best + 1 < (int)rs.size() && rs[best + 1].s - rs[best].s < 70.f ? best + 1 : best;
        float tx = rs[b].x - rs[a].x, tz = rs[b].z - rs[a].z, tl = std::sqrt(tx * tx + tz * tz);
        if (!(tl > 1.f)) continue;
        tx /= tl; tz /= tl;
        if (c.dx * tx + c.dz * tz < 0.7f) continue;
        ++nDir;
        float s = rs[best].s;
        if (s < sMin || s > sMax) continue;
        ++nRange;
        spots.push_back({c.x, c.y, c.z, c.dx, c.dz, s, std::sqrt(bd), ci});
    }
    std::sort(spots.begin(), spots.end(), [](const Spot& a, const Spot& b) { return a.s < b.s; });
    // one spot per 50 m of route (the one nearest the line)
    std::vector<Spot> out;
    for (const Spot& sp : spots) {
        if (!out.empty() && sp.s - out.back().s < 50.f) {
            if (sp.lat < out.back().lat) out.back() = sp;
            continue;
        }
        out.push_back(sp);
    }
    return out;
}
// Launch (16.18): how many spots the route offers from the start line (the race line known before the race: learned,
// else the estimate at the game's length).
static int LaunchSpotCount(LONG key, float* raceLen) {
    RouteLock lk;
    RouteUse(key);
    float G = g_estGame > 0 ? g_estGame : g_estTotal;
    *raceLen = G;
    if (!(G > 400.f)) return -1;
    std::vector<Smp> rs;
    int nBins = (int)(G / kBin), known = 0;
    for (int b = 0; b < nBins && b < (int)g_bins.size(); ++b) known += g_bins[b].have;
    if (nBins && known * 100 >= nBins * 90) {
        for (size_t b = 0; b < g_bins.size(); ++b)
            if (g_bins[b].have) rs.push_back({g_bins[b].x, g_bins[b].y, g_bins[b].z, (b + 0.5f) * kBin});
    } else if (g_est.size() > 10) {
        for (const EstPt& e : g_est) rs.push_back({e.x, e.y, e.z, e.s * G / g_estTotal});
    } else {
        return -1;
    }
    LoadCandidates(key);
    int a, b, c;
    return (int)MatchSpots(rs, 200.f, G - 200.f, a, b, c).size();
}
static void Bind(lua_State* L, uint32_t R, int player) {
    g_bindDone = true;
    DWORD t0 = GetTickCount();
    g_raceDist = RaceDistance(R);
    float s0 = PlayerS(R, player);
    // 16.17: the first deploy poll can come while the player is still behind the start line (route distance a little
    // below 0, e.g. -24 m on Blacklisted): count that as the start, not as "unknown"
    if (s0 < 0 && s0 > -500.f) s0 = 0;
    if (g_raceDist <= 0 || s0 < 0) {
        Log("parked cops: race distance / player position unknown (%.0f / %.0f) - every parked cop starts behind the racers",
            g_raceDist, s0);
        for (int j = 0; j < g_n; ++j) {
            g_slot[j].fallback = true;
            if (g_slot[j].od && Readable(g_slot[j].od, 0x1C)) { g_slot[j].od[0x18] = 0; g_slot[j].od[0x19] = 0; }
        }
        return;
    }
    float remain = g_raceDist - s0;
    LONG ev = g_srEventId;
    RouteLock lk;
    RouteUse(RouteKey(ev));
    int fromFile = g_recFilled;
    // GetPositionAlongRoute from each racer and the player, while the steps look like a road (5-40 m per 20 m asked)
    int fromNative = 0;
    for (int ref = 0; ref <= g_racers; ++ref) {
        int c = ref == 0 ? player : ref;
        if (ref > 0 && c == player) continue;
        cops::Comp k;
        if (!cops::ReadComp(R, c, k) || k.cop || !(k.dtf >= 0 && k.dtf < g_raceDist)) continue;
        float sr = g_raceDist - k.dtf, px = 0, pz = 0;
        for (float d = 20.f; d <= 1500.f && sr + d < g_raceDist; d += 20.f) {
            float p[3];
            double dd = d;
            if (!CallVec(L, kAlongRoute, (double)c, &dd, p, nullptr, 1)) break;
            if (d > 20.f) {
                float gx = p[0] - px, gz = p[2] - pz, g = std::sqrt(gx * gx + gz * gz);
                if (g < 5.f || g > 40.f) break;
            }
            px = p[0]; pz = p[2];
            if (RoutePut(sr + d, p[0], p[1], p[2])) ++fromNative;
        }
    }
    std::vector<Smp> rs;
    for (size_t b = 0; b < g_bins.size(); ++b)
        if (g_bins[b].have) rs.push_back({g_bins[b].x, g_bins[b].y, g_bins[b].z, (b + 0.5f) * kBin});
    int nBins = (int)(g_raceDist / kBin), known = 0;
    for (int b = 0; b < nBins && b < (int)g_bins.size(); ++b) known += g_bins[b].have;
    float coverage = nBins ? 100.f * known / nBins : 0;
    const char* lineSrc = "learned";
    if (coverage < 90.f && g_est.size() > 10) {  // not learned yet: the route estimated from the AI road network
        rs.clear();
        for (const EstPt& e : g_est) rs.push_back({e.x, e.y, e.z, e.s * g_raceDist / g_estTotal});
        lineSrc = "estimated from the road network (route<n>_est.csv)";
    }
    // which competitor holds which placeholder (the competitor order is not the cop list order)
    for (int c = 0; c < 8; ++c) {
        double cd = c;
        lua_settop(L, 0);
        lua_pushnumber(L, cd);
        int n = ((lua_CFunction)0x5490E0)(L);  // GetMidRaceJoinTrigger(competitor)
        double t = n >= 1 ? lua_tonumber(L, -1) : 0;
        lua_settop(L, 0);
        int j = SlotOf(t, kIdBase);
        if (j >= 0) g_slot[j].comp = c;
    }
    LoadCandidates(RouteKey(ev));
    int nNear = 0, nDir = 0, nRange = 0;
    float sMin = std::max(200.f, s0 + 50.f), sMax = g_raceDist - 200.f;
    g_spots = MatchSpots(rs, sMin, sMax, nNear, nDir, nRange);
    g_used.assign(g_spots.size(), 0);
    // even spread: target route distances, the nearest free spot to each
    int K = (int)g_spots.size(), N = g_n;
    std::vector<int> pick;
    if (K <= N) {
        for (int i = 0; i < K; ++i) pick.push_back(i);
    } else {
        for (int i = 0; i < N; ++i) {
            float t = sMin + (i + 0.5f) * (sMax - sMin) / N;
            int bi = -1;
            float bdist = 1e9f;
            for (int k = 0; k < K; ++k) {
                if (g_used[k]) continue;
                float dd = std::fabs(g_spots[k].s - t);
                if (dd < bdist) { bdist = dd; bi = k; }
            }
            if (bi >= 0) { g_used[bi] = 1; pick.push_back(bi); }
        }
        std::sort(pick.begin(), pick.end());
        g_used.assign(K, 0);
    }
    for (int k : pick) g_used[k] = 1;
    for (int j = 0; j < g_n; ++j) {
        Slot& sl = g_slot[j];
        sl.pollS = g_pollFast ? 1.f : 15.f;
        if (j < (int)pick.size()) {
            sl.bound = true;
            sl.sp = g_spots[pick[j]];
        } else {
            sl.fallback = true;
        }
        // a cop with DoIntroCutScene is only added to the pursuit by the intro when the player reaches it: one that
        // starts behind the racers must join silently (OnCopAddedToHotPursuit), or it stays idle at its grid slot
        if (sl.fallback && sl.od && Readable(sl.od, 0x1C)) { sl.od[0x18] = 0; sl.od[0x19] = 0; }
    }
    Log("parked cops: race line %s; route %ld learned for %.0f %% of its %.0f m (%d points learned so far, %d from GetPositionAlongRoute; "
        "player at %.0f m, %.0f m left) in %lu ms; %d points in %s: %d near the line, %d facing the race, "
        "%d in range (%.0f-%.0f m) -> %d spots%s", lineSrc, (long)RouteKey(ev), coverage, g_raceDist, fromFile, fromNative, s0, remain,
        (unsigned long)(GetTickCount() - t0), (int)g_cands.size(), FileNameOf(g_candPath), nNear, nDir, nRange, sMin, sMax, K,
        coverage < 90.f && g_est.size() <= 10 ? " - no estimated line either: the route is learned while racing (any Single Race mode on it)" : "");
    for (int j = 0; j < g_n; ++j) {
        const Slot& sl = g_slot[j];
        if (sl.bound) {
            const Cand& c = g_cands[sl.sp.cand];
            Log("parked cops: cop %d -> point #%u at (%.1f, %.1f, %.1f), %.0f m into the route (%.0f m from the line)", sl.comp,
                c.id, c.x, c.y, c.z, sl.sp.s, sl.sp.lat);
        } else {
            Log("parked cops: cop %d -> no spot left - starts behind the racers (its grid slot)", sl.comp);
        }
    }
}

static bool Active() { return g_hooked && E.singleRace && g_srMode == kHotPursuit && g_n > 0; }

static int __cdecl Hook_Dist(lua_State* L) {
    if (!Active() || lua_gettop(L) < 1 || lua_type(L, 1) != 3 /* LUA_TNUMBER */) return g_origDist(L);
    int j = SlotOf(lua_tonumber(L, 1), kIdBase);
    if (j < 0) return g_origDist(L);
    uint32_t R = cops::RdU(cops::kRootPtr);
    int player = R ? (int)cops::RdU(R + 0x5F04, 0xFFFFFFFF) : -1;
    double result = 1e6;
    if (R && player >= 0 && player < 8) {
        if (g_bindDone && g_bindEvent != E.number) {  // restarted: choose again
            for (int k = 0; k < g_n; ++k) {
                Slot& t = g_slot[k];
                t.bound = t.fallback = t.deployed = false;
                t.lastPoll = 0;
            }
            g_bindDone = false;
            g_vS = -1; g_vT = 0; g_v = 40.f;
        }
        if (!g_bindDone) { g_bindEvent = E.number; Bind(L, R, player); }
        Slot& sl = g_slot[j];
        DWORD now = GetTickCount();
        float sp = PlayerS(R, player);
        if (sl.lastPoll) {
            float iv = (now - sl.lastPoll) / 1000.f;
            if (iv > 0.05f && iv < 60.f) sl.pollS = iv;
        }
        sl.lastPoll = now;
        if (sp >= 0) {  // player speed along the route
            if (g_vS >= 0 && now - g_vT > 200) {
                float v = (sp - g_vS) / ((now - g_vT) / 1000.f);
                if (v >= 0 && v < 120.f) g_v = v;
            }
            if (now - g_vT > 200) { g_vS = sp; g_vT = now; }
        }
        if (sl.fallback || sl.deployed) {
            result = 0;
        } else if (sl.bound && sp >= 0) {
            float ahead = sl.sp.s - sp;
            if (ahead < 60.f) {  // passed (or nearly) without a deploy: the next free spot at least 250 m ahead
                int nk = -1;
                for (int k = 0; k < (int)g_spots.size(); ++k)
                    if (!g_used[k] && g_spots[k].s - sp >= 250.f) { nk = k; break; }
                Log("parked cops: cop %d's spot (%.0f m into the route) was passed before the cop was placed (player at %.0f m, "
                    "polls %.1f s apart) - %s", sl.comp, sl.sp.s, sp, sl.pollS, nk >= 0 ? "moved to the next free spot" : "no free spot left, starts behind");
                if (nk >= 0) { g_used[nk] = 1; sl.sp = g_spots[nk]; ahead = sl.sp.s - sp; }
                else {
                    sl.bound = false; sl.fallback = true; ahead = 0;
                    if (sl.od && Readable(sl.od, 0x1C)) { sl.od[0x18] = 0; sl.od[0x19] = 0; }
                }
            }
            float window = 350.f + g_v * sl.pollS * 1.2f;
            if (window > 1500.f) window = 1500.f;
            if (sl.fallback || ahead <= window) {
                result = 0;
                if (!sl.fallback)
                    Log("parked cops: %6.1f s  cop %d placed at its spot (%.0f m ahead of the player along the route, player %.0f km/h, "
                        "deploy polls %.1f s apart)", cops::Secs(), sl.comp, ahead, g_v * 3.6f, sl.pollS);
            } else {
                result = ahead;
            }
        } else if (sl.bound) {
            result = 1e6;
        }
        if (result == 0 && sl.fallback && !sl.deployed)
            Log("parked cops: %6.1f s  cop %d deployed at its grid slot (no spot)", cops::Secs(), sl.comp);
        if (result == 0) sl.deployed = true;
    }
    lua_settop(L, 0);
    lua_pushnumber(L, result);
    return 1;
}

static int __cdecl Hook_First(lua_State* L) {
    if (!Active() || lua_gettop(L) < 1 || lua_type(L, 1) != 3) return g_origFirst(L);
    int j = SlotOf(lua_tonumber(L, 1), kIdBase);
    if (j < 0) return g_origFirst(L);
    lua_settop(L, 0);
    lua_pushnumber(L, kIdxBase + j);
    return 1;
}

// pushes a {x, y, z} table the way the game's vector natives do (0x54EB90: thiscall(obj {?, count, L}, float4*), ret 4)
static int PushVec(lua_State* L, float x, float y, float z) {
    struct { uint32_t a; int count; lua_State* L; } obj = {0, 0, L};
    uint8_t vb[32];  // 16-byte aligned by hand (0x54EB90 reads it with movaps; the stack is only 4-byte aligned)
    float* v = (float*)(((uintptr_t)vb + 15) & ~(uintptr_t)15);
    v[0] = x; v[1] = y; v[2] = z; v[3] = 0;
    typedef void(__fastcall * push_t)(void*, void*, float*);
    lua_settop(L, 0);
    ((push_t)0x54EB90)(&obj, nullptr, v);
    return obj.count;
}

static bool SlotVec(lua_State* L, int j, bool dir, float out[3]) {
    const Slot& sl = g_slot[j];
    if (sl.bound) {
        if (dir) { out[0] = sl.sp.dx; out[1] = 0; out[2] = sl.sp.dz; }
        else { out[0] = sl.sp.x; out[1] = sl.sp.y; out[2] = sl.sp.z; }
        return true;
    }
    float o[3];
    if (!CallVec(L, dir ? kCutDir : kCutPos, (double)sl.comp, nullptr, o, nullptr)) return false;
    memcpy(out, o, sizeof o);
    return true;
}

static int VecHook(lua_State* L, bool dir, lua_CFunction orig) {
    if (!Active() || lua_gettop(L) < 1 || lua_type(L, 1) != 3) return orig(L);
    int j = SlotOf(lua_tonumber(L, 1), kIdxBase);
    if (j < 0) return orig(L);
    float v[3];
    if (!SlotVec(L, j, dir, v)) {
        Log("parked cops: no %s for cop %d - (0, 0, 0)", dir ? "direction" : "position", g_slot[j].comp);
        v[0] = v[1] = v[2] = 0;
        if (dir) v[2] = 1;
    }
    if (!dir) Log("parked cops: cop %d spawns at (%.1f, %.1f, %.1f)", g_slot[j].comp, v[0], v[1], v[2]);
    return PushVec(L, v[0], v[1], v[2]);
}
static int __cdecl Hook_Pos(lua_State* L) { return VecHook(L, false, g_origPos); }
static int __cdecl Hook_Dir(lua_State* L) { return VecHook(L, true, g_origDir); }
}  // namespace parked
static float RouteMetres(LONG ev) { return parked::Metres(ev); }

// At launch (event record written): the last `parked` cop entries get placeholder spawn triggers, the rest 0.
static void ParkedCopsAtLaunch(uint8_t* copList, int cops, int racers, int parked) {
    using namespace parked;
    memset(g_slot, 0, sizeof g_slot);
    g_n = 0;
    g_bindDone = false;
    g_vS = -1; g_vT = 0; g_v = 40.f;
    g_racers = racers;
    g_cops = cops;
    if (!g_hooked) parked = 0;
    if (parked > kMax) parked = kMax;
    // 16.18: only as many cops are parked as the route has spots from the start line; the others start behind the
    // racers as usual, so they are in the intro and chase from the start (before, they waited for the first deploy
    // poll after the intro and then appeared at their grid slots)
    if (parked > 0) {
        float len = 0;
        int k = LaunchSpotCount(RouteKey(g_srEventId), &len);
        if (k < parked) {
            Log("parked cops: %d parked asked, the route has %s from the start line - %d parked, %d start behind the racers",
                parked, k < 0 ? "no race line / no points" : (std::to_string(k) + " spot(s)").c_str(), k < 0 ? 0 : k,
                cops - (k < 0 ? 0 : k));
            parked = k < 0 ? 0 : k;
        }
    }
    uint32_t ap = *(uint32_t*)copList;
    int done = 0;
    for (int k = 0; k < cops; ++k) {
        uint32_t inst = Readable((void*)(ap + 4 * k), 4) ? *(uint32_t*)(ap + 4 * k) : 0;
        if (!inst || !Readable((void*)inst, 0x40) || *(uint32_t*)(inst + 0xC) != 0x1987C43D) break;
        uint8_t* od = (uint8_t*)(inst + 0x20);
        int j = k - (cops - parked);
        *(float*)(od + 4) = 0.f;
        *(uint32_t*)(od + 8) = j >= 0 ? kIdBase + (uint32_t)j : 0;
        // +0x18 HasToActivateOnPlayer, +0x19 DoIntroCutScene: as most career trigger cops have them (the "new unit"
        // intro instead of a silent join); 0 for the cops that start behind the racers (as the Single Race events have)
        od[0x18] = j >= 0 ? 1 : 0;
        od[0x19] = j >= 0 ? 1 : 0;
        if (j >= 0) {
            g_slot[j].od = od;
            g_slot[j].comp = 1 + racers + k;
            g_slot[j].pollS = g_pollFast ? 1.f : 15.f;
            ++done;
        }
    }
    g_n = done;
    if (parked) Log("parked cops: %d of %d cops wait along the route (competitors %d-%d); spots are chosen when the race starts",
                    done, cops, 1 + racers + cops - done, racers + cops);
}

static void InstallParkedCops() {
    using namespace parked;
    InitializeCriticalSection(&g_routeLock);
    CreateThread(nullptr, 0, RouteThread, nullptr, 0, nullptr);
    int ok = PatchSiteChained(kDistReg, (uint32_t)&Hook_Dist, &g_origDist) + PatchSiteChained(kFirstReg, (uint32_t)&Hook_First, &g_origFirst) +
             PatchSiteChained(kPosReg, (uint32_t)&Hook_Pos, &g_origPos) + PatchSiteChained(kDirReg, (uint32_t)&Hook_Dir, &g_origDir);
    g_hooked = ok == 4;  // all or nothing (a hooked site passes everything on while this is off)
    Log("parked cops: trigger natives %s (%d of 4: GetTriggerDistanceFromPlayer, GetFirstTriggerIndex, GetTriggerPosition, "
        "GetTriggerDirection); points per route from scripts\\routes\\route<n>_cops.csv; ini [HotPursuit] ParkedCops",
        ok == 4 ? "hooked" : "NOT all hooked - parked cops off", ok);
}

// The deploy task (Primitive_AI.UpdateDeployAI) waits 15 s between its checks (it returns 0, 15): at racing speed a
// player covers a kilometre between two checks, so a trigger cop is usually placed far too early or the player has
// passed it. In Single Race Hot Pursuit the constant is set to 1 s in the loaded script (the function prototype's
// constant 47 of 56, checked: constant 0 is the string "Deployed"); every other event gets the original 15 s back.
static void DeployPollPatch(lua_State* L, bool fast) {
    static void(__cdecl* const lua_getfield_)(lua_State*, int, const char*) = (void(__cdecl*)(lua_State*, int, const char*))0xB426E0;
    static const void*(__cdecl* const lua_topointer_)(lua_State*, int) = (const void*(__cdecl*)(lua_State*, int))0xB42210;
    static int lastState = -1;
    if (lastState == (int)fast) return;
    int top = lua_gettop(L);
    lua_getfield_(L, -10002 /* LUA_GLOBALSINDEX */, "Primitive_AI");
    const char* why = nullptr;
    uint8_t* kv = nullptr;
    if (lua_type(L, -1) != 5) why = "no Primitive_AI table";
    else {
        lua_getfield_(L, -1, "UpdateDeployAI");
        uint8_t* cl = lua_type(L, -1) == 6 ? (uint8_t*)lua_topointer_(L, -1) : nullptr;
        if (!cl || !Readable(cl, 0x14) || cl[6] != 0) why = "UpdateDeployAI is not a Lua function";
        else {
            uint8_t* pr = *(uint8_t**)(cl + 0x10);
            if (!pr || !Readable(pr, 0x30)) why = "no prototype";
            else {
                uint8_t* k = *(uint8_t**)(pr + 8);
                int sizek = *(int*)(pr + 0x28);
                if (sizek != 56 || !k || !Readable(k, 56 * 16)) why = "constant table differs";
                else if (*(int*)(k + 8) != 4 || *(int*)(k + 47 * 16 + 8) != 3) why = "constant types differ";
                else {
                    double v = *(double*)(k + 47 * 16);
                    if (v != 15.0 && v != 1.0) why = "constant 47 is not 15 / 1";
                    else kv = k + 47 * 16;
                }
            }
        }
    }
    lua_settop(L, top);
    if (!kv) { Log("parked cops: deploy check interval not changed (%s)", why); lastState = (int)fast; parked::g_pollFast = false; return; }
    *(double*)kv = fast ? 1.0 : 15.0;
    lastState = (int)fast;
    parked::g_pollFast = fast;
    Log("parked cops: deploy check interval %s", fast ? "1 s (Single Race Hot Pursuit)" : "15 s (the game's own)");
}
