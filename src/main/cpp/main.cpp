#include <SFML/Graphics.hpp>
#include <algorithm>
#include <cmath>
#include <exception>
#include <iostream>
#include <string>

#include "MapLoader.hpp"
#include "Renderer.hpp"
#include "RoadNetwork.hpp"
#include "Simulation.hpp"

static std::string describe(const Car& car, int timeScale) {
    return std::to_string(std::lround(car.speed * 2.23694)) + " mph    "
         + std::to_string(std::lround(car.s / 100) / 10) + "." + std::to_string(std::lround(car.s / 100) % 10)
         + " km along    time x" + std::to_string(timeScale);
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
    bool dragging = false;
    sf::Vector2i last;

    while (window.isOpen()) {
        sf::Event e;
        while (window.pollEvent(e)) {
            if (e.type == sf::Event::Closed) {
                window.close();
            } else if (e.type == sf::Event::KeyPressed) {
                if (e.key.code == sf::Keyboard::Escape) window.close();
                if (e.key.code == sf::Keyboard::F) { cam = renderer.fit(window.getSize()); following = false; }
                if (e.key.code == sf::Keyboard::N) options.rampNumbers = !options.rampNumbers;
                if (e.key.code == sf::Keyboard::A) options.arrows = !options.arrows;
                if (e.key.code == sf::Keyboard::C) options.segmentColors = !options.segmentColors;
                if (e.key.code == sf::Keyboard::T) {
                    following = !following;
                    if (following) cam.scale = std::max(cam.scale, 5.0);
                }
                if (e.key.code == sf::Keyboard::Equal || e.key.code == sf::Keyboard::Add)
                    timeScale = std::min(timeScale * 2, 64);
                if (e.key.code == sf::Keyboard::Hyphen || e.key.code == sf::Keyboard::Subtract)
                    timeScale = std::max(timeScale / 2, 1);
            } else if (e.type == sf::Event::MouseButtonPressed && e.mouseButton.button == sf::Mouse::Left) {
                dragging = true;
                last = { e.mouseButton.x, e.mouseButton.y };
            } else if (e.type == sf::Event::MouseButtonReleased || e.type == sf::Event::LostFocus) {
                dragging = false;
            } else if (e.type == sf::Event::MouseMoved && dragging) {
                following = false;
                cam.center.x -= (e.mouseMove.x - last.x) / cam.scale;
                cam.center.y += (e.mouseMove.y - last.y) / cam.scale;
                last = { e.mouseMove.x, e.mouseMove.y };
            } else if (e.type == sf::Event::MouseWheelScrolled) {
                // Keep the point under the cursor where it is.
                const double dx = e.mouseWheelScroll.x - window.getSize().x / 2.0;
                const double dy = e.mouseWheelScroll.y - window.getSize().y / 2.0;
                const double next = std::clamp(cam.scale * std::pow(1.25, e.mouseWheelScroll.delta), minScale, 40.0);
                cam.center.x += dx / cam.scale - dx / next;
                cam.center.y -= dy / cam.scale - dy / next;
                cam.scale = next;
            }
        }

        // Cap the frame time so a stall (moving the window, say) doesn't cause a big jump.
        pending += std::min(clock.restart().asSeconds(), 0.1f) * timeScale;
        for (; pending >= Simulation::STEP; pending -= Simulation::STEP) sim.step();

        std::string status;
        if (!sim.cars().empty()) {
            const Car& car = sim.cars().front();
            const Highway& hw = net.highways[car.highway];
            if (following) cam.center = hw.line.at(car.s, hw.laneOffset(car.lane, car.s));
            status = describe(car, timeScale);
        }
        renderer.draw(window, cam, options, sim.cars(), status);
        window.display();
    }
}

int main(int argc, char** argv) {
    try {
        const Network net = buildNetwork(loadMap(argc > 1 ? argv[1] : "roads.json"));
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
