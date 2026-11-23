# miniaudio (https://miniaud.io) — single-header audio I/O library.
# License: public domain (Unlicense) or MIT No Attribution, at our choice.
# The header is downloaded once per build tree and verified by SHA-256, so a
# changed or tampered file fails the build instead of being compiled.
set(DESTINY_MINIAUDIO_VERSION "0.11.21")
set(DESTINY_MINIAUDIO_SHA256 "6b2029714f8634c4d7c70cc042f45074e0565766113fc064f20cd27c986be9c9")
set(DESTINY_MINIAUDIO_DIR "${CMAKE_BINARY_DIR}/_deps/miniaudio-${DESTINY_MINIAUDIO_VERSION}")

if(NOT EXISTS "${DESTINY_MINIAUDIO_DIR}/miniaudio.h")
    file(DOWNLOAD
        "https://raw.githubusercontent.com/mackron/miniaudio/${DESTINY_MINIAUDIO_VERSION}/miniaudio.h"
        "${DESTINY_MINIAUDIO_DIR}/miniaudio.h"
        EXPECTED_HASH SHA256=${DESTINY_MINIAUDIO_SHA256}
        TLS_VERIFY ON
        STATUS _ma_status)
    list(GET _ma_status 0 _ma_code)
    if(NOT _ma_code EQUAL 0)
        file(REMOVE "${DESTINY_MINIAUDIO_DIR}/miniaudio.h")
        message(FATAL_ERROR "miniaudio download failed: ${_ma_status}")
    endif()
endif()
