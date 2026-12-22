#pragma once
#include <optional>
#include <random>
#include <vector>

#include "Driver.hpp"
#include "RoadNetwork.hpp"

// SI units throughout: metres, seconds, metres per second.
struct Car {
    int id = 0;
    int highway = 0;              // index into Network::highways
    int ramp = -1;                // index into Network::ramps while on a ramp, else -1
    int lane = 0;                 // 0 = leftmost; during a lane change, the lane being entered
    int fromLane = 0;             // the lane being left during a lane change
    int zone = -1;                // merge or exit lane in use, an index into Highway::lanes
    double change = 1;            // lane change progress, 1 = finished
    double changeTime = 3.5;      // seconds the change takes
    double s = 0;                 // front bumper, as distance along the highway or ramp
    double speed = 0;
    double acceleration = 0;
    double length = 4.6, width = 1.9;
    int exit = -1;                // ramp they mean to leave by, -1 to stay to the end
    Driver driver;

    double frustration = 0;       // 0 relaxed to 1 fed up
    double hillGas = 0;           // m/s^2 currently added to counter the slope
    double gap = 1e9;             // metres to the car ahead
    double wants = 0;             // speed they'd drive on an empty road here

    double look = 0;              // seconds until they next consider changing lanes
    int eyeing = -1;              // lane they are considering
    double judged = 0;            // how long it has looked good

    bool in(int l) const { return l == lane || (change < 1 && l == fromLane); }
    double rear() const { return s - length; }
};

class Simulation {
public:
    static constexpr double STEP = 1.0 / 60;   // fixed, so results don't depend on frame rate

    explicit Simulation(const Network& network, double startHour = 8, unsigned seed = 1);

    void step();

    // Each highway's cars, then each ramp's. Every list runs front to back.
    const std::vector<std::vector<Car>>& traffic() const { return lists; }
    const Car* find(int id) const;
    Vec2 position(const Car& car, double behindFront = 0) const;

    double hour() const { return clock / 3600; }   // 0 to 24
    void setHour(double hour);                     // starts over with traffic typical of that time

    double demand() const { return scale; }        // 1 = as counted
    void setDemand(double multiple);

    // Running totals, for checking against the counts.
    const std::vector<int>& rampUse() const { return used; }
    int missedExits() const { return missed; }
    int waitingAtRamps() const;

private:
    using Cars = std::vector<Car>;
    struct Junction { double s; int ramp; };
    struct Outlook { bool safe; double pedal, cost; };

    Cars& highwayCars(std::size_t h) { return lists[h]; }
    Cars& rampCars(std::size_t r) { return lists[net.highways.size() + r]; }

    double perHour(const std::vector<double>& hourly) const;
    double passing(int highway, double s) const;
    int chooseExit(int highway, double s);
    bool arrival(double carsPerHour);

    void fill(int highway);
    void enterHighway(int highway);
    void enterRamp(int ramp);
    Car newCar(int highway, double wants, const Driver& driver);

    double follow(const Car& car, double gap, double leaderSpeed) const;
    double stopBy(const Car& car, double distance) const;
    double laneEnd(const Highway& hw, int lane, double s) const;
    void press(Car& car, double pedal, double grade) const;
    void move(Car& car, double grade) const;
    void driveHighway(int highway);
    void driveRamp(int ramp);
    void handOver(int highway);

    Outlook lookAt(const Cars& cars, std::size_t i, int lane, double boldness) const;
    void changeLanes(int highway);
    void startChange(Car& car, int lane, double seconds) const;

    const Network& net;
    std::vector<Cars> lists;
    std::vector<std::vector<Junction>> junctions;   // each highway's ramps, in order
    std::vector<int> lastInZone;                    // by ramp: rearmost car in its merge lane, or -1
    std::vector<int> waiting;                       // cars due to enter each list
    std::vector<std::optional<Driver>> atFront;     // who is first in that queue
    std::vector<int> used;
    int missed = 0;
    double clock = 0;                               // seconds since midnight
    double scale = 1;
    int nextId = 1;
    std::mt19937 rng;
};
