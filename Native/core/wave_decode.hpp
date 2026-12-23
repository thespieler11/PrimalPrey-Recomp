#pragma once
#include "core/wave.hpp"
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace pp {

// Maximum decoded mono PCM16 frames allowed in a single full-file decode
// (128,000,000 frames = 256,000,000 bytes, matching Reader's 64,000,000-byte cap
// at 4 bits per MS ADPCM sample).
inline constexpr std::uint64_t kMaxDecodedWaveFrames = 128000000ull;

// Bounds on adapted MS ADPCM step delta. Minimum 16 follows the MS ADPCM spec;
// maximum 2,796,202 (INT32_MAX / 768) prevents overflow in (768 * delta) and
// (signedNibble * delta) across arbitrary nibble runs.
inline constexpr std::int32_t kMinAdpcmDelta = 16;
inline constexpr std::int32_t kMaxAdpcmDelta = 2796202;

struct DecodedWave {
    std::uint32_t sampleRate = 0;
    std::uint16_t channels = 1;
    std::vector<std::int16_t> samples;
};

// Returns the valid decoded frame count for blockIndex (trimmed on the final
// ADPCM block to Wave::sampleFrames / fact). Validates wave metadata against
// bytes before indexing.
std::uint32_t waveBlockFrameCount(const Wave& wave, std::string_view bytes,
                                  std::uint64_t blockIndex);
std::uint32_t waveBlockFrameCount(const Wave& wave, const Reader& reader,
                                  std::uint64_t blockIndex);

// Decodes a single block at blockIndex into signed 16-bit mono PCM samples.
// Overwrites out on success and returns the number of frames written. The final
// ADPCM block is trimmed to Wave::sampleFrames (fact). Validates all bounds and
// format invariants against bytes even if wave metadata was mutated.
std::size_t decodeWaveBlock(const Wave& wave, std::string_view bytes,
                            std::uint64_t blockIndex,
                            std::vector<std::int16_t>& out);
std::size_t decodeWaveBlock(const Wave& wave, const Reader& reader,
                            std::uint64_t blockIndex,
                            std::vector<std::int16_t>& out);

std::vector<std::int16_t> decodeWaveBlock(const Wave& wave, std::string_view bytes,
                                          std::uint64_t blockIndex);
std::vector<std::int16_t> decodeWaveBlock(const Wave& wave, const Reader& reader,
                                          std::uint64_t blockIndex);

// Decodes the full WAVE data span into signed 16-bit mono PCM, trimmed to
// Wave::sampleFrames (fact for ADPCM, block count for PCM16).
DecodedWave decodeWave(const Wave& wave, std::string_view bytes);
DecodedWave decodeWave(const Wave& wave, const Reader& reader);

} // namespace pp
