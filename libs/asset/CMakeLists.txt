find_program(DOTNET dotnet REQUIRED)
set(bridge "${PROJECT_SOURCE_DIR}/libs/cue4parse-bridge")
set(assembly Unweave.Cue4ParseBridge)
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
        --output "${output}"
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}"
    DEPENDS "${bridge}/${assembly}.csproj" "${bridge}/packages.lock.json" "${bridge}/Bridge.cs"
            "${bridge}/Read.cs" "${bridge}/Lighting.cs" "${bridge}/Level.cs" "${bridge}/Placement.cs" "${bridge}/Material.cs" "${bridge}/Texture.cs" "${bridge}/Collision.cs" "${bridge}/Shaders.cs" "${bridge}/Mesh.cs"
            "${PROJECT_SOURCE_DIR}/global.json" VERBATIM)
add_custom_target(cue4parse_bridge DEPENDS "${output}/${assembly}.dll" "${output}/${assembly}.runtimeconfig.json")

add_library(unweave_asset STATIC src/asset.cpp src/host.cpp src/lighting.cpp src/shaders.cpp src/material.cpp src/texture.cpp src/mesh.cpp)
add_dependencies(unweave_asset cue4parse_bridge)
target_include_directories(unweave_asset PUBLIC include PRIVATE "${host}")
target_compile_definitions(unweave_asset PRIVATE NETHOST_USE_AS_STATIC UNWEAVE_BRIDGE_DIR="${output}")
target_link_libraries(unweave_asset PRIVATE
    "${host}/${CMAKE_STATIC_LIBRARY_PREFIX}nethost${CMAKE_STATIC_LIBRARY_SUFFIX}" ${CMAKE_DL_LIBS})
