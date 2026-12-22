cmake_minimum_required(VERSION 3.15)

string(ASCII 27 Esc)
set(ColorReset  "${Esc}[m")
set(ColorYellow "${Esc}[33m")
set(ColorGreen  "${Esc}[32m")
set(ColorRed    "${Esc}[31m")

project(x16emu LANGUAGES C CXX)

# --- Options (Replacements for Env Vars) ---
option(ENABLE_LTO "Enable Link Time Optimization" ON)

# Turning this off builds only the unit tests, which link no emulator core and so
# need neither SDL nor a ROM. Chiefly for CI and for working on the tests.
option(BUILD_EMULATOR "Build the x16emu executable and makecart" ON)

# --- Configuration & Standards ---
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Native DirectX 12 renderer for the emulator output. The checked-in DXBC
# headers keep ordinary builds independent of fxc/D3DCompiler at runtime.
set(ENABLE_DX12 "AUTO" CACHE STRING "Build the native DirectX 12 renderer (ON/OFF/AUTO)")
set_property(CACHE ENABLE_DX12 PROPERTY STRINGS ON OFF AUTO)
if(NOT ENABLE_DX12 STREQUAL "ON" AND NOT ENABLE_DX12 STREQUAL "OFF" AND
   NOT ENABLE_DX12 STREQUAL "AUTO")
    message(FATAL_ERROR "[x16] ENABLE_DX12 must be ON, OFF, or AUTO (got '${ENABLE_DX12}').")
endif()

set(USE_DX12 FALSE)
if(ENABLE_DX12 STREQUAL "ON")
    if(NOT WIN32 OR NOT MSVC)
        message(FATAL_ERROR "[x16] ENABLE_DX12=ON requires Windows with MSVC.")
    endif()
    set(USE_DX12 TRUE)
elseif(ENABLE_DX12 STREQUAL "AUTO")
    if(WIN32 AND MSVC)
        set(USE_DX12 TRUE)
        message(STATUS "[x16] Native DirectX 12 renderer enabled (auto).")
    else()
        message(STATUS "[x16] Native DirectX 12 renderer disabled: requires Windows with MSVC.")
    endif()
else()
    message(STATUS "[x16] Native DirectX 12 renderer explicitly disabled.")
endif()

if(ENABLE_LTO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT lto_supported OUTPUT lto_error)
    if(lto_supported)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
    else()
        message(STATUS "[x16] LTO not supported: ${lto_error}")
    endif()
endif()

# Common compiler warnings/flags
if(MSVC)
    # /W3 = production-level warnings, /WX = warnings as errors
    # Suppress common harmless warnings from the codebase:
    #   C4244: conversion with possible loss of data (e.g., int to uint8_t)
    #   C4267: conversion from size_t to smaller type
    #   C4018: signed/unsigned mismatch in comparison
    #   C4996: deprecated POSIX function names (unlink, etc.)
    #   C4334: result of 32-bit shift implicitly converted to 64 bits
    #   C4098: void function returning a value
    #   C4305: truncation from double to float
    add_compile_options(/W3 /WX /wd4244 /wd4267 /wd4018 /wd4996 /wd4334 /wd4098 /wd4305)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    add_compile_options(-Wall -Werror)
endif()

set(GIT_REV_HEADER_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(GIT_REV_HEADER "${GIT_REV_HEADER_DIR}/git_rev.h")
file(MAKE_DIRECTORY ${GIT_REV_HEADER_DIR})

find_package(Git)

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/GetGitRevision.cmake.in"
    "${CMAKE_CURRENT_BINARY_DIR}/GetGitRevision.cmake"
    @ONLY
)

# Create a custom target that runs EVERY build
add_custom_target(
    update_git_rev
    ALL # Ensures this runs by default
    COMMAND ${CMAKE_COMMAND}
        -DCMAKE_SOURCE_DIR=${CMAKE_SOURCE_DIR}
        -DOUTPUT_FILE=${GIT_REV_HEADER}
        -P ${CMAKE_CURRENT_BINARY_DIR}/GetGitRevision.cmake
    BYPRODUCTS ${GIT_REV_HEADER}
    COMMENT "Checking Git revision..."
)

# --- Dependencies ---
# The unit tests link no emulator core, so a tests-only build (-DBUILD_EMULATOR=OFF)
# has no use for SDL or zlib and should not be blocked by their absence -- that is
# what lets the tests run on a bare machine and keeps them honestly independent of
# any one display backend. The exceptions are the tests whose sources reach SDL's
# headers through glue.h (code_map and timing_speed); those are skipped when SDL
# is absent rather than failing the build.
if(EMSCRIPTEN)
    # Emscripten: SDL2 is a built-in port, not a package we search for.
    # We create a "Dummy" target that passes the compiler flags (-s USE_SDL=2)
    # to any target that links against it.
    add_library(SDL2::SDL2 INTERFACE IMPORTED)
    target_compile_options(SDL2::SDL2 INTERFACE "SHELL:-s USE_SDL=2")
    target_link_options(SDL2::SDL2 INTERFACE "SHELL:-s USE_SDL=2")

    set(SDL2_FOUND TRUE)

    # Emscripten ZLIB (Built-in port)
    add_library(ZLIB::ZLIB INTERFACE IMPORTED)
    target_compile_options(ZLIB::ZLIB INTERFACE "SHELL:-s USE_ZLIB=1")
    target_link_options(ZLIB::ZLIB INTERFACE "SHELL:-s USE_ZLIB=1")

    set(ZLIB_FOUND TRUE)
else()
    if(BUILD_EMULATOR)
        find_package(SDL2 REQUIRED)
        find_package(ZLIB REQUIRED)
    else()
        find_package(SDL2 QUIET)
        find_package(ZLIB QUIET)
    endif()
    find_package(cJSON CONFIG QUIET)
endif()

find_package(Python3 COMPONENTS Interpreter REQUIRED)
find_package(PkgConfig QUIET)

# Dear ImGui debugger
#
# An in-process debugger UI in its own window: memory, disassembly, CPU, VERA,
# source, breakpoints, symbols and call stack. Opt in at runtime with -imgui.
# AUTO builds it when the vendored sources are present, which they are in-tree;
# OFF drops the third-party C++ from the build for anyone who does not want it.

set(ENABLE_IMGUI "AUTO" CACHE STRING "Build the Dear ImGui debugger UI (ON/OFF/AUTO)")
set_property(CACHE ENABLE_IMGUI PROPERTY STRINGS ON OFF AUTO)

set(USE_IMGUI FALSE)
# imgui_impl_sdlrenderer2 needs SDL_RenderGeometry(), added in SDL 2.0.17. Some
# distributions still ship older SDL2 (Raspbian bullseye, Debian oldstable), so
# AUTO has to check rather than assume. find_package sets SDL2_VERSION in config
# mode; fall back to pkg-config, and treat "unknown" as too old rather than
# assume the best -- an unbuildable configuration is worse than a missing panel.
set(IMGUI_MIN_SDL_VERSION 2.0.17)
set(IMGUI_SDL_VERSION "${SDL2_VERSION}")
if(NOT IMGUI_SDL_VERSION AND PKG_CONFIG_FOUND)
    pkg_check_modules(IMGUI_PC_SDL2 QUIET sdl2)
    set(IMGUI_SDL_VERSION "${IMGUI_PC_SDL2_VERSION}")
endif()

if(ENABLE_IMGUI STREQUAL "OFF")
    message(STATUS "[x16] ImGui debugger explicitly disabled.")
elseif(EMSCRIPTEN)
    # SDL2's emscripten backend is single-window -- it renders to the one HTML
    # canvas -- so the second SDL_CreateWindow the debugger needs cannot
    # succeed. Forced off rather than left to fail at runtime, which also keeps
    # ~70k lines of dead C++ out of the .wasm download.
    if(ENABLE_IMGUI STREQUAL "ON")
        message(FATAL_ERROR "[x16] ENABLE_IMGUI=ON is not supported under Emscripten (single-window backend).")
    endif()
    message(STATUS "[x16] ImGui debugger disabled: unsupported under Emscripten.")
elseif(NOT IMGUI_SDL_VERSION OR IMGUI_SDL_VERSION VERSION_LESS IMGUI_MIN_SDL_VERSION)
    if(ENABLE_IMGUI STREQUAL "ON")
        message(FATAL_ERROR "[x16] ENABLE_IMGUI=ON needs SDL ${IMGUI_MIN_SDL_VERSION} or newer, found '${IMGUI_SDL_VERSION}'.")
    endif()
    message(STATUS "[x16] ImGui debugger disabled: SDL '${IMGUI_SDL_VERSION}' is older than ${IMGUI_MIN_SDL_VERSION} (SDL_RenderGeometry).")
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/extern/imgui/imgui.cpp")
    set(USE_IMGUI TRUE)
    message(STATUS "[x16] ImGui debugger enabled (SDL ${IMGUI_SDL_VERSION}).")
elseif(ENABLE_IMGUI STREQUAL "ON")
    message(FATAL_ERROR "[x16] ENABLE_IMGUI=ON but src/extern/imgui is missing.")
else()
    message(STATUS "[x16] Vendored ImGui not found; building without the debugger UI.")
endif()

# Debug Adapter Protocol server
#
# Speaks DAP over a TCP socket so an editor can drive the emulator's debugger.
# Needs cJSON. AUTO builds it when cJSON is present and quietly leaves it out
# when it is not, so a checkout without the dependency still builds an emulator
# -- just one that rejects -dap. ON makes a missing cJSON an error instead.

set(ENABLE_DAP "AUTO" CACHE STRING "Enable the Debug Adapter Protocol server (ON/OFF/AUTO)")
set_property(CACHE ENABLE_DAP PROPERTY STRINGS ON OFF AUTO)

set(USE_DAP FALSE)
if(ENABLE_DAP STREQUAL "OFF")
    message(STATUS "[x16] DAP server explicitly disabled.")
elseif(TARGET cjson OR TARGET cjson::cjson OR cJSON_FOUND)
    set(USE_DAP TRUE)
elseif(ENABLE_DAP STREQUAL "ON")
    message(FATAL_ERROR "[x16] ENABLE_DAP=ON but cJSON was not found.")
else()
    message(STATUS "[x16] cJSON not found; building without the DAP server.")
endif()

# Fluidsynth

set(ENABLE_FLUIDSYNTH "AUTO" CACHE STRING "Enable FluidSynth MIDI support (ON/OFF/AUTO)")
set_property(CACHE ENABLE_FLUIDSYNTH PROPERTY STRINGS ON OFF AUTO)

set(USE_FLUIDSYNTH FALSE)

if(ENABLE_FLUIDSYNTH STREQUAL "OFF")
    message(STATUS "[x16] FluidSynth support explicitly disabled.")
elseif(EMSCRIPTEN)
    if (ENABLE_FLUIDSYNTH STREQUAL "ON")
        message(FATAL_ERROR "[x16] FluidSynth cannot be enabled for wasm builds.")
    elseif (ENABLE_FLUIDSYNTH STREQUAL "AUTO")
        message(STATUS "[x16] FluidSynth disabled for wasm builds.")
    endif()
else()
    # Try pkg-config first, then fall back to find_package (for vcpkg/MSVC)
    if(PKG_CONFIG_FOUND)
        if(ENABLE_FLUIDSYNTH STREQUAL "ON")
            pkg_check_modules(FLUIDSYNTH REQUIRED IMPORTED_TARGET fluidsynth>=2.0)
            set(USE_FLUIDSYNTH TRUE)
            message(STATUS "[x16] FluidSynth found and enabled.")
        else() 
            pkg_check_modules(FLUIDSYNTH IMPORTED_TARGET fluidsynth>=2.0)
            if(FLUIDSYNTH_FOUND)
                set(USE_FLUIDSYNTH TRUE)
                message(STATUS "[x16] FluidSynth found and enabled (auto).")
            else()
                message(WARNING "[x16] FluidSynth not found. MIDI support disabled (auto).")
            endif()
        endif()
    else()
        # Fallback: try find_package (works with vcpkg and system installs)
        find_package(FluidSynth CONFIG QUIET)
        if(FluidSynth_FOUND OR FLUIDSYNTH_FOUND)
            set(USE_FLUIDSYNTH TRUE)
            message(STATUS "[x16] FluidSynth found via find_package and enabled.")
        elseif(ENABLE_FLUIDSYNTH STREQUAL "ON")
            message(FATAL_ERROR "FluidSynth requested (ON), but neither pkg-config nor find_package found it.")
        else()
            message(WARNING "[x16] pkg-config missing and find_package didn't find FluidSynth. MIDI support disabled.")
        endif()
    endif()
endif()

# Trace Logging

set(ENABLE_TRACE "AUTO" CACHE STRING "Enable trace logging support (ON/OFF/AUTO)")
set_property(CACHE ENABLE_TRACE PROPERTY STRINGS ON OFF AUTO)

set(USE_TRACE FALSE)

if(ENABLE_TRACE STREQUAL "OFF")
    message(STATUS "[x16] Trace support explicitly disabled.")
elseif(EMSCRIPTEN)
    if (ENABLE_TRACE STREQUAL "ON")
        message(FATAL_ERROR "[x16] Trace cannot be enabled for wasm builds.")
    elseif (ENABLE_TRACE STREQUAL "AUTO")
        message(STATUS "[x16] Trace disabled for wasm builds.")
    endif()
else()
    if(ENABLE_TRACE STREQUAL "ON")
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/rom_lst.h" AND
        EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/rom_labels.h")
            set(USE_TRACE ON)
            message(STATUS "[x16] Trace enabled and headers found (rom_lst.h, rom_labels.h).")
        else()
            message(FATAL_ERROR "[x16] Trace enabled but headers (rom_lst.h, rom_labels.h) not found.")
        endif()
    else()
        if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/rom_lst.h" AND
        EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/rom_labels.h")
            set(USE_TRACE ON)
            message(STATUS "[x16] Trace enabled (auto) and headers found (rom_lst.h, rom_labels.h).")
        else()
            message(STATUS "[x16] Trace disabled (auto). Headers (rom_lst.h, rom_labels.h) not found.")
        endif()
    endif()
endif()

# --- Code Generation (Python Script) ---
# This replaces the 'cpu/tables.h' rule in the Makefile
set(TABLE_GEN_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/src/cpu/buildtables.py")
set(TABLE_OUTPUT_H "${CMAKE_CURRENT_SOURCE_DIR}/src/cpu/tables.h")
set(MNEMONIC_OUTPUT_H "${CMAKE_CURRENT_SOURCE_DIR}/src/cpu/mnemonics.h")

add_custom_command(
    OUTPUT ${TABLE_OUTPUT_H} ${MNEMONIC_OUTPUT_H}
    COMMAND "${Python3_EXECUTABLE}" "${TABLE_GEN_SCRIPT}"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/src/cpu"
    DEPENDS "${TABLE_GEN_SCRIPT}" "${CMAKE_CURRENT_SOURCE_DIR}/src/cpu/6502.opcodes"
    DEPENDS "${TABLE_GEN_SCRIPT}" "${CMAKE_CURRENT_SOURCE_DIR}/src/cpu/65c02.opcodes"
    DEPENDS "${TABLE_GEN_SCRIPT}" "${CMAKE_CURRENT_SOURCE_DIR}/src/cpu/65c816.opcodes"
    COMMENT "Generating CPU tables..."
)
# Create a target so the main executable can depend on it
add_custom_target(gen_cpu_tables DEPENDS ${TABLE_OUTPUT_H})

# --- Sources ---
set(X16_SOURCES
    src/cpu/fake6502.c
    src/memory.c
    src/io_trace.c
    src/vera_decode.c
    src/perf_budget.c
    src/perf_hist.c
    src/host_prof.c
    src/profile_capture.c
    src/profile_report.c
    src/profile_session.c
    src/profile_cct.c
    src/rom_syms.c
    src/waterfall.c
    src/input_script.c
    src/keytype.c
    src/vera_bandwidth.c
    src/disasm.c
    src/video.c
    src/sprite_trace.c
    src/i2c.c
    src/smc.c
    src/rtc.c
    src/via.c
    src/serial.c
    src/ieee.c
    src/vera_spi.c
    src/audio.c
    src/audio_decode.c
    src/vera_pcm.c
    src/vera_psg.c
    src/sdcard.c
    src/sdcard_fat.c
    src/main.c
    src/export_paths.c
    src/host_write_path.c
    src/host_regular_file.c
    src/mem_hash.c
    src/profile_run.c
    src/debugger.c
    src/dbg_info.c
    src/dbg_cond.c
    src/dbg_expr.c
    src/dbg_log.c
    src/dbg_machine.c
    src/logpoint.c
    src/dbg_load.c
    src/source_view.c
    src/insn_info.c
    src/code_map.c
    src/debug_core.c
    src/call_stack.c
    src/c_frames.c
    src/c_frames_host.c
    src/c_locals.c
    src/c_locals_host.c
    src/mem_search.c
    src/cpu/irq_ctx.c
    src/javascript_interface.c
    src/input_log.c
    src/input_log_host.c
    src/keyframes.c
    src/keyframes_host.c
    src/joystick.c
    src/render_backend.c
    src/render_sdl.c
    src/rendertext.c
    src/keyboard.c
    src/icon.c
    src/timing.c
    src/savestate.c
    src/audio_events.c
    src/state_slots.c
    src/hostkey.c
    src/wav_recorder.c
    src/testbench.c
    src/files.c
    src/cartridge.c
    src/iso_8859_15.c
    src/ymglue.cpp
    src/midi.c
    src/extern/ymfm/src/ymfm_opm.cpp
)

if(USE_DX12)
    list(APPEND X16_SOURCES src/render_dx12.cpp)
endif()

if(USE_IMGUI)
    # Vendored Dear ImGui (docking branch) + the SDL2 / SDLRenderer2 backends,
    # kept in their own list so the project's strict warnings can be relaxed
    # for just these files: ImGui does not build clean under /W3 /WX or
    # -Wall -Werror, and it is not ours to fix. The debug_ui sources are
    # deliberately NOT in this list -- see the warning settings below.
    set(IMGUI_SOURCES
        src/extern/imgui/imgui.cpp
        src/extern/imgui/imgui_draw.cpp
        src/extern/imgui/imgui_tables.cpp
        src/extern/imgui/imgui_widgets.cpp
        src/extern/imgui/imgui_demo.cpp
        src/extern/imgui/backends/imgui_impl_sdl2.cpp
        src/extern/imgui/backends/imgui_impl_sdlrenderer2.cpp
    )

    # The DirectX 12 renderer backend, for drawing the debugger window on the
    # emulator's native DX12 device. Locally patched to use the checked-in
    # DXBC in imgui_impl_dx12_{vs,ps}.h instead of calling D3DCompile(), so no
    # build or run of this emulator needs a shader compiler. Still vendored, so
    # it inherits the warning suppression below.
    if(USE_DX12)
        list(APPEND IMGUI_SOURCES src/extern/imgui/backends/imgui_impl_dx12.cpp)
    endif()

    # The debug_ui module: a C-callable core plus self-registering panels.
    # Adding a panel means dropping a file under src/debug_ui/panels/ and
    # listing it here.
    set(DEBUG_UI_SOURCES
        src/debug_ui/debug_ui.cpp
        src/debug_ui/debug_ui_panels.cpp
        src/debug_ui/debug_ui_settings.cpp
        src/debug_ui/io_reg_info.cpp
        src/debug_ui/debug_ui_image.cpp
        src/debug_ui/panels/memory_panel.cpp
        src/debug_ui/panels/disasm_panel.cpp
        src/debug_ui/panels/cpu_panel.cpp
        src/debug_ui/panels/vera_panel.cpp
        src/debug_ui/panels/sprite_multiplex_tab.cpp
        src/debug_ui/panels/source_panel.cpp
        src/debug_ui/panels/breakpoints_panel.cpp
        src/debug_ui/panels/symbols_panel.cpp
        src/debug_ui/panels/callstack_panel.cpp
        src/debug_ui/panels/history_panel.cpp
        src/debug_ui/panels/log_panel.cpp
        src/debug_ui/panels/psg_panel.cpp
        src/debug_ui/panels/fm_panel.cpp
        src/debug_ui/panels/pcm_panel.cpp
        src/debug_ui/panels/io_panel.cpp
        src/debug_ui/panels/perf_panel.cpp
        src/debug_ui/panels/profile_panel.cpp
        src/debug_ui/source_folders.cpp
        src/debug_ui/debug_info_page.cpp
        src/debug_ui/export_page.cpp
        src/debug_ui/file_dialog.cpp
        src/debug_ui/profile_files.cpp
        src/debug_ui/panels/waterfall_view.cpp
        src/debug_ui/panels/flame_view.cpp
        src/debug_ui/panels/callers_view.cpp
    )

    if(USE_DX12)
        list(APPEND DEBUG_UI_SOURCES src/debug_ui/debug_ui_dx12.cpp)
    endif()

    list(APPEND X16_SOURCES ${IMGUI_SOURCES} ${DEBUG_UI_SOURCES})
endif()

if(WIN32)
    list(APPEND X16_SOURCES src/video_win32.c)
endif()

if(USE_DAP)
    list(APPEND X16_SOURCES src/debug_server.c src/dap_refresh.c src/mcp_server.c src/mcp_http.c src/screen_text.c)
endif()

# --- Main Executable Target ---
# Guarded so a tests-only build skips the emulator and its SDL dependency. The
# body is left un-indented deliberately: CMake ignores whitespace, and
# re-indenting ~150 lines would bury the one-line change in noise.
if(BUILD_EMULATOR)

# A save state means something only to the build that wrote it, so it records
# x16_source_id: a hash of every source and header, regenerated whenever one of
# them changes. A rebuild that recompiles only some files still gets a new ID,
# which a date and time compiled into savestate.c alone would not. savestate.c
# adds the configuration and compiler.
file(GLOB_RECURSE X16_ID_INPUTS CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.c ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.h ${CMAKE_CURRENT_SOURCE_DIR}/src/*.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.inc ${CMAKE_CURRENT_SOURCE_DIR}/src/*.opcodes
    ${CMAKE_CURRENT_SOURCE_DIR}/src/*.py)
# The build's own description too: compiler flags are set here.
list(APPEND X16_ID_INPUTS ${CMAKE_CURRENT_SOURCE_DIR}/CMakeLists.txt
                          ${CMAKE_CURRENT_SOURCE_DIR}/CMakePresets.json)
set(X16_ID_LIST "${CMAKE_CURRENT_BINARY_DIR}/source_id_inputs.txt")
file(WRITE ${X16_ID_LIST} "${X16_ID_INPUTS}")
set(X16_SOURCE_ID "${GIT_REV_HEADER_DIR}/source_id.c")
add_custom_command(
    OUTPUT ${X16_SOURCE_ID}
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -DLIST_FILE=${X16_ID_LIST}
        -DOUTPUT_FILE=${X16_SOURCE_ID}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/SourceId.cmake
    DEPENDS ${X16_ID_INPUTS} ${CMAKE_CURRENT_SOURCE_DIR}/SourceId.cmake
    COMMENT "Hashing the emulator's sources for the save-state build ID..."
)

add_executable(x16emu ${X16_SOURCES} ${X16_SOURCE_ID})
target_compile_definitions(x16emu PRIVATE X16_BUILD_CONFIG="$<CONFIG>")

# Ensure the Python script runs before compiling x16emu
add_dependencies(x16emu gen_cpu_tables)

# Add git revision header
add_dependencies(x16emu update_git_rev)

# Includes
target_include_directories(x16emu PRIVATE
    src
    src/extern/include
    src/extern/ymfm/src
    ${GIT_REV_HEADER_DIR}
)

if(USE_IMGUI)
    target_include_directories(x16emu PRIVATE
        src/extern/imgui
        src/extern/imgui/backends
        src/extern/imgui_club
        src/debug_ui
    )
    target_compile_definitions(x16emu PRIVATE HAS_IMGUI)
    # Vendored ImGui does not build clean under this project's warning level,
    # and it is not ours to fix -- so warnings are silenced for those files
    # only. The debug_ui sources ARE ours and are held to the same standard as
    # the rest of the tree; suppressing them too would have hidden real defects
    # in the code most likely to contain them.
    if(MSVC)
        set_source_files_properties(${IMGUI_SOURCES} PROPERTIES COMPILE_OPTIONS "/w")
    else()
        set_source_files_properties(${IMGUI_SOURCES} PROPERTIES COMPILE_OPTIONS "-w")
    endif()
endif()

if(USE_TRACE)
    target_compile_definitions(x16emu PRIVATE TRACE)
endif()

if(USE_DX12)
    target_compile_definitions(x16emu PRIVATE HAS_DX12)
endif()

# Linking
target_link_libraries(x16emu PRIVATE
    SDL2::SDL2
    ZLIB::ZLIB
)

if(TARGET SDL2::SDL2main)
    target_link_libraries(x16emu PRIVATE SDL2::SDL2main)
endif()

if(USE_DAP)
    target_compile_definitions(x16emu PRIVATE HAS_DAP)
    if(TARGET cjson::cjson)
        target_link_libraries(x16emu PRIVATE cjson::cjson)
    else()
        target_link_libraries(x16emu PRIVATE cjson)
    endif()
    if(WIN32)
        target_link_libraries(x16emu PRIVATE ws2_32)
    endif()
endif()

if(USE_FLUIDSYNTH)
    add_compile_definitions(HAS_FLUIDSYNTH)
    if(TARGET PkgConfig::FLUIDSYNTH)
        target_link_libraries(x16emu PRIVATE PkgConfig::FLUIDSYNTH)
    elseif(TARGET FluidSynth::libfluidsynth)
        target_link_libraries(x16emu PRIVATE FluidSynth::libfluidsynth)
    elseif(FLUIDSYNTH_LIBRARIES)
        target_link_libraries(x16emu PRIVATE ${FLUIDSYNTH_LIBRARIES})
        target_include_directories(x16emu PRIVATE ${FLUIDSYNTH_INCLUDE_DIRS})
    endif()
endif()

# Windows Specifics
if(WIN32)
    # MinGW Linker flags
    if(MINGW)
        target_link_options(x16emu PRIVATE
            -static-libstdc++
            -static-libgcc
            -Wl,--subsystem,console
        )
    endif()
    if(MSVC)
        target_link_options(x16emu PRIVATE /SUBSYSTEM:CONSOLE)
    endif()
    # comdlg32: the debugger's "open a file" dialog (src/debug_ui/file_dialog.cpp).
    target_link_libraries(x16emu PRIVATE dwmapi comdlg32)
    if(USE_DX12)
        target_link_libraries(x16emu PRIVATE d3d12 dxgi dxguid)
    endif()
endif()

# macOS Specifics
if(APPLE)

    find_library(COREAUDIO CoreAudio REQUIRED)
    find_library(AUDIOTOOLBOX AudioToolbox REQUIRED)
    find_library(FORCEFEEDBACK ForceFeedback REQUIRED)
    find_library(COREVIDEO CoreVideo REQUIRED)
    find_library(COCOA Cocoa REQUIRED)
    find_library(CARBON Carbon REQUIRED)
    find_library(IOKIT IOKit REQUIRED)
    find_library(ICONV iconv REQUIRED)
    find_library(QUARTZCORE QuartzCore REQUIRED)
    find_library(METAL Metal REQUIRED)
    find_library(COREHAPTICS CoreHaptics REQUIRED)
    find_library(GAMECONTROLLER GameController REQUIRED)

    target_link_libraries(x16emu PRIVATE
        ${COREAUDIO} ${AUDIOTOOLBOX} ${FORCEFEEDBACK}
        ${COREVIDEO} ${COCOA} ${CARBON} ${IOKIT} ${ICONV}
        ${QUARTZCORE} ${METAL} ${COREHAPTICS} ${GAMECONTROLLER}
    )
endif()

# Linux/Default Specifics
if(UNIX AND NOT APPLE AND NOT EMSCRIPTEN)
    target_link_libraries(x16emu PRIVATE dl pthread m)
endif()

# Emscripten
if(EMSCRIPTEN)
    set_target_properties(x16emu PROPERTIES SUFFIX ".html")
    target_link_options(x16emu PRIVATE
        --shell-file ${CMAKE_CURRENT_SOURCE_DIR}/webassembly/x16emu-template.html
        --preload-file ${CMAKE_CURRENT_SOURCE_DIR}/build/rom.bin
        "SHELL:-s TOTAL_MEMORY=32MB"
        "SHELL:-s ASSERTIONS=1"
        "SHELL:-s DISABLE_DEPRECATED_FIND_EVENT_TARGET_BEHAVIOR=1"
        "SHELL:-s EXPORTED_FUNCTIONS=['_j2c_reset','_j2c_paste','_j2c_start_audio','_main']"
        "SHELL:-s EXPORTED_RUNTIME_METHODS=['ccall','cwrap']"
        "SHELL:-s USE_ZLIB=1"
        "SHELL:-s EXIT_RUNTIME=1"
    )
endif()

# --- Secondary Target: Makecart ---
add_executable(makecart
    src/makecart.c
    src/files.c
    src/cartridge.c
    src/makecart_javascript_interface.c
)

add_dependencies(makecart update_git_rev)

# Makecart dependencies
target_include_directories(makecart PRIVATE
    src
    src/extern/include
    ${GIT_REV_HEADER_DIR}
)
target_link_libraries(makecart PRIVATE
    ZLIB::ZLIB
    SDL2::SDL2
)

if(TARGET SDL2::SDL2main)
    target_link_libraries(makecart PRIVATE SDL2::SDL2main)
endif()

if(EMSCRIPTEN)
    set_target_properties(makecart PROPERTIES SUFFIX ".html")
    target_link_options(makecart PRIVATE "SHELL:-s USE_ZLIB=1")
endif()

endif() # BUILD_EMULATOR

# --- Optional: unit tests ---
# Every test is off by default so none of them affect the normal `x16emu` build.
# -DBUILD_TESTS=ON turns the lot on at once, which is what CI does; the per-test
# options remain for building a single one while working on it. Each test stubs
# out whatever it needs from the emulator core, so none of them link x16emu, and
# none of them need a ROM.
#
# Emscripten is excluded throughout: the output there is .js/.wasm, which ctest
# cannot execute as a plain binary.
option(BUILD_TESTS "Build every unit test" OFF)

# add_test() only writes a CTestTestfile when testing is enabled, so this has to
# come before the x16_add_test() calls below.
if(NOT EMSCRIPTEN)
    enable_testing()
endif()

# Everything x16_add_test() registers hangs off this, so CI can build the whole
# suite by name without naming each test -- and without a bare --build, which
# would drag in the emulator and duplicate what the platform jobs already report.
# Without it, "adding a test is one line" would be false: the workflow would be
# a second place to remember, and forgetting it leaves ctest running executables
# that were never compiled.
add_custom_target(unit_tests)

# x16_add_test(<name> SOURCES <src>... [NEEDS_SDL] [NEEDS_CPU_TABLES])
#
# Declares the per-test BUILD_<NAME>_TEST option, builds tests/<name>_test from
# SOURCES, and registers it with ctest. Adding a test is therefore one line in
# one place, which matters when many tests land in parallel: a shared block per
# test would make this file a standing merge conflict.
#
# NEEDS_SDL marks a test whose sources reach SDL's headers (via glue.h). Those
# are skipped rather than failing the build when SDL is absent, so the tests that
# genuinely stand alone still run on a machine without it.
function(x16_add_test name)
    cmake_parse_arguments(T "NEEDS_SDL;NEEDS_CPU_TABLES" "" "SOURCES;DRIVER" ${ARGN})

    string(TOUPPER "${name}" name_uc)
    option(BUILD_${name_uc}_TEST "Build the ${name} unit test" OFF)

    if(EMSCRIPTEN)
        return()
    endif()
    if(NOT BUILD_TESTS AND NOT BUILD_${name_uc}_TEST)
        return()
    endif()
    if(T_NEEDS_SDL AND NOT SDL2_FOUND)
        message(STATUS "SDL2 not found: skipping ${name} test")
        return()
    endif()

    add_executable(${name}_test ${T_SOURCES})
    target_include_directories(${name}_test PRIVATE src)
    # Tests define their own main(void); SDL's Windows header would rename it.
    target_compile_definitions(${name}_test PRIVATE SDL_MAIN_HANDLED)
    if(T_NEEDS_SDL)
        target_include_directories(${name}_test PRIVATE ${SDL2_INCLUDE_DIRS})
    endif()
    if(T_NEEDS_CPU_TABLES)
        add_dependencies(${name}_test gen_cpu_tables)
    endif()
    add_dependencies(unit_tests ${name}_test)
    # DRIVER: a command that runs the executable, which it is passed last.
    add_test(NAME ${name} COMMAND ${T_DRIVER} $<TARGET_FILE:${name}_test>)
endfunction()

# dbg_info.c has no dependency on the emulator core, so this links it on its own.
x16_add_test(dbg_info
    SOURCES tests/test_dbg_info.c src/dbg_info.c src/host_regular_file.c)

# The save-state chunk writer and reader are header-only.
x16_add_test(savestate
    SOURCES tests/test_savestate.c)

# vera_psg.c depends on nothing outside itself, so its chunk loads alone.
x16_add_test(psg_state
    SOURCES tests/test_psg_state.c src/vera_psg.c)

x16_add_test(pcm_state
    SOURCES tests/test_pcm_state.c src/vera_pcm.c)

# code_map.c leans on only disasm(), dbg_info and two core symbols, so the test
# supplies its own memory and register file rather than linking the emulator
# core. disasm.c still includes SDL headers, and the generated cpu/mnemonics.h.
x16_add_test(code_map NEEDS_SDL NEEDS_CPU_TABLES
    SOURCES tests/test_code_map.c src/code_map.c src/disasm.c src/dbg_info.c src/host_regular_file.c)

# debug_core.c reaches for only the register file, the bank registers and a debug
# memory read, so the test supplies its own and links no emulator core.
x16_add_test(debug_core
    SOURCES tests/test_debug_core.c src/debug_core.c)

# The speed arithmetic in timing.c depends only on the machine's configured
# clock, so the test supplies the few emulator globals it touches.
x16_add_test(timing_speed NEEDS_SDL
    SOURCES tests/test_timing_speed.c src/timing.c src/host_prof.c)

# irq_ctx.c is pure bookkeeping with no dependencies, so the test links it alone.
x16_add_test(irq_ctx
    SOURCES tests/test_irq_ctx.c src/cpu/irq_ctx.c)

# Expressions read the machine through callbacks, so they link alone.
x16_add_test(dbg_expr
    SOURCES tests/test_dbg_expr.c src/dbg_expr.c)

# Log messages format through the same callbacks, so they link alone as well.
x16_add_test(dbg_log
    SOURCES tests/test_dbg_log.c src/dbg_log.c src/dbg_expr.c)

# The unwinder reads memory through a callback, so it links alone too.
x16_add_test(call_stack
    SOURCES tests/test_call_stack.c src/call_stack.c)

# Reads the machine through callbacks, so it links alone.
x16_add_test(c_frames
    SOURCES tests/test_c_frames.c src/c_frames.c)

# The clock, machine hash and devices are hooks, so it links alone.
x16_add_test(input_log
    SOURCES tests/test_input_log.c src/input_log.c)

# The machine state comes through a hook, so it links alone.
x16_add_test(keyframes
    SOURCES tests/test_keyframes.c src/keyframes.c)

# Takes everything as arguments, so it links alone.
x16_add_test(c_locals
    SOURCES tests/test_c_locals.c src/c_locals.c)

# The search reads memory through a callback, so it links alone too.
x16_add_test(mem_search
    SOURCES tests/test_mem_search.c src/mem_search.c)

# dbg_load.c reports loads to dbg_info and source_view, so the test links those
# two alongside it. dbg_info.c has no dependency on the emulator core either.
x16_add_test(dbg_load
    SOURCES tests/test_dbg_load.c src/dbg_load.c src/dbg_info.c src/source_view.c src/host_regular_file.c)

# Source folders: add, remove, forget cached misses, find a file in a tree.
x16_add_test(source_view
    SOURCES tests/test_source_view.c tests/support/harness.c src/source_view.c src/host_regular_file.c)

# vera_pcm.c includes only its own header and libc, so the test links it alone.
x16_add_test(vera_pcm
    SOURCES tests/test_vera_pcm.c tests/support/harness.c src/vera_pcm.c)

# io_trace.c is deliberately free of emulator dependencies -- memory.c calls it,
# and memory.c is linked into tests that pair it with fake devices -- so the
# test links it alone, with no CPU, no memory and no SDL.
x16_add_test(io_trace
    SOURCES tests/test_io_trace.c tests/support/harness.c src/io_trace.c)

# What an attached editor has yet to be told; no socket or core dependency.
x16_add_test(dap_refresh
    SOURCES tests/test_dap_refresh.c tests/support/harness.c src/dap_refresh.c)

# vera_decode.c reads VRAM through a callback, so the test links it alone.
x16_add_test(vera_decode
    SOURCES tests/test_vera_decode.c tests/support/harness.c src/vera_decode.c)

# sprite_trace.c is fed scalars by video.c rather than reaching into it, which is
# what lets the multiplexing analysis -- generation lifetimes, effective versus
# phantom sprites, budget overrun, burst costing -- be driven directly here
# without standing up a VERA.
x16_add_test(sprite_trace
    SOURCES tests/test_sprite_trace.c tests/support/harness.c src/sprite_trace.c)

# perf_budget.c takes everything it knows about the machine as an argument, for
# exactly this reason: the cycle classification and the statistics on top of it
# can be driven directly, with no CPU to run, no video to raise a frame and no
# SDL to link.
x16_add_test(perf_budget
    SOURCES tests/test_perf_budget.c tests/support/harness.c src/perf_budget.c)

# Which HTTP requests the MCP server accepts, with no sockets involved.
x16_add_test(mcp_http
    SOURCES tests/test_mcp_http.c src/mcp_http.c)

# Reading a text layer back as text.
x16_add_test(screen_text
    SOURCES tests/test_screen_text.c src/screen_text.c)

# host_prof.c takes its clock as a function pointer, so a hand-advanced fake
# clock makes every expected number exact.
x16_add_test(host_prof
    SOURCES tests/test_host_prof.c tests/support/harness.c src/host_prof.c)

# Capture mode's state machine takes its recorders and clock as callbacks, and
# the report takes its symbols and coverage test as arguments, so both are
# driven directly: the report against the real perf_hist, fed by hand.
x16_add_test(profile_capture
    SOURCES tests/test_profile_capture.c tests/support/harness.c src/profile_capture.c)
x16_add_test(profile_report
    SOURCES tests/test_profile_report.c tests/support/harness.c src/profile_report.c
            src/perf_hist.c src/profile_cct.c src/waterfall.c)

# Scripted input resolves key names and delivers events through callbacks, so
# the parser and scheduler run with no SDL and no machine.
# The call tree is fed synthetic call/return/interrupt streams by a toy CPU.
x16_add_test(profile_cct
    SOURCES tests/test_profile_cct.c tests/support/harness.c src/profile_cct.c)

# ROM .sym parsing: which labels are kept, as which bank.
x16_add_test(rom_syms
    SOURCES tests/test_rom_syms.c tests/support/harness.c src/rom_syms.c)

# The waterfall's frames, worst list, aggregates and export walk, by hand.
x16_add_test(waterfall
    SOURCES tests/test_waterfall.c tests/support/harness.c src/waterfall.c)

# A saved profile run: written, read back, damaged, and from a newer writer.
x16_add_test(profile_run
    SOURCES tests/test_profile_run.c tests/support/harness.c src/profile_run.c src/profile_report.c
            src/perf_hist.c src/profile_cct.c src/waterfall.c)

x16_add_test(input_script
    SOURCES tests/test_input_script.c tests/support/harness.c src/input_script.c)

x16_add_test(keytype
    SOURCES tests/test_keytype.c tests/support/harness.c src/keytype.c)

# vera_bandwidth.c is the same shape as perf_budget.c and for the same reason:
# it takes a layer's mode as five scalars rather than video.c's property struct,
# so VERA's fetch arithmetic -- which is where every bandwidth figure comes from
# -- can be checked against the RTL's decode tables with nothing else standing.
x16_add_test(vera_bandwidth
    SOURCES tests/test_vera_bandwidth.c tests/support/harness.c src/vera_bandwidth.c)

# The FAT index parses untrusted binary data, so the test builds synthetic FAT16
# and FAT32 images and reads them back. It stubs the five file-access functions
# onto stdio rather than linking src/files.c, which would drag in SDL and zlib
# to test nothing extra: what is under test is the parser.
x16_add_test(sdcard_fat
    SOURCES tests/test_sdcard_fat.c tests/support/harness.c src/sdcard_fat.c)

# The SD card's SPI-mode protocol against the SD Physical Layer Simplified
# Specification, chapter 7.
x16_add_test(sdcard_spi NEEDS_SDL
    SOURCES tests/test_sdcard_spi.c tests/support/sdcard_fixture.c tests/support/harness.c
            src/sdcard.c src/sdcard_fat.c)

# VERA's SPI controller, with the SD card stubbed.
x16_add_test(vera_spi NEEDS_SDL
    SOURCES tests/test_vera_spi.c tests/support/harness.c src/vera_spi.c)

# Where screenshots, dumps and profile exports go: libc only.
x16_add_test(export_paths
    SOURCES tests/test_export_paths.c tests/support/harness.c src/export_paths.c)

# The host key's bookkeeping: no SDL, nothing else.
x16_add_test(hostkey
    SOURCES tests/test_hostkey.c tests/support/harness.c src/hostkey.c)

# The key codes a key's press and release queue for the SMC.
x16_add_test(keyboard_codes NEEDS_SDL
    SOURCES tests/test_keyboard_codes.c tests/support/harness.c src/keyboard.c)

# The sound chips' register decoding is pure.
x16_add_test(audio_decode
    SOURCES tests/test_audio_decode.c tests/support/harness.c src/audio_decode.c)
if(TARGET audio_decode_test AND NOT MSVC)
    target_link_libraries(audio_decode_test PRIVATE m)
endif()

# vera_psg.c likewise has no dependency beyond its own header and libc.
x16_add_test(vera_psg
    SOURCES tests/test_vera_psg.c tests/support/harness.c src/vera_psg.c)

# The real video.c, which is VERA plus the SDL host in one file. The fixture
# supplies the host half so the emulation half can be driven directly; the audio
# modules are linked for real because video.c routes $9F3B-$9F3D into them and
# they have no dependencies of their own. The renderer adapter is linked but
# never initialized by these tests, which do not open a window.
set(VERA_VIDEO_TEST_SOURCES
    src/video.c src/sprite_trace.c src/vera_bandwidth.c src/vera_pcm.c
    src/vera_psg.c src/vera_spi.c src/render_backend.c src/render_sdl.c src/host_prof.c
    src/export_paths.c src/hostkey.c src/input_log.c)

x16_add_test(vera_video NEEDS_SDL
    SOURCES tests/test_vera_video.c tests/support/video_fixture.c tests/support/harness.c
            ${VERA_VIDEO_TEST_SOURCES})

# Sprite multiplexing end to end: attributes rewritten part-way down a frame,
# measured through the real renderer rather than through the recorder's API.
x16_add_test(sprite_multiplex NEEDS_SDL
    SOURCES tests/test_sprite_multiplex.c tests/support/video_fixture.c tests/support/harness.c
            ${VERA_VIDEO_TEST_SOURCES})

if(TARGET sprite_multiplex_test)
    target_include_directories(sprite_multiplex_test PRIVATE src src/extern/include)
    if(TARGET SDL2::SDL2)
        target_link_libraries(sprite_multiplex_test PRIVATE SDL2::SDL2)
    endif()
    if(UNIX AND NOT APPLE)
        target_link_libraries(sprite_multiplex_test PRIVATE m)
    endif()
endif()

# video.c includes gif.h, which is vendored rather than sitting alongside it.
# It also calls SDL directly from its host half, so unlike the other NEEDS_SDL
# tests -- which only need the headers -- this one links the library too.
if(TARGET vera_video_test)
    target_include_directories(vera_video_test PRIVATE src/extern/include)
    if(TARGET SDL2::SDL2)
        target_link_libraries(vera_video_test PRIVATE SDL2::SDL2)
    endif()
    # video.c calls round(). The emulator picks libm up transitively from its
    # other dependencies; this target links fewer of them, so it asks directly.
    if(UNIX AND NOT APPLE)
        target_link_libraries(vera_video_test PRIVATE m)
    endif()
endif()

# The CPU core reaches outside itself for only six symbols, all supplied by the
# fixture, so this links the real instruction tables against a flat 64K memory
# and nothing else. irq_ctx.c comes along because fake6502.c reports interrupt
# entry and exit to it.
x16_add_test(cpu_smoke NEEDS_CPU_TABLES
    SOURCES tests/test_cpu_smoke.c tests/support/cpu_fixture.c tests/support/harness.c
            src/cpu/fake6502.c src/cpu/irq_ctx.c)

x16_add_test(cpu_loadstore NEEDS_CPU_TABLES
    SOURCES tests/test_cpu_loadstore.c tests/support/cpu_fixture.c tests/support/harness.c
            src/cpu/fake6502.c src/cpu/irq_ctx.c)

x16_add_test(cpu_adc_sbc NEEDS_CPU_TABLES
    SOURCES tests/test_cpu_adc_sbc.c tests/support/cpu_fixture.c tests/support/harness.c
            src/cpu/fake6502.c src/cpu/irq_ctx.c)

x16_add_test(cpu_decimal NEEDS_CPU_TABLES
    SOURCES tests/test_cpu_decimal.c tests/support/cpu_fixture.c tests/support/harness.c
            src/cpu/fake6502.c src/cpu/irq_ctx.c)

x16_add_test(cpu_steprun NEEDS_CPU_TABLES
    SOURCES tests/test_cpu_steprun.c tests/support/cpu_fixture.c tests/support/harness.c
            src/cpu/fake6502.c src/cpu/irq_ctx.c)

# Klaus Dormann's functional tests: a program that walks every opcode and
# checks its own results. The binaries are fetched, not committed, and the test
# reports skipped without them.
x16_add_test(klaus NEEDS_CPU_TABLES
    SOURCES tests/test_klaus.c tests/support/cpu_fixture.c tests/support/harness.c
            src/cpu/fake6502.c src/cpu/irq_ctx.c)

# SingleStepTests/ProcessorTests: every opcode, thousands of randomised states
# each. Fixtures are fetched by tests/fetch_pt.py and not committed.
x16_add_test(processor_tests NEEDS_CPU_TABLES
    SOURCES tests/test_processor_tests.c tests/support/cpu_fixture.c
            tests/support/harness.c src/cpu/fake6502.c src/cpu/irq_ctx.c)

# The same binary over the 65816 suites. One executable rather than three: the
# fixtures differ only in which cases they hold, and each case says which core
# to run it on. Registered separately so a failure names the mode.
if(TARGET processor_tests_test)
    add_test(NAME processor_tests_816_emu
             COMMAND processor_tests_test 816-emu)
    add_test(NAME processor_tests_816_native
             COMMAND processor_tests_test 816-native)
endif()

# These find their fixtures from the source root, at any build directory depth.
foreach(fixture_test klaus processor_tests processor_tests_816_emu processor_tests_816_native)
    if(TEST ${fixture_test})
        set_tests_properties(${fixture_test} PROPERTIES WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    endif()
endforeach()

# The generated opcode tables against the published 65C02 spec. ProcessorTests
# measures what the hardware does; this checks the tables still agree with the
# documentation, which is a different question and has disagreed once.
add_test(NAME opcode_spec
         COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/check_opcode_spec.py")

# The VERA tests cite Verilog by file and line, which only means anything
# against one revision -- the one the emulator reports itself to be. This fails
# if src/video.c and the RTL pin in tests/fetch_vera_rtl.py drift apart, so a
# version bump has to be a deliberate step that re-checks the citations.
add_test(NAME vera_version
         COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/check_vera_version.py")

# VERA's palette RAM is initialised from a memory file baked into the FPGA
# bitstream, so the default palette is hardware rather than a ROM convention.
# Skips when the RTL has not been fetched.
add_test(NAME vera_palette
         COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/check_vera_palette.py")

# Register banking: the same addresses carry different registers per DCSEL.
x16_add_test(vera_regbank NEEDS_SDL
    SOURCES tests/test_vera_regbank.c tests/support/video_fixture.c tests/support/harness.c
            ${VERA_VIDEO_TEST_SOURCES})

if(TARGET vera_regbank_test)
    target_include_directories(vera_regbank_test PRIVATE src/extern/include)
    if(TARGET SDL2::SDL2)
        target_link_libraries(vera_regbank_test PRIVATE SDL2::SDL2)
    endif()
    if(UNIX AND NOT APPLE)
        target_link_libraries(vera_regbank_test PRIVATE m)
    endif()
endif()

# FX and data ports against the RTL, in Icarus Verilog. Skipped without it.
x16_add_test(vera_fx_rtl NEEDS_SDL
    DRIVER "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tests/rtl_diff/run_fx.py"
    SOURCES tests/rtl_diff/replay_fx.c tests/support/video_fixture.c tests/support/harness.c
            ${VERA_VIDEO_TEST_SOURCES})

if(TARGET vera_fx_rtl_test)
    target_include_directories(vera_fx_rtl_test PRIVATE src/extern/include)
    if(TARGET SDL2::SDL2)
        target_link_libraries(vera_fx_rtl_test PRIVATE SDL2::SDL2)
    endif()
    if(UNIX AND NOT APPLE)
        target_link_libraries(vera_fx_rtl_test PRIVATE m)
    endif()
    set_tests_properties(vera_fx_rtl PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 900)
endif()

# The value half of the debugOn contract: a debug read must report what a real
# read would. The existing contract test drives recording fakes, so it can only
# check side effects; this links the real video.c.
x16_add_test(vera_debug_read NEEDS_SDL
    SOURCES tests/test_vera_debug_read.c tests/support/video_fixture.c tests/support/harness.c
            ${VERA_VIDEO_TEST_SOURCES})

if(TARGET vera_debug_read_test)
    target_include_directories(vera_debug_read_test PRIVATE src/extern/include)
    if(TARGET SDL2::SDL2)
        target_link_libraries(vera_debug_read_test PRIVATE SDL2::SDL2)
    endif()
    if(UNIX AND NOT APPLE)
        target_link_libraries(vera_debug_read_test PRIVATE m)
    endif()
endif()

# The interrupt latch and mask: which ISR bits a write can clear, and which
# IEN bits a write can store.
x16_add_test(vera_irq NEEDS_SDL
    SOURCES tests/test_vera_irq.c tests/support/video_fixture.c tests/support/harness.c
            ${VERA_VIDEO_TEST_SOURCES})

if(TARGET vera_irq_test)
    target_include_directories(vera_irq_test PRIVATE src/extern/include)
    if(TARGET SDL2::SDL2)
        target_link_libraries(vera_irq_test PRIVATE SDL2::SDL2)
    endif()
    if(UNIX AND NOT APPLE)
        target_link_libraries(vera_irq_test PRIVATE m)
    endif()
endif()

# The sound chips stepped up to an access within an instruction, then the rest.
x16_add_test(audio_catch_up NEEDS_SDL
    SOURCES tests/test_audio_catch_up.c tests/support/harness.c)

if(TARGET audio_catch_up_test)
    if(TARGET SDL2::SDL2)
        target_link_libraries(audio_catch_up_test PRIVATE SDL2::SDL2)
    endif()
endif()

# The output mix against the X16's line out.
x16_add_test(audio_mix NEEDS_SDL
    SOURCES tests/test_audio_mix.c tests/support/harness.c)

if(TARGET audio_mix_test)
    if(TARGET SDL2::SDL2)
        target_link_libraries(audio_mix_test PRIVATE SDL2::SDL2)
    endif()
    if(NOT MSVC)
        target_link_libraries(audio_mix_test PRIVATE m)
    endif()
endif()

# VERA stepped up to an access within an instruction, then the rest after it.
x16_add_test(vera_catch_up NEEDS_SDL
    SOURCES tests/test_vera_catch_up.c tests/support/video_fixture.c tests/support/harness.c
            ${VERA_VIDEO_TEST_SOURCES})

if(TARGET vera_catch_up_test)
    target_include_directories(vera_catch_up_test PRIVATE src/extern/include)
    if(TARGET SDL2::SDL2)
        target_link_libraries(vera_catch_up_test PRIVATE SDL2::SDL2)
    endif()
    if(UNIX AND NOT APPLE)
        target_link_libraries(vera_catch_up_test PRIVATE m)
    endif()
endif()

# What a reset leaves behind: derived state must not outlive the registers it
# was derived from.
x16_add_test(vera_reset NEEDS_SDL
    SOURCES tests/test_vera_reset.c tests/support/video_fixture.c tests/support/harness.c
            ${VERA_VIDEO_TEST_SOURCES})

if(TARGET vera_reset_test)
    target_include_directories(vera_reset_test PRIVATE src/extern/include)
    if(TARGET SDL2::SDL2)
        target_link_libraries(vera_reset_test PRIVATE SDL2::SDL2)
    endif()
    if(UNIX AND NOT APPLE)
        target_link_libraries(vera_reset_test PRIVATE m)
    endif()
endif()

# The layer registers, and the map and tile base addresses derived from them.
x16_add_test(vera_layer NEEDS_SDL
    SOURCES tests/test_vera_layer.c tests/support/video_fixture.c tests/support/harness.c
            ${VERA_VIDEO_TEST_SOURCES})

if(TARGET vera_layer_test)
    target_include_directories(vera_layer_test PRIVATE src/extern/include)
    if(TARGET SDL2::SDL2)
        target_link_libraries(vera_layer_test PRIVATE SDL2::SDL2)
    endif()
    if(UNIX AND NOT APPLE)
        target_link_libraries(vera_layer_test PRIVATE m)
    endif()
endif()

# Which row of a layer each display line shows: the vertical half of the tile
# address path.
x16_add_test(vera_layer_rows NEEDS_SDL
    SOURCES tests/test_vera_layer_rows.c tests/support/video_fixture.c tests/support/harness.c
            ${VERA_VIDEO_TEST_SOURCES})

if(TARGET vera_layer_rows_test)
    target_include_directories(vera_layer_rows_test PRIVATE src/extern/include)
    if(TARGET SDL2::SDL2)
        target_link_libraries(vera_layer_rows_test PRIVATE SDL2::SDL2)
    endif()
    if(UNIX AND NOT APPLE)
        target_link_libraries(vera_layer_rows_test PRIVATE m)
    endif()
endif()

# Accuracy vectors captured from released VERA bitstreams. The runner includes
# video.c directly to reach VRAM and the framebuffer.
set(VERA_ACCURACY_SOURCES ${VERA_VIDEO_TEST_SOURCES})
list(REMOVE_ITEM VERA_ACCURACY_SOURCES src/video.c)
x16_add_test(vera_accuracy NEEDS_SDL
    SOURCES tests/accuracy/vera_accuracy.c tests/support/video_fixture.c
            ${VERA_ACCURACY_SOURCES})

if(TARGET vera_accuracy_test)
    target_include_directories(vera_accuracy_test PRIVATE src/extern/include)
    target_compile_definitions(vera_accuracy_test PRIVATE
        VERA_VECTOR_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/accuracy/vera/49.0.6")
    if(TARGET SDL2::SDL2)
        target_link_libraries(vera_accuracy_test PRIVATE SDL2::SDL2)
    endif()
    if(UNIX AND NOT APPLE)
        target_link_libraries(vera_accuracy_test PRIVATE m)
    endif()
    set_tests_properties(vera_accuracy PROPERTIES TIMEOUT 900)
endif()

# Includes video.c to see the clocks each data port access takes.
x16_add_test(vera_port_bus NEEDS_SDL
    SOURCES tests/test_vera_port_bus.c tests/support/video_fixture.c tests/support/harness.c
            ${VERA_ACCURACY_SOURCES})

if(TARGET vera_port_bus_test)
    target_include_directories(vera_port_bus_test PRIVATE src/extern/include)
    if(TARGET SDL2::SDL2)
        target_link_libraries(vera_port_bus_test PRIVATE SDL2::SDL2)
    endif()
    if(UNIX AND NOT APPLE)
        target_link_libraries(vera_port_bus_test PRIVATE m)
    endif()
endif()

# YM2151 bus vectors from Nuked-OPM, a model derived from the die.
x16_add_test(ym_accuracy
    SOURCES tests/accuracy/ym_accuracy.c src/ymglue.cpp src/extern/ymfm/src/ymfm_opm.cpp)

if(TARGET ym_accuracy_test)
    target_include_directories(ym_accuracy_test PRIVATE src/extern/ymfm/src)
    target_compile_definitions(ym_accuracy_test PRIVATE
        YM_VECTOR_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/accuracy/ym2151/nuked-opm")
endif()

# The same vectors with timer A's LOAD latched as the oracle does, so the ones in
# HARDWARE_DIFFERS must match too.
x16_add_test(ym_oracle
    SOURCES tests/accuracy/ym_accuracy.c src/ymglue.cpp src/extern/ymfm/src/ymfm_opm.cpp)

if(TARGET ym_oracle_test)
    target_include_directories(ym_oracle_test PRIVATE src/extern/ymfm/src)
    target_compile_definitions(ym_oracle_test PRIVATE YM_ORACLE_LOAD
        YM_VECTOR_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/accuracy/ym2151/nuked-opm")
endif()

# The 65C22's interrupt flags and enables. via.c pulls in memory.h, which
# includes SDL.h, so it needs the headers -- but nothing here links SDL.
x16_add_test(via_irq NEEDS_SDL
    SOURCES tests/test_via_irq.c tests/support/via_fixture.c tests/support/harness.c
            src/via.c)

# The 65C22's interval timers: one-shot against free-run, and where the next
# count comes from.
x16_add_test(via_timers NEEDS_SDL
    SOURCES tests/test_via_timers.c tests/support/via_fixture.c tests/support/harness.c
            src/via.c)

# VIA 1 port A as the I2C bus: the SMC's hold on SCL, and when a write lands.
x16_add_test(via_ports NEEDS_SDL
    SOURCES tests/test_via_ports.c tests/support/via_fixture.c tests/support/harness.c
            src/via.c)

# VIA bus vectors from m6522.vhd, checked against the W65C22S timing figures.
x16_add_test(via_accuracy NEEDS_SDL
    SOURCES tests/accuracy/via_accuracy.c tests/support/via_fixture.c src/via.c)

if(TARGET via_accuracy_test)
    target_compile_definitions(via_accuracy_test PRIVATE
        VIA_VECTOR_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/accuracy/via/m6522")
endif()

# The I2C bus, the SMC and the RTC, against the MCP7940N datasheet and the SMC
# firmware source.
x16_add_test(i2c_targets NEEDS_SDL
    SOURCES tests/accuracy/i2c_targets.c tests/support/i2c_fixture.c tests/support/harness.c
            src/i2c.c src/smc.c src/rtc.c src/io_trace.c src/input_log.c)

# The SNES controller ports the VIA above clocks: the latch/shift register and
# the virtual joystick that drives a port with no gamepad attached. io_trace.c
# comes along because the latch path reports to it, and has no dependencies of
# its own.
x16_add_test(joystick NEEDS_SDL
    SOURCES tests/test_joystick.c tests/support/harness.c
            src/joystick.c src/io_trace.c src/input_log.c)

# joystick.c enumerates controllers through SDL, so unlike the NEEDS_SDL tests
# that only want the headers, this one links the library. The test never calls
# joystick_init() -- the virtual path exists precisely so it does not have to --
# but those calls still have to resolve.
if(TARGET joystick_test)
    if(TARGET SDL2::SDL2)
        target_link_libraries(joystick_test PRIVATE SDL2::SDL2)
    endif()
endif()

# memory.c routes every I/O access, and carries the debugOn flag that says
# whether a read is the debugger looking or the machine running. The devices
# behind it are recording fakes; memory.c, debug_core.c and the CPU core are
# real, so this exercises the actual routing, watchpoint and cycle accounting.
x16_add_test(debugon_contract NEEDS_SDL NEEDS_CPU_TABLES
    SOURCES tests/test_debugon_contract.c tests/support/fake_devices.c
            tests/support/harness.c
            src/memory.c src/debug_core.c src/cpu/fake6502.c src/cpu/irq_ctx.c
            src/io_trace.c src/perf_budget.c)

# Open bus: the I/O page's undriven addresses read the last data-bus value.
x16_add_test(open_bus NEEDS_SDL NEEDS_CPU_TABLES
    SOURCES tests/test_open_bus.c tests/support/fake_devices.c
            tests/support/harness.c
            src/memory.c src/debug_core.c src/cpu/fake6502.c src/cpu/irq_ctx.c
            src/io_trace.c src/perf_budget.c)

# RAM and ROM banking: the registers at $0000 and $0001 and the windows they
# steer. Same real memory.c and fake devices as the debugOn tests.
x16_add_test(memory_banking NEEDS_SDL NEEDS_CPU_TABLES
    SOURCES tests/test_memory_banking.c tests/support/fake_devices.c
            tests/support/harness.c
            src/memory.c src/debug_core.c src/cpu/fake6502.c src/cpu/irq_ctx.c
            src/io_trace.c src/perf_budget.c)

x16_add_test(cpu_irq_poll NEEDS_SDL NEEDS_CPU_TABLES
    SOURCES tests/accuracy/cpu_irq_poll.c tests/support/fake_devices.c
            tests/support/harness.c
            src/memory.c src/debug_core.c src/cpu/fake6502.c src/cpu/irq_ctx.c
            src/io_trace.c src/perf_budget.c)

x16_add_test(cpu_dummy_cycles NEEDS_SDL NEEDS_CPU_TABLES
    SOURCES tests/accuracy/cpu_dummy_cycles.c tests/support/fake_devices.c
            tests/support/harness.c
            src/memory.c src/debug_core.c src/cpu/fake6502.c src/cpu/irq_ctx.c
            src/io_trace.c src/perf_budget.c)

x16_add_test(cpu_access_cycles NEEDS_SDL NEEDS_CPU_TABLES
    SOURCES tests/accuracy/cpu_access_cycles.c tests/support/fake_devices.c
            tests/support/harness.c
            src/memory.c src/debug_core.c src/cpu/fake6502.c src/cpu/irq_ctx.c
            src/io_trace.c src/perf_budget.c)

# The write half of the debugOn contract, which does not exist: pins what a
# debugger's edit costs and disturbs, since nothing can tell it apart from a
# store the program executed.
x16_add_test(debug_write_path NEEDS_SDL NEEDS_CPU_TABLES
    SOURCES tests/test_debug_write_path.c tests/support/fake_devices.c
            tests/support/harness.c
            src/memory.c src/debug_core.c src/cpu/fake6502.c src/cpu/irq_ctx.c
            src/io_trace.c src/perf_budget.c)

# The watchpoint hook sits on the store path, so this links the same real
# memory.c, debug_core.c and CPU core as the debugOn tests, and asserts that
# watching an address changes nothing except that a break is reported.
x16_add_test(watchpoint_purity NEEDS_SDL NEEDS_CPU_TABLES
    SOURCES tests/test_watchpoint_purity.c tests/support/fake_devices.c
            tests/support/signature.c tests/support/harness.c
            src/memory.c src/debug_core.c src/cpu/fake6502.c src/cpu/irq_ctx.c
            src/io_trace.c src/perf_budget.c)

# Build summary

if(ENABLE_FLUIDSYNTH STREQUAL "AUTO" AND NOT USE_FLUIDSYNTH)
    set(FLUID_EN_MSG "${ColorYellow}DISABLED (Missing Dependency)${ColorReset}")
elseif(USE_FLUIDSYNTH)
    set(FLUID_EN_MSG "${ColorGreen}ENABLED${ColorReset}")
else()
    set(FLUID_EN_MSG "DISABLED (Explicit)")
endif()

if(ENABLE_TRACE STREQUAL "AUTO" AND NOT USE_TRACE)
    set(TRACE_EN_MSG "${ColorYellow}DISABLED (Missing ROM Headers)${ColorReset}")
elseif(USE_TRACE)
    set(TRACE_EN_MSG "${ColorGreen}ENABLED${ColorReset}")
else()
    set(TRACE_EN_MSG "DISABLED (Explicit)")
endif()

message(STATUS "\n")
message(STATUS "=========================================================================")
message(STATUS "   x16-emulator Build Options Summary")
message(STATUS "=========================================================================")
message(STATUS "   Fluidsynth Support : ${FLUID_EN_MSG}")
message(STATUS "   Trace Support      : ${TRACE_EN_MSG}")
message(STATUS "=========================================================================\n")
