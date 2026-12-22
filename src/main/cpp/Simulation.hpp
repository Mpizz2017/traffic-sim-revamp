#pragma once
#include <vector>

#include "RoadNetwork.hpp"

// SI units throughout: metres, seconds, metres per second.
struct Car {
    int highway = 0;              // index into Network::highways
    int lane = 0;                 // 0 = leftmost
    double s = 0;                 // front bumper, as distance along the highway
    double speed = 0;
    double targetSpeed = 29;      // about 65 mph
    double acceleration = 2;
    double length = 4.6, width = 1.9;
};

class Simulation {
public:
    static constexpr double STEP = 1.0 / 60;   // fixed, so results don't depend on frame rate

    explicit Simulation(const Network& network);

    void step();
    const std::vector<Car>& cars() const { return all; }

private:
    void spawn(int highway);

    const Network& net;
    std::vector<Car> all;
};
