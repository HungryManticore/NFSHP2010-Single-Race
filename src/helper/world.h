// Copied from the Cop Spawn Map tool (_mod_sources\MapTool\app): collision loader and spot checks, used by safe_respawn.inc.
// Cop Spawn Map – world collision data (HP2010 PC) and spawn checks.
// Portable C++17 (no Windows headers) so it can be tested natively.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace mt {

// Map layers (draw toggles).
enum Layer : uint8_t { L_ROAD = 0, L_TERRAIN, L_OBJECT, L_WATER, L_WALL, L_COUNT };

struct Unit {
    std::string name;
    float mn[3] = {0, 0, 0}, mx[3] = {0, 0, 0};
    uint32_t triBegin = 0, triEnd = 0;
};

struct Tri {
    uint32_t i[3];
    uint16_t surf;  // low 16 bits of the collision tag
    uint16_t unit;
};

struct Hit {
    float y;
    uint32_t tri;
};

// One piece of a traffic lane between two consecutive rungs: corners left_i, right_i, right_i+1, left_i+1 (x, y, z).
struct LaneQuad {
    float p[4][3];
    uint32_t lane;  // lane section index
};

// Surface helpers. The low byte of the surface id is its class:
// 0x01/0x03 road, 0x08 wall/barrier, 0x11 terrain, 0x00 rock/object, 0x30 water.
bool surfIsRoad(uint16_t s);
Layer surfLayer(uint16_t s);
const char* surfName(uint16_t s);

class World {
public:
    std::vector<float> v;   // x, y, z per vertex (Y up, world metres)
    std::vector<Tri> tris;
    std::vector<float> ny;  // |normal.y| per triangle (0 = vertical or degenerate)
    std::vector<Unit> units;
    float mn[3] = {1e30f, 1e30f, 1e30f}, mx[3] = {-1e30f, -1e30f, -1e30f};

    // Traffic lanes (SEACREST\\TRAFFIC.BNDL, TrafficData type 0x701). Call buildGrid first.
    std::vector<LaneQuad> laneQuads;
    uint32_t laneCount = 0;
    bool loadTrafficFile(FILE* f, std::string& err);

    // Reads the PolygonSoupList (resource type 0x60) of one TRK_UNIT bundle and appends it.
    bool loadUnitFile(FILE* f, const std::string& name, std::string& err);
    // Appends an already extracted PolygonSoupList.
    bool addPsl(const uint8_t* b, size_t n, const std::string& name, std::string& err);
    void buildGrid(float cellSize = 16.f);

    // All surfaces crossing the vertical line at (x, z), highest first.
    void groundHits(float x, float z, std::vector<Hit>& out) const;
    // topmost = the highest surface; otherwise the one closest to preferY.
    bool pickGround(float x, float z, float preferY, bool topmost, Hit& h) const;

    const float* vert(uint32_t i) const { return &v[3 * (size_t)i]; }
    size_t triCount() const { return tris.size(); }

    // Calls f(triIndex) once for every triangle whose cell overlaps the rectangle.
    template <class F>
    void forTrisInRect(float x0, float z0, float x1, float z1, F f) const {
        if (gw == 0) return;
        if (++stampId == 0) { std::fill(stamp.begin(), stamp.end(), 0u); stampId = 1; }
        int cx0 = cellX(x0), cx1 = cellX(x1), cz0 = cellZ(z0), cz1 = cellZ(z1);
        for (int cz = cz0; cz <= cz1; ++cz)
            for (int cx = cx0; cx <= cx1; ++cx) {
                size_t c = (size_t)cz * gw + cx;
                for (uint32_t k = cellStart[c]; k < cellStart[c + 1]; ++k) {
                    uint32_t t = cellTris[k];
                    if (stamp[t] != stampId) { stamp[t] = stampId; f(t); }
                }
            }
    }

    // Calls f(quadIndex) once for every lane quad whose cell overlaps the rectangle.
    template <class F>
    void forLanesInRect(float x0, float z0, float x1, float z1, F f) const {
        if (gw == 0 || laneCellStart.empty()) return;
        if (++laneStampId == 0) { std::fill(laneStamp.begin(), laneStamp.end(), 0u); laneStampId = 1; }
        int cx0 = cellX(x0), cx1 = cellX(x1), cz0 = cellZ(z0), cz1 = cellZ(z1);
        for (int cz = cz0; cz <= cz1; ++cz)
            for (int cx = cx0; cx <= cx1; ++cx) {
                size_t c = (size_t)cz * gw + cx;
                for (uint32_t k = laneCellStart[c]; k < laneCellStart[c + 1]; ++k) {
                    uint32_t q = laneCellQuads[k];
                    if (laneStamp[q] != laneStampId) { laneStamp[q] = laneStampId; f(q); }
                }
            }
    }

private:
    std::vector<uint32_t> laneCellStart, laneCellQuads;
    mutable std::vector<uint32_t> laneStamp;
    mutable uint32_t laneStampId = 0;
    float cell = 16.f, gx0 = 0, gz0 = 0;
    int gw = 0, gh = 0;
    std::vector<uint32_t> cellStart, cellTris;
    mutable std::vector<uint32_t> stamp;
    mutable uint32_t stampId = 0;
    int cellX(float x) const { int c = (int)((x - gx0) / cell); return c < 0 ? 0 : (c >= gw ? gw - 1 : c); }
    int cellZ(float z) const { int c = (int)((z - gz0) / cell); return c < 0 ? 0 : (c >= gh ? gh - 1 : c); }
};

// ---- Spawn checks ----
struct Spot { float x, y, z, dx, dz; };

struct CheckParams {
    float carLen = 4.8f, carWid = 2.0f;  // footprint (m)
    float warnClear = 0.75f;             // warn when an obstacle is closer than this (m)
    float bandLo = 0.25f, bandHi = 2.0f; // obstacle height band above the ground (m); below = kerbs
    float roofMax = 15.f;                // look this far up for a roof (m)
    float maxSlopeDeg = 12.f;
    float laneFar = 30.f;                // warn when no traffic lane is this close (m)
};

struct Check {
    int level = 0;  // 0 ok, 1 warning, 2 problem
    bool ground = false;
    float gy = 0, ny = 1;
    uint16_t surf = 0;
    uint32_t tri = 0;
    int fpGround = 0, fpRoad = 0, fpSamples = 0;
    float clearance = 1e9f;          // m; 0 = touching / overlapping
    float nearA[2] = {0, 0}, nearB[2] = {0, 0};  // closest car point / obstacle point (x, z)
    float roof = -1;                 // height of the lowest surface overhead, -1 = none
    float laneDist = -1;             // distance from the car to the nearest traffic lane (0 = in a lane), -1 = no lane data
    float laneA[2] = {0, 0}, laneB[2] = {0, 0};  // closest car point / lane point (x, z)
    std::vector<std::string> msgs;
};

Check checkSpot(const World& w, const Spot& s, const CheckParams& p);
// Direction of the road around (x, y, z) from the shape of nearby road surfaces.
// The result keeps the sign closest to (dx, dz). Returns false if there is too little road.
bool roadDirection(const World& w, float x, float y, float z, float& dx, float& dz);
// Direction of the nearest traffic lane (fallback when the point is not on road surface).
bool laneDirection(const World& w, float x, float y, float z, float& dx, float& dz);

}  // namespace mt
