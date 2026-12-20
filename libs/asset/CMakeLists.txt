find_program(DOTNET dotnet REQUIRED)
set(bridge "${PROJECT_SOURCE_DIR}/libs/cue4parse-bridge")
set(assembly Unweave.Cue4ParseBridge)
include(FetchContent)
find_package(Git REQUIRED)
find_package(TBB CONFIG REQUIRED COMPONENTS tbb)
set(UNWEAVE_CUE4PARSE_URL "https://codeload.github.com/FabianFG/CUE4Parse/tar.gz/f2add6564b4b0b0a2e94bec24cdcee25d5281b9c" CACHE STRING "Pinned CUE4Parse archive or local copy")
set(patch "${bridge}/reader.patch")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${patch}")
file(SHA256 "${patch}" revision)
string(SUBSTRING "${revision}" 0 12 revision)
FetchContent_Declare(cue4parse
    URL "${UNWEAVE_CUE4PARSE_URL}"
    URL_HASH SHA256=880c84a303a67847104c3a9355218a2cb2873af50865e0339c300759e089c918
    SOURCE_DIR "${CMAKE_BINARY_DIR}/_deps/cue4parse-${revision}"
    SOURCE_SUBDIR CUE4Parse
    PATCH_COMMAND "${GIT_EXECUTABLE}" apply "${patch}")
FetchContent_MakeAvailable(cue4parse)
execute_process(COMMAND "${DOTNET}" msbuild "${bridge}" -getProperty:NetCoreTargetingPackRoot,NETCoreSdkRuntimeIdentifier
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE sdk COMMAND_ERROR_IS_FATAL ANY)
string(JSON packs GET "${sdk}" Properties NetCoreTargetingPackRoot)
string(JSON rid GET "${sdk}" Properties NETCoreSdkRuntimeIdentifier)
file(GLOB hosts LIST_DIRECTORIES true "${packs}/Microsoft.NETCore.App.Host.${rid}/10.0.*/runtimes/${rid}/native")
if(NOT hosts)
    message(FATAL_ERROR "Install the .NET 10 host pack for ${rid} under ${packs}")
endif()
list(SORT hosts COMPARE NATURAL ORDER DESCENDING)
list(GET hosts 0 host)

set(output "${CMAKE_CURRENT_BINARY_DIR}/bridge/$<CONFIG>")
add_custom_command(OUTPUT "${output}/${assembly}.dll" "${output}/${assembly}.runtimeconfig.json"
    COMMAND "${DOTNET}" build "${bridge}" --configuration "$<IF:$<CONFIG:Debug>,Debug,Release>"
        --output "${output}" "-p:Cue4ParseRoot=${cue4parse_SOURCE_DIR}" -p:CUE4PARSE_SKIP_NATIVE=true
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    DEPENDS "${patch}" "${bridge}/${assembly}.csproj" "${bridge}/packages.lock.json" "${bridge}/Bridge.cs"
            "${bridge}/Read.cs" "${bridge}/Lighting.cs" "${bridge}/Level.cs" "${bridge}/Placement.cs" "${bridge}/Material.cs" "${bridge}/Texture.cs" "${bridge}/Collision.cs" "${bridge}/Shaders.cs" "${bridge}/Mesh.cs"
            "${PROJECT_SOURCE_DIR}/global.json" VERBATIM)
add_custom_target(cue4parse_bridge DEPENDS "${output}/${assembly}.dll" "${output}/${assembly}.runtimeconfig.json")

add_library(unweave_asset STATIC src/asset.cpp src/host.cpp src/lighting.cpp src/shaders.cpp src/material.cpp src/texture.cpp src/mesh.cpp)
add_dependencies(unweave_asset cue4parse_bridge)
target_compile_features(unweave_asset PUBLIC cxx_std_23)
target_sources(unweave_asset PUBLIC FILE_SET HEADERS BASE_DIRS include FILES
    include/unweave/asset.hpp include/unweave/shader_resources.hpp)
target_include_directories(unweave_asset PRIVATE "${host}")
target_compile_definitions(unweave_asset PRIVATE NETHOST_USE_AS_STATIC UNWEAVE_BRIDGE_DIR="${output}")
target_link_libraries(unweave_asset PRIVATE TBB::tbb unweave_dxbc
    "${host}/${CMAKE_STATIC_LIBRARY_PREFIX}nethost${CMAKE_STATIC_LIBRARY_SUFFIX}" ${CMAKE_DL_LIBS})
