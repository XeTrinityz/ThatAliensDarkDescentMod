cmake_minimum_required(VERSION 3.28)

set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

project(ThatAliensDarkDescentMod VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The kit sits in external/xtkit unless XTKIT_DIR says where else, as a cache entry or in the environment.
set(XTKIT_DEFAULT "${CMAKE_CURRENT_SOURCE_DIR}/external/xtkit")
if(DEFINED ENV{XTKIT_DIR})
    file(TO_CMAKE_PATH "$ENV{XTKIT_DIR}" XTKIT_DEFAULT)
endif()
set(XTKIT_DIR "${XTKIT_DEFAULT}" CACHE PATH "The xtkit checkout the mod builds on.")
if(NOT EXISTS "${XTKIT_DIR}/CMakeLists.txt")
    message(FATAL_ERROR "xtkit isn't at ${XTKIT_DIR}. Set XTKIT_DIR.")
endif()
add_subdirectory("${XTKIT_DIR}" xtkit)

file(GLOB_RECURSE MOD_SOURCES CONFIGURE_DEPENDS src/*.cpp src/*.h)

add_library(ThatAliensDarkDescentMod MODULE ${MOD_SOURCES})
set_target_properties(ThatAliensDarkDescentMod PROPERTIES SUFFIX ".asi")
target_include_directories(ThatAliensDarkDescentMod PRIVATE src)
target_compile_definitions(ThatAliensDarkDescentMod PRIVATE MOD_VERSION="${PROJECT_VERSION}")
# Release keeps a PDB for reading crash reports. It is never shipped.
target_compile_options(ThatAliensDarkDescentMod PRIVATE /W4 /WX /permissive- /utf-8 /MP $<$<CONFIG:Release>:/Zi>)
target_link_options(ThatAliensDarkDescentMod PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF>)
target_link_libraries(ThatAliensDarkDescentMod PRIVATE xtkit::xtkit)
xtkit_unreal(ThatAliensDarkDescentMod ENGINE 4.27 LAYOUT game/layout.h)

# The dev preset turns this on. A release build never has the loader.
option(MOD_HOTLOAD "Build ThatAliensDarkDescentModDev.asi, which reloads the mod in a running game" OFF)
if(MOD_HOTLOAD)
    xtkit_hotload(ThatAliensDarkDescentMod)
    xtkit_shots(ThatAliensDarkDescentMod)
endif()
