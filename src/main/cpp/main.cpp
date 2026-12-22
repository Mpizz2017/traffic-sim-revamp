#include <SFML/Graphics.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>

#include "MapLoader.hpp"
#include "Renderer.hpp"
#include "RoadDetails.hpp"
#include "RoadNetwork.hpp"
#include "Simulation.hpp"

static std::string describe(const Network& net, const Car& car) {
    const Highway& hw = net.highways[car.highway];
    char gap[32] = "clear road";
    if (car.gap < 200) std::snprintf(gap, sizeof gap, "gap %.0f m", car.gap);
    const std::string going = car.exit < 0 ? "staying on" : "taking exit " + std::to_string(net.ramps[car.exit].number);
    char out[256];
    std::snprintf(out, sizeof out,
                  "%s driver, %s    %.0f mph, wants %.0f    %s    hill %+.1f%%    attention %.0f%%    frustration %.0f%%",
                  car.driver.type().c_str(), going.c_str(), car.speed * MPH, car.wants * MPH, gap,
                  car.ramp >= 0 ? 0.0 : hw.grade(car.s) * 100, car.driver.attention * 100, car.frustration * 100);
    return out;
}

static std::string summary(const Simulation& sim, int timeScale) {
    std::size_t count = 0;
    double speed = 0;
    for (const auto& cars : sim.traffic())
        for (const auto& c : cars) { ++count; speed += c.speed; }
    const int minutes = static_cast<int>(sim.hour() * 60), hour = minutes / 60;
    char out[200];
    std::snprintf(out, sizeof out, "%d:%02d %s    %zu cars    average %.0f mph    traffic %.0f%%    time x%d",
                  hour % 12 ? hour % 12 : 12, minutes % 60, hour < 12 ? "am" : "pm", count, count ? speed / static_cast<double>(count) * MPH : 0.0, sim.demand() * 100, timeScale);
    return out;
}

static Vec2 toWorld(const Camera& cam, sf::Vector2u size, double x, double y) {
    return { cam.center.x + (x - size.x / 2.0) / cam.scale, cam.center.y - (y - size.y / 2.0) / cam.scale };
}

// Id of the car closest to a point, or 0 if none is within `reach` metres.
static int nearestCar(const Simulation& sim, Vec2 p, double reach) {
    int id = 0;
    for (const auto& cars : sim.traffic()) {
        for (const auto& c : cars) {
            const Vec2 q = sim.position(c, c.length / 2);
            const double d = std::hypot(q.x - p.x, q.y - p.y);
            if (d < reach) { reach = d; id = c.id; }
        }
    }
    return id;
}

static void run(const Network& net) {
    sf::ContextSettings settings;
    settings.antialiasingLevel = 4;
    sf::RenderWindow window(sf::VideoMode(1280, 800), "Traffic sim", sf::Style::Default, settings);
    window.setFramerateLimit(60);
    window.setKeyRepeatEnabled(false);   // so holding a key doesn't flicker toggles

    Renderer renderer(net);
    const double minScale = renderer.fit(window.getSize()).scale / 4;
    Camera cam = renderer.fit(window.getSize());
    DrawOptions options;
    Simulation sim(net);
    sf::Clock clock;
    double pending = 0;      // simulated time not stepped yet
    int timeScale = 1;
    bool following = false;
    bool dragging = false, moved = false;
    sf::Vector2i pressed, last;

    const auto key = [&](sf::Keyboard::Key code) {
        switch (code) {
            case sf::Keyboard::Escape: window.close(); break;
            case sf::Keyboard::F: cam = renderer.fit(window.getSize()); following = false; break;
            case sf::Keyboard::N: options.rampNumbers = !options.rampNumbers; break;
            case sf::Keyboard::A: options.arrows = !options.arrows; break;
            case sf::Keyboard::C: options.segmentColors = !options.segmentColors; break;
            case sf::Keyboard::G: options.hills = !options.hills; break;
            case sf::Keyboard::T:
                following = !following;
                if (!following) break;
                if (!sim.find(options.selected)) options.selected = nearestCar(sim, cam.center, 1e9);
                cam.scale = std::max(cam.scale, 5.0);
                break;
            case sf::Keyboard::Up: sim.setDemand(sim.demand() + 0.1); break;
            case sf::Keyboard::Down: sim.setDemand(sim.demand() - 0.1); break;
            case sf::Keyboard::LBracket: sim.setHour(std::floor(sim.hour()) - 1); break;
            case sf::Keyboard::RBracket: sim.setHour(std::floor(sim.hour()) + 1); break;
            case sf::Keyboard::Equal: case sf::Keyboard::Add: timeScale = std::min(timeScale * 2, 64); break;
            case sf::Keyboard::Hyphen: case sf::Keyboard::Subtract: timeScale = std::max(timeScale / 2, 1); break;
            default: break;
        }
    };

    while (window.isOpen()) {
        sf::Event e;
        while (window.pollEvent(e)) {
            if (e.type == sf::Event::Closed) {
                window.close();
            } else if (e.type == sf::Event::KeyPressed) {
                key(e.key.code);
            } else if (e.type == sf::Event::MouseButtonPressed && e.mouseButton.button == sf::Mouse::Left) {
                dragging = true;
                moved = false;
                pressed = last = { e.mouseButton.x, e.mouseButton.y };
            } else if (e.type == sf::Event::MouseButtonReleased && e.mouseButton.button == sf::Mouse::Left) {
                if (dragging && !moved) {
                    const Vec2 p = toWorld(cam, window.getSize(), e.mouseButton.x, e.mouseButton.y);
                    options.selected = nearestCar(sim, p, std::max(4.0, 12 / cam.scale));
                    if (!options.selected) following = false;
                }
                dragging = false;
            } else if (e.type == sf::Event::LostFocus) {
                dragging = false;
            } else if (e.type == sf::Event::MouseMoved && dragging) {
                // A few pixels of wobble still counts as a click.
                if (!moved && std::hypot(e.mouseMove.x - pressed.x, e.mouseMove.y - pressed.y) < 5) continue;
                moved = true;
                following = false;
                cam.center.x -= (e.mouseMove.x - last.x) / cam.scale;
                cam.center.y += (e.mouseMove.y - last.y) / cam.scale;
                last = { e.mouseMove.x, e.mouseMove.y };
            } else if (e.type == sf::Event::MouseWheelScrolled) {
                // Keep the point under the cursor where it is.
                const Vec2 before = toWorld(cam, window.getSize(), e.mouseWheelScroll.x, e.mouseWheelScroll.y);
                cam.scale = std::clamp(cam.scale * std::pow(1.25, e.mouseWheelScroll.delta), minScale, 40.0);
                const Vec2 after = toWorld(cam, window.getSize(), e.mouseWheelScroll.x, e.mouseWheelScroll.y);
                cam.center.x += before.x - after.x;
                cam.center.y += before.y - after.y;
            }
        }

        // Cap the frame time so a stall (moving the window, say) doesn't cause a big jump.
        pending += std::min(clock.restart().asSeconds(), 0.1f) * timeScale;
        sf::Clock spent;
        for (; pending >= Simulation::STEP; pending -= Simulation::STEP) {
            // Too fast for this computer: run slower rather than freeze the window.
            if (spent.getElapsedTime().asMilliseconds() > 25) { pending = 0; break; }
            sim.step();
        }

        std::string status = summary(sim, timeScale);
        if (const Car* car = sim.find(options.selected)) {
            if (following) cam.center = sim.position(*car);
            status = describe(net, *car);
        } else {
            options.selected = 0;     // drove off the end
            following = false;
        }
        renderer.draw(window, cam, options, sim, status);
        window.display();
    }
}

int main(int argc, char** argv) {
    try {
        const std::filesystem::path roads = argc > 1 ? argv[1] : "roads.json";
        Network net = buildNetwork(loadMap(roads.string()));
        loadSpeedLimits((roads.parent_path() / "speed_limits.json").string(), net);
        loadTraffic((roads.parent_path() / "traffic.json").string(), net);
        for (const auto& h : net.highways)
            std::cout << h.name << " " << h.direction << ": " << h.line.length() / 1000 << " km\n";
        std::cout << net.ramps.size() << " ramps\n";
        for (const auto& w : net.warnings) std::cout << "warning: " << w << "\n";
        run(net);
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n";
        return 1;
    }
    return 0;
}
