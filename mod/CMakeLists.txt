cmake_minimum_required(VERSION 3.21)
if ("${CMAKE_SYSTEM_NAME}" STREQUAL "iOS" OR IOS)
    set(CMAKE_OSX_ARCHITECTURES "arm64")
else()
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64")
endif()
set(CMAKE_CXX_VISIBILITY_PRESET hidden)

if (NOT DEFINED ENV{GEODE_SDK})
    message(FATAL_ERROR "Unable to find Geode SDK! Please define GEODE_SDK environment variable to point to Geode")
else()
    message(STATUS "Found Geode: $ENV{GEODE_SDK}")
endif()

# The PC build uses Geode v6, whose headers need C++23; the phone build (Geode v5) uses C++20
file(READ "$ENV{GEODE_SDK}/VERSION" GEODE_SDK_VERSION)
string(STRIP "${GEODE_SDK_VERSION}" GEODE_SDK_VERSION)
if (GEODE_SDK_VERSION VERSION_GREATER_EQUAL 6.0.0)
    set(CMAKE_CXX_STANDARD 23)
else()
    set(CMAKE_CXX_STANDARD 20)
endif()
set(CMAKE_CXX_STANDARD_REQUIRED ON)

project(GDSkinStudio VERSION 1.4.0)

file(GLOB SOURCES CONFIGURE_DEPENDS src/*.cpp)
add_library(${PROJECT_NAME} SHARED ${SOURCES})

# stb_image / stb_image_write (public domain), vendored so the build needs no download
target_include_directories(${PROJECT_NAME} PRIVATE include)

add_subdirectory($ENV{GEODE_SDK} ${CMAKE_CURRENT_BINARY_DIR}/geode)

setup_geode_mod(${PROJECT_NAME})
