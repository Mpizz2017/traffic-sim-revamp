#pragma once
#include <string>

#include "RoadNetwork.hpp"

// Adds speed limits and traffic counts to a network. The files are optional:
// anything missing is reported in Network::warnings and left at its default.
void loadSpeedLimits(const std::string& path, Network& net);
void loadTraffic(const std::string& path, Network& net);
