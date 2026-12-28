// Shared between the HP2010 Single Race helper core (NFS11_SingleRace.cpp) and its Race Settings menu (SR_Overlay9.cpp).
// The settings live in the ini (the core re-reads it at every launch), so the menu reads and writes the ini through
// SR_GetConditions / SR_SetConditions.
#pragma once
#include <windows.h>
#include <stdint.h>
#include "SR_Grid.h"

namespace sr {
enum EventMode { kModeRace, kModeHotPursuit, kModeCopPursuit, kEventModeCount };
// 16.25: Random is a choice of the menu and the ini only (one past the real values)
enum TimeOfDay { kDawn, kMorning, kNoon, kAfternoon, kSunset, kNight, kTimeCount, kTimeRandom = kTimeCount, kTimeChoiceCount };
enum Weather { kDry, kWet, kRain, kStorm, kStormRain, kWeatherCount, kWeatherRandom = kWeatherCount, kWeatherChoiceCount };
enum TimeProgression { kProgressOff, kProgressSlow, kProgressNormal, kProgressFast, kProgressCount };  // 16.25: +0 / 2 / 6 / 12 h
enum WeaponsMode { kWeaponsClassic, kWeaponsCustom, kWeaponsModeCount };
enum Difficulty { kEasy, kMedium, kHard, kDifficultyCount };
enum Weapon { kRacerSpikeStrip, kRacerEMP, kJammer, kTurbo, kCopSpikeStrip, kCopEMP, kRoadBlock, kHelicopter, kWeaponCount };
const int kMaxCharges = 9;  // 16.26 (was 5)
const int kWeaponLevelMin = 1, kWeaponLevelMax = 3;
const int kMaxAI = 7, kRaceRacersMin = 1, kRaceRacersMax = 7, kHpMin = 1, kHpRacersMax = 6, kHpCopsMax = 6;
const int kCopRacersMin = 1, kCopRacersMax = 7;
const int kTrafficLevelMax = 5, kTrafficPercentMax = 500;  // level n = n x 100 % (-1 = the event's own)

struct Conditions {
    int eventMode, time, weather, timeProgression, difficulty;
    int raceRacers, hpRacers, hpCops, copRacers;
    int hpParked;  // parked cops (Hot Pursuit), 0..hpCops
    int weaponsMode, charges[kWeaponCount], weaponLevel;
    int traffic;     // -1 = event default, 0..kTrafficLevelMax
    int trafficPct;  // ini [Traffic] Density as read (-1 = empty)
    int menuKey;   // ini [Overlay] Key (default F5)
    int fontSize;  // ini [Overlay] FontSize, 0 = automatic
    int grid;      // ini [Event] Grid: GridMode (16.23)
    GridCar gridCars[kGridSideCount][kGridSlots];  // ini [CustomRacers] / [CustomCops]; used up to the AI count
};
}  // namespace sr

sr::Conditions SR_GetConditions();
void SR_SetConditions(const sr::Conditions& c);  // writes the ini
bool SR_PickerVisible();                          // the Single Race event picker is on screen
void SR_Log(const char* fmt, ...);
void SR_RequestMenu();  // the picker's footer prompt input (sr_info.lua); opened on the next frame
void Overlay_Start();
