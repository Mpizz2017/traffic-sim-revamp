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
hide ramp numbers, `Esc` to quit. To open a
different map: `./traffic_sim path/to/roads.json`.

## Code

| File in `src/main/cpp` | Job |
|---|---|
| `MapLoader` | Reads `roads.json` as the editor exports it |
| `RoadNetwork` | Stitches segments into highways and turns merge zones into lanes |
| `Renderer` | Draws the network |
| `main.cpp` | Window and controls |
