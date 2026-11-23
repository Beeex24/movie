# FindFFmpeg.cmake
#
# Locates FFmpeg libraries and creates imported targets FFmpeg::<component>.
#
# Search order:
#   1. FFMPEG_ROOT (CMake variable or environment variable) containing
#      include/, lib/ (and bin/ with DLLs on Windows). This is the expected
#      layout of the LGPL "shared" builds used for Windows distribution.
#   2. pkg-config (Linux / MSYS2).
#
# Result variables:
#   FFmpeg_FOUND
#   FFmpeg_<component>_FOUND
#   FFmpeg_RUNTIME_DIR   (Windows: directory containing the FFmpeg DLLs)

set(_ffmpeg_known avformat avcodec avutil swscale swresample avfilter avdevice)
if(NOT FFmpeg_FIND_COMPONENTS)
    set(FFmpeg_FIND_COMPONENTS avformat avcodec avutil)
endif()

if(NOT FFMPEG_ROOT AND DEFINED ENV{FFMPEG_ROOT})
    set(FFMPEG_ROOT "$ENV{FFMPEG_ROOT}")
endif()

if(NOT FFMPEG_ROOT)
    find_package(PkgConfig QUIET)
endif()

foreach(_comp IN LISTS FFmpeg_FIND_COMPONENTS)
    if(NOT _comp IN_LIST _ffmpeg_known)
        message(FATAL_ERROR "FindFFmpeg: unknown component '${_comp}'")
    endif()

    if(TARGET FFmpeg::${_comp})
        set(FFmpeg_${_comp}_FOUND TRUE)
        continue()
    endif()

    if(FFMPEG_ROOT)
        find_path(FFmpeg_${_comp}_INCLUDE_DIR "lib${_comp}/${_comp}.h"
            PATHS "${FFMPEG_ROOT}/include" NO_DEFAULT_PATH)
        find_library(FFmpeg_${_comp}_LIBRARY NAMES ${_comp}
            PATHS "${FFMPEG_ROOT}/lib" NO_DEFAULT_PATH)
        if(FFmpeg_${_comp}_INCLUDE_DIR AND FFmpeg_${_comp}_LIBRARY)
            add_library(FFmpeg::${_comp} UNKNOWN IMPORTED)
            set_target_properties(FFmpeg::${_comp} PROPERTIES
                IMPORTED_LOCATION "${FFmpeg_${_comp}_LIBRARY}"
                INTERFACE_INCLUDE_DIRECTORIES "${FFmpeg_${_comp}_INCLUDE_DIR}")
            set(FFmpeg_${_comp}_FOUND TRUE)
        endif()
    elseif(PKG_CONFIG_FOUND)
        pkg_check_modules(PC_FFmpeg_${_comp} QUIET IMPORTED_TARGET GLOBAL lib${_comp})
        if(PC_FFmpeg_${_comp}_FOUND)
            add_library(FFmpeg::${_comp} ALIAS PkgConfig::PC_FFmpeg_${_comp})
            set(FFmpeg_${_comp}_FOUND TRUE)
        endif()
    endif()
endforeach()

if(FFMPEG_ROOT AND EXISTS "${FFMPEG_ROOT}/bin")
    set(FFmpeg_RUNTIME_DIR "${FFMPEG_ROOT}/bin")
endif()

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(FFmpeg
    REQUIRED_VARS FFmpeg_FIND_COMPONENTS
    HANDLE_COMPONENTS)
