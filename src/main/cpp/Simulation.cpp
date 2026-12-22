#include "Simulation.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace {

constexpr double GRAVITY = 9.81;
constexpr double HARDEST_BRAKING = 8;
constexpr double LANE_CHANGE_TIME = 3.5;
constexpr double RAMP_SPEED = 35 / MPH;
constexpr double RUN_UP = 150;            // metres before a merge where drivers speed up for the highway
constexpr double FIRST_EXIT = 400;       // metres a driver needs to reach an exit
constexpr double DEFAULT_FLOW = 1500;     // cars per hour, for a highway with no counts
constexpr int LANES = 18;                 // room for lanes -1 to 16, stored one place up
constexpr double LOOK_EVERY = 0.2;
constexpr double KEEP_RIGHT = 0.4;       // m/s^2 of benefit a driver sees in the right lane
constexpr double WORTH_IT = 0.3;         // m/s^2 of benefit needed to bother changing

// Frustration shortens tempers, but never below a gap that can be driven safely.
double headway(const Car& c)   { return std::max(0.5, c.driver.headway * (1 - 0.35 * c.frustration)); }
double changeGap(const Car& c) { return c.driver.changeGap * (1 - 0.5 * c.frustration); }
double courtesy(const Car& c)  { return c.driver.courtesy * (1 - c.frustration); }
double judgeTime(const Car& c) { return c.driver.judgeTime * (1 - 0.4 * c.frustration); }

}  // namespace

Simulation::Simulation(const Network& network, double startHour, unsigned seed) : net(network), rng(seed) {
    const std::size_t roads = net.highways.size() + net.ramps.size();
    lists.resize(roads);
    waiting.resize(roads);
    atFront.resize(roads);
    used.resize(net.ramps.size());
    lastInZone.assign(net.ramps.size(), -1);
    junctions.resize(net.highways.size());
    for (std::size_t r = 0; r < net.ramps.size(); ++r) {
        const Ramp& ramp = net.ramps[r];
        if (ramp.highway < 0 || ramp.hourly.empty()) continue;
        const Lane& zone = net.highways[ramp.highway].lanes[ramp.zone];
        junctions[ramp.highway].push_back({ zone.startS, static_cast<int>(r) });
    }
    for (auto& j : junctions)
        std::sort(j.begin(), j.end(), [](const Junction& a, const Junction& b) { return a.s < b.s; });
    setHour(startHour);
}

void Simulation::setHour(double hour) {
    clock = std::fmod(std::fmod(hour, 24) + 24, 24) * 3600;
    std::fill(waiting.begin(), waiting.end(), 0);
    std::fill(lastInZone.begin(), lastInZone.end(), -1);
    for (auto& cars : lists) cars.clear();
    for (std::size_t h = 0; h < net.highways.size(); ++h) fill(static_cast<int>(h));
}

void Simulation::setDemand(double multiple) { scale = std::clamp(multiple, 0.0, 3.0); }

int Simulation::waitingAtRamps() const {
    int n = 0;
    for (std::size_t i = net.highways.size(); i < waiting.size(); ++i) n += waiting[i];
    return n;
}

const Car* Simulation::find(int id) const {
    for (const auto& cars : lists)
        for (const auto& c : cars)
            if (c.id == id) return &c;
    return nullptr;
}

Vec2 Simulation::position(const Car& c, double behindFront) const {
    const double s = c.s - behindFront;
    if (c.ramp >= 0) return net.ramps[c.ramp].line.at(s);

    const Highway& hw = net.highways[c.highway];
    const auto centre = [&](int lane) {
        if (c.zone < 0 || lane != hw.lanes[c.zone].index) return hw.line.at(s, hw.laneOffset(lane, c.s));
        // Merge and exit lanes follow the line that was drawn for them.
        const Lane& zone = hw.lanes[c.zone];
        const double t = (s - zone.startS) / (zone.endS - zone.startS) * zone.line.length();
        Vec2 p = zone.line.at(t);
        const double past = t - std::clamp(t, 0.0, zone.line.length());
        const Vec2 dir = zone.line.direction(std::clamp(t, 0.0, zone.line.length()));
        return Vec2 { p.x + dir.x * past, p.y + dir.y * past };
    };
    const Vec2 to = centre(c.lane);
    if (c.change >= 1) return to;
    const Vec2 from = centre(c.fromLane);
    const double t = c.change * c.change * (3 - 2 * c.change);   // ease in and out
    return { from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t };
}

// ---- how many, and where to ----

// Counts are hourly; blending between the middles of the hours avoids sudden jumps.
double Simulation::perHour(const std::vector<double>& hourly) const {
    if (hourly.empty()) return DEFAULT_FLOW * scale;
    const double x = hour() - 0.5 + 24;
    const int i = static_cast<int>(x);
    const double t = x - i;
    return (hourly[i % 24] * (1 - t) + hourly[(i + 1) % 24] * t) * scale;
}

// Cars per hour passing a point, from what has joined and left before it.
double Simulation::passing(int highway, double s) const {
    double flow = perHour(net.highways[highway].hourly);
    for (const Junction& j : junctions[highway]) {
        if (j.s > s) break;
        const Ramp& ramp = net.ramps[j.ramp];
        flow = std::max(0.0, flow + (ramp.on ? 1 : -1) * perHour(ramp.hourly));
    }
    return flow;
}

// Each exit ahead takes the same share of drivers as it does in the counts.
int Simulation::chooseExit(int highway, double s) {
    double flow = passing(highway, s);
    for (const Junction& j : junctions[highway]) {
        if (j.s <= s) continue;
        const Ramp& ramp = net.ramps[j.ramp];
        const double cars = perHour(ramp.hourly);
        if (ramp.on) { flow += cars; continue; }
        const double share = flow > 0 ? std::min(0.9, cars / flow) : 0;
        flow = std::max(0.0, flow - cars);
        if (j.s - s > FIRST_EXIT && std::uniform_real_distribution<double>(0, 1)(rng) < share) return j.ramp;
    }
    return -1;
}

// ---- arriving ----

Car Simulation::newCar(int highway, double wants, const Driver& driver) {
    Car c;
    c.id = nextId++;
    c.highway = highway;
    c.driver = driver;
    c.look = std::uniform_real_distribution<double>(0, LOOK_EVERY)(rng);
    c.wants = c.speed = wants * driver.speedFactor;
    return c;
}

// Start with traffic already spread along the road, not an empty highway.
void Simulation::fill(int highway) {
    const Highway& hw = net.highways[highway];
    Cars& cars = highwayCars(highway);
    std::array<std::optional<Car>, LANES> ahead;
    std::exponential_distribution<double> random(1);
    Driver driver = randomDriver(rng);
    for (double s = hw.line.length() - 10; s > 50;) {
        const int lane = std::uniform_int_distribution<int>(0, hw.lanesAt(s) - 1)(rng);
        Car c = newCar(highway, hw.speedLimit(s), driver);
        c.lane = c.fromLane = lane;
        c.s = s;
        c.hillGas = GRAVITY * hw.grade(s);
        if (ahead[lane]) {
            const double gap = ahead[lane]->rear() - s;
            c.speed = std::min(c.speed, ahead[lane]->speed);
            if (gap < c.driver.minGap + c.speed * c.driver.headway) { s -= 5; continue; }
        }
        c.exit = chooseExit(highway, s);
        const double seconds = 3600 / std::max(1.0, passing(highway, s)) * random(rng);
        s -= std::max(1.0, seconds * c.speed);
        ahead[lane] = c;
        cars.push_back(std::move(c));
        driver = randomDriver(rng);
    }
}

// Random arrivals: bunches and lulls, averaging the hourly count.
bool Simulation::arrival(double carsPerHour) {
    return std::uniform_real_distribution<double>(0, 1)(rng) < carsPerHour / 3600 * STEP;
}

void Simulation::enterHighway(int highway) {
    const Highway& hw = net.highways[highway];
    int& due = waiting[highway];
    // Exits too close to the start to reach: those cars are left out.
    double flow = perHour(hw.hourly);
    for (const Junction& j : junctions[highway])
        if (j.s <= FIRST_EXIT && !net.ramps[j.ramp].on) flow -= perHour(net.ramps[j.ramp].hourly);
    if (arrival(flow)) due = std::min(due + 1, 200);
    if (due < 1) return;
    // The first in line waits for room. Redrawing them would favour tailgaters, who need less.
    auto& next = atFront[highway];
    if (!next) next = randomDriver(rng);

    Cars& cars = highwayCars(highway);
    int best = -1;
    double most = 0, leaderSpeed = 0;
    for (int l = hw.lanesAt(0) - 1; l >= 0; --l) {      // rightmost wins a tie
        double room = 1000, speed = 1e9;
        for (std::size_t i = cars.size(); i-- > 0;) {
            if (!cars[i].in(l)) continue;
            if (cars[i].rear() < room) { room = cars[i].rear(); speed = cars[i].speed; }
            break;
        }
        if (room > most) { most = room; best = l; leaderSpeed = speed; }
    }
    if (best < 0) return;
    Car c = newCar(highway, hw.speedLimit(0), *next);
    c.lane = c.fromLane = best;
    c.s = c.length;
    c.hillGas = GRAVITY * hw.grade(0);
    const double gap = most - c.s;
    if (gap < 200) c.speed = std::min(c.speed, leaderSpeed);
    if (gap < c.driver.minGap + c.speed * c.driver.headway) return;   // no room yet
    c.exit = chooseExit(highway, 0);
    --due;
    next.reset();
    cars.push_back(std::move(c));
}

void Simulation::enterRamp(int r) {
    const Ramp& ramp = net.ramps[r];
    if (!ramp.on || ramp.highway < 0 || ramp.hourly.empty()) return;
    const std::size_t list = net.highways.size() + r;
    int& due = waiting[list];
    if (arrival(perHour(ramp.hourly))) due = std::min(due + 1, 200);
    if (due < 1) return;
    auto& next = atFront[list];
    if (!next) next = randomDriver(rng);

    Cars& cars = rampCars(r);
    Car c = newCar(ramp.highway, RAMP_SPEED, *next);
    c.ramp = r;
    c.s = c.length;
    c.speed = 8;                                     // turning in from the street
    if (!cars.empty()) {
        c.speed = std::min(c.speed, cars.back().speed);
        if (cars.back().rear() - c.s < c.driver.minGap + c.speed * c.driver.headway) return;
    }
    c.exit = chooseExit(ramp.highway, net.highways[ramp.highway].lanes[ramp.zone].endS);
    --due;
    next.reset();
    cars.push_back(std::move(c));
}

// ---- driving ----

// Intelligent Driver Model: speed up toward the speed they want, held back by
// how the gap compares with the one they'd like at this speed.
double Simulation::follow(const Car& c, double gap, double leaderSpeed) const {
    const Driver& d = c.driver;
    const double r = c.speed / c.wants;
    // Well over the speed they want, they brake comfortably rather than slam.
    const double free = std::max(1 - r * r * r * r, -d.braking / d.acceleration);
    const double closing = c.speed * (c.speed - leaderSpeed) / (2 * std::sqrt(d.acceleration * d.braking));
    const double ideal = d.minGap + std::max(0.0, c.speed * headway(c) + closing);
    const double crowd = ideal / std::max(gap, 0.1);
    return std::max(-HARDEST_BRAKING, d.acceleration * (free - crowd * crowd));
}

// For the end of a merge lane: keep getting up to speed, and brake only once it's needed.
double Simulation::stopBy(const Car& c, double distance) const {
    const double room = std::max(0.1, distance - 2);
    const double needed = c.speed * c.speed / (2 * room);
    if (distance < 2.5) return -std::max(needed, c.driver.braking);
    return needed > 0.8 * c.driver.braking ? -std::min(needed, HARDEST_BRAKING) : HARDEST_BRAKING;
}

double Simulation::laneEnd(const Highway& hw, int lane, double s) const {
    if (hw.sections.size() > 1)
        for (const auto& sec : hw.sections)
            if (sec.endS > s && lane >= sec.lanes) return sec.startS;
    return 1e9;
}

// Turns what a driver wants to do into what the car does.
void Simulation::press(Car& c, double pedal, double grade) const {
    const Driver& d = c.driver;
    // Easing onto a pedal takes a moment; braking for trouble doesn't.
    if (pedal < -d.braking) c.acceleration = pedal;
    else c.acceleration += (pedal - c.acceleration) * std::min(1.0, STEP / d.reaction);

    // Hills pull on the car. Drivers answer with gas, but slowly, and some never fully.
    const double aim = GRAVITY * grade * std::min(1.0, 1.6 * d.attention);
    const double quick = (0.005 + 0.15 * d.attention * d.attention) * STEP;
    c.hillGas += std::clamp(aim - c.hillGas, -quick, quick);

    // Stuck behind someone: fed up in under a minute, or not for several.
    const double slow = 0.9 - c.speed / c.wants;
    if (slow > 0 && c.gap < c.speed * 3 + 15) c.frustration += slow * STEP / (12 + 60 * d.patience);
    else c.frustration -= STEP / 30;
    c.frustration = std::clamp(c.frustration, 0.0, 1.0);
}

void Simulation::move(Car& c, double grade) const {
    const double rolling = std::min(1.0, c.speed / 5);   // brakes hold a stopped car on a hill
    c.speed = std::max(0.0, c.speed + (c.acceleration + (c.hillGas - GRAVITY * grade) * rolling) * STEP);
    c.s += c.speed * STEP;
    if (c.change < 1) c.change = std::min(1.0, c.change + STEP / c.changeTime);
}

void Simulation::driveHighway(int h) {
    const Highway& hw = net.highways[h];
    Cars& cars = highwayCars(h);
    std::array<int, LANES> nearest;       // the last car seen in each lane, working backwards
    nearest.fill(-1);
    for (const Junction& j : junctions[h]) lastInZone[j.ramp] = -1;

    for (std::size_t i = 0; i < cars.size(); ++i) {
        Car& c = cars[i];
        const Lane* zone = c.zone >= 0 ? &hw.lanes[c.zone] : nullptr;
        const bool inZone = zone && c.lane == zone->index;
        const bool leaving = inZone && zone->kind == LaneKind::OffRamp;
        c.wants = (leaving ? RAMP_SPEED : hw.speedLimit(c.s)) * c.driver.speedFactor;
        c.gap = 1e9;
        double pedal = follow(c, 1e9, c.speed);

        const auto keepBehind = [&](double gap, double speed) {
            c.gap = std::min(c.gap, gap);
            pedal = std::min(pedal, follow(c, gap, speed));
        };
        const auto lookAhead = [&](int lane) {
            int& n = nearest[lane + 1];
            if (n >= 0) keepBehind(cars[n].rear() - c.s, cars[n].speed);
            n = static_cast<int>(i);
        };

        // Courteous drivers beside a merge lane ease off to let someone in.
        if (!inZone && c.driver.courtesy > 0.2) {
            const int beside = c.lane == hw.lanesAt(c.s) - 1 ? c.lane + 1 : c.lane == 0 ? -1 : -2;
            const int n = beside >= -1 ? nearest[beside + 1] : -1;
            if (n >= 0 && cars[n].change >= 1 && cars[n].zone >= 0
                && hw.lanes[cars[n].zone].kind == LaneKind::OnRamp) {
                // Only while it helps: there must be space to open, and not by stopping on a clear road.
                const double gap = cars[n].rear() - c.s;
                const int leader = nearest[c.lane + 1];
                const bool clear = leader < 0 || cars[leader].rear() - c.s > 40;
                if (gap > c.driver.minGap && gap < 80 && !(clear && c.speed < 0.6 * c.wants))
                    pedal = std::min(pedal, std::max(-2.4 * c.driver.courtesy, follow(c, gap, cars[n].speed)));
            }
        }

        // Coming up to their exit, drivers line up behind whoever is ahead in the lane they need.
        if (c.exit >= 0 && c.zone < 0) {
            const int z = net.ramps[c.exit].zone;
            const double left = hw.lanes[z].startS - c.s;
            const int side = hw.lanes[z].index < 0 ? 0 : hw.lanesAt(c.s) - 1;
            const bool ready = c.lane == side;
            if (left < (ready ? 120 : 600)) {
                const int need = ready ? hw.lanes[z].index : c.lane + (c.lane < side ? 1 : -1);
                const int n = nearest[need + 1];
                if (n >= 0 && (!ready || cars[n].zone == z)) {
                    const double gap = cars[n].rear() - c.s;
                    if (gap > 0) pedal = std::min(pedal, std::max(-c.driver.braking, follow(c, gap, cars[n].speed)));
                    else if (!ready) pedal = std::min(pedal, -0.8);     // alongside: drop back
                }
                if (ready && left < 30) c.look = 0;
            }
        }

        lookAhead(c.lane);
        if (c.change < 1) lookAhead(c.fromLane);
        const double end = laneEnd(hw, c.lane, c.s) - c.s;
        if (inZone && !leaving) pedal = std::min(pedal, stopBy(c, zone->endS - c.s));
        else if (!inZone && end < 400) keepBehind(end, 0);
        if (leaving) {
            const Cars& ahead = rampCars(zone->ramp);
            if (!ahead.empty()) keepBehind(zone->endS - c.s + ahead.back().rear(), ahead.back().speed);
        }
        if (zone && zone->kind == LaneKind::OnRamp && c.in(zone->index)) lastInZone[zone->ramp] = static_cast<int>(i);
        press(c, pedal, hw.grade(c.s));
    }
}

void Simulation::driveRamp(int r) {
    const Ramp& ramp = net.ramps[r];
    Cars& cars = rampCars(r);
    for (std::size_t i = 0; i < cars.size(); ++i) {
        Car& c = cars[i];
        const double left = ramp.line.length() - c.s;
        const Highway& hw = net.highways[ramp.highway];
        const Lane& zone = hw.lanes[ramp.zone];
        const bool runUp = ramp.on && left < RUN_UP;
        c.wants = (runUp ? hw.speedLimit(zone.startS) : RAMP_SPEED) * c.driver.speedFactor;
        c.gap = 1e9;
        double pedal = follow(c, 1e9, c.speed);
        const auto keepBehind = [&](double gap, double speed) {
            c.gap = std::min(c.gap, gap);
            pedal = std::min(pedal, follow(c, gap, speed));
        };
        if (i > 0) {
            keepBehind(cars[i - 1].rear() - c.s, cars[i - 1].speed);
        } else if (ramp.on) {
            pedal = std::min(pedal, stopBy(c, left + zone.endS - zone.startS));
            if (lastInZone[r] >= 0) {
                const Car& a = highwayCars(ramp.highway)[lastInZone[r]];
                keepBehind(left + a.rear() - zone.startS, a.speed);
            }
        }
        press(c, pedal, 0);
    }
}

// Moves cars between ramps and highway, and takes away those that have arrived.
void Simulation::handOver(int h) {
    const Highway& hw = net.highways[h];
    Cars& cars = highwayCars(h);
    bool gone = false;
    for (Car& c : cars) {
        if (c.zone >= 0) {
            const Lane& zone = hw.lanes[c.zone];
            if (zone.kind == LaneKind::OffRamp && c.s >= zone.endS) {
                Car off = c;
                off.ramp = zone.ramp;
                off.s = c.s - zone.endS;
                off.lane = off.fromLane = 0;
                off.zone = -1;
                off.change = 1;
                rampCars(zone.ramp).push_back(off);
                ++used[zone.ramp];
                c.id = 0;
                gone = true;
                continue;
            }
            if (c.change >= 1 && c.lane != zone.index) c.zone = -1;       // clear of the merge lane
        }
        if (c.s >= hw.line.length()) { c.id = 0; gone = true; }
    }
    if (gone) cars.erase(std::remove_if(cars.begin(), cars.end(), [](const Car& c) { return !c.id; }), cars.end());

    for (const Junction& j : junctions[h]) {
        const Ramp& ramp = net.ramps[j.ramp];
        Cars& onRamp = rampCars(j.ramp);
        if (onRamp.empty() || onRamp.front().s < ramp.line.length()) continue;
        if (ramp.on) {
            Car c = onRamp.front();
            c.s = hw.lanes[ramp.zone].startS + c.s - ramp.line.length();
            c.ramp = -1;
            c.zone = ramp.zone;
            c.lane = c.fromLane = hw.lanes[ramp.zone].index;
            c.look = 0;
            const auto spot = std::find_if(cars.begin(), cars.end(), [&](const Car& o) { return o.s < c.s; });
            cars.insert(spot, c);
            ++used[j.ramp];
        }
        onRamp.erase(onRamp.begin());
    }
}

// ---- changing lanes ----

// Whether car i could move into `lane`, and how that would go for it and the car behind.
// Boldness, 0 to 1, is how much they need the change: it shrinks the room they insist on.
Simulation::Outlook Simulation::lookAt(const Cars& cars, std::size_t i, int lane, double boldness) const {
    const Car& c = cars[i];
    const double room = c.driver.minGap * (1 - 0.7 * boldness) + c.speed * changeGap(c) * (1 - 0.7 * boldness);
    const double closing = 2 - 1.2 * boldness;                          // seconds of difference in speed
    const double push = 1.5 + 2 * c.driver.aggression + 2 * boldness;   // braking they'd accept, from either car
    Outlook out { false, follow(c, 1e9, c.speed), 0 };

    for (std::size_t a = i; a-- > 0 && cars[a].s - c.s < 300;) {
        if (!cars[a].in(lane)) continue;
        const double gap = cars[a].rear() - c.s;
        if (gap < room + std::max(0.0, c.speed - cars[a].speed) * closing) return out;
        out.pedal = follow(c, gap, cars[a].speed);
        break;
    }
    if (out.pedal < -push && c.speed > 2) return out;
    for (std::size_t b = i + 1; b < cars.size() && c.s - cars[b].s < 300; ++b) {
        const Car& f = cars[b];
        if (!f.in(lane)) continue;
        const double gap = c.rear() - f.s;
        if (gap < room + std::max(0.0, f.speed - c.speed) * closing) return out;
        const double forced = follow(f, gap, c.speed);
        // In a crawl the car behind simply waits.
        if (forced < -push && f.speed > 2) return out;
        out.cost = std::max(0.0, f.acceleration - forced);
        break;
    }
    out.safe = true;
    return out;
}

void Simulation::startChange(Car& c, int lane, double seconds) const {
    c.fromLane = c.lane;
    c.lane = lane;
    c.change = 0;
    c.changeTime = seconds;
    c.eyeing = -1;
    c.judged = 0;
    c.look = seconds;
}

void Simulation::changeLanes(int h) {
    const Highway& hw = net.highways[h];
    Cars& cars = highwayCars(h);
    for (std::size_t i = 0; i < cars.size(); ++i) {
        Car& c = cars[i];
        if (c.change < 1 || (c.look -= STEP) > 0) continue;
        c.look = LOOK_EVERY;
        const int lanes = hw.lanesAt(c.s);
        const auto beside = [&](const Lane& zone) { return zone.index < 0 ? 0 : lanes - 1; };

        // In a merge or exit lane. Merging gets more urgent as the lane runs out.
        if (c.zone >= 0) {
            const Lane& zone = hw.lanes[c.zone];
            if (zone.kind != LaneKind::OnRamp || c.lane != zone.index) continue;
            const double along = (c.s - zone.startS) / (zone.endS - zone.startS);
            if (lookAt(cars, i, beside(zone), std::clamp(std::max(along, c.frustration), 0.3, 1.0)).safe)
                startChange(c, beside(zone), LANE_CHANGE_TIME * 0.8);
            continue;
        }

        // Heading for an exit: get to that side in time, then take it.
        bool stay = false;
        if (c.exit >= 0) {
            const int z = net.ramps[c.exit].zone;
            const Lane& zone = hw.lanes[z];
            const int side = beside(zone);
            if (c.s > zone.endS - 8) {
                ++missed;
                c.exit = chooseExit(h, c.s);        // carry on to a later one
                continue;
            }
            // Calm drivers move over early; aggressive ones leave it late.
            const double plan = 3000 - 1800 * c.driver.aggression;
            const double left = zone.startS - c.s;
            if (left <= 0 && c.lane == side) {
                if (lookAt(cars, i, zone.index, 1).safe) {
                    const double time = std::max(0.3, (zone.endS - c.s) / std::max(c.speed, 1.0));
                    c.zone = z;
                    startChange(c, zone.index, std::min(LANE_CHANGE_TIME, time * 0.95));
                }
                continue;
            }
            if (left < plan) {
                if (c.lane != side) {
                    const int toward = c.lane < side ? c.lane + 1 : c.lane - 1;
                    if (lookAt(cars, i, toward, std::clamp(1 - left / plan, 0.0, 1.0)).safe)
                        startChange(c, toward, LANE_CHANGE_TIME);
                    continue;
                }
                stay = true;
            }
        }
        if (stay) continue;

        // Otherwise change only if it's worth it.
        int best = -1;
        double most = WORTH_IT;
        for (int lane : { c.lane - 1, c.lane + 1 }) {
            if (lane < 0 || lane >= lanes || laneEnd(hw, lane, c.s) - c.s < 400) continue;
            const Outlook o = lookAt(cars, i, lane, 0);
            const double gain = o.pedal - c.acceleration - courtesy(c) * o.cost + (lane > c.lane ? KEEP_RIGHT : 0);
            if (o.safe && gain > most) { most = gain; best = lane; }
        }
        c.judged = best >= 0 && best == c.eyeing ? c.judged + LOOK_EVERY : 0;
        c.eyeing = best;
        if (best >= 0 && c.judged >= judgeTime(c)) startChange(c, best, LANE_CHANGE_TIME);
    }
}

void Simulation::step() {
    // Everyone decides from the same moment, then everyone moves.
    const int highways = static_cast<int>(net.highways.size()), ramps = static_cast<int>(net.ramps.size());
    for (int h = 0; h < highways; ++h) driveHighway(h);
    for (int r = 0; r < ramps; ++r) driveRamp(r);
    for (int h = 0; h < highways; ++h) {
        Cars& cars = highwayCars(h);
        for (Car& c : cars) move(c, net.highways[h].grade(c.s));
        // Passing in another lane is the only way the order changes, so this is nearly free.
        for (std::size_t i = 1; i < cars.size(); ++i)
            for (std::size_t j = i; j > 0 && cars[j].s > cars[j - 1].s; --j) std::swap(cars[j], cars[j - 1]);
    }
    for (int r = 0; r < ramps; ++r)
        for (Car& c : rampCars(r)) move(c, 0);
    for (int h = 0; h < highways; ++h) {
        handOver(h);
        changeLanes(h);
        enterHighway(h);
    }
    for (int r = 0; r < ramps; ++r) enterRamp(r);
    clock = std::fmod(clock + STEP, 86400);
}
