
// ===================================================================== custom grid (16.23, port of NFSHPR helper 62 / 63)
// Race Settings "Grid" (ini [Event] Grid=Random|Custom) and its Grid tab: with Custom the AI racers and cops drive the
// cars and paints of ini [CustomRacers] / [CustomCops] (SR_Grid.h), any class mixed; an empty field = a random car of the
// player's class. The cars go into the event record like the random picks (PickOpponentsAtStart), the paints through
// GetOpponentColourId.
static const char* const kGridNames[kGridModeCount] = {"Random", "Custom"};
static const char* const kGridSections[kGridSideCount] = {"CustomRacers", "CustomCops"};
static std::string GridKey(int side, int slot) { return (side == kGridCops ? "Cop" : "Racer") + std::to_string(slot + 1); }

// Appended to an ini without the sections, so the comments come with them.
static const char kGridIni[] =
    "\r\n; ---- Custom grid (helper 16.23), used when [Event] Grid=Custom. Set in Race Settings, tab Grid, or here.\r\n"
    "; Each field: car, paint - names as in the menu, or ids.\r\n"
    ";   Racer1=Porsche Boxster Spyder, Guards Red\r\n"
    "; Cars of any class can be mixed. Empty = a random car of your class. Only as many fields as the event has AI\r\n"
    "; racers / cops are used.\r\n"
    "[CustomRacers]\r\n"
    "Racer1=\r\nRacer2=\r\nRacer3=\r\nRacer4=\r\nRacer5=\r\nRacer6=\r\nRacer7=\r\n"
    "[CustomCops]\r\n"
    "Cop1=\r\nCop2=\r\nCop3=\r\nCop4=\r\nCop5=\r\nCop6=\r\nCop7=\r\n";

static void EnsureGridIni() {  // at the start and at every Single Race event
    if (IniString("Event", "Grid", "\x01") == "\x01") WritePrivateProfileStringA("Event", "Grid", "Random", g_ini);
    if (IniString("CustomRacers", "Racer1", "\x01") != "\x01" || IniString("CustomCops", "Cop1", "\x01") != "\x01") return;
    WritePrivateProfileStringA(nullptr, nullptr, nullptr, g_ini);  // flush before writing past the ini functions
    HANDLE f = CreateFileA(g_ini, GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (f == INVALID_HANDLE_VALUE) return;
    unsigned char bom[2] = {};
    DWORD n = 0;
    ReadFile(f, bom, 2, &n, nullptr);
    if (!(n == 2 && bom[0] == 0xFF && bom[1] == 0xFE)) {  // not a UTF-16 ini (there the keys come when saved)
        SetFilePointer(f, 0, nullptr, FILE_END);
        WriteFile(f, kGridIni, sizeof(kGridIni) - 1, &n, nullptr);
        Log("custom grid: [CustomRacers] and [CustomCops] added to the ini");
    }
    CloseHandle(f);
}

// log = name the fields that couldn't be read (at an event start with Custom).
static void LoadGrid(sr::Conditions* c, bool log) {
    c->grid = !_stricmp(IniString("Event", "Grid", "Random").c_str(), kGridNames[kGridCustom]) ? kGridCustom : kGridRandom;
    for (int side = 0; side < kGridSideCount; ++side)
        for (int k = 0; k < kGridSlots; ++k) {
            std::string key = GridKey(side, k), t = IniString(kGridSections[side], key.c_str(), "");
            GridCar& g = c->gridCars[side][k];
            if (!Grid_Parse(side, t.c_str(), &g) && log && c->grid == kGridCustom) {
                char used[96];
                Grid_Format(g, used, sizeof used);
                Log("custom grid: ini [%s] %s=%s not recognised - %s is used", kGridSections[side], key.c_str(), t.c_str(),
                    used[0] ? used : "a random car");
            }
        }
}

// The menu's choice. A field is written only when it was changed, so hand-typed text stays.
static void SaveGrid(const sr::Conditions& c) {
    static sr::Conditions was;
    LoadGrid(&was, false);
    WritePrivateProfileStringA("Event", "Grid", kGridNames[c.grid == kGridCustom ? kGridCustom : kGridRandom], g_ini);
    for (int side = 0; side < kGridSideCount; ++side)
        for (int k = 0; k < kGridSlots; ++k) {
            if (GridSame(c.gridCars[side][k], was.gridCars[side][k])) continue;
            char t[128];
            Grid_Format(c.gridCars[side][k], t, sizeof t);
            WritePrivateProfileStringA(kGridSections[side], GridKey(side, k).c_str(), t, g_ini);
        }
}
