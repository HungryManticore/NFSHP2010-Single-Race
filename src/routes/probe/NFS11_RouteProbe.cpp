// NFS11_RouteProbe.asi - diagnostic only, safe to delete. Looks for the race route the event picker draws on the map.
//
// Press F9 while an event is highlighted in the Single Race picker (its orange route line on the map). The probe scans
// the game's committed, writable memory (read through ReadProcessMemory, so nothing can fault) for:
//   A) world-space polylines: float runs of (x, z) / (x, y, z) at strides 8, 12, 16, 20, 24, 32 that start or pass near
//      a Single Race route's start / checkpoint / finish position and continue as a smooth line (steps 0.5-120 m);
//   B) AI road node index chains: 3 consecutive nodes of a route's estimated path (from AI\AIDATA.BNDL) stored as
//      consecutive u16 or u32 values (either direction).
// Results go to scripts\NFS11_RouteProbe.log; every world polyline of 30 points or more is also written to
// scripts\routeprobe\<n>_<address>_<stride>.csv (x, y, z) so it can be compared with the estimated / learned routes.
// Press F9 again on another event to compare. Nothing in the game is changed.
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <math.h>
#include <string>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include "ProbeRoutes.h"

static FILE* g_log;
static char g_dir[MAX_PATH];

static void Log(const char* fmt, ...) {
    if (!g_log) return;
    SYSTEMTIME t;
    GetLocalTime(&t);
    fprintf(g_log, "%02d:%02d:%02d.%03d ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list a;
    va_start(a, fmt);
    vfprintf(g_log, fmt, a);
    va_end(a);
    fputc('\n', g_log);
    fflush(g_log);
}

struct Key { float x, y, z; int route, loc; };
static std::vector<Key> g_keys;
static std::unordered_map<long long, std::vector<int>> g_grid;  // 10 m cells (x, z) -> keys
static long long Cell(int cx, int cz) { return ((long long)cx << 32) ^ (unsigned)cz; }
static bool g_xCell[4000];  // 10 m x cells (-20000..20000) that hold a key, +-1 cell
static bool g_nodeUsed[65536];
struct Chain { unsigned a0, a1, a2; int route; };
static std::unordered_map<uint64_t, std::vector<Chain>> g_chains;  // (first, second) -> chains (both directions)

struct Region { uint8_t* base; size_t size; };
static std::vector<Region> Regions() {
    std::vector<Region> r;
    MEMORY_BASIC_INFORMATION mi;
    uint8_t* p = (uint8_t*)0x10000;
    while ((uintptr_t)p < 0x7FFF0000 && VirtualQuery(p, &mi, sizeof mi) == sizeof mi) {
        bool ok = mi.State == MEM_COMMIT && !(mi.Protect & (PAGE_GUARD | PAGE_NOACCESS)) &&
                  (mi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY | PAGE_EXECUTE_READWRITE));
        if (ok && mi.Type != MEM_IMAGE) r.push_back({(uint8_t*)mi.BaseAddress, mi.RegionSize});
        p = (uint8_t*)mi.BaseAddress + mi.RegionSize;
    }
    return r;
}

static bool RdF(uintptr_t a, float* v, int n) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), (LPCVOID)a, v, n * 4, &got) && got == (SIZE_T)n * 4;
}

// Follows a polyline from a point at address a with stride s; the point is (x at +0, z at +zoff, y at +yoff or none).
static int Follow(uintptr_t a, int s, int zoff, int yoff, std::vector<float>& out, int dir) {
    float prev[3] = {0, 0, 0};
    int n = 0;
    for (int i = 0; i < 20000; ++i) {
        uintptr_t p = a + (intptr_t)dir * i * s;
        float x, z, y = 0;
        if (!RdF(p, &x, 1) || !RdF(p + zoff, &z, 1) || (yoff >= 0 && !RdF(p + yoff, &y, 1))) break;
        if (!(fabsf(x) < 20000.f && fabsf(z) < 20000.f && fabsf(y) < 3000.f) || x != x || z != z) break;
        if (i > 0) {
            float d = sqrtf((x - prev[0]) * (x - prev[0]) + (z - prev[2]) * (z - prev[2]));
            if (d < 0.5f || d > 120.f) break;
        }
        prev[0] = x; prev[1] = y; prev[2] = z;
        out.push_back(x); out.push_back(y); out.push_back(z);
        ++n;
    }
    return n;
}


// v2: all (x, y, z) float runs of 5+ points (steps 0.5-120 m) within +-256 KB of a stride-12 polyline, written once per
// window to routeprobe\scan<N>_win_<address>.csv as "address,index,x,y,z" (one run after another).
static std::vector<uintptr_t> g_windows;
static void DumpWindow(uintptr_t at, int scanNo) {
    uintptr_t lo = (at > 0x40000 ? at - 0x40000 : 0) & ~(uintptr_t)3, hi = at + 0x40000;
    for (uintptr_t w : g_windows) if (at >= w - 0x40000 && at < w + 0x40000) return;
    g_windows.push_back(at);
    char fn[MAX_PATH];
    snprintf(fn, sizeof fn, "%srouteprobe\\scan%d_win_%08X.csv", g_dir, scanNo, (unsigned)at);
    FILE* f = fopen(fn, "w");
    if (!f) return;
    int runs = 0, pts = 0;
    for (uintptr_t a = lo; a + 12 <= hi;) {
        std::vector<float> run;
        int n = 0;
        for (int phase = 0; phase < 3 && !n; ++phase) {}
        n = Follow(a, 12, 8, 4, run, 1);
        if (n >= 5) {
            for (int k = 0; k < n; ++k) fprintf(f, "%08X,%d,%.2f,%.2f,%.2f\n", (unsigned)a, k, run[3 * k], run[3 * k + 1], run[3 * k + 2]);
            ++runs; pts += n;
            a += (uintptr_t)n * 12;
        } else {
            a += 4;
        }
    }
    fclose(f);
    Log("  window around %08X: %d runs, %d points -> %s", (unsigned)at, runs, pts, fn);
}

static int g_scanNo;
static void Scan() {
    int scanNo = ++g_scanNo;
    g_windows.clear();
    DWORD t0 = GetTickCount();
    std::vector<Region> regs = Regions();
    size_t total = 0;
    for (auto& r : regs) total += r.size;
    Log("==== scan: %d writable regions, %.0f MB", (int)regs.size(), total / 1048576.0);
    struct Layout { int s, zoff, yoff; const char* name; };
    static const Layout kLay[] = {
        {8, 4, -1, "x,z"}, {12, 8, 4, "x,y,z"}, {16, 8, 4, "x,y,z,w"}, {12, 4, -1, "x,z,?"}, {16, 4, -1, "x,z,?,?"},
        {20, 8, 4, "x,y,z+8"}, {24, 8, 4, "x,y,z+12"}, {32, 8, 4, "x,y,z+20"},
    };
    std::vector<uint8_t> buf(1 << 20);
    int worldHits = 0, polylines = 0, nodeHits = 0;
    std::unordered_map<uintptr_t, int> seen;  // polyline start address -> reported
    CreateDirectoryA((std::string(g_dir) + "routeprobe").c_str(), nullptr);
    for (auto& r : regs) {
        for (size_t off = 0; off < r.size; off += buf.size() - 64) {
            size_t len = std::min(buf.size(), r.size - off);
            SIZE_T got = 0;
            uintptr_t base = (uintptr_t)r.base + off;
            if (!ReadProcessMemory(GetCurrentProcess(), (LPCVOID)base, buf.data(), len, &got) || got < 16) continue;
            len = got;
            // A) world positions near a route key
            for (size_t i = 0; i + 4 <= len; i += 4) {
                float x;
                memcpy(&x, &buf[i], 4);
                if (!(fabsf(x) < 15000.f) || fabsf(x) < 1.f) continue;
                int cx = (int)floorf(x / 10.f);
                if (!g_xCell[cx + 2000]) continue;
                for (const Layout& L : kLay) {
                    if (i + L.zoff + 4 > len) continue;
                    float z;
                    memcpy(&z, &buf[i + L.zoff], 4);
                    if (!(fabsf(z) < 15000.f)) continue;
                    int cz = (int)floorf(z / 10.f);
                    bool isNear = false;
                    int kr = -1, kl = -1;
                    for (int dx = -1; dx <= 1 && !isNear; ++dx)
                        for (int dz = -1; dz <= 1 && !isNear; ++dz) {
                            auto it = g_grid.find(Cell(cx + dx, cz + dz));
                            if (it == g_grid.end()) continue;
                            for (int k : it->second) {
                                const Key& K = g_keys[k];
                                if (fabsf(K.x - x) < 15.f && fabsf(K.z - z) < 15.f) { isNear = true; kr = K.route; kl = K.loc; break; }
                            }
                        }
                    if (!isNear) continue;
                    ++worldHits;
                    uintptr_t a = base + i;
                    // walk back to the polyline's first point, then forward
                    std::vector<float> back, fwd;
                    int nb = Follow(a, L.s, L.zoff, L.yoff, back, -1);
                    uintptr_t first = a - (uintptr_t)(nb - 1) * L.s;
                    if (seen.count(first * 64 + L.s)) continue;
                    seen[first * 64 + L.s] = 1;
                    int nf = Follow(first, L.s, L.zoff, L.yoff, fwd, 1);
                    if (nf < 30) continue;
                    ++polylines;
                    if (L.s == 12 && L.yoff == 4) DumpWindow(first, scanNo);
                    double len2 = 0;
                    for (int k = 1; k < nf; ++k)
                        len2 += sqrt(pow(fwd[3 * k] - fwd[3 * k - 3], 2) + pow(fwd[3 * k + 2] - fwd[3 * k - 1], 2));
                    Log("A polyline at %08X stride %d (%s): %d points, %.0f m, from (%.0f, %.0f) to (%.0f, %.0f); touches route %d "
                        "location %d", (unsigned)first, L.s, L.name, nf, len2, fwd[0], fwd[2], fwd[3 * nf - 3], fwd[3 * nf - 1], kr, kl);
                    if (polylines <= 200) {
                        char fn[MAX_PATH];
                        snprintf(fn, sizeof fn, "%srouteprobe\\%d_%08X_%d.csv", g_dir, kr, (unsigned)first, L.s);
                        if (FILE* f = fopen(fn, "w")) {
                            for (int k = 0; k < nf; ++k) fprintf(f, "%.2f,%.2f,%.2f\n", fwd[3 * k], fwd[3 * k + 1], fwd[3 * k + 2]);
                            fclose(f);
                        }
                    }
                }
            }
            // B) node chains (u16 / u32, either direction)
            for (int w = 2; w <= 4; w += 2)
                for (size_t i = 0; i + 3 * w <= len; i += w) {
                    unsigned v0, v1, v2;
                    if (w == 2) { v0 = *(uint16_t*)&buf[i]; if (!g_nodeUsed[v0]) continue; v1 = *(uint16_t*)&buf[i + 2]; v2 = *(uint16_t*)&buf[i + 4]; }
                    else { v0 = *(uint32_t*)&buf[i]; if (v0 > 0xFFFF || !g_nodeUsed[v0]) continue; v1 = *(uint32_t*)&buf[i + 4]; v2 = *(uint32_t*)&buf[i + 8]; }
                    auto it = g_chains.find(((uint64_t)v0 << 32) | v1);
                    if (it == g_chains.end()) continue;
                    for (const Chain& c : it->second)
                        if (c.a2 == v2 && ++nodeHits <= 300)
                            Log("B node chain %u,%u,%u of route %d as u%d at %08X", v0, v1, v2, c.route, w * 8, (unsigned)(base + i));
                }
        }
    }
    Log("==== scan done in %lu ms: %d position hits, %d polylines of 30+ points, %d node chain hits",
        (unsigned long)(GetTickCount() - t0), worldHits, polylines, nodeHits);
}


// v3: the picker's own route preview. SetCurrentEventRouteHighlighted (0x548BE0) stores the highlighted event at
// R+0x3B040 +0x10; the update at 0x5B6E00 feeds its checkpoints to a road planner (+0x20) and, when done, highlights
// the road ids listed at +0x1F8 (count at +0x3F8). F9 dumps that object.
static bool Rd(uintptr_t a, void* out, size_t n) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), (LPCVOID)a, out, n, &got) && got == n;
}
static void DumpPreview() {
    uint32_t r1 = 0, g = 0, r2 = 0;
    Rd(0xE279B0, &r1, 4);
    if (Rd(0xE5A890, &g, 4) && g) Rd(g + 0x5A70, &r2, 4);
    Log("preview: R(E279B0)=%08X R(E5A890+5A70)=%08X", r1, r2);
    uint32_t R = r1 ? r1 : r2;
    if (!R) { Log("preview: no R"); return; }
    uintptr_t obj = R + 0x3B040;
    static uint8_t b[0x600];
    if (!Rd(obj, b, sizeof b)) { Log("preview: object at %08X unreadable", (unsigned)obj); return; }
    auto U = [&](int o) { return *(uint32_t*)(b + o); };
    auto F = [&](int o) { return *(float*)(b + o); };
    Log("preview object %08X: +0C=%08X +10(event)=%08X +C8=%u +3F8(count)=%u +3FC=%.2f +405=%u +406=%u +430=%.2f +434=%u +438=%d +43C=%08X +440=%08X",
        (unsigned)obj, U(0xC), U(0x10), U(0xC8), U(0x3F8), F(0x3FC), b[0x405], b[0x406], F(0x430), b[0x434], (int)U(0x438),
        U(0x43C), U(0x440));
    Log("  +410 = (%.1f, %.1f, %.1f, %.1f)  +420 = (%.1f, %.1f, %.1f, %.1f)", F(0x410), F(0x414), F(0x418), F(0x41C),
        F(0x420), F(0x424), F(0x428), F(0x42C));
    if (U(0x10)) {
        uint8_t e[0x40];
        if (Rd(U(0x10), e, sizeof e)) {
            char h[0x40 * 3 + 1]; for (int i = 0; i < 0x40; ++i) sprintf(h + i * 3, "%02X ", e[i]);
            Log("  event data: %s", h);
        }
    }
    unsigned n = U(0x3F8);
    if (n > 128) n = 128;
    std::string ids;
    char t[16];
    for (unsigned i = 0; i < n; ++i) { sprintf(t, "%u ", U(0x1F8 + 4 * i)); ids += t; }
    Log("  road ids (%u): %s", n, ids.c_str());
    for (int row = 0; row < 0x600; row += 32) {
        char h[32 * 9 + 1];
        for (int i = 0; i < 8; ++i) sprintf(h + i * 9, "%08X ", U(row + i * 4));
        Log("  %03X: %s", row, h);
    }
    // the planner at +0x20 (vtable first): dump 0x200 bytes behind any pointers it holds is left for later
}

// v4: record every highlighted event's planned route automatically (no key needed) to routeprobe\preview_routes.txt:
// event id, planned length, start xyz, finish xyz, road id count, road ids.
static void AutoRecord() {
    static uint32_t lastEvent = 0;
    static bool seen[1000];
    uint32_t R = 0;
    if (!Rd(0xE279B0, &R, 4) || !R) return;
    uintptr_t obj = R + 0x3B040;
    static uint8_t b[0x440];
    if (!Rd(obj, b, sizeof b)) return;
    uint32_t cur = *(uint32_t*)(b + 0xC), want = *(uint32_t*)(b + 0x10);
    if (!want || cur != want || b[0x434] != 1 || want == lastEvent) return;
    unsigned n = *(uint32_t*)(b + 0x3F8);
    if (n == 0 || n > 128) return;
    static uint8_t prev[0x440];  // take it only when two reads 200 ms apart agree (the game thread may be writing)
    bool same = memcmp(prev, b, sizeof b) == 0;
    memcpy(prev, b, sizeof b);
    if (!same) return;
    lastEvent = want;
    unsigned route = want % 100000;
    float* v1 = (float*)(b + 0x410); float* v2 = (float*)(b + 0x420);
    std::string line;
    char t[160];
    sprintf(t, "%u %.2f %.2f %.2f %.2f %.2f %.2f %.2f %u", want, *(float*)(b + 0x3FC), v1[0], v1[1], v1[2], v2[0], v2[1], v2[2], n);
    line = t;
    for (unsigned i = 0; i < n; ++i) { sprintf(t, " %u", *(uint32_t*)(b + 0x1F8 + 4 * i)); line += t; }
    std::string dir = std::string(g_dir) + "routeprobe";
    CreateDirectoryA(dir.c_str(), nullptr);
    if (FILE* f = fopen((dir + "\\preview_routes.txt").c_str(), "a")) { fprintf(f, "%s\n", line.c_str()); fclose(f); }
    int count = 0;
    if (route < 1000) seen[route] = true;
    for (bool x : seen) count += x;
    Log("recorded event %u (route %u): %.0f m, %u roads; %d different routes recorded this session", want, route,
        *(float*)(b + 0x3FC), n, count);
}

static DWORD WINAPI KeyThread(LPVOID) {
    bool was = false, was10 = false;
    for (;;) {
        Sleep(50);
        static int tick = 0;
        if (++tick % 4 == 0) AutoRecord();
        bool down = (GetAsyncKeyState(VK_F9) & 0x8000) != 0;
        if (down && !was) { Log("F9: route preview dump"); DumpPreview(); }
        was = down;
        bool d10 = (GetAsyncKeyState(VK_F10) & 0x8000) != 0;
        if (d10 && !was10) { Log("F10: memory scan (the game may pause for a few seconds)"); Scan(); }
        was10 = d10;
    }
}

BOOL WINAPI DllMain(HINSTANCE inst, DWORD reason, LPVOID) {
    if (reason != DLL_PROCESS_ATTACH) return TRUE;
    DisableThreadLibraryCalls(inst);
    GetModuleFileNameA(inst, g_dir, MAX_PATH);
    if (char* s = strrchr(g_dir, '\\')) s[1] = 0;
    g_log = fopen((std::string(g_dir) + "NFS11_RouteProbe.log").c_str(), "a");
    for (const ProbeRoute& r : kRoutes)
        for (int l = 0; l < r.nLocs; ++l) {
            Key k = {r.loc[l][0], r.loc[l][1], r.loc[l][2], r.n, l};
            g_keys.push_back(k);
            g_grid[Cell((int)floorf(k.x / 10.f), (int)floorf(k.z / 10.f))].push_back((int)g_keys.size() - 1);
        }
    for (const Key& k : g_keys) {
        int cx = (int)floorf(k.x / 10.f) + 2000;
        for (int d = -2; d <= 2; ++d) if (cx + d >= 0 && cx + d < 4000) g_xCell[cx + d] = true;
    }
    for (const ProbeRoute& r : kRoutes)
        for (int k = 0; k + 2 < r.nNodes; ++k) {
            if (k == 10 || k == 11) continue;  // the gap between the first and the last 12 nodes
            unsigned a = r.nodes[k], b = r.nodes[k + 1], c = r.nodes[k + 2];
            g_nodeUsed[a] = g_nodeUsed[c] = true;
            g_chains[((uint64_t)a << 32) | b].push_back({a, b, c, r.n});
            g_chains[((uint64_t)c << 32) | b].push_back({c, b, a, r.n});
        }
    Log("---- NFS11_RouteProbe loaded (%d routes, %d positions): v4: events highlighted in the picker are recorded to routeprobe\\preview_routes.txt automatically; highlight an event in the Single Race picker and press F9 (F10 = old memory scan)",
        (int)(sizeof kRoutes / sizeof kRoutes[0]), (int)g_keys.size());
    CreateThread(nullptr, 0, KeyThread, nullptr, 0, nullptr);
    return TRUE;
}
