# The following lines of boilerplate have to be in your project's
# CMakeLists in this exact order for cmake to work correctly
cmake_minimum_required(VERSION 3.16)

# Add SensorLib as an extra component directory
set(EXTRA_COMPONENT_DIRS
    ${CMAKE_CURRENT_SOURCE_DIR}/components/ExternLib/SensorLib
)

# Exclude components that require missing git submodules
# (ESP-IDF installed via zip doesn't have submodules initialized)
set(EXCLUDE_COMPONENTS
    mqtt
    bt
    openthread
    ieee802154
    esp_coex
    cmock
    protobuf-c
)

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(ClockTemp)
