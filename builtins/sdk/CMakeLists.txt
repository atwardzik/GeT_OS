#cmake_minimum_required(VERSION 3.30)
#set(CMAKE_TOOLCHAIN_FILE ../../pico_toolchain.cmake)
#set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
#
#project(sdk VERSION 0.1.0 DESCRIPTION "GeT OS SDK" LANGUAGES C ASM)
#
## ====================================================================
#set_property(GLOBAL PROPERTY TARGET_SUPPORTS_SHARED_LIBS TRUE)
#set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
#
#add_library(libc SHARED
#        src/libc.c
#)
#set_target_properties(libc PROPERTIES VERSION ${PROJECT_VERSION})
#target_include_directories(libc PUBLIC include/)
#target_compile_options(libc PRIVATE
#        -mno-pic-data-is-text-relative
#        -msingle-pic-base
#        -mpic-register=r9
#)
#
## ====================================================================
#add_library(crt0_obj OBJECT src/crt0.s)
#
#add_custom_target(crt0 ALL
#        DEPENDS crt0_obj
#        COMMAND ${CMAKE_COMMAND} -E copy
#        $<TARGET_OBJECTS:crt0_obj>
#        ${CMAKE_CURRENT_SOURCE_DIR}/crt0.o
#        COMMENT "Generating standalone crt0.o"
#)