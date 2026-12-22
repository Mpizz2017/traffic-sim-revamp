# traffic-sim-revamp

## Build and run

```bash
sudo apt install cmake g++ libsfml-dev nlohmann-json3-dev
cmake -B build
cmake --build build
cd build && ./traffic_sim
```

Run it from `build/`, where the build puts a copy of `roads.json`.
