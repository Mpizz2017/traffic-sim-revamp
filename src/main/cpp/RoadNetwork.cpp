#include "RoadNetwork.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>
#include <stdexcept>

// ---- Polyline ----

void Polyline::append(Vec2 p) {
    if (pts.empty()) { pts.push_back(p); d.push_back(0); return; }
    const double step = std::hypot(p.x - pts.back().x, p.y - pts.back().y);
    if (step < 1e-6) return;
    d.push_back(d.back() + step);
    pts.push_back(p);
}

std::size_t Polyline::edgeAt(double s) const {
    const auto it = std::upper_bound(d.begin(), d.end(), s);
    const std::size_t i = it == d.begin() ? 0 : static_cast<std::size_t>(it - d.begin()) - 1;
    return std::min(i, pts.size() - 2);
}

Vec2 Polyline::direction(double s) const {
    const std::size_t i = edgeAt(s);
    const double len = d[i + 1] - d[i];
    return { (pts[i + 1].x - pts[i].x) / len, (pts[i + 1].y - pts[i].y) / len };
}

Vec2 Polyline::at(double s, double right) const {
    s = std::clamp(s, 0.0, length());
    const std::size_t i = edgeAt(s);
    const Vec2 dir = direction(s);
    const double along = s - d[i];
    Vec2 p { pts[i].x + dir.x * along, pts[i].y + dir.y * along };
    if (right != 0) {
        // Ease between the headings at each end, so lanes bend rather than skip sideways.
        const double t = along / (d[i + 1] - d[i]);
        const Vec2 a = headingAt(i), b = headingAt(i + 1);
        const Vec2 h { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t };
        const double len = std::hypot(h.x, h.y);
        if (len > 1e-9) { p.x += h.y / len * right; p.y -= h.x / len * right; }
    }
    return p;
}

Vec2 Polyline::headingAt(std::size_t i) const {
    const Vec2 a = direction(i ? d[i - 1] : 0), b = direction(d[i]);
    const double len = std::hypot(a.x + b.x, a.y + b.y);
    return len > 1e-9 ? Vec2 { (a.x + b.x) / len, (a.y + b.y) / len } : b;
}

double Polyline::project(Vec2 p, double lo, double hi) const {
    lo = std::clamp(lo, 0.0, length());
    hi = std::clamp(hi, lo, length());
    double best = lo, bestDist = std::numeric_limits<double>::max();
    for (std::size_t i = edgeAt(lo); i + 1 < pts.size() && d[i] <= hi; ++i) {
        const Vec2 dir = direction(d[i]);
        const double along = (p.x - pts[i].x) * dir.x + (p.y - pts[i].y) * dir.y;
        const double s = std::clamp(d[i] + along, std::max(lo, d[i]), std::min(hi, d[i + 1]));
        const Vec2 q = at(s);
        const double dist = std::hypot(p.x - q.x, p.y - q.y);
        if (dist < bestDist) { bestDist = dist; best = s; }
    }
    return best;
}

// ---- Highway ----

int Highway::lanesAt(double s) const {
    for (const auto& sec : sections)
        if (s <= sec.endS) return sec.lanes;
    return sections.back().lanes;
}

double Highway::speedLimit(double s) const {
    double limit = speedZones.front().limit;
    for (const auto& z : speedZones)
        if (s >= z.fromS) limit = z.limit;
    return limit;
}

double Highway::height(double s) const {
    if (heights.size() < 2) return 0;
    const double x = std::clamp(s / heightSpacing, 0.0, heights.size() - 1.0);
    const std::size_t i = std::min(static_cast<std::size_t>(x), heights.size() - 2);
    return heights[i] + (heights[i + 1] - heights[i]) * (x - static_cast<double>(i));
}

double Highway::grade(double s) const {
    // Measured across two spacings, so the slope eases from one stretch to the next.
    const double lo = std::max(0.0, s - heightSpacing);
    const double hi = std::min(line.length(), s + heightSpacing);
    return hi > lo ? (height(hi) - height(lo)) / (hi - lo) : 0;
}

double Highway::laneOffset(int index, double s) const {
    return (index - (lanesAt(s) - 1) / 2.0) * laneWidth;
}

// ---- building ----

namespace {

struct Place { int highway; double s; };

struct HeightSample { double s, height; };

// Turns samples along a highway into evenly spaced road heights.
std::vector<double> roadHeights(const std::vector<HeightSample>& samples, double length, double spacing) {
    constexpr double DIP_WIDTH = 300;   // narrower dips are ground under a bridge, not the road
    constexpr double SMOOTH = 120;      // metres, standard deviation

    const int n = static_cast<int>(std::ceil(length / spacing)) + 1;
    std::vector<double> raw(n);
    std::size_t j = 0;
    for (int i = 0; i < n; ++i) {
        const double s = std::min(i * spacing, length);
        while (j + 2 < samples.size() && samples[j + 1].s < s) ++j;
        const HeightSample &a = samples[j], &b = samples[j + 1];
        const double t = b.s > a.s ? std::clamp((s - a.s) / (b.s - a.s), 0.0, 1.0) : 0;
        raw[i] = a.height + (b.height - a.height) * t;
    }

    // Highest nearby, then lowest of those: fills narrow dips and leaves everything else.
    const int r = static_cast<int>(std::lround(DIP_WIDTH / spacing / 2));
    std::vector<double> high(n), filled(n), out(n);
    for (int i = 0; i < n; ++i)
        high[i] = *std::max_element(raw.begin() + std::max(0, i - r), raw.begin() + std::min(n, i + r + 1));
    for (int i = 0; i < n; ++i)
        filled[i] = *std::min_element(high.begin() + std::max(0, i - r), high.begin() + std::min(n, i + r + 1));

    const int reach = static_cast<int>(std::lround(3 * SMOOTH / spacing));
    for (int i = 0; i < n; ++i) {
        double sum = 0, weights = 0;
        for (int k = std::max(0, i - reach); k < std::min(n, i + reach + 1); ++k) {
            const double x = (k - i) * spacing / SMOOTH, w = std::exp(-x * x / 2);
            sum += w * filled[k];
            weights += w;
        }
        out[i] = sum / weights;
    }
    return out;
}

class Builder {
public:
    explicit Builder(const MapData& m) : map(m) {}

    Network build() {
        stitchHighways();
        addRamps();
        addRampLanes();
        for (const auto& r : net.ramps)
            if (r.highway < 0) warn(r.id + " isn't connected to a merge zone");
        return std::move(net);
    }

private:
    const MapData& map;
    Network net;
    std::map<std::string, Place> highwayNodes;   // node id -> where it is on a highway

    void warn(std::string text) { net.warnings.push_back(std::move(text)); }

    // Same projection the editor uses, so distances agree with it.
    Vec2 local(const MapNode& n) const {
        const double k = std::cos(map.originLat * std::acos(-1.0) / 180);
        return { (n.lon - map.originLon) * k * 111320, (n.lat - map.originLat) * 110540 };
    }

    // Segments join where one ends on the node the next one starts from.
    void stitchHighways() {
        std::map<std::string, const MapSegment*> byStart;
        std::set<std::string> ends;
        std::size_t total = 0, used = 0;
        for (const auto& s : map.segments) {
            if (s.type != "highway") continue;
            ++total;
            if (!byStart.emplace(s.nodes.front().id, &s).second)
                throw std::runtime_error("two highway segments start at " + s.nodes.front().id);
            if (!ends.insert(s.nodes.back().id).second)
                throw std::runtime_error("two highway segments end at " + s.nodes.back().id);
        }
        for (const auto& s : map.segments) {
            if (s.type != "highway" || ends.count(s.nodes.front().id)) continue;
            used += stitchFrom(s, byStart);
        }
        if (used != total) throw std::runtime_error("some highway segments form a closed loop");
    }

    std::size_t stitchFrom(const MapSegment& first,
                           const std::map<std::string, const MapSegment*>& byStart) {
        Highway hw;
        hw.name = first.name;
        hw.direction = first.direction;
        hw.laneWidth = first.laneWidth;
        const int index = static_cast<int>(net.highways.size());
        std::size_t count = 0, flat = 0;
        std::vector<HeightSample> samples;

        for (const MapSegment* seg = &first; seg; ++count) {
            const double from = hw.line.length();
            for (const auto& n : seg->nodes) {
                hw.line.append(local(n));
                highwayNodes[n.id] = { index, hw.line.length() };
            }
            const double to = hw.line.length();
            if (seg->heights.size() < 2) ++flat;
            for (std::size_t i = 0; seg->heights.size() > 1 && i < seg->heights.size(); ++i)
                samples.push_back({ from + (to - from) * i / (seg->heights.size() - 1), seg->heights[i] });
            if (!hw.sections.empty() && hw.sections.back().lanes == seg->lanes)
                hw.sections.back().endS = to;
            else
                hw.sections.push_back({ from, to, seg->lanes });
            if (seg->laneWidth != hw.laneWidth)
                warn(seg->id + " has a different lane width from the rest of its highway; ignored");
            const auto next = byStart.find(seg->nodes.back().id);
            seg = next == byStart.end() ? nullptr : next->second;
        }
        if (hw.line.points().size() < 2) throw std::runtime_error(first.id + " has no length");

        if (samples.size() > 1) hw.heights = roadHeights(samples, hw.line.length(), hw.heightSpacing);
        if (flat) warn(std::to_string(flat) + " highway segments have no heights; use Fill heights in the road editor");

        int most = 0;
        for (const auto& sec : hw.sections) most = std::max(most, sec.lanes);
        for (int i = 0; i < most; ++i) {
            bool open = false;
            for (const auto& sec : hw.sections) {
                if (sec.lanes <= i) { open = false; continue; }
                if (!open) {
                    Lane lane;
                    lane.index = i;
                    lane.startS = lane.fullStartS = sec.startS;
                    lane.width = hw.laneWidth;
                    hw.lanes.push_back(lane);
                    open = true;
                }
                hw.lanes.back().endS = hw.lanes.back().fullEndS = sec.endS;
            }
        }
        net.highways.push_back(std::move(hw));
        return count;
    }

    void addRamps() {
        for (const auto& s : map.segments) {
            if (s.type != "onramp" && s.type != "offramp") continue;
            Ramp r;
            r.id = s.id;
            r.on = s.type == "onramp";
            r.number = s.number;
            r.lanes = s.lanes;
            r.laneWidth = s.laneWidth;
            for (const auto& n : s.nodes) r.line.append(local(n));
            if (r.line.points().size() < 2) throw std::runtime_error(s.id + " has no length");
            rampByNode[(r.on ? "on:" + s.nodes.back().id : "off:" + s.nodes.front().id)]
                = static_cast<int>(net.ramps.size());
            net.ramps.push_back(std::move(r));
        }
    }
    std::map<std::string, int> rampByNode;       // the node where a ramp meets its merge zone

    void addRampLanes() {
        for (const auto& s : map.segments) {
            if (s.type != "merge") continue;
            const bool on = s.role != "diverge";
            const MapNode& rampEnd    = on ? s.nodes.front() : s.nodes.back();
            const MapNode& highwayEnd = on ? s.nodes.back()  : s.nodes.front();

            const auto place = highwayNodes.find(highwayEnd.ref);
            if (place == highwayNodes.end()) { warn(s.id + " isn't linked to a highway node"); continue; }
            Highway& hw = net.highways[place->second.highway];

            Lane lane;
            lane.kind = on ? LaneKind::OnRamp : LaneKind::OffRamp;
            lane.width = s.laneWidth;
            bool hasTaper = false;
            Vec2 taperPoint;
            for (const auto& n : s.nodes) {
                lane.line.append(local(n));
                if (n.tag == "taper") {
                    lane.taper = lane.line.length();
                    taperPoint = local(n);
                    hasTaper = true;
                }
            }
            if (lane.line.points().size() < 2 || !hasTaper) {
                warn(s.id + " is missing its length or taper node");
                continue;
            }

            // Only search near the linked node, in case the highway passes close by elsewhere.
            const double reach = lane.line.length() + 100;
            const double lo = place->second.s - reach, hi = place->second.s + reach;
            const double taperS = hw.line.project(taperPoint, lo, hi);
            lane.startS     = hw.line.project(local(s.nodes.front()), lo, hi);
            lane.endS       = hw.line.project(local(s.nodes.back()), lo, hi);
            lane.fullStartS = on ? lane.startS : taperS;
            lane.fullEndS   = on ? taperS : lane.endS;
            if (lane.startS >= lane.endS) { warn(s.id + " runs against the highway's direction"); continue; }

            // Which side it's on, measured where the lane is full width.
            const Vec2 p = local(rampEnd);
            const double at = on ? lane.startS : lane.endS;
            const Vec2 c = hw.line.at(at), dir = hw.line.direction(at);
            const double right = (p.x - c.x) * dir.y - (p.y - c.y) * dir.x;
            lane.index = right >= 0 ? hw.lanesAt(at) : -1;

            const Vec2 e = local(highwayEnd), h = hw.line.at(place->second.s);
            if (std::hypot(e.x - h.x, e.y - h.y) < 1.0)
                warn(s.id + " meets the highway at its centerline instead of its edge");

            const auto ramp = rampByNode.find((on ? "on:" : "off:") + rampEnd.id);
            if (ramp == rampByNode.end()) {
                warn(s.id + " has no ramp attached");
            } else {
                lane.ramp = ramp->second;
                net.ramps[ramp->second].highway = place->second.highway;
                net.ramps[ramp->second].zone = static_cast<int>(hw.lanes.size());
            }
            hw.lanes.push_back(std::move(lane));
        }
    }
};

}  // namespace

Network buildNetwork(const MapData& map) { return Builder(map).build(); }
