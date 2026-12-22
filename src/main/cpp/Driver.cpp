#include "Driver.hpp"

#include <algorithm>

std::string Driver::type() const {
    // With the spread below, these cut-offs give about 25% / 50% / 25%.
    return aggression < 0.35 ? "Calm" : aggression > 0.65 ? "Aggressive" : "Average";
}

Driver randomDriver(std::mt19937& rng) {
    std::normal_distribution<double> person(0.5, 0.22), quirk(0, 0.12);
    const auto limit = [](double x) { return std::clamp(x, 0.0, 1.0); };

    Driver d;
    d.aggression = limit(person(rng));
    // Each habit follows the driver's aggression, give or take a quirk of its own.
    const auto lean = [&] { return limit(d.aggression + quirk(rng)); };

    d.speedFactor  = 0.90 + 0.32 * lean();
    const double t = lean();
    d.headway      = 2.5 - 2.2 * t + 0.4 * t * t;    // 2.5 s, 1.5 s, 0.7 s
    d.minGap       = 3.5 - 2.0 * lean();
    d.acceleration = 1.2 + 1.2 * lean();
    d.braking      = 1.6 + 1.2 * lean();
    d.reaction     = 0.8 - 0.6 * lean();
    d.changeGap    = 1.4 - 1.1 * lean();
    d.judgeTime    = 1.5 - 1.2 * lean();
    d.courtesy     = 0.5 - 0.5 * lean();
    d.patience     = 1.0 - lean();
    d.attention    = limit(person(rng));
    return d;
}
