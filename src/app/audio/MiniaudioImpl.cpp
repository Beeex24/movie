// The one translation unit that compiles miniaudio's implementation.
// Decoding/encoding/generation are disabled: FFmpeg decodes, miniaudio only
// talks to the audio device and provides the lock-free ring buffer.
#define MINIAUDIO_IMPLEMENTATION
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#include "miniaudio.h"
