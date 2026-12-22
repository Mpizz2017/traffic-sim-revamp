#pragma once
#include <SFML/Graphics.hpp>
#include <functional>
#include <vector>

#include "RoadNetwork.hpp"

struct Camera {
    Vec2 center;
    double scale = 1;   // pixels per metre
};

struct DrawOptions {
    bool rampNumbers = true;
};

// Draws the network. Reads it, never changes it.
class Renderer {
public:
    explicit Renderer(const Network& network);

    Camera fit(sf::Vector2u size) const;    // camera that shows the whole map
    void draw(sf::RenderTarget& target, const Camera& camera, const DrawOptions& options);

private:
    using Width = std::function<double(double)>;   // metres wide at distance s

    void strip(const Polyline& line, const Width& width, sf::Color color);
    void laneMarkings(const Highway& hw);
    void arrows(const Polyline& line, const std::function<double(double)>& offset, double from, double to);
    void rampLabels();
    void legend();
    void text(const std::string& s, sf::Vector2f at, unsigned size, sf::Color color);

    double atLeast(double metres, double pixels) const;  // keeps roads visible zoomed out
    sf::Vector2f toScreen(Vec2 p) const;
    bool onScreen(sf::Vector2f p, float margin) const;

    const Network& net;
    sf::Font font;
    bool hasFont = false;

    // Valid during draw()
    sf::RenderTarget* out = nullptr;
    Camera cam;
    sf::Vector2f size;
};
