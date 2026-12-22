#include "Simulation.hpp"

#include <algorithm>

Simulation::Simulation(const Network& network) : net(network) {
    if (!net.highways.empty()) spawn(0);
}

void Simulation::spawn(int highway) {
    Car car;
    car.highway = highway;
    car.lane = net.highways[highway].lanesAt(0) - 1;   // rightmost
    car.s = car.length;                                // whole car on the road
    all.push_back(car);
}

void Simulation::step() {
    for (Car& car : all) {
        car.speed = std::min(car.targetSpeed, car.speed + car.acceleration * STEP);
        car.s += car.speed * STEP;
    }

    // A car that reaches the end is replaced by a new one at the start.
    const auto finished = [&](const Car& c) { return c.s >= net.highways[c.highway].line.length(); };
    const auto gone = std::remove_if(all.begin(), all.end(), finished);
    const auto count = all.end() - gone;
    all.erase(gone, all.end());
    for (auto i = count; i > 0; --i) spawn(0);
}
