# SPDX-FileCopyrightText: 2026 admiraly
# SPDX-License-Identifier: LicenseRef-PolyForm-Perimeter-1.0.1
#
# sutekh_add_app(<name> <sources>...): a game that runs on desktops and phones. Its entry point is SU_APP_MAIN
# (sutekh/app.h). Desktops: an executable. Android: the library libmain.so, in <binary dir>/<name>/, which SDL's activity
# loads; tools/android_package.py packs it. Links Sutekh::app; link the other libraries as usual.
function(sutekh_add_app name)
    if(ANDROID)
        add_library(${name} SHARED ${ARGN})
        set_target_properties(${name} PROPERTIES OUTPUT_NAME main C_VISIBILITY_PRESET hidden
                              LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${name}")
        # A missing function is an error here, not a crash at the start; only SDL_main is visible outside; segments
        # fit devices with 16 KiB memory pages (the default since NDK r28).
        target_link_options(${name} PRIVATE "LINKER:--no-undefined" "LINKER:--exclude-libs,ALL" "LINKER:--gc-sections"
                            "LINKER:-z,max-page-size=16384")
    else()
        add_executable(${name} ${ARGN})
    endif()
    target_link_libraries(${name} PRIVATE su_app)
endfunction()
