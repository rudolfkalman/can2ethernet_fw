cmake_minimum_required(VERSION 3.16)

project(can2ethernet_pc_protocols VERSION 1.0.0 LANGUAGES C)

add_subdirectory(
    "${CMAKE_CURRENT_LIST_DIR}/../shared"
    "${CMAKE_CURRENT_BINARY_DIR}/shared"
)

add_executable(c2e_pingpong
    src/pingpong_main.c
)

target_link_libraries(c2e_pingpong PRIVATE c2e_protocols)

add_executable(c2e_control
    src/control_main.c
)

target_link_libraries(c2e_control PRIVATE c2e_protocols)

target_compile_features(c2e_pingpong PRIVATE c_std_11)
target_compile_features(c2e_control PRIVATE c_std_11)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(c2e_pingpong PRIVATE
        -Wall -Wextra -Wpedantic
    )
    target_compile_options(c2e_control PRIVATE
        -Wall -Wextra -Wpedantic
    )
endif()
