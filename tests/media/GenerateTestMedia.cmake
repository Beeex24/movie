# Generates small synthetic media files for the tests with the ffmpeg CLI.
#   cmake -DFFMPEG=<ffmpeg executable> -DOUT=<output dir> -P GenerateTestMedia.cmake
#
# Only encoders available in LGPL builds are used (no libx264). A file whose
# encoder is missing is simply not created; the corresponding test is skipped
# and the reason is written to <OUT>/failed.txt.

file(MAKE_DIRECTORY "${OUT}")
file(REMOVE "${OUT}/failed.txt")

set(LAVFI_V "testsrc2=size=320x240")
set(COMMON -hide_banner -loglevel error -y)

function(gen name)
    execute_process(
        COMMAND "${FFMPEG}" ${COMMON} ${ARGN} "${OUT}/${name}"
        RESULT_VARIABLE rc
        ERROR_VARIABLE err
        OUTPUT_QUIET)
    if(NOT rc EQUAL 0)
        file(REMOVE "${OUT}/${name}")
        file(APPEND "${OUT}/failed.txt" "${name}: ${err}\n")
        message(STATUS "test media: could not create ${name}")
    endif()
endfunction()

# --- video ---------------------------------------------------------------------
gen(video_ntsc.mp4
    -f lavfi -i "${LAVFI_V}:rate=30000/1001:duration=2"
    -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=2"
    -ac 2 -c:v mpeg4 -q:v 5 -c:a aac -b:a 96k -shortest)
gen(video_25.mov
    -f lavfi -i "${LAVFI_V}:rate=25:duration=1"
    -f lavfi -i "sine=sample_rate=48000:duration=1"
    -c:v mjpeg -q:v 5 -c:a pcm_s16le -shortest)
gen(video_24.mkv
    -f lavfi -i "${LAVFI_V}:rate=24:duration=1"
    -f lavfi -i "sine=sample_rate=44100:duration=1"
    -c:v ffv1 -c:a flac -shortest)
gen(video_30.avi
    -f lavfi -i "${LAVFI_V}:rate=30:duration=1"
    -c:v mjpeg -q:v 5)
gen(video_10s.mp4
    -f lavfi -i "testsrc2=size=320x180:rate=30:duration=10"
    -c:v mpeg4 -q:v 8 -g 30)
# Phone-style portrait video: stored 320x240 with a 90° display matrix.
gen(rotated_90.mp4
    -autorotate 0 -display_rotation 90 -f lavfi -i "${LAVFI_V}:rate=30:duration=1"
    -c:v mpeg4 -q:v 5)
# Non-square pixels: 320x240 stored, SAR 2:1 -> displayed 640x240.
gen(anamorphic.mkv
    -f lavfi -i "${LAVFI_V}:rate=30:duration=1"
    -vf setsar=2/1 -c:v ffv1)

# Frame-index videos: every frame stores its index in two gray blocks
# (left = index % 16, right = index / 16, luma = 24 + 13*k, inside 16..235),
# so tests can check that the decoder returned exactly the right frame.
set(INDEX_GEQ "geq=lum='if(lt(X,64),24+13*mod(N,16),24+13*floor(N/16))':cb=128:cr=128")
gen(frames_30.mp4
    -f lavfi -i "nullsrc=s=128x64:r=30:d=4,format=yuv420p,${INDEX_GEQ}"
    -c:v mpeg4 -q:v 2 -g 12 -bf 2)
# Motion tracking: a 40x40 checkered square moving 2 px right and 1 px down
# per frame (top-left at 60+2N, 50+N) over a softly textured background.
set(TRACK_GEQ "geq=lum='if(between(X,60+2*N,99+2*N)*between(Y,50+N,89+N),40+170*mod(floor((X-60-2*N)/8)+floor((Y-50-N)/8),2),120+12*sin(X/7)*cos(Y/9))':cb=128:cr=128")
gen(tracking.mp4
    -f lavfi -i "nullsrc=s=320x240:r=30:d=2,format=yuv420p,${TRACK_GEQ}"
    -c:v mpeg4 -q:v 2 -g 15)
gen(frames_2997.mp4
    -f lavfi -i "nullsrc=s=128x64:r=30000/1001:d=4,format=yuv420p,${INDEX_GEQ}"
    -c:v mpeg4 -q:v 2 -g 15 -bf 2)
gen(frames_25.mkv
    -f lavfi -i "nullsrc=s=128x64:r=25:d=4,format=yuv420p,${INDEX_GEQ}"
    -c:v ffv1)

# --- audio ---------------------------------------------------------------------
gen(audio_44k_mono.wav
    -f lavfi -i "sine=frequency=1000:sample_rate=44100:duration=1" -c:a pcm_s16le)
gen(audio.mp3
    -f lavfi -i "sine=sample_rate=44100:duration=1" -ac 2 -c:a libmp3lame -b:a 128k)
gen(audio.aac
    -f lavfi -i "sine=sample_rate=48000:duration=1" -ac 2 -c:a aac -b:a 96k)
gen(audio.flac
    -f lavfi -i "sine=sample_rate=48000:duration=1" -c:a flac)
gen("日本語の素材.wav"
    -f lavfi -i "sine=sample_rate=48000:duration=1" -c:a pcm_s16le)

# Sample-index audio: left = n/65536 (rising ramp over ~1.37 s, wraps),
# right = -left. Lossless, so tests can check sample-exact positions.
set(RAMP "aevalsrc=exprs='mod(n,65536)/65536|-mod(n,65536)/65536':s=48000:d=3")
gen(audio_ramp.wav  -f lavfi -i "${RAMP}" -c:a pcm_f32le)
gen(audio_ramp.flac -f lavfi -i "${RAMP}" -c:a flac -sample_fmt s32)

# --- images --------------------------------------------------------------------
gen(image.png  -f lavfi -i "testsrc2=size=640x360" -frames:v 1 -update 1)
gen(image.jpg  -f lavfi -i "testsrc2=size=640x360" -frames:v 1 -update 1 -q:v 3)
gen(image.webp -f lavfi -i "testsrc2=size=640x360" -frames:v 1 -c:v libwebp)

# MP3 with embedded cover art (depends on image.png + audio.mp3 encoders).
if(EXISTS "${OUT}/image.png")
    gen(audio_cover.mp3
        -f lavfi -i "sine=sample_rate=44100:duration=1" -i "${OUT}/image.png"
        -map 0:a -map 1:v -c:a libmp3lame -c:v png -disposition:v attached_pic -id3v2_version 3)
endif()

# --- invalid input -------------------------------------------------------------
file(WRITE "${OUT}/broken.mp4" "this is not a video file, just text pretending to be one\n")

file(WRITE "${OUT}/.stamp" "ok\n")
