#include "assets.hpp"
#include "core/wave.hpp"
#include <array>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
using pp::require;

using Bytes = std::vector<char>;

void pushU16(Bytes& out, std::uint16_t v) {
    out.push_back(static_cast<char>(v & 0xFFu));
    out.push_back(static_cast<char>((v >> 8) & 0xFFu));
}

void pushI16(Bytes& out, std::int16_t v) {
    pushU16(out, static_cast<std::uint16_t>(v));
}

void pushU32(Bytes& out, std::uint32_t v) {
    out.push_back(static_cast<char>(v & 0xFFu));
    out.push_back(static_cast<char>((v >> 8) & 0xFFu));
    out.push_back(static_cast<char>((v >> 16) & 0xFFu));
    out.push_back(static_cast<char>((v >> 24) & 0xFFu));
}

void pushTag(Bytes& out, std::string_view tag) {
    require(tag.size() == 4, "bad fourcc length");
    out.insert(out.end(), tag.begin(), tag.end());
}

void pushChunk(Bytes& out, std::string_view id, const Bytes& payload, bool pad = true) {
    pushTag(out, id);
    pushU32(out, static_cast<std::uint32_t>(payload.size()));
    out.insert(out.end(), payload.begin(), payload.end());
    if (pad && (payload.size() & 1u) != 0) out.push_back('\0');
}

Bytes wrapRiff(const Bytes& chunks, std::string_view form = "WAVE") {
    Bytes out;
    pushTag(out, "RIFF");
    pushU32(out, static_cast<std::uint32_t>(form.size() + chunks.size()));
    pushTag(out, form);
    out.insert(out.end(), chunks.begin(), chunks.end());
    return out;
}

Bytes makePcmFmt(std::uint32_t rate, std::uint16_t channels = 1, std::uint16_t bits = 16,
                 std::uint16_t blockAlign = 2, std::uint32_t avgBytes = 0,
                 bool withCbSize = false, std::uint16_t cbSize = 0) {
    Bytes b;
    pushU16(b, pp::kWaveFormatPcm);
    pushU16(b, channels);
    pushU32(b, rate);
    pushU32(b, avgBytes ? avgBytes : rate * blockAlign);
    pushU16(b, blockAlign);
    pushU16(b, bits);
    if (withCbSize) pushU16(b, cbSize);
    return b;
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

Bytes makeAdpcmFmt(std::uint32_t rate = 22050, std::uint16_t blockAlign = 512,
                   std::uint16_t samplesPerBlock = 1012, std::uint16_t cbSize = 32,
                   std::uint16_t numCoef = 7, std::uint16_t bits = 4) {
    Bytes b;
    pushU16(b, pp::kWaveFormatAdpcm);
    pushU16(b, 1);
    pushU32(b, rate);
    pushU32(b, 11155);
    pushU16(b, blockAlign);
    pushU16(b, bits);
    pushU16(b, cbSize);
    pushU16(b, samplesPerBlock);
    pushU16(b, numCoef);
    for (const auto& c : kStdAdpcmCoeffs) {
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

Bytes makeInfoList() {
    Bytes body;
    pushTag(body, "INFO");
    pushChunk(body, "ICRD", Bytes{'2', '0', '0', '1', '\0'}); // odd length (5) + pad
    pushChunk(body, "ISFT", Bytes{'P', 'P', 'T', 'e', 's', 't', '\0', '\0'});
    return body;
}

Bytes makeCueChunk(std::uint32_t count) {
    Bytes b;
    pushU32(b, count);
    for (std::uint32_t i = 0; i < count; ++i) {
        pushU32(b, i + 1);
        pushU32(b, 0);
        pushTag(b, "data");
        pushU32(b, 0);
        pushU32(b, 0);
        pushU32(b, i * 10);
    }
    return b;
}

Bytes makeSmplChunk(std::uint32_t loops, std::uint32_t extraBytes) {
    Bytes b;
    for (int i = 0; i < 7; ++i) pushU32(b, 0);
    pushU32(b, loops);
    pushU32(b, extraBytes);
    for (std::uint32_t i = 0; i < loops; ++i) {
        for (std::uint32_t f = 0; f < 6; ++f) pushU32(b, f);
    }
    for (std::uint32_t i = 0; i < extraBytes; ++i) b.push_back(static_cast<char>(i));
    return b;
}

void expectReject(const Bytes& input, const char* label) {
    bool rejected = false;
    try {
        pp::Reader r(input);
        const pp::Wave w(r);
        (void)w;
    } catch (const std::runtime_error&) {
        rejected = true;
    }
    require(rejected, label);
}

void synthetic() {
    // 1. Valid mono PCM16 with odd unknown chunk, non-INFO LIST, LIST/INFO, cue, and smpl.
    Bytes pcmChunks;
    pushChunk(pcmChunks, "JUNK", Bytes{'o', 'd', 'd'}); // 3 bytes + 1 pad
    pushChunk(pcmChunks, "fmt ", makePcmFmt(22050));
    const Bytes pcmPayload = {'\x01', '\x00', '\x02', '\x00', '\xFF', '\x7F'};
    pushChunk(pcmChunks, "data", pcmPayload);
    pushChunk(pcmChunks, "LIST", makeInfoList());
    pushChunk(pcmChunks, "LIST", Bytes{'a', 'd', 't', 'l', 'x'}); // non-INFO LIST, odd + pad
    const Bytes cueBytes = makeCueChunk(1);
    pushChunk(pcmChunks, "cue ", cueBytes);
    const Bytes smplBytes = makeSmplChunk(1, 2);
    pushChunk(pcmChunks, "smpl", smplBytes);
    const Bytes pcmFile = wrapRiff(pcmChunks);

    {
        pp::Reader r(pcmFile);
        const pp::Wave w(r);
        require(r.pos == r.bytes.size(), "PCM full record consumed");
        require(w.isPcm() && !w.isAdpcm(), "PCM format tag");
        require(w.channels == 1 && w.sampleRate == 22050 && w.avgBytesPerSec == 44100 &&
                    w.blockAlign == 2 && w.bitsPerSample == 16 && !w.adpcm.has_value(),
                "PCM format fields");
        require(w.riff.offset == 0 && w.riff.size == pcmFile.size(), "PCM riff span");
        require(w.data.size == 6 &&
                    w.data.view(r) == std::string_view(pcmPayload.data(), pcmPayload.size()),
                "PCM data span");
        require(w.blockCount == 3 && w.blockCapacityFrames == 3 && w.sampleFrames == 3 &&
                    w.excessFrames == 0 && w.finalBlockFrames() == 1,
                "PCM frame counts");
        require(!w.factFrames.has_value() && !w.acid.has_value(), "PCM absent optional chunks");
        require(w.unknownChunks == 2, "PCM skipped unknown chunks");
        require(w.info.has_value() && w.infoEntries.size() == 2, "PCM INFO entries");
        require(std::string_view(w.infoEntries[0].id.data(), 4) == "ICRD" &&
                    w.infoEntries[0].value.view(r) == std::string_view("2001\0", 5),
                "PCM INFO first entry");
        require(std::string_view(w.infoEntries[1].id.data(), 4) == "ISFT" &&
                    w.infoEntries[1].value.view(r) == std::string_view("PPTest\0\0", 8),
                "PCM INFO second entry");
        require(w.cue.has_value() &&
                    w.cue->view(r) == std::string_view(cueBytes.data(), cueBytes.size()),
                "PCM cue span");
        require(w.smpl.has_value() &&
                    w.smpl->view(r) == std::string_view(smplBytes.data(), smplBytes.size()),
                "PCM smpl span");
    }

    // PCM16 with 18-byte fmt (cbSize=0) and matching optional fact chunk.
    {
        Bytes chunks;
        pushChunk(chunks, "fmt ", makePcmFmt(44100, 1, 16, 2, 88200, true, 0));
        pushChunk(chunks, "fact", makeFact(3));
        pushChunk(chunks, "data", pcmPayload);
        pp::Reader r(wrapRiff(chunks));
        const pp::Wave w(r);
        require(r.pos == r.bytes.size() && w.isPcm() && w.sampleRate == 44100 &&
                    w.factFrames.has_value() && *w.factFrames == 3u && w.sampleFrames == 3,
                "PCM16 cbSize=0 + fact");
    }

    // 2. Valid mono Microsoft ADPCM (tag 2) with 7 coefficient pairs, trimmed final block, acid,
    //    and odd unknown chunk.
    Bytes adpcmChunks;
    pushChunk(adpcmChunks, "fmt ", makeAdpcmFmt());
    pushChunk(adpcmChunks, "fact", makeFact(2000));
    pushChunk(adpcmChunks, "PAD ", Bytes{'a', 'b', 'c', 'd', 'e'}); // odd (5) + pad
    Bytes adpcmData(1024, '\x5A');                                  // 2 * 512-byte blocks
    pushChunk(adpcmChunks, "data", adpcmData);
    Bytes acidBytes(24, '\0');
    acidBytes[0] = '\x01';
    acidBytes[23] = '\x7F';
    pushChunk(adpcmChunks, "acid", acidBytes);
    const Bytes adpcmFile = wrapRiff(adpcmChunks);

    {
        pp::Reader r(adpcmFile);
        const pp::Wave w(r);
        require(r.pos == r.bytes.size(), "ADPCM full record consumed");
        require(w.isAdpcm() && !w.isPcm() && w.adpcm.has_value(), "ADPCM format tag");
        require(w.channels == 1 && w.sampleRate == 22050 && w.blockAlign == 512 &&
                    w.bitsPerSample == 4 && w.adpcm->samplesPerBlock == 1012,
                "ADPCM format fields");
        for (std::size_t i = 0; i < 7; ++i) {
            require(w.adpcm->coefficients[i].coef1 == kStdAdpcmCoeffs[i].coef1 &&
                        w.adpcm->coefficients[i].coef2 == kStdAdpcmCoeffs[i].coef2,
                    "ADPCM coefficient table");
        }
        require(w.data.size == 1024 && w.blockCount == 2 && w.blockCapacityFrames == 2024 &&
                    w.factFrames.has_value() && *w.factFrames == 2000u && w.sampleFrames == 2000 &&
                    w.excessFrames == 24 && w.finalBlockFrames() == 988,
                "ADPCM frame trimming");
        require(w.acid.has_value() &&
                    w.acid->view(r) == std::string_view(acidBytes.data(), acidBytes.size()),
                "ADPCM acid span");
        require(w.unknownChunks == 1 && !w.info.has_value(), "ADPCM metadata flags");
    }

    // 3. Exact single bounded record consumption when two RIFF/WAVE records are concatenated.
    {
        Bytes combined = pcmFile;
        combined.insert(combined.end(), adpcmFile.begin(), adpcmFile.end());
        pp::Reader r(combined);
        const pp::Wave first(r);
        require(r.pos == pcmFile.size() && first.isPcm(), "first bounded record");
        const pp::Wave second(r);
        require(r.pos == combined.size() && second.isAdpcm() &&
                    second.riff.offset == pcmFile.size() && second.riff.size == adpcmFile.size(),
                "second bounded record");
        require(second.data.view(r) == std::string_view(adpcmData.data(), adpcmData.size()),
                "second record data span");
    }

    // 4. Truncated inputs: every prefix of pcmFile must be rejected.
    for (std::size_t len = 0; len < pcmFile.size(); ++len) {
        expectReject(Bytes(pcmFile.begin(), pcmFile.begin() + static_cast<std::ptrdiff_t>(len)),
                     "accepted truncated WAVE prefix");
    }
    expectReject(Bytes(adpcmFile.begin(), adpcmFile.end() - 1), "accepted truncated ADPCM");

    // Odd unknown chunk missing its required RIFF pad byte.
    {
        Bytes chunks;
        pushChunk(chunks, "fmt ", makePcmFmt(22050));
        pushChunk(chunks, "data", pcmPayload);
        pushChunk(chunks, "JUNK", Bytes{'x', 'y', 'z'}, false); // missing pad byte
        expectReject(wrapRiff(chunks), "accepted odd chunk missing pad");
    }

    // Intra-RIFF truncation (riffSize matches buffer, but inner chunk/subchunk is cut off).
    {
        Bytes info;
        pushTag(info, "INFO");
        pushChunk(info, "INAM", Bytes{'x'}, false);
        Bytes chunks;
        pushChunk(chunks, "fmt ", makePcmFmt(22050));
        pushChunk(chunks, "data", pcmPayload);
        pushChunk(chunks, "LIST", info); // outer pad only
        expectReject(wrapRiff(chunks), "accepted missing final INFO pad");
    }
    {
        Bytes chunks;
        pushChunk(chunks, "fmt ", makePcmFmt(22050));
        pushChunk(chunks, "data", pcmPayload);
        pushTag(chunks, "JUNK"); // truncated 4-byte chunk header
        expectReject(wrapRiff(chunks), "accepted truncated chunk header inside RIFF");
    }
    {
        Bytes chunks;
        pushChunk(chunks, "fmt ", makePcmFmt(22050));
        pushChunk(chunks, "data", pcmPayload);
        pushTag(chunks, "JUNK");
        pushU32(chunks, 10);
        chunks.insert(chunks.end(), {'a', 'b', 'c', 'd'}); // only 4 of 10 bytes
        expectReject(wrapRiff(chunks), "accepted truncated chunk payload inside RIFF");
    }
    {
        Bytes badInfo;
        pushTag(badInfo, "INFO");
        pushTag(badInfo, "INAM"); // truncated INFO subchunk header
        Bytes chunks;
        pushChunk(chunks, "fmt ", makePcmFmt(22050));
        pushChunk(chunks, "data", pcmPayload);
        pushChunk(chunks, "LIST", badInfo);
        expectReject(wrapRiff(chunks), "accepted truncated INFO subchunk header");
    }
    {
        Bytes badInfo;
        pushTag(badInfo, "INFO");
        pushTag(badInfo, "INAM");
        pushU32(badInfo, 10);
        badInfo.insert(badInfo.end(), {'a', 'b'}); // only 2 of 10 bytes
        Bytes chunks;
        pushChunk(chunks, "fmt ", makePcmFmt(22050));
        pushChunk(chunks, "data", pcmPayload);
        pushChunk(chunks, "LIST", badInfo);
        expectReject(wrapRiff(chunks), "accepted truncated INFO subchunk payload");
    }
    {
        Bytes shortFmt = makePcmFmt(22050);
        shortFmt.resize(12);
        Bytes chunks;
        pushChunk(chunks, "fmt ", shortFmt);
        pushChunk(chunks, "data", pcmPayload);
        expectReject(wrapRiff(chunks), "accepted short fmt chunk");
    }
    {
        Bytes adpcmNoExt = makeAdpcmFmt();
        adpcmNoExt.resize(16);
        Bytes chunks;
        pushChunk(chunks, "fmt ", adpcmNoExt);
        pushChunk(chunks, "fact", makeFact(2000));
        pushChunk(chunks, "data", adpcmData);
        expectReject(wrapRiff(chunks), "accepted ADPCM without fmt extension");
    }

    // Wrong signatures and short RIFF size.
    {
        Bytes bad = pcmFile;
        bad[0] = 'X';
        expectReject(bad, "accepted bad RIFF magic");
    }
    {
        Bytes bad = pcmFile;
        bad[8] = 'A';
        expectReject(bad, "accepted bad WAVE form");
    }
    {
        Bytes bad;
        pushTag(bad, "RIFF");
        pushU32(bad, 2); // < 4
        pushTag(bad, "WAVE");
        expectReject(bad, "accepted short RIFF size");
    }

    // Overflowed 32-bit sizes (RIFF size, chunk size, INFO subchunk size, cue, smpl).
    for (std::uint32_t bogus : {0xFFFFFFFFu, 0xFFFFFFF8u, 0xFFFFFFFEu}) {
        Bytes badRiff;
        pushTag(badRiff, "RIFF");
        pushU32(badRiff, bogus);
        pushTag(badRiff, "WAVE");
        expectReject(badRiff, "accepted overflowed RIFF size");

        Bytes badChunk;
        pushTag(badChunk, "JUNK");
        pushU32(badChunk, bogus);
        expectReject(wrapRiff(badChunk), "accepted overflowed chunk size");
    }
    {
        Bytes badInfo;
        pushTag(badInfo, "INFO");
        pushTag(badInfo, "INAM");
        pushU32(badInfo, 0xFFFFFFFFu);
        Bytes chunks;
        pushChunk(chunks, "fmt ", makePcmFmt(22050));
        pushChunk(chunks, "data", pcmPayload);
        pushChunk(chunks, "LIST", badInfo);
        expectReject(wrapRiff(chunks), "accepted overflowed INFO subchunk");
    }
    {
        Bytes badCue;
        pushU32(badCue, 0x10000000u); // overflows 4 + count * 24 on 32-bit
        Bytes chunks;
        pushChunk(chunks, "fmt ", makePcmFmt(22050));
        pushChunk(chunks, "data", pcmPayload);
        pushChunk(chunks, "cue ", badCue);
        expectReject(wrapRiff(chunks), "accepted overflowed cue count");
    }
    {
        Bytes badSmpl;
        for (int i = 0; i < 7; ++i) pushU32(badSmpl, 0);
        pushU32(badSmpl, 0x10000000u);
        pushU32(badSmpl, 0xFFFFFFFFu);
        Bytes chunks;
        pushChunk(chunks, "fmt ", makePcmFmt(22050));
        pushChunk(chunks, "data", pcmPayload);
        pushChunk(chunks, "smpl", badSmpl);
        expectReject(wrapRiff(chunks), "accepted overflowed smpl counts");
    }

    // Duplicates: fmt, data, fact, LIST/INFO, acid, cue, smpl.
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050));
        pushChunk(c, "fmt ", makePcmFmt(22050));
        pushChunk(c, "data", pcmPayload);
        expectReject(wrapRiff(c), "accepted duplicate fmt");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050));
        pushChunk(c, "data", pcmPayload);
        pushChunk(c, "data", pcmPayload);
        expectReject(wrapRiff(c), "accepted duplicate data");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makeAdpcmFmt());
        pushChunk(c, "fact", makeFact(2000));
        pushChunk(c, "fact", makeFact(2000));
        pushChunk(c, "data", adpcmData);
        expectReject(wrapRiff(c), "accepted duplicate fact");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050));
        pushChunk(c, "data", pcmPayload);
        pushChunk(c, "LIST", makeInfoList());
        pushChunk(c, "LIST", makeInfoList());
        expectReject(wrapRiff(c), "accepted duplicate LIST/INFO");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050));
        pushChunk(c, "data", pcmPayload);
        pushChunk(c, "acid", acidBytes);
        pushChunk(c, "acid", acidBytes);
        expectReject(wrapRiff(c), "accepted duplicate acid");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050));
        pushChunk(c, "data", pcmPayload);
        pushChunk(c, "cue ", cueBytes);
        pushChunk(c, "cue ", cueBytes);
        expectReject(wrapRiff(c), "accepted duplicate cue");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050));
        pushChunk(c, "data", pcmPayload);
        pushChunk(c, "smpl", smplBytes);
        pushChunk(c, "smpl", smplBytes);
        expectReject(wrapRiff(c), "accepted duplicate smpl");
    }

    // Missing chunks, empty data, misaligned data.
    {
        Bytes c;
        pushChunk(c, "data", pcmPayload);
        expectReject(wrapRiff(c), "accepted missing fmt");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050));
        expectReject(wrapRiff(c), "accepted missing data");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050));
        pushChunk(c, "data", Bytes{});
        expectReject(wrapRiff(c), "accepted empty data");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050));
        pushChunk(c, "data", Bytes{'\x01', '\x02', '\x03'});
        expectReject(wrapRiff(c), "accepted misaligned PCM data");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makeAdpcmFmt());
        pushChunk(c, "data", adpcmData);
        expectReject(wrapRiff(c), "accepted ADPCM without fact");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makeAdpcmFmt());
        pushChunk(c, "fact", makeFact(1000));
        pushChunk(c, "data", Bytes(510, '\0'));
        expectReject(wrapRiff(c), "accepted misaligned ADPCM data");
    }

    // Unsupported layouts and invalid extension sizes.
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050, 2, 16, 4));
        pushChunk(c, "data", Bytes(8, '\0'));
        expectReject(wrapRiff(c), "accepted stereo PCM");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050, 1, 8, 1));
        pushChunk(c, "data", Bytes(4, '\0'));
        expectReject(wrapRiff(c), "accepted 8-bit PCM");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050, 1, 16, 2, 44100, true, 2));
        pushChunk(c, "data", pcmPayload);
        expectReject(wrapRiff(c), "accepted PCM nonzero cbSize");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050, 1, 16, 2, 99999));
        pushChunk(c, "data", pcmPayload);
        expectReject(wrapRiff(c), "accepted PCM wrong avgBytesPerSec");
    }
    {
        Bytes fmt = makePcmFmt(22050);
        fmt[0] = 3; // WAVE_FORMAT_IEEE_FLOAT
        Bytes c;
        pushChunk(c, "fmt ", fmt);
        pushChunk(c, "data", Bytes(8, '\0'));
        expectReject(wrapRiff(c), "accepted unsupported format tag");
    }
    {
        Bytes fmt = makeAdpcmFmt(22050, 512, 1012, 30, 7, 4);
        Bytes c;
        pushChunk(c, "fmt ", fmt);
        pushChunk(c, "fact", makeFact(2000));
        pushChunk(c, "data", adpcmData);
        expectReject(wrapRiff(c), "accepted ADPCM wrong cbSize");
    }
    {
        Bytes fmt = makeAdpcmFmt(22050, 512, 1012, 32, 6, 4);
        Bytes c;
        pushChunk(c, "fmt ", fmt);
        pushChunk(c, "fact", makeFact(2000));
        pushChunk(c, "data", adpcmData);
        expectReject(wrapRiff(c), "accepted ADPCM wrong numCoef");
    }
    {
        Bytes fmt = makeAdpcmFmt(22050, 512, 1010, 32, 7, 4);
        Bytes c;
        pushChunk(c, "fmt ", fmt);
        pushChunk(c, "fact", makeFact(2000));
        pushChunk(c, "data", adpcmData);
        expectReject(wrapRiff(c), "accepted ADPCM wrong samplesPerBlock");
    }
    {
        Bytes fmt = makeAdpcmFmt();
        fmt.push_back('\0');
        fmt.push_back('\0'); // 52 bytes with cbSize=32
        Bytes c;
        pushChunk(c, "fmt ", fmt);
        pushChunk(c, "fact", makeFact(2000));
        pushChunk(c, "data", adpcmData);
        expectReject(wrapRiff(c), "accepted ADPCM oversize fmt");
    }

    // Invalid fact counts and metadata chunk sizes.
    for (std::uint32_t badFact : {0u, 1012u, 2025u}) {
        Bytes c;
        pushChunk(c, "fmt ", makeAdpcmFmt());
        pushChunk(c, "fact", makeFact(badFact));
        pushChunk(c, "data", adpcmData);
        expectReject(wrapRiff(c), "accepted invalid ADPCM fact count");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050));
        pushChunk(c, "fact", makeFact(4)); // data has 3 frames
        pushChunk(c, "data", pcmPayload);
        expectReject(wrapRiff(c), "accepted mismatched PCM fact count");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makeAdpcmFmt());
        pushChunk(c, "fact", Bytes(8, '\0'));
        pushChunk(c, "data", adpcmData);
        expectReject(wrapRiff(c), "accepted oversize fact chunk");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050));
        pushChunk(c, "data", pcmPayload);
        pushChunk(c, "acid", Bytes(20, '\0'));
        expectReject(wrapRiff(c), "accepted wrong acid size");
    }
    {
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050));
        pushChunk(c, "data", pcmPayload);
        pushChunk(c, "LIST", Bytes{'I', 'N'});
        expectReject(wrapRiff(c), "accepted short LIST chunk");
    }
    {
        Bytes badCue = makeCueChunk(1);
        badCue.pop_back();
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050));
        pushChunk(c, "data", pcmPayload);
        pushChunk(c, "cue ", badCue);
        expectReject(wrapRiff(c), "accepted truncated cue chunk");
    }
    {
        Bytes badSmpl = makeSmplChunk(1, 0);
        badSmpl.pop_back();
        Bytes c;
        pushChunk(c, "fmt ", makePcmFmt(22050));
        pushChunk(c, "data", pcmPayload);
        pushChunk(c, "smpl", badSmpl);
        expectReject(wrapRiff(c), "accepted truncated smpl chunk");
    }
}

void corpus(const pp::fs::path& root) {
    std::size_t totalFiles = 0;
    std::size_t adpcmFiles = 0;
    std::size_t pcm22Files = 0;
    std::size_t pcm44Files = 0;
    std::size_t infoFiles = 0;
    std::size_t infoEntries = 0;
    std::size_t oddEntries = 0;
    std::size_t acidFiles = 0;
    std::uint64_t adpcmBytes = 0;
    std::uint64_t adpcmFrames = 0;
    std::uint64_t adpcmExcess = 0;
    std::uint64_t minExcess = std::numeric_limits<std::uint64_t>::max();
    std::uint64_t maxExcess = 0;
    std::uint64_t pcm22Bytes = 0;
    std::uint64_t pcm22Frames = 0;
    std::uint64_t pcm44Bytes = 0;
    std::uint64_t pcm44Frames = 0;

    for (const auto& entry : pp::fs::recursive_directory_iterator(root)) {
        auto ext = entry.path().extension().string();
        for (char& ch : ext) {
            if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        }
        if (ext != ".wav" || entry.is_symlink() || !entry.is_regular_file()) continue;

        pp::Reader r(entry.path());
        const pp::Wave w(r);
        require(r.pos == r.bytes.size(), "WAVE corpus trailing bytes");
        require(w.channels == 1, "WAVE corpus non-mono");
        require(w.unknownChunks == 0 && !w.cue.has_value() && !w.smpl.has_value(),
                "WAVE corpus unexpected chunks");

        ++totalFiles;
        if (w.isAdpcm()) {
            require(w.avgBytesPerSec == 11155, "WAVE corpus ADPCM byte rate");
            require(w.sampleRate == 22050 && w.bitsPerSample == 4 && w.blockAlign == 512 &&
                        w.adpcm.has_value() && w.adpcm->samplesPerBlock == 1012,
                    "WAVE corpus ADPCM layout");
            ++adpcmFiles;
            adpcmBytes += w.data.size;
            adpcmFrames += w.sampleFrames;
            adpcmExcess += w.excessFrames;
            if (w.excessFrames < minExcess) minExcess = w.excessFrames;
            if (w.excessFrames > maxExcess) maxExcess = w.excessFrames;
        } else if (w.isPcm()) {
            require(w.bitsPerSample == 16 && w.blockAlign == 2 && w.excessFrames == 0,
                    "WAVE corpus PCM layout");
            if (w.sampleRate == 22050) {
                ++pcm22Files;
                pcm22Bytes += w.data.size;
                pcm22Frames += w.sampleFrames;
            } else if (w.sampleRate == 44100) {
                ++pcm44Files;
                pcm44Bytes += w.data.size;
                pcm44Frames += w.sampleFrames;
            } else {
                require(false, "WAVE corpus PCM sample rate");
            }
        } else {
            require(false, "WAVE corpus format tag");
        }

        if (w.info.has_value()) ++infoFiles;
        infoEntries += w.infoEntries.size();
        for (const auto& field : w.infoEntries) oddEntries += field.value.view(r).size() % 2;
        if (w.acid.has_value()) {
            require(w.acid->size == 24, "WAVE corpus acid size");
            ++acidFiles;
        }
    }

    require(totalFiles == 118, "WAVE corpus file count");
    require(adpcmFiles == 106 && adpcmBytes == 4268032 && adpcmFrames == 8388020,
            "WAVE corpus ADPCM totals");
    require(adpcmExcess == 48012 && minExcess == 5 && maxExcess == 1002,
            "WAVE corpus ADPCM padding");
    require(pcm22Files == 9 && pcm22Bytes == 614826 && pcm22Frames == 307413,
            "WAVE corpus PCM 22050 totals");
    require(pcm44Files == 3 && pcm44Bytes == 9979710 && pcm44Frames == 4989855,
            "WAVE corpus PCM 44100 totals");
    require(infoFiles == 97 && acidFiles == 3, "WAVE corpus metadata counts");
    require(infoEntries == 291 && oddEntries == 194, "WAVE corpus INFO field counts");

    std::cout << "WAVE files=" << totalFiles << " adpcm=" << adpcmFiles
              << " pcm=" << (pcm22Files + pcm44Files) << " adpcm_frames=" << adpcmFrames
              << " excess=" << adpcmExcess << " info=" << infoFiles << " acid=" << acidFiles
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
