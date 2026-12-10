// ===================================================================== cop tracker log (16, 16.1)
// Diagnostics for GitHub issue #1 (cops gone after the first minutes of a Hot Pursuit). In racer Hot Pursuit Single
// Race events a thread samples every competitor 4 times a second and writes to the log:
//   - at the start: the competitor table (index, cop / racer, vehicle index, active);
//   - at once: a cop wrecked / back, despawned / spawned (vehicle or active flag gone / back), teleported (> 60 m in
//     one sample), a pursuit gained / lost (target count 0 <-> > 0), a racer eliminated (busted);
//   - (16.1) the game's own cop placement, hooked natively: every respawn start (0x57A800, called from the pair loop
//     0x57B1B0: branch A = pair (player, cop), delay 0; branch B = pair (cop, player), the respawn delay) and every
//     placement teleport (0x598770 called from 0x57AC21, inside 0x57A880): where the cop lands, the competitor it lands
//     nearest to, its distance to the player and to the race leader, and which respawn start led to it;
//   - every 10 s: the player's progress and the leader, then one line per cop: distance to the player, gap along the
//     route (distance to finish; + = the cop is ahead of the player), distance to the leader and to the nearest
//     racer, average speed over the last 10 s, wrecked, pursuit targets.
// Read only. Every read goes through ReadProcessMemory on the own process, so a stale pointer fails the read instead
// of faulting (the crash logger reacts to first-chance access violations). ini [Log] CopTracker=0 turns it off.
//
// NFS11.exe 1.0.5.0 (from the natives' bodies; R = game root [0xE2E66C]):
//   local player            [R+0x5F04]                                 (GetLocalPlayerCompetitorIndex 53A210)
//   competitor c            S = R + 0x10F0 + c*0x9C0: +0x90C valid, +0x90D cop (IsCompetitorCop 540520 -> 533F90),
//                           +0x8BC vehicle index (GetPlayerVehicleIndex 53ED00)
//   active                  byte R + 0x13450 + 0x4428 + c               (IsCompetitorActive 53D210 -> 561530)
//   cop wrecked             byte [[R+0x17AA8] + 0xB40 + 4c] + 0xE0      (IsCopWrecked 541C10 -> 573240)
//   distance to finish      float R + 0xE9CD0 + 4c                      (GetDistanceToFinish 53CCE0)
//   race distance           float R + 0xE9AD8 + 4 + 20*[R+0xE9AD8+0xA8] (GetRaceDistance 546AC0, validity vcall skipped)
//   eliminated              byte [0xE2E670] + 0xA8 + 10c                (IsCompetitorEliminated 5412D0 -> 571F60)
//   pursuit of c            P = [0xE2E678] + 0x40 + 0x158c: targets +0 (count +0x1C), cops +0x20 (count +0x3C)
//                           (IsCompetitorInPursuit 548400 / GetPursuitTarget 548540 / GetNumPursuitTargets 541030)
//   vehicle v               M = [[0xE25264]+4]: valid byte M + 0x2E4F + v*0x18F0 (44AB60);
//                           position = [0xE1B47C + 4*([M+0x2C7C] + v)] + 0x40 (44AC30, GetRaceCarDistanceFromPlayer)
namespace cops {
const int kMaxComp = 8;
const uint32_t kRootPtr = 0xE2E66C, kPursuitPtr = 0xE2E678, kElimPtr = 0xE2E670, kVehPtr = 0xE25264, kVehTable = 0xE1B47C;

template <class T> static bool Rd(uint32_t a, T& v) {
    SIZE_T got = 0;
    return a >= 0x10000 && ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(uintptr_t)a, &v, sizeof v, &got) && got == sizeof v;
}
static uint32_t RdU(uint32_t a, uint32_t def = 0) { uint32_t v; return Rd(a, v) ? v : def; }
static uint8_t RdB(uint32_t a, uint8_t def = 0) { uint8_t v; return Rd(a, v) ? v : def; }

struct Comp {
    bool valid, cop, active, wrecked, elim, posOk;
    int veh;
    float x, y, z, dtf;
    int ntargets, targets[8];
};

static bool ReadComp(uint32_t R, int c, Comp& o) {
    memset(&o, 0, sizeof o);
    o.veh = -1;
    uint32_t S = R + 0x10F0 + c * 0x9C0;
    o.valid = RdB(S + 0x90C) != 0;
    if (!o.valid) return false;
    o.cop = RdB(S + 0x90D) != 0;
    o.active = RdB(R + 0x13450 + 0x4428 + c) != 0;
    o.veh = (int)RdU(S + 0x8BC, 0xFFFFFFFF);
    if (!Rd(R + 0xE9CD0 + 4 * c, o.dtf)) o.dtf = -1;
    if (o.cop) {
        uint32_t tab = RdU(R + 0x17AA8), obj = tab ? RdU(tab + 0xB40 + 4 * c) : 0;
        o.wrecked = obj && RdB(obj + 0xE0) != 0;
    }
    if (uint32_t el = RdU(kElimPtr)) o.elim = RdB(el + 0xA8 + 10 * c) != 0;
    if (uint32_t pm = RdU(kPursuitPtr)) {
        uint32_t P = pm + 0x40 + 0x158 * c, n = RdU(P + 0x1C);
        if (n > 8) n = 0;
        o.ntargets = (int)n;
        for (uint32_t k = 0; k < n; ++k) o.targets[k] = (int)RdU(P + 4 * k, 0xFFFFFFFF);
    }
    if (o.veh >= 0 && o.veh < 64) {
        uint32_t M = RdU(RdU(kVehPtr) + 4);
        if (M && RdB(M + 0x2E4F + o.veh * 0x18F0)) {
            uint32_t base = RdU(M + 0x2C7C, 0xFFFFFFFF);
            uint32_t p = base < 0x10000 ? RdU(kVehTable + 4 * (base + o.veh)) : 0;
            float v[3];
            if (p && Rd(p + 0x40, v)) { o.x = v[0]; o.y = v[1]; o.z = v[2]; o.posOk = true; }
        }
    }
    return true;
}

static float Dist(const Comp& a, const Comp& b) {
    if (!a.posOk || !b.posOk) return -1;
    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

static void Targets(const Comp& c, char* out, size_t n) {
    if (!c.ntargets) { snprintf(out, n, "none"); return; }
    size_t o = 0;
    for (int k = 0; k < c.ntargets && o + 4 < n; ++k) o += snprintf(out + o, n - o, k ? ",%d" : "%d", c.targets[k]);
}

// ---- shared with the hooks (they run on the game thread)
static volatile LONG g_running;   // tracking an event
static volatile DWORD g_t0;      // its start (GetTickCount)
static char g_lastStart[kMaxComp];      // last respawn start branch per cop ('A' / 'B', 0 = none)
static float g_lastDelay[kMaxComp];
static DWORD g_lastStartTime[kMaxComp];

static float g_speed[kMaxComp];  // km/h over the last ~2 s (tracker thread)
static float Secs() { return g_running ? (GetTickCount() - g_t0) / 1000.f : -1.f; }

// Leader: the active, non-eliminated non-cop competitor with the least distance to finish (the native placement uses
// the lowest race position, which is the same thing on the race line).
static int Leader(const Comp* cur, const bool* have) {
    int leader = -1;
    for (int c = 0; c < kMaxComp; ++c) {
        if (!have[c] || cur[c].cop || !cur[c].active || cur[c].elim || cur[c].dtf < 0 || cur[c].dtf > 1e9f) continue;
        if (leader < 0 || cur[c].dtf < cur[leader].dtf) leader = c;
    }
    return leader;
}

// 0x57A800: thiscall(cop object, float delay), ret 4; object +0xC = the cop's competitor index.
typedef void(__fastcall* RespawnStart_t)(void* self, void* edx, float delay);
static const uint32_t kRespawnStart = 0x57A800, kSiteA = 0x57B1F1, kSiteB = 0x57B234;
static void LogRespawnStart(void* self, float delay, char branch) {
    int cop = (int)RdU((uint32_t)self + 0xC, 0xFFFFFFFF);
    uint32_t R = RdU(kRootPtr);
    int player = R ? (int)RdU(R + 0x5F04, 0xFFFFFFFF) : -1;
    if (cop >= 0 && cop < kMaxComp) {
        g_lastStart[cop] = branch;
        g_lastDelay[cop] = delay;
        g_lastStartTime[cop] = GetTickCount();
    }
    Comp a, b;
    float d = -1;
    if (R && cop >= 0 && cop < kMaxComp && player >= 0 && player < kMaxComp && ReadComp(R, cop, a) && ReadComp(R, player, b)) d = Dist(a, b);
    Log("cops: %6.1f s  cop %d RESPAWN START branch %c (%s), delay %.0f s, cop %.0f m from the player", Secs(), cop, branch,
        branch == 'A' ? "pair player,cop" : "pair cop,player", delay, d);
}
static void __fastcall Hook_RespawnA(void* self, void* edx, float delay) {
    LogRespawnStart(self, delay, 'A');
    ((RespawnStart_t)kRespawnStart)(self, edx, delay);
}
static void __fastcall Hook_RespawnB(void* self, void* edx, float delay) {
    LogRespawnStart(self, delay, 'B');
    ((RespawnStart_t)kRespawnStart)(self, edx, delay);
}

// 0x598770: thiscall(R + 0x25C10, int competitor, float* position, float* direction, float, int, int), ret 0x18 = the
// vehicle teleport. (16.2) Hooked at its entry (all callers): the first 6 bytes (push ebp / mov ebp,esp /
// and esp,-16) go to a trampoline that jumps on to 0x598776. An asm stub saves the caller's ebp first, so for a call
// from the wrapper 0x599580 (ebp frame) the wrapper's own caller can be logged too.
typedef void(__fastcall* Teleport_t)(void* self, void* edx, int comp, float* pos, float* dir, float f, int a, int b);
static const uint32_t kTeleport = 0x598770, kTeleportWrapRet = 0x5995E4;
static Teleport_t g_teleportTramp;
extern "C" uint32_t g_copsCallerEbp;
uint32_t g_copsCallerEbp;

static const char* CallerName(uint32_t r) {
    switch (r) {
        case 0x57AC26: return "cop respawn placement 0x57A880";
        case 0x53E678: return "Lua SpawnVehicle";
        case 0x53E87E: return "Lua TeleportVehicle";
        case 0x540CFD: return "Lua RespawnAtSpeed";
        case 0x546F48: return "Lua TeleportToNamedRoad";
        default: return nullptr;
    }
}

extern "C" void __fastcall CopsTeleportHook(void* self, void* edx, int comp, float* pos, float* dir, float f, int a, int b) {
    uint32_t ret = (uint32_t)(uintptr_t)__builtin_return_address(0);
    uint32_t ret2 = ret == kTeleportWrapRet ? RdU(g_copsCallerEbp + 4) : 0;
    uint32_t R = g_running ? RdU(kRootPtr) : 0;
    float p[3] = {0, 0, 0};
    if (R && comp >= 0 && comp < kMaxComp && pos && Rd((uint32_t)pos, p)) {
        Comp cur[kMaxComp];
        bool have[kMaxComp];
        for (int c = 0; c < kMaxComp; ++c) have[c] = ReadComp(R, c, cur[c]);
        int player = (int)RdU(R + 0x5F04, 0xFFFFFFFF);
        Comp tgt;
        memset(&tgt, 0, sizeof tgt);
        tgt.x = p[0]; tgt.y = p[1]; tgt.z = p[2]; tgt.posOk = true;
        int leader = Leader(cur, have), nearC = -1;
        float nd = -1;
        for (int c = 0; c < kMaxComp; ++c) {
            if (!have[c] || c == comp || !cur[c].active) continue;
            float d = Dist(tgt, cur[c]);
            if (d >= 0 && (nd < 0 || d < nd)) { nd = d; nearC = c; }
        }
        bool pv = player >= 0 && player < kMaxComp && have[player];
        const Comp& me = cur[comp];
        char via[120];
        const char* n1 = CallerName(ret);
        if (ret2) {
            const char* n2 = CallerName(ret2);
            snprintf(via, sizeof via, "via wrapper 0x599580 from %08X%s%s", ret2, n2 ? " " : "", n2 ? n2 : "");
        } else {
            snprintf(via, sizeof via, "from %08X%s%s", ret, n1 ? " " : "", n1 ? n1 : "");
        }
        char why[80] = "";
        if (me.cop && g_lastStart[comp] && GetTickCount() - g_lastStartTime[comp] < 200000)
            snprintf(why, sizeof why, "; respawn start %c (delay %.0f s) %.1f s ago", g_lastStart[comp], g_lastDelay[comp],
                     (GetTickCount() - g_lastStartTime[comp]) / 1000.f);
        Log("cops: %6.1f s  %s %d TELEPORT by the game %s: %.0f m from the player (was %.0f m, %.0f km/h avg before), %.0f m "
            "from the leader %d%s, nearest %s %d (%.0f m)%s", Secs(), comp == player ? "PLAYER" : me.cop ? "cop" : "racer", comp,
            via, pv ? Dist(tgt, cur[player]) : -1.f, pv ? Dist(me, cur[player]) : -1.f, g_speed[comp],
            leader >= 0 ? Dist(tgt, cur[leader]) : -1.f, leader, leader == player ? " = player" : "",
            nearC == player ? "player" : (nearC >= 0 && cur[nearC].cop) ? "cop" : "racer", nearC, nd, why);
    }
    g_teleportTramp(self, edx, comp, pos, dir, f, a, b);
}

// entry stub: save the caller's ebp, then the C hook (same stack: the original caller's return address on top)
__asm__(".text\n.globl _CopsTeleportStub\n_CopsTeleportStub:\n"
        "  movl %ebp, _g_copsCallerEbp\n"
        "  jmp @CopsTeleportHook@32\n");
extern "C" void CopsTeleportStub();

static bool HookTeleportEntry() {
    static const uint8_t kHead[6] = {0x55, 0x8B, 0xEC, 0x83, 0xE4, 0xF0};
    uint8_t* f = (uint8_t*)kTeleport;
    if (memcmp(f, kHead, 6)) {
        Log("cop tracker: teleport 0x598770 does not match (%02X %02X %02X %02X %02X %02X) - not hooked", f[0], f[1], f[2], f[3], f[4], f[5]);
        return false;
    }
    uint8_t* t = (uint8_t*)VirtualAlloc(nullptr, 16, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!t) return false;
    memcpy(t, kHead, 6);
    t[6] = 0xE9;
    *(int32_t*)(t + 7) = (int32_t)(kTeleport + 6 - ((uint32_t)t + 11));
    g_teleportTramp = (Teleport_t)t;
    DWORD old;
    VirtualProtect(f, 5, PAGE_EXECUTE_READWRITE, &old);
    f[0] = 0xE9;
    *(int32_t*)(f + 1) = (int32_t)((uint32_t)&CopsTeleportStub - (kTeleport + 5));
    VirtualProtect(f, 5, old, &old);
    FlushInstructionCache(GetCurrentProcess(), f, 5);
    return true;
}

static bool PatchCall(uint32_t site, uint32_t expect, void* hook) {
    uint8_t* q = (uint8_t*)site;
    if (q[0] != 0xE8 || site + 5 + *(int32_t*)(q + 1) != expect) {
        Log("cop tracker: call site %08X does not match - not hooked", site);
        return false;
    }
    DWORD old;
    VirtualProtect(q + 1, 4, PAGE_EXECUTE_READWRITE, &old);
    *(int32_t*)(q + 1) = (int32_t)((uint32_t)hook - (site + 5));
    VirtualProtect(q + 1, 4, old, &old);
    FlushInstructionCache(GetCurrentProcess(), q, 5);
    return true;
}

// ---- (16.3) raw state dump for finding the cops' target choice: once a second while the race runs, per cop, to
// NFS11_SingleRace_cops.bin next to the log. Record (little-endian):
//   "COPD" u32 version 1, u32 ms since the event start, i32 cop, i32 player, i32 leader, f32 pos[8][3], u8 cop[8],
//   u8 active[8], f32 dtf[8], i32 aiHandle, u32 address of each block below (copObj, comp, aiBig, aiSmall),
//   then the blocks: per-cop pursuit object 0x400, competitor struct 0x9C0, AI record 0xDA8, AI nav record 0x134
//   (zeros where unreadable).
// AI: A = [[0xE1B464]+4]; handle h = [S+0x8C8]; big record A + 0xC + 0xDA8*h (0x762980), nav record A + 0xD328 +
// 0x134*h (0x7629E0 reads +0xD454 = distance along the path to the target).
static FILE* g_dump;
static const uint32_t kCopObjSize = 0x400, kCompSize = 0x9C0, kAiBigSize = 0xDA8, kAiSmallSize = 0x134;
static void ReadBlock(uint32_t a, uint8_t* buf, uint32_t n) {
    SIZE_T got = 0;
    if (!a || !ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(uintptr_t)a, buf, n, &got) || got != n) memset(buf, 0, n);
}
static void DumpCops(uint32_t R, const Comp* cur, const bool* have, int player, int leader, DWORD ms) {
    if (!g_dump) return;
    static uint8_t buf[kCopObjSize + kCompSize + kAiBigSize + kAiSmallSize];
    uint32_t tab = RdU(R + 0x17AA8), A = RdU(RdU(0xE1B464) + 4);
    for (int c = 0; c < kMaxComp; ++c) {
        if (!have[c] || !cur[c].cop) continue;
        uint32_t S = R + 0x10F0 + c * 0x9C0;
        int h = (int)RdU(S + 0x8C8, 0xFFFFFFFF);
        uint32_t aCop = tab ? RdU(tab + 0xB40 + 4 * c) : 0;
        uint32_t aBig = (A && h >= 0 && h < 64) ? A + 0xC + 0xDA8 * h : 0;
        uint32_t aSmall = (A && h >= 0 && h < 64) ? A + 0xD328 + 0x134 * h : 0;
        uint32_t hdr[4] = {0x44504F43, 1, ms, (uint32_t)c};
        fwrite(hdr, 4, 4, g_dump);
        int32_t pl[2] = {player, leader};
        fwrite(pl, 4, 2, g_dump);
        float pos[kMaxComp][3];
        uint8_t isCop[kMaxComp], act[kMaxComp];
        float dtf[kMaxComp];
        for (int k = 0; k < kMaxComp; ++k) {
            pos[k][0] = cur[k].x; pos[k][1] = cur[k].y; pos[k][2] = cur[k].z;
            isCop[k] = have[k] && cur[k].cop;
            act[k] = have[k] && cur[k].active;
            dtf[k] = cur[k].dtf;
        }
        fwrite(pos, 4, kMaxComp * 3, g_dump);
        fwrite(isCop, 1, kMaxComp, g_dump);
        fwrite(act, 1, kMaxComp, g_dump);
        fwrite(dtf, 4, kMaxComp, g_dump);
        uint32_t addr[5] = {(uint32_t)h, aCop, S, aBig, aSmall};
        fwrite(addr, 4, 5, g_dump);
        uint8_t* q = buf;
        ReadBlock(aCop, q, kCopObjSize); q += kCopObjSize;
        ReadBlock(S, q, kCompSize); q += kCompSize;
        ReadBlock(aBig, q, kAiBigSize); q += kAiBigSize;
        ReadBlock(aSmall, q, kAiSmallSize);
        fwrite(buf, 1, sizeof buf, g_dump);
    }
    fflush(g_dump);
}

// ---- (16.4) experiment: pin the cops' AI target candidates to the player. Every 2 ms while a racer Hot Pursuit runs,
// for each active cop: AI big record (A + 0xC + 0xDA8*h, h = [S+0x8C8]) +0x43C and +0x448 - when they hold another
// competitor index (0-7), the player's index is written (WriteProcessMemory, so a stale pointer just fails). The
// summary logs how often the game had changed them back. ini [Experiment] PinCopTarget=0 turns it off.
static const uint32_t kPinOff[2] = {0x43C, 0x448};
static volatile LONG g_pinCount[kMaxComp][2], g_pinLast[kMaxComp][2];
static DWORD WINAPI PinThread(LPVOID) {
    for (;;) {
        Sleep(2);
        if (!g_running) continue;
        uint32_t R = RdU(kRootPtr);
        if (!R) continue;
        int player = (int)RdU(R + 0x5F04, 0xFFFFFFFF);
        if (player < 0 || player >= kMaxComp) continue;
        uint32_t A = RdU(RdU(0xE1B464) + 4);
        if (!A) continue;
        for (int c = 0; c < kMaxComp; ++c) {
            uint32_t S = R + 0x10F0 + c * 0x9C0;
            if (!RdB(S + 0x90C) || !RdB(S + 0x90D) || !RdB(R + 0x13450 + 0x4428 + c)) continue;
            int h = (int)RdU(S + 0x8C8, 0xFFFFFFFF);
            if (h < 0 || h >= 64) continue;
            for (int k = 0; k < 2; ++k) {
                uint32_t a = A + 0xC + 0xDA8 * h + kPinOff[k];
                int32_t v;
                if (!Rd(a, v) || v < 0 || v >= kMaxComp || v == player) continue;
                g_pinLast[c][k] = v;
                InterlockedIncrement(&g_pinCount[c][k]);
                SIZE_T w = 0;
                int32_t pv = player;
                WriteProcessMemory(GetCurrentProcess(), (LPVOID)(uintptr_t)a, &pv, 4, &w);
            }
        }
    }
}
static bool g_pin;

static DWORD WINAPI Thread(LPVOID) {
    Comp prev[kMaxComp], cur[kMaxComp];
    bool have[kMaxComp] = {}, hadPrev[kMaxComp] = {};
    float winX[kMaxComp], winY[kMaxComp], winZ[kMaxComp];
    bool winOk[kMaxComp] = {};
    int event = -1;
    int lostFor[kMaxComp] = {};
    bool lostLogged[kMaxComp] = {};
    bool running = false;
    DWORD t0 = 0, lastSummary = 0;
    for (;;) {
        Sleep(250);
        bool hp = g_srMode == kHotPursuit && E.singleRace && !SR_PickerVisible();
        if (!hp) {
            if (running) Log("cops: tracking stopped (event %d)", event);
            running = false;
            g_running = 0;
            continue;
        }
        uint32_t R = RdU(kRootPtr);
        if (!R) continue;
        int player = (int)RdU(R + 0x5F04, 0xFFFFFFFF);
        if (player < 0 || player >= kMaxComp) continue;
        for (int c = 0; c < kMaxComp; ++c) have[c] = ReadComp(R, c, cur[c]);
        if (!have[player] || !cur[player].posOk) continue;  // loading / no car yet
        DWORD now = GetTickCount();
        if (!running || event != E.number) {  // a new event (or a restart)
            running = true;
            event = E.number;
            t0 = lastSummary = now;
            g_t0 = now;
            g_running = 1;
            memset(g_lastStart, 0, sizeof g_lastStart);
            memset(lostFor, 0, sizeof lostFor);
            memset(lostLogged, 0, sizeof lostLogged);
            char tab[400];
            size_t o = 0;
            for (int c = 0; c < kMaxComp && o + 40 < sizeof tab; ++c)
                if (have[c]) o += snprintf(tab + o, sizeof tab - o, " %d:%s/veh %d%s", c, c == player ? "player" : cur[c].cop ? "cop" : "racer",
                                           cur[c].veh, cur[c].active ? "" : "/inactive");
            Log("cops: tracking event %d (Single Race Hot Pursuit %u), player %d; competitors%s", event, (unsigned)g_srEventId, player, tab);
            for (int c = 0; c < kMaxComp; ++c) {
                hadPrev[c] = have[c];
                if (have[c]) prev[c] = cur[c];
                winOk[c] = have[c] && cur[c].posOk;
                if (winOk[c]) { winX[c] = cur[c].x; winY[c] = cur[c].y; winZ[c] = cur[c].z; }
            }
            continue;
        }
        float ts = (now - t0) / 1000.f;
        const Comp& P = cur[player];
        bool started = P.dtf >= 0 && P.dtf < 1e9f;  // distance to finish is FLT_MAX until the race starts
        // events (not before the start: the intro -> grid placement moves every car)
        for (int c = 0; c < kMaxComp; ++c) {
            if (!have[c] || c == player) { hadPrev[c] = have[c]; continue; }
            const Comp &a = prev[c], &b = cur[c];
            const char* who = b.cop ? "cop" : "racer";
            if (hadPrev[c] && started) {
                float gap = P.dtf - b.dtf, dp = Dist(b, P);
                if (b.cop && a.wrecked != b.wrecked)
                    Log("cops: %6.1f s  cop %d %s (to player %.0f m, route gap %+.0f m)", ts, c, b.wrecked ? "WRECKED" : "back (respawned)", dp, gap);
                if (a.active != b.active)
                    Log("cops: %6.1f s  %s %d %s (to player %.0f m, route gap %+.0f m)", ts, who, c, b.active ? "active again" : "INACTIVE", dp, gap);
                if (a.posOk != b.posOk)
                    Log("cops: %6.1f s  %s %d vehicle %s (veh %d)", ts, who, c, b.posOk ? "back" : "GONE (despawned?)", b.veh);
                if (a.posOk && b.posOk) {
                    float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z, j = sqrtf(dx * dx + dy * dy + dz * dz);
                    if (j > 60.f)
                        Log("cops: %6.1f s  %s %d TELEPORTED %.0f m to (%.1f, %.1f, %.1f) (now to player %.0f m, route gap %+.0f m)", ts,
                            who, c, j, b.x, b.y, b.z, dp, gap);
                }
                if (b.cop) {  // lost = no targets for 1 s (single-sample blips are ignored)
                    lostFor[c] = b.ntargets ? 0 : lostFor[c] + 1;
                    char t[40];
                    Targets(b, t, sizeof t);
                    if (lostFor[c] == 4 && !lostLogged[c]) {
                        lostLogged[c] = true;
                        Log("cops: %6.1f s  cop %d LOST PURSUIT (to player %.0f m, route gap %+.0f m)", ts, c, dp, gap);
                    } else if (b.ntargets && lostLogged[c]) {
                        lostLogged[c] = false;
                        Log("cops: %6.1f s  cop %d in pursuit again (targets %s; to player %.0f m, route gap %+.0f m)", ts, c, t, dp, gap);
                    }
                }
                if (!b.cop && a.elim != b.elim) Log("cops: %6.1f s  racer %d %s", ts, c, b.elim ? "eliminated (busted)" : "no longer eliminated");
            }
            if (hadPrev[c] && a.posOk && b.posOk) {  // smoothed speed (~1 s), jumps ignored
                float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z, j = sqrtf(dx * dx + dy * dy + dz * dz);
                if (j < 60.f) g_speed[c] = 0.75f * g_speed[c] + 0.25f * (j / 0.25f * 3.6f);
            }
            hadPrev[c] = true;
            prev[c] = b;
        }
        hadPrev[player] = true;
        prev[player] = P;
        if (started && g_balPendingMode >= 0 && now - t0 > 3000) {  // 16.8 fallback: the ready hook didn't fire
            Log("balancing: IsRaceBalancingManagerReady was not seen - applying the ini values now (tracker thread)");
            ApplyBalancing();
            g_balPendingMode = -1;
        }
        static DWORD lastDump;
        if (started && now - lastDump >= 1000) {
            lastDump = now;
            DumpCops(R, cur, have, player, Leader(cur, have), now - t0);
        }
        // summary every 10 s
        if (!started) lastSummary = now;
        if (now - lastSummary < 10000) continue;
        float win = (now - lastSummary) / 1000.f;
        lastSummary = now;
        float rd = 0;
        uint32_t ri = RdU(R + 0xE9AD8 + 0xA8, 0xFFFFFFFF);
        if (ri < 64 && Rd(R + 0xE9AD8 + 4 + 20 * ri, rd) && !(rd > 50.f && rd < 200000.f)) rd = 0;
        int leader = -1, nRacers = 0, nCops = 0, nCopsNear = 0;
        for (int c = 0; c < kMaxComp; ++c) {
            if (!have[c] || !cur[c].active) continue;
            if (cur[c].cop) { ++nCops; float d = Dist(cur[c], P); if (d >= 0 && d < 300.f) ++nCopsNear; continue; }
            if (cur[c].elim) continue;
            ++nRacers;
            if (cur[c].dtf >= 0 && (leader < 0 || cur[c].dtf < cur[leader].dtf)) leader = c;
        }
        char prog[32] = "?";
        if (rd > 0 && P.dtf >= 0) snprintf(prog, sizeof prog, "%.0f %%", 100.f * (1.f - P.dtf / rd));
        Log("cops: %6.1f s  player %d: progress %s (%.0f m to finish of %.0f), leader %d%s (%.0f m ahead on the route); "
            "%d racers left, %d cops active, %d within 300 m of the player", ts, player, prog, P.dtf, rd, leader,
            leader == player ? " = player" : "", leader >= 0 ? P.dtf - cur[leader].dtf : 0.f, nRacers, nCops, nCopsNear);
        for (int c = 0; c < kMaxComp; ++c) {
            if (!have[c] || !cur[c].cop) continue;
            const Comp& b = cur[c];
            int nearR = -1;
            float nd = -1;
            for (int r = 0; r < kMaxComp; ++r) {
                if (!have[r] || cur[r].cop || !cur[r].active || cur[r].elim) continue;
                float d = Dist(b, cur[r]);
                if (d >= 0 && (nd < 0 || d < nd)) { nd = d; nearR = r; }
            }
            float kmh = -1;
            if (winOk[c] && b.posOk) {
                float dx = b.x - winX[c], dy = b.y - winY[c], dz = b.z - winZ[c];
                kmh = sqrtf(dx * dx + dy * dy + dz * dz) / win * 3.6f;
            }
            char t[40];
            Targets(b, t, sizeof t);
            Log("cops:           cop %d: %s%sto player %.0f m, route gap %+.0f m, to leader %.0f m, nearest racer %d (%.0f m), "
                "avg %.0f km/h, targets %s", c, b.active ? "" : "INACTIVE, ", b.wrecked ? "WRECKED, " : "", Dist(b, P),
                P.dtf - b.dtf, leader >= 0 ? Dist(b, cur[leader]) : -1.f, nearR, nd, kmh, t);
        }
        if (g_pin) {
            char pb[200];
            size_t o = 0;
            for (int c = 0; c < kMaxComp && o + 40 < sizeof pb; ++c) {
                if (!have[c] || !cur[c].cop) continue;
                LONG n0 = InterlockedExchange(&g_pinCount[c][0], 0), n1 = InterlockedExchange(&g_pinCount[c][1], 0);
                o += snprintf(pb + o, sizeof pb - o, " cop %d: %ld/%ld (last %ld/%ld)", c, (long)n0, (long)n1,
                              (long)g_pinLast[c][0], (long)g_pinLast[c][1]);
            }
            Log("cops:           pin: game set +43C/+448 to another racer this many times in 10 s:%s", pb);
        }
        for (int c = 0; c < kMaxComp; ++c) {
            winOk[c] = have[c] && cur[c].posOk;
            if (winOk[c]) { winX[c] = cur[c].x; winY[c] = cur[c].y; winZ[c] = cur[c].z; }
        }
    }
}

static void Start() {
    if (!GetPrivateProfileIntA("Log", "CopTracker", 1, g_ini)) {
        Log("cop tracker: off ([Log] CopTracker=0)");
        return;
    }
    if (GetPrivateProfileIntA("Log", "CopDump", 0, g_ini)) {
        char path[MAX_PATH];
        snprintf(path, sizeof path, "%s", g_ini);
        if (char* e = strrchr(path, '.')) strcpy(e, "_cops.bin");
        g_dump = fopen(path, "ab");
        Log("cop tracker: raw cop state dump %s (%s; [Log] CopDump=1 turns it on)", g_dump ? "on" : "FAILED", path);
    }
    int h = PatchCall(kSiteA, kRespawnStart, (void*)&Hook_RespawnA) + PatchCall(kSiteB, kRespawnStart, (void*)&Hook_RespawnB) +
            HookTeleportEntry();
    CreateThread(nullptr, 0, Thread, nullptr, 0, nullptr);
    g_pin = GetPrivateProfileIntA("Experiment", "PinCopTarget", 0, g_ini) != 0;
    if (g_pin) CreateThread(nullptr, 0, PinThread, nullptr, 0, nullptr);
    Log("cop tracker: EXPERIMENT pin cop AI target (+43C / +448) to the player: %s ([Experiment] PinCopTarget)", g_pin ? "ON" : "off");
    Log("cop tracker: on (racer Hot Pursuit: events at once, summary every 10 s; game cop placement hooked: %d of 3 (respawn starts A / B, teleport entry); "
        "[Log] CopTracker=0 turns it off)", h);
}
}  // namespace cops
