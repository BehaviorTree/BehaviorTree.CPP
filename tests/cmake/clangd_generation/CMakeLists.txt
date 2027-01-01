cmake_minimum_required(VERSION 3.16.3)

project(btcpp_clangd_generation LANGUAGES C CXX)

# Use a disposable checkout so the test cannot modify a contributor's .clangd.
set(test_source "${CMAKE_CURRENT_BINARY_DIR}/source")
file(COPY
    "${BTCPP_SOURCE_DIR}/CMakeLists.txt"
    "${BTCPP_SOURCE_DIR}/3rdparty"
    "${BTCPP_SOURCE_DIR}/cmake"
    "${BTCPP_SOURCE_DIR}/include"
    "${BTCPP_SOURCE_DIR}/src"
    DESTINATION "${test_source}"
)
set(clangd_file "${test_source}/.clangd")
set(custom_config "# Custom clangd configuration\n")
file(WRITE "${clangd_file}" "${custom_config}")

set(BUILD_TESTING OFF)
set(BTCPP_BUILD_TOOLS OFF)
set(BTCPP_EXAMPLES OFF)
set(BTCPP_GROOT_INTERFACE OFF)
set(BTCPP_SQLITE_LOGGING OFF)
set(CMAKE_DISABLE_FIND_PACKAGE_ament_cmake TRUE)
add_subdirectory("${test_source}" behaviortree_cpp)

file(READ "${clangd_file}" configured_content)
if(NOT configured_content STREQUAL custom_config)
    message(FATAL_ERROR "Default configuration changed the existing .clangd")
endif()
