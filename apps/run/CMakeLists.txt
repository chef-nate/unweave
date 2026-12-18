add_library(unweave_run STATIC run.cpp)
target_include_directories(unweave_run PUBLIC include)
target_link_libraries(unweave_run PUBLIC unweave_asset)
