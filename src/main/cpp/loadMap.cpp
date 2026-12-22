#include <SFML/Graphics.hpp>
#include <nlohmann/json.hpp>
#include <iostream>
#include <fstream>
#include <vector>
#include <string>

template <typename T>
T get_or(const nlohmann::json& j, const char* key, T fallback) {
    auto it = j.find(key);
    if (it == j.end() || it->is_null()) return fallback;
    return it->get<T>();
}

struct Node {
    std::string id, tag, ref;   
    double lat = 0, lon = 0;

    std::string toString() const {
        return "Node ID " + id + " tag " + tag + " ref " + ref + 
        "lat " + std::to_string(lat) + " long " + std::to_string(lon); 
    }
};
struct Segment {
    std::string id, type, role, name, direction, source, sourceId;
    int number = -1, lanes = 1;
    double laneWidth = 3.7;
    std::vector<Node> nodes;

    std::string toString() const {
        std::stringstream ss;
        ss << " NODES : \n";
        ss << nodes.front().toString() << "\n" << nodes.back().toString();
        ss << '\n';
        return ss.str();
    }
};
struct RoadNetwork {
    double originLat = 0, originLon = 0;
    double laneWidth = 3.7;
    std::vector<Segment> segments;
};

struct Highway {
    std::vector<Segment>                hwSegments;
    std::vector<Segment>                mergeSegments;
    std::vector<Segment>                rampSegement;


    
    std::map<std::string, Segment>      MHWMap;
    std::map<std::string, Segment>      RMMap;
    std::map<std::string, Segment>      MRMap;

    std::string          direction;
};


void from_json(const nlohmann::json& j, Node& n) {
    j.at("id").get_to(n.id);
    j.at("lat").get_to(n.lat);
    j.at("lon").get_to(n.lon);
    n.tag = get_or<std::string>(j, "tag", "shape");
    n.ref = get_or<std::string>(j, "ref", "");
}

void from_json(const nlohmann::json& j, Segment& s) {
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
}

void from_json(const nlohmann::json& j, RoadNetwork& n) {
    n.originLat = j.at("origin").at("lat").get<double>();
    n.originLon = j.at("origin").at("lon").get<double>();
    n.laneWidth = get_or(j, "laneWidth", 3.7);
    j.at("segments").get_to(n.segments);
}

RoadNetwork loadNetwork(const std::string& path) {
    std::ifstream in(path);
    if (!in) throw std::runtime_error("can't open " + path);

    nlohmann::json j = nlohmann::json::parse(in);   
    return j.get<RoadNetwork>();                    
}

//for merge/hw verification
std::string map_to_stringMHW(const std::map<std::string, Segment>& m) {
    std::stringstream ss;
    ss << "merge highway node id references \n";
    ss << "{";
    for (auto it = m.begin(); it != m.end(); ++it) {
        ss << it->first << ": " << it->second.toString();
        if (std::next(it) != m.end()) {
            ss << ", "; // Add a comma between elements
        }
    }
    ss << "}\n";
    return ss.str();
}

//for merge/ramp verification 
std::string map_to_string(const std::map<std::string, Segment>& m) {
    std::stringstream ss;
    ss << "should map outputs\n";
    ss << "{";
    for (auto it = m.begin(); it != m.end(); ++it) {
        if (it->second.role == "merge") {
            ss << it->first << ": " << it->second.nodes.front().id;
            if (std::next(it) != m.end()) {
                ss << ", "; // Add a comma between elements
            }
        }
        else if (it->second.role == "diverge" ) {
            ss << it->first << ": " << it->second.nodes.back().id;
            if (std::next(it) != m.end()) {
                ss << ", "; // Add a comma between elements
            }
        }

    }
    ss << "}\n";
    return ss.str();
}

void parseSegments(Highway& hw) {
    

    //parse merge segments so that when looking at node id we can check if we can get off/on a merge segment 
    // should change to refernce hw segment like other maps? 
    std::string merge_id;
    for (const auto& segment : hw.mergeSegments) {
        for(const auto& node : segment.nodes){
            if(!node.ref.empty()) {
                Segment s;
                for (const auto& segment: hw.hwSegments) {
                    std::string idf ,idb;
                    idf =segment.nodes.front().id;
                    idb =segment.nodes.back().id;
                    if(node.ref == idf || node.ref == idb) {

                        hw.MHWMap[node.id] = segment;
                        continue;
                    }
                }
                
            }
        }
    }
    std::string result = map_to_stringMHW(hw.MHWMap);
    std::cout << result << std::endl;
    
    for (const auto& segment : hw.rampSegement) {

        Node n; 
        for (const auto& rseg : hw.rampSegement) { 
            //get the merge segment that pairs with the onramp and store it in a map 
            if(rseg.type == "onramp") { 
                for(const auto& mseg : hw.mergeSegments) { 
                    n = rseg.nodes.back(); 
                    if (mseg.nodes.front().id == n.id) { 
                        hw.RMMap[n.id] = mseg; 
                    } 
                } 
            } 
            //get the merge segment that pairs with the offramp and store it in a map 
            if(rseg.type == "offramp") { 
                for(const auto& mseg : hw.mergeSegments) { 
                    n = rseg.nodes.front(); 
                    if (mseg.nodes.back().id == n.id) { 
                        hw.MRMap[n.id] = mseg; 
                    } 
                } 
            }

        }
    }
    result = map_to_string(hw.RMMap);
    std::cout << result << std::endl;
    result = map_to_string(hw.MRMap);
    std::cout << result << std::endl;


}

class loadMap {
 //call with the array of roads>? 
};
using json =nlohmann::json;
int main() {
    /*
    sf::RenderWindow window(sf::VideoMode(800, 600), "SFML Polygon Example");

    // 2. Define a convex polygon (e.g., a pentagon)
    sf::ConvexShape polygon;
    polygon.setPointCount(5); // Define number of vertices

    // 3. Define the coordinates of each vertex
    polygon.setPoint(0, sf::Vector2f(400.f, 100.f));
    polygon.setPoint(1, sf::Vector2f(550.f, 250.f));
    polygon.setPoint(2, sf::Vector2f(500.f, 450.f));
    polygon.setPoint(3, sf::Vector2f(300.f, 450.f));
    polygon.setPoint(4, sf::Vector2f(250.f, 250.f));

    // 4. Style the polygon
    polygon.setFillColor(sf::Color::Green);
    polygon.setOutlineColor(sf::Color::White);
    polygon.setOutlineThickness(3.f);

    // Main application loop
    while (window.isOpen()) {
        sf::Event event;
        while (window.pollEvent(event)) {
            if (event.type == sf::Event::Closed)
                window.close();
        }

        window.clear();          // Clear previous frame
        window.draw(polygon);    // Draw the polygon
        window.display();        // Display the frame on screen
    }
*/

    
    std::ifstream file("roads.json");
    nlohmann::json j = nlohmann::json::parse(file); 


    RoadNetwork road;
    road = j.get<RoadNetwork>();


    /*
    std::vector<Segment> hwSegments;
    std::vector<Segment> mergeSegments;
    std::vector<Segment> rampSegement;
    std::map<std::string, Node>  MHWMap;
    std::map<int, Node>  RMMap;
    std::string          direction;
    */
    Highway hw;

    
    for (const auto& segment : road.segments) {
        std::cout << segment.id << "  " << segment.type << "  lanes=" << segment.lanes
                << (segment.role.empty() ? "" : "  role=" + segment.role) << "\n";
        if(segment.type == "highway") {
            hw.hwSegments.push_back(segment);
        }
        else if(segment.type == "onramp" || segment.type == "offramp") {
            hw.rampSegement.push_back(segment);
        }
        else if(segment.type == "merge") {
            hw.mergeSegments.push_back(segment);
        }
        else {
            std::cout << "segment type unknown";
        }
    }

    parseSegments(hw);




    return 0;
}

    
