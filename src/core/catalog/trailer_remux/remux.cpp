#include "remux.h"
#include "fmp4_input.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/avutil.h>
#include <libavutil/mathematics.h>
}

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstring>
#include <limits>
#include <new>

#if !((LIBAVFORMAT_VERSION_MAJOR == 60 && LIBAVCODEC_VERSION_MAJOR == 60 && LIBAVUTIL_VERSION_MAJOR == 58) ||          \
      (LIBAVFORMAT_VERSION_MAJOR == 61 && LIBAVCODEC_VERSION_MAJOR == 61 && LIBAVUTIL_VERSION_MAJOR == 59))
#error Unsupported FFmpeg major versions
#endif

namespace arachnel::core::trailer_remux {
namespace {
constexpr std::size_t kMaxBytes = 160U * 1024U * 1024U;
constexpr int kBufferSize = 32768;

bool subtract(std::int64_t& value, std::int64_t amount)
{
    if ((amount > 0 && value < INT64_MIN + amount) || (amount < 0 && value > INT64_MAX + amount))
        return false;
    value -= amount;
    return true;
}

struct Memory
{
    std::span<const std::uint8_t> input;
    std::vector<std::uint8_t> output;
    std::int64_t pos = 0;
    const std::atomic_bool* cancel = nullptr;
    std::size_t limit = kMaxBytes;
};

bool cancelled(const std::atomic_bool* flag)
{
    return flag && flag->load();
}

int interrupt(void* opaque)
{
    return cancelled(static_cast<const std::atomic_bool*>(opaque)) ? 1 : 0;
}

int readMemory(void* opaque, std::uint8_t* dst, int size)
{
    auto& m = *static_cast<Memory*>(opaque);
    if (cancelled(m.cancel))
        return AVERROR_EXIT;
    if (size <= 0 || m.pos < 0 || static_cast<std::size_t>(m.pos) >= m.input.size())
        return AVERROR_EOF;
    const auto count = std::min<std::size_t>(size, m.input.size() - static_cast<std::size_t>(m.pos));
    std::memcpy(dst, m.input.data() + m.pos, count);
    m.pos += static_cast<std::int64_t>(count);
    return static_cast<int>(count);
}

#if LIBAVFORMAT_VERSION_MAJOR >= 61
int writeMemory(void* opaque, const std::uint8_t* src, int size)
#else
int writeMemory(void* opaque, std::uint8_t* src, int size)
#endif
{
    auto& m = *static_cast<Memory*>(opaque);
    if (cancelled(m.cancel))
        return AVERROR_EXIT;
    if (size == 0)
        return 0;
    if (size < 0 || m.pos < 0 || static_cast<std::uint64_t>(m.pos) + size > m.limit)
        return AVERROR(ENOSPC);
    const auto end = static_cast<std::size_t>(m.pos) + static_cast<std::size_t>(size);
    try {
        if (end > m.output.size())
            m.output.resize(end);
    } catch (const std::bad_alloc&) {
        return AVERROR(ENOMEM);
    }
    std::memcpy(m.output.data() + m.pos, src, size);
    m.pos = static_cast<std::int64_t>(end);
    return size;
}

std::int64_t seekMemory(void* opaque, std::int64_t offset, int whence)
{
    auto& m = *static_cast<Memory*>(opaque);
    if (cancelled(m.cancel))
        return AVERROR_EXIT;
    const auto length = static_cast<std::int64_t>(m.input.empty() ? m.output.size() : m.input.size());
    if (whence == AVSEEK_SIZE)
        return length;
    whence &= ~AVSEEK_FORCE;
    std::int64_t base = whence == SEEK_SET ? 0 : whence == SEEK_CUR ? m.pos : whence == SEEK_END ? length : -1;
    if (base < 0 || offset < -base || offset > static_cast<std::int64_t>(m.limit) - base)
        return AVERROR(EINVAL);
    m.pos = base + offset;
    return m.pos;
}

int denyOpen(AVFormatContext*, AVIOContext**, const char*, int, AVDictionary**)
{
    return AVERROR(EACCES);
}

struct Reader
{
    Memory memory;
    AVFormatContext* format = nullptr;
    AVIOContext* io = nullptr;
    AVPacket* packet = nullptr;
    int outputIndex = -1;
    bool eof = false;
    std::int64_t lastDtsEnd = AV_NOPTS_VALUE;
    std::int64_t firstPts = AV_NOPTS_VALUE;
    std::int64_t lastEnd = AV_NOPTS_VALUE;

    ~Reader()
    {
        av_packet_free(&packet);
        avformat_close_input(&format);
        if (io) {
            av_freep(&io->buffer);
            avio_context_free(&io);
        }
    }
};

struct Writer
{
    Memory memory;
    AVFormatContext* format = nullptr;
    AVIOContext* io = nullptr;
    ~Writer()
    {
        if (format) {
            format->pb = nullptr;
            avformat_free_context(format);
        }
        if (io) {
            av_freep(&io->buffer);
            avio_context_free(&io);
        }
    }
};

AVIOContext* makeIo(Memory& memory, bool writing)
{
    auto* buffer = static_cast<unsigned char*>(av_malloc(kBufferSize));
    if (!buffer)
        return nullptr;
    auto* io = avio_alloc_context(buffer, kBufferSize, writing ? 1 : 0, &memory, writing ? nullptr : readMemory,
                                  writing ? writeMemory : nullptr, seekMemory);
    if (!io)
        av_free(buffer);
    return io;
}

bool openReader(Reader& reader, std::span<const std::uint8_t> bytes, AVMediaType expected, AVCodecID codec,
                const std::atomic_bool* cancel)
{
    reader.memory.input = bytes;
    reader.memory.cancel = cancel;
    reader.io = makeIo(reader.memory, false);
    reader.format = avformat_alloc_context();
    if (!reader.io || !reader.format)
        return false;
    reader.format->pb = reader.io;
    reader.format->flags |= AVFMT_FLAG_CUSTOM_IO;
    reader.format->io_open = denyOpen;
    reader.format->interrupt_callback = {interrupt, const_cast<std::atomic_bool*>(cancel)};
    const AVInputFormat* mov = av_find_input_format("mov");
    if (!mov || avformat_open_input(&reader.format, nullptr, mov, nullptr) < 0)
        return false;
    if (avformat_find_stream_info(reader.format, nullptr) < 0 || reader.format->nb_streams != 1)
        return false;
    const AVCodecParameters* p = reader.format->streams[0]->codecpar;
    if (p->codec_type != expected || p->codec_id != codec)
        return false;
    reader.packet = av_packet_alloc();
    return reader.packet != nullptr;
}

bool advance(Reader& r)
{
    av_packet_unref(r.packet);
    const int err = av_read_frame(r.format, r.packet);
    if (err == AVERROR_EOF) {
        r.eof = true;
        return !r.io->error || r.io->error == AVERROR_EOF;
    }
    if (err < 0 || r.packet->stream_index != 0 || r.packet->pts == AV_NOPTS_VALUE || r.packet->dts == AV_NOPTS_VALUE)
        return false;
    return true;
}

std::int64_t toUs(std::int64_t value, AVRational base)
{
    return av_rescale_q(value, base, AV_TIME_BASE_Q);
}

} // namespace

Result remux(const Input& input, const std::atomic_bool* cancel)
{
    Result result;
    if (cancelled(cancel)) {
        result.error = Error::Cancelled;
        return result;
    }
    if (input.maxOutputBytes == 0 || input.maxOutputBytes > kMaxBytes || input.video.empty() ||
        input.audioExpected != !input.audio.empty() || input.video.size() > kMaxBytes ||
        input.audio.size() > kMaxBytes - input.video.size() || input.durationUs <= 0 ||
        input.durationUs > 60LL * 60 * AV_TIME_BASE) {
        result.error = Error::InvalidInput;
        return result;
    }
    if (!detail::fragmented(input.video, cancel) || (input.audioExpected && !detail::fragmented(input.audio, cancel))) {
        result.error = cancelled(cancel) ? Error::Cancelled : Error::Unsupported;
        return result;
    }
    if (avformat_version() != LIBAVFORMAT_VERSION_INT || avcodec_version() != LIBAVCODEC_VERSION_INT ||
        avutil_version() != LIBAVUTIL_VERSION_INT) {
        result.error = Error::Unavailable;
        return result;
    }
    Reader video, audio;
    if (!openReader(video, input.video, AVMEDIA_TYPE_VIDEO, AV_CODEC_ID_H264, cancel) ||
        (input.audioExpected && !openReader(audio, input.audio, AVMEDIA_TYPE_AUDIO, AV_CODEC_ID_AAC, cancel))) {
        result.error = cancelled(cancel) ? Error::Cancelled : Error::Unsupported;
        return result;
    }
    Reader* readers[] = {&video, &audio};
    const int count = input.audioExpected ? 2 : 1;
    std::int64_t origin = std::numeric_limits<std::int64_t>::max();
    for (int i = 0; i < count; ++i) {
        if (readers[i]->format->start_time == AV_NOPTS_VALUE) {
            result.error = Error::Unsupported;
            return result;
        }
        origin = std::min(origin, readers[i]->format->start_time);
    }
    constexpr std::int64_t kMaxTimestamp = 48LL * 60 * 60 * AV_TIME_BASE;
    if (origin < -kMaxTimestamp || origin > kMaxTimestamp) {
        result.error = Error::Unsupported;
        return result;
    }
    Writer output;
    output.memory.cancel = cancel;
    output.memory.limit = input.maxOutputBytes;
    if (avformat_alloc_output_context2(&output.format, nullptr, "mp4", nullptr) < 0 || !output.format)
        return result;
    output.io = makeIo(output.memory, true);
    if (!output.io)
        return result;
    output.format->pb = output.io;
    output.format->flags |= AVFMT_FLAG_CUSTOM_IO;
    output.format->io_open = denyOpen;
    for (int i = 0; i < count; ++i) {
        AVStream* dest = avformat_new_stream(output.format, nullptr);
        AVStream* src = readers[i]->format->streams[0];
        if (!dest || avcodec_parameters_copy(dest->codecpar, src->codecpar) < 0)
            return result;
        dest->codecpar->codec_tag = 0;
        dest->time_base = src->time_base;
        readers[i]->outputIndex = dest->index;
    }
    if (avformat_write_header(output.format, nullptr) < 0)
        return result;
    for (int i = 0; i < count; ++i) {
        if (!advance(*readers[i])) {
            result.error = cancelled(cancel) ? Error::Cancelled : Error::Incomplete;
            return result;
        }
    }
    while (!video.eof || (input.audioExpected && !audio.eof)) {
        if (cancelled(cancel)) {
            result.error = Error::Cancelled;
            return result;
        }
        Reader* r = video.eof ? &audio : &video;
        if (input.audioExpected && !video.eof && !audio.eof &&
            av_compare_ts(audio.packet->dts, audio.format->streams[0]->time_base, video.packet->dts,
                          video.format->streams[0]->time_base) < 0)
            r = &audio;
        AVPacket* p = r->packet;
        for (int i = 0; i < p->side_data_elems; ++i) {
            const auto type = p->side_data[i].type;
            if (type == AV_PKT_DATA_ENCRYPTION_INFO || type == AV_PKT_DATA_ENCRYPTION_INIT_INFO ||
                type == AV_PKT_DATA_NEW_EXTRADATA || type == AV_PKT_DATA_PARAM_CHANGE) {
                result.error = Error::Unsupported;
                return result;
            }
        }
        AVStream* src = r->format->streams[0];
        AVStream* dst = output.format->streams[r->outputIndex];
        if (p->duration <= 0 && src->codecpar->codec_type == AVMEDIA_TYPE_AUDIO && src->codecpar->sample_rate > 0) {
            const int samples = av_get_audio_frame_duration2(src->codecpar, p->size);
            if (samples > 0)
                p->duration = av_rescale_q(samples, AVRational{1, src->codecpar->sample_rate}, src->time_base);
        }
        if (p->pts == AV_NOPTS_VALUE || p->dts == AV_NOPTS_VALUE || p->duration <= 0) {
            result.error = Error::Incomplete;
            return result;
        }
        const auto ptsUs = toUs(p->pts, src->time_base);
        const auto dtsUs = toUs(p->dts, src->time_base);
        const auto durationUs = toUs(p->duration, src->time_base);
        if (ptsUs < -kMaxTimestamp || ptsUs > kMaxTimestamp || dtsUs < -kMaxTimestamp || dtsUs > kMaxTimestamp ||
            durationUs <= 0 || durationUs > 10 * AV_TIME_BASE) {
            result.error = Error::Unsupported;
            return result;
        }
        const auto dts = dtsUs - origin;
        const auto pts = ptsUs - origin;
        const auto end = pts + durationUs;
        if (r->firstPts == AV_NOPTS_VALUE || pts < r->firstPts)
            r->firstPts = pts;
        if (r->lastDtsEnd != AV_NOPTS_VALUE && (dts - r->lastDtsEnd > 500000 || dts + 250000 < r->lastDtsEnd)) {
            result.error = Error::Incomplete;
            return result;
        }
        r->lastDtsEnd = dts + durationUs;
        if (r->lastEnd == AV_NOPTS_VALUE || end > r->lastEnd)
            r->lastEnd = end;
        const auto start = av_rescale_q(origin, AV_TIME_BASE_Q, src->time_base);
        if (!subtract(p->pts, start) || !subtract(p->dts, start)) {
            result.error = Error::Unsupported;
            return result;
        }
        av_packet_rescale_ts(p, src->time_base, dst->time_base);
        p->stream_index = r->outputIndex;
        p->pos = -1;
        if (av_interleaved_write_frame(output.format, p) < 0 || !advance(*r)) {
            result.error = cancelled(cancel) ? Error::Cancelled : Error::Incomplete;
            return result;
        }
    }
    for (int i = 0; i < count; ++i) {
        if (readers[i]->firstPts == AV_NOPTS_VALUE || readers[i]->firstPts < -250000 || readers[i]->firstPts > 250000 ||
            readers[i]->lastEnd == AV_NOPTS_VALUE || readers[i]->lastEnd + 250000 < input.durationUs ||
            readers[i]->lastEnd > input.durationUs + 250000) {
            result.error = Error::Incomplete;
            return result;
        }
    }
    if (av_write_trailer(output.format) < 0) {
        if (cancelled(cancel))
            result.error = Error::Cancelled;
        return result;
    }
    avio_flush(output.io);
    if (output.io->error < 0 || output.memory.output.empty()) {
        if (cancelled(cancel))
            result.error = Error::Cancelled;
        return result;
    }
    result.error = Error::None;
    result.mp4 = std::move(output.memory.output);
    return result;
}

} // namespace arachnel::core::trailer_remux
