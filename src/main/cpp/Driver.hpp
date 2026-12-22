#pragma once
#include <random>
#include <string>

// One person's driving habits, fixed for their whole trip.
struct Driver {
    double aggression = 0.5;     // 0 calm to 1 aggressive; the other habits lean on this
    double speedFactor = 1;      // speed they want, as a multiple of the limit
    double headway = 1.5;        // seconds left to the car ahead when moving
    double minGap = 2.5;         // metres left to the car ahead when stopped
    double acceleration = 1.8;   // m/s^2
    double braking = 2.2;        // m/s^2 they find comfortable
    double reaction = 0.5;       // seconds to settle on a new pedal position
    double changeGap = 0.85;     // seconds of room they need to change lanes
    double judgeTime = 0.9;      // seconds spent making sure of that room
    double courtesy = 0.25;      // how much slowing others down puts them off
    double patience = 0.5;       // 1 = hard to frustrate
    double attention = 0.5;      // how well they add gas on hills; unrelated to aggression

    std::string type() const;    // "Calm", "Average" or "Aggressive"
};

Driver randomDriver(std::mt19937& rng);
