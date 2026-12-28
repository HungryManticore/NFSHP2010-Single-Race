
// ===================================================================== v5: event settings (ini, same keys as Remastered)
// 16.25: Random is a choice of the ini and the menu only (one past the real values): LoadEventSettings puts the value
// rolled at the launch into g_set, so everything in an event sees real values. The picker reads the raw choice.
enum TimeOfDay { kDawn, kMorning, kNoon, kAfternoon, kSunset, kNight, kTimeCount, kTimeRandom = kTimeCount, kTimeChoiceCount };
enum Weather { kDry, kWet, kRain, kStorm, kStormRain, kWeatherCount, kWeatherRandom = kWeatherCount, kWeatherChoiceCount };  // 16.20: Storm = no rain, Storm + Rain
enum TimeProgression { kProgressOff, kProgressSlow, kProgressNormal, kProgressFast, kProgressCount };  // 16.25: +0 / 2 / 6 / 12 h
enum WeaponsMode { kWeaponsClassic, kWeaponsCustom };
enum Difficulty { kEasy, kMedium, kHard, kDifficultyCount };
static const char* kTimeNames[kTimeChoiceCount] = {"Dawn", "Morning", "Noon", "Afternoon", "Sunset", "Night", "Random"};
static const float kTimeHours[kTimeCount] = {6.0f, 9.0f, 12.0f, 15.5f, 19.5f, 23.0f};
static const char* kWeatherNames[kWeatherChoiceCount] = {"Dry", "Wet", "Rain", "Storm", "Storm+Rain", "Random"};
static const char* kWeatherLabels[kWeatherChoiceCount] = {"Dry", "Wet roads", "Rain", "Storm", "Storm + Rain", "Random"};
static const char* kProgressNames[kProgressCount] = {"Off", "Slow", "Normal", "Fast"};
// Hours that pass during a race (as NFSHPR helper 66). Off: the finish is a moment after the start, so the clock barely
// moves (finish = start exactly has no stop).
static const double kProgressHours[kProgressCount] = {0.001, 2.0, 6.0, 12.0};
static const char* kDifficultyNames[kDifficultyCount] = {"Easy", "Medium", "Hard"};
static const int kWeaponCount = 8, kMaxCharges = 5;
static const char* kWeaponKeys[kWeaponCount] = {"RacerSpikeStrip", "RacerEMP", "Jammer", "Turbo",
                                                "CopSpikeStrip", "CopEMP", "RoadBlock", "Helicopter"};
static const int kClassicCharges[kWeaponCount] = {0, 0, 0, 0, 3, 0, 3, 2};
static const int kDefaultCharges[kWeaponCount] = {2, 2, 1, 1, 2, 2, 2, 1};

struct Settings {
    int difficulty, time, weather, timeProgression;
    int raceRacers, hpRacers, hpCops, copRacers;
    int hpParked;    // 16.12: [HotPursuit] ParkedCops (0..cops)
    int weaponsMode, charges[kWeaponCount], weaponLevel;
    int copRespawn;  // -1 = the difficulty's own
    int trafficPct;  // ini [Traffic] Density, percent; -1 = the event's own
};
static Settings g_set;
static void ParkedCopsAtLaunch(uint8_t* copList, int cops, int racers, int parked);  // parked_cops.inc (16.12)

static int NameIndexA(const std::string& s, const char* const* names, int n, int def) {
    for (int i = 0; i < n; ++i)
        if (!_stricmp(s.c_str(), names[i])) return i;
    return def;
}
static void EnsureKey(const char* sec, const char* key, const char* def) {
    if (IniString(sec, key, "\x01") == "\x01") WritePrivateProfileStringA(sec, key, def, g_ini);
}
static int Clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

static Settings ReadEventSettings() {
    EnsureKey("Event", "Difficulty", "Medium");
    EnsureKey("Conditions", "TimeOfDay", "Noon");
    EnsureKey("Conditions", "Weather", "Dry");
    EnsureKey("Conditions", "TimeProgression", "Normal");
    EnsureKey("Conditions", "RainEverywhere", "1");  // 16.20 (rain.inc)
    EnsureKey("Race", "Racers", "7");
    EnsureKey("HotPursuit", "Racers", "3");
    EnsureKey("HotPursuit", "Cops", "4");
    EnsureKey("HotPursuit", "CopRespawnTime", "");
    EnsureKey("HotPursuit", "SafeCopRespawn", "1");
    EnsureKey("HotPursuit", "SafeCopRespawnMaxWait", "20");
    EnsureKey("HotPursuit", "StuckCopWatchdog", "1");
    EnsureKey("HotPursuit", "ParkedCops", "0");
    EnsureKey("HotPursuit", "CopRespawnPosition", "Behind");
    EnsureKey("Traffic", "Density", "");
    EnsureKey("CopHotPursuit", "Racers", "7");
    EnsureKey("Weapons", "Mode", "Classic");
    EnsureKey("Weapons", "Level", "1");
    for (int w = 0; w < kWeaponCount; ++w) EnsureKey("Weapons", kWeaponKeys[w], std::to_string(kDefaultCharges[w]).c_str());
    Settings s;
    s.difficulty = NameIndexA(IniString("Event", "Difficulty", "Medium"), kDifficultyNames, kDifficultyCount, kMedium);
    s.time = NameIndexA(IniString("Conditions", "TimeOfDay", "Noon"), kTimeNames, kTimeChoiceCount, kNoon);
    std::string wn = IniString("Conditions", "Weather", "Dry");
    s.weather = NameIndexA(wn, kWeatherNames, kWeatherChoiceCount, kDry);
    if (!_stricmp(wn.c_str(), "StormRain") || !_stricmp(wn.c_str(), "Storm + Rain")) s.weather = kStormRain;
    std::string tp = IniString("Conditions", "TimeProgression", "Normal");
    s.timeProgression = NameIndexA(tp, kProgressNames, kProgressCount, kProgressNormal);  // On (16.24 and earlier) = Normal
    if (tp == "0" || !_stricmp(tp.c_str(), "false")) s.timeProgression = kProgressOff;
    s.raceRacers = Clamp(IniInt("Race", "Racers", 7), 1, 7);
    s.hpRacers = Clamp(IniInt("HotPursuit", "Racers", 3), 1, 6);
    s.hpCops = Clamp(IniInt("HotPursuit", "Cops", 4), 1, 6);
    if (s.hpRacers + s.hpCops > 7) s.hpCops = 7 - s.hpRacers;
    s.hpParked = Clamp(IniInt("HotPursuit", "ParkedCops", 0), 0, s.hpCops);
    s.copRacers = Clamp(IniInt("CopHotPursuit", "Racers", 7), 1, 7);
    s.weaponsMode = !_stricmp(IniString("Weapons", "Mode", "Classic").c_str(), "Custom") ? kWeaponsCustom : kWeaponsClassic;
    for (int w = 0; w < kWeaponCount; ++w) s.charges[w] = Clamp(IniInt("Weapons", kWeaponKeys[w], kDefaultCharges[w]), 0, kMaxCharges);
    s.weaponLevel = Clamp(IniInt("Weapons", "Level", 1), 1, 3);
    {   // [Traffic] Density: percent of the normal traffic (empty = the event's own); over 500 crashes / culls cars
        std::string td = IniString("Traffic", "Density", "");
        const char* q = td.c_str();
        while (*q == ' ' || *q == '\t') ++q;
        s.trafficPct = -1;
        if (*q) {
            const char* d = q;
            long n = 0;
            for (; *d >= '0' && *d <= '9'; ++d) n = n < 100000 ? n * 10 + (*d - '0') : n;
            while (*d == ' ' || *d == '\t') ++d;
            static std::string warned;  // each bad value is logged once (the settings are re-read often)
            bool say = warned != td;
            if (say) warned = td;
            if (d == q || *d) { if (say) Log("ini [Traffic] Density=%s is not a whole number - the event's own traffic is used", q); }
            else if (n > sr::kTrafficPercentMax) {
                if (say) Log("ini [Traffic] Density=%ld is more than %d - %d is used", n, sr::kTrafficPercentMax, sr::kTrafficPercentMax);
                s.trafficPct = sr::kTrafficPercentMax;
            } else s.trafficPct = (int)n;
        }
    }
    std::string rt = IniString("HotPursuit", "CopRespawnTime", "");
    s.copRespawn = -1;
    {
        const char* q = rt.c_str();
        while (*q == ' ' || *q == '\t') ++q;
        if (*q) {
            const char* d = q;
            long n = 0;
            for (; *d >= '0' && *d <= '9'; ++d) n = n < 100000 ? n * 10 + (*d - '0') : n;
            while (*d == ' ' || *d == '\t') ++d;
            if (d == q || *d) Log("ini [HotPursuit] CopRespawnTime=%s is not a whole number of seconds - the difficulty's own delay is used", q);
            else s.copRespawn = n > 3600 ? 3600 : (int)n;
        }
    }
    return s;
}
static void LoadDifficultyTables();
// 16.25: what Random stands for in the launched event: rolled at every launch from the picker, before the conditions are
// written into the records (loading screen). A restart is no launch: it keeps the roll.
static int g_rolledTime = kNoon, g_rolledWeather = kDry;
static void RollConditions() {
    g_rolledTime = (int)RandBelow(kTimeCount);
    g_rolledWeather = (int)RandBelow(kWeatherCount);
}
static void LoadEventSettings() {
    Settings s = ReadEventSettings();
    if (s.time == kTimeRandom) s.time = g_rolledTime;
    if (s.weather == kWeatherRandom) s.weather = g_rolledWeather;
    g_set = s;
    LoadDifficultyTables();
}
static bool g_recordsRolled;  // the records hold a launched event's conditions: the picker leaves them until it is shown again

// ---- difficulty presets (HP2010 career events; balancing ids from BALANCINGDATA, padded to 7 entries where needed)
// 16.7: every value is read from the ini at each launch ([Difficulty.Race|HotPursuit|CopHotPursuit|Weapons.<Easy|
// Medium|Hard>]; written with these defaults on first start). A balancing id that the installed BALANCINGDATA.BNDL
// doesn't have is ignored (the default is used and logged), so a typo can't hang the race at loading.
struct RacePreset { const char* source; uint32_t race, profile, shortcuts, cops; float playerScale; };
static const RacePreset kRaceDefaults[kDifficultyCount] = {
    {"career race 572222 Encore Performance (class 2)", 695386, 745009, 695374, 0, 2.25f},
    {"career race 572224 Spoilt for Choice (class 3)", 695617, 695615, 745472, 0, 2.75f},
    {"career race 695482 Faster than Light (class 5)", 695621, 695624, 745472, 0, 3.0f},
};

struct HpPreset { const char* source; uint32_t race, profile, shortcuts, cops; float playerScale, respawn, racerTough, copTough[6]; };
static const HpPreset kHpDefaults[kDifficultyCount] = {
    {"career Hot Pursuit 572362 Escape Lane (class 2)", 674399, 688501, 688502, 688454, 2.25f, 60.f, 0.17f, {0.25f, 0.25f, 0.35f, 0.35f, 0.25f, 0.25f}},
    {"career Hot Pursuit 572392 Hotting Up (class 3)", 674844, 688556, 688557, 688470, 2.75f, 60.f, 0.17f, {0.28f, 0.28f, 0.35f, 0.45f, 0.28f, 0.28f}},
    // 16.6: Hard's AI racers are Medium's (572392's racer balancing / profile / shortcuts): with 572398's the leader
    // never gave back a gap (claude/hp2010-hard-leader-escape.md). Cops and toughness stay Hard's.
    // 16.21: respawn 90 -> 45 s (with two cops wrecked at once Hard had fewer cops than Medium for 90 s).
    {"career Hot Pursuit 572398 Calm before the Storm (class 5) cops, 572392 Hotting Up (class 3) racers", 674844, 688556, 688557, 688472, 3.0f, 45.f, 0.17f, {0.33f, 0.33f, 0.33f, 0.33f, 0.33f, 0.33f}},
};
struct CopPreset { const char* source; uint32_t shortcuts, hpCops; float playerCopScale, racerTough[7]; };
static const CopPreset kCopDefaults[kDifficultyCount] = {
    {"career cop event 572318 Point of Impact (cop class 2)", 688600, 744065, 2.25f, {0.25f, 0.25f, 0.22f, 0.2f, 0.2f, 0.2f, 0.2f}},
    {"career cop event 572338 Run to the Hills (cop class 3)", 744211, 744067, 2.5f, {0.35f, 0.32f, 0.3f, 0.27f, 0.24f, 0.22f, 0.2f}},
    {"career cop event 572348 Hard Target (cop class 5)", 688606, 744079, 3.0f, {0.35f, 0.28f, 0.28f, 0.35f, 0.28f, 0.35f, 0.28f}},
};
// 12 / 14: AI weapon Recharge / UseDelay (s) per difficulty: cops spike, EMP, roadblock, helicopter; racers spike, EMP,
// jammer, turbo.
static const float kCopTimingDefaults[3][4][2] = {
    {{45, 90}, {45, 90}, {120, 90}, {60, 180}},  // Easy
    {{30, 60}, {30, 60}, {60, 60}, {30, 120}},   // Medium
    {{20, 30}, {20, 40}, {45, 30}, {20, 60}},    // Hard
};
static const float kRacerTimingDefaults[3][4][2] = {
    {{45, 90}, {40, 90}, {60, 90}, {90, 90}},  // Easy
    {{30, 45}, {25, 45}, {40, 45}, {60, 60}},  // Medium
    {{20, 25}, {15, 30}, {30, 30}, {45, 45}},  // Hard
};

// the live tables (defaults + ini)
static RacePreset kRacePresets[kDifficultyCount];
static HpPreset kHpPresets[kDifficultyCount];
static CopPreset kCopPresets[kDifficultyCount];
static float kCopWeaponTiming[3][4][2], kRacerWeaponTiming[3][4][2];
static char g_presetSource[3][kDifficultyCount][96];

static std::string FmtF(float v) { char b[32]; snprintf(b, sizeof b, "%g", v); return b; }
static std::string FmtList(const float* v, int n) { std::string s; for (int i = 0; i < n; ++i) { if (i) s += ","; s += FmtF(v[i]); } return s; }
static std::string FmtTiming(const float (*t)[2]) { std::string s; for (int i = 0; i < 4; ++i) { if (i) s += ","; s += FmtF(t[i][0]) + "/" + FmtF(t[i][1]); } return s; }

// parsers: false (and a log line) on anything malformed - the default then stays
static bool ParseF(const std::string& s, float& out) {
    const char* p = s.c_str();
    while (*p == ' ') ++p;
    char* e;
    double v = strtod(p, &e);
    while (*e == ' ') ++e;
    if (e == p || *e || !(v > -100000 && v < 100000)) return false;  // negatives: BehindDistance
    out = (float)v;
    return true;
}
static bool ParseList(const std::string& s, float* out, int n) {
    float tmp[8];
    size_t pos = 0;
    for (int i = 0; i < n; ++i) {
        size_t c = s.find(',', pos);
        if ((c == std::string::npos) != (i == n - 1)) return false;
        if (!ParseF(s.substr(pos, c == std::string::npos ? std::string::npos : c - pos), tmp[i])) return false;
        pos = c + 1;
    }
    memcpy(out, tmp, n * sizeof(float));
    return true;
}
static bool ParseTiming(const std::string& s, float (*out)[2]) {
    float tmp[4][2];
    size_t pos = 0;
    for (int i = 0; i < 4; ++i) {
        size_t c = s.find(',', pos);
        if ((c == std::string::npos) != (i == 3)) return false;
        std::string item = s.substr(pos, c == std::string::npos ? std::string::npos : c - pos);
        size_t sl = item.find('/');
        if (sl == std::string::npos || !ParseF(item.substr(0, sl), tmp[i][0]) || !ParseF(item.substr(sl + 1), tmp[i][1])) return false;
        pos = c + 1;
    }
    memcpy(out, tmp, sizeof tmp);
    return true;
}

static const char* kDifficultyIniHelp =
    "\r\n; ---- Difficulty presets (read at every launch; delete a key to get its default back)\r\n"
    "; Lists: one value per AI car in grid order (racers or cops), or one value for all of them.\r\n"
    "; Racers.* = the AI racers' rubber band (per car): AheadDistance / BehindDistance (m) with the speed values at\r\n"
    ";   the start and end of that range (StartSpeedValueAhead -> EndSpeedValueAhead, ...Behind); MaxSpeed / MinSpeed\r\n"
    ";   = their speed range. Unknown_* fields are values whose meaning isn't known yet.\r\n"
    "; Shortcuts.* = MinTime (s) and TakingPercentage (%) per AI car. Cops.* = AggressionDelay (s), UseShortcuts (0/1)\r\n"
    ";   and unknown values per cop (Unknown_ce85c0ee rises with the cop car class - probably a speed cap).\r\n"
    "; Cop Hot Pursuit Racers.* = the AI racers: AggressionDelay, WeaponAvoidancePercentage, Aggressive (0/1), ...\r\n"
    "; PlayerToughness = the player's toughness scale (higher = more durable); RacerToughness / CopToughness = AI\r\n"
    ";   toughness; CopRespawnTime = seconds before a wrecked cop comes back ([HotPursuit] CopRespawnTime, if set,\r\n"
    ";   overrides it for every difficulty).\r\n"
    "; [Difficulty.Weapons.*] CopTiming = spike strip, EMP, roadblock, helicopter; RacerTiming = spike strip, EMP,\r\n"
    ";   jammer, turbo; each recharge/use delay in seconds.\r\n";

#include "balancing.inc"

// 16.21: Hot Pursuit Hard's CopRespawnTime default went from 90 to 45 s. An ini that still has 90 there (the old
// default) is set to 45, once: [Updates] HardCopRespawn45=1 marks it done, so a 90 put back by hand stays.
static void MigrateHardCopRespawn() {
    if (GetPrivateProfileIntA("Updates", "HardCopRespawn45", 0, g_ini)) return;
    std::string v = IniString("Difficulty.HotPursuit.Hard", "CopRespawnTime", "");
    size_t a = v.find_first_not_of(" \t"), b = v.find_last_not_of(" \t");
    if (a != std::string::npos) v = v.substr(a, b - a + 1);
    if (v == "90" || v == "90.0" || v == "90.") {
        WritePrivateProfileStringA("Difficulty.HotPursuit.Hard", "CopRespawnTime", "45", g_ini);
        Log("ini: [Difficulty.HotPursuit.Hard] CopRespawnTime 90 (the old default) -> 45");
    }
    WritePrivateProfileStringA("Updates", "HardCopRespawn45", "1", g_ini);
}

static void LoadDifficultyTables() {
    MigrateHardCopRespawn();  // 16.21
    {
        uint32_t ids[kDifficultyCount];
        for (int d = 0; d < kDifficultyCount; ++d) ids[d] = kHpDefaults[d].cops;
        MigrateCopTuning(ids);  // 16.22
    }
    memcpy(kRacePresets, kRaceDefaults, sizeof kRacePresets);
    memcpy(kHpPresets, kHpDefaults, sizeof kHpPresets);
    memcpy(kCopPresets, kCopDefaults, sizeof kCopPresets);
    memcpy(kCopWeaponTiming, kCopTimingDefaults, sizeof kCopWeaponTiming);
    memcpy(kRacerWeaponTiming, kRacerTimingDefaults, sizeof kRacerWeaponTiming);
    // first start: the help text, then every section with the defaults
    if (IniString("Difficulty.Race.Easy", "PlayerToughness", "\x01") == "\x01") {
        if (FILE* f = fopen(g_ini, "ab")) { fputs(kDifficultyIniHelp, f); fclose(f); }
    } else if (FILE* f = fopen(g_ini, "rb")) {  // 16.8: replace 16.7's help block (it described record ids)
        std::string all;
        char b[4096];
        size_t n;
        while ((n = fread(b, 1, sizeof b, f)) > 0) all.append(b, n);
        fclose(f);
        size_t a = all.find("; ---- Difficulty presets");
        if (a != std::string::npos && all.find("Balancing ids are BALANCINGDATA records", a) != std::string::npos) {
            size_t e = a;
            while (e < all.size() && all[e] == ';') {  // the block = consecutive comment lines
                size_t nl = all.find('\n', e);
                e = nl == std::string::npos ? all.size() : nl + 1;
            }
            if (a >= 2 && all.compare(a - 2, 2, "\r\n") == 0) a -= 2;
            all.replace(a, e - a, std::string(kDifficultyIniHelp).substr(0) + "");
            if (FILE* w = fopen(g_ini, "wb")) { fwrite(all.data(), 1, all.size(), w); fclose(w); }
            Log("ini: difficulty help text updated");
        }
    }
    int changed = 0, bad = 0;
    for (int d = 0; d < kDifficultyCount; ++d) {
        char sec[64];
        // 16.8: the record ids are no longer in the ini (their values are); 16.7's id keys are removed
        auto dropIds = [&]() {
            static const char* kIdKeys[] = {"RaceBalancing", "RaceProfile", "ShortcutBalancing", "CopBalancing", "HpCopBalancing"};
            for (const char* k : kIdKeys)
                if (IniString(sec, k, "\x01") != "\x01") WritePrivateProfileStringA(sec, k, nullptr, g_ini);
        };
        auto num = [&](const char* key, float& v) {
            EnsureKey(sec, key, FmtF(v).c_str());
            std::string s = IniString(sec, key, "");
            float x;
            if (!ParseF(s, x)) { Log("ini [%s] %s=%s is not a number - %g used", sec, key, s.c_str(), v); ++bad; return; }
            if (x != v) ++changed;
            v = x;
        };
        auto list = [&](const char* key, float* v, int n) {
            EnsureKey(sec, key, FmtList(v, n).c_str());
            std::string s = IniString(sec, key, "");
            float x[8];
            if (ParseF(s, x[0])) { for (int i = 1; i < n; ++i) x[i] = x[0]; }  // one value for all
            else if (!ParseList(s, x, n)) { Log("ini [%s] %s=%s needs 1 or %d numbers - defaults used", sec, key, s.c_str(), n); ++bad; return; }
            if (memcmp(x, v, n * sizeof(float))) ++changed;
            memcpy(v, x, n * sizeof(float));
        };
        auto timing = [&](const char* key, float (*t)[2]) {
            EnsureKey(sec, key, FmtTiming(t).c_str());
            std::string s = IniString(sec, key, "");
            float x[4][2];
            if (!ParseTiming(s, x)) { Log("ini [%s] %s=%s needs 4 recharge/delay pairs - defaults used", sec, key, s.c_str()); ++bad; return; }
            if (memcmp(x, t, sizeof x)) ++changed;
            memcpy(t, x, sizeof x);
        };
        const char* dn = kDifficultyNames[d];
        snprintf(sec, sizeof sec, "Difficulty.Race.%s", dn);
        RacePreset& r = kRacePresets[d];
        dropIds();
        num("PlayerToughness", r.playerScale);
        changed += LoadBalancingSection(sec, g_bal[0][d][kRoleRace], r.race, bad);
        changed += LoadBalancingSection(sec, g_bal[0][d][kRoleProfile], r.profile, bad);
        changed += LoadBalancingSection(sec, g_bal[0][d][kRoleShortcuts], r.shortcuts, bad);
        snprintf(sec, sizeof sec, "Difficulty.HotPursuit.%s", dn);
        HpPreset& h = kHpPresets[d];
        dropIds();
        changed += LoadBalancingSection(sec, g_bal[1][d][kRoleRace], h.race, bad);
        changed += LoadBalancingSection(sec, g_bal[1][d][kRoleProfile], h.profile, bad);
        changed += LoadBalancingSection(sec, g_bal[1][d][kRoleShortcuts], h.shortcuts, bad);
        changed += LoadBalancingSection(sec, g_bal[1][d][kRoleCops], h.cops, bad, kTunedCops[d]);  // 16.22
        num("PlayerToughness", h.playerScale); num("CopRespawnTime", h.respawn); num("RacerToughness", h.racerTough);
        list("CopToughness", h.copTough, 6);
        snprintf(sec, sizeof sec, "Difficulty.CopHotPursuit.%s", dn);
        CopPreset& c = kCopPresets[d];
        dropIds();
        changed += LoadBalancingSection(sec, g_bal[2][d][kRoleShortcuts], c.shortcuts, bad);
        changed += LoadBalancingSection(sec, g_bal[2][d][kRoleHpCops], c.hpCops, bad);
        num("PlayerToughness", c.playerCopScale);
        list("RacerToughness", c.racerTough, 7);
        snprintf(sec, sizeof sec, "Difficulty.Weapons.%s", dn);
        timing("CopTiming", kCopWeaponTiming[d]); timing("RacerTiming", kRacerWeaponTiming[d]);
        // log source: the career event, or "ini" when edited
        static const char* kModeSec[3] = {"Race", "HotPursuit", "CopHotPursuit"};
        const char* defs[3] = {kRaceDefaults[d].source, kHpDefaults[d].source, kCopDefaults[d].source};
        for (int m = 0; m < 3; ++m) snprintf(g_presetSource[m][d], sizeof g_presetSource[m][d], "ini [Difficulty.%s.%s]", kModeSec[m], dn);
        r.source = g_presetSource[0][d]; h.source = g_presetSource[1][d]; c.source = g_presetSource[2][d];
        (void)defs;
    }
    Log("difficulty presets: read from the ini (%d values differ from the built-in defaults, %d ignored)", changed, bad);
}

// ---- the current event record: [[root+0x13478]+0x28] + [root+0x1347C] (as SetupChallengeWeaponAvailability reads it)
static const uint32_t kOffChallengeRes = 0x13478, kOffChallengeOff = 0x1347C, kHashEvent = 0x73226C8B;
// field offsets in the event's data (HP2010 ChallengeInstance schema)
static const uint32_t kFRacerCount = 0xAC, kFRacers = 0xB0, kFCopCount = 0x40, kFCops = 0x44, kFMedals = 0x9C;
static const uint32_t kFRaceBal = 0xD4, kFProfile = 0xD8, kFShortcuts = 0x118, kFCopBal = 0x34, kFHpCopBal = 0x78;

static uint8_t* CurrentEventData(uint32_t* idOut) {
    uint32_t root = 0;
    if (!Readable((void*)kGameRootPtr, 4) || !(root = *(uint32_t*)kGameRootPtr)) return nullptr;
    if (!Readable((void*)(root + kOffChallengeRes), 8)) return nullptr;
    uint32_t res = *(uint32_t*)(root + kOffChallengeRes), off = *(uint32_t*)(root + kOffChallengeOff);
    if (!res || !Readable((void*)(res + 0x28), 4)) return nullptr;
    uint32_t base = *(uint32_t*)(res + 0x28);
    uint8_t* P = (uint8_t*)(base + off);
    if (!base || !Readable(P, 0x20)) return nullptr;
    uint32_t dp = *(uint32_t*)(P + 8), h = *(uint32_t*)(P + 0xC), id = *(uint32_t*)(P + 0x10);
    if (h != kHashEvent || dp != (uint32_t)(P + 0x20) || !Readable((void*)dp, 0x140)) return nullptr;
    if (idOut) *idOut = id;
    return (uint8_t*)dp;
}

// The event's record in the loaded CHALLENGEINSTANCES data, found by its header (data = P+0x20, hash, id) before
// the game starts loading (the counts must be in place by then; RequestChallengeMode is too late).
static uint32_t g_evRecCache[2];  // id, address
static uint8_t* FindEventRecord(uint32_t id) {
    auto ok = [&](uint32_t P) {
        uint32_t h[3];
        SIZE_T n = 0;
        return ReadProcessMemory(GetCurrentProcess(), (void*)(P + 8), h, 12, &n) && n == 12 && h[0] == P + 0x20 &&
               h[1] == kHashEvent && h[2] == id && Readable((void*)(P + 0x20), 0x140);
    };
    if (g_evRecCache[0] == id && ok(g_evRecCache[1])) return (uint8_t*)(g_evRecCache[1] + 0x20);
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    uint8_t* a = (uint8_t*)si.lpMinimumApplicationAddress;
    static uint8_t buf[1 << 20];
    DWORD t0 = GetTickCount();
    uint32_t found = 0;
    while (!found && a < (uint8_t*)si.lpMaximumApplicationAddress) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(a, &mi, sizeof mi)) break;
        uint8_t* next = (uint8_t*)mi.BaseAddress + mi.RegionSize;
        if (mi.State == MEM_COMMIT && (mi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY)) && !(mi.Protect & PAGE_GUARD) &&
            mi.Type == MEM_PRIVATE) {
            for (uint8_t* p = (uint8_t*)mi.BaseAddress; p < next && !found; p += sizeof buf - 16) {
                size_t len = (size_t)(next - p) < sizeof buf ? (size_t)(next - p) : sizeof buf;
                SIZE_T got = 0;
                if (!ReadProcessMemory(GetCurrentProcess(), p, buf, len, &got) || got < 12) continue;
                for (size_t i = 0; i + 8 <= got; i += 4)
                    if (*(uint32_t*)(buf + i) == kHashEvent && *(uint32_t*)(buf + i + 4) == id) {
                        uint32_t P = (uint32_t)(p + i) - 0xC;
                        if (ok(P)) { found = P; break; }
                    }
                if (len < sizeof buf) break;
            }
        }
        a = next;
    }
    Log("event %u record %s (%08X) in %lu ms", id, found ? "found" : "NOT found", found, GetTickCount() - t0);
    if (!found) return nullptr;
    g_evRecCache[0] = id;
    g_evRecCache[1] = found;
    return (uint8_t*)(found + 0x20);
}

struct ListCap { uint32_t id, racers, cops; };
static ListCap g_caps[512];
static int g_nCaps;
static int g_eventRacers, g_eventCops;     // AI counts of the running Single Race event

static int ValidOpps(uint8_t* d, uint32_t f, uint32_t cap, uint32_t hash) {
    uint32_t ap = *(uint32_t*)(d + f);
    int n = 0;
    for (uint32_t k = 0; k < cap && k < 8; ++k) {
        uint32_t p = 0;
        if (!Readable((void*)(ap + 4 * k), 4) || !(p = *(uint32_t*)(ap + 4 * k)) || !Readable((void*)p, 0x3C)) break;
        if (*(uint32_t*)(p + 0xC) != hash || *(uint32_t*)(p + 8) != p + 0x20) break;
        ++n;
    }
    return n;
}

static void WriteConditions(const Settings& s, const char* why);
static void ApplyEventSettings(const char* where) {
    LONG want = g_srEventId;
    if (!want || g_appliedEventId == want) return;
    uint32_t id = 0;
    uint8_t* d = nullptr;
    bool atLaunch = !strcmp(where, "launch");
    if (atLaunch) {
        d = FindEventRecord((uint32_t)want);
        id = (uint32_t)want;
        if (!d) { Log("event settings (launch): event %ld not found in memory - trying again at loading", (long)want); return; }
    } else {
        d = CurrentEventData(&id);
        if (!d) { Log("event settings (%s): no current event record yet", where); return; }
        if (id != (uint32_t)want) { Log("event settings (%s): current event is %u, not %ld - not yet", where, id, (long)want); return; }
        Log("event settings (%s): written at loading only - the AI count may come too late", where);
    }
    LoadEventSettings();
    const Settings& s = g_set;
    LONG m = g_srMode;
    if (atLaunch) { WriteConditions(s, "launch"); g_recordsRolled = true; }
    // list capacities: as the event record had them first (the counts below change the list lengths)
    ListCap* c = nullptr;
    for (int i = 0; i < g_nCaps; ++i)
        if (g_caps[i].id == id) c = &g_caps[i];
    if (!c && g_nCaps < 512) {
        c = &g_caps[g_nCaps++];
        c->id = id;
        c->racers = *(uint32_t*)(d + kFRacers + 4);
        c->cops = *(uint32_t*)(d + kFCops + 4);
    }
    const uint32_t kHashOpp = 0x1987C43D;
    int roomR = c ? ValidOpps(d, kFRacers, c->racers, kHashOpp) : 0;
    int roomC = c ? ValidOpps(d, kFCops, c->cops, kHashOpp) : 0;
    int racers = m == kRace ? s.raceRacers : m == kHotPursuit ? s.hpRacers : s.copRacers;
    int cops = m == kHotPursuit ? s.hpCops : 0;
    if (racers > roomR) { Log("AI count: event %u has room for %d racers only (limited)", id, roomR); racers = roomR; }
    if (cops > roomC) { Log("AI count: event %u has room for %d cops only (limited)", id, roomC); cops = roomC; }
    if (racers < 1) racers = roomR < 1 ? 0 : 1;
    *(uint32_t*)(d + kFRacerCount) = (uint32_t)racers;
    *(uint32_t*)(d + kFRacers + 4) = (uint32_t)racers;
    if (m == kHotPursuit) {
        *(uint32_t*)(d + kFCopCount) = (uint32_t)cops;
        *(uint32_t*)(d + kFCops + 4) = (uint32_t)cops;
        ParkedCopsAtLaunch(d + kFCops, cops, racers, s.hpParked < cops ? s.hpParked : cops);  // 16.12
    }
    g_eventRacers = racers;
    g_eventCops = cops;
    if (m != kRace) {  // AI racers' per-car weapon sets (OpponentData +0xC): role (k % 3); the cops keep the AI set
        uint32_t ap = *(uint32_t*)(d + kFRacers);
        char b[160] = "";
        int len = 0;
        for (int k = 0; k < racers; ++k) {
            uint32_t inst = Readable((void*)(ap + 4 * k), 4) ? *(uint32_t*)(ap + 4 * k) : 0;
            if (!inst || !Readable((void*)inst, 0x40) || *(uint32_t*)(inst + 0xC) != kHashOpp) break;
            uint32_t set = 2300102 + (uint32_t)(k % 3);
            *(uint32_t*)(inst + 0x20 + 0x0C) = set;
            len += snprintf(b + len, sizeof b - len, " %d:%u", k + 1, set);
        }
        Log("weapons: AI racer per-car sets%s; the cops take the AI set", b);
    }
    Log("AI count: event %u: %d racers%s (room %d / %d)", id, racers,
        m == kHotPursuit ? (" + " + std::to_string(cops) + " cops").c_str() : "", roomR, roomC);
    // difficulty: balancing ids (read by SetupRaceBalancing at "Post Load")
    int df = s.difficulty;
    uint32_t bal[5];
    const char* src;
    if (m == kCopHotPursuit) {
        const CopPreset& p = kCopPresets[df];
        uint32_t b[5] = {0, 0, p.shortcuts, 0, p.hpCops};
        memcpy(bal, b, sizeof b);
        src = p.source;
    } else if (m == kHotPursuit) {
        const HpPreset& p = kHpPresets[df];
        uint32_t b[5] = {p.race, p.profile, p.shortcuts, p.cops, 0};
        memcpy(bal, b, sizeof b);
        src = p.source;

    } else {
        const RacePreset& p = kRacePresets[df];
        uint32_t b[5] = {p.race, p.profile, p.shortcuts, p.cops, 0};
        memcpy(bal, b, sizeof b);
        src = p.source;
    }
    const uint32_t fo[5] = {kFRaceBal, kFProfile, kFShortcuts, kFCopBal, kFHpCopBal};
    uint32_t was[5];
    for (int i = 0; i < 5; ++i) { was[i] = *(uint32_t*)(d + fo[i]); *(uint32_t*)(d + fo[i]) = bal[i]; }
    Log("difficulty %s (%s): balancing %u / profile %u / shortcuts %u / cops %u / hp cops %u (event had %u / %u / %u / %u / %u)",
        kDifficultyNames[df], src, bal[0], bal[1], bal[2], bal[3], bal[4], was[0], was[1], was[2], was[3], was[4]);
    g_balPendingDiff = df;  // 16.8: the ini's balancing values go into these records once they are loaded
    g_balPendingMode = (LONG)m;
    // cop Hot Pursuit medals: busts needed = racers / racers-1 / racers-2 (at least 1)
    if (m == kCopHotPursuit) {
        uint32_t ap = *(uint32_t*)(d + kFMedals), cnt = *(uint32_t*)(d + kFMedals + 4);
        int done = 0;
        for (uint32_t k = 0; k < cnt && k < 3; ++k) {
            uint32_t p = Readable((void*)(ap + 4 * k), 4) ? *(uint32_t*)(ap + 4 * k) : 0;
            if (!p || !Readable((void*)p, 0x38) || *(uint32_t*)(p + 0xC) != 0x63D64900) continue;
            int busts = racers - (int)k;
            *(uint32_t*)(*(uint32_t*)(p + 8) + 4) = (uint32_t)(busts < 1 ? 1 : busts);
            ++done;
        }
        Log("medals: event %u: busts needed %d / %d / %d (gold / silver / bronze, %d racers)%s", id, racers,
            racers - 1 < 1 ? 1 : racers - 1, racers - 2 < 1 ? 1 : racers - 2, racers, done ? "" : " - no medal list");
    }
    InterlockedExchange(&g_appliedEventId, want);
}

static lua_CFunction g_origRequestChallengeMode, g_origGetChallengeParam, g_origGetOpponentToughness,
    g_origSetTimeOfDay, g_origWeaponsForCompetitor;

static int __cdecl Hook_RequestChallengeMode(lua_State* L) {
    ApplyEventSettings("RequestChallengeMode");
    if (g_srEventId && g_appliedEventId == g_srEventId) {
        uint32_t id = 0;
        uint8_t* d = CurrentEventData(&id);
        if (d && id == (uint32_t)g_srEventId)
            Log("loading event %u: record %08X, racers %u (list %u), cops %u (list %u)", id, (uint32_t)(d - 0x20),
                *(uint32_t*)(d + kFRacerCount), *(uint32_t*)(d + kFRacers + 4), *(uint32_t*)(d + kFCopCount),
                *(uint32_t*)(d + kFCops + 4));
    }
    return g_origRequestChallengeMode(L);
}


// GetChallengeParam(name): player toughness and cop respawn from the difficulty preset
static int __cdecl Hook_GetChallengeParam(lua_State* L) {
    char key[48] = {};
    if (lua_gettop(L) >= 1 && lua_type(L, 1) == LUA_TSTRING) {
        size_t len = 0;
        const char* k = lua_tolstring(L, 1, &len);
        if (k) memcpy(key, k, len < sizeof key - 1 ? len : sizeof key - 1);
    }
    int n = g_origGetChallengeParam(L);
    if (!E.singleRace || n != 1 || !key[0]) return n;
    LONG m = g_srMode;
    int df = g_set.difficulty, t = lua_type(L, -1);
    double was = t == LUA_TNUMBER ? lua_tonumber(L, -1) : 0;
    auto put = [&](double v) { lua_settop(L, -2); lua_pushnumber(L, v); };
    if (m == kCopHotPursuit && !strcmp(key, "LocalPlayerCopToughnessScale") && t == LUA_TNUMBER) {
        put(kCopPresets[df].playerCopScale);
        Log("difficulty %s: LocalPlayerCopToughnessScale %.2f (event %.2f)", kDifficultyNames[df], kCopPresets[df].playerCopScale, was);
    } else if (m != kCopHotPursuit && !strcmp(key, "LocalPlayerToughnessScale") && t == LUA_TNUMBER) {
        float v = m == kHotPursuit ? kHpPresets[df].playerScale : kRacePresets[df].playerScale;
        put(v);
        Log("difficulty %s: LocalPlayerToughnessScale %.2f (event %.2f)", kDifficultyNames[df], v, was);
    } else if (m == kHotPursuit && !strcmp(key, "AICopRespawnAfterWreckTime") && t == LUA_TNUMBER) {
        double secs = g_set.copRespawn >= 0 ? g_set.copRespawn : kHpPresets[df].respawn;
        put(secs);
        Log("difficulty %s: AICopRespawnAfterWreckTime %.0f s (%s; event %.0f)", kDifficultyNames[df], secs,
            g_set.copRespawn >= 0 ? "ini CopRespawnTime" : "difficulty default", was);
    } else if (!strcmp(key, "TrafficDensity") && t == LUA_TNUMBER) {
        // Primitive.SetTrafficDensityOverride: SetTrafficDensity(true, GetChallengeParam("TrafficDensity") / 100)
        if (g_set.trafficPct >= 0) {
            put((double)g_set.trafficPct);
            Log("traffic density %d %% (ini [Traffic] Density; event %.0f %%)", g_set.trafficPct, was);
        } else Log("traffic density: event's own %.0f %%", was);
    } else if (m == kHotPursuit && !strcmp(key, "UseDelayCopRespawn") && (t == 1 || t == LUA_TNUMBER)) {
        lua_settop(L, -2);
        if (t == 1) lua_pushboolean(L, 1);
        else lua_pushnumber(L, 1.0);
        Log("difficulty %s: UseDelayCopRespawn true", kDifficultyNames[df]);
    }
    return n;
}

// GetOpponentToughness(competitor): Hot Pursuit AI racers / cops and cop-side AI racers from the preset
static int __cdecl Hook_GetOpponentToughness(lua_State* L) {
    int comp = (lua_gettop(L) >= 1 && lua_type(L, 1) == LUA_TNUMBER) ? (int)lua_tonumber(L, 1) : -1;
    int n = g_origGetOpponentToughness(L);
    LONG m = g_srMode;
    if (!E.singleRace || n != 1 || lua_type(L, -1) != LUA_TNUMBER || comp < 1 || comp > 7 || m == kRace) return n;
    int df = g_set.difficulty;
    float v;
    const char* what;
    if (m == kCopHotPursuit) {
        if (comp > g_eventRacers) return n;
        v = kCopPresets[df].racerTough[comp - 1];
        what = "AI racer";
    } else {
        if (comp > g_eventRacers + g_eventCops) return n;
        int cop = comp - g_eventRacers - 1;
        v = cop < 0 ? kHpPresets[df].racerTough : kHpPresets[df].copTough[cop < 6 ? cop : 5];
        what = cop < 0 ? "AI racer" : "cop";
    }
    double was = lua_tonumber(L, -1);
    lua_settop(L, -2);
    lua_pushnumber(L, v);
    Log("difficulty %s: competitor %d (%s) toughness %.2f (event %.2f)", kDifficultyNames[df], comp, what, v, was);
    return n;
}

// ---- time of day and weather (Remastered / NFSHPR Event Randomizer logic)
static uint8_t* ArgSlot(lua_State* L, int i) { return (uint8_t*)(*(uint32_t*)((uint8_t*)L + 0xC)) + (size_t)(i - 1) * 16; }
static int SlotType(uint8_t* t) { return *(int*)(t + 8); }
static void SetFlagArg(lua_State* L, int i, bool v) {
    if (lua_gettop(L) < i) return;
    uint8_t* t = ArgSlot(L, i);
    switch (SlotType(t)) {
        case LUA_TNUMBER: *(double*)t = v ? 1.0 : 0.0; break;
        case LUA_TSTRING: {
            const char* str = lua_tolstring(L, i, nullptr);
            const char* w = v ? "1" : "0";
            if (str && (str[0] == 't' || str[0] == 'f')) w = v ? "true" : "false";
            lua_pushstring(L, w);
            lua_replace(L, i);
            break;
        }
        default:
            *(int*)t = v ? 1 : 0;
            *(int*)(t + 8) = 1;  // LUA_TBOOLEAN
            break;
    }
}
static double WrapHour(double h) {
    while (h >= 24.0) h -= 24.0;
    while (h < 0.0) h += 24.0;
    return h;
}
// Time progression: the game runs the clock from start to finish over the cycle (minutes; native 0x53CD50: rate =
// (finish - start, + 24 h if not positive) / cycle, no rate for cycle 0) and stops it at the finish (0x62D0B5). The cycle
// is the race's expected length, so the clock arrives with the player: 60 m/s from the event's load to the finish (the
// user's races: about 45-64 m/s, mostly 55-62). Route length unknown: the event's own cycle.
static const double kClockMetresPerSecond = 60.0, kClockMinutesDefault = 5.0;
static double ClockMinutes(double routeMetres, double eventCycle) {
    if (routeMetres > 1000.0) return routeMetres / kClockMetresPerSecond / 60.0;
    return eventCycle > 0.0 ? eventCycle : kClockMinutesDefault;
}
static float RouteMetres(LONG ev);  // parked_cops.inc
// SetTimeOfDay(start, finish, cycle, isWet, isRain, isThunder, isAlternativeWeather, overrideSun, sunDir)
static volatile DWORD g_rainLuaThread;  // 16.20: the thread that runs the Lua natives (rain.inc ticks only there)
static int __cdecl Hook_SetTimeOfDay(lua_State* L) {
    g_rainLuaThread = GetCurrentThreadId();
    if (!E.singleRace) return g_origSetTimeOfDay(L);
    const Settings& s = g_set;
    int top = lua_gettop(L);
    double oldStart = 0, oldFinish = 0;
    if (top >= 2 && SlotType(ArgSlot(L, 1)) == LUA_TNUMBER) {
        oldStart = *(double*)ArgSlot(L, 1);
        bool fin = SlotType(ArgSlot(L, 2)) == LUA_TNUMBER;
        if (fin) oldFinish = *(double*)ArgSlot(L, 2);
        double ns = WrapHour(kTimeHours[s.time]);
        *(double*)ArgSlot(L, 1) = ns;
        double finish = WrapHour(ns + kProgressHours[s.timeProgression]);
        if (fin) *(double*)ArgSlot(L, 2) = finish;
        if (fin && s.timeProgression != kProgressOff && top >= 3 && SlotType(ArgSlot(L, 3)) == LUA_TNUMBER) {
            double metres = RouteMetres(g_srEventId), cycle = ClockMinutes(metres, *(double*)ArgSlot(L, 3));
            *(double*)ArgSlot(L, 3) = cycle;
            Log("conditions: the clock goes from %.2f to %.2f h in %.2f min (route %.0f m)", ns, finish, cycle, metres);
        }
        if (top >= 8) SetFlagArg(L, 8, false);  // drop the event's fixed sun direction
    }
    if (top >= 6) {
        SetFlagArg(L, 4, s.weather != kDry);
        // 16.20: Storm = thunder without rain; Storm + Rain = both (rain everywhere: rain.inc)
        SetFlagArg(L, 5, s.weather == kRain || s.weather == kStormRain);
        SetFlagArg(L, 6, s.weather == kStorm || s.weather == kStormRain);
    }
    Log("conditions: %s, %s, time progression %s (event %.2f -> %.2f h)", kTimeNames[s.time], kWeatherLabels[s.weather],
        kProgressNames[s.timeProgression], oldStart, oldFinish);
    return g_origSetTimeOfDay(L);
}

// ---- weapons: the Single Race sets 2300100 (AI) / 2300101 (player) get the charges and the level
static const uint32_t kHashWeaponSet = 0x82D52FAF, kHashWeapon = 0x5D264E2B, kSetAI = 2300100, kSetPlayer = 2300101;
// HP2010 weapon set data: 8 Weapon pointers, CopWeaponLevel (ea93e8f7) +0x08, RacerWeaponLevel (47273606) +0x20
static const uint32_t kWeaponFieldOffset[kWeaponCount] = {0x1C /*RacerSpikeStrip*/, 0x18 /*RacerEMP*/, 0x10 /*Jammer*/,
    0x14 /*Overdrive*/, 0x04 /*CopSpikeStrip*/, 0x00 /*CopEMP*/, 0x24 /*RoadBlock*/, 0x0C /*Helicopter*/};
static const uint32_t kOffCopWeaponLevel = 0x08, kOffRacerWeaponLevel = 0x20;
// 15: AI racers only use a per-car set (OpponentData +0xC SpecificWeapons), not the racer weapons of the AI set
// (port of the Remastered v50 / v51). Roles 2300102 / 2300103 / 2300104 (WEAPONS.BNDL v2, copies of 744442).
static const int kSetCount = 5;
static const uint32_t kSetIds[kSetCount] = {kSetAI, kSetPlayer, 2300102, 2300103, 2300104};
static uint32_t g_setAddr[kSetCount];   // instance addresses found by the scan (AI, player, racer roles 1-3)
// Racer weapon w (0 spike, 1 EMP, 2 jammer, 3 turbo) in role r (0-2) with n AI racers:
//   1 racer: everything; 2: spikes + turbo | EMP + jammer; 3+: spikes + turbo | EMP | spikes + jammer.
static bool RacerRoleHas(int n, int r, int w) {
    if (n <= 1) return r == 0;
    if (n == 2) return r == 0 ? (w == 0 || w == 3) : r == 1 ? (w == 1 || w == 2) : false;
    return r == 0 ? (w == 0 || w == 3) : r == 1 ? w == 1 : (w == 0 || w == 2);
}

static bool IsSet(uint32_t P, uint32_t id) {
    uint32_t h[3];
    SIZE_T n = 0;
    return ReadProcessMemory(GetCurrentProcess(), (void*)(P + 8), h, 12, &n) && n == 12 && h[0] == P + 0x20 &&
           h[1] == kHashWeaponSet && h[2] == id;
}

// Finds both set instances in committed read-write memory (signature: hash, id at P+0xC).
static void ScanSets() {
    SYSTEM_INFO si;
    GetSystemInfo(&si);
    uint8_t* a = (uint8_t*)si.lpMinimumApplicationAddress;
    static uint8_t buf[1 << 20];
    int found = 0;
    for (int k = 0; k < kSetCount; ++k) if (g_setAddr[k] && IsSet(g_setAddr[k], kSetIds[k])) ++found; else g_setAddr[k] = 0;
    DWORD t0 = GetTickCount();
    while (found < kSetCount && a < (uint8_t*)si.lpMaximumApplicationAddress) {
        MEMORY_BASIC_INFORMATION mi;
        if (!VirtualQuery(a, &mi, sizeof mi)) break;
        uint8_t* next = (uint8_t*)mi.BaseAddress + mi.RegionSize;
        if (mi.State == MEM_COMMIT && (mi.Protect & (PAGE_READWRITE | PAGE_WRITECOPY)) && !(mi.Protect & PAGE_GUARD) &&
            mi.Type == MEM_PRIVATE) {
            for (uint8_t* p = (uint8_t*)mi.BaseAddress; p < next; p += sizeof buf - 16) {
                size_t len = (size_t)(next - p) < sizeof buf ? (size_t)(next - p) : sizeof buf;
                SIZE_T got = 0;
                if (!ReadProcessMemory(GetCurrentProcess(), p, buf, len, &got) || got < 12) continue;
                for (size_t i = 0; i + 8 <= got; i += 4) {
                    if (*(uint32_t*)(buf + i) != kHashWeaponSet) continue;
                    uint32_t id = *(uint32_t*)(buf + i + 4);
                    int k = -1;
                    for (int j = 0; j < kSetCount; ++j) if (kSetIds[j] == id) k = j;
                    if (k < 0 || g_setAddr[k]) continue;
                    uint32_t P = (uint32_t)(p + i) - 0xC;
                    if (IsSet(P, id)) { g_setAddr[k] = P; ++found; }
                }
                if (len < sizeof buf) break;
            }
        }
        a = next;
    }
    Log("weapons: sets %s (AI %08X, player %08X, racer roles %08X %08X %08X) in %lu ms",
        found == kSetCount ? "found" : "NOT all found", g_setAddr[0], g_setAddr[1], g_setAddr[2], g_setAddr[3],
        g_setAddr[4], GetTickCount() - t0);
}

static bool WriteCharges(uint32_t set, const int* charges, int level) {
    uint32_t data = *(uint32_t*)(set + 8);
    uint32_t subs[kWeaponCount];
    for (int w = 0; w < kWeaponCount; ++w) {
        subs[w] = *(uint32_t*)(data + kWeaponFieldOffset[w]);
        if (!subs[w] || !Readable((void*)subs[w], 0x30) || *(uint32_t*)(subs[w] + 0xC) != kHashWeapon) return false;
    }
    for (int w = 0; w < kWeaponCount; ++w) *(uint32_t*)(*(uint32_t*)(subs[w] + 8)) = (uint32_t)charges[w];  // Count
    *(uint32_t*)(data + kOffCopWeaponLevel) = (uint32_t)level;
    *(uint32_t*)(data + kOffRacerWeaponLevel) = (uint32_t)level;
    return true;
}


// 12 (port of the Remastered helper v44): AI cop weapon timing. The Single Race AI set is a copy of the online set
// (Recharge 0, UseDelay spike / roadblock 20 s, heli 30, EMP 15), so cops fired a weapon every 20 s and ran out early.
// Weapon data: +0 Count, +4 Recharge (f32 s), +8 UseDelay (f32 s), +0xC recharge flag (byte). Per difficulty
// {Recharge, UseDelay} for weapons 4-7 (spike, EMP, roadblock, heli) of the AI set only; 0 charges -> no recharge.
// (16.7) the timing tables kCopWeaponTiming / kRacerWeaponTiming are filled by LoadDifficultyTables (ini).
// Weapons first..first+3 of the AI set: Recharge / UseDelay from t, flag 1; 0 charges -> no recharge.
static bool WriteTiming(uint32_t set, const int* charges, int first, const float (*t)[2]) {
    uint32_t data = *(uint32_t*)(set + 8);
    for (int w = first; w < first + 4; ++w) {
        uint32_t sub = *(uint32_t*)(data + kWeaponFieldOffset[w]);
        if (!sub || !Readable((void*)sub, 0x30) || *(uint32_t*)(sub + 0xC) != kHashWeapon) return false;
        uint8_t* d = (uint8_t*)*(uint32_t*)(sub + 8);
        bool on = charges[w] > 0;
        *(float*)(d + 4) = on ? t[w - first][0] : 0.0f;
        *(float*)(d + 8) = t[w - first][1];
        d[0xC] = on ? 1 : 0;
    }
    return true;
}

// g_weaponsWrittenFor: declared in NFS11_SingleRace.cpp (reset at every Single Race launch)
static int __cdecl Hook_WeaponsForCompetitor(lua_State* L) {
    LONG m = g_srMode, ev = g_srEventId;
    if (m == kHotPursuit || m == kCopHotPursuit) {
        if (InterlockedExchange(&g_weaponsWrittenFor, ev) != ev) {
            LoadEventSettings();
            const Settings& s = g_set;
            const int* charges = s.weaponsMode == kWeaponsCustom ? s.charges : kClassicCharges;
            bool copSide = m == kCopHotPursuit;
            int own[kWeaponCount];
            for (int w = 0; w < kWeaponCount; ++w) own[w] = (w >= 4) == copSide ? charges[w] : 0;
            ScanSets();
            bool okA = g_setAddr[0] && WriteCharges(g_setAddr[0], charges, s.weaponLevel);
            bool okP = g_setAddr[1] && WriteCharges(g_setAddr[1], own, s.weaponLevel);
            Log("weapons (%s, level %d): racers spike %d emp %d jammer %d turbo %d | cops spike %d emp %d roadblock %d heli %d"
                " | player (%s side) gets its own side only%s%s",
                s.weaponsMode == kWeaponsCustom ? "Custom" : "Classic", s.weaponLevel, charges[0], charges[1], charges[2],
                charges[3], charges[4], charges[5], charges[6], charges[7], copSide ? "cop" : "racer",
                okA ? "" : " - AI SET NOT WRITTEN", okP ? "" : " - PLAYER SET NOT WRITTEN");
            static const char* kDiffNames[] = {"Easy", "Medium", "Hard"};
            int df = s.difficulty < 0 || s.difficulty > 2 ? 1 : s.difficulty;
            for (int side = 0; side < 2; ++side) {  // 0 = cops (weapons 4-7), 1 = racers (0-3)
                const float(*t)[2] = side == 0 ? kCopWeaponTiming[df] : kRacerWeaponTiming[df];
                bool okT = g_setAddr[0] && WriteTiming(g_setAddr[0], charges, side == 0 ? 4 : 0, t);
                Log("weapons: AI %s timing (%s) recharge / use delay s: spike %.0f/%.0f emp %.0f/%.0f %s %.0f/%.0f %s %.0f/%.0f%s",
                    side == 0 ? "cop" : "racer", kDiffNames[df], t[0][0], t[0][1], t[1][0], t[1][1],
                    side == 0 ? "roadblock" : "jammer", t[2][0], t[2][1], side == 0 ? "heli" : "turbo", t[3][0], t[3][1],
                    !g_setAddr[0] ? " - AI SET NOT LOADED" : okT ? "" : " - WRITE FAILED");
            }
            // racer roles: each role set in use gets its own weapons' counts (others 0), the level and the racer timing
            int nr = g_eventRacers;
            for (int r = 0; r < 3 && r < nr; ++r) {
                int rc[kWeaponCount] = {};
                for (int w = 0; w < 4; ++w) rc[w] = RacerRoleHas(nr, r, w) ? charges[w] : 0;
                uint32_t set = g_setAddr[2 + r];
                bool ok = set && WriteCharges(set, rc, s.weaponLevel) && WriteTiming(set, rc, 0, kRacerWeaponTiming[df]);
                if (!set) Log("weapons: role set %u NOT LOADED (WEAPONS.BNDL v2 missing?)", kSetIds[2 + r]);
                else Log("weapons: racer role %d of %d racers (set %u): spike %d emp %d jammer %d turbo %d%s", r + 1, nr,
                         kSetIds[2 + r], rc[0], rc[1], rc[2], rc[3], ok ? "" : " - WRITE FAILED");
            }
        }
    }
    return g_origWeaponsForCompetitor(L);
}

// ===================================================================== Race Settings menu (SR_Overlay9.cpp)
static volatile LONG g_layoutSet;          // last SwitchLayoutSet
static volatile LONG g_offlinePageIsWall;  // last OverrideDefaultPageForContext("offline_menu", page) was "wall"
static const LONG kLayoutLocations = 646187, kLayoutEvents = 646188;
static lua_CFunction g_origSwitchLayoutSet, g_origOverrideDefaultPage;
static const NativeReg kSwitchLayoutSet = {"SwitchLayoutSet", 0x79C360, 0x7A09FE};
static const NativeReg kOverrideDefaultPage = {"OverrideDefaultPageForContext", 0x79BA90, 0x7A057A};

static int g_writtenSig = -1;  // the conditions the picker wrote into the event records last (conditions.inc)
static void LogPickerChange() {
    static int last = -1;
    int v = SR_PickerVisible();
    if (v != last) {
        last = v;
        if (v) { g_writtenSig = -1; g_recordsRolled = false; }  // 16.25: back from an event: show the choice again, not the roll
        Log("picker %s (layout %ld, wall %ld)", v ? "shown" : "hidden", (long)g_layoutSet, (long)g_offlinePageIsWall);
    }
}
static int __cdecl Hook_SwitchLayoutSet(lua_State* L) {
    if (lua_gettop(L) >= 1 && lua_type(L, 1) == LUA_TNUMBER) {
        InterlockedExchange(&g_layoutSet, (LONG)lua_tonumber(L, 1));
        LogPickerChange();
    }
    return g_origSwitchLayoutSet(L);
}
static int __cdecl Hook_OverrideDefaultPage(lua_State* L) {
    if (lua_gettop(L) >= 2 && lua_type(L, 1) == LUA_TSTRING && lua_type(L, 2) == LUA_TSTRING) {
        const char* ctx = lua_tolstring(L, 1, nullptr);
        const char* page = lua_tolstring(L, 2, nullptr);
        if (ctx && page && !strcmp(ctx, "offline_menu")) {
            InterlockedExchange(&g_offlinePageIsWall, !strcmp(page, "wall"));
            LogPickerChange();
        }
    }
    return g_origOverrideDefaultPage(L);
}

bool SR_PickerVisible() {
    LONG l = g_layoutSet;
    return g_offlinePageIsWall && (l == kLayoutLocations || l == kLayoutEvents);
}

void SR_Log(const char* fmt, ...) {
    char buf[900];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    Log("%s", buf);
}

static int MenuKeyFromIni() {
    std::string t = IniString("Overlay", "Key", "F5");
    if ((t[0] == 'F' || t[0] == 'f') && t.size() > 1) {
        int n = atoi(t.c_str() + 1);
        if (n >= 1 && n <= 24) return VK_F1 + n - 1;
    }
    int v = atoi(t.c_str());
    return v > 0 && v < 256 ? v : VK_F5;
}

#include "grid.inc"

sr::Conditions SR_GetConditions() {
    Settings s = ReadEventSettings();
    sr::Conditions c = {};
    c.eventMode = (int)ReadMode();
    c.time = s.time;
    c.weather = s.weather;
    c.timeProgression = s.timeProgression;
    c.difficulty = s.difficulty;
    c.raceRacers = s.raceRacers;
    c.hpRacers = s.hpRacers;
    c.hpCops = s.hpCops;
    c.hpParked = s.hpParked;
    c.copRacers = s.copRacers;
    c.weaponsMode = s.weaponsMode;
    for (int w = 0; w < kWeaponCount; ++w) c.charges[w] = s.charges[w];
    c.weaponLevel = s.weaponLevel;
    c.trafficPct = s.trafficPct;
    c.traffic = s.trafficPct < 0 ? -1 : (s.trafficPct + 50) / 100 > sr::kTrafficLevelMax ? sr::kTrafficLevelMax : (s.trafficPct + 50) / 100;
    c.menuKey = MenuKeyFromIni();
    c.fontSize = IniInt("Overlay", "FontSize", 0);
    LoadGrid(&c, false);  // 16.23
    return c;
}

void SR_SetConditions(const sr::Conditions& c) {
    auto put = [](const char* sec, const char* key, const char* v) { WritePrivateProfileStringA(sec, key, v, g_ini); };
    auto num = [&](const char* sec, const char* key, int v) { put(sec, key, std::to_string(v).c_str()); };
    put("Event", "Mode", kModeIni[Clamp(c.eventMode, 0, 2)]);
    put("Event", "Difficulty", kDifficultyNames[Clamp(c.difficulty, 0, kDifficultyCount - 1)]);
    put("Conditions", "TimeOfDay", kTimeNames[Clamp(c.time, 0, kTimeChoiceCount - 1)]);
    put("Conditions", "Weather", kWeatherNames[Clamp(c.weather, 0, kWeatherChoiceCount - 1)]);
    put("Conditions", "TimeProgression", kProgressNames[Clamp(c.timeProgression, 0, kProgressCount - 1)]);
    num("Race", "Racers", c.raceRacers);
    num("HotPursuit", "Racers", c.hpRacers);
    num("HotPursuit", "Cops", c.hpCops);
    num("HotPursuit", "ParkedCops", c.hpParked < 0 ? 0 : c.hpParked > c.hpCops ? c.hpCops : c.hpParked);
    num("CopHotPursuit", "Racers", c.copRacers);
    put("Weapons", "Mode", c.weaponsMode == kWeaponsCustom ? "Custom" : "Classic");
    num("Weapons", "Level", c.weaponLevel);
    for (int w = 0; w < kWeaponCount; ++w) num("Weapons", kWeaponKeys[w], c.charges[w]);
    {   // traffic: a hand-typed percentage between levels stays unless the level was changed in the menu
        int cur = c.trafficPct < 0 ? -1 : (c.trafficPct + 50) / 100 > sr::kTrafficLevelMax ? sr::kTrafficLevelMax : (c.trafficPct + 50) / 100;
        if (c.traffic < 0) put("Traffic", "Density", "");
        else if (c.traffic != cur) num("Traffic", "Density", c.traffic * 100);
    }
    SaveGrid(c);  // 16.23
    // the game thread re-reads the ini at the next launch
}

#include "conditions.inc"

// ResolveStringBinding("SR.<name>"): the picker's Lua (sr_info.lua) asks the helper; anything else goes to the game.
static lua_CFunction g_origResolveString;
static const NativeReg kResolveString = {"ResolveStringBinding", 0x79BF60, 0x7A06F0};
static int __cdecl Hook_ResolveString(lua_State* L) {
    if (lua_gettop(L) >= 1 && lua_type(L, 1) == LUA_TSTRING) {
        size_t len = 0;
        const char* k = lua_tolstring(L, 1, &len);
        if (k && len > 3 && !memcmp(k, "SR.", 3)) {
            if (!strcmp(k, "SR.Summary")) {
                RefreshPickerSettings(false);
                lua_settop(L, 0);
                lua_pushstring(L, g_summary);
                return 1;
            }
            if (!strcmp(k, "SR.OpenSettings")) {
                SR_RequestMenu();
                lua_pushstring(L, "1");
                return 1;
            }
            lua_settop(L, 0);
            lua_pushnil(L);
            return 1;
        }
    }
    return g_origResolveString(L);
}

static void InstallMenu() {
    EnsureKey("Overlay", "Enabled", "1");
    EnsureKey("Overlay", "Key", "F5");
    EnsureKey("Overlay", "FontSize", "0");
    if (PatchSiteChained(kResolveString, (uint32_t)&Hook_ResolveString, &g_origResolveString))
        Log("ResolveStringBinding hooked (SR.* for the picker's Lua)");
    bool a = PatchSiteChained(kSwitchLayoutSet, (uint32_t)&Hook_SwitchLayoutSet, &g_origSwitchLayoutSet);
    bool b = PatchSiteChained(kOverrideDefaultPage, (uint32_t)&Hook_OverrideDefaultPage, &g_origOverrideDefaultPage);
    if (!a || !b) { Log("Race Settings menu: picker detection not hooked - menu disabled"); return; }
    if (!IniInt("Overlay", "Enabled", 1)) { Log("Race Settings menu: disabled in the ini ([Overlay] Enabled=0)"); return; }
    Overlay_Start();
}
