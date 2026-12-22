# traffic-sim-revamp

## Build and run

```bash
sudo apt install cmake g++ libsfml-dev nlohmann-json3-dev
cmake -B build
cmake --build build
cd build && ./traffic_sim
```

Run it from `build/`, where the build puts a copy of `roads.json`.

Drag to pan, scroll to zoom, `F` to fit the whole map, `N` to show or
hide ramp numbers, `A` to show or hide direction arrows, `C` to switch segment colors or plain pavement, `T` to follow
the car, `+` / `-` to speed up or slow down time, `Esc` to quit. To open a
different map: `./traffic_sim path/to/roads.json`.

## Code

| File in `src/main/cpp` | Job |
|---|---|
| `MapLoader` | Reads `roads.json` as the editor exports it |
| `RoadNetwork` | Stitches segments into highways and turns merge zones into lanes |
| `Simulation` | Moves the cars, in fixed time steps |
| `Renderer` | Draws the network and cars |
| `main.cpp` | Window and controls |
