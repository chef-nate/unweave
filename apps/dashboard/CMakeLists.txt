include(FetchContent)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(FTXUI_ENABLE_INSTALL OFF)
FetchContent_Declare(ftxui
    URL https://codeload.github.com/ArthurSonzogni/FTXUI/tar.gz/refs/tags/v6.1.9
    URL_HASH SHA256=45819c1e54914783d4a1ca5633885035d74146778a1f74e1213cdb7b76340e71
)
FetchContent_MakeAvailable(ftxui)

add_library(unweave_dashboard STATIC
    src/explorer.cpp
    src/live.cpp
    src/input/editor.cpp
    src/input/picker.cpp
    src/input/keyboard.cpp
    src/input/mouse.cpp
    src/input/navigation.cpp
    src/panels/diagnostics.cpp
    src/panels/dialog.cpp
    src/panels/filters.cpp
    src/panels/footer.cpp
    src/panels/issues.cpp
    src/panels/sidebar.cpp
    src/panels/summary.cpp
    src/state.cpp
    src/view.cpp
    src/widgets/charts.cpp
)
target_compile_features(unweave_dashboard PUBLIC cxx_std_23)
target_sources(unweave_dashboard PUBLIC FILE_SET HEADERS BASE_DIRS include FILES
    include/dashboard/dashboard.hpp include/dashboard/data.hpp include/dashboard/explorer.hpp
    include/dashboard/layout.hpp include/dashboard/live.hpp include/dashboard/state.hpp
    include/dashboard/view.hpp)
target_include_directories(unweave_dashboard PRIVATE src)
target_link_libraries(unweave_dashboard PUBLIC ftxui::component unweave_run)
if(MSVC)
    target_compile_options(unweave_dashboard PUBLIC /utf-8)
endif()

add_executable(unweave-dashboard src/main.cpp)
target_link_libraries(unweave-dashboard PRIVATE unweave_dashboard)
