add_library(bink_compat STATIC
    "include/bink_compat.h"
    "src/bink_compat.c"
)

target_include_directories(bink_compat PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")

if(NOT WIN32)
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(FFMPEG QUIET IMPORTED_TARGET
            libavformat
            libavcodec
            libavutil
            libswscale
            libswresample
        )
        if(FFMPEG_FOUND)
            target_sources(bink_compat PRIVATE
                "src/bink_ffmpeg.c"
                "src/bink_ffmpeg.h"
            )
            target_compile_definitions(bink_compat PRIVATE BINK_WITH_FFMPEG)
            target_link_libraries(bink_compat PUBLIC PkgConfig::FFMPEG)
        endif()
    endif()
endif()

set(BINK_COMPAT_LIBRARY "bink_compat" PARENT_SCOPE)
set(BINK_COMPAT_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/include" PARENT_SCOPE)
