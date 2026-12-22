#include "Renderer.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>

namespace {

// Highway and ramp colours match the road editor.
const sf::Color BACKGROUND(18, 21, 26);
const sf::Color HIGHWAY(242, 193, 78);
const sf::Color ON_RAMP(79, 209, 165);
const sf::Color OFF_RAMP(111, 168, 255);
const sf::Color MERGE_LANE(255, 122, 89);
const sf::Color EXIT_LANE(190, 140, 255);
const sf::Color INK(18, 21, 26);
const sf::Color PAPER(235, 239, 244);
const sf::Color ASPHALT(74, 80, 90);
const sf::Color CHOSEN(90, 255, 120);
const sf::Color UPHILL(214, 120, 40);
const sf::Color DOWNHILL(40, 150, 150);

const double ARROW_GAP_PX = 110;
const double DETAIL_SCALE = 2.0;   // px per metre where individual lanes become readable

const char* FONTS[] = {
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
    "/mnt/c/Windows/Fonts/arial.ttf",
};

sf::Color mix(sf::Color a, sf::Color b, double t) {
    const auto part = [t](int x, int y) { return static_cast<sf::Uint8>(std::lround(x + (y - x) * t)); };
    return { part(a.r, b.r), part(a.g, b.g), part(a.b, b.b) };
}

// Calm blue, through white, to aggressive red.
sf::Color driverColor(double aggression) {
    const sf::Color calm(50, 110, 255), average(245, 245, 245), aggressive(232, 30, 45);
    return aggression < 0.5 ? mix(calm, average, aggression * 2) : mix(average, aggressive, aggression * 2 - 1);
}

sf::Color hillColor(double grade) {
    const double steep = std::min(1.0, std::abs(grade) / 0.06);
    return mix(ASPHALT, grade > 0 ? UPHILL : DOWNHILL, steep);
}

}  // namespace

Renderer::Renderer(const Network& network) : net(network) {
    for (const char* path : FONTS) {
        if (std::filesystem::exists(path) && font.loadFromFile(path)) { hasFont = true; break; }
    }
    if (!hasFont) std::cerr << "warning: no font found, labels are off (install fonts-dejavu-core)\n";
}

Camera Renderer::fit(sf::Vector2u s) const {
    double x0 = 1e18, y0 = 1e18, x1 = -1e18, y1 = -1e18;
    auto add = [&](const Polyline& line) {
        for (const Vec2& p : line.points()) {
            x0 = std::min(x0, p.x); x1 = std::max(x1, p.x);
            y0 = std::min(y0, p.y); y1 = std::max(y1, p.y);
        }
    };
    for (const auto& h : net.highways) add(h.line);
    for (const auto& r : net.ramps) add(r.line);
    if (x1 < x0) return {};
    const double scale = 0.92 * std::min(s.x / std::max(1.0, x1 - x0), s.y / std::max(1.0, y1 - y0));
    return { { (x0 + x1) / 2, (y0 + y1) / 2 }, scale };
}

double Renderer::atLeast(double metres, double pixels) const {
    return std::max(metres, pixels / cam.scale);
}

sf::Vector2f Renderer::toScreen(Vec2 p) const {   // north is up; SFML's y points down
    return { static_cast<float>(size.x / 2 + (p.x - cam.center.x) * cam.scale),
             static_cast<float>(size.y / 2 - (p.y - cam.center.y) * cam.scale) };
}

bool Renderer::onScreen(sf::Vector2f p, float m) const {
    return p.x > -m && p.y > -m && p.x < size.x + m && p.y < size.y + m;
}

void Renderer::draw(sf::RenderTarget& target, const Camera& camera, const DrawOptions& options,
                    const Simulation& sim, const std::string& status) {
    out = &target;
    cam = camera;
    opt = options;
    size = sf::Vector2f(target.getSize());
    target.setView(sf::View(sf::FloatRect(0, 0, size.x, size.y)));
    target.clear(BACKGROUND);

    const auto paint = [&](sf::Color c) {
        return [c = opt.segmentColors && !opt.hills ? c : ASPHALT](double) { return c; };
    };
    for (const auto& r : net.ramps) {
        const double w = atLeast(r.lanes * r.laneWidth, 2);
        strip(r.line, [w](double) { return w; }, paint(r.on ? ON_RAMP : OFF_RAMP));
    }
    for (const auto& h : net.highways)
        strip(h.line, [&](double s) { return atLeast(h.lanesAt(s) * h.laneWidth, 4); },
              opt.hills ? Paint([&](double s) { return hillColor(h.grade(s)); }) : Paint(paint(HIGHWAY)));
    for (const auto& h : net.highways) {
        for (const auto& l : h.lanes) {
            if (l.kind == LaneKind::Regular) continue;
            const double w = atLeast(l.width, 2), len = l.line.length();
            const bool on = l.kind == LaneKind::OnRamp;
            strip(l.line, [&, w, len, on](double s) {
                if (on) return s <= l.taper ? w : w * (len - s) / (len - l.taper);
                return s >= l.taper ? w : w * s / l.taper;
            }, paint(on ? MERGE_LANE : EXIT_LANE));
        }
        laneMarkings(h);
    }

    const auto middle = [](double) { return 0.0; };
    for (const auto& r : net.ramps) arrows(r.line, middle, 0, r.line.length());
    for (const auto& h : net.highways) {
        if (cam.scale < DETAIL_SCALE) { arrows(h.line, middle, 0, h.line.length()); continue; }
        for (const auto& l : h.lanes) {
            if (l.kind == LaneKind::Regular)
                arrows(h.line, [&](double s) { return h.laneOffset(l.index, s); }, l.startS, l.endS);
            else if (l.kind == LaneKind::OnRamp)
                arrows(l.line, middle, 0, l.taper);
            else
                arrows(l.line, middle, l.taper, l.line.length());
        }
    }

    drawCars(sim);

    if (!hasFont) return;
    if (opt.rampNumbers) rampLabels();
    legend();
    statusBar(status);
}

void Renderer::strip(const Polyline& line, const Width& width, const Paint& paint) {
    const auto& p = line.points();
    const auto& d = line.dist();
    sf::VertexArray va(sf::TriangleStrip);
    for (std::size_t i = 0; i < p.size(); ++i) {
        // Average the directions either side, so the edges meet at each bend.
        const Vec2 a = line.direction(i ? d[i - 1] : d[0]);
        const Vec2 b = line.direction(d[i]);
        Vec2 t { a.x + b.x, a.y + b.y };
        const double len = std::hypot(t.x, t.y);
        t = len > 1e-9 ? Vec2 { t.x / len, t.y / len } : b;
        const sf::Color color = paint(d[i]);
        const double half = width(d[i]) / 2 / std::max(0.5, t.x * b.x + t.y * b.y);
        va.append({ toScreen({ p[i].x - t.y * half, p[i].y + t.x * half }), color });
        va.append({ toScreen({ p[i].x + t.y * half, p[i].y - t.x * half }), color });
    }
    out->draw(va);
}

void Renderer::laneMarkings(const Highway& hw) {
    if (cam.scale < DETAIL_SCALE) return;
    const double period = 12, dash = 3, half = 0.15;
    const sf::Color color = opt.segmentColors && !opt.hills ? INK : PAPER;
    sf::VertexArray va(sf::Quads);
    const auto dashes = [&](double from, double to, double o) {
        for (double s = from; s + dash < to; s += period) {
            if (!onScreen(toScreen(hw.line.at(s)), 200)) continue;
            va.append({ toScreen(hw.line.at(s, o - half)), color });
            va.append({ toScreen(hw.line.at(s, o + half)), color });
            va.append({ toScreen(hw.line.at(s + dash, o + half)), color });
            va.append({ toScreen(hw.line.at(s + dash, o - half)), color });
        }
    };
    for (const auto& sec : hw.sections)
        for (int i = 1; i < sec.lanes; ++i)
            dashes(sec.startS, sec.endS, (i - sec.lanes / 2.0) * hw.laneWidth);

    // Without colours, merge and exit lanes need a line to tell them from the highway.
    if (!opt.segmentColors || opt.hills) {
        for (const auto& l : hw.lanes) {
            if (l.kind == LaneKind::Regular) continue;
            const double edge = hw.lanesAt(l.startS) * hw.laneWidth / 2;
            dashes(l.startS, l.endS, l.index < 0 ? -edge : edge);
        }
    }
    out->draw(va);
}

void Renderer::drawCars(const Simulation& sim) {
    sf::VertexArray va(sf::Quads);
    for (const auto& cars : sim.traffic()) {
        for (const Car& car : cars) {
            const bool chosen = car.id == opt.selected;
            const float halfLength = static_cast<float>(car.length * cam.scale / 2);   // always real size
            const float halfWidth = static_cast<float>(car.width * cam.scale / 2);
            if (halfLength < 0.25f && !chosen) continue;

            // Placing both bumpers on the road turns the car smoothly through bends.
            const sf::Vector2f front = toScreen(sim.position(car));
            if (!onScreen(front, 80)) continue;
            const sf::Vector2f rear = toScreen(sim.position(car, car.length));
            const sf::Vector2f c = (front + rear) / 2.f;
            sf::Vector2f f = front - rear;
            const float len = std::hypot(f.x, f.y);
            f = len > 1e-4f ? f / len : sf::Vector2f(0, -1);
            const sf::Vector2f n(-f.y, f.x);

            const auto box = [&](float back, float ahead, float w, sf::Color color) {
                va.append({ c + f * ahead + n * w, color });
                va.append({ c + f * ahead - n * w, color });
                va.append({ c + f * back - n * w, color });
                va.append({ c + f * back + n * w, color });
            };
            const float edge = std::min(1.5f, halfWidth * 0.25f);
            if (chosen) box(-halfLength - 5, halfLength + 5, halfWidth + 5, CHOSEN);
            box(-halfLength - edge, halfLength + edge, halfWidth + edge, INK);
            box(-halfLength, halfLength, halfWidth, driverColor(car.driver.aggression));
            box(halfLength * 0.2f, halfLength * 0.5f, halfWidth * 0.8f, INK);   // windscreen
        }
    }
    out->draw(va);
}

void Renderer::arrows(const Polyline& line, const std::function<double(double)>& offset,
                      double from, double to) {
    if (!opt.arrows || (to - from) * cam.scale < 30) return;
    // Doubling steps keep arrows still while zooming, rather than sliding along the road.
    double gap = 10;
    while (gap * cam.scale < ARROW_GAP_PX) gap *= 2;
    const double first = to - from < gap ? (from + to) / 2 : from + gap / 2;

    sf::VertexArray va(sf::Triangles);
    for (double s = first; s < to; s += gap) {
        const sf::Vector2f c = toScreen(line.at(s, offset(s)));
        if (!onScreen(c, 20)) continue;
        const Vec2 dir = line.direction(s);
        const sf::Vector2f f(static_cast<float>(dir.x), static_cast<float>(-dir.y)), n(-f.y, f.x);
        const float r = static_cast<float>(std::clamp(cam.scale * 1.0, 5.0, 12.0));
        // A long, notched arrowhead, so the pointing end is obvious.
        auto arrowhead = [&](float k, sf::Color color) {
            for (float side : { 1.f, -1.f }) {
                va.append({ c + f * (k * 2.f), color });
                va.append({ c - f * (k * 1.3f) + n * (k * side), color });
                va.append({ c - f * (k * 0.5f), color });
            }
        };
        arrowhead(r + 2.f, INK);
        arrowhead(r, PAPER);
    }
    out->draw(va);
}

void Renderer::text(const std::string& s, sf::Vector2f at, unsigned px, sf::Color color) {
    sf::Text t(s, font, px);
    t.setFillColor(color);
    t.setPosition(std::round(at.x), std::round(at.y));
    out->draw(t);
}

void Renderer::rampLabels() {
    std::vector<sf::FloatRect> taken {
        { 0, 0, 250, legendHeight() + 10 }, { 0, size.y - 42, size.x, 42 }   // legend, status bar
    };
    for (const auto& r : net.ramps) {
        const sf::Vector2f p = toScreen(r.line.at(r.line.length() / 2));
        if (!onScreen(p, 40)) continue;
        const std::string label = (r.on ? "On " : "Off ") + (r.number < 0 ? "?" : std::to_string(r.number));
        const sf::FloatRect b = sf::Text(label, font, 13).getLocalBounds();
        const float w = b.width + 12, h = 20;
        // Try each corner around the ramp. Zoomed out there isn't room for all of them.
        const sf::FloatRect spots[] = {
            { p.x + 10, p.y + 8, w, h }, { p.x - 10 - w, p.y + 8, w, h },
            { p.x + 10, p.y - 28, w, h }, { p.x - 10 - w, p.y - 28, w, h },
        };
        const auto spot = std::find_if(std::begin(spots), std::end(spots), [&](const auto& s) {
            return std::none_of(taken.begin(), taken.end(), [&](const auto& t) { return t.intersects(s); });
        });
        if (spot == std::end(spots)) continue;
        const sf::FloatRect box = *spot;
        taken.push_back(box);

        sf::RectangleShape bg({ box.width, box.height });
        bg.setPosition(box.left, box.top);
        bg.setFillColor(r.on ? ON_RAMP : OFF_RAMP);
        bg.setOutlineColor(INK);
        bg.setOutlineThickness(1.5f);
        out->draw(bg);
        text(label, { box.left + 6, box.top + 2 }, 13, INK);
    }
}

float Renderer::legendHeight() const { return opt.hills ? 273.f : opt.segmentColors ? 317.f : 207.f; }

void Renderer::legend() {
    sf::RectangleShape bg({ 240, legendHeight() });
    bg.setPosition(8, 8);
    bg.setFillColor(sf::Color(30, 35, 43, 235));
    out->draw(bg);

    const std::string title = net.highways.empty() ? "No highway"
        : net.highways[0].name + " " + net.highways[0].direction + "bound";
    text(title, { 18, 14 }, 15, PAPER);

    float y = 42;
    const auto row = [&](const char* name, sf::Color color) {
        sf::RectangleShape swatch({ 22, 10 });
        swatch.setPosition(18, y + 4);
        swatch.setFillColor(color);
        out->draw(swatch);
        text(name, { 50, y }, 13, PAPER);
        y += 22;
    };
    if (opt.hills) {
        row("Uphill", UPHILL);
        row("Flat", ASPHALT);
        row("Downhill", DOWNHILL);
    } else if (opt.segmentColors) {
        row("Highway", HIGHWAY);
        row("On-ramp", ON_RAMP);
        row("Off-ramp", OFF_RAMP);
        row("Merge lane", MERGE_LANE);
        row("Exit lane", EXIT_LANE);
    }

    text("Calm", { 18, y }, 12, PAPER);
    sf::VertexArray bar(sf::TriangleStrip);
    for (int i = 0; i <= 10; ++i) {
        const float x = 54 + 90 * i / 10.f;
        bar.append({ { x, y + 3 }, driverColor(i / 10.0) });
        bar.append({ { x, y + 13 }, driverColor(i / 10.0) });
    }
    out->draw(bar);
    text("Aggressive", { 152, y }, 12, PAPER);
    y += 26;

    for (const char* line : { "Drag: pan   Wheel: zoom   F: fit", "Click a car: select   T: follow",
                              "[ / ]: earlier or later hour", "Up / Down: more or less traffic",
                              "+ / -: speed up or slow time",
                              "C: colors   G: hills   A: arrows", "N: ramp numbers" }) {
        text(line, { 18, y }, 12, PAPER);
        y += 19;
    }
}

void Renderer::statusBar(const std::string& status) {
    if (status.empty()) return;
    sf::RectangleShape bg({ sf::Text(status, font, 13).getLocalBounds().width + 22, 28 });
    bg.setPosition(8, size.y - 36);
    bg.setFillColor(sf::Color(30, 35, 43, 235));
    out->draw(bg);
    text(status, { 18, size.y - 30 }, 13, PAPER);
}
