#include "destiny/core/Timecode.h"

#include <charconv>
#include <cstdio>
#include <string_view>
#include <tuple>

namespace destiny {

std::string formatTimecode(Time t, const FrameRate& rate)
{
    const auto frameOpt = timeToFrame(t, rate);
    if (!frameOpt) {
        return "--:--:--:--";
    }
    std::int64_t frame = *frameOpt;
    const bool negative = frame < 0;
    // frame >= INT64_MIN + 1 is guaranteed because |ticks| >= |frame| for valid rates.
    if (negative) {
        frame = -frame;
    }

    const std::int64_t fps = rate.nominalFps();
    const std::int64_t ff = frame % fps;
    const std::int64_t totalSeconds = frame / fps;
    const std::int64_t ss = totalSeconds % 60;
    const std::int64_t mm = (totalSeconds / 60) % 60;
    const std::int64_t hh = totalSeconds / 3600;

    char buf[48];
    std::snprintf(buf, sizeof buf, "%s%02lld:%02lld:%02lld:%02lld", negative ? "-" : "",
                  static_cast<long long>(hh), static_cast<long long>(mm),
                  static_cast<long long>(ss), static_cast<long long>(ff));
    return buf;
}

std::optional<Time> parseTimecode(const std::string& text, const FrameRate& rate)
{
    std::string_view sv = text;
    bool negative = false;
    if (!sv.empty() && sv.front() == '-') {
        negative = true;
        sv.remove_prefix(1);
    }

    std::int64_t fields[4] = {};
    for (int i = 0; i < 4; ++i) {
        const char* begin = sv.data();
        const char* end = sv.data() + sv.size();
        const auto [ptr, ec] = std::from_chars(begin, end, fields[i]);
        if (ec != std::errc{} || ptr == begin || fields[i] < 0) {
            return std::nullopt;
        }
        sv.remove_prefix(static_cast<std::size_t>(ptr - begin));
        if (i < 3) {
            if (sv.empty() || sv.front() != ':') {
                return std::nullopt;
            }
            sv.remove_prefix(1);
        }
    }
    if (!sv.empty()) {
        return std::nullopt;
    }

    const std::int64_t fps = rate.nominalFps();
    const auto [hh, mm, ss, ff] = std::tuple{fields[0], fields[1], fields[2], fields[3]};
    if (mm >= 60 || ss >= 60 || ff >= fps || hh > 100'000) {
        return std::nullopt;
    }
    std::int64_t frame = ((hh * 60 + mm) * 60 + ss) * fps + ff;
    if (negative) {
        frame = -frame;
    }
    return frameToTime(frame, rate);
}

} // namespace destiny
