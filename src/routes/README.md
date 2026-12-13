# Race lines (`game/scripts/routes/route<n>_est.csv`)

The helper needs a race line for every Single Race route to place parked cops (and to bring wrecked cops back behind the player). `n` = the route number (event id % 100000).

- `route<n>_est.csv`: the race line, rebuilt from the game's own route plan (the road list the event picker highlights on the map). The header holds the game's route length (`game length`) and the line's own length (`total=`); rows are `s,x,y,z` every 20 m.
- `route<n>_cops.csv`: the route's parked-cop spawn points (`id,x,y,z,dirX,dirY,dirZ`), placed with the Cop Spawn Map tool.
- `route<n>.csv` (not shipped): the line the helper learns while racing; it replaces the `_est` line once it covers 90 % of the route.

## Rebuilding the `_est` files

1. `probe/NFS11_RouteProbe.cpp` (a throw-away diagnostic .asi, `i686-w64-mingw32-g++ -std=c++17 -O2 -shared -static -s`) records, for every event highlighted in the Single Race picker, the game's planned road list to `scripts\routeprobe\preview_routes.txt`. The recording of all 99 routes is `preview_routes.txt`.
2. `route_pf.py` reads the AI road network: the AIDATA resource (type 0x200) of `AI\AIDATA.BNDL`, decompressed to `/tmp/aidata.bin`.
3. `python3 gen_est3.py preview_routes.txt <out dir>` (uses `seq_route.py`, `preview_route.py`): shortest path on the AI road graph that visits the game's roads in order (junction hops ≤ 60 m only). All 99 lines come out within ±1.5 % of the game's route lengths.
