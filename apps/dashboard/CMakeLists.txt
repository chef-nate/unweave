include(FetchContent)
set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)
set(FTXUI_ENABLE_INSTALL OFF)
FetchContent_Declare(ftxui
    URL https://codeload.github.com/ArthurSonzogni/FTXUI/tar.gz/refs/tags/v6.1.9
    URL_HASH SHA256=45819c1e54914783d4a1ca5633885035d74146778a1f74e1213cdb7b76340e71
)
FetchContent_MakeAvailable(ftxui)

add_executable(unweave-dashboard main.cpp dashboard.cpp sample.cpp explorer.cpp view.cpp summary.cpp)
target_link_libraries(unweave-dashboard PRIVATE ftxui::component)
if(MSVC)
    target_compile_options(unweave-dashboard PRIVATE /utf-8)
endif()
