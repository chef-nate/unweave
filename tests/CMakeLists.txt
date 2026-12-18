add_executable(toolchain_smoke smoke.cpp)
add_test(NAME toolchain_smoke COMMAND toolchain_smoke)

if(TARGET unweave_asset)
    add_executable(asset_discovery integration/discovery.cpp)
    target_link_libraries(asset_discovery PRIVATE unweave_asset)
    add_test(NAME asset_inputs COMMAND asset_discovery inputs)
    add_test(NAME valorant_13_11 COMMAND asset_discovery cook)
    add_test(NAME ascent_scene COMMAND asset_discovery scene)
    set_tests_properties(valorant_13_11 ascent_scene PROPERTIES SKIP_RETURN_CODE 77)
endif()

if(TARGET unweave-dashboard)
    set(dashboard "${PROJECT_SOURCE_DIR}/apps/dashboard")
    add_executable(dashboard_checks dashboard.cpp "${dashboard}/dashboard.cpp"
        "${dashboard}/explorer.cpp" "${dashboard}/sample.cpp"
        "${dashboard}/summary.cpp" "${dashboard}/view.cpp")
    target_include_directories(dashboard_checks PRIVATE "${dashboard}")
    target_link_libraries(dashboard_checks PRIVATE ftxui::component)
    add_test(NAME dashboard_controls COMMAND dashboard_checks)
endif()
