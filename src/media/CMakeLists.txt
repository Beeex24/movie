# destiny_media: the ONLY module allowed to include FFmpeg headers.
# Public headers expose no FFmpeg types, so FFmpeg can be swapped or
# upgraded without touching the rest of the code base.
add_library(destiny_media STATIC
    src/AudioDecoder.cpp
    src/FFmpegInfo.cpp
    src/FFmpegUtil.cpp
    src/MediaProbe.cpp
    src/MediaWriter.cpp
    src/SupportedFormats.cpp
    src/Thumbnail.cpp
    src/VideoDecoder.cpp
)
add_library(Destiny::media ALIAS destiny_media)

target_include_directories(destiny_media PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(destiny_media
    PUBLIC Destiny::core
    PRIVATE FFmpeg::avformat FFmpeg::avcodec FFmpeg::avutil FFmpeg::swscale FFmpeg::swresample)
target_compile_features(destiny_media PUBLIC cxx_std_20)
# Engine modules are Qt-free: no moc/uic/rcc.
set_target_properties(destiny_media PROPERTIES AUTOMOC OFF AUTOUIC OFF AUTORCC OFF)
destiny_set_warnings(destiny_media)
