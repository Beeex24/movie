#include "destiny/media/MediaWriter.h"

#include "FFmpegUtil.h"
#include "destiny/media/FFmpegInfo.h"

extern "C" {
#include <libavutil/channel_layout.h>
#include <libavutil/imgutils.h>
#include <libavutil/opt.h>
}

#include <algorithm>
#include <cmath>
#include <cstring>

namespace destiny::media {

using namespace detail;

namespace {

struct KnownEncoder {
    const char* name;
    const char* label;
    bool hardware;
    bool gplOnly;
};

// Order = preference. GPU encoders are fast and LGPL-compatible wrappers of
// vendor drivers; Media Foundation ships with Windows; OpenH264 is BSD.
constexpr KnownEncoder kKnown[] = {
    {"h264_nvenc", "NVIDIA NVENC（GPU）", true, false},
    {"h264_qsv", "Intel Quick Sync Video（GPU）", true, false},
    {"h264_amf", "AMD AMF（GPU）", true, false},
    {"h264_mf", "Windows Media Foundation", false, false},
    {"libopenh264", "OpenH264（Cisco）", false, false},
    {"libx264", "x264（GPL・開発用ビルドのみ）", false, true},
};

/// Pixel format the encoder takes: the GPU/Media Foundation wrappers want
/// NV12, the software encoders planar 4:2:0.
AVPixelFormat pixelFormatFor(const std::string& encoder)
{
    if (encoder == "h264_mf" || encoder == "h264_qsv") {
        return AV_PIX_FMT_NV12;
    }
    return AV_PIX_FMT_YUV420P;
}

struct OutputDeleter {
    void operator()(AVFormatContext* ctx) const noexcept
    {
        if (ctx) {
            if (ctx->pb && !(ctx->oformat->flags & AVFMT_NOFILE)) {
                avio_closep(&ctx->pb);
            }
            avformat_free_context(ctx);
        }
    }
};

} // namespace

EncoderOptions nvencOptions(const NvencSettings& s, int videoBitrateKbps)
{
    EncoderOptions o;
    o.emplace_back("preset", "p" + std::to_string(std::clamp(s.preset, 1, 7)));
    o.emplace_back("tune", "hq");
    o.emplace_back("rc", "vbr");
    if (s.rateControl == NvencSettings::RateControl::ConstantQuality) {
        o.emplace_back("cq", std::to_string(std::clamp(s.quality, 1, 51)));
        o.emplace_back("b", "0"); // no target: quality decides the size
    } else {
        const long long kbps = std::max(100, videoBitrateKbps);
        o.emplace_back("b", std::to_string(kbps * 1000));
        o.emplace_back("maxrate", std::to_string(kbps * 1500)); // peaks up to 1.5x
        o.emplace_back("bufsize", std::to_string(kbps * 2000));
    }
    o.emplace_back("bf", std::to_string(std::clamp(s.bFrames, 0, 4)));
    const char* multipass = s.multipass == NvencSettings::Multipass::Off               ? "disabled"
                            : s.multipass == NvencSettings::Multipass::QuarterResolution ? "qres"
                                                                                         : "fullres";
    o.emplace_back("multipass", multipass);
    o.emplace_back("spatial_aq", s.spatialAq ? "1" : "0");
    o.emplace_back("profile", "high");
    return o;
}

std::vector<H264Encoder> orderH264Encoders(const std::vector<std::string>& available, bool gplBuild)
{
    std::vector<H264Encoder> out;
    for (const auto& k : kKnown) {
        if (k.gplOnly && !gplBuild) {
            continue;
        }
        if (std::find(available.begin(), available.end(), k.name) != available.end()) {
            out.push_back({k.name, k.label, k.hardware});
        }
    }
    return out;
}

std::vector<H264Encoder> availableH264Encoders()
{
    std::vector<std::string> present;
    for (const auto& k : kKnown) {
        if (avcodec_find_encoder_by_name(k.name)) {
            present.emplace_back(k.name);
        }
    }
    return orderH264Encoders(present, ffmpegLicense() == FFmpegLicense::GPL);
}

struct MediaWriter::Impl {
    std::unique_ptr<AVFormatContext, OutputDeleter> oc;
    CodecContextPtr video;
    CodecContextPtr audio;
    AVStream* videoStream = nullptr;
    AVStream* audioStream = nullptr;
    SwsPtr sws;
    FramePtr yuv;
    PacketPtr packet;
    std::string encoderName;
    int width = 0;
    int height = 0;
    std::int64_t videoPts = 0;
    std::int64_t audioPts = 0;
    std::vector<float> audioBuffer; // interleaved, not yet encoded
    bool headerWritten = false;
    bool finished = false;

    bool fail(std::string* error, const std::string& what, int code)
    {
        if (error) {
            *error = what + "（" + errorString(code) + "）";
        }
        return false;
    }

    /// Receives every pending packet of `ctx` and writes it.
    bool drain(AVCodecContext* ctx, AVStream* stream, std::string* error)
    {
        while (true) {
            const int r = avcodec_receive_packet(ctx, packet.get());
            if (r == AVERROR(EAGAIN) || r == AVERROR_EOF) {
                return true;
            }
            if (r < 0) {
                return fail(error, "エンコードに失敗しました", r);
            }
            av_packet_rescale_ts(packet.get(), ctx->time_base, stream->time_base);
            packet->stream_index = stream->index;
            const int w = av_interleaved_write_frame(oc.get(), packet.get());
            av_packet_unref(packet.get());
            if (w < 0) {
                return fail(error, "ファイルに書き込めませんでした（ディスクの空き容量や書き込み権限を確認してください）", w);
            }
        }
    }

    bool encodeAudioFrame(std::int64_t samples, std::string* error)
    {
        FramePtr f(av_frame_alloc());
        f->format = AV_SAMPLE_FMT_FLTP;
        f->nb_samples = static_cast<int>(samples);
        f->sample_rate = audio->sample_rate;
        av_channel_layout_copy(&f->ch_layout, &audio->ch_layout);
        if (const int r = av_frame_get_buffer(f.get(), 0); r < 0) {
            return fail(error, "音声のバッファを確保できません", r);
        }
        auto* left = reinterpret_cast<float*>(f->data[0]);
        auto* right = reinterpret_cast<float*>(f->data[1]);
        for (std::int64_t i = 0; i < samples; ++i) {
            left[i] = audioBuffer[static_cast<std::size_t>(i * 2)];
            right[i] = audioBuffer[static_cast<std::size_t>(i * 2 + 1)];
        }
        audioBuffer.erase(audioBuffer.begin(), audioBuffer.begin() + samples * 2);
        f->pts = audioPts;
        audioPts += samples;
        if (const int r = avcodec_send_frame(audio.get(), f.get()); r < 0) {
            return fail(error, "音声のエンコードに失敗しました", r);
        }
        return drain(audio.get(), audioStream, error);
    }
};

MediaWriter::MediaWriter() : d(std::make_unique<Impl>()) {}

MediaWriter::~MediaWriter()
{
    // Without finish() the file is incomplete; just close it.
    if (d && d->oc && d->headerWritten && !d->finished) {
        av_write_trailer(d->oc.get()); // best effort, makes the partial file at least parseable
    }
}

std::unique_ptr<MediaWriter> MediaWriter::open(const WriterSettings& s, std::string* error)
{
    auto setError = [&](std::string message) {
        if (error) {
            *error = std::move(message);
        }
        return nullptr;
    };
    if (s.width <= 0 || s.height <= 0 || s.width % 2 != 0 || s.height % 2 != 0) {
        return setError("解像度は幅・高さとも 2 の倍数で指定してください");
    }
    std::unique_ptr<MediaWriter> w(new MediaWriter());
    Impl& d = *w->d;
    d.width = s.width;
    d.height = s.height;
    d.packet.reset(av_packet_alloc());

    AVFormatContext* raw = nullptr;
    const std::string url = toUtf8(s.path);
    if (const int r = avformat_alloc_output_context2(&raw, nullptr, "mp4", url.c_str()); r < 0 || !raw) {
        return setError("MP4 の出力を準備できません（" + errorString(r) + "）");
    }
    d.oc.reset(raw);

    // ---- video: try encoders in order of preference ----
    std::vector<std::string> names;
    if (!s.encoder.empty()) {
        names.push_back(s.encoder);
    } else {
        for (const auto& e : availableH264Encoders()) {
            names.push_back(e.name);
        }
    }
    if (names.empty()) {
        return setError("この FFmpeg には使える H.264 エンコーダがありません");
    }
    const AVRational timeBase{static_cast<int>(s.frameRate.den()), static_cast<int>(s.frameRate.num())};
    std::string tried;
    for (const auto& name : names) {
        const AVCodec* codec = avcodec_find_encoder_by_name(name.c_str());
        if (!codec) {
            tried += "\n・" + name + "：見つかりません";
            continue;
        }
        CodecContextPtr ctx(avcodec_alloc_context3(codec));
        ctx->width = s.width;
        ctx->height = s.height;
        ctx->time_base = timeBase;
        ctx->framerate = AVRational{static_cast<int>(s.frameRate.num()), static_cast<int>(s.frameRate.den())};
        ctx->sample_aspect_ratio = AVRational{1, 1};
        ctx->pix_fmt = pixelFormatFor(name);
        ctx->bit_rate = static_cast<std::int64_t>(s.videoBitrateKbps) * 1000;
        ctx->gop_size = std::max(1, static_cast<int>(std::lround(s.frameRate.rational().toDouble() * 2.0)));
        ctx->color_primaries = AVCOL_PRI_BT709;
        ctx->color_trc = AVCOL_TRC_BT709;
        ctx->colorspace = AVCOL_SPC_BT709;
        ctx->color_range = AVCOL_RANGE_MPEG;
        if (d.oc->oformat->flags & AVFMT_GLOBALHEADER) {
            ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        }
        AVDictionary* opts = nullptr;
        if (name == "libx264") {
            av_dict_set(&opts, "preset", "medium", 0);
        } else if (name == "h264_nvenc") {
            av_dict_set(&opts, "preset", "p5", 0);
        }
        // Caller's options for this encoder override the defaults above.
        if (const auto extra = s.encoderOptions.find(name); extra != s.encoderOptions.end()) {
            for (const auto& [key, value] : extra->second) {
                av_dict_set(&opts, key.c_str(), value.c_str(), 0);
            }
        }
        const int r = avcodec_open2(ctx.get(), codec, &opts);
        // Options left in the dictionary were not understood (older FFmpeg / driver).
        for (const AVDictionaryEntry* e = nullptr; (e = av_dict_get(opts, "", e, AV_DICT_IGNORE_SUFFIX));) {
            av_log(nullptr, AV_LOG_WARNING, "%s: option not supported: %s=%s\n", name.c_str(), e->key, e->value);
        }
        av_dict_free(&opts);
        if (r < 0) {
            tried += "\n・" + name + "：" + errorString(r);
            continue;
        }
        d.video = std::move(ctx);
        d.encoderName = name;
        break;
    }
    if (!d.video) {
        return setError("H.264 エンコーダを開けませんでした。" + tried);
    }
    d.videoStream = avformat_new_stream(d.oc.get(), nullptr);
    d.videoStream->time_base = d.video->time_base;
    d.videoStream->avg_frame_rate = d.video->framerate;
    avcodec_parameters_from_context(d.videoStream->codecpar, d.video.get());

    d.sws.reset(sws_getContext(s.width, s.height, AV_PIX_FMT_RGBA, s.width, s.height, d.video->pix_fmt,
                               SWS_BICUBIC | SWS_ACCURATE_RND | SWS_FULL_CHR_H_INT, nullptr, nullptr, nullptr));
    if (!d.sws) {
        return setError("色の変換を準備できません");
    }
    // Full-range RGB in, BT.709 limited-range YUV out.
    const int* bt709 = sws_getCoefficients(SWS_CS_ITU709);
    sws_setColorspaceDetails(d.sws.get(), bt709, 1, bt709, 0, 0, 1 << 16, 1 << 16);
    d.yuv.reset(av_frame_alloc());
    d.yuv->format = d.video->pix_fmt;
    d.yuv->width = s.width;
    d.yuv->height = s.height;
    if (const int r = av_frame_get_buffer(d.yuv.get(), 0); r < 0) {
        return setError("映像のバッファを確保できません（" + errorString(r) + "）");
    }

    // ---- audio: FFmpeg's native AAC encoder (LGPL) ----
    if (s.audio) {
        const AVCodec* aac = avcodec_find_encoder_by_name("aac");
        if (!aac) {
            return setError("AAC エンコーダが見つかりません");
        }
        CodecContextPtr ctx(avcodec_alloc_context3(aac));
        ctx->sample_fmt = AV_SAMPLE_FMT_FLTP;
        ctx->sample_rate = s.sampleRate;
        AVChannelLayout stereo = AV_CHANNEL_LAYOUT_STEREO;
        av_channel_layout_copy(&ctx->ch_layout, &stereo);
        ctx->bit_rate = static_cast<std::int64_t>(s.audioBitrateKbps) * 1000;
        ctx->time_base = AVRational{1, s.sampleRate};
        if (d.oc->oformat->flags & AVFMT_GLOBALHEADER) {
            ctx->flags |= AV_CODEC_FLAG_GLOBAL_HEADER;
        }
        if (const int r = avcodec_open2(ctx.get(), aac, nullptr); r < 0) {
            return setError("AAC エンコーダを開けません（" + errorString(r) + "）");
        }
        d.audio = std::move(ctx);
        d.audioStream = avformat_new_stream(d.oc.get(), nullptr);
        d.audioStream->time_base = d.audio->time_base;
        avcodec_parameters_from_context(d.audioStream->codecpar, d.audio.get());
    }

    // ---- file ----
    if (!(d.oc->oformat->flags & AVFMT_NOFILE)) {
        if (const int r = avio_open(&d.oc->pb, url.c_str(), AVIO_FLAG_WRITE); r < 0) {
            return setError("ファイルを作成できません。保存先と書き込み権限を確認してください（" + errorString(r) + "）");
        }
    }
    av_dict_set(&d.oc->metadata, "encoder", "Destiny", 0);
    AVDictionary* muxOpts = nullptr;
    av_dict_set(&muxOpts, "movflags", "+faststart", 0); // index at the front: plays while downloading
    const int r = avformat_write_header(d.oc.get(), &muxOpts);
    av_dict_free(&muxOpts);
    if (r < 0) {
        return setError("ファイルの書き込みを始められません（" + errorString(r) + "）");
    }
    d.headerWritten = true;
    return w;
}

bool MediaWriter::writeVideo(const RgbaImage& frame, std::string* error)
{
    if (frame.width != d->width || frame.height != d->height || frame.empty()) {
        if (error) {
            *error = "映像の大きさが出力の設定と違います";
        }
        return false;
    }
    if (const int r = av_frame_make_writable(d->yuv.get()); r < 0) {
        return d->fail(error, "映像のバッファを確保できません", r);
    }
    const std::uint8_t* src[1] = {frame.pixels.data()};
    const int srcStride[1] = {frame.width * 4};
    sws_scale(d->sws.get(), src, srcStride, 0, frame.height, d->yuv->data, d->yuv->linesize);
    d->yuv->pts = d->videoPts++;
    if (const int r = avcodec_send_frame(d->video.get(), d->yuv.get()); r < 0) {
        return d->fail(error, "映像のエンコードに失敗しました", r);
    }
    return d->drain(d->video.get(), d->videoStream, error);
}

bool MediaWriter::writeAudio(const float* interleaved, std::int64_t frames, std::string* error)
{
    if (!d->audio || frames <= 0) {
        return true;
    }
    d->audioBuffer.insert(d->audioBuffer.end(), interleaved, interleaved + frames * 2);
    const std::int64_t chunk = d->audio->frame_size > 0 ? d->audio->frame_size : 1024;
    while (static_cast<std::int64_t>(d->audioBuffer.size()) / 2 >= chunk) {
        if (!d->encodeAudioFrame(chunk, error)) {
            return false;
        }
    }
    return true;
}

bool MediaWriter::finish(std::string* error)
{
    if (d->finished) {
        return true;
    }
    if (d->audio) {
        if (!d->audioBuffer.empty() && !d->encodeAudioFrame(static_cast<std::int64_t>(d->audioBuffer.size()) / 2, error)) {
            return false; // the last frame may be shorter
        }
        avcodec_send_frame(d->audio.get(), nullptr);
        if (!d->drain(d->audio.get(), d->audioStream, error)) {
            return false;
        }
    }
    avcodec_send_frame(d->video.get(), nullptr);
    if (!d->drain(d->video.get(), d->videoStream, error)) {
        return false;
    }
    if (const int r = av_write_trailer(d->oc.get()); r < 0) {
        return d->fail(error, "ファイルを完成できませんでした", r);
    }
    d->finished = true;
    if (const int r = avio_closep(&d->oc->pb); r < 0) {
        return d->fail(error, "ファイルを閉じられませんでした", r);
    }
    return true;
}

const std::string& MediaWriter::videoEncoderName() const noexcept
{
    return d->encoderName;
}

std::int64_t MediaWriter::videoFramesWritten() const noexcept
{
    return d->videoPts;
}

std::int64_t MediaWriter::audioSamplesWritten() const noexcept
{
    return d->audioPts + static_cast<std::int64_t>(d->audioBuffer.size()) / 2;
}

} // namespace destiny::media
