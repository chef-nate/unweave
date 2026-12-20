add_library(unweave_dxbc STATIC container/dxbc.cpp)
target_include_directories(unweave_dxbc PUBLIC container)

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
target_include_directories(unweave_shader PUBLIC include PRIVATE dxc)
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
    target_link_libraries(shader_decode PRIVATE unweave_shader unweave_dxbc)
    if(TARGET LLVM AND LLVM_LINK_LLVM_DYLIB)
        target_link_libraries(shader_decode PRIVATE LLVM)
    else()
        target_link_libraries(shader_decode PRIVATE LLVMAsmParser LLVMBitWriter)
    endif()
endif()
