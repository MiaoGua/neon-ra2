# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright 2026 ra2-decomp contributors
cmake_minimum_required(VERSION 3.24)

# Use static MSVC runtime (/MT, /MTd) matching original engine expectations.
cmake_policy(SET CMP0091 NEW)
if(NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

project(ra2_gamemd VERSION 1.0.1 LANGUAGES CXX)

if(NOT WIN32 OR NOT MSVC)
    message(FATAL_ERROR "ra2_gamemd requires Windows with MSVC (cl.exe).")
endif()

set(RA2_CXX_STANDARD 20 CACHE STRING "C++ standard version for modern build")
option(RA2_LARGE_ADDRESS_AWARE "Enable /LARGEADDRESSAWARE (up to 4 GB VA on 64-bit Windows)" ON)
option(RA2_DETERMINISTIC_BASE "Link with fixed/non-ASLR 0x400000 base for easier debugging" ON)
option(RA2_ENABLE_LTCG "Enable MSVC /GL and /LTCG whole-program optimization in Release builds" ON)
option(RA2_ENABLE_AVX2 "Enable /arch:AVX2 with /fp:precise in x64 Release builds" ON)
option(RA2_BUILD_MT_TESTS "Build pure-C++ runtime and multithreaded test suites" ON)
if(CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "X86")
    option(RA2_BUILD_SYRINGE_PLUGIN "Build the retail Syringe companion DLL" ON)
endif()
option(RA2_BUILD_ASM_DIFF_TESTS "Enable legacy MASM assembly and differential ASM-vs-C++ tests" OFF)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4 AND NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "The modern build requires a 32-bit or 64-bit target.")
endif()
if(RA2_BUILD_ASM_DIFF_TESTS)
    if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
        message(FATAL_ERROR "The legacy MASM differential tests require the x86 target.")
    endif()
    enable_language(ASM_MASM)
endif()

# Prefer repo-local Python if available, otherwise standard Python3 discovery.
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/toolchain/host-python/Scripts/python.exe" AND NOT Python3_EXECUTABLE)
    set(Python3_EXECUTABLE "${CMAKE_CURRENT_SOURCE_DIR}/toolchain/host-python/Scripts/python.exe")
endif()
find_package(Python3 COMPONENTS Interpreter REQUIRED)

set(RA2_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
set(RA2_GEN_RES_DIR "${RA2_GEN_DIR}/resources")
set(RA2_GEN_ASM_DIR "${RA2_GEN_DIR}/asm")

set(RA2_PREP_FLAGS)
if(RA2_BUILD_ASM_DIFF_TESTS)
    list(APPEND RA2_PREP_FLAGS --with-asm)
endif()

# Generate resources and optional ASM sources before CMake resolves their paths.
execute_process(
    COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/prepare_build_inputs.py"
        --repo-root "${CMAKE_CURRENT_SOURCE_DIR}"
        --gen-dir "${RA2_GEN_DIR}"
        ${RA2_PREP_FLAGS}
    RESULT_VARIABLE _prep_rc
)
if(NOT _prep_rc EQUAL 0)
    message(FATAL_ERROR "Failed to prepare generated build inputs.")
endif()

set(RA2_GEN_RES_FILES
    "${RA2_GEN_RES_DIR}/sun.ico"
    "${RA2_GEN_RES_DIR}/checked.ico"
    "${RA2_GEN_RES_DIR}/unchecked.ico"
    "${RA2_GEN_RES_DIR}/greyed.ico"
    "${RA2_GEN_RES_DIR}/pointer.cur"
)

set(RA2_BUILD_INPUT_OUTPUTS ${RA2_GEN_RES_FILES})
set(RA2_BUILD_INPUT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/prepare_build_inputs.py")
set(RA2_ASM_OBJECTS)
set(RA2_ASM_DEPS)

if(RA2_BUILD_ASM_DIFF_TESTS)
    set(RA2_ARCHIVED_OVERLAPPED_ASM
        "${CMAKE_CURRENT_SOURCE_DIR}/src/detproc.asm"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/isoasm.asm"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/winasm.asm"
    )
    # Exclude ASM files whose symbols are already emitted by portable C++ translation units.
    set(RA2_EXCLUDED_ASM
        ${RA2_ARCHIVED_OVERLAPPED_ASM}
        "${CMAKE_CURRENT_SOURCE_DIR}/src/ra2asm/convert.asm"
    )
    set(RA2_GEN_ASM_SOURCES
        "${RA2_GEN_ASM_DIR}/tibsun_detproc.asm"
        "${RA2_GEN_ASM_DIR}/tibsun_isoasm.asm"
        "${RA2_GEN_ASM_DIR}/tibsun_winasm.asm"
    )
    list(APPEND RA2_BUILD_INPUT_OUTPUTS ${RA2_GEN_ASM_SOURCES})
    list(APPEND RA2_BUILD_INPUT_DEPENDS ${RA2_ARCHIVED_OVERLAPPED_ASM})
endif()

add_custom_command(
    OUTPUT ${RA2_BUILD_INPUT_OUTPUTS}
    COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/prepare_build_inputs.py"
        --repo-root "${CMAKE_CURRENT_SOURCE_DIR}"
        --gen-dir "${RA2_GEN_DIR}"
        ${RA2_PREP_FLAGS}
    DEPENDS ${RA2_BUILD_INPUT_DEPENDS}
    COMMENT "Preparing generated build inputs"
    VERBATIM
)
add_custom_target(ra2_build_inputs DEPENDS ${RA2_BUILD_INPUT_OUTPUTS})

file(GLOB_RECURSE RA2_CPP_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")

set(RA2_RC_SOURCE "${CMAKE_CURRENT_SOURCE_DIR}/src/resources/gamemd.rc")
set_source_files_properties("${RA2_RC_SOURCE}" PROPERTIES
    OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/resources/resource_ids.h;${RA2_GEN_RES_DIR}/sun.ico;${RA2_GEN_RES_DIR}/checked.ico;${RA2_GEN_RES_DIR}/unchecked.ico;${RA2_GEN_RES_DIR}/greyed.ico;${RA2_GEN_RES_DIR}/pointer.cur"
)

# Shared compile options for engine objects and tests.
add_library(ra2_common_opts INTERFACE)
target_include_directories(ra2_common_opts INTERFACE
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_SOURCE_DIR}/include/vqalib"
    "${RA2_GEN_RES_DIR}"
)
target_compile_definitions(ra2_common_opts INTERFACE
    RA2_MODERN_BUILD=1
    $<$<NOT:$<BOOL:${RA2_BUILD_ASM_DIFF_TESTS}>>:RA2_MODERN_NO_ASM=1>
    WIN32
    _WINDOWS
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
    _CRT_NONSTDC_NO_DEPRECATE
    _WINSOCK_DEPRECATED_NO_WARNINGS
    DIRECTDRAW_VERSION=0x0700
    DIRECTSOUND_VERSION=0x0700
    DIRECTINPUT_VERSION=0x0700
)
target_compile_options(ra2_common_opts INTERFACE
    # /Gr  - default __fastcall for free functions (matches retail engine ABI)
    # /GR  - enable RTTI
    # /EHsc - standard C++ exception handling for modern STL / threading
    # /MP  - parallel TUs under MSBuild
    $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<EQUAL:${CMAKE_SIZEOF_VOID_P},4>>:/Gr>
    $<$<COMPILE_LANGUAGE:CXX>:/GR>
    $<$<COMPILE_LANGUAGE:CXX>:/EHsc>
    $<$<COMPILE_LANGUAGE:CXX>:/permissive->
    $<$<COMPILE_LANGUAGE:CXX>:/Zc:strictStrings>
    $<$<COMPILE_LANGUAGE:CXX>:/MP>
    $<$<COMPILE_LANGUAGE:CXX>:/FS>
    $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release,RelWithDebInfo>>:/O2>
    $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release,RelWithDebInfo>>:/Ob2>
    $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release,RelWithDebInfo>>:/Oi>
    $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release>>:/Gw>
    $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release>,$<BOOL:${RA2_ENABLE_LTCG}>>:/GL>
    $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release>,$<EQUAL:${CMAKE_SIZEOF_VOID_P},8>,$<BOOL:${RA2_ENABLE_AVX2}>,$<NOT:$<STREQUAL:$<TARGET_PROPERTY:NAME>,syringe_plugin_test>>>:/arch:AVX2>
    $<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CONFIG:Release>,$<EQUAL:${CMAKE_SIZEOF_VOID_P},8>,$<BOOL:${RA2_ENABLE_AVX2}>>:/fp:precise>
)
target_link_options(ra2_common_opts INTERFACE
    $<$<AND:$<CONFIG:Release>,$<BOOL:${RA2_ENABLE_LTCG}>>:/LTCG>
)

# Shared link options and Win32 system libraries for engine and console test executables.
add_library(ra2_common_link INTERFACE)
target_link_options(ra2_common_link INTERFACE /OPT:NOICF)
if(CMAKE_SIZEOF_VOID_P EQUAL 4)
    target_link_options(ra2_common_link INTERFACE
        /MACHINE:X86
        $<$<NOT:$<BOOL:${RA2_BUILD_ASM_DIFF_TESTS}>>:/SAFESEH>
        $<$<BOOL:${RA2_BUILD_ASM_DIFF_TESTS}>:/SAFESEH:NO>
        $<$<BOOL:${RA2_LARGE_ADDRESS_AWARE}>:/LARGEADDRESSAWARE>
    )
else()
    target_link_options(ra2_common_link INTERFACE /MACHINE:X64 /DYNAMICBASE /HIGHENTROPYVA)
endif()
target_link_libraries(ra2_common_link INTERFACE
    wsock32
    ddraw
    dsound
    dxguid
    version
    imm32
    kernel32
    user32
    gdi32
    advapi32
    shell32
    ole32
    oleaut32
    uuid
    winmm
    comctl32
    vfw32
)

if(RA2_BUILD_ASM_DIFF_TESTS)
    set(RA2_ADPCM_TABLE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/src/asm_tables")
    set(RA2_ADPCM_TABLES
        "${RA2_ADPCM_TABLE_DIR}/difftb.inc"
        "${RA2_ADPCM_TABLE_DIR}/indextb.inc"
        "${RA2_ADPCM_TABLE_DIR}/nybbtb.inc"
    )
    set_source_files_properties(src/soscodec.asm src/vqa_sos.asm PROPERTIES
        INCLUDE_DIRECTORIES "${RA2_ADPCM_TABLE_DIR}"
        OBJECT_DEPENDS "${RA2_ADPCM_TABLES}"
    )
    file(GLOB_RECURSE RA2_ALL_ASM_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.asm")
    list(REMOVE_ITEM RA2_ALL_ASM_SOURCES ${RA2_EXCLUDED_ASM})
    add_library(gamemd_asm OBJECT
        ${RA2_ALL_ASM_SOURCES}
        ${RA2_GEN_ASM_SOURCES}
    )
    add_dependencies(gamemd_asm ra2_build_inputs)
    target_include_directories(gamemd_asm PRIVATE
        "${CMAKE_CURRENT_SOURCE_DIR}/include"
        "${CMAKE_CURRENT_SOURCE_DIR}/include/vqalib"
    )
    target_compile_options(gamemd_asm PRIVATE
        # /Cx - preserve symbol case on public/extern symbols (required for C++ mangled ASM procs)
        $<$<COMPILE_LANGUAGE:ASM_MASM>:/Cx>
    )
    set(RA2_ASM_OBJECTS $<TARGET_OBJECTS:gamemd_asm>)
    set(RA2_ASM_DEPS gamemd_asm)
endif()

add_library(gamemd_objs OBJECT
    ${RA2_CPP_SOURCES}
)
add_dependencies(gamemd_objs ra2_build_inputs)
set_target_properties(gamemd_objs PROPERTIES
    CXX_STANDARD ${RA2_CXX_STANDARD}
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_link_libraries(gamemd_objs PRIVATE ra2_common_opts)

add_executable(gamemd WIN32
    $<TARGET_OBJECTS:gamemd_objs>
    ${RA2_ASM_OBJECTS}
    "${RA2_RC_SOURCE}"
)
add_dependencies(gamemd ra2_build_inputs gamemd_objs ${RA2_ASM_DEPS})
set_target_properties(gamemd PROPERTIES
    CXX_STANDARD ${RA2_CXX_STANDARD}
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
    OUTPUT_NAME "gamemd"
)
target_include_directories(gamemd PRIVATE
    "${RA2_GEN_RES_DIR}"
)
target_link_options(gamemd PRIVATE /SUBSYSTEM:WINDOWS)
if(CMAKE_SIZEOF_VOID_P EQUAL 4 AND RA2_DETERMINISTIC_BASE)
    target_link_options(gamemd PRIVATE /DYNAMICBASE:NO /BASE:0x400000)
endif()
target_link_libraries(gamemd PRIVATE ra2_common_opts ra2_common_link)

function(ra2_add_console_test target_name source_file)
    add_executable(${target_name}
        "${source_file}"
        $<TARGET_OBJECTS:gamemd_objs>
        ${RA2_ASM_OBJECTS}
    )
    add_dependencies(${target_name} ra2_build_inputs gamemd_objs ${RA2_ASM_DEPS})
    set_target_properties(${target_name} PROPERTIES
        CXX_STANDARD ${RA2_CXX_STANDARD}
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_link_libraries(${target_name} PRIVATE ra2_common_opts ra2_common_link)
    target_link_options(${target_name} PRIVATE /SUBSYSTEM:CONSOLE)
    add_test(NAME ${target_name} COMMAND ${target_name} ${ARGN})
endfunction()

set_source_files_properties("${CMAKE_CURRENT_SOURCE_DIR}/plugins/syringe/mt_blit_avx2.cpp"
    PROPERTIES COMPILE_OPTIONS "/arch:AVX2;/GL-")

if(CMAKE_CXX_COMPILER_ARCHITECTURE_ID STREQUAL "X86" AND RA2_BUILD_SYRINGE_PLUGIN)
    add_library(RA2ModernMT SHARED
        plugins/syringe/ra2_modern_mt_dll.cpp
        plugins/syringe/mt_blit_avx2.cpp
        src/mt_runtime.cpp
    )
    target_compile_features(RA2ModernMT PRIVATE cxx_std_20)
    target_link_libraries(RA2ModernMT PRIVATE ra2_common_opts)
    target_link_options(RA2ModernMT PRIVATE /INCREMENTAL:NO)
endif()

if(RA2_BUILD_MT_TESTS OR RA2_BUILD_ASM_DIFF_TESTS)
    enable_testing()
endif()

if(RA2_BUILD_MT_TESTS)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/mt_interp_test.cpp")
        ra2_add_console_test(mt_interp_test "${CMAKE_CURRENT_SOURCE_DIR}/tests/mt_interp_test.cpp")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/mt_world_opt_test.cpp")
        ra2_add_console_test(mt_world_opt_test "${CMAKE_CURRENT_SOURCE_DIR}/tests/mt_world_opt_test.cpp")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/ra2_ext_test.cpp")
        ra2_add_console_test(ra2_ext_test "${CMAKE_CURRENT_SOURCE_DIR}/tests/ra2_ext_test.cpp")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/mt_combat_test.cpp")
        ra2_add_console_test(mt_combat_test "${CMAKE_CURRENT_SOURCE_DIR}/tests/mt_combat_test.cpp")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/mt_flowfield_test.cpp")
        ra2_add_console_test(mt_flowfield_test "${CMAKE_CURRENT_SOURCE_DIR}/tests/mt_flowfield_test.cpp")
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/mt_async_sim_test.cpp")
        ra2_add_console_test(mt_async_sim_test "${CMAKE_CURRENT_SOURCE_DIR}/tests/mt_async_sim_test.cpp")
    endif()
    if(TARGET RA2ModernMT)
        ra2_add_console_test(syringe_plugin_test tests/syringe_plugin_test.cpp
            "$<TARGET_FILE:RA2ModernMT>" "${CMAKE_CURRENT_SOURCE_DIR}/orig/gamemd.exe")
        add_dependencies(syringe_plugin_test RA2ModernMT)
    else()
        ra2_add_console_test(syringe_plugin_test tests/syringe_plugin_test.cpp)
    endif()
    target_sources(syringe_plugin_test PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/plugins/syringe/mt_blit_avx2.cpp")
    ra2_add_console_test(mt_determinism_test "${CMAKE_CURRENT_SOURCE_DIR}/tests/mt_determinism_test.cpp")
    ra2_add_console_test(win_runtime_test "${CMAKE_CURRENT_SOURCE_DIR}/tests/win_runtime_test.cpp")
    ra2_add_console_test(mt_render_ext_test "${CMAKE_CURRENT_SOURCE_DIR}/tests/mt_render_ext_test.cpp")
    ra2_add_console_test(present_dxgi_test "${CMAKE_CURRENT_SOURCE_DIR}/tests/present_dxgi_test.cpp")
endif()

if(RA2_BUILD_ASM_DIFF_TESTS)
    ra2_add_console_test(asm_core_test "${CMAKE_CURRENT_SOURCE_DIR}/tests/asm_core_test.cpp")
    ra2_add_console_test(asm_gfx_test "${CMAKE_CURRENT_SOURCE_DIR}/tests/asm_gfx_test.cpp")

    add_executable(asm_vqa_test
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/asm_vqa_test.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/vqalib/vqa_asm_port.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/auduncmp.asm"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/olsosdec.asm"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/soscodec.asm"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/unvq_asm.asm"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/vqa_sos.asm"
        "${CMAKE_CURRENT_SOURCE_DIR}/src/vqa_uncomp.asm"
    )
    add_dependencies(asm_vqa_test ra2_build_inputs)
    set_target_properties(asm_vqa_test PROPERTIES
        CXX_STANDARD ${RA2_CXX_STANDARD}
        CXX_STANDARD_REQUIRED ON
        CXX_EXTENSIONS OFF
    )
    target_link_libraries(asm_vqa_test PRIVATE ra2_common_opts)
    target_compile_options(asm_vqa_test PRIVATE
        $<$<COMPILE_LANGUAGE:ASM_MASM>:/Cx>
    )
    target_link_options(asm_vqa_test PRIVATE
        /SUBSYSTEM:CONSOLE
        /MACHINE:X86
        /SAFESEH:NO
    )
    add_test(NAME asm_vqa_test COMMAND asm_vqa_test)
endif()
