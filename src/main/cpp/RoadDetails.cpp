#include "RoadDetails.hpp"

#include <algorithm>
#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace {

// Calls use(highway, entry) for each highway that has an entry in the file.
template <typename Use>
void eachHighway(const std::string& path, Network& net, const std::string& what, Use use) {
    std::ifstream in(path);
    if (!in) { net.warnings.push_back("no " + what + ": can't open " + path); return; }
    const auto file = nlohmann::json::parse(in);
    for (auto& hw : net.highways) {
        bool found = false;
        for (const auto& entry : file.at("highways")) {
            if (entry.at("name") != hw.name || entry.at("direction") != hw.direction) continue;
            use(hw, entry);
            found = true;
            break;
        }
        if (!found) net.warnings.push_back("no " + what + " for " + hw.name + " " + hw.direction);
    }
}

}  // namespace

void loadSpeedLimits(const std::string& path, Network& net) {
    eachHighway(path, net, "speed limits", [](Highway& hw, const nlohmann::json& entry) {
        hw.speedZones.clear();
        for (const auto& z : entry.at("zones"))
            hw.speedZones.push_back({ z.at("fromKm").get<double>() * 1000,
                                      z.at("mph").get<double>() / MPH });
        std::sort(hw.speedZones.begin(), hw.speedZones.end(),
                  [](const SpeedZone& a, const SpeedZone& b) { return a.fromS < b.fromS; });
    });
}

void loadTraffic(const std::string& path, Network& net) {
    const auto day = [](const nlohmann::json& entry) {
        auto hours = entry.at("hourly").get<std::vector<double>>();
        if (hours.size() != 24) throw std::runtime_error("traffic counts need 24 hours each");
        return hours;
    };
    eachHighway(path, net, "traffic counts", [&](Highway& hw, const nlohmann::json& entry) { hw.hourly = day(entry); });

    std::ifstream in(path);
    if (!in) return;
    const auto file = nlohmann::json::parse(in);
    for (auto& r : net.ramps) {
        const auto it = file.at("ramps").find(r.id);
        if (it != file.at("ramps").end()) r.hourly = day(*it);
        else net.warnings.push_back("no traffic counts for " + r.id + "; it won't be used");
    }
}
