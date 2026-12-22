#include <SFML/Graphics.hpp>
#include <algorithm>
#include <cmath>
#include <exception>
#include <iostream>

#include "MapLoader.hpp"
#include "Renderer.hpp"
#include "RoadNetwork.hpp"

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
    bool dragging = false;
    sf::Vector2i last;

    while (window.isOpen()) {
        sf::Event e;
        while (window.pollEvent(e)) {
            if (e.type == sf::Event::Closed) {
                window.close();
            } else if (e.type == sf::Event::KeyPressed) {
                if (e.key.code == sf::Keyboard::Escape) window.close();
                if (e.key.code == sf::Keyboard::F) cam = renderer.fit(window.getSize());
                if (e.key.code == sf::Keyboard::N) options.rampNumbers = !options.rampNumbers;
            } else if (e.type == sf::Event::MouseButtonPressed && e.mouseButton.button == sf::Mouse::Left) {
                dragging = true;
                last = { e.mouseButton.x, e.mouseButton.y };
            } else if (e.type == sf::Event::MouseButtonReleased || e.type == sf::Event::LostFocus) {
                dragging = false;
            } else if (e.type == sf::Event::MouseMoved && dragging) {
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
        renderer.draw(window, cam, options);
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
