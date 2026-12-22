cmake_minimum_required(VERSION 3.16)
project(traffic_sim LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# Ubuntu: sudo apt install libsfml-dev nlohmann-json3-dev
find_package(SFML 2.6 COMPONENTS graphics REQUIRED)
find_package(nlohmann_json 3 REQUIRED)

add_executable(traffic_sim
  src/main/cpp/main.cpp
  src/main/cpp/MapLoader.cpp
  src/main/cpp/RoadNetwork.cpp
  src/main/cpp/RoadDetails.cpp
  src/main/cpp/Driver.cpp
  src/main/cpp/Simulation.cpp
  src/main/cpp/Renderer.cpp)
target_link_libraries(traffic_sim PRIVATE sfml-graphics nlohmann_json::nlohmann_json)
target_compile_options(traffic_sim PRIVATE -Wall -Wextra)

# The program opens its data files from the working directory, so keep current
# copies next to the binary.
add_custom_target(copy_data
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_SOURCE_DIR}/src/main/cpp/roads.json
          ${CMAKE_SOURCE_DIR}/src/main/cpp/speed_limits.json
          ${CMAKE_SOURCE_DIR}/src/main/cpp/traffic.json
          ${CMAKE_BINARY_DIR})
add_dependencies(traffic_sim copy_data)
