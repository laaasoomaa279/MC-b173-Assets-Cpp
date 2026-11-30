cmake_minimum_required(VERSION 3.21)
project(MC-b173-Assets-Cpp LANGUAGES C CXX)

add_library(mc_b173_assets STATIC
    src/common.cpp
    src/inflate.cpp
    src/zip.cpp
    src/png.cpp
    src/fx_liquids.cpp
    src/fx_items.cpp
    src/font.cpp
    src/lang.cpp
    src/sound_bank.cpp
    src/ogg.cpp
    src/api_archive_img.cpp
    src/api_text_fx.cpp
    src/api_audio.cpp
    src/ogg/ogg_demux.cpp
    src/ogg/vorbis_codebook.cpp
    src/ogg/vorbis_setup.cpp
    src/ogg/vorbis_dsp.cpp
    src/ogg/vorbis_floor_res.cpp
    src/ogg/vorbis_decode.cpp
)

set_target_properties(mc_b173_assets PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)

target_compile_features(mc_b173_assets PUBLIC cxx_std_20)

target_include_directories(mc_b173_assets
    PUBLIC  ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if(MSVC)
    target_compile_options(mc_b173_assets PRIVATE /W4 /permissive-)
else()
    target_compile_options(mc_b173_assets PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(PROJECT_IS_TOP_LEVEL)
    enable_testing()

    # Pure C11 compile check of include/assets.h
    add_library(test_c_abi OBJECT tests/test_c_abi.c)
    set_target_properties(test_c_abi PROPERTIES
        C_STANDARD 11
        C_STANDARD_REQUIRED ON
        C_EXTENSIONS OFF
    )
    target_include_directories(test_c_abi PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    if(MSVC)
        target_compile_options(test_c_abi PRIVATE /W4)
    else()
        target_compile_options(test_c_abi PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    add_executable(test_core tests/test_core.cpp $<TARGET_OBJECTS:test_c_abi>)
    set_target_properties(test_core PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    target_link_libraries(test_core PRIVATE mc_b173_assets)
    target_include_directories(test_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    if(MSVC)
        target_compile_options(test_core PRIVATE /W4 /permissive-)
    else()
        target_compile_options(test_core PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    add_executable(test_audio tests/test_audio.cpp)
    set_target_properties(test_audio PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    target_link_libraries(test_audio PRIVATE mc_b173_assets)
    target_include_directories(test_audio PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    if(MSVC)
        target_compile_options(test_audio PRIVATE /W4 /permissive-)
    else()
        target_compile_options(test_audio PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    add_executable(test_inspect tests/test_inspect.cpp)
    set_target_properties(test_inspect PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
    target_link_libraries(test_inspect PRIVATE mc_b173_assets)
    target_include_directories(test_inspect PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    if(MSVC)
        target_compile_options(test_inspect PRIVATE /W4 /permissive-)
    else()
        target_compile_options(test_inspect PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    add_test(NAME test_core COMMAND test_core)
    add_test(NAME test_audio COMMAND test_audio)
    add_test(NAME test_inspect COMMAND test_inspect)
endif()
