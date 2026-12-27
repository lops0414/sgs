cmake_minimum_required(VERSION 3.20)
project(sgs_engine VERSION 1.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

add_library(sgs_core STATIC
    src/engine.cpp
    src/engine_cards.cpp
    src/engine_skills.cpp
    src/standard_pack.cpp
    src/expansion_helpers.cpp
    src/expansion_pack.cpp
    src/ai.cpp
    src/replay.cpp
)
target_include_directories(sgs_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_features(sgs_core PUBLIC cxx_std_20)

if(MSVC)
    target_compile_options(sgs_core PRIVATE /W4 /WX /permissive- /utf-8 /EHsc)
    target_compile_definitions(sgs_core PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
else()
    target_compile_options(sgs_core PRIVATE -Wall -Wextra -Werror)
endif()

if(EMSCRIPTEN)
    # ------------------------------------------------------------------
    # WASM target: embind bridge, ES6 module output into web/
    # ------------------------------------------------------------------
    add_executable(sgs_wasm src/wasm_bridge.cpp)
    target_link_libraries(sgs_wasm PRIVATE sgs_core)
    set_target_properties(sgs_wasm PROPERTIES
        SUFFIX ".js"
        RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/web"
        OUTPUT_NAME "sgs_wasm"
    )
    target_compile_options(sgs_wasm PRIVATE -Wall -Wextra -Werror)
    target_link_options(sgs_wasm PRIVATE
        --bind
        -sMODULARIZE=1
        -sEXPORT_ES6=1
        -sALLOW_MEMORY_GROWTH=1
        -sEXPORT_NAME=createSgsModule
        -sENVIRONMENT=web
        --no-entry
        -sFILESYSTEM=0
    )
else()
    # ------------------------------------------------------------------
    # Native target: console game + --selftest
    # ------------------------------------------------------------------
    add_executable(sgs_cli src/main_cli.cpp)
    target_link_libraries(sgs_cli PRIVATE sgs_core)
    if(MSVC)
        target_compile_options(sgs_cli PRIVATE /W4 /WX /permissive- /utf-8 /EHsc)
        target_compile_definitions(sgs_cli PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    else()
        target_compile_options(sgs_cli PRIVATE -Wall -Wextra -Werror)
    endif()
endif()
