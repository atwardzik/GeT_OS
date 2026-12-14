cmake_minimum_required(VERSION 3.30)
set(CMAKE_TOOLCHAIN_FILE getos_toolchain.cmake)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

project(builtins VERSION 0.1.0 DESCRIPTION "GeT OS builtin executables" LANGUAGES C ASM)

set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin)

add_compile_options(
        -O0
        -g
)

# ====================================================================
add_executable(gsh src/shell.c)

add_executable(ls src/ls.c)

add_executable(rm src/rm.c)

add_executable(mkdir src/mkdir.c)

add_executable(touch src/touch.c)

add_executable(cat src/cat.c)

add_executable(server src/server.c)

add_executable(as src/as.c)

add_executable(emcfl src/emcfl.c)

add_executable(emcrcv src/emcrcv.c)
