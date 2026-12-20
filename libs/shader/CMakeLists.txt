add_library(unweave_dxbc STATIC container/dxbc.cpp)
target_compile_features(unweave_dxbc PUBLIC cxx_std_23)
target_sources(unweave_dxbc PUBLIC FILE_SET HEADERS BASE_DIRS container FILES container/dxbc.hpp)

if(NOT UNWEAVE_BUILD_SHADER)
    return()
endif()

# LLVMConfig probes C headers for optional system libraries.
enable_language(C)
find_package(LLVM CONFIG REQUIRED)
if(NOT LLVM_VERSION_MAJOR EQUAL 23)
    message(FATAL_ERROR "Shader analysis requires LLVM 23, found ${LLVM_PACKAGE_VERSION}")
endif()

add_library(unweave_shader STATIC src/analyse.cpp src/metadata.cpp src/operations.cpp
    src/computation.cpp src/trace.cpp src/arrays.cpp src/memory.cpp src/control.cpp src/bindings.cpp src/storage.cpp)
target_compile_features(unweave_shader PUBLIC cxx_std_23)
target_sources(unweave_shader PUBLIC FILE_SET HEADERS BASE_DIRS include FILES
    include/unweave/shader.hpp include/unweave/computation.hpp)
target_include_directories(unweave_shader PRIVATE dxc batch)
# Only batch clients need the split import/inspection API and borrowed DXBC views.
add_library(unweave_shader_batch INTERFACE)
target_sources(unweave_shader_batch INTERFACE FILE_SET HEADERS BASE_DIRS batch FILES batch/executable.hpp)
target_link_libraries(unweave_shader_batch INTERFACE unweave_shader unweave_dxbc)
target_include_directories(unweave_shader SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
target_link_libraries(unweave_shader PRIVATE unweave_dxbc)
if(TARGET LLVM AND LLVM_LINK_LLVM_DYLIB)
    target_link_libraries(unweave_shader PRIVATE LLVM)
else()
    target_link_libraries(unweave_shader PRIVATE LLVMBitReader LLVMCore LLVMObject LLVMAnalysis)
endif()

# Build small, authored IR cases in memory using the same LLVM installation.
if(BUILD_TESTING)
    add_executable(shader_decode "${PROJECT_SOURCE_DIR}/tests/unit/shader.cpp"
        "${PROJECT_SOURCE_DIR}/tests/unit/trace.cpp")
    target_include_directories(shader_decode SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
    target_link_libraries(shader_decode PRIVATE unweave_shader_batch)
    if(TARGET LLVM AND LLVM_LINK_LLVM_DYLIB)
        target_link_libraries(shader_decode PRIVATE LLVM)
    else()
        target_link_libraries(shader_decode PRIVATE LLVMAsmParser LLVMBitWriter)
    endif()
endif()
