cmake_minimum_required(VERSION 3.24)

project(Unweave
    VERSION 0.1.0
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

include(CTest)
option(UNWEAVE_BUILD_ASSET "Build asset extraction and the managed bridge" ON)
option(UNWEAVE_BUILD_SHADER "Build standalone DXIL analysis" ON)
if(UNWEAVE_BUILD_ASSET OR UNWEAVE_BUILD_SHADER)
    add_subdirectory(libs/shader)
endif()
if(UNWEAVE_BUILD_SHADER)
    add_subdirectory(apps/shader)
endif()
if(UNWEAVE_BUILD_ASSET)
    add_subdirectory(libs/asset)
    add_subdirectory(apps/run)
    add_subdirectory(apps/extract)
endif()

option(UNWEAVE_BUILD_DASHBOARD "Build the interactive dashboard" ${UNWEAVE_BUILD_ASSET})
if(UNWEAVE_BUILD_DASHBOARD)
    if(NOT UNWEAVE_BUILD_ASSET)
        message(FATAL_ERROR "The dashboard requires UNWEAVE_BUILD_ASSET")
    endif()
    add_subdirectory(apps/dashboard)
endif()

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
