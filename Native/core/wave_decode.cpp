#include "core/wave_decode.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>
#include <vector>

namespace pp {
namespace {

constexpr std::array<std::int32_t, 16> kAdpcmAdaptationTable = {
    230, 230, 230, 230, 307, 409, 512, 614,
    768, 614, 512, 409, 307, 230, 230, 230,
};

struct ValidatedWaveLayout {
    std::uint64_t blockCount = 0;
    std::uint32_t framesPerBlock = 0;
    std::uint32_t finalBlockFrames = 0;
};

std::string_view readerBytes(const Reader& reader) noexcept {
    return reader.bytes.empty()
               ? std::string_view{}
               : std::string_view(reader.bytes.data(), reader.bytes.size());
}

std::uint16_t readU16LE(const unsigned char* p) noexcept {
    return static_cast<std::uint16_t>(
        static_cast<std::uint16_t>(p[0]) |
        static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[1]) << 8u));
}

std::uint32_t readU32LE(const unsigned char* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8u) |
           (static_cast<std::uint32_t>(p[2]) << 16u) |
           (static_cast<std::uint32_t>(p[3]) << 24u);
}

// Convert unsigned 16-bit two's complement bit pattern to signed int16_t without
// implementation-defined signed narrowing in C++17.
std::int16_t decodeSigned16(std::uint16_t raw) noexcept {
    if (raw <= 0x7FFFu) {
        return static_cast<std::int16_t>(raw);
    }
    return static_cast<std::int16_t>(static_cast<std::int32_t>(raw) - 65536);
}

std::int16_t readI16LE(const unsigned char* p) noexcept {
    return decodeSigned16(readU16LE(p));
}

std::int32_t decodeAdpcmNibble(std::uint8_t nibble) noexcept {
    const std::uint8_t masked = static_cast<std::uint8_t>(nibble & 0x0Fu);
    return masked < 8u ? static_cast<std::int32_t>(masked)
                       : static_cast<std::int32_t>(masked) - 16;
}

std::int16_t clampToInt16(std::int64_t value) noexcept {
    if (value > 32767) return 32767;
    if (value < -32768) return -32768;
    return static_cast<std::int16_t>(value);
}

ValidatedWaveLayout validateWaveForDecode(const Wave& wave, std::string_view bytes) {
    require(bytes.empty() || bytes.data() != nullptr, "null WAVE storage");
    require(wave.channels == 1, "unsupported WAVE channel count");
    require(wave.sampleRate > 0, "invalid WAVE sample rate");
    require(wave.blockAlign > 0, "invalid WAVE block alignment");

    require(wave.riff.size >= 12u, "missing or invalid WAVE RIFF span");
    require(static_cast<std::uint64_t>(wave.riff.size - 8u) <=
                static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max()),
            "invalid WAVE RIFF span size");
    require(wave.riff.offset <= bytes.size() &&
                wave.riff.size <= bytes.size() - wave.riff.offset,
            "WAVE RIFF record exceeds caller storage");

    const unsigned char* riffHeader =
        reinterpret_cast<const unsigned char*>(bytes.data() + wave.riff.offset);
    require(riffHeader[0] == 'R' && riffHeader[1] == 'I' &&
                riffHeader[2] == 'F' && riffHeader[3] == 'F' &&
                riffHeader[8] == 'W' && riffHeader[9] == 'A' &&
                riffHeader[10] == 'V' && riffHeader[11] == 'E',
            "invalid WAVE RIFF header");
    require(static_cast<std::uint64_t>(readU32LE(riffHeader + 4u)) ==
                static_cast<std::uint64_t>(wave.riff.size - 8u),
            "inconsistent WAVE RIFF size");

    require(wave.data.size > 0, "empty WAVE data chunk");
    require(wave.data.offset >= wave.riff.offset, "WAVE data precedes RIFF record");
    const std::size_t relDataOffset = wave.data.offset - wave.riff.offset;
    require(relDataOffset >= 20u && relDataOffset <= wave.riff.size,
            "WAVE data offset outside RIFF record");
    const std::size_t riffRem = wave.riff.size - relDataOffset;
    const std::size_t dataPad = wave.data.size & 1u;
    require(wave.data.size <= riffRem && dataPad <= riffRem - wave.data.size,
            "WAVE data exceeds RIFF record");
    require(wave.data.offset <= bytes.size() &&
                wave.data.size <= bytes.size() - wave.data.offset,
            "WAVE data exceeds caller storage");
    require(wave.data.size % wave.blockAlign == 0, "misaligned WAVE data chunk");

    const std::uint64_t actualBlocks =
        static_cast<std::uint64_t>(wave.data.size / wave.blockAlign);
    require(actualBlocks > 0, "empty WAVE block count");
    require(wave.blockCount == actualBlocks, "inconsistent WAVE block count");

    ValidatedWaveLayout layout{};
    layout.blockCount = actualBlocks;

    if (wave.formatTag == kWaveFormatPcm) {
        require(wave.bitsPerSample == 16, "unsupported PCM bit depth");
        require(wave.blockAlign == 2, "invalid PCM block alignment");
        require(static_cast<std::uint64_t>(wave.sampleRate) * 2ull == wave.avgBytesPerSec,
                "invalid PCM byte rate");
        require(!wave.adpcm.has_value(), "unexpected ADPCM metadata on PCM WAVE");
        require(wave.blockCapacityFrames == actualBlocks, "inconsistent PCM block capacity");
        require(wave.excessFrames == 0, "inconsistent PCM excess frames");
        require(wave.sampleFrames == actualBlocks, "inconsistent PCM sample frames");
        if (wave.factFrames.has_value()) {
            require(static_cast<std::uint64_t>(*wave.factFrames) == wave.sampleFrames,
                    "inconsistent PCM fact frames");
        }
        layout.framesPerBlock = 1u;
        layout.finalBlockFrames = 1u;
        return layout;
    }

    if (wave.formatTag == kWaveFormatAdpcm) {
        require(wave.bitsPerSample == 4, "unsupported ADPCM bit depth");
        require(wave.avgBytesPerSec > 0, "invalid ADPCM byte rate");
        require(wave.blockAlign >= 7, "invalid ADPCM block alignment");
        require(wave.adpcm.has_value(), "missing ADPCM format metadata");

        const std::uint32_t expectedSamplesPerBlock =
            static_cast<std::uint32_t>(wave.blockAlign - 7u) * 2u + 2u;
        require(static_cast<std::uint32_t>(wave.adpcm->samplesPerBlock) ==
                    expectedSamplesPerBlock,
                "invalid ADPCM samples per block");

        const std::uint64_t spb = wave.adpcm->samplesPerBlock;
        require(actualBlocks <= std::numeric_limits<std::uint64_t>::max() / spb,
                "ADPCM frame capacity overflow");
        const std::uint64_t expectedCapacity = actualBlocks * spb;
        require(wave.blockCapacityFrames == expectedCapacity,
                "inconsistent ADPCM block capacity");
        require(wave.factFrames.has_value(), "missing ADPCM fact frames");
        require(wave.sampleFrames == static_cast<std::uint64_t>(*wave.factFrames),
                "inconsistent ADPCM sample frames");
        require(wave.sampleFrames > 0, "empty ADPCM sample frames");
        require(wave.sampleFrames <= expectedCapacity, "ADPCM sample frames exceed capacity");

        const std::uint64_t expectedExcess = expectedCapacity - wave.sampleFrames;
        require(wave.excessFrames == expectedExcess, "inconsistent ADPCM excess frames");
        require(expectedExcess < spb, "invalid ADPCM final block frame count");

        layout.framesPerBlock = static_cast<std::uint32_t>(spb);
        layout.finalBlockFrames = static_cast<std::uint32_t>(spb - expectedExcess);
        return layout;
    }

    require(false, "unsupported WAVE format tag");
    return layout;
}

const unsigned char* checkedBlockPointer(const Wave& wave, std::string_view bytes,
                                         const ValidatedWaveLayout& layout,
                                         std::uint64_t blockIndex) {
    require(blockIndex < layout.blockCount, "WAVE block index out of range");
    const std::uint64_t align = wave.blockAlign;
    require(blockIndex <= std::numeric_limits<std::uint64_t>::max() / align,
            "WAVE block byte offset overflow");
    const std::uint64_t relOffset = blockIndex * align;
    require(relOffset <= static_cast<std::uint64_t>(wave.data.size) &&
                align <= static_cast<std::uint64_t>(wave.data.size) - relOffset,
            "WAVE block out of data bounds");

    const std::size_t relSize = static_cast<std::size_t>(relOffset);
    require(relSize <= bytes.size() - wave.data.offset, "WAVE block offset out of bounds");
    const std::size_t absOffset = wave.data.offset + relSize;
    require(static_cast<std::size_t>(wave.blockAlign) <= bytes.size() - absOffset,
            "WAVE block exceeds caller storage");
    return reinterpret_cast<const unsigned char*>(bytes.data() + absOffset);
}

std::uint32_t framesForBlock(const ValidatedWaveLayout& layout, std::uint64_t blockIndex) {
    require(blockIndex < layout.blockCount, "WAVE block index out of range");
    return (blockIndex + 1ull == layout.blockCount) ? layout.finalBlockFrames
                                                    : layout.framesPerBlock;
}

void decodeAdpcmBlockToPtr(const AdpcmFormat& adpcm, std::uint16_t blockAlign,
                           const unsigned char* block, std::uint32_t framesToEmit,
                           std::int16_t* dst) {
    require(framesToEmit > 0 && framesToEmit <= adpcm.samplesPerBlock,
            "invalid ADPCM output frame count");

    const std::uint8_t predictorIndex = block[0];
    require(predictorIndex < adpcm.coefficients.size(), "invalid ADPCM predictor index");

    const AdpcmCoeff coeff = adpcm.coefficients[predictorIndex];
    const std::int64_t coef1 = coeff.coef1;
    const std::int64_t coef2 = coeff.coef2;

    std::int64_t delta = readI16LE(block + 1);
    std::int16_t sample1 = readI16LE(block + 3);
    std::int16_t sample2 = readI16LE(block + 5);

    std::uint32_t written = 0;
    if (written < framesToEmit) {
        dst[written++] = sample2;
    }
    if (written < framesToEmit) {
        dst[written++] = sample1;
    }

    const std::size_t nibbleBytes = static_cast<std::size_t>(blockAlign) - 7u;
    for (std::size_t i = 0; i < nibbleBytes && written < framesToEmit; ++i) {
        const std::uint8_t packed = block[7u + i];
        const std::array<std::uint8_t, 2> nibbles = {
            static_cast<std::uint8_t>((packed >> 4u) & 0x0Fu),
            static_cast<std::uint8_t>(packed & 0x0Fu),
        };
        for (const std::uint8_t nibble : nibbles) {
            if (written >= framesToEmit) break;

            // Exact MS ADPCM predictor rounding: 64-bit signed division by 256
            // truncating toward zero (C++17), followed by saturation to int16_t.
            const std::int64_t predicted =
                (static_cast<std::int64_t>(sample1) * coef1 +
                 static_cast<std::int64_t>(sample2) * coef2) /
                256;
            const std::int64_t errorDelta =
                static_cast<std::int64_t>(decodeAdpcmNibble(nibble)) * delta;
            const std::int16_t nextSample = clampToInt16(predicted + errorDelta);

            sample2 = sample1;
            sample1 = nextSample;
            dst[written++] = nextSample;

            // Step adaptation uses signed division by 256 truncating toward zero,
            // floored at 16 and capped at kMaxAdpcmDelta to prevent overflow.
            std::int64_t nextDelta =
                (static_cast<std::int64_t>(kAdpcmAdaptationTable[nibble]) * delta) / 256;
            if (nextDelta < kMinAdpcmDelta) {
                nextDelta = kMinAdpcmDelta;
            } else if (nextDelta > kMaxAdpcmDelta) {
                nextDelta = kMaxAdpcmDelta;
            }
            delta = nextDelta;
        }
    }

    require(written == framesToEmit, "ADPCM block frame count mismatch");
}

} // namespace

std::uint32_t waveBlockFrameCount(const Wave& wave, std::string_view bytes,
                                  std::uint64_t blockIndex) {
    const ValidatedWaveLayout layout = validateWaveForDecode(wave, bytes);
    (void)checkedBlockPointer(wave, bytes, layout, blockIndex);
    return framesForBlock(layout, blockIndex);
}

std::uint32_t waveBlockFrameCount(const Wave& wave, const Reader& reader,
                                  std::uint64_t blockIndex) {
    return waveBlockFrameCount(wave, readerBytes(reader), blockIndex);
}

std::size_t decodeWaveBlock(const Wave& wave, std::string_view bytes,
                            std::uint64_t blockIndex,
                            std::vector<std::int16_t>& out) {
    const ValidatedWaveLayout layout = validateWaveForDecode(wave, bytes);
    const unsigned char* block = checkedBlockPointer(wave, bytes, layout, blockIndex);
    const std::uint32_t count = framesForBlock(layout, blockIndex);

    if (wave.isPcm()) {
        out.resize(1u);
        out[0] = readI16LE(block);
        return 1u;
    }

    // Validate the block header predictor before mutating caller's output vector.
    require(block[0] < wave.adpcm->coefficients.size(), "invalid ADPCM predictor index");
    out.resize(static_cast<std::size_t>(count));
    decodeAdpcmBlockToPtr(*wave.adpcm, wave.blockAlign, block, count, out.data());
    return static_cast<std::size_t>(count);
}

std::size_t decodeWaveBlock(const Wave& wave, const Reader& reader,
                            std::uint64_t blockIndex,
                            std::vector<std::int16_t>& out) {
    return decodeWaveBlock(wave, readerBytes(reader), blockIndex, out);
}

std::vector<std::int16_t> decodeWaveBlock(const Wave& wave, std::string_view bytes,
                                          std::uint64_t blockIndex) {
    std::vector<std::int16_t> out;
    (void)decodeWaveBlock(wave, bytes, blockIndex, out);
    return out;
}

std::vector<std::int16_t> decodeWaveBlock(const Wave& wave, const Reader& reader,
                                          std::uint64_t blockIndex) {
    return decodeWaveBlock(wave, readerBytes(reader), blockIndex);
}

DecodedWave decodeWave(const Wave& wave, std::string_view bytes) {
    const ValidatedWaveLayout layout = validateWaveForDecode(wave, bytes);
    require(wave.sampleFrames <= kMaxDecodedWaveFrames,
            "WAVE decoded frame count exceeds safety limit");
    require(wave.sampleFrames <=
                static_cast<std::uint64_t>(std::numeric_limits<std::size_t>::max() /
                                           sizeof(std::int16_t)),
            "WAVE decoded buffer size overflow");

    DecodedWave result{};
    result.sampleRate = wave.sampleRate;
    result.channels = wave.channels;

    const std::size_t totalFrames = static_cast<std::size_t>(wave.sampleFrames);
    require(totalFrames <= result.samples.max_size(),
            "WAVE decoded frame count exceeds vector limit");
    result.samples.resize(totalFrames);

    if (wave.isPcm()) {
        const unsigned char* src =
            reinterpret_cast<const unsigned char*>(bytes.data() + wave.data.offset);
        for (std::size_t i = 0; i < totalFrames; ++i) {
            result.samples[i] = readI16LE(src + i * 2u);
        }
        return result;
    }

    std::size_t cursor = 0;
    for (std::uint64_t blockIndex = 0; blockIndex < layout.blockCount; ++blockIndex) {
        const unsigned char* block = checkedBlockPointer(wave, bytes, layout, blockIndex);
        const std::uint32_t count = framesForBlock(layout, blockIndex);
        require(static_cast<std::size_t>(count) <= totalFrames - cursor,
                "WAVE decoded output cursor overflow");
        decodeAdpcmBlockToPtr(*wave.adpcm, wave.blockAlign, block, count,
                              result.samples.data() + cursor);
        cursor += static_cast<std::size_t>(count);
    }

    require(cursor == totalFrames, "WAVE decoded frame count mismatch");
    return result;
}

DecodedWave decodeWave(const Wave& wave, const Reader& reader) {
    return decodeWave(wave, readerBytes(reader));
}

} // namespace pp
