cmake_minimum_required(VERSION 3.16)
project(edm_panel C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

option(EDM_PANEL_ENABLE_SANITIZERS "Enable ASan/UBSan in Debug builds" ON)

# ---------------------------------------------------------------------------
# Check that lvgl/ has been cloned
# ---------------------------------------------------------------------------
if(NOT EXISTS "${CMAKE_SOURCE_DIR}/lvgl/lvgl.h")
    message(FATAL_ERROR
        "\n"
        "Missing lvgl/ directory. Clone LVGL first:\n"
        "  cd ${CMAKE_SOURCE_DIR}\n"
        "  git clone --branch v9.2.2 --depth 1 https://github.com/lvgl/lvgl.git\n"
    )
endif()

# lv_conf.h lives in edm_panel/ (one level above lvgl/), which is where
# LVGL's default include path (../../lv_conf.h) resolves to.  Nothing to
# copy — the layout is correct out of the box.

# ---------------------------------------------------------------------------
# SDL2
# ---------------------------------------------------------------------------
find_package(SDL2 REQUIRED)

# ---------------------------------------------------------------------------
# macOS: Remove problematic ARM SIMD assembly files before LVGL build
# ---------------------------------------------------------------------------
# On macOS ARM64, the NEON and Helium .S assembly files cause compilation
# errors. Remove them before LVGL's CMakeLists processes the sources.
# The software renderer C code provides sufficient performance anyway.
if(APPLE)
    file(GLOB_RECURSE ASM_NEON_FILES "${CMAKE_SOURCE_DIR}/lvgl/src/draw/sw/blend/neon/*.S")
    file(GLOB_RECURSE ASM_HELIUM_FILES "${CMAKE_SOURCE_DIR}/lvgl/src/draw/sw/blend/helium/*.S")
    
    if(ASM_NEON_FILES)
        file(REMOVE ${ASM_NEON_FILES})
        message(STATUS "Removed ${CMAKE_SOURCE_DIR}/lvgl/src/draw/sw/blend/neon/*.S files for macOS build")
    endif()
    if(ASM_HELIUM_FILES)
        file(REMOVE ${ASM_HELIUM_FILES})
        message(STATUS "Removed ${CMAKE_SOURCE_DIR}/lvgl/src/draw/sw/blend/helium/*.S files for macOS build")
    endif()
endif()

# ---------------------------------------------------------------------------
# LVGL (add as subdirectory after SDL2 is found so the driver is compiled in)
# ---------------------------------------------------------------------------
add_subdirectory(lvgl)

# lv_conf_internal.h uses #include "lv_conf.h" (simple form) which requires
# the directory containing lv_conf.h to be on the compiler search path.
# CMAKE_SOURCE_DIR is edm_panel_OSX/, where lv_conf.h lives.
target_include_directories(lvgl PUBLIC ${CMAKE_SOURCE_DIR})

# Add SDL2 include directories to LVGL so SDL driver compiles
target_include_directories(lvgl PUBLIC ${SDL2_INCLUDE_DIRS})
target_link_libraries(lvgl PUBLIC ${SDL2_LIBRARIES})

# ---------------------------------------------------------------------------
# Application
# ---------------------------------------------------------------------------
add_executable(edm_panel
    main.c
    edm_serial.c
    edm_ui.c
)

target_include_directories(edm_panel PRIVATE
    ${CMAKE_SOURCE_DIR}           # picks up edm_protocol.h, edm_serial.h, edm_ui.h
    ${SDL2_INCLUDE_DIRS}
)

target_link_libraries(edm_panel PRIVATE
    lvgl                          # LVGL + SDL2 driver
    ${SDL2_LIBRARIES}
    pthread
    m
)

target_compile_options(edm_panel PRIVATE
    -Wall
    -Wextra
    -Wno-unused-parameter
    $<$<CONFIG:Debug>:-O0>
    $<$<CONFIG:Debug>:-g3>
    $<$<CONFIG:Release>:-O2>
)

if(EDM_PANEL_ENABLE_SANITIZERS AND CMAKE_C_COMPILER_ID MATCHES "AppleClang|Clang")
    target_compile_options(lvgl PRIVATE
        $<$<CONFIG:Debug>:-fno-omit-frame-pointer>
        $<$<CONFIG:Debug>:-fsanitize=address,undefined>
    )
    target_link_options(lvgl PRIVATE
        $<$<CONFIG:Debug>:-fsanitize=address,undefined>
    )

    target_compile_options(edm_panel PRIVATE
        $<$<CONFIG:Debug>:-fno-omit-frame-pointer>
        $<$<CONFIG:Debug>:-fsanitize=address,undefined>
    )
    target_link_options(edm_panel PRIVATE
        $<$<CONFIG:Debug>:-fsanitize=address,undefined>
    )
endif()

if(CMAKE_GENERATOR STREQUAL "Xcode")
    set_target_properties(edm_panel PROPERTIES
        XCODE_GENERATE_SCHEME TRUE
        XCODE_SCHEME_ARGUMENTS "--serial /dev/null"
        XCODE_SCHEME_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        XCODE_SCHEME_ADDRESS_SANITIZER YES
        XCODE_SCHEME_ADDRESS_SANITIZER_USE_AFTER_RETURN YES
        XCODE_SCHEME_UNDEFINED_BEHAVIOUR_SANITIZER YES
    )
endif()

# ---------------------------------------------------------------------------
# Install  (optional — copy binary to /usr/local/bin on the Pi)
# ---------------------------------------------------------------------------
install(TARGETS edm_panel DESTINATION bin)
