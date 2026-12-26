// Custom grid (v62), see SR_Grid.h.
#include "SR_Grid.h"
#include <stdio.h>
#include <string.h>
#include "VehicleTable.h"
#include "GridFinishes.h"

static_assert(sizeof(kGridFinishes) / sizeof(kGridFinishes[0]) == sizeof(kVehicles) / sizeof(kVehicles[0]),
              "GridFinishes.h does not match VehicleTable.h");

namespace {

int Side(const Vehicle& v) { return v.side == 3 ? kGridCops : kGridRacers; }

int Find(uint32_t car) {
    if (car)
        for (int i = 0; i < kVehicleCount; ++i)
            if (kVehicles[i].id == car) return i;
    return -1;
}
const GridFinishes* Finishes(uint32_t car) {
    int i = Find(car);
    return i >= 0 && kGridFinishes[i].vehicle == car ? &kGridFinishes[i] : nullptr;
}

char Low(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
bool Same(const char* a, const char* b) {
    while (*a && Low(*a) == Low(*b)) ++a, ++b;
    return Low(*a) == Low(*b);
}
// a comes after b in the alphabet.
bool After(const char* a, const char* b) {
    while (*a && Low(*a) == Low(*b)) ++a, ++b;
    return (unsigned char)Low(*a) > (unsigned char)Low(*b);
}
// Copies [from, to) without the blanks around it.
void Trim(const char* from, const char* to, char* out, int size) {
    while (from < to && (*from == ' ' || *from == '\t')) ++from;
    while (to > from && (to[-1] == ' ' || to[-1] == '\t')) --to;
    int n = (int)(to - from);
    if (n > size - 1) n = size - 1;
    memcpy(out, from, (size_t)n);
    out[n] = 0;
}
bool Number(const char* t, uint32_t* v) {
    uint32_t n = 0;
    int k = 0;
    for (; t[k]; ++k) {
        if (t[k] < '0' || t[k] > '9' || k > 8) return false;
        n = n * 10 + (uint32_t)(t[k] - '0');
    }
    *v = n;
    return k > 0;
}

}  // namespace

int Grid_CarCount(int side) {
    int n = 0;
    for (int i = 0; i < kVehicleCount; ++i) n += Side(kVehicles[i]) == side;
    return n;
}
uint32_t Grid_CarAt(int side, int index) {
    static uint8_t order[kVehicleCount];  // kVehicles indices by name; one thread (the overlay's)
    static bool sorted;
    if (!sorted) {
        for (int i = 0; i < kVehicleCount; ++i) {
            int k = i;
            for (; k > 0 && After(kVehicles[order[k - 1]].name, kVehicles[i].name); --k) order[k] = order[k - 1];
            order[k] = (uint8_t)i;
        }
        sorted = true;
    }
    for (int i = 0; i < kVehicleCount; ++i)
        if (Side(kVehicles[order[i]]) == side && index-- == 0) return kVehicles[order[i]].id;
    return 0;
}
const char* Grid_CarName(uint32_t car) {
    int i = Find(car);
    return i < 0 ? "Random" : kVehicles[i].name;
}

int Grid_PaintCount(uint32_t car) {
    const GridFinishes* f = Finishes(car);
    return f ? f->count : 0;
}
int Grid_FinishCount(uint32_t car) {
    const GridFinishes* f = Finishes(car);
    return f ? f->count + f->wraps : 0;
}
GridCar Grid_FinishAt(uint32_t car, int index) {
    const GridFinishes* f = Finishes(car);
    if (!f) return GridCar{0, 0, 0};
    if (index < 0 || index >= f->count + f->wraps) index = 0;
    if (index < f->count) return GridCar{car, kGridPaints[f->first + index].id, 0};
    return GridCar{car, kGridPaints[f->first].id, index - f->count + 1};
}
int Grid_FinishIndex(const GridCar& g) {
    for (int i = 0, n = Grid_FinishCount(g.car); i < n; ++i)
        if (GridSame(Grid_FinishAt(g.car, i), g)) return i;
    return 0;
}
const char* Grid_FinishName(const GridCar& g, char* buf, int size) {
    const GridFinishes* f = Finishes(g.car);
    if (!f) return "Random";
    if (g.wrap) {
        snprintf(buf, (size_t)size, "Wrap %d", g.wrap);
        return buf;
    }
    for (int i = 0; i < f->count; ++i)
        if (kGridPaints[f->first + i].id == g.colour) return kGridPaints[f->first + i].name;
    return kGridPaints[f->first].name;
}

bool Grid_Parse(int side, const char* text, GridCar* out) {
    *out = GridCar{0, 0, 0};
    const char *end = text + strlen(text), *comma = strchr(text, ',');
    char car[96], fin[64] = "";
    Trim(text, comma ? comma : end, car, sizeof(car));
    if (comma) Trim(comma + 1, end, fin, sizeof(fin));
    if (!car[0] || Same(car, "Random")) return !fin[0] || Same(fin, "Random");
    uint32_t id = 0;
    bool num = Number(car, &id);
    int at = -1;
    for (int i = 0; i < kVehicleCount && at < 0; ++i)
        if (Side(kVehicles[i]) == side && (num ? kVehicles[i].id == id : Same(car, kVehicles[i].name))) at = i;
    if (at < 0) return false;
    *out = Grid_FinishAt(kVehicles[at].id, 0);
    if (!fin[0]) return true;
    uint32_t pid = 0;
    bool pnum = Number(fin, &pid);
    char noSpace[8] = "";
    for (int i = 0; i < Grid_FinishCount(out->car); ++i) {
        GridCar g = Grid_FinishAt(kVehicles[at].id, i);
        char b[32];
        if (g.wrap) snprintf(noSpace, sizeof(noSpace), "Wrap%d", g.wrap);
        if (pnum ? !g.wrap && g.colour == pid : Same(fin, Grid_FinishName(g, b, sizeof(b))) || (g.wrap && Same(fin, noSpace))) {
            *out = g;
            return true;
        }
    }
    return false;
}

void Grid_Format(const GridCar& g, char* out, int size) {
    char b[32];
    if (Find(g.car) < 0) out[0] = 0;
    else snprintf(out, (size_t)size, "%s, %s", Grid_CarName(g.car), Grid_FinishName(g, b, sizeof(b)));
}
