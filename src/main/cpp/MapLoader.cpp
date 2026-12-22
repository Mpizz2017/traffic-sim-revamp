#include "MapLoader.hpp"

#include <fstream>
#include <nlohmann/json.hpp>
#include <stdexcept>

namespace {
template <typename T>
T get_or(const nlohmann::json& j, const char* key, T fallback) {
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return fallback;
    return it->get<T>();
}
}

void from_json(const nlohmann::json& j, MapNode& n) {
    j.at("id").get_to(n.id);
    j.at("lat").get_to(n.lat);
    j.at("lon").get_to(n.lon);
    n.tag = get_or<std::string>(j, "tag", "shape");
    n.ref = get_or<std::string>(j, "ref", "");
}

void from_json(const nlohmann::json& j, MapSegment& s) {
    j.at("id").get_to(s.id);
    j.at("type").get_to(s.type);
    j.at("nodes").get_to(s.nodes);
    s.lanes     = get_or(j, "lanes", 1);
    s.laneWidth = get_or(j, "laneWidth", 3.7);
    s.role      = get_or<std::string>(j, "role", "");
    s.name      = get_or<std::string>(j, "name", "");
    s.direction = get_or<std::string>(j, "direction", "");
    s.source    = get_or<std::string>(j, "source", "");
    s.sourceId  = get_or<std::string>(j, "sourceId", "");
    s.number    = get_or(j, "number", -1);
    s.heights   = get_or(j, "heights", std::vector<double>());
    if (s.nodes.size() < 2) throw std::runtime_error(s.id + " needs at least two nodes");
}

void from_json(const nlohmann::json& j, MapData& m) {
    m.originLat = j.at("origin").at("lat").get<double>();
    m.originLon = j.at("origin").at("lon").get<double>();
    m.laneWidth = get_or(j, "laneWidth", 3.7);
    j.at("segments").get_to(m.segments);
}

MapData loadMap(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("can't open " + path);
    return nlohmann::json::parse(in).get<MapData>();
}
