// ===================================================================== rain everywhere (16.20)
// Port of the NFSHPR helper 59 rain.inc (claude/rain-visibility.md) to NFS11.exe 1.0.5.0 (32-bit).
//
// Falling rain is not global: the world units (SEACREST\TRK_UNIT*_GR.BNDL) place AmbFX_Volume_RainDrops_* objects that
// spawn the rain BearEffect 487437 / 487454 (GLOBALEFFECTS.BNDL), and only the southern loop has them. Elsewhere a
// rainy event has wet roads but no drops.
//  * While a Single Race event runs with Weather Rain or Storm + Rain, one instance of the heavy-rain effect 487437 is
//    kept on the gameplay camera, through the game's own ambient-effect pool. Weather Storm = thunder without rain.
//  * Paused while the game has a rain or snow effect of its own in the pool (vanilla rain areas are not doubled; the
//    snowy mountains keep their snow), and while the camera is under a roof: a worker thread loads the map collision
//    around the camera (as the safe cop respawn) and looks straight up; any surface 0.3-40 m above the camera =
//    covered (tunnels, overpasses, low bridges). Covered at once, open again after 0.3 s.
//  * ini [Conditions] RainEverywhere=1 (default); 0 = only the game's own rain areas. Re-read every second.
// Game internals (NFS11.exe, read from the code; checked at start-up):
//  * Pool: G = [0xE1B478] (writers set bit 3 of the byte at [G] around changes: 0x740A46, 0x5DCD61), pool = G+0x10:
//    128 u32 handles (low 12 bits = slot, 0xFFF = free), 128 entries of 0xB0 at pool+0x200: +0x00 transform,
//    +0x40 velocity, +0x50 intensity, +0xA0 resource {record, offset}, +0xA8 flags (bit 0 live, bit 1 emitting),
//    +0xA9 type, +0xAC actor (init 0x77DAC0, render side 0x781450 reads them through scene+0x1A0).
//    Add 0x782F50 thiscall(pool, u32* out, transform*, velocity*, record, offset, actor), ret 0x18 (transform and
//    velocity read with movaps: 16-byte aligned). Remove 0x77EF10 thiscall(pool, u32* handle). IsValid 0x782F10
//    thiscall(pool, u32* handle) = live bit.
//  * Effect record: +0x00 u64 id | 1<<56, +0x28 data (the effect's data starts 0A 00 44 00 ... "Transform" at +0x1C,
//    as in Remastered); found once by a memory search.
//  * Camera (Lua GetGameplayCameraPosition 0x547120): C = [[0xE25274]+4], cam = [C+0x2D80+4*[C+0x2DB8]], pos = cam+0x40.
//  * Tick: after the camera manager update 0x405910 (vtable slot 0xCBB430, every frame; the hook chains to whatever
//    is in the slot). Only on the thread that runs the Lua natives (else nothing is done and it is logged).
namespace rain {

static const uint32_t kG = 0xE1B478, kAdd = 0x782F50, kRemove = 0x77EF10, kIsValid = 0x782F10;
static const uint32_t kCamSlot = 0xCBB430, kCamUpdate = 0x405910, kCamGlobal = 0xE25274;
static const uint32_t kRainEffectId = 487437;
static const uint32_t kOwnRainIds[] = {487437, 487454};
static const uint32_t kSnowIds[] = {410169, 410233, 659254};
static const uint32_t kEntry = 0x200, kEntrySize = 0xB0, kOffRec = 0xA0, kOffFlags = 0xA8;

typedef uint32_t*(__fastcall* Add_t)(uint32_t pool, void*, uint32_t* out, const float* transform, const float* velocity,
                                     uint32_t rec, uint32_t offset, uint32_t actor);
typedef void(__fastcall* Remove_t)(uint32_t pool, void*, const uint32_t* handle);
typedef bool(__fastcall* IsValid_t)(uint32_t pool, void*, const uint32_t* handle);
typedef void(__fastcall* CamUpdate_t)(void* self, void* edx);

static CamUpdate_t g_origCamUpdate;
static bool g_codeOk;

static volatile LONG g_cfgEnabled = 1;  // ini [Conditions] RainEverywhere (worker)
static volatile LONG g_active;          // the tick wants rain now (game thread -> worker)
static volatile LONG g_covered;         // a roof above the camera (worker -> game thread)
static volatile float g_roofGap;
static CRITICAL_SECTION g_camLock;
static float g_cam[3];
static LONG g_camSeq;

static volatile uint32_t g_rainRes;
static volatile LONG g_rainResSearch;  // 1 searching, 2 searched / not found
static uint32_t g_handle = 0xFFF;      // game thread only
static bool g_emitting;
static int g_state = -1;
static int g_lastEvent = -2;
static bool g_wrongThreadLogged;
static ULONGLONG g_ticks, g_tickT0;
static bool g_tickRateLogged;

static void Log(const char* fmt, ...) {
    char buf[900];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    ::Log("rain: %s", buf);
}

static bool SafeRead(uint32_t a, void* dst, size_t n) {
    SIZE_T got = 0;
    return a && ReadProcessMemory(GetCurrentProcess(), (const void*)(uintptr_t)a, dst, n, &got) && got == n;
}
static uint32_t RdU(uint32_t a) { uint32_t v = 0; return SafeRead(a, &v, 4) ? v : 0; }
static bool Bytes(uint32_t a, const char* hex) {
    uint8_t want[64], got[64];
    size_t n = 0;
    for (const char* p = hex; p[0] && p[1] && n < sizeof want; p += (p[2] == ' ' ? 3 : 2)) {
        unsigned v;
        if (sscanf(p, "%2x", &v) != 1) return false;
        want[n++] = (uint8_t)v;
    }
    return SafeRead(a, got, n) && !memcmp(want, got, n);
}

// ---------------------------------------------------------------- checks (the code is not encrypted: at start-up)
static bool CodeChecks() {
    return Bytes(kIsValid, "8b 44 24 04 8b 00 8b d0 81 e2 ff 0f 00 00 81 fa ff 0f 00 00") &&
           Bytes(0x782F35, "25 ff 0f 00 00 69 c0 b0 00 00 00 8a 84 08 a8 02 00 00 24 01") &&
           Bytes(kRemove, "8b 44 24 04 8b 00 25 ff 0f 00 00 69 c0 b0 00 00 00 8d 84 08 00 02 00 00 33 c9") &&
           Bytes(kAdd, "51 56 57 8d 44 24 08 50 8b f1 e8 f1 6b 00 00") &&
           Bytes(0x782F90, "8d 8c 30 00 02 00 00 e8 24 ab ff ff") && Bytes(0x782FA5, "c2 18 00") &&
           Bytes(0x77DAC0, "55 8b ec 83 e4 f0 8b 45 08 8b 55 0c 89 81 a0 00 00 00 8b 45 18 89 81 ac 00 00 00") &&
           Bytes(0x740A46, "8b 3d 78 b4 e1 00 80 0f 08") && Bytes(0x5DCD61, "a1 78 b4 e1 00 80 08 08") &&
           Bytes(0x7819BF, "8b 43 14 3d 0d 70 07 00 74 07 3d 1e 70 07 00") &&
           Bytes(0x54713A, "a1 74 52 e2 00 8b 40 04 8b 88 b8 2d 00 00 8b 94 88 80 2d 00 00 0f 28 42 40");
}

// ---------------------------------------------------------------- the rain effect's resource record
static bool ResourceOk(uint32_t rec) {
    uint64_t id = 0;
    uint8_t head[0x26];
    if (!rec || (rec & 3) || !SafeRead(rec, &id, 8) || id != ((1ull << 56) | kRainEffectId)) return false;
    uint32_t data = RdU(rec + 0x28);
    if (!data || !SafeRead(data, head, sizeof head)) return false;
    return head[0] == 0x0A && head[1] == 0 && head[2] == 0x44 && head[3] == 0 && !memcmp(head + 0x1C, "Transform", 9);
}

static uint32_t ScanForResource() {
    const size_t kChunk = 1 << 20;
    uint8_t* buf = (uint8_t*)VirtualAlloc(nullptr, kChunk, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    uint32_t found = 0;
    MEMORY_BASIC_INFORMATION mbi;
    for (uintptr_t a = 0x10000; buf && !found && VirtualQuery((void*)a, &mbi, sizeof mbi) == sizeof mbi;
         a = (uintptr_t)mbi.BaseAddress + mbi.RegionSize) {
        if ((uintptr_t)mbi.BaseAddress + mbi.RegionSize <= a) break;
        if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_GUARD | PAGE_NOACCESS | PAGE_NOCACHE | PAGE_WRITECOMBINE)) ||
            mbi.Type == MEM_IMAGE || !(mbi.Protect & (PAGE_READWRITE | PAGE_EXECUTE_READWRITE)) || (uint8_t*)mbi.BaseAddress == buf)
            continue;
        uintptr_t base = (uintptr_t)mbi.BaseAddress, end = base + mbi.RegionSize;
        for (uintptr_t c = base; c < end && !found; c += kChunk) {
            size_t len = end - c < kChunk ? end - c : kChunk;
            SIZE_T got = 0;
            if (!ReadProcessMemory(GetCurrentProcess(), (void*)c, buf, len, &got) || got < 16) continue;
            for (size_t i = 0; i + 8 <= got; i += 4)
                if (*(uint32_t*)(buf + i) == kRainEffectId && *(uint32_t*)(buf + i + 4) == 0x01000000 && ResourceOk((uint32_t)(c + i))) {
                    found = (uint32_t)(c + i);
                    break;
                }
        }
    }
    if (buf) VirtualFree(buf, 0, MEM_RELEASE);
    return found;
}

static DWORD WINAPI ResourceThread(LPVOID) {
    DWORD t0 = GetTickCount();
    uint32_t r = ScanForResource();
    g_rainRes = r;
    Log("effect record %u %s at %08X (%lu ms)", kRainEffectId, r ? "found" : "not found", r, GetTickCount() - t0);
    InterlockedExchange(&g_rainResSearch, r ? 0 : 2);
    return 0;
}

static void StartResourceSearch() {
    if (g_rainRes && ResourceOk(g_rainRes)) return;
    g_rainRes = 0;
    if (InterlockedCompareExchange(&g_rainResSearch, 1, 0) != 0) return;
    HANDLE t = CreateThread(nullptr, 0, ResourceThread, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
    else InterlockedExchange(&g_rainResSearch, 0);
}

// ---------------------------------------------------------------- game state
static bool CameraPosition(float* pos) {
    uint32_t C = RdU(RdU(kCamGlobal) + 4);
    if (!C) return false;
    uint32_t idx = RdU(C + 0x2DB8);
    if (idx >= 14) return false;
    uint32_t cam = RdU(C + 0x2D80 + 4 * idx);
    if (!cam || !SafeRead(cam + 0x40, pos, 12)) return false;
    for (int k = 0; k < 3; ++k)
        if (!(pos[k] > -100000.0f && pos[k] < 100000.0f)) return false;
    return pos[0] != 0.0f || pos[1] != 0.0f || pos[2] != 0.0f;
}

// The player's car (as the cop tracker reads it); false while loading / in the menus.
static bool PlayerCar(float* p) {
    uint32_t R = cops::RdU(cops::kRootPtr);
    if (!R) return false;
    int player = (int)cops::RdU(R + 0x5F04, 0xFFFFFFFF);
    cops::Comp c;
    if (player < 0 || player >= cops::kMaxComp || !cops::ReadComp(R, player, c) || !c.posOk) return false;
    p[0] = c.x; p[1] = c.y; p[2] = c.z;
    return true;
}

static uint32_t Pool() { uint32_t g = RdU(kG); return g ? g + 0x10 : 0; }

// 1 = another rain effect is live in the pool, 2 = a snow effect, 0 = neither.
static uint8_t g_poolCopy[kEntry + 128 * kEntrySize];  // one read per frame (game thread only)
static int VanillaWeatherEffect(uint32_t pool) {
    if (!SafeRead(pool, g_poolCopy, sizeof g_poolCopy)) return 0;
    const uint32_t* handles = (const uint32_t*)g_poolCopy;
    int found = 0;
    for (int i = 0; i < 128; ++i) {
        uint32_t h = handles[i];
        if ((h & 0xFFF) == 0xFFF || (h & 0xFFF) != (uint32_t)i) continue;
        if ((g_handle & 0xFFF) != 0xFFF && h == g_handle) continue;
        const uint8_t* e = g_poolCopy + kEntry + i * kEntrySize;
        if (!(e[kOffFlags] & 1)) continue;
        uint32_t rec = *(const uint32_t*)(e + kOffRec), id = rec ? RdU(rec) : 0;
        if (!id) continue;
        for (uint32_t s : kSnowIds)
            if (id == s) return 2;
        for (uint32_t r : kOwnRainIds)
            if (id == r) found = 1;
    }
    return found;
}

enum { kStopped, kFalling, kPausedVanilla, kPausedSnow, kPausedRoof, kWaitRecord, kAddFailed };
static void LogState(int s, const float* p) {
    if (s == g_state) return;
    g_state = s;
    static const char* const kText[] = {"stopped", "falling around the camera", "paused (the game's own rain is here)",
                                        "paused (snow area)", "paused (under a roof)", "waiting for the effect record",
                                        "could not add the effect"};
    if (p && s == kPausedRoof) Log("%s at (%.0f, %.0f, %.0f), roof %.1f m above the camera", kText[s], p[0], p[1], p[2], g_roofGap);
    else if (p) Log("%s at (%.0f, %.0f, %.0f)", kText[s], p[0], p[1], p[2]);
    else Log("%s", kText[s]);
}

static void Lock(uint32_t pool, bool on) {
    volatile uint8_t* g = (volatile uint8_t*)(uintptr_t)(pool - 0x10);
    if (on) *g |= 8;
    else *g &= (uint8_t)~8;
}

static void Release(uint32_t pool) {
    if ((g_handle & 0xFFF) == 0xFFF) return;
    if (((IsValid_t)kIsValid)(pool, nullptr, &g_handle)) {
        Lock(pool, true);
        ((Remove_t)kRemove)(pool, nullptr, &g_handle);
        Lock(pool, false);
    }
    g_handle = 0xFFF;
    g_emitting = false;
    LogState(kStopped, nullptr);
}

// Every frame, after the camera update.
static void Tick() {
    uint32_t pool = Pool();
    if (!pool) return;
    int weather = g_set.weather;
    bool rainy = weather == kRain || weather == kStormRain;
    bool sr = E.singleRace && !SR_PickerVisible();
    float p[3], car[3];
    static bool s_nearCar;
    static DWORD s_carCheckAt;
    bool inRace = sr && CameraPosition(p);
    if (inRace && GetTickCount() - s_carCheckAt >= 250) {  // the camera near the player's car: racing, not a menu scene
        s_carCheckAt = GetTickCount();
        s_nearCar = PlayerCar(car);
        if (s_nearCar) {
            float dx = p[0] - car[0], dy = p[1] - car[1], dz = p[2] - car[2];
            s_nearCar = dx * dx + dy * dy + dz * dz < 300.f * 300.f;
        }
    }
    if (!sr) s_nearCar = false;
    inRace = inRace && s_nearCar;
    int ev = sr ? (int)g_srEventId : -1;
    if (ev != g_lastEvent && inRace) {
        g_lastEvent = ev;
        Log("Single Race event %d: weather %s, rain everywhere %s", ev, kWeatherLabels[weather],
            !g_cfgEnabled ? "off in the ini" : rainy ? "on" : "not needed");
    }
    if (!sr) g_lastEvent = -2;
    bool want = g_cfgEnabled && rainy && inRace;
    if (want && g_rainLuaThread && GetCurrentThreadId() != g_rainLuaThread) {
        if (!g_wrongThreadLogged) {
            g_wrongThreadLogged = true;
            Log("the camera update runs on thread %lu, the Lua natives on %lu - rain left alone", GetCurrentThreadId(), g_rainLuaThread);
        }
        want = false;
    }
    if (!want) {
        InterlockedExchange(&g_active, 0);
        Release(pool);
        return;
    }
    ULONGLONG now = GetTickCount64();
    if (!g_tickT0) g_tickT0 = now;
    ++g_ticks;
    if (!g_tickRateLogged && now - g_tickT0 >= 5000) {
        g_tickRateLogged = true;
        Log("%llu updates in %.1f s (thread %lu)", (unsigned long long)g_ticks, (now - g_tickT0) / 1000.0, GetCurrentThreadId());
    }
    EnterCriticalSection(&g_camLock);
    memcpy(g_cam, p, sizeof p);
    ++g_camSeq;
    LeaveCriticalSection(&g_camLock);
    InterlockedExchange(&g_active, 1);

    uint32_t res = g_rainRes;
    if (!res || !ResourceOk(res)) {
        if (g_rainResSearch == 0) StartResourceSearch();
        LogState(kWaitRecord, nullptr);
        return;
    }
    int vanilla = VanillaWeatherEffect(pool);
    bool covered = g_covered != 0;
    bool emit = vanilla == 0 && !covered;
    int state = vanilla == 2 ? kPausedSnow : vanilla == 1 ? kPausedVanilla : covered ? kPausedRoof : kFalling;
    alignas(16) float m[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, p[0], p[1], p[2], 1};
    alignas(16) float vel[4] = {0, 0, 0, 0};
    if ((g_handle & 0xFFF) == 0xFFF || !((IsValid_t)kIsValid)(pool, nullptr, &g_handle)) {
        g_handle = 0xFFF;
        if (!emit) {
            LogState(state, p);
            return;
        }
        uint32_t h = 0xFFF;
        Lock(pool, true);
        ((Add_t)kAdd)(pool, nullptr, &h, m, vel, res, 0, 0);
        Lock(pool, false);
        if ((h & 0xFFF) == 0xFFF) {
            LogState(kAddFailed, p);
            return;
        }
        g_handle = h;
        g_emitting = true;
        Log("effect instance added (pool slot %u)", h & 0xFFF);
        LogState(kFalling, p);
        return;
    }
    uint8_t* e = (uint8_t*)(uintptr_t)(pool + kEntry + (g_handle & 0xFFF) * kEntrySize);
    Lock(pool, true);
    memcpy(e, m, sizeof m);
    memset(e + 0x40, 0, 16);
    *(float*)(e + 0x50) = emit ? 1.0f : 0.0f;  // under a roof: no new drops at once
    if (emit != g_emitting) {
        if (emit) e[kOffFlags] |= 2;
        else e[kOffFlags] &= (uint8_t)~2;
        g_emitting = emit;
    }
    Lock(pool, false);
    LogState(state, p);
}

static void __fastcall Hook_CamUpdate(void* self, void* edx) {
    g_origCamUpdate(self, edx);
    if (g_codeOk) Tick();
}

// ---------------------------------------------------------------- map collision (own index and world; worker thread)
struct UnitInfo { std::string path; float mn[2], mx[2]; };
static std::vector<UnitInfo> g_units;
static bool g_indexTried;
struct CachedUnit { int unit; std::vector<uint8_t> psl; DWORD used; };
static std::vector<CachedUnit> g_cache;
static const size_t kCacheMax = 6;  // a 32-bit process: the safe cop respawn keeps its own 12
static mt::World* g_world;
static std::vector<int> g_worldUnits;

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
    if (h == INVALID_HANDLE_VALUE) { Log("tunnel check: no SEACREST\\TRK_UNIT*_GR.BNDL found - rain falls under roofs too"); return; }
    std::vector<std::string> names;
    do names.push_back(fd.cFileName); while (FindNextFileA(h, &fd));
    FindClose(h);
    int bad = 0;
    for (auto& n : names) {
        std::string upd = game + "update\\SEACREST\\" + n, base = game + "SEACREST\\" + n;
        std::string path = GetFileAttributesA(upd.c_str()) != INVALID_FILE_ATTRIBUTES ? upd : base;
        std::vector<uint8_t> hdr;
        if (!saferesp::ReadPsl(path, true, hdr) || hdr.size() < 0x20) { ++bad; continue; }
        float mn[3], mx[3];
        memcpy(mn, &hdr[0], 12);
        memcpy(mx, &hdr[0x10], 12);
        UnitInfo u;
        u.path = path;
        u.mn[0] = mn[0]; u.mn[1] = mn[2]; u.mx[0] = mx[0]; u.mx[1] = mx[2];
        g_units.push_back(u);
    }
    Log("tunnel check: collision index of %d map units (%d unreadable) built in %lu ms", (int)g_units.size(), bad,
        GetTickCount() - t0);
}

static bool WorldFor(float x0, float z0, float x1, float z1) {
    std::vector<int> need;
    for (int i = 0; i < (int)g_units.size(); ++i) {
        const UnitInfo& u = g_units[i];
        if (u.mx[0] >= x0 && u.mn[0] <= x1 && u.mx[1] >= z0 && u.mn[1] <= z1) need.push_back(i);
    }
    if (need.empty()) return false;
    if (g_world && need == g_worldUnits) return true;
    DWORD t0 = GetTickCount();
    int loaded = 0;
    for (int i : need) {
        bool have = false;
        for (auto& k : g_cache) if (k.unit == i) { have = true; k.used = GetTickCount(); }
        if (have) continue;
        CachedUnit n;
        n.unit = i;
        n.used = GetTickCount();
        if (!saferesp::ReadPsl(g_units[i].path, false, n.psl)) { Log("tunnel check: cannot read %s", g_units[i].path.c_str()); continue; }
        while (g_cache.size() >= kCacheMax) {
            size_t old = g_cache.size();
            for (size_t k = 0; k < g_cache.size(); ++k) {
                bool inUse = std::find(need.begin(), need.end(), g_cache[k].unit) != need.end();
                if (!inUse && (old == g_cache.size() || g_cache[k].used < g_cache[old].used)) old = k;
            }
            if (old == g_cache.size()) break;
            g_cache.erase(g_cache.begin() + old);
        }
        g_cache.push_back(std::move(n));
        ++loaded;
    }
    delete g_world;
    g_world = new mt::World();
    for (int i : need)
        for (auto& k : g_cache)
            if (k.unit == i) {
                std::string err;
                if (!g_world->addPsl(k.psl.data(), k.psl.size(), g_units[i].path, err))
                    Log("tunnel check: collision of %s not understood (%s)", g_units[i].path.c_str(), err.c_str());
            }
    g_world->buildGrid();
    g_worldUnits = need;
    DWORD ms = GetTickCount() - t0;
    if (ms > 50) Log("tunnel check: collision for %d map unit(s) (%d read) ready in %lu ms", (int)need.size(), loaded, ms);
    return true;
}

// Is there a surface 0.3-40 m straight above (x, y, z)? gap = distance to the lowest one.
static const float kRoofMin = 0.3f, kRoofMax = 40.0f;  // a bridge higher than 40 m lets the rain through
static bool RoofAbove(float x, float y, float z, float& gap) {
    if (!WorldFor(x - 4, z - 4, x + 4, z + 4)) return false;
    std::vector<mt::Hit> hits;
    g_world->groundHits(x, z, hits);
    bool found = false;
    for (const mt::Hit& h : hits) {
        float d = h.y - y;
        if (d >= kRoofMin && d <= kRoofMax && (!found || d < gap)) { gap = d; found = true; }
    }
    return found;
}

static void ReadConfig(bool log) {
    LONG en = GetPrivateProfileIntA("Conditions", "RainEverywhere", 1, g_ini) != 0;
    if (InterlockedExchange(&g_cfgEnabled, en) != en || log) Log("ini: RainEverywhere=%ld", en);
}

static DWORD WINAPI Worker(LPVOID) {
    ReadConfig(true);
    DWORD lastIni = GetTickCount();
    LONG seen = -1;
    int clearRuns = 0;
    for (;;) {
        Sleep(100);
        if (GetTickCount() - lastIni >= 1000) {
            lastIni = GetTickCount();
            ReadConfig(false);
        }
        if (!g_active) {
            if (g_covered) InterlockedExchange(&g_covered, 0);
            clearRuns = 0;
            continue;
        }
        float p[3];
        LONG seq;
        EnterCriticalSection(&g_camLock);
        memcpy(p, g_cam, sizeof p);
        seq = g_camSeq;
        LeaveCriticalSection(&g_camLock);
        if (seq == seen) continue;
        seen = seq;
        BuildIndex();
        float gap = 0;
        if (RoofAbove(p[0], p[1], p[2], gap)) {
            g_roofGap = gap;
            clearRuns = 0;
            InterlockedExchange(&g_covered, 1);
        } else if (g_covered && ++clearRuns >= 3) {  // 0.3 s in the open before the rain comes back
            InterlockedExchange(&g_covered, 0);
            clearRuns = 0;
        }
    }
}

}  // namespace rain

static void InstallRain() {
    using rain::kCamSlot;
    using rain::kCamUpdate;
    InitializeCriticalSection(&rain::g_camLock);
    if (!rain::CodeChecks()) {
        Log("rain everywhere: game code differs from the analysed build - not enabled");
        return;
    }
    uint32_t* slot = (uint32_t*)kCamSlot;
    uint32_t cur = 0;
    if (!rain::SafeRead(kCamSlot, &cur, 4) || !cur) {
        Log("rain everywhere: camera update slot unreadable - not enabled");
        return;
    }
    if (cur != kCamUpdate) Log("rain everywhere: the camera update slot holds %08X (another plugin's hook) - chained", cur);
    rain::g_origCamUpdate = (rain::CamUpdate_t)(uintptr_t)cur;
    DWORD old;
    if (!VirtualProtect(slot, 4, PAGE_READWRITE, &old)) {
        Log("rain everywhere: camera update slot not writable - not enabled");
        return;
    }
    *slot = (uint32_t)(uintptr_t)&rain::Hook_CamUpdate;
    VirtualProtect(slot, 4, old, &old);
    rain::g_codeOk = true;
    HANDLE t = CreateThread(nullptr, 0, rain::Worker, nullptr, 0, nullptr);
    if (t) CloseHandle(t);
    Log("rain everywhere: ready (camera update hooked, vtable slot %08X -> %08X)", kCamSlot, cur);
}
