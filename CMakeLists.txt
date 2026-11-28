cmake_minimum_required(VERSION 3.16)

# The version shown in Settings › Cập nhật phần mềm and checked by updates:
# 0.2.<commits>-<commit>, from git; configured again after each commit.
execute_process(COMMAND git rev-list --count HEAD WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                OUTPUT_VARIABLE INKDESK_COMMITS OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
execute_process(COMMAND git rev-parse --short=7 HEAD WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
                OUTPUT_VARIABLE INKDESK_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(INKDESK_COMMITS AND INKDESK_COMMIT)
    set(PROJECT_VER "0.2.${INKDESK_COMMITS}-${INKDESK_COMMIT}")
else()
    set(PROJECT_VER "0.2.0")
endif()
foreach(ref .git/HEAD .git/refs/heads/main)
    if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/${ref})
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/${ref})
    endif()
endforeach()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(inkdesk)
