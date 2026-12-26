// Custom grid (16.23; the Remastered helper's SR_Grid, v63; HP2010 has no wraps, so wrap is always 0 here): the cars, paints and wraps that can be chosen for the AI, and their ini text.
// No Windows or game code in here.
#pragma once
#include <stdint.h>

enum GridMode { kGridRandom, kGridCustom, kGridModeCount };
enum GridSide { kGridRacers, kGridCops, kGridSideCount };
const int kGridSlots = 7;  // cars per side (ini [CustomRacers] Racer1-7, [CustomCops] Cop1-7)

// One AI car. car 0 = Random (an empty ini field). Otherwise a paint of the car (colour), or a premade wrap (1-4) on
// the car's first paint.
struct GridCar { uint32_t car, colour; int wrap; };
inline bool GridSame(const GridCar& a, const GridCar& b) { return a.car == b.car && a.colour == b.colour && a.wrap == b.wrap; }

int Grid_CarCount(int side);
const char* Grid_CarName(uint32_t car);                  // "Random" for 0
uint32_t Grid_CarAt(int side, int index);                // in alphabetical order (v63)
int Grid_FinishCount(uint32_t car);                      // paints + wraps; 0 for Random
GridCar Grid_FinishAt(uint32_t car, int index);          // paints first, then the wraps
int Grid_FinishIndex(const GridCar& g);                  // where g is in that list
int Grid_PaintCount(uint32_t car);
const char* Grid_FinishName(const GridCar& g, char* buf, int size);  // "Random" for a random car

// "<car>, <paint or wrap>": names as shown in the menu, or ids; "Wrap 1" - "Wrap 4". Empty = Random. A missing or unknown
// finish becomes the car's first paint; an unknown car (or one of the other side) becomes Random. False if the text had
// something unknown in it.
bool Grid_Parse(int side, const char* text, GridCar* out);
void Grid_Format(const GridCar& g, char* out, int size);  // the text Grid_Parse reads; "" for Random
