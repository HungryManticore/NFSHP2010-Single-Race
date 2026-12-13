My Single Race mod, originally written for NFS Hot Pursuit Remastered, ported to NFS Hot Pursuit (2010). Tested on the DRM-free version of the .exe.

Click [here](https://github.com/HungryManticore/NFSHPR-Single-Race) for details.

# Parked cops (helper 16.12+)
Hot Pursuit (racer) has a "Parked cops" option in Race Settings: up to that many cops wait along the route and join when you reach them, as in Career. The helper only parks as many cops as the route has spawn points; the others start behind the racers as usual. It needs the `scripts\routes` folder: `route<n>_cops.csv` (spawn points per route) and `route<n>_est.csv` (race lines). See `src/routes/README.md`.

# Known issues
Does not work with NFSHP2010: Frame Rate Unlocker by XeroAbsolute - game crashes to desktop when a race is started.

With every cop parked, the Hot Pursuit intro still plays police sirens (the intro's own sound; changing the intro crashes the game).
