#pragma once
#include <string>
#include <vector>

// Raw contents of roads.json, exactly as the editor exports it.
// buildNetwork() turns this into something the simulation can use.

struct MapNode {
    std::string id, tag, ref;
    double lat = 0, lon = 0;
};

struct MapSegment {
    std::string id, type, role, name, direction, source, sourceId;
    int number = -1;            // ramp number, -1 when not set
    int lanes = 1;
    double laneWidth = 3.7;
    std::vector<MapNode> nodes;
    std::vector<double> heights;   // metres, evenly spaced from first node to last; may be empty
};

struct MapData {
    double originLat = 0, originLon = 0;
    double laneWidth = 3.7;
    std::vector<MapSegment> segments;
};

MapData loadMap(const std::string& path);
