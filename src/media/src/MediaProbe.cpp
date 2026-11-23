#include "destiny/media/MediaProbe.h"

#include "FFmpegUtil.h"

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/pixdesc.h>
}

#include <cmath>
#include <system_error>

namespace destiny::media {

namespace {

using namespace detail;

std::optional<Rational> toRational(AVRational r)
{
    if (r.num <= 0 || r.den <= 0) {
        return std::nullopt;
    }
    return Rational::create(r.num, r.den);
}

std::string codecLongName(AVCodecID id)
{
    const AVCodecDescriptor* d = avcodec_descriptor_get(id);
    return (d && d->long_name) ? d->long_name : "";
}

void fillFrameRate(const AVStream* st, VideoStreamInfo& v)
{
    const auto avg = toRational(st->avg_frame_rate);
    const auto real = toRational(st->r_frame_rate);
    if (avg && real) {
        // Display-only comparison: > 1% apart means the timestamps vary.
        const double a = avg->toDouble();
        const double r = real->toDouble();
        v.variableFrameRate = std::abs(a - r) / r > 0.01;
    }
    // r_frame_rate is usually the exact nominal rate (30000/1001) while
    // avg_frame_rate can be an odd fraction; use it unless the stream is VFR.
    const std::optional<Rational> preferred = (real && !v.variableFrameRate) ? real : avg;
    for (const auto& candidate : {preferred, avg, real}) {
        if (candidate) {
            if (auto fr = FrameRate::fromRational(*candidate)) {
                v.frameRate = fr;
                return;
            }
        }
    }
}

VideoStreamInfo describeVideo(const AVStream* st)
{
    const AVCodecParameters* par = st->codecpar;
    VideoStreamInfo v;
    v.codec = avcodec_get_name(par->codec_id);
    v.codecLongName = codecLongName(par->codec_id);
    v.width = par->width;
    v.height = par->height;
    AVRational sar = par->sample_aspect_ratio;
    if (sar.num <= 0) {
        sar = st->sample_aspect_ratio;
    }
    if (auto r = toRational(sar)) {
        v.sampleAspectRatio = *r;
    }
    fillFrameRate(st, v);
    if (const char* pf = av_get_pix_fmt_name(static_cast<AVPixelFormat>(par->format))) {
        v.pixelFormat = pf;
    }
    v.rotationDegrees = rotationOf(st);
    v.bitRate = par->bit_rate;
    v.frameCount = st->nb_frames;
    return v;
}

AudioStreamInfo describeAudio(const AVStream* st)
{
    const AVCodecParameters* par = st->codecpar;
    AudioStreamInfo a;
    a.codec = avcodec_get_name(par->codec_id);
    a.codecLongName = codecLongName(par->codec_id);
    a.sampleRate = par->sample_rate;
    a.channels = par->ch_layout.nb_channels;
    char layout[128] = {};
    if (av_channel_layout_describe(&par->ch_layout, layout, sizeof layout) > 0) {
        a.channelLayout = layout;
    }
    if (const char* sf = av_get_sample_fmt_name(static_cast<AVSampleFormat>(par->format))) {
        a.sampleFormat = sf;
    }
    a.bitRate = par->bit_rate;
    return a;
}

} // namespace

ProbeResult probeMedia(const std::filesystem::path& path, const std::atomic<bool>* cancel)
{
    ProbeResult result;

    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) {
        result.error = ec ? ec.message() : "ファイルが見つかりません";
        return result;
    }

    OpenResult opened = openInput(path, cancel);
    if (!opened.ctx) {
        result.cancelled = opened.cancelled;
        result.error = opened.error;
        return result;
    }
    AVFormatContext* fmt = opened.ctx.get();

    MediaInfo info;
    info.containerName = fmt->iformat->name ? fmt->iformat->name : "";
    info.containerLongName = fmt->iformat->long_name ? fmt->iformat->long_name : "";
    info.fileSize = std::filesystem::file_size(path, ec);
    info.bitRate = fmt->bit_rate;

    const int videoIndex = findVideoStream(fmt);
    const int coverIndex = findAttachedPicture(fmt);
    const int audioIndex = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);

    for (unsigned i = 0; i < fmt->nb_streams; ++i) {
        const AVStream* st = fmt->streams[i];
        if (st->codecpar->codec_type == AVMEDIA_TYPE_VIDEO && !(st->disposition & AV_DISPOSITION_ATTACHED_PIC)) {
            ++info.videoStreamCount;
        } else if (st->codecpar->codec_type == AVMEDIA_TYPE_AUDIO) {
            ++info.audioStreamCount;
        }
    }
    info.hasAttachedPicture = coverIndex >= 0;

    if (videoIndex >= 0) {
        info.video = describeVideo(fmt->streams[videoIndex]);
    }
    if (audioIndex >= 0) {
        info.audio = describeAudio(fmt->streams[audioIndex]);
    }

    if (isImageFormat(fmt) && info.video) {
        info.kind = MediaKind::Image;
        info.video->frameRate.reset();
        info.video->variableFrameRate = false;
    } else if (info.video) {
        info.kind = MediaKind::Video;
    } else if (info.audio) {
        info.kind = MediaKind::Audio;
    } else {
        result.error = "映像・音声のストリームが見つかりません";
        return result;
    }

    if (info.kind != MediaKind::Image && fmt->duration != AV_NOPTS_VALUE && fmt->duration > 0) {
        info.duration = Time::fromTimeBase(fmt->duration, *Rational::create(1, AV_TIME_BASE));
    }

    result.info = std::move(info);
    return result;
}

} // namespace destiny::media
