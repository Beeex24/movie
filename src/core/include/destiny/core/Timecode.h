#pragma once

#include "destiny/core/FrameRate.h"
#include "destiny/core/Time.h"

#include <optional>
#include <string>

namespace destiny {

/// Formats a time as non-drop-frame SMPTE-style timecode "HH:MM:SS:FF".
/// Negative times are prefixed with '-'. For NTSC rates the nominal integer
/// rate is used (29.97 -> counts 0..29), i.e. NDF timecode, which drifts from
/// wall-clock time by 0.1%. Drop-frame timecode is planned (see ROADMAP.md).
[[nodiscard]] std::string formatTimecode(Time t, const FrameRate& rate);

/// Parses "HH:MM:SS:FF" (non-drop) back into the frame start time.
/// Returns std::nullopt on malformed input or out-of-range fields.
[[nodiscard]] std::optional<Time> parseTimecode(const std::string& text, const FrameRate& rate);

} // namespace destiny
