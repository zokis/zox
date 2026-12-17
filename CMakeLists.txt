cmake_minimum_required(VERSION 3.20)
project(zox C)

set(CMAKE_C_STANDARD 11)

# Sources.
set(AST_SOURCES
    src/ast/ast_nodes.c
    src/ast/ast_free.c
)

set(AST_SERIAL_SOURCES
    src/ast/ast_serial.c
)

set(PARSER_SOURCES
    src/lexer.c
    src/parser/parser_core.c
    src/parser/parser_exprs.c
    src/parser/parser_stmts.c
)

set(ZOX_SOURCES
    src/main.c
    ${AST_SOURCES}
    ${AST_SERIAL_SOURCES}
    ${PARSER_SOURCES}
    src/values.c
    src/eval/eval_core.c
    src/eval/eval_ops.c
    src/eval/eval_control.c
    src/eval/eval_collections.c
    src/eval/eval_funcs.c
    src/eval/eval_import.c
    src/malloc_safe.c
    src/zox_alloc.c
    src/env.c
    src/debug.c
    src/hash.c
    src/builtins.c
    src/global.c
    src/native_modules.c
)

set(ZOXC_SOURCES
    src/zoxc.c
    src/codegen/core.c
    src/codegen/analysis.c
    src/codegen/stmt.c
    src/codegen/expr.c
    ${AST_SOURCES}
    ${PARSER_SOURCES}
    src/values.c
    src/env.c
    src/malloc_safe.c
    src/zox_alloc.c
    src/hash.c
    src/global.c
    src/debug.c
)

# Runtime linked into every binary zoxc produces: the interpreter without its
# main(), plus the helpers the generated C calls. zoxc looks for libzoxrt.a
# next to its own binary, so both are built into the source directory.
set(ZOX_RUNTIME_SOURCES ${ZOX_SOURCES})
list(REMOVE_ITEM ZOX_RUNTIME_SOURCES src/main.c)
list(APPEND ZOX_RUNTIME_SOURCES src/zox_rt.c src/zox_alloc.c)
list(REMOVE_DUPLICATES ZOX_RUNTIME_SOURCES)

add_executable(zox ${ZOX_SOURCES})
add_executable(zoxc ${ZOXC_SOURCES})
add_library(zoxrt STATIC ${ZOX_RUNTIME_SOURCES})
target_include_directories(zoxrt PRIVATE ${CMAKE_SOURCE_DIR}/src)
set_target_properties(zoxrt PROPERTIES ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR})
set_target_properties(zoxc PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR})
add_dependencies(zoxc zoxrt)

option(ZOX_BUILD_LTO_RUNTIME "Build the optional runtime used by zoxc --lto" OFF)
if (ZOX_BUILD_LTO_RUNTIME)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT ZOX_IPO_SUPPORTED OUTPUT ZOX_IPO_ERROR LANGUAGES C)
    if (NOT ZOX_IPO_SUPPORTED)
        message(FATAL_ERROR "LTO is unavailable: ${ZOX_IPO_ERROR}")
    endif()
    add_library(zoxrt_lto STATIC ${ZOX_RUNTIME_SOURCES})
    target_include_directories(zoxrt_lto PRIVATE ${CMAKE_SOURCE_DIR}/src)
    set_target_properties(zoxrt_lto PROPERTIES
        INTERPROCEDURAL_OPTIMIZATION TRUE
        ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()

# Project headers live alongside the implementation in src/.
target_include_directories(zox PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_include_directories(zoxc PRIVATE ${CMAKE_SOURCE_DIR}/src)

# Compiler flags.
if (MSVC)
    target_compile_options(zox PRIVATE /W3)
    target_compile_options(zoxc PRIVATE /W3)
else()
    target_compile_options(zox PRIVATE -Wall -Wextra)
    target_compile_options(zoxc PRIVATE -Wall -Wextra)
endif()

# Platform libraries.
if (WIN32)
    # Windows: math.h built in; dynamic .so/.dll modules disabled for now.
    message(STATUS "Windows build: dynamic modules (.dll) disabled")
else()
    # Linux/macOS: libm/libdl for dynamic modules.
    target_link_libraries(zox PRIVATE m dl)
    target_link_libraries(zoxc PRIVATE m)

    # Export core symbols for .so modules.
    if (CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_options(zox PRIVATE -Wl,--export-dynamic)
    endif()
endif()

# Debug vs release profile.
if (CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT WIN32)
    target_compile_options(zox PRIVATE -g -fsanitize=address -fno-omit-frame-pointer)
    target_link_options(zox PRIVATE -fsanitize=address)
    target_compile_options(zoxc PRIVATE -g -fsanitize=address -fno-omit-frame-pointer)
    target_link_options(zoxc PRIVATE -fsanitize=address)
endif()
