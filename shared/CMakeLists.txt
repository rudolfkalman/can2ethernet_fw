add_library(c2e_protocols STATIC
    protocols.c
    pingpong.c
)

target_include_directories(c2e_protocols
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}
)

target_compile_features(c2e_protocols PUBLIC c_std_11)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(c2e_protocols PRIVATE
        -Wall -Wextra -Wpedantic
    )
endif()
