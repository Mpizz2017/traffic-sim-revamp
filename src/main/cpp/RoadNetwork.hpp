#pragma once
#include <string>
#include <vector>

#include "MapLoader.hpp"

// Metres from the map origin. x is east, y is north.
struct Vec2 { double x = 0, y = 0; };

// A line measured by distance travelled along it (s, in metres).
class Polyline {
public:
    void append(Vec2 p);                       // skips repeated points

    const std::vector<Vec2>&   points() const { return pts; }
    const std::vector<double>& dist()   const { return d; }
    double length() const { return d.empty() ? 0 : d.back(); }

    Vec2 at(double s, double right = 0) const; // `right` metres to the right of travel
    Vec2 direction(double s) const;            // unit vector
    double project(Vec2 p, double lo, double hi) const; // s of the closest point in [lo, hi]

private:
    std::size_t edgeAt(double s) const;
    Vec2 headingAt(std::size_t i) const;       // average direction either side of point i
    std::vector<Vec2> pts;
    std::vector<double> d;
};

enum class LaneKind {
    Regular,
    OnRamp,     // fed by its ramp; highway cars may not enter
    OffRamp     // only for cars taking that exit
};

struct Lane {
    LaneKind kind = LaneKind::Regular;
    int index = 0;                         // 0 = leftmost; a ramp lane on the left is -1
    double startS = 0, endS = 0;           // where it exists along the highway
    double fullStartS = 0, fullEndS = 0;   // where it is full width; outside this it tapers

    // Ramp lanes only
    int ramp = -1;                         // index into Network::ramps
    double width = 0;
    double taper = 0;                      // distance along `line` where the taper begins or ends
    Polyline line;                         // the lane's centre, as drawn
};

constexpr double MPH = 2.236936;   // metres per second to miles per hour

struct SpeedZone { double fromS, limit; };           // limit in m/s

struct Section { double startS, endS; int lanes; };  // stretch with a constant lane count

struct Highway {
    std::string name, direction;
    double laneWidth = 3.7;
    Polyline line;                         // the middle of the whole road
    std::vector<Section> sections;
    std::vector<Lane> lanes;

    std::vector<SpeedZone> speedZones { { 0, 55 / MPH } };
    std::vector<double> heights;           // metres above sea level, evenly spaced; empty = flat
    double heightSpacing = 50;

    std::vector<double> hourly;            // cars entering at the start in each hour of the day

    double speedLimit(double s) const;
    double height(double s) const;
    double grade(double s) const;          // slope ahead: 0.04 climbs 4 m in every 100
    int lanesAt(double s) const;
    double laneOffset(int index, double s) const;  // metres right of `line`
};

struct Ramp {
    std::string id;
    bool on = true;
    int number = -1;
    int lanes = 1;
    double laneWidth = 3.7;
    Polyline line;
    int highway = -1;                      // index into Network::highways, -1 if unconnected
    int zone = -1;                         // its merge or exit lane, an index into Highway::lanes
    std::vector<double> hourly;            // cars using it in each hour of the day
};

struct Network {
    std::vector<Highway> highways;
    std::vector<Ramp> ramps;
    std::vector<std::string> warnings;     // map problems worth fixing in the editor
};

Network buildNetwork(const MapData& map);
