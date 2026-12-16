#include "assets.hpp"
#include "core/wave.hpp"
#include "core/wave_decode.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using pp::require;

using Bytes = std::vector<char>;
using Samples = std::vector<std::int16_t>;

void pushU16(Bytes& out, std::uint16_t v) {
    out.push_back(static_cast<char>(v & 0xFFu));
    out.push_back(static_cast<char>((v >> 8u) & 0xFFu));
}

void pushI16(Bytes& out, std::int16_t v) {
    const std::uint16_t u =
        v >= 0 ? static_cast<std::uint16_t>(v)
               : static_cast<std::uint16_t>(static_cast<std::int32_t>(v) + 65536);
    pushU16(out, u);
}

void pushU32(Bytes& out, std::uint32_t v) {
    out.push_back(static_cast<char>(v & 0xFFu));
    out.push_back(static_cast<char>((v >> 8u) & 0xFFu));
    out.push_back(static_cast<char>((v >> 16u) & 0xFFu));
    out.push_back(static_cast<char>((v >> 24u) & 0xFFu));
}

void pushTag(Bytes& out, std::string_view tag) {
    require(tag.size() == 4, "bad fourcc length");
    out.insert(out.end(), tag.begin(), tag.end());
}

void pushChunk(Bytes& out, std::string_view id, const Bytes& payload) {
    pushTag(out, id);
    pushU32(out, static_cast<std::uint32_t>(payload.size()));
    out.insert(out.end(), payload.begin(), payload.end());
    if ((payload.size() & 1u) != 0) out.push_back('\0');
}

Bytes wrapRiff(const Bytes& chunks) {
    Bytes out;
    pushTag(out, "RIFF");
    pushU32(out, static_cast<std::uint32_t>(4u + chunks.size()));
    pushTag(out, "WAVE");
    out.insert(out.end(), chunks.begin(), chunks.end());
    return out;
}

constexpr std::array<pp::AdpcmCoeff, 7> kStdAdpcmCoeffs = {{
    {256, 0},
    {512, -256},
    {0, 0},
    {192, 64},
    {240, 0},
    {460, -208},
    {392, -232},
}};

Bytes makePcmFmt(std::uint32_t rate) {
    Bytes b;
    pushU16(b, pp::kWaveFormatPcm);
    pushU16(b, 1u);
    pushU32(b, rate);
    pushU32(b, rate * 2u);
    pushU16(b, 2u);
    pushU16(b, 16u);
    return b;
}

Bytes makeAdpcmFmt(std::uint32_t rate, std::uint16_t blockAlign,
                   const std::array<pp::AdpcmCoeff, 7>& coeffs) {
    require(blockAlign >= 7u, "bad synthetic ADPCM blockAlign");
    const std::uint16_t samplesPerBlock =
        static_cast<std::uint16_t>((blockAlign - 7u) * 2u + 2u);
    Bytes b;
    pushU16(b, pp::kWaveFormatAdpcm);
    pushU16(b, 1u);
    pushU32(b, rate);
    pushU32(b, 11155u);
    pushU16(b, blockAlign);
    pushU16(b, 4u);
    pushU16(b, 32u);
    pushU16(b, samplesPerBlock);
    pushU16(b, 7u);
    for (const auto& c : coeffs) {
        pushI16(b, c.coef1);
        pushI16(b, c.coef2);
    }
    return b;
}

Bytes makeFact(std::uint32_t frames) {
    Bytes b;
    pushU32(b, frames);
    return b;
}

Bytes makeAdpcmBlock(std::uint8_t predictor, std::int16_t delta,
                     std::int16_t sample1, std::int16_t sample2,
                     const std::vector<std::uint8_t>& nibbleBytes) {
    Bytes b;
    b.push_back(static_cast<char>(predictor));
    pushI16(b, delta);
    pushI16(b, sample1);
    pushI16(b, sample2);
    for (const std::uint8_t byte : nibbleBytes) {
        b.push_back(static_cast<char>(byte));
    }
    return b;
}

Bytes buildAdpcmFile(std::uint32_t rate, std::uint16_t blockAlign,
                     const std::array<pp::AdpcmCoeff, 7>& coeffs,
                     std::uint32_t factFrames, const Bytes& data) {
    Bytes chunks;
    pushChunk(chunks, "fmt ", makeAdpcmFmt(rate, blockAlign, coeffs));
    pushChunk(chunks, "fact", makeFact(factFrames));
    pushChunk(chunks, "data", data);
    return wrapRiff(chunks);
}

void requireSamplesEq(const Samples& actual, const Samples& expected, const char* label) {
    require(actual.size() == expected.size(), label);
    for (std::size_t i = 0; i < expected.size(); ++i) {
        require(actual[i] == expected[i], label);
    }
}

template <class Fn>
void expectReject(Fn&& fn, const char* label) {
    bool rejected = false;
    try {
        fn();
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, label);
}

void testPcmExtremes() {
    const Samples expected = {-32768, -32767, -4660, -1, 0, 1, 4660, 32767};
    Bytes data;
    for (const std::int16_t s : expected) {
        pushI16(data, s);
    }

    Bytes chunks;
    pushChunk(chunks, "fmt ", makePcmFmt(44100u));
    pushChunk(chunks, "fact", makeFact(static_cast<std::uint32_t>(expected.size())));
    pushChunk(chunks, "data", data);
    const Bytes wavBytes = wrapRiff(chunks);

    pp::Reader r(wavBytes);
    const pp::Wave w(r);
    const std::string_view sv(wavBytes.data(), wavBytes.size());

    const pp::DecodedWave full = pp::decodeWave(w, r);
    require(full.sampleRate == 44100u && full.channels == 1u, "PCM decoded header");
    requireSamplesEq(full.samples, expected, "PCM extremes full decode");

    const pp::DecodedWave fullSv = pp::decodeWave(w, sv);
    requireSamplesEq(fullSv.samples, expected, "PCM extremes string_view decode");

    Samples blockBuf;
    for (std::size_t i = 0; i < expected.size(); ++i) {
        require(pp::waveBlockFrameCount(w, r, i) == 1u, "PCM block frame count");
        const std::size_t n = pp::decodeWaveBlock(w, r, i, blockBuf);
        require(n == 1u && blockBuf.size() == 1u && blockBuf[0] == expected[i],
                "PCM per-block decode");
        const Samples single = pp::decodeWaveBlock(w, sv, i);
        require(single.size() == 1u && single[0] == expected[i],
                "PCM per-block value decode");
    }
}

void testAdpcmCustomCoeffAndNibbleOrder() {
    // Non-standard coefficient table proves decoder reads coefficients from fmt.
    constexpr std::array<pp::AdpcmCoeff, 7> customCoeffs = {{
        {256, 0},
        {512, -256},
        {0, 0},
        {192, 64},
        {300, -100},
        {128, 128},
        {-256, 512},
    }};

    // Predictor 4 -> {300, -100}, delta=20, sample1=1000, sample2=400.
    // Byte 0x3A -> nibbles +3, -6; byte 0x07 -> nibbles 0, +7.
    // Hand calculation:
    //   out[0]=400, out[1]=1000
    //   n0=+3: pred=(1000*300 + 400*-100)/256 = 260000/256 = 1015, +3*20 = 1075
    //          delta=(230*20)/256 = 17
    //   n1=-6: pred=(1075*300 + 1000*-100)/256 = 222500/256 = 869, -6*17 = 767
    //          delta=(512*17)/256 = 34
    //   n2=0:  pred=(767*300 + 1075*-100)/256 = 122600/256 = 478, +0 = 478
    //          delta=(230*34)/256 = 30
    //   n3=+7: pred=(478*300 + 767*-100)/256 = 66700/256 = 260, +7*30 = 470
    const Bytes block = makeAdpcmBlock(4u, 20, 1000, 400, {0x3Au, 0x07u});
    const Bytes wav = buildAdpcmFile(22050u, 9u, customCoeffs, 6u, block);
    pp::Reader r(wav);
    const pp::Wave w(r);

    const Samples expected = {400, 1000, 1075, 767, 478, 470};
    const pp::DecodedWave full = pp::decodeWave(w, r);
    require(full.sampleRate == 22050u && full.channels == 1u, "ADPCM custom header");
    requireSamplesEq(full.samples, expected, "ADPCM custom coeff and nibble order");
    requireSamplesEq(pp::decodeWaveBlock(w, r, 0u), expected, "ADPCM custom single block");

    // Predictor 6 -> {-256, 512}, delta=16, sample1=100, sample2=50, byte 0x1F (+1, -1).
    // Hand calculation:
    //   out[0]=50, out[1]=100
    //   n0=+1: pred=(100*-256 + 50*512)/256 = 0, +16 = 16; delta=(230*16)/256=14 -> floor 16
    //   n1=-1: pred=(16*-256 + 100*512)/256 = 47104/256 = 184, -16 = 168
    const Bytes blockMaxIdx = makeAdpcmBlock(6u, 16, 100, 50, {0x1Fu});
    const Bytes wavMaxIdx = buildAdpcmFile(22050u, 8u, customCoeffs, 4u, blockMaxIdx);
    pp::Reader r2(wavMaxIdx);
    const pp::Wave w2(r2);
    requireSamplesEq(pp::decodeWave(w2, r2).samples, {50, 100, 16, 168},
                     "ADPCM max predictor index 6");
}

void testAdpcmSignedDivisionTowardZero() {
    // Predictor 4 -> {240, 0}, delta=20, sample1=-1, sample2=-3.
    // Bytes 0x0F (0, -1), 0x00 (0, 0).
    // Every negative division is non-exact and distinguishes /256 from arithmetic >>8:
    //   n0=0:  (-1*240)/256 = -240/256 = 0 (not -1) -> out[2]=0; delta=(230*20)/256=17
    //   n1=-1: 0 + (-1)*17 = -17 -> out[3]=-17; delta=(230*17)/256=15 -> floor 16
    //   n2=0:  (-17*240)/256 = -4080/256 = -15 (not -16) -> out[4]=-15; delta=16
    //   n3=0:  (-15*240)/256 = -3600/256 = -14 (not -15) -> out[5]=-14
    const Bytes block = makeAdpcmBlock(4u, 20, -1, -3, {0x0Fu, 0x00u});
    const Bytes wav = buildAdpcmFile(22050u, 9u, kStdAdpcmCoeffs, 6u, block);
    pp::Reader r(wav);
    const pp::Wave w(r);

    const Samples expected = {-3, -1, 0, -17, -15, -14};
    requireSamplesEq(pp::decodeWave(w, r).samples, expected, "ADPCM signed division toward zero");
}

void testAdpcmNegativeHeaderDeltaAndAdaptation() {
    // Predictor 2 -> {0, 0}, initial delta=-32 (signed), sample1=10, sample2=-10.
    // Bytes 0x28 (+2, -8), 0x79 (+7, -7).
    // Hand calculation:
    //   out[0]=-10, out[1]=10
    //   n0=+2: 0 + 2*(-32) = -64; delta=(230*-32)/256 = -28 -> floor 16
    //   n1=-8: 0 + (-8)*16 = -128; delta=(768*16)/256 = 48
    //   n2=+7: 0 + 7*48 = 336; delta=(614*48)/256 = 29472/256 = 115
    //   n3=-7: 0 + (-7)*115 = -805
    const Bytes block = makeAdpcmBlock(2u, -32, 10, -10, {0x28u, 0x79u});
    const Bytes wav = buildAdpcmFile(22050u, 9u, kStdAdpcmCoeffs, 6u, block);
    pp::Reader r(wav);
    const pp::Wave w(r);

    const Samples expected = {-10, 10, -64, -128, 336, -805};
    requireSamplesEq(pp::decodeWave(w, r).samples, expected,
                     "ADPCM negative header delta and adaptation");
}

void testAdpcmClippingAndExtremeDeltaSafety() {
    // Part A: Predictor 1 -> {512, -256} (2*s1 - s2), delta=2000, s1=30000, s2=20000.
    // Bytes 0x08 (0, -8), 0x87 (-8, +7).
    // Hand calculation:
    //   out[0]=20000, out[1]=30000
    //   n0=0:  pred=40000 -> clamp 32767; delta=(230*2000)/256 = 1796
    //   n1=-8: pred=2*32767 - 30000 = 35534, -8*1796 = 35534-14368 = 21166; delta=3*1796=5388
    //   n2=-8: pred=2*21166 - 32767 = 9565, -8*5388 = 9565-43104 = -33539 -> clamp -32768
    //          delta=3*5388=16164
    //   n3=+7: pred=2*(-32768) - 21166 = -86702, +7*16164 = 113148 -> 26446
    {
        const Bytes block = makeAdpcmBlock(1u, 2000, 30000, 20000, {0x08u, 0x87u});
        const Bytes wav = buildAdpcmFile(22050u, 9u, kStdAdpcmCoeffs, 6u, block);
        pp::Reader r(wav);
        const pp::Wave w(r);

        const Samples expected = {20000, 30000, 32767, 21166, -32768, 26446};
        requireSamplesEq(pp::decodeWave(w, r).samples, expected,
                         "ADPCM clipping and saturated feedback");
    }

    // Part B: Extreme numerator ((-32768)*(-32768)*2 = 2^31, exceeds int32_t) and
    // 80 consecutive -8 (0x8) nibbles that would overflow unbounded int64_t delta.
    {
        std::array<pp::AdpcmCoeff, 7> extremeCoeffs = kStdAdpcmCoeffs;
        extremeCoeffs[0] = {-32768, -32768};
        const std::vector<std::uint8_t> nibbles(40u, 0x88u);
        const Bytes block = makeAdpcmBlock(0u, 32767, -32768, -32768, nibbles);
        const Bytes wav = buildAdpcmFile(22050u, 47u, extremeCoeffs, 82u, block);
        pp::Reader r(wav);
        const pp::Wave w(r);

        const pp::DecodedWave full = pp::decodeWave(w, r);
        require(full.samples.size() == 82u, "ADPCM extreme safety length");
        // Verify first 8 hand-calculated samples including delta cap at kMaxAdpcmDelta:
        //   [0]=-32768, [1]=-32768
        //   n0: pred=+8388608, err=-262136 -> +32767; delta=98301
        //   n1: pred=+128,     err=-786408 -> -32768; delta=294903
        //   n2: pred=+128,     err=-2359224 -> -32768; delta=884709
        //   n3: pred=+8388608, err=-7077672 -> +32767; delta=2654127
        //   n4: pred=+128,     err=-21233016 -> -32768; delta=cap 2796202
        //   n5: pred=+128,     err=-22369616 -> -32768; delta=2796202
        //   n6..n79: pred=+8388608, err=-22369616 -> -32768
        const Samples prefix = {-32768, -32768, 32767, -32768, -32768, 32767, -32768, -32768};
        for (std::size_t i = 0; i < prefix.size(); ++i) {
            require(full.samples[i] == prefix[i], "ADPCM extreme safety prefix");
        }
        for (std::size_t i = prefix.size(); i < full.samples.size(); ++i) {
            require(full.samples[i] == -32768, "ADPCM extreme safety tail");
        }
    }
}

void testAdpcmMinimalBlockAndMultiBlockFactTrimming() {
    // Minimal 7-byte ADPCM block (0 nibble bytes, samplesPerBlock = 2) with fact=2 and fact=1.
    {
        const Bytes block = makeAdpcmBlock(0u, 16, 1234, -5678, {});
        for (std::uint32_t fact : {1u, 2u}) {
            const Bytes wav = buildAdpcmFile(22050u, 7u, kStdAdpcmCoeffs, fact, block);
            pp::Reader r(wav);
            const pp::Wave w(r);
            const Samples expected =
                (fact == 1u) ? Samples{-5678} : Samples{-5678, 1234};
            requireSamplesEq(pp::decodeWave(w, r).samples, expected, "ADPCM 7-byte block full");
            requireSamplesEq(pp::decodeWaveBlock(w, r, 0u), expected, "ADPCM 7-byte block single");
        }
    }

    // Two independent blocks (blockAlign=9, samplesPerBlock=6, capacity=12).
    // Block 0: predictor 0 ({256, 0}), delta=16, s1=100, s2=50, bytes 0x12, 0x34 ->
    //   {50, 100, 116, 148, 196, 260}
    // Block 1: predictor 2 ({0, 0}), delta=100, s1=-500, s2=-1000, bytes 0x1F, 0x2E ->
    //   {-1000, -500, 100, -89, 158, -140}
    const Bytes block0 = makeAdpcmBlock(0u, 16, 100, 50, {0x12u, 0x34u});
    const Bytes block1 = makeAdpcmBlock(2u, 100, -500, -1000, {0x1Fu, 0x2Eu});
    Bytes twoBlocks = block0;
    twoBlocks.insert(twoBlocks.end(), block1.begin(), block1.end());

    const Samples expected0 = {50, 100, 116, 148, 196, 260};
    const Samples expected1Full = {-1000, -500, 100, -89, 158, -140};

    for (std::uint32_t finalFrames = 1u; finalFrames <= 6u; ++finalFrames) {
        const std::uint32_t fact = 6u + finalFrames;
        const Bytes wav = buildAdpcmFile(22050u, 9u, kStdAdpcmCoeffs, fact, twoBlocks);
        pp::Reader r(wav);
        const pp::Wave w(r);

        Samples expected1(expected1Full.begin(),
                          expected1Full.begin() + static_cast<std::ptrdiff_t>(finalFrames));
        Samples expectedAll = expected0;
        expectedAll.insert(expectedAll.end(), expected1.begin(), expected1.end());

        require(pp::waveBlockFrameCount(w, r, 0u) == 6u, "multi-block block0 count");
        require(pp::waveBlockFrameCount(w, r, 1u) == finalFrames, "multi-block block1 count");
        requireSamplesEq(pp::decodeWaveBlock(w, r, 0u), expected0, "multi-block block0 decode");
        requireSamplesEq(pp::decodeWaveBlock(w, r, 1u), expected1, "multi-block block1 decode");
        requireSamplesEq(pp::decodeWave(w, r).samples, expectedAll, "multi-block full decode");
        expectReject([&] { (void)pp::decodeWaveBlock(w, r, 2u); },
                     "accepted out-of-range block index");
    }
}

void testInvalidPredictorAndMalformedBounds() {
    // 1. Invalid predictor indices (7 and 255), including partial final block trimmed to 1 frame.
    for (std::uint8_t badPred : {std::uint8_t{7u}, std::uint8_t{255u}}) {
        const Bytes badBlock = makeAdpcmBlock(badPred, 16, 0, 0, {0x00u, 0x00u});
        const Bytes wav = buildAdpcmFile(22050u, 9u, kStdAdpcmCoeffs, 1u, badBlock);
        pp::Reader r(wav);
        const pp::Wave w(r);

        expectReject([&] { (void)pp::decodeWave(w, r); }, "accepted invalid ADPCM predictor full");
        Samples sentinel = {42, 43};
        expectReject([&] { (void)pp::decodeWaveBlock(w, r, 0u, sentinel); },
                     "accepted invalid ADPCM predictor block");
        requireSamplesEq(sentinel, {42, 43}, "failed block decode mutated output buffer");
    }

    // Valid block 0 + invalid block 1: block 0 decodes independently, block 1 and full reject.
    {
        const Bytes good0 = makeAdpcmBlock(0u, 16, 10, 5, {0x00u});
        const Bytes bad1 = makeAdpcmBlock(7u, 16, 10, 5, {0x00u});
        Bytes data = good0;
        data.insert(data.end(), bad1.begin(), bad1.end());
        const Bytes wav = buildAdpcmFile(22050u, 8u, kStdAdpcmCoeffs, 5u, data);
        pp::Reader r(wav);
        const pp::Wave w(r);

        requireSamplesEq(pp::decodeWaveBlock(w, r, 0u), {5, 10, 10, 10},
                         "valid block 0 decoded before invalid block 1");
        expectReject([&] { (void)pp::decodeWaveBlock(w, r, 1u); },
                     "accepted invalid predictor in block 1");
        expectReject([&] { (void)pp::decodeWave(w, r); },
                     "accepted full decode with invalid predictor in block 1");
    }

    // 2. Malformed / inconsistent Wave metadata and caller storage bounds.
    const Bytes validAdpcm = buildAdpcmFile(
        22050u, 9u, kStdAdpcmCoeffs, 6u, makeAdpcmBlock(0u, 16, 10, 5, {0x00u, 0x00u}));
    pp::Reader rAdpcm(validAdpcm);
    const pp::Wave baseAdpcm(rAdpcm);
    const std::string_view fullAdpcmSv(validAdpcm.data(), validAdpcm.size());

    // Truncated caller storage even though Wave metadata was originally valid.
    expectReject([&] {
        (void)pp::decodeWave(baseAdpcm, fullAdpcmSv.substr(0u, validAdpcm.size() - 1u));
    }, "accepted truncated storage in full decode");
    expectReject([&] {
        (void)pp::decodeWaveBlock(baseAdpcm, fullAdpcmSv.substr(0u, validAdpcm.size() - 1u), 0u);
    }, "accepted truncated storage in block decode");
    expectReject([&] {
        (void)pp::waveBlockFrameCount(baseAdpcm, std::string_view{}, 0u);
    }, "accepted empty storage");

    // Mutated Wave metadata cases on ADPCM.
    auto checkMutatedAdpcm = [&](auto mutator, const char* label) {
        pp::Wave bad = baseAdpcm;
        mutator(bad);
        expectReject([&] { (void)pp::decodeWave(bad, fullAdpcmSv); }, label);
        expectReject([&] { (void)pp::decodeWaveBlock(bad, fullAdpcmSv, 0u); }, label);
    };

    checkMutatedAdpcm([](pp::Wave& w) { w.data.offset = std::numeric_limits<std::size_t>::max() - 2u; },
                      "accepted overflowing data offset");
    checkMutatedAdpcm([](pp::Wave& w) {
        w.data.offset = 4u;
        w.data.size = std::numeric_limits<std::size_t>::max() - 1u;
    }, "accepted wrapping data offset plus size");
    checkMutatedAdpcm([](pp::Wave& w) { w.data.size = 0u; }, "accepted zero data size");
    checkMutatedAdpcm([](pp::Wave& w) { w.data.size -= 1u; }, "accepted misaligned data size");
    checkMutatedAdpcm([](pp::Wave& w) { w.blockAlign = 0u; }, "accepted zero blockAlign");
    checkMutatedAdpcm([](pp::Wave& w) { w.blockAlign = 6u; }, "accepted ADPCM blockAlign < 7");
    checkMutatedAdpcm([](pp::Wave& w) { w.blockCount = 2u; }, "accepted inconsistent blockCount");
    checkMutatedAdpcm([](pp::Wave& w) { w.blockCount = 0u; }, "accepted zero blockCount");
    checkMutatedAdpcm([](pp::Wave& w) { w.sampleFrames = pp::kMaxDecodedWaveFrames + 1ull; },
                      "accepted excessive sampleFrames");
    checkMutatedAdpcm([](pp::Wave& w) {
        w.sampleFrames = std::numeric_limits<std::uint64_t>::max();
    }, "accepted UINT64_MAX sampleFrames");
    checkMutatedAdpcm([](pp::Wave& w) { w.blockCapacityFrames += 1ull; },
                      "accepted inconsistent blockCapacityFrames");
    checkMutatedAdpcm([](pp::Wave& w) { w.excessFrames = 1ull; },
                      "accepted inconsistent excessFrames");
    checkMutatedAdpcm([](pp::Wave& w) {
        w.excessFrames = w.adpcm->samplesPerBlock;
        w.sampleFrames = 0u;
        w.factFrames = 0u;
    }, "accepted zero sampleFrames / excessFrames >= samplesPerBlock");
    checkMutatedAdpcm([](pp::Wave& w) { w.factFrames.reset(); }, "accepted missing ADPCM fact");
    checkMutatedAdpcm([](pp::Wave& w) { w.factFrames = 5u; }, "accepted mismatched ADPCM fact");
    checkMutatedAdpcm([](pp::Wave& w) { w.adpcm.reset(); }, "accepted missing ADPCM format");
    checkMutatedAdpcm([](pp::Wave& w) { w.adpcm->samplesPerBlock = 5u; },
                      "accepted inconsistent ADPCM samplesPerBlock");
    checkMutatedAdpcm([](pp::Wave& w) { w.channels = 2u; }, "accepted stereo WAVE");
    checkMutatedAdpcm([](pp::Wave& w) { w.sampleRate = 0u; }, "accepted zero sampleRate");
    checkMutatedAdpcm([](pp::Wave& w) { w.formatTag = 3u; }, "accepted unsupported formatTag");
    checkMutatedAdpcm([](pp::Wave& w) { w.bitsPerSample = 8u; }, "accepted ADPCM bitsPerSample=8");
    checkMutatedAdpcm([](pp::Wave& w) { w.avgBytesPerSec = 0u; }, "accepted ADPCM avgBytesPerSec=0");

    expectReject([&] {
        (void)pp::decodeWaveBlock(baseAdpcm, fullAdpcmSv, std::numeric_limits<std::uint64_t>::max());
    }, "accepted UINT64_MAX blockIndex");

    // Two-block ADPCM with nonzero sampleFrames but excessFrames == samplesPerBlock.
    {
        const Bytes blk = makeAdpcmBlock(0u, 16, 10, 5, {0x00u, 0x00u});
        Bytes two = blk;
        two.insert(two.end(), blk.begin(), blk.end());
        const Bytes wavTwo = buildAdpcmFile(22050u, 9u, kStdAdpcmCoeffs, 7u, two);
        pp::Reader rTwo(wavTwo);
        pp::Wave badTwo(rTwo);
        const std::string_view svTwo(wavTwo.data(), wavTwo.size());
        badTwo.sampleFrames = 6u;
        badTwo.factFrames = 6u;
        badTwo.excessFrames = 6u;
        expectReject([&] { (void)pp::decodeWave(badTwo, svTwo); },
                     "accepted ADPCM excessFrames equal to samplesPerBlock");
        expectReject([&] { (void)pp::decodeWaveBlock(badTwo, svTwo, 1u); },
                     "accepted ADPCM block decode with excessFrames equal to samplesPerBlock");
    }

    // Mutated Wave metadata cases on PCM16.
    Bytes pcmChunks;
    pushChunk(pcmChunks, "fmt ", makePcmFmt(22050u));
    pushChunk(pcmChunks, "data", Bytes{'\x01', '\x00', '\xFF', '\x7F'});
    const Bytes validPcm = wrapRiff(pcmChunks);
    pp::Reader rPcm(validPcm);
    const pp::Wave basePcm(rPcm);
    const std::string_view fullPcmSv(validPcm.data(), validPcm.size());

    auto checkMutatedPcm = [&](auto mutator, const char* label) {
        pp::Wave bad = basePcm;
        mutator(bad);
        expectReject([&] { (void)pp::decodeWave(bad, fullPcmSv); }, label);
        expectReject([&] { (void)pp::decodeWaveBlock(bad, fullPcmSv, 0u); }, label);
    };

    checkMutatedPcm([](pp::Wave& w) { w.bitsPerSample = 8u; }, "accepted PCM bitsPerSample=8");
    checkMutatedPcm([](pp::Wave& w) { w.blockAlign = 4u; }, "accepted PCM blockAlign=4");
    checkMutatedPcm([](pp::Wave& w) { w.avgBytesPerSec = 1u; }, "accepted PCM bad avgBytesPerSec");
    checkMutatedPcm([](pp::Wave& w) { w.adpcm = pp::AdpcmFormat{}; }, "accepted PCM with adpcm");
    checkMutatedPcm([](pp::Wave& w) { w.excessFrames = 1u; }, "accepted PCM excessFrames=1");
    checkMutatedPcm([](pp::Wave& w) { w.factFrames = 99u; }, "accepted PCM mismatched factFrames");
}

void synthetic() {
    testPcmExtremes();
    testAdpcmCustomCoeffAndNibbleOrder();
    testAdpcmSignedDivisionTowardZero();
    testAdpcmNegativeHeaderDeltaAndAdaptation();
    testAdpcmClippingAndExtremeDeltaSafety();
    testAdpcmMinimalBlockAndMultiBlockFactTrimming();
    testInvalidPredictorAndMalformedBounds();
}

void corpus(const pp::fs::path& root) {
    require(pp::fs::exists(root) && pp::fs::is_directory(root),
            "WAVE decode corpus root is not a directory");

    std::size_t totalFiles = 0;
    std::size_t adpcmFiles = 0;
    std::size_t pcm22Files = 0;
    std::size_t pcm44Files = 0;
    std::uint64_t adpcmFrames = 0;
    std::uint64_t adpcmTrimmed = 0;
    std::uint64_t pcm22Frames = 0;
    std::uint64_t pcm44Frames = 0;
    std::uint64_t totalBlocks = 0;

    Samples blockSamples;
    for (const auto& entry : pp::fs::directory_iterator(root)) {
        const auto status = entry.symlink_status();
        if (pp::fs::is_symlink(status) || !pp::fs::is_regular_file(status)) continue;

        auto ext = entry.path().extension().string();
        for (char& ch : ext) {
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        }
        if (ext != ".wav") continue;

        pp::Reader r(entry.path());
        const pp::Wave w(r);
        require(r.pos == r.bytes.size(), "WAVE decode corpus trailing bytes");
        require(w.channels == 1u, "WAVE decode corpus non-mono");

        const pp::DecodedWave full = pp::decodeWave(w, r);
        require(full.sampleRate == w.sampleRate && full.channels == 1u,
                "WAVE decode corpus header mismatch");
        require(static_cast<std::uint64_t>(full.samples.size()) == w.sampleFrames,
                "WAVE decode corpus decoded frame count mismatch");

        std::size_t cursor = 0;
        for (std::uint64_t b = 0; b < w.blockCount; ++b) {
            const std::uint32_t expectedFrames = pp::waveBlockFrameCount(w, r, b);
            const std::size_t gotFrames = pp::decodeWaveBlock(w, r, b, blockSamples);
            require(gotFrames == expectedFrames && blockSamples.size() == expectedFrames,
                    "WAVE decode corpus block frame count mismatch");
            require(cursor <= full.samples.size() &&
                        gotFrames <= full.samples.size() - cursor,
                    "WAVE decode corpus block cursor overflow");
            require(std::equal(blockSamples.begin(), blockSamples.end(),
                               full.samples.begin() + static_cast<std::ptrdiff_t>(cursor)),
                    "WAVE decode corpus per-block vs full mismatch");
            cursor += gotFrames;
        }
        require(cursor == full.samples.size(), "WAVE decode corpus total block frames mismatch");

        ++totalFiles;
        totalBlocks += w.blockCount;

        if (w.isAdpcm()) {
            require(w.sampleRate == 22050u && w.bitsPerSample == 4u && w.blockAlign == 512u &&
                        w.adpcm.has_value() && w.adpcm->samplesPerBlock == 1012u,
                    "WAVE decode corpus ADPCM layout");
            ++adpcmFiles;
            adpcmFrames += full.samples.size();
            adpcmTrimmed += w.excessFrames;
        } else if (w.isPcm()) {
            require(w.bitsPerSample == 16u && w.blockAlign == 2u && w.excessFrames == 0u,
                    "WAVE decode corpus PCM layout");
            if (w.sampleRate == 22050u) {
                ++pcm22Files;
                pcm22Frames += full.samples.size();
            } else if (w.sampleRate == 44100u) {
                ++pcm44Files;
                pcm44Frames += full.samples.size();
            } else {
                require(false, "WAVE decode corpus PCM sample rate");
            }
        } else {
            require(false, "WAVE decode corpus format tag");
        }
    }

    require(totalFiles == 118u, "WAVE decode corpus file count");
    require(adpcmFiles == 106u && (pcm22Files + pcm44Files) == 12u,
            "WAVE decode corpus format file counts");
    require(pcm22Files == 9u && pcm44Files == 3u, "WAVE decode corpus PCM rate counts");
    require(adpcmFrames == 8388020ull && adpcmTrimmed == 48012ull,
            "WAVE decode corpus ADPCM frame totals");
    require(pcm22Frames == 307413ull && pcm44Frames == 4989855ull,
            "WAVE decode corpus PCM frame totals");

    std::cout << "WAVE_DECODE files=" << totalFiles
              << " adpcm=" << adpcmFiles
              << " pcm=" << (pcm22Files + pcm44Files)
              << " adpcm_frames=" << adpcmFrames
              << " trimmed=" << adpcmTrimmed
              << " pcm22_frames=" << pcm22Frames
              << " pcm44_frames=" << pcm44Frames
              << " blocks=" << totalBlocks
              << '\n';
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc == 1) synthetic();
        else if (argc == 2) corpus(argv[1]);
        else return 2;
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
