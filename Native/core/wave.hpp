#pragma once
#include "assets.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

namespace pp {

inline constexpr std::uint16_t kWaveFormatPcm = 1;
inline constexpr std::uint16_t kWaveFormatAdpcm = 2;

// Offsets are relative to the original Reader, including any preceding records.
// Views borrow its storage. Keep the bytes alive and unchanged while using them.
struct ByteSpan {
    std::size_t offset = 0;
    std::size_t size = 0;

    bool empty() const noexcept { return size == 0; }
    std::string_view view(const Reader& r) const;
};

struct AdpcmCoeff {
    std::int16_t coef1 = 0;
    std::int16_t coef2 = 0;
};

struct AdpcmFormat {
    std::uint16_t samplesPerBlock = 0;
    std::array<AdpcmCoeff, 7> coefficients{};
};

struct WaveInfoEntry {
    std::array<char, 4> id{};
    ByteSpan value{};
};

struct Wave {
    std::uint16_t formatTag = 0;
    std::uint16_t channels = 0;
    std::uint32_t sampleRate = 0;
    std::uint32_t avgBytesPerSec = 0;
    std::uint16_t blockAlign = 0;
    std::uint16_t bitsPerSample = 0;

    std::optional<AdpcmFormat> adpcm;

    ByteSpan riff{};
    ByteSpan data{};
    std::optional<std::uint32_t> factFrames;

    std::uint64_t blockCount = 0;
    std::uint64_t blockCapacityFrames = 0;
    std::uint64_t sampleFrames = 0;
    std::uint64_t excessFrames = 0;

    std::optional<ByteSpan> info;
    std::vector<WaveInfoEntry> infoEntries;
    std::optional<ByteSpan> acid;
    std::optional<ByteSpan> cue;
    std::optional<ByteSpan> smpl;
    std::size_t unknownChunks = 0;

    explicit Wave(Reader& r);

    bool isPcm() const noexcept { return formatTag == kWaveFormatPcm; }
    bool isAdpcm() const noexcept { return formatTag == kWaveFormatAdpcm; }
    std::uint32_t finalBlockFrames() const noexcept;
};

} // namespace pp
