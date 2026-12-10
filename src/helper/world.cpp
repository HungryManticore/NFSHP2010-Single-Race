// Copied from the Cop Spawn Map tool (_mod_sources\MapTool\app): collision loader and spot checks, used by safe_respawn.inc.
// Cop Spawn Map – world collision data and spawn checks. See world.h.
#include "world.h"

#include <zlib.h>

#include <cmath>
#include <cstdarg>
#include <cstring>

namespace mt {

static uint32_t rd32(const uint8_t* p) { uint32_t x; memcpy(&x, p, 4); return x; }

// ---------------------------------------------------------------- surfaces
bool surfIsRoad(uint16_t s) { uint8_t c = s & 0xFF; return c == 0x01 || c == 0x03; }

Layer surfLayer(uint16_t s) {
    switch (s & 0xFF) {
        case 0x01: case 0x03: return L_ROAD;
        case 0x08: return L_WALL;
        case 0x30: return L_WATER;
        case 0x00: return L_OBJECT;
        default: return L_TERRAIN;
    }
}

const char* surfName(uint16_t s) {
    if (s == 0x0801) return "road (shoulder)";
    if (s == 0x2211) return "concrete / bridge structure";
    if (s == 0x2111) return "posts / poles";
    if (s == 0x1811) return "terrain";
    if (s == 0x1711) return "rough terrain / vegetation";
    switch (s & 0xFF) {
        case 0x01: case 0x03: return "road";
        case 0x08: return "wall / barrier";
        case 0x30: return "water";
        case 0x00: return "rock / object";
        case 0x11: return "terrain";
    }
    return "unknown";
}

// ---------------------------------------------------------------- loading
bool World::loadUnitFile(FILE* f, const std::string& name, std::string& err) {
    uint8_t h[0x30];
    if (fseek(f, 0, SEEK_SET) != 0 || fread(h, 1, sizeof h, f) != sizeof h || memcmp(h, "bnd2", 4) != 0) {
        err = name + ": not a bnd2 bundle"; return false;
    }
    uint32_t cnt = rd32(h + 0x10), eoff = rd32(h + 0x14), blk0 = rd32(h + 0x18), flags = rd32(h + 0x28);
    if (cnt == 0 || cnt > 100000) { err = name + ": bad resource count"; return false; }
    std::vector<uint8_t> ents((size_t)cnt * 0x50);
    if (fseek(f, (long)eoff, SEEK_SET) != 0 || fread(ents.data(), 1, ents.size(), f) != ents.size()) {
        err = name + ": cannot read the resource table"; return false;
    }
    for (uint32_t i = 0; i < cnt; ++i) {
        const uint8_t* e = &ents[(size_t)i * 0x50];
        if (rd32(e + 0x44) != 0x60) continue;  // PolygonSoupList
        uint32_t usz = rd32(e + 0x10) & 0x0FFFFFFF, dsz = rd32(e + 0x20), off = rd32(e + 0x30);
        if (usz == 0 || usz > (256u << 20)) { err = name + ": bad collision size"; return false; }
        std::vector<uint8_t> out(usz);
        bool compressed = (flags & 1) != 0;
        std::vector<uint8_t> raw(compressed ? dsz : usz);
        if (fseek(f, (long)(blk0 + off), SEEK_SET) != 0 || fread(raw.data(), 1, raw.size(), f) != raw.size()) {
            err = name + ": cannot read the collision data"; return false;
        }
        if (compressed) {
            z_stream zs; memset(&zs, 0, sizeof zs);
            if (inflateInit(&zs) != Z_OK) { err = "zlib init failed"; return false; }
            zs.next_in = raw.data(); zs.avail_in = (uInt)raw.size();
            zs.next_out = out.data(); zs.avail_out = (uInt)out.size();
            int r = inflate(&zs, Z_FINISH);
            inflateEnd(&zs);
            if (!(r == Z_STREAM_END || (zs.avail_out == 0 && (r == Z_OK || r == Z_BUF_ERROR)))) {
                err = name + ": collision data does not decompress"; return false;
            }
        } else {
            out.swap(raw);
        }
        return addPsl(out.data(), out.size(), name, err);
    }
    err = name + ": no collision resource";
    return false;
}

bool World::addPsl(const uint8_t* b, size_t n, const std::string& name, std::string& err) {
    const float G = 1000.f / 65535.f;
    if (n < 0x30) { err = name + ": collision too small"; return false; }
    uint32_t sp = rd32(b + 0x20), cnt = rd32(b + 0x28);
    if ((uint64_t)sp + 4ull * cnt > n) { err = name + ": bad soup table"; return false; }
    Unit u;
    u.name = name;
    u.triBegin = (uint32_t)tris.size();
    for (int k = 0; k < 3; ++k) { u.mn[k] = 1e30f; u.mx[k] = -1e30f; }
    uint16_t ui = (uint16_t)units.size();
    for (uint32_t k = 0; k < cnt; ++k) {
        uint32_t s = rd32(b + sp + 4 * k);
        if ((uint64_t)s + 16 > n) { err = name + ": bad soup pointer"; return false; }
        uint32_t pp = rd32(b + s), vp = rd32(b + s + 4);
        int cx = (int8_t)b[s + 10], cy = (int8_t)b[s + 11], cz = (int8_t)b[s + 12];
        unsigned np = b[s + 14], nv = b[s + 15];
        if ((uint64_t)vp + 6ull * nv > n || (uint64_t)pp + 12ull * np > n) { err = name + ": bad soup data"; return false; }
        uint32_t base = (uint32_t)(v.size() / 3);
        for (unsigned i = 0; i < nv; ++i) {
            uint16_t q[3]; memcpy(q, b + vp + 6 * i, 6);
            float p[3] = {cx * 500.f + q[0] * G, cy * 500.f + q[1] * G, cz * 500.f + q[2] * G};
            for (int a = 0; a < 3; ++a) {
                v.push_back(p[a]);
                if (p[a] < u.mn[a]) u.mn[a] = p[a];
                if (p[a] > u.mx[a]) u.mx[a] = p[a];
            }
        }
        for (unsigned i = 0; i < np; ++i) {
            const uint8_t* o = b + pp + 12 * i;
            uint16_t surf = (uint16_t)(rd32(o) & 0xFFFF);
            const uint8_t* id = o + 4;
            bool quad = id[3] != 0xFF;
            if (id[0] >= nv || id[1] >= nv || id[2] >= nv || (quad && id[3] >= nv)) { err = name + ": bad vertex index"; return false; }
            // Quads are stored in strip order: polygon = v0, v1, v3, v2.
            uint32_t t1[3] = {base + id[0], base + id[1], base + (quad ? id[3] : id[2])};
            tris.push_back({{t1[0], t1[1], t1[2]}, surf, ui});
            if (quad) tris.push_back({{base + id[0], base + id[3], base + id[2]}, surf, ui});
        }
    }
    for (size_t t = ny.size(); t < tris.size(); ++t) {
        const float *a = vert(tris[t].i[0]), *bb = vert(tris[t].i[1]), *c = vert(tris[t].i[2]);
        float e1[3] = {bb[0] - a[0], bb[1] - a[1], bb[2] - a[2]}, e2[3] = {c[0] - a[0], c[1] - a[1], c[2] - a[2]};
        float nx = e1[1] * e2[2] - e1[2] * e2[1], nyv = e1[2] * e2[0] - e1[0] * e2[2], nz = e1[0] * e2[1] - e1[1] * e2[0];
        float L = std::sqrt(nx * nx + nyv * nyv + nz * nz);
        ny.push_back(L > 1e-9f ? std::fabs(nyv) / L : 0.f);
    }
    u.triEnd = (uint32_t)tris.size();
    for (int a = 0; a < 3; ++a) { if (u.mn[a] < mn[a]) mn[a] = u.mn[a]; if (u.mx[a] > mx[a]) mx[a] = u.mx[a]; }
    units.push_back(u);
    return true;
}

bool World::loadTrafficFile(FILE* f, std::string& err) {
    uint8_t h[0x30];
    if (fseek(f, 0, SEEK_SET) != 0 || fread(h, 1, sizeof h, f) != sizeof h || memcmp(h, "bnd2", 4) != 0) { err = "TRAFFIC.BNDL: not a bnd2 bundle"; return false; }
    uint32_t cnt = rd32(h + 0x10), eoff = rd32(h + 0x14), blk0 = rd32(h + 0x18), flags = rd32(h + 0x28);
    if (cnt == 0 || cnt > 100000) { err = "TRAFFIC.BNDL: bad resource count"; return false; }
    std::vector<uint8_t> ents((size_t)cnt * 0x50);
    if (fseek(f, (long)eoff, SEEK_SET) != 0 || fread(ents.data(), 1, ents.size(), f) != ents.size()) { err = "TRAFFIC.BNDL: cannot read the resource table"; return false; }
    std::vector<uint8_t> d;
    for (uint32_t i = 0; i < cnt && d.empty(); ++i) {
        const uint8_t* e = &ents[(size_t)i * 0x50];
        if (rd32(e + 0x44) != 0x701) continue;  // TrafficData
        uint32_t usz = rd32(e + 0x10) & 0x0FFFFFFF, dsz = rd32(e + 0x20), off = rd32(e + 0x30);
        if (usz == 0 || usz > (64u << 20)) { err = "TRAFFIC.BNDL: bad size"; return false; }
        bool compressed = (flags & 1) != 0;
        std::vector<uint8_t> raw(compressed ? dsz : usz);
        if (fseek(f, (long)(blk0 + off), SEEK_SET) != 0 || fread(raw.data(), 1, raw.size(), f) != raw.size()) { err = "TRAFFIC.BNDL: cannot read"; return false; }
        if (!compressed) { d.swap(raw); break; }
        d.resize(usz);
        z_stream zs; memset(&zs, 0, sizeof zs);
        if (inflateInit(&zs) != Z_OK) { err = "zlib init failed"; return false; }
        zs.next_in = raw.data(); zs.avail_in = (uInt)raw.size(); zs.next_out = d.data(); zs.avail_out = (uInt)d.size();
        int r = inflate(&zs, Z_FINISH);
        inflateEnd(&zs);
        if (!(r == Z_STREAM_END || (zs.avail_out == 0 && (r == Z_OK || r == Z_BUF_ERROR)))) { err = "TRAFFIC.BNDL: does not decompress"; return false; }
    }
    if (d.size() < 0x40) { err = "TRAFFIC.BNDL: no TrafficData"; return false; }
    auto u32 = [&](size_t o) -> uint32_t { return o + 4 <= d.size() ? rd32(&d[o]) : 0; };
    auto f32 = [&](size_t o) -> float { float x = 0; if (o + 4 <= d.size()) memcpy(&x, &d[o], 4); return x; };
    uint32_t nh = d[2] | (d[3] << 8), ht = u32(0xC);
    if (nh == 0 || (uint64_t)ht + 4ull * nh > d.size()) { err = "TRAFFIC.BNDL: unexpected layout"; return false; }
    laneQuads.clear();
    laneCount = 0;
    for (uint32_t k = 0; k < nh; ++k) {
        uint32_t hp = u32(ht + 4 * k);
        if (hp + 0x20 > d.size()) continue;
        uint32_t ns = d[hp], nr = d[hp + 8] | (d[hp + 9] << 8), sp = u32(hp + 0x10), rp = u32(hp + 0x14);
        if ((uint64_t)sp + 48ull * ns > d.size() || (uint64_t)rp + 32ull * nr > d.size()) continue;
        for (uint32_t s = 0; s < ns; ++s) {
            uint32_t ro = u32(sp + 48 * s), n = d[sp + 48 * s + 4];
            if (ro + n > nr || n < 2) continue;
            for (uint32_t i = 0; i + 1 < n; ++i) {
                size_t a = rp + 32 * (size_t)(ro + i), b = a + 32;
                LaneQuad q;
                for (int j = 0; j < 3; ++j) {
                    q.p[0][j] = f32(a + 4 * j);      // left i
                    q.p[1][j] = f32(a + 16 + 4 * j); // right i
                    q.p[2][j] = f32(b + 16 + 4 * j); // right i+1
                    q.p[3][j] = f32(b + 4 * j);      // left i+1
                }
                q.lane = laneCount;
                laneQuads.push_back(q);
            }
            ++laneCount;
        }
    }
    if (laneQuads.empty()) { err = "TRAFFIC.BNDL: no lanes"; return false; }
    // grid (same cells as the collision grid)
    if (gw > 0) {
        size_t nc = (size_t)gw * gh;
        laneCellStart.assign(nc + 1, 0);
        auto range = [&](const LaneQuad& q, int& x0, int& x1, int& z0, int& z1) {
            float mnx = q.p[0][0], mxx = mnx, mnz = q.p[0][2], mxz = mnz;
            for (int i = 1; i < 4; ++i) { mnx = std::min(mnx, q.p[i][0]); mxx = std::max(mxx, q.p[i][0]); mnz = std::min(mnz, q.p[i][2]); mxz = std::max(mxz, q.p[i][2]); }
            x0 = cellX(mnx); x1 = cellX(mxx); z0 = cellZ(mnz); z1 = cellZ(mxz);
        };
        int x0, x1, z0, z1;
        for (const LaneQuad& q : laneQuads) {
            range(q, x0, x1, z0, z1);
            for (int z = z0; z <= z1; ++z) for (int x = x0; x <= x1; ++x) laneCellStart[(size_t)z * gw + x + 1]++;
        }
        for (size_t i = 0; i < nc; ++i) laneCellStart[i + 1] += laneCellStart[i];
        laneCellQuads.assign(laneCellStart[nc], 0);
        std::vector<uint32_t> fill(laneCellStart.begin(), laneCellStart.end() - 1);
        for (uint32_t qi = 0; qi < laneQuads.size(); ++qi) {
            range(laneQuads[qi], x0, x1, z0, z1);
            for (int z = z0; z <= z1; ++z) for (int x = x0; x <= x1; ++x) laneCellQuads[fill[(size_t)z * gw + x]++] = qi;
        }
        laneStamp.assign(laneQuads.size(), 0);
        laneStampId = 0;
    }
    return true;
}

void World::buildGrid(float cellSize) {
    cell = cellSize;
    gx0 = mn[0] - 1; gz0 = mn[2] - 1;
    gw = (int)((mx[0] - gx0) / cell) + 2;
    gh = (int)((mx[2] - gz0) / cell) + 2;
    size_t nc = (size_t)gw * gh;
    cellStart.assign(nc + 1, 0);
    auto range = [&](uint32_t t, int& x0, int& x1, int& z0, int& z1) {
        const float *a = vert(tris[t].i[0]), *b = vert(tris[t].i[1]), *c = vert(tris[t].i[2]);
        x0 = cellX(std::min(a[0], std::min(b[0], c[0]))); x1 = cellX(std::max(a[0], std::max(b[0], c[0])));
        z0 = cellZ(std::min(a[2], std::min(b[2], c[2]))); z1 = cellZ(std::max(a[2], std::max(b[2], c[2])));
    };
    int x0, x1, z0, z1;
    for (uint32_t t = 0; t < tris.size(); ++t) {
        range(t, x0, x1, z0, z1);
        for (int z = z0; z <= z1; ++z) for (int x = x0; x <= x1; ++x) cellStart[(size_t)z * gw + x + 1]++;
    }
    for (size_t c = 0; c < nc; ++c) cellStart[c + 1] += cellStart[c];
    cellTris.assign(cellStart[nc], 0);
    std::vector<uint32_t> fill(cellStart.begin(), cellStart.end() - 1);
    for (uint32_t t = 0; t < tris.size(); ++t) {
        range(t, x0, x1, z0, z1);
        for (int z = z0; z <= z1; ++z) for (int x = x0; x <= x1; ++x) cellTris[fill[(size_t)z * gw + x]++] = t;
    }
    stamp.assign(tris.size(), 0);
    stampId = 0;
}

// Height of triangle t at (x, z), or false if (x, z) is outside its projection.
static bool triHeight(const World& w, uint32_t t, float x, float z, float& y) {
    const float *a = w.vert(w.tris[t].i[0]), *b = w.vert(w.tris[t].i[1]), *c = w.vert(w.tris[t].i[2]);
    float d = (b[2] - c[2]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[2] - c[2]);
    if (std::fabs(d) < 1e-6f) return false;
    float l1 = ((b[2] - c[2]) * (x - c[0]) + (c[0] - b[0]) * (z - c[2])) / d;
    float l2 = ((c[2] - a[2]) * (x - c[0]) + (a[0] - c[0]) * (z - c[2])) / d;
    float l3 = 1.f - l1 - l2;
    const float e = -1e-5f;
    if (l1 < e || l2 < e || l3 < e) return false;
    y = l1 * a[1] + l2 * b[1] + l3 * c[1];
    return true;
}

void World::groundHits(float x, float z, std::vector<Hit>& out) const {
    out.clear();
    forTrisInRect(x, z, x, z, [&](uint32_t t) {
        if (ny[t] < 0.02f) return;  // vertical faces have no height at a point
        float y;
        if (triHeight(*this, t, x, z, y)) out.push_back({y, t});
    });
    std::sort(out.begin(), out.end(), [](const Hit& a, const Hit& b) { return a.y > b.y; });
}

bool World::pickGround(float x, float z, float preferY, bool topmost, Hit& h) const {
    std::vector<Hit> hits;
    groundHits(x, z, hits);
    if (hits.empty()) return false;
    if (topmost) { h = hits[0]; return true; }
    h = hits[0];
    for (const Hit& k : hits) if (std::fabs(k.y - preferY) < std::fabs(h.y - preferY)) h = k;
    return true;
}

// ---------------------------------------------------------------- 2D geometry
struct V2 { float x, z; };

static float dot2(V2 a, V2 b) { return a.x * b.x + a.z * b.z; }

static V2 closestOnSeg(V2 p, V2 a, V2 b) {
    V2 ab{b.x - a.x, b.z - a.z};
    float L = dot2(ab, ab);
    float t = L > 1e-12f ? dot2({p.x - a.x, p.z - a.z}, ab) / L : 0.f;
    t = t < 0 ? 0 : (t > 1 ? 1 : t);
    return {a.x + ab.x * t, a.z + ab.z * t};
}

static float dist2(V2 a, V2 b) { float dx = a.x - b.x, dz = a.z - b.z; return dx * dx + dz * dz; }

// Do the convex polygons A (rectangle) and B (1..n points) overlap? Separating axis test.
static bool convexOverlap(const V2* A, int na, const V2* B, int nb) {
    auto separated = [&](V2 axis) {
        float amin = 1e30f, amax = -1e30f, bmin = 1e30f, bmax = -1e30f;
        for (int i = 0; i < na; ++i) { float d = dot2(A[i], axis); amin = std::min(amin, d); amax = std::max(amax, d); }
        for (int i = 0; i < nb; ++i) { float d = dot2(B[i], axis); bmin = std::min(bmin, d); bmax = std::max(bmax, d); }
        return amax < bmin || bmax < amin;
    };
    for (int i = 0; i < na; ++i) {
        V2 e{A[(i + 1) % na].x - A[i].x, A[(i + 1) % na].z - A[i].z};
        if (separated({-e.z, e.x})) return false;
    }
    if (nb >= 2) {
        for (int i = 0; i < nb; ++i) {
            V2 e{B[(i + 1) % nb].x - B[i].x, B[(i + 1) % nb].z - B[i].z};
            if (dot2(e, e) < 1e-12f) continue;
            if (separated({-e.z, e.x})) return false;
        }
    }
    return true;
}

// Distance between the rectangle and polygon B; pa/pb receive the closest points.
static float polyDistance(const V2* A, int na, const V2* B, int nb, V2& pa, V2& pb) {
    if (convexOverlap(A, na, B, nb)) {
        float cx = 0, cz = 0;
        for (int i = 0; i < nb; ++i) { cx += B[i].x; cz += B[i].z; }
        pa = pb = {cx / nb, cz / nb};
        return 0.f;
    }
    float best = 1e30f;
    auto tryPair = [&](V2 p, V2 a, V2 b, bool pOnA) {
        V2 q = closestOnSeg(p, a, b);
        float d = dist2(p, q);
        if (d < best) { best = d; if (pOnA) { pa = p; pb = q; } else { pa = q; pb = p; } }
    };
    for (int i = 0; i < na; ++i) {
        V2 a0 = A[i], a1 = A[(i + 1) % na];
        for (int j = 0; j < nb; ++j) {
            V2 b0 = B[j], b1 = B[(j + 1) % nb];
            tryPair(a0, b0, b1, true);
            tryPair(b0, a0, a1, false);
            if (nb == 1) continue;
            tryPair(a1, b0, b1, true);
            tryPair(b1, a0, a1, false);
        }
    }
    return std::sqrt(best);
}

// Clip triangle t to lo <= y <= hi; returns the clipped polygon's (x, z) points.
static int clipBand(const World& w, uint32_t t, float lo, float hi, V2* out) {
    float P[8][3], Q[8][3];
    int n = 3;
    for (int k = 0; k < 3; ++k) memcpy(P[k], w.vert(w.tris[t].i[k]), 12);
    auto clip = [&](float lim, bool keepAbove) {
        int m = 0;
        for (int i = 0; i < n; ++i) {
            const float* a = P[i];
            const float* b = P[(i + 1) % n];
            bool ain = keepAbove ? a[1] >= lim : a[1] <= lim;
            bool bin = keepAbove ? b[1] >= lim : b[1] <= lim;
            if (ain) { memcpy(Q[m++], a, 12); }
            if (ain != bin) {
                float s = (lim - a[1]) / (b[1] - a[1]);
                Q[m][0] = a[0] + (b[0] - a[0]) * s; Q[m][1] = lim; Q[m][2] = a[2] + (b[2] - a[2]) * s; ++m;
            }
        }
        n = m;
        memcpy(P, Q, sizeof(float) * 3 * m);
    };
    clip(lo, true);
    if (n) clip(hi, false);
    for (int i = 0; i < n; ++i) out[i] = {P[i][0], P[i][2]};
    return n;
}

// ---------------------------------------------------------------- checks
static void addMsg(Check& c, int level, const char* fmt, ...) __attribute__((format(printf, 3, 4)));
static void addMsg(Check& c, int level, const char* fmt, ...) {
    char buf[256];
    va_list ap; va_start(ap, fmt); vsnprintf(buf, sizeof buf, fmt, ap); va_end(ap);
    c.msgs.push_back(std::string(level == 2 ? "[X] " : level == 1 ? "[!] " : "") + buf);
    if (level > c.level) c.level = level;
}

Check checkSpot(const World& w, const Spot& s, const CheckParams& p) {
    Check c;
    std::vector<Hit> hits;
    w.groundHits(s.x, s.z, hits);
    if (hits.empty()) { addMsg(c, 2, "No ground under the point."); return c; }
    Hit h = hits[0];
    for (const Hit& k : hits) if (std::fabs(k.y - s.y) < std::fabs(h.y - s.y)) h = k;
    c.ground = true; c.gy = h.y; c.tri = h.tri; c.surf = w.tris[h.tri].surf; c.ny = w.ny[h.tri];
    if (std::fabs(h.y - s.y) > 2.f) addMsg(c, 2, "Point is %.1f m %s the nearest surface.", std::fabs(h.y - s.y), s.y > h.y ? "above" : "below");
    uint16_t surf = c.surf;

    // Traffic lanes: distance from the car rectangle to the nearest lane piece at about the same height.
    float fx = s.dx, fz = s.dz, L = std::sqrt(fx * fx + fz * fz);
    if (L < 1e-6f) { fx = 0; fz = 1; } else { fx /= L; fz /= L; }
    float rx = fz, rz = -fx;  // perpendicular
    float hl = p.carLen * 0.5f, hw = p.carWid * 0.5f;
    V2 rect[4] = {{s.x + fx * hl + rx * hw, s.z + fz * hl + rz * hw}, {s.x + fx * hl - rx * hw, s.z + fz * hl - rz * hw},
                  {s.x - fx * hl - rx * hw, s.z - fz * hl - rz * hw}, {s.x - fx * hl + rx * hw, s.z - fz * hl + rz * hw}};
    if (!w.laneQuads.empty()) {
        float lreach = hl + hw + p.laneFar + 2.f;
        float best = 1e9f;
        w.forLanesInRect(s.x - lreach, s.z - lreach, s.x + lreach, s.z + lreach, [&](uint32_t qi) {
            const LaneQuad& q = w.laneQuads[qi];
            float ay = (q.p[0][1] + q.p[1][1] + q.p[2][1] + q.p[3][1]) * 0.25f;
            if (std::fabs(ay - c.gy) > 2.5f) return;  // another level (bridge / underpass)
            V2 poly[4] = {{q.p[0][0], q.p[0][2]}, {q.p[1][0], q.p[1][2]}, {q.p[2][0], q.p[2][2]}, {q.p[3][0], q.p[3][2]}};
            V2 pa{0, 0}, pb{0, 0};
            float dd = polyDistance(rect, 4, poly, 4, pa, pb);
            if (dd < best) { best = dd; c.laneA[0] = pa.x; c.laneA[1] = pa.z; c.laneB[0] = pb.x; c.laneB[1] = pb.z; }
        });
        c.laneDist = best;
    }
    bool haveLanes = c.laneDist >= 0;
    bool inLane = haveLanes && c.laneDist <= 0.f;
    bool nearLane = haveLanes && c.laneDist <= p.laneFar;
    bool shoulder = haveLanes && !inLane && nearLane;  // clear of the lanes, next to them

    if ((surf & 0xFF) == 0x30) addMsg(c, 2, "On water.");
    else if (!surfIsRoad(surf) && !shoulder) addMsg(c, 1, "Not on the road (%s).", surfName(surf));
    if (inLane) addMsg(c, 1, "In a traffic lane - traffic drives here.");
    else if (haveLanes && !nearLane) addMsg(c, 1, "No traffic lane within %.0f m at this height - is this beside the road?", p.laneFar);
    float slope = std::acos(std::min(1.f, c.ny)) * 57.29578f;
    if (slope > p.maxSlopeDeg) addMsg(c, 1, "Steep ground: %.0f deg.", slope);

    // Footprint: 3 x 3 samples over the car rectangle.
    for (int a = -1; a <= 1; ++a)
        for (int b = -1; b <= 1; ++b) {
            float px = s.x + fx * hl * a * 0.95f + rx * hw * b * 0.95f, pz = s.z + fz * hl * a * 0.95f + rz * hw * b * 0.95f;
            std::vector<Hit> hh;
            w.groundHits(px, pz, hh);
            c.fpSamples++;
            const Hit* best = nullptr;
            for (const Hit& k : hh) if (std::fabs(k.y - c.gy) < 1.0f && (!best || std::fabs(k.y - c.gy) < std::fabs(best->y - c.gy))) best = &k;
            if (best) { c.fpGround++; if (surfIsRoad(w.tris[best->tri].surf)) c.fpRoad++; }
        }
    if (c.fpGround < c.fpSamples) addMsg(c, 1, "Ground missing under part of the car (%d/%d samples) - drop or kerb edge.", c.fpSamples - c.fpGround, c.fpSamples);
    else if (surfIsRoad(surf) && c.fpRoad < c.fpSamples && !shoulder) addMsg(c, 1, "Car partly off the road (%d/%d samples on road).", c.fpRoad, c.fpSamples);

    // Obstacles: steep surfaces within the body's height band.
    float reach = hl + hw + p.warnClear + 1.f;
    float lo = c.gy + p.bandLo, hi = c.gy + p.bandHi;
    w.forTrisInRect(s.x - reach, s.z - reach, s.x + reach, s.z + reach, [&](uint32_t t) {
        if (w.ny[t] >= 0.5f) return;
        V2 poly[8];
        int n = clipBand(w, t, lo, hi, poly);
        if (n == 0) return;
        V2 pa{0, 0}, pb{0, 0};
        float d = polyDistance(rect, 4, poly, n, pa, pb);
        if (d < c.clearance) { c.clearance = d; c.nearA[0] = pa.x; c.nearA[1] = pa.z; c.nearB[0] = pb.x; c.nearB[1] = pb.z; }
    });
    if (c.clearance <= 0.f) addMsg(c, 2, "Car overlaps a wall / barrier / object.");
    else if (c.clearance < p.warnClear) addMsg(c, 1, "Obstacle only %.2f m from the car.", c.clearance);

    // Roof.
    for (const Hit& k : hits)
        if (k.y > c.gy + 1.5f && k.y <= c.gy + p.roofMax && (c.roof < 0 || k.y - c.gy < c.roof)) c.roof = k.y - c.gy;
    if (c.roof >= 0) addMsg(c, 1, "Covered: surface %.1f m overhead (tunnel or under a bridge).", c.roof);

    if (c.level == 0) {
        char obs[64], lane[64];
        if (c.clearance > 1e8f) snprintf(obs, sizeof obs, "no obstacle within 3 m");
        else snprintf(obs, sizeof obs, "nearest obstacle %.2f m", c.clearance);
        if (shoulder) snprintf(lane, sizeof lane, ", clear of traffic lanes by %.1f m", c.laneDist);
        else lane[0] = 0;
        bool onShoulder = shoulder && (!surfIsRoad(surf) || c.fpRoad < c.fpSamples || surf == 0x0801);
        std::string where;
        if (!shoulder) where = std::string("on ") + surfName(surf);
        else if (surf == 0x0801) where = "on the shoulder";
        else if (surfIsRoad(surf) && !onShoulder) where = "on the road, outside the traffic lanes";
        else if (surfIsRoad(surf)) where = "on the road edge";
        else where = std::string("on the shoulder (") + surfName(surf) + ")";
        addMsg(c, 0, "OK: %s, %s.", where.c_str(), obs);
        if (lane[0]) c.msgs.back().insert(c.msgs.back().size() - 1, lane);
    }
    return c;
}

// Distance one can travel from (x, y, z) along (dx, dz) while staying on road surface (following slopes).
static float roadRun(const World& w, float x, float y, float z, float dx, float dz, float maxLen) {
    const float step = 1.f;
    std::vector<Hit> hits;
    float cy = y;
    for (float d = step; d <= maxLen; d += step) {
        w.groundHits(x + dx * d, z + dz * d, hits);
        const Hit* best = nullptr;
        for (const Hit& k : hits)
            if (std::fabs(k.y - cy) < 1.5f && (!best || std::fabs(k.y - cy) < std::fabs(best->y - cy))) best = &k;
        if (!best || !surfIsRoad(w.tris[best->tri].surf)) return d - step;
        cy = best->y;
    }
    return maxLen;
}

bool laneDirection(const World& w, float x, float y, float z, float& dx, float& dz) {
    // Direction of the nearest traffic lane piece (within 40 m, at about the same height).
    const float R = 40.f;
    float best = 1e30f, bx = 0, bz = 0;
    w.forLanesInRect(x - R, z - R, x + R, z + R, [&](uint32_t qi) {
        const LaneQuad& q = w.laneQuads[qi];
        float cy = (q.p[0][1] + q.p[1][1] + q.p[2][1] + q.p[3][1]) * 0.25f;
        if (std::fabs(cy - y) > 3.f) return;
        float cx = (q.p[0][0] + q.p[1][0] + q.p[2][0] + q.p[3][0]) * 0.25f, cz = (q.p[0][2] + q.p[1][2] + q.p[2][2] + q.p[3][2]) * 0.25f;
        float d2 = (cx - x) * (cx - x) + (cz - z) * (cz - z);
        float ex = (q.p[3][0] + q.p[2][0]) - (q.p[0][0] + q.p[1][0]), ez = (q.p[3][2] + q.p[2][2]) - (q.p[0][2] + q.p[1][2]);
        if (d2 < best && ex * ex + ez * ez > 1e-4f) { best = d2; bx = ex; bz = ez; }
    });
    if (best > R * R) return false;
    float L = std::sqrt(bx * bx + bz * bz);
    bx /= L; bz /= L;
    if (bx * dx + bz * dz < 0) { bx = -bx; bz = -bz; }
    dx = bx; dz = bz;
    return true;
}

bool roadDirection(const World& w, float x, float y, float z, float& dx, float& dz) {
    // The road runs where a car can travel furthest on road surface in both directions.
    const float maxLen = 30.f;
    auto score = [&](float deg) {
        float a = deg / 57.29578f, ex = std::sin(a), ez = std::cos(a);
        return roadRun(w, x, y, z, ex, ez, maxLen) + roadRun(w, x, y, z, -ex, -ez, maxLen);
    };
    float best = -1, bestDeg = 0;
    for (float deg = 0; deg < 180; deg += 3) { float s = score(deg); if (s > best) { best = s; bestDeg = deg; } }
    // refine; when several angles tie (long straight runs up to the limit), take the middle of the tied range
    float lo = bestDeg, hi = bestDeg;
    for (float deg = bestDeg - 3; deg >= bestDeg - 60; deg -= 0.5f) { if (score(deg) >= best) lo = deg; else break; }
    for (float deg = bestDeg + 0.5f; deg <= bestDeg + 60; deg += 0.5f) { float s = score(deg); if (s > best) { best = s; lo = hi = deg; } else if (s >= best) hi = deg; else break; }
    if (best < 8.f) return laneDirection(w, x, y, z, dx, dz);
    float deg = (lo + hi) * 0.5f, a = deg / 57.29578f;
    float ox = std::sin(a), oz = std::cos(a);
    if (ox * dx + oz * dz < 0) { ox = -ox; oz = -oz; }
    dx = ox; dz = oz;
    return true;
}

}  // namespace mt
