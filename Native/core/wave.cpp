#include "core/wave.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace pp {
namespace {

struct SliceReader {
    const unsigned char* data = nullptr;
    std::size_t size = 0;
    std::size_t pos = 0;

    SliceReader(const Reader& r, std::size_t offset, std::size_t length)
        : data(length == 0 ? nullptr
                           : reinterpret_cast<const unsigned char*>(r.bytes.data() + offset)),
          size(length) {}

    std::size_t remaining() const noexcept { return size - pos; }

    const unsigned char* take(std::size_t n) {
        require(n <= remaining(), "truncated WAVE chunk");
        const unsigned char* ptr = data + pos;
        pos += n;
        return ptr;
    }

    std::uint16_t u16() {
        const unsigned char* p = take(2);
        return static_cast<std::uint16_t>(
            static_cast<std::uint16_t>(p[0]) | (static_cast<std::uint16_t>(p[1]) << 8));
    }

    std::int16_t i16() { return static_cast<std::int16_t>(u16()); }

    std::uint32_t u32() {
        const unsigned char* p = take(4);
        return static_cast<std::uint32_t>(p[0]) |
               (static_cast<std::uint32_t>(p[1]) << 8) |
               (static_cast<std::uint32_t>(p[2]) << 16) |
               (static_cast<std::uint32_t>(p[3]) << 24);
    }

    std::array<char, 4> fourcc() {
        const unsigned char* p = take(4);
        std::array<char, 4> id{};
        std::memcpy(id.data(), p, 4);
        return id;
    }
};

std::uint32_t readU32(Reader& r) {
    const auto* p = reinterpret_cast<const unsigned char*>(r.take(4));
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

bool fourccEq(const std::array<char, 4>& id, const char (&tag)[5]) noexcept {
    return std::memcmp(id.data(), tag, 4) == 0;
}

void parseFmt(Wave& wave, SliceReader& slice, std::uint32_t chunkSize) {
    require(chunkSize >= 16, "short fmt chunk");
    wave.formatTag = slice.u16();
    wave.channels = slice.u16();
    wave.sampleRate = slice.u32();
    wave.avgBytesPerSec = slice.u32();
    wave.blockAlign = slice.u16();
    wave.bitsPerSample = slice.u16();

    require(wave.channels == 1, "unsupported WAVE channel count");
    require(wave.sampleRate > 0, "invalid WAVE sample rate");
    require(wave.blockAlign > 0, "invalid WAVE block alignment");

    if (wave.formatTag == kWaveFormatPcm) {
        require(wave.bitsPerSample == 16, "unsupported PCM bit depth");
        require(wave.blockAlign == 2, "invalid PCM block alignment");
        require(static_cast<std::uint64_t>(wave.sampleRate) * wave.blockAlign ==
                    wave.avgBytesPerSec,
                "invalid PCM byte rate");
        if (chunkSize == 18) {
            require(slice.u16() == 0, "unexpected PCM fmt extension");
        } else {
            require(chunkSize == 16, "invalid PCM fmt chunk size");
        }
    } else if (wave.formatTag == kWaveFormatAdpcm) {
        require(wave.bitsPerSample == 4, "unsupported ADPCM bit depth");
        require(wave.avgBytesPerSec > 0, "invalid ADPCM byte rate");
        require(chunkSize >= 18, "missing ADPCM fmt extension");
        const std::uint16_t cbSize = slice.u16();
        require(cbSize == 32, "unsupported ADPCM extension size");
        require(chunkSize == 50, "invalid ADPCM fmt chunk size");

        AdpcmFormat fmt{};
        fmt.samplesPerBlock = slice.u16();
        const std::uint16_t numCoef = slice.u16();
        require(numCoef == 7, "unsupported ADPCM coefficient count");
        require(wave.blockAlign >= 7, "invalid ADPCM block alignment");
        const std::uint32_t expectedSamples =
            static_cast<std::uint32_t>(wave.blockAlign - 7u) * 2u + 2u;
        require(fmt.samplesPerBlock == expectedSamples, "invalid ADPCM samples per block");

        for (auto& pair : fmt.coefficients) {
            pair.coef1 = slice.i16();
            pair.coef2 = slice.i16();
        }
        wave.adpcm = fmt;
    } else {
        require(false, "unsupported WAVE format tag");
    }
    require(slice.remaining() == 0, "trailing fmt chunk bytes");
}

void parseInfo(Wave& wave, SliceReader& slice, std::size_t payloadOffset) {
    require(!wave.info.has_value(), "duplicate LIST/INFO chunk");
    wave.info = ByteSpan{payloadOffset + 4, slice.remaining()};
    while (slice.remaining() > 0) {
        require(slice.remaining() >= 8, "truncated INFO subchunk header");
        const auto subId = slice.fourcc();
        const std::uint32_t subSize = slice.u32();
        require(static_cast<std::uint64_t>(subSize) <= static_cast<std::uint64_t>(slice.remaining()),
                "truncated INFO subchunk payload");
        const std::size_t subOffset = payloadOffset + slice.pos;
        const std::size_t subLen = static_cast<std::size_t>(subSize);
        slice.take(subLen);
        // A final odd subchunk must include its pad inside LIST. The outer
        // RIFF stream accounts for its own padding separately.
        if (subLen & 1u) slice.take(1);
        wave.infoEntries.push_back(WaveInfoEntry{subId, ByteSpan{subOffset, subLen}});
    }
}

void parseCue(Wave& wave, SliceReader& slice, std::size_t payloadOffset, std::uint32_t chunkSize) {
    require(!wave.cue.has_value(), "duplicate cue chunk");
    require(chunkSize >= 4, "short cue chunk");
    const std::uint32_t cuePoints = slice.u32();
    const std::uint64_t expectedSize = 4ull + static_cast<std::uint64_t>(cuePoints) * 24ull;
    require(expectedSize == chunkSize, "invalid cue chunk size");
    wave.cue = ByteSpan{payloadOffset, static_cast<std::size_t>(chunkSize)};
}

void parseSmpl(Wave& wave, SliceReader& slice, std::size_t payloadOffset, std::uint32_t chunkSize) {
    require(!wave.smpl.has_value(), "duplicate smpl chunk");
    require(chunkSize >= 36, "short smpl chunk");
    slice.take(28);
    const std::uint32_t sampleLoops = slice.u32();
    const std::uint32_t samplerData = slice.u32();
    const std::uint64_t expectedSize =
        36ull + static_cast<std::uint64_t>(sampleLoops) * 24ull +
        static_cast<std::uint64_t>(samplerData);
    require(expectedSize == chunkSize, "invalid smpl chunk size");
    wave.smpl = ByteSpan{payloadOffset, static_cast<std::size_t>(chunkSize)};
}

} // namespace

std::string_view ByteSpan::view(const Reader& r) const {
    require(offset <= r.bytes.size() && size <= r.bytes.size() - offset, "invalid WAVE byte span");
    return size == 0 ? std::string_view{} : std::string_view(r.bytes.data() + offset, size);
}

Wave::Wave(Reader& r) {
    const std::size_t recordStart = r.pos;
    r.magic("RIFF");
    const std::uint32_t riffSize = readU32(r);
    require(riffSize >= 4, "short RIFF WAVE record");

    const std::size_t avail = r.bytes.size() - r.pos;
    require(static_cast<std::uint64_t>(riffSize) <= static_cast<std::uint64_t>(avail),
            "truncated RIFF record");
    const std::size_t recordEnd = r.pos + static_cast<std::size_t>(riffSize);
    riff = ByteSpan{recordStart, recordEnd - recordStart};
    r.magic("WAVE");

    bool hasFmt = false;
    bool hasData = false;

    while (r.pos < recordEnd) {
        const std::size_t rem = recordEnd - r.pos;
        require(rem >= 8, "truncated RIFF chunk header");

        std::array<char, 4> id{};
        std::memcpy(id.data(), r.take(4), 4);
        const std::uint32_t chunkSize = readU32(r);

        const std::size_t payloadRem = recordEnd - r.pos;
        require(static_cast<std::uint64_t>(chunkSize) <= static_cast<std::uint64_t>(payloadRem),
                "truncated RIFF chunk payload");
        const std::size_t payloadOffset = r.pos;
        const std::size_t payloadSize = static_cast<std::size_t>(chunkSize);
        const std::size_t pad = payloadSize & 1u;
        require(pad <= payloadRem - payloadSize, "truncated RIFF chunk padding");

        SliceReader slice(r, payloadOffset, payloadSize);

        if (fourccEq(id, "fmt ")) {
            require(!hasFmt, "duplicate fmt chunk");
            hasFmt = true;
            parseFmt(*this, slice, chunkSize);
        } else if (fourccEq(id, "data")) {
            require(!hasData, "duplicate data chunk");
            hasData = true;
            data = ByteSpan{payloadOffset, payloadSize};
        } else if (fourccEq(id, "fact")) {
            require(!factFrames.has_value(), "duplicate fact chunk");
            require(chunkSize == 4, "invalid fact chunk size");
            factFrames = slice.u32();
        } else if (fourccEq(id, "LIST")) {
            require(chunkSize >= 4, "short LIST chunk");
            const auto listType = slice.fourcc();
            if (fourccEq(listType, "INFO")) {
                parseInfo(*this, slice, payloadOffset);
            } else {
                ++unknownChunks;
            }
        } else if (fourccEq(id, "acid")) {
            require(!acid.has_value(), "duplicate acid chunk");
            require(chunkSize == 24, "invalid acid chunk size");
            acid = ByteSpan{payloadOffset, payloadSize};
        } else if (fourccEq(id, "cue ")) {
            parseCue(*this, slice, payloadOffset, chunkSize);
        } else if (fourccEq(id, "smpl")) {
            parseSmpl(*this, slice, payloadOffset, chunkSize);
        } else {
            ++unknownChunks;
        }

        r.pos = payloadOffset + payloadSize + pad;
    }

    require(hasFmt, "missing fmt chunk");
    require(hasData, "missing data chunk");
    require(data.size > 0, "empty WAVE data chunk");
    require(data.size % blockAlign == 0, "misaligned WAVE data chunk");

    blockCount = static_cast<std::uint64_t>(data.size / blockAlign);
    if (isPcm()) {
        blockCapacityFrames = blockCount;
        if (factFrames.has_value()) {
            require(*factFrames == blockCapacityFrames, "PCM fact count mismatch");
        }
        sampleFrames = blockCapacityFrames;
        excessFrames = 0;
    } else {
        require(factFrames.has_value(), "missing ADPCM fact chunk");
        blockCapacityFrames = blockCount * static_cast<std::uint64_t>(adpcm->samplesPerBlock);
        const std::uint64_t fact = *factFrames;
        require(fact <= blockCapacityFrames, "ADPCM fact exceeds block capacity");
        excessFrames = blockCapacityFrames - fact;
        require(excessFrames < adpcm->samplesPerBlock, "invalid ADPCM final block frame count");
        sampleFrames = fact;
    }
}

std::uint32_t Wave::finalBlockFrames() const noexcept {
    if (adpcm.has_value()) {
        return static_cast<std::uint32_t>(adpcm->samplesPerBlock - excessFrames);
    }
    return blockCount > 0 ? 1u : 0u;
}

} // namespace pp
