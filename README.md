# traffic-sim-revamp

## Build and run

```bash
sudo apt install cmake g++ libsfml-dev nlohmann-json3-dev
cmake -B build
cmake --build build
cd build && ./traffic_sim
```

Run it from `build/`, where the build puts copies of the data files.

To open a different map: `./traffic_sim path/to/roads.json`.

| Control | Action |
|---|---|
| Drag / wheel / `F` | Pan / zoom / fit the whole map |
| Click a car | Select it and show its driver |
| `T` | Follow the selected car, or the nearest one |
| `[` / `]` | Jump to an earlier or later hour |
| `Up` / `Down` | More or less traffic than counted |
| `+` / `-` | Speed up or slow down time |
| `C` / `G` | Segment colors / hills |
| `A` / `N` | Direction arrows / ramp numbers |
| `Esc` | Quit |

## Hills and speed limits

- **Hills** are saved in `roads.json` by the road editor. See
  `src/main/util/roadEditor/README.md`.
- **Speed limits** are in `speed_limits.json`, beside `roads.json`. Edit it by
  hand. Each zone starts at a distance along the highway and lasts until the
  next one.

## Traffic

`traffic.json` holds real CTDOT counts: cars per hour, for each hour of an
average weekday, on every ramp and at the start of the highway. Cars enter at
those rates and choose exits in the same proportions. To rebuild it after adding
ramps: `python3 src/main/util/traffic/fetch_counts.py`.

## Code

| File in `src/main/cpp` | Job |
|---|---|
| `MapLoader` | Reads `roads.json` as the editor exports it |
| `RoadNetwork` | Stitches segments into highways and turns merge zones into lanes |
| `RoadDetails` | Adds speed limits and traffic counts to the network |
| `Driver` | Driver personalities |
| `Simulation` | Following, lane changes, merging, exits and time of day, in fixed time steps |
| `Renderer` | Draws the network and cars |
| `main.cpp` | Window and controls |
