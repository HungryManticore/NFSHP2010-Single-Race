My Single Race mod, originally written for NFS Hot Pursuit Remastered, ported to NFS Hot Pursuit (2010). Tested on the DRM-free version of the .exe.

Click [here](https://github.com/HungryManticore/NFSHPR-Single-Race) for details.

# Parked cops (helper 16.12+)
Hot Pursuit (racer) has a "Parked cops" option in Race Settings: up to that many cops wait along the route and join when you reach them, as in Career. The helper only parks as many cops as the route has spawn points; the others start behind the racers as usual. It needs the `scripts\routes` folder: `route<n>_cops.csv` (spawn points per route) and `route<n>_est.csv` (race lines). See `src/routes/README.md`.

# Weather (helper 16.20+)
Weather can be Dry, Wet, Rain, Storm or Storm + Rain. Storm is thunder and lightning on wet roads without rain; Storm + Rain adds the rain. With Rain or Storm + Rain, rain falls everywhere on the map, not only in the parts where the vanilla game has it, and stops under roofs and in tunnels. Set `RainEverywhere=0` under `[Conditions]` in `scripts\NFS11_SingleRace.ini` to keep only the game's own rain areas.

# Cops (helper 16.21+)
- The racer Hot Pursuit cops' defaults are tuned (16.22) so they close in and ram instead of pacing alongside you. An ini that still has the old cop values is updated once.
- On Hard, wrecked cops come back after 45 s (it was 90 s, which left Hard with fewer cops than Medium after a couple of takedowns). An ini that still has the old 90 is updated once.
- A cop that the game keeps moving back and forth between two far-off spots is put back on the race line behind you.

# Custom grid (helper 16.23+)
Set **Grid** to Custom in Race Settings, then choose the car and colour of every AI racer and cop in the **Grid** tab: X / Space opens the list of a field, A / Enter takes the highlighted entry and B / Esc closes the list. Cars of any class can be mixed; a field left on Random gets a random car of your class. The choices are saved in `scripts\NFS11_SingleRace.ini` under `[CustomRacers]` and `[CustomCops]`. Premade wraps are Remastered only.

# Known issues
Does not work with NFSHP2010: Frame Rate Unlocker by XeroAbsolute - game crashes to desktop when a race is started.

With every cop parked, the Hot Pursuit intro still plays police sirens (the intro's own sound; changing the intro crashes the game).
