#define PP_EXTERNAL_IMAGES_CPU_ONLY 1
#define PP_PLACED_MODELS_CPU_ONLY 1

#include "assets.hpp"
#include "core/stex.hpp"
#include "renderer/external_images.hpp"
#include "renderer/placed_models.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;
using pp::ExternalImageCorpus;
using pp::ExternalImageMatchResult;
using pp::ExternalImageMatchStatus;
using pp::ExternalMipGenOptions;
using pp::ModelGroupVisibilityPolicy;
using pp::ModelTextureRequest;
using pp::PlacedModelAssemblyOptions;
using pp::PlacedModelScene;
using pp::PlacedModelSpec;
using pp::Point;
using pp::Reader;
using pp::SsmModelCorpus;
using pp::StexMaterialMetadata;
using pp::StexTexture;
using pp::StxTextureCorpus;
using pp::TextureUploadPlan;
using pp::require;

template <class Action>
void expectThrowsRuntimeError(Action action, const char* label) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error(std::string("expected std::runtime_error: ") + label);
}

class TempDirGuard {
public:
    explicit TempDirGuard(std::string_view tag) {
        const fs::path base = fs::temp_directory_path();
        const auto stamp = static_cast<std::uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        const auto salt = reinterpret_cast<std::uintptr_t>(this);
        for (std::uint32_t attempt = 0u; attempt < 1024u; ++attempt) {
            const std::string name =
                "pp_ext_img_" + std::string(tag) + "_" +
                std::to_string(stamp) + "_" +
                std::to_string(salt) + "_" +
                std::to_string(attempt);
            const fs::path candidate = base / name;
            std::error_code ec;
            if (fs::create_directory(candidate, ec) && !ec) {
                path_ = candidate;
                return;
            }
        }
        throw std::runtime_error("failed to create unique temporary test directory");
    }

    ~TempDirGuard() noexcept {
        if (!path_.empty()) {
            std::error_code ec;
            fs::remove_all(path_, ec);
        }
    }

    TempDirGuard(const TempDirGuard&) = delete;
    TempDirGuard& operator=(const TempDirGuard&) = delete;

    const fs::path& path() const noexcept { return path_; }

private:
    fs::path path_;
};

void writeBinaryFile(const fs::path& filePath, const std::vector<char>& bytes) {
    if (filePath.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(filePath.parent_path(), ec);
        require(!ec, "failed to create parent directory for synthetic test file");
    }
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    require(static_cast<bool>(out), "failed to open synthetic test file for write");
    if (!bytes.empty()) {
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        require(static_cast<bool>(out), "failed to write synthetic test file bytes");
    }
}

void writeStubJpeg(const fs::path& filePath) {
    // Minimal synthetic JPEG SOI/EOI markers (matching/indexing tests never invoke WIC).
    static const std::vector<char> kStubJpeg = {
        static_cast<char>(0xFFu),
        static_cast<char>(0xD8u),
        static_cast<char>(0xFFu),
        static_cast<char>(0xD9u),
    };
    writeBinaryFile(filePath, kStubJpeg);
}

struct ByteBuilder {
    std::vector<char> data;

    void u8(std::uint8_t v) { data.push_back(static_cast<char>(v)); }
    void u16(std::uint16_t v) {
        u8(static_cast<std::uint8_t>(v & 0xFFu));
        u8(static_cast<std::uint8_t>((v >> 8u) & 0xFFu));
    }
    void u32(std::uint32_t v) {
        u16(static_cast<std::uint16_t>(v & 0xFFFFu));
        u16(static_cast<std::uint16_t>((v >> 16u) & 0xFFFFu));
    }
    void patchU32(std::size_t offset, std::uint32_t v) {
        data.at(offset + 0u) = static_cast<char>(v & 0xFFu);
        data.at(offset + 1u) = static_cast<char>((v >> 8u) & 0xFFu);
        data.at(offset + 2u) = static_cast<char>((v >> 16u) & 0xFFu);
        data.at(offset + 3u) = static_cast<char>((v >> 24u) & 0xFFu);
    }
    void f32(float v) {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &v, sizeof bits);
        u32(bits);
    }
    void fill(std::size_t n, std::uint8_t val = 0u) {
        data.insert(data.end(), n, static_cast<char>(val));
    }
    void ascii(std::string_view s) {
        data.insert(data.end(), s.begin(), s.end());
    }
    void str(std::string_view s) {
        u16(static_cast<std::uint16_t>(s.size()));
        ascii(s);
    }
};

std::vector<char> makeMinimalSsmBytes(std::string_view textureRef) {
    ByteBuilder b;
    b.ascii("SSMO");
    b.u32(1u);
    // 3 vertices, 1 triangle, 1 material, 1 frame, 0 clips, 1 group, 0 modelTags.
    for (std::uint16_t n : std::array<std::uint16_t, 7>{3u, 1u, 1u, 1u, 0u, 1u, 0u}) {
        b.u16(n);
    }

    // 1 triangle in group 0.
    b.u16(0u);
    b.u16(1u);
    b.u16(2u);
    b.fill(2u);
    for (float uv : std::array<float, 6>{0.f, 0.f, 1.f, 0.f, 0.f, 1.f}) {
        b.f32(uv);
    }
    b.u16(0u);
    b.fill(2u);

    // 1 material.
    b.fill(4u);
    b.str(textureRef);

    // 1 frame with groupByte=1 (visible) and 3 vertices.
    b.fill(8u);
    b.str("Frame-0");
    b.u8(1u);
    const std::array<Point, 3> pts{{{0.f, 0.f, 0.f}, {1.f, 0.f, 0.f}, {0.f, 1.f, 0.f}}};
    for (const Point& p : pts) {
        b.f32(p.x);
        b.f32(p.y);
        b.f32(p.z);
    }

    // 1 group with visible flag 0x02, 1 skin referencing material 0, 0 group tags.
    b.u32(0x02u);
    b.u32(0u);
    b.str("mesh");
    b.u16(1u);
    b.u16(0u);
    b.str("NewSkin");
    b.u16(0u);
    return b.data;
}

std::vector<char> makeSyntheticStex4x4Bytes(
    std::string_view format,
    const std::vector<std::pair<std::string, std::string>>& headerTags,
    const std::vector<std::pair<std::string, std::string>>& descriptorTags,
    std::uint8_t baseAlphaByte = 255u) {
    const bool hasAlpha = (format == "8888" || format == "5551");
    const bool packed = (format == "555" || format == "5551");
    const std::uint32_t bpp = packed ? 2u : 3u;
    constexpr std::uint32_t kWidth = 4u;
    constexpr std::uint32_t kHeight = 4u;
    const std::uint32_t rowStride = kWidth * bpp;

    ByteBuilder b;
    b.ascii("STEX");
    b.u32(1u);
    b.fill(8u);
    b.u32(kWidth);
    b.u32(kHeight);
    b.u32(1u);
    b.fill(4u);
    b.u32(static_cast<std::uint32_t>(headerTags.size()));
    b.u32(0u);
    b.ascii("STEX");

    for (const auto& kv : headerTags) {
        b.str(kv.first);
        b.str(kv.second);
    }

    b.str(format);
    b.u32(kWidth);
    b.u32(kHeight);
    b.fill(1104u);
    b.u16(static_cast<std::uint16_t>(descriptorTags.size()));
    for (const auto& kv : descriptorTags) {
        b.str(kv.first);
        b.str(kv.second);
    }

    const std::size_t mipEntryOffset = b.data.size();
    b.u32(kWidth);
    b.u32(kHeight);
    b.u32(rowStride);
    b.fill(16u);
    b.u32(0u); // colorOffset
    b.u32(0u); // alphaOffset

    const std::uint32_t colorOffset = static_cast<std::uint32_t>(b.data.size());
    b.fill(static_cast<std::size_t>(kHeight) * static_cast<std::size_t>(rowStride), 0x80u);

    std::uint32_t alphaOffset = 0u;
    if (hasAlpha) {
        alphaOffset = static_cast<std::uint32_t>(b.data.size());
        b.fill(static_cast<std::size_t>(kWidth) * static_cast<std::size_t>(kHeight), baseAlphaByte);
    }

    b.patchU32(mipEntryOffset + 28u, colorOffset);
    b.patchU32(mipEntryOffset + 32u, alphaOffset);
    return b.data;
}

const ModelTextureRequest* findRequestByLabel(const PlacedModelScene& scene,
                                              std::string_view label) noexcept {
    for (const ModelTextureRequest& req : scene.textureRequests) {
        if (req.label == label) {
            return &req;
        }
    }
    return nullptr;
}

void testCorpusScanClassificationAndSafety() {
    TempDirGuard tmp("scan");
    const fs::path root = tmp.path() / "jpg";

    writeStubJpeg(root / "Home/models/world models/Skeletal_remains/skeletal_remains.jpg");
    writeStubJpeg(root / "Home/models/world models/Skeletal_remains/skeletal_remains_mask.jpg");
    writeStubJpeg(root / "Home/models/trees/models/Conifer.JPG");
    writeStubJpeg(root / "Home/models/trees/models/conifer_alpha.jpeg");
    writeStubJpeg(root / "Home/models/world models/nest/nest.jpg");
    writeStubJpeg(root / "Home/models/misc/_mask.jpg");
    writeStubJpeg(root / "Home/models/misc/_alpha.jpg");

    writeBinaryFile(root / "Home/models/misc/notes.txt", {'h', 'i'});
    writeBinaryFile(root / "Home/models/misc/ignore.png", {'p', 'n', 'g'});
    writeBinaryFile(root / "Home/models/misc/.jpg", {'x'});

    const ExternalImageCorpus corpus = pp::scanExternalImageFolder(root);
    require(corpus.entries.size() == 7u, "expected 7 discovered JPEG files");
    require(corpus.alphaCompanionCount == 2u, "expected 2 alpha companions (_alpha + _mask)");
    require(corpus.rgbCandidateCount == 5u, "expected 5 RGB candidates (bare _alpha/_mask stay RGB)");
    require(corpus.skippedNonJpeg == 3u, "expected 3 skipped non-JPEG files");
    require(corpus.skippedSymlinks == 0u, "expected 0 skipped symlinks");
    require(corpus.skippedUnsafePaths == 0u, "expected 0 skipped unsafe paths");

    bool sawSkeletalMask = false;
    bool sawConiferAlpha = false;
    bool sawBareMask = false;
    bool sawBareAlpha = false;
    for (std::size_t i = 0u; i < corpus.entries.size(); ++i) {
        const auto& e = corpus.entries[i];
        require(e.imageId == static_cast<std::uint32_t>(i + 1u), "deterministic 1-based imageId");
        if (i > 0u) {
            require(corpus.entries[i - 1u].normalizedRelPath <= e.normalizedRelPath,
                    "entries must be sorted deterministically");
        }
        if (e.normalizedStem == "skeletal_remains_mask") {
            require(e.isAlphaCompanion, "skeletal_remains_mask must be flagged as alpha companion");
            sawSkeletalMask = true;
        } else if (e.normalizedStem == "conifer_alpha") {
            require(e.isAlphaCompanion, "conifer_alpha must be flagged as alpha companion");
            sawConiferAlpha = true;
        } else if (e.normalizedStem == "_mask") {
            require(!e.isAlphaCompanion, "bare _mask must not be flagged as alpha companion");
            sawBareMask = true;
        } else if (e.normalizedStem == "_alpha") {
            require(!e.isAlphaCompanion, "bare _alpha must not be flagged as alpha companion");
            sawBareAlpha = true;
        }
    }
    require(sawSkeletalMask && sawConiferAlpha && sawBareMask && sawBareAlpha,
            "missing expected scanned entries");

    expectThrowsRuntimeError(
        [&] { (void)pp::scanExternalImageFolder(tmp.path() / "does_not_exist"); },
        "missing external image root");
    expectThrowsRuntimeError(
        [&] { (void)pp::scanExternalImageFolder(root / "Home/models/world models/nest/nest.jpg"); },
        "regular file as external image root");
}

void testMaskAndAlphaCompanionMatching() {
    TempDirGuard tmp("mask_alpha");
    const fs::path root = tmp.path() / "jpg";

    writeStubJpeg(root / "Home/models/world models/Skeletal_remains/skeletal_remains.jpg");
    writeStubJpeg(root / "Home/models/world models/Skeletal_remains/Skeletal_Remains_Mask.JPG");
    writeStubJpeg(root / "Home/models/trees/models/conifer.jpg");
    writeStubJpeg(root / "Home/models/trees/models/conifer_alpha.jpg");
    writeStubJpeg(root / "Home/models/dir_a/cross_dir.jpg");
    writeStubJpeg(root / "Home/models/dir_b/cross_dir_mask.jpg");
    writeStubJpeg(root / "Home/models/dir_c/no_comp.jpg");

    const ExternalImageCorpus corpus = pp::scanExternalImageFolder(root);

    // 1. Same-directory _mask companion binds cleanly (case-insensitive).
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "skeletal_remains.stx", true, true);
        require(res.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "skeletal_remains.stx must bind RGB + _mask companion");
        require(res.bound() && res.hasAlpha(), "skeletal_remains must report bound + hasAlpha");
        require(res.rgbRelativePath ==
                    "Home/models/world models/Skeletal_remains/skeletal_remains.jpg",
                "skeletal_remains RGB relative path mismatch");
        require(res.alphaRelativePath ==
                    "Home/models/world models/Skeletal_remains/Skeletal_Remains_Mask.JPG",
                "skeletal_remains _mask relative path mismatch");
    }

    // 2. file; prefix and uppercase STX label resolve identically.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "file;models\\world models\\Skeletal_remains\\SKELETAL_REMAINS.STX", true, true);
        require(res.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "file;-prefixed skeletal_remains.stx must bind RGB + _mask");
    }

    // 3. Opaque STEX must never attach _mask or _alpha even when present in same directory.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "skeletal_remains.stx", false, false);
        require(res.status == ExternalImageMatchStatus::BoundRgbOnly,
                "opaque STEX must bind RGB only");
        require(res.bound() && !res.hasAlpha() && res.alphaImageId == 0u && res.alphaPath.empty(),
                "opaque STEX must not attach alpha companion");
    }

    // 4. Existing _alpha companion binding remains intact.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "conifer.stx", true, true);
        require(res.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "conifer.stx must bind RGB + _alpha");
        require(res.alphaRelativePath == "Home/models/trees/models/conifer_alpha.jpg",
                "conifer _alpha relative path mismatch");
    }

    // 5. Cross-directory _mask companion must NEVER bind across directories.
    {
        const ExternalImageMatchResult reqRes = pp::resolveExternalImagesForStex(
            corpus, "cross_dir.stx", true, true);
        require(reqRes.status == ExternalImageMatchStatus::MissingAlphaCompanion,
                "cross-directory _mask must fail closed as MissingAlphaCompanion when required");
        require(!reqRes.bound() && reqRes.rgbImageId == 0u && reqRes.rgbPath.empty() &&
                    reqRes.rgbRelativePath.empty() && reqRes.alphaImageId == 0u &&
                    reqRes.alphaPath.empty(),
                "failed MissingAlphaCompanion result must clear bound paths");

        const ExternalImageMatchResult optRes = pp::resolveExternalImagesForStex(
            corpus, "cross_dir.stx", true, false);
        require(optRes.status == ExternalImageMatchStatus::BoundRgbOnly,
                "cross-directory _mask must stay unbound when alpha companion is optional");
        require(optRes.bound() && !optRes.hasAlpha(),
                "optional alpha fallback must bind RGB only");
    }

    // 6. Missing companion when optional vs required.
    {
        const ExternalImageMatchResult reqRes = pp::resolveExternalImagesForStex(
            corpus, "no_comp.stx", true, true);
        require(reqRes.status == ExternalImageMatchStatus::MissingAlphaCompanion,
                "missing required companion must fail closed");
        const ExternalImageMatchResult optRes = pp::resolveExternalImagesForStex(
            corpus, "no_comp.stx", true, false);
        require(optRes.status == ExternalImageMatchStatus::BoundRgbOnly,
                "missing optional companion must bind RGB only");
    }
}

void testAlphaAndMaskAmbiguityAndTagDisambiguation() {
    TempDirGuard tmp("alpha_ambig");
    const fs::path root = tmp.path() / "jpg";

    // Both _alpha and _mask in the same directory.
    writeStubJpeg(root / "Home/models/dual/dual.jpg");
    writeStubJpeg(root / "Home/models/dual/dual_alpha.jpg");
    writeStubJpeg(root / "Home/models/dual/dual_mask.jpg");

    // Same-directory .jpg + .jpeg collision on _mask.
    writeStubJpeg(root / "Home/models/extdup/extdup.jpg");
    writeStubJpeg(root / "Home/models/extdup/extdup_mask.jpg");
    writeStubJpeg(root / "Home/models/extdup/extdup_mask.jpeg");

    // Unrelated file in same directory to ensure alphaTagHint never binds arbitrary names.
    writeStubJpeg(root / "Home/models/onlyrgb/onlyrgb.jpg");
    writeStubJpeg(root / "Home/models/onlyrgb/unrelated.jpg");

    const ExternalImageCorpus corpus = pp::scanExternalImageFolder(root);

    // 1. Both _alpha and _mask without hint -> fail closed (AmbiguousAlphaCompanion).
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "dual.stx", true, true);
        require(res.status == ExternalImageMatchStatus::AmbiguousAlphaCompanion,
                "both _alpha and _mask without hint must be AmbiguousAlphaCompanion");
        require(!res.bound() && res.rgbImageId == 0u && res.rgbPath.empty() &&
                    res.rgbRelativePath.empty() && res.alphaImageId == 0u,
                "AmbiguousAlphaCompanion must clear bound fields");
    }

    // 2. Both _alpha and _mask with non-disambiguating or unsafe alphaTagHint -> still fail closed.
    for (std::string_view badHint : {
             std::string_view("dual.tga"),
             std::string_view("other_mask.jpg"),
             std::string_view("../dual_mask.jpg"),
             std::string_view("C:dual_mask.jpg"),
             std::string_view("dual_mask.jpg/"),
         }) {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "dual.stx", true, true, {}, badHint);
        require(res.status == ExternalImageMatchStatus::AmbiguousAlphaCompanion,
                "non-matching or unsafe alphaTagHint must remain AmbiguousAlphaCompanion");
    }
    {
        const std::string nulHint("dual_mask\0.jpg", 14u);
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "dual.stx", true, true, {}, nulHint);
        require(res.status == ExternalImageMatchStatus::AmbiguousAlphaCompanion,
                "embedded NUL alphaTagHint must remain AmbiguousAlphaCompanion");
    }

    // 3. Evidenced STEX ExternAlphaMIP-0 tag disambiguates between _alpha and _mask safely.
    {
        const ExternalImageMatchResult maskRes = pp::resolveExternalImagesForStex(
            corpus, "dual.stx", true, true, {}, "C:\\art\\props\\dual_mask.tga");
        require(maskRes.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "evidenced _mask tag must disambiguate dual _alpha/_mask");
        require(maskRes.alphaRelativePath == "Home/models/dual/dual_mask.jpg",
                "disambiguated companion must be dual_mask.jpg");

        const ExternalImageMatchResult alphaRes = pp::resolveExternalImagesForStex(
            corpus, "dual.stx", true, true, {}, "dual_alpha.jpg");
        require(alphaRes.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "evidenced _alpha tag must disambiguate dual _alpha/_mask");
        require(alphaRes.alphaRelativePath == "Home/models/dual/dual_alpha.jpg",
                "disambiguated companion must be dual_alpha.jpg");
    }

    // 4. Same-directory _mask.jpg vs _mask.jpeg collision.
    {
        const ExternalImageMatchResult noHint = pp::resolveExternalImagesForStex(
            corpus, "extdup.stx", true, true);
        require(noHint.status == ExternalImageMatchStatus::AmbiguousAlphaCompanion,
                "_mask.jpg + _mask.jpeg without hint must be AmbiguousAlphaCompanion");

        const ExternalImageMatchResult stemHint = pp::resolveExternalImagesForStex(
            corpus, "extdup.stx", true, true, {}, "extdup_mask.tga");
        require(stemHint.status == ExternalImageMatchStatus::AmbiguousAlphaCompanion,
                "stem-only hint cannot disambiguate .jpg vs .jpeg");

        const ExternalImageMatchResult exactHint = pp::resolveExternalImagesForStex(
            corpus, "extdup.stx", true, true, {}, "extdup_mask.jpeg");
        require(exactHint.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "exact filename hint must disambiguate .jpg vs .jpeg");
        require(exactHint.alphaRelativePath == "Home/models/extdup/extdup_mask.jpeg",
                "exact filename disambiguation must select extdup_mask.jpeg");
    }

    // 5. alphaTagHint must NEVER bind an unrelated file or self-bind the RGB file as alpha.
    {
        const ExternalImageMatchResult unrelated = pp::resolveExternalImagesForStex(
            corpus, "onlyrgb.stx", true, true, {}, "unrelated.jpg");
        require(unrelated.status == ExternalImageMatchStatus::MissingAlphaCompanion,
                "alphaTagHint must never bind unrelated same-dir file as alpha");

        const ExternalImageMatchResult selfBind = pp::resolveExternalImagesForStex(
            corpus, "onlyrgb.stx", true, true, {}, "onlyrgb.jpg");
        require(selfBind.status == ExternalImageMatchStatus::MissingAlphaCompanion,
                "alphaTagHint must never self-bind RGB image as alpha");
    }
}

void testEggsFailClosedNoSpeciesGuessing() {
    TempDirGuard tmp("eggs");
    const fs::path root = tmp.path() / "jpg";

    const std::array<std::string_view, 5> speciesEggs = {
        "gastonia_eggs",
        "iguanodon_eggs",
        "styracosaurus_eggs",
        "trex_eggs",
        "triceratops_eggs",
    };
    for (std::string_view stem : speciesEggs) {
        writeStubJpeg(root / "Home/models/world models/eggs" / (std::string(stem) + ".jpg"));
    }

    const ExternalImageCorpus corpus = pp::scanExternalImageFolder(root);

    // eggs.stx has no eggs.jpg; must NEVER guess any of the 5 <species>_eggs.jpg files.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "eggs.stx", false, false);
        require(res.status == ExternalImageMatchStatus::MissingRgb,
                "eggs.stx must fail closed as MissingRgb when only species_eggs.jpg exist");
        require(!res.bound() && res.rgbImageId == 0u && res.rgbPath.empty(),
                "MissingRgb must leave RGB unbound");
    }
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "eggs.stx", false, false, "Home/models/world models/eggs/eggs.stx");
        require(res.status == ExternalImageMatchStatus::MissingRgb,
                "path hint must not cause eggs.stx to guess a species_eggs.jpg");
    }

    // Each species STX matches its own evidenced <species>_eggs.jpg uniquely.
    for (std::string_view stem : speciesEggs) {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, std::string(stem) + ".stx", false, false);
        require(res.status == ExternalImageMatchStatus::BoundRgbOnly,
                "species_eggs.stx must bind its own species_eggs.jpg");
        require(res.rgbRelativePath ==
                    ("Home/models/world models/eggs/" + std::string(stem) + ".jpg"),
                "species_eggs.stx matched wrong path");
    }
}

void testRgbAmbiguityAndSuffixBoundaryHints() {
    TempDirGuard tmp("rgb_ambig");
    const fs::path root = tmp.path() / "jpg";

    writeStubJpeg(root / "Home/models/dir_a/rock.jpg");
    writeStubJpeg(root / "Home/models/dir_b/rock.jpg");
    writeStubJpeg(root / "Home/models/dir_ab/rock.jpg");
    writeStubJpeg(root / "Home/a/shared/leaf.jpg");
    writeStubJpeg(root / "Home/b/shared/leaf.jpg");
    writeStubJpeg(root / "Home/same/dup.jpg");
    writeStubJpeg(root / "Home/same/dup.jpeg");

    const ExternalImageCorpus corpus = pp::scanExternalImageFolder(root);

    // 1. Ambiguous RGB without hint fails closed.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "rock.stx", false, false);
        require(res.status == ExternalImageMatchStatus::AmbiguousRgb,
                "duplicate RGB stems without hint must be AmbiguousRgb");
    }

    // 2. Suffix boundary check: "b/rock.stx" must NOT match "dir_b/rock" or "dir_ab/rock".
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "rock.stx", false, false, "b/rock.stx");
        require(res.status == ExternalImageMatchStatus::AmbiguousRgb,
                "partial segment suffix must not disambiguate RGB");
    }

    // 3. Exact relative directory suffix disambiguates uniquely.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "rock.stx", false, false, "dir_b\\rock.stx");
        require(res.status == ExternalImageMatchStatus::BoundRgbOnly,
                "exact directory suffix hint must disambiguate rock.stx");
        require(res.rgbRelativePath == "Home/models/dir_b/rock.jpg",
                "disambiguated rock.stx picked wrong candidate");
    }

    // 4. Unsafe hints (traversal, drive colon) cannot disambiguate.
    for (std::string_view badHint : {
             std::string_view("../dir_b/rock.stx"),
             std::string_view("C:\\dir_b\\rock.stx"),
             std::string_view("dir_b/./rock.stx"),
         }) {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "rock.stx", false, false, badHint);
        require(res.status == ExternalImageMatchStatus::AmbiguousRgb,
                "unsafe rawRefHint must not disambiguate RGB");
    }

    // 5. Suffix matching multiple candidates remains ambiguous.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "leaf.stx", false, false, "shared/leaf.stx");
        require(res.status == ExternalImageMatchStatus::AmbiguousRgb,
                "non-unique suffix hint must stay AmbiguousRgb");
    }

    // 6. Same-directory .jpg + .jpeg collision stays ambiguous even with dir hint.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "dup.stx", false, false, "same/dup.stx");
        require(res.status == ExternalImageMatchStatus::AmbiguousRgb,
                "same-dir .jpg + .jpeg RGB collision must fail closed as AmbiguousRgb");
    }

    // 7. Invalid / unsafe STX labels fail closed as MissingRgb.
    for (std::string_view badLabel : {
             std::string_view(""),
             std::string_view("   "),
             std::string_view("../rock.stx"),
             std::string_view("dir/."),
             std::string_view("rock/"),
             std::string_view("C:rock.stx"),
         }) {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, badLabel, false, false);
        require(res.status == ExternalImageMatchStatus::MissingRgb,
                "unsafe STX label must fail closed as MissingRgb");
    }
    {
        const std::string nulLabel("ro\0ck.stx", 9u);
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, nulLabel, false, false);
        require(res.status == ExternalImageMatchStatus::MissingRgb,
                "embedded NUL STX label must fail closed as MissingRgb");
    }
}

void testPlacedModelsEndToEndMaskAndEggsAndAmbiguity() {
    TempDirGuard tmp("placed_models");
    const fs::path modelsDir = tmp.path() / "models";
    const fs::path stxDir = tmp.path() / "stx";
    const fs::path jpgRoot = tmp.path() / "jpg";

    // Synthetic SSM models referencing each synthetic STX.
    writeBinaryFile(modelsDir / "skeletal_remains.ssm",
                    makeMinimalSsmBytes("file;skeletal_remains.stx"));
    writeBinaryFile(modelsDir / "eggs.ssm",
                    makeMinimalSsmBytes("file;eggs.stx"));
    writeBinaryFile(modelsDir / "dual_ambig.ssm",
                    makeMinimalSsmBytes("file;dual_ambig.stx"));
    writeBinaryFile(modelsDir / "dual_tagged.ssm",
                    makeMinimalSsmBytes("file;dual_tagged.stx"));
    writeBinaryFile(modelsDir / "non_externalized.ssm",
                    makeMinimalSsmBytes("file;non_externalized.stx"));

    // 1. 0295-skeletal_remains.stx: 4x4 8888 Externalized with alpha-test/blend tags.
    const std::vector<char> skelStxBytes = makeSyntheticStex4x4Bytes(
        "8888",
        {
            {"TXT-SortType", "Alpha"},
            {"TXT-RSAlphaBlend", "Yes"},
            {"TXT-RSAlphaTest", "Yes"},
            {"TXT-RSAlphaFunc", "Greater"},
            {"TXT-RSAlphaRef", "128"},
            {"TXT-RSZWrite", "No"},
            {"TXT-RSCull", "None"},
        },
        {
            {"Externalized", "Yes"},
            {"ExternRGBMIP-0", "skeletal_remains.jpg"},
            {"ExternAlphaMIP-0", "skeletal_remains_mask.jpg"},
        },
        0u);
    writeBinaryFile(stxDir / "0295-skeletal_remains.stx", skelStxBytes);

    // 2. 0288-eggs.stx: 4x4 888 Externalized; even with an authoring ExternRGBMIP-0 tag
    //    pointing at a species egg, it MUST NOT redirect or guess a species.
    const std::vector<char> eggsStxBytes = makeSyntheticStex4x4Bytes(
        "888",
        {
            {"TXT-RSZWrite", "True"},
            {"TXT-RSZTest", "True"},
            {"TXT-RSCull", "None"},
        },
        {
            {"Externalized", "Yes"},
            {"ExternRGBMIP-0", "trex_eggs.jpg"},
        });
    writeBinaryFile(stxDir / "0288-eggs.stx", eggsStxBytes);

    // 3. 0300-dual_ambig.stx: 4x4 8888 Externalized with both _alpha and _mask and NO tag hint.
    writeBinaryFile(
        stxDir / "0300-dual_ambig.stx",
        makeSyntheticStex4x4Bytes(
            "8888",
            {{"TXT-RSAlphaTest", "Yes"}, {"TXT-RSAlphaRef", "128"}},
            {{"Externalized", "Yes"}},
            0u));

    // 4. 0301-dual_tagged.stx: 4x4 8888 Externalized with both _alpha and _mask + ExternAlphaMIP-0.
    writeBinaryFile(
        stxDir / "0301-dual_tagged.stx",
        makeSyntheticStex4x4Bytes(
            "8888",
            {{"TXT-RSAlphaTest", "Yes"}, {"TXT-RSAlphaRef", "128"}},
            {
                {"Externalized", "Yes"},
                {"ExternAlphaMIP-0", "C:\\art\\dual_tagged_mask.tga"},
            },
            0u));

    // 5. 0302-non_externalized.stx: 4x4 888 with ExternRGBMIP-0 authoring tag ONLY (no Externalized).
    const std::vector<char> nonExtStxBytes = makeSyntheticStex4x4Bytes(
        "888",
        {{"TXT-RSZTest", "True"}},
        {
            {"ExternRGBMIP-0", "non_externalized.jpg"},
            {"ExternAlphaMIP-0", "non_externalized.jpg"},
        });
    writeBinaryFile(stxDir / "0302-non_externalized.stx", nonExtStxBytes);

    // Verify inspectStexMaterialMetadata tag extraction directly.
    {
        Reader skelReader(skelStxBytes);
        StexTexture skelStex(skelReader);
        const StexMaterialMetadata meta = pp::inspectStexMaterialMetadata(skelStex, true);
        require(meta.is4x4ExternalizedStub, "skeletal_remains must be 4x4 externalized stub");
        require(meta.hasExternRgbMip0Tag && meta.externRgbMip0TagValue == "skeletal_remains.jpg",
                "ExternRGBMIP-0 metadata mismatch");
        require(meta.hasExternAlphaMip0Tag &&
                    meta.externAlphaMip0TagValue == "skeletal_remains_mask.jpg",
                "ExternAlphaMIP-0 metadata mismatch");
    }
    {
        Reader nonExtReader(nonExtStxBytes);
        StexTexture nonExtStex(nonExtReader);
        const StexMaterialMetadata meta = pp::inspectStexMaterialMetadata(nonExtStex, true);
        require(!meta.hasExternalizedTag && !meta.is4x4ExternalizedStub,
                "ExternRGBMIP-0 alone must never mark a texture Externalized");
        require(meta.hasExternRgbMip0Tag && meta.hasExternAlphaMip0Tag,
                "authoring tags must still be recorded on non-externalized STEX");
    }

    // Synthetic external JPEG tree.
    writeStubJpeg(jpgRoot / "Home/models/world models/Skeletal_remains/skeletal_remains.jpg");
    writeStubJpeg(jpgRoot / "Home/models/world models/Skeletal_remains/skeletal_remains_mask.jpg");
    writeStubJpeg(jpgRoot / "Home/models/world models/eggs/gastonia_eggs.jpg");
    writeStubJpeg(jpgRoot / "Home/models/world models/eggs/iguanodon_eggs.jpg");
    writeStubJpeg(jpgRoot / "Home/models/world models/eggs/styracosaurus_eggs.jpg");
    writeStubJpeg(jpgRoot / "Home/models/world models/eggs/trex_eggs.jpg");
    writeStubJpeg(jpgRoot / "Home/models/world models/eggs/triceratops_eggs.jpg");
    writeStubJpeg(jpgRoot / "Home/models/dual/dual_ambig.jpg");
    writeStubJpeg(jpgRoot / "Home/models/dual/dual_ambig_alpha.jpg");
    writeStubJpeg(jpgRoot / "Home/models/dual/dual_ambig_mask.jpg");
    writeStubJpeg(jpgRoot / "Home/models/dual/dual_tagged.jpg");
    writeStubJpeg(jpgRoot / "Home/models/dual/dual_tagged_alpha.jpg");
    writeStubJpeg(jpgRoot / "Home/models/dual/dual_tagged_mask.jpg");
    writeStubJpeg(jpgRoot / "Home/models/non_ext/non_externalized.jpg");

    const SsmModelCorpus modelCorpus = pp::scanFlatSsmFolder(modelsDir);
    const StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(stxDir);
    const ExternalImageCorpus extCorpus = pp::scanExternalImageFolder(jpgRoot);

    const std::vector<PlacedModelSpec> placements = {
        PlacedModelSpec{"skeletal_remains.ssm", {}, "prop", 0.f, 0.f, 0.f, 0.f, 1.f},
        PlacedModelSpec{"eggs.ssm", {}, "prop", 10.f, 0.f, 0.f, 0.f, 1.f},
        PlacedModelSpec{"dual_ambig.ssm", {}, "prop", 20.f, 0.f, 0.f, 0.f, 1.f},
        PlacedModelSpec{"dual_tagged.ssm", {}, "prop", 30.f, 0.f, 0.f, 0.f, 1.f},
        PlacedModelSpec{"non_externalized.ssm", {}, "prop", 40.f, 0.f, 0.f, 0.f, 1.f},
    };

    PlacedModelAssemblyOptions opts{};
    opts.groupVisibility = ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
    opts.externalImages = &extCorpus;

    const PlacedModelScene scene = pp::assemblePlacedModels(placements, modelCorpus, stxCorpus, opts);
    require(scene.stats.assembledPlacements == 5u, "all 5 synthetic placements must assemble");
    require(scene.stats.externalizedStubTextureRequests == 4u,
            "expected 4 externalized stub texture requests");
    require(scene.stats.externalImageBoundRgbOnlyRequests == 0u,
            "expected 0 external RGB-only bindings");
    require(scene.stats.externalImageBoundRgbAndAlphaRequests == 2u,
            "expected 2 external RGB+alpha bindings (skeletal_remains + dual_tagged)");
    require(scene.stats.externalImageMissingRgbRequests == 1u,
            "expected 1 MissingRgb (eggs.stx)");
    require(scene.stats.externalImageMissingAlphaRequests == 0u,
            "expected 0 MissingAlphaCompanion");
    require(scene.stats.externalImageAmbiguousAlphaRequests == 1u,
            "expected 1 AmbiguousAlphaCompanion (dual_ambig.stx)");
    require(scene.stats.externalImageNoRootRequests == 0u,
            "expected 0 NoImageRoot");

    const ModelTextureRequest* skelReq = findRequestByLabel(scene, "skeletal_remains.stx");
    require(skelReq != nullptr, "missing skeletal_remains.stx request");
    require(skelReq->externalMatchStatus == ExternalImageMatchStatus::BoundRgbAndAlpha,
            "skeletal_remains.stx must bind via _mask");
    require(skelReq->hasExternalImage && skelReq->hasExternalAlpha,
            "skeletal_remains.stx must have RGB + alpha flags");
    require(skelReq->externalAlphaRelativePath ==
                "Home/models/world models/Skeletal_remains/skeletal_remains_mask.jpg",
            "skeletal_remains.stx alpha path mismatch");
    require(skelReq->preserveCutoutMipCoverage,
            "skeletal_remains.stx must preserve cutout mip coverage");

    const ModelTextureRequest* eggsReq = findRequestByLabel(scene, "eggs.stx");
    require(eggsReq != nullptr, "missing eggs.stx request");
    require(eggsReq->externalMatchStatus == ExternalImageMatchStatus::MissingRgb,
            "eggs.stx must remain MissingRgb (no species guessing)");
    require(!eggsReq->hasExternalImage && !eggsReq->hasExternalAlpha,
            "eggs.stx must stay on embedded STEX fallback");

    const ModelTextureRequest* ambigReq = findRequestByLabel(scene, "dual_ambig.stx");
    require(ambigReq != nullptr, "missing dual_ambig.stx request");
    require(ambigReq->externalMatchStatus == ExternalImageMatchStatus::AmbiguousAlphaCompanion,
            "dual_ambig.stx must fail closed as AmbiguousAlphaCompanion");
    require(!ambigReq->hasExternalImage && !ambigReq->hasExternalAlpha,
            "dual_ambig.stx must not bind external image");

    const ModelTextureRequest* taggedReq = findRequestByLabel(scene, "dual_tagged.stx");
    require(taggedReq != nullptr, "missing dual_tagged.stx request");
    require(taggedReq->externalMatchStatus == ExternalImageMatchStatus::BoundRgbAndAlpha,
            "dual_tagged.stx must disambiguate via ExternAlphaMIP-0");
    require(taggedReq->externalAlphaRelativePath == "Home/models/dual/dual_tagged_mask.jpg",
            "dual_tagged.stx must bind dual_tagged_mask.jpg");

    const ModelTextureRequest* nonExtReq = findRequestByLabel(scene, "non_externalized.stx");
    require(nonExtReq != nullptr, "missing non_externalized.stx request");
    require(!nonExtReq->isExternalizedStub &&
                nonExtReq->externalMatchStatus == ExternalImageMatchStatus::NotApplicable &&
                !nonExtReq->hasExternalImage,
            "non-externalized STEX must remain NotApplicable");

    // Verify no-root behavior preserves embedded STEX path cleanly.
    PlacedModelAssemblyOptions noRootOpts = opts;
    noRootOpts.externalImages = nullptr;
    const PlacedModelScene noRootScene =
        pp::assemblePlacedModels(placements, modelCorpus, stxCorpus, noRootOpts);
    require(noRootScene.stats.externalizedStubTextureRequests == 4u &&
                noRootScene.stats.externalImageNoRootRequests == 4u,
            "null externalImages must report NoImageRoot for all 4 externalized stubs");
}

void testCpuRgbaBleedAndMipGenSanity() {
    // 4x4 cutout texture: left half opaque warm bone (200, 180, 140, 255), right half black transparent.
    constexpr std::uint32_t kW = 4u;
    constexpr std::uint32_t kH = 4u;
    std::vector<std::uint8_t> rgba(static_cast<std::size_t>(kW) * kH * 4u, 0u);
    for (std::uint32_t y = 0u; y < kH; ++y) {
        for (std::uint32_t x = 0u; x < kW; ++x) {
            const std::size_t p = (static_cast<std::size_t>(y) * kW + x) * 4u;
            if (x < 2u) {
                rgba[p + 0u] = 200u;
                rgba[p + 1u] = 180u;
                rgba[p + 2u] = 140u;
                rgba[p + 3u] = 255u;
            } else {
                rgba[p + 0u] = 0u;
                rgba[p + 1u] = 0u;
                rgba[p + 2u] = 0u;
                rgba[p + 3u] = 0u;
            }
        }
    }

    ExternalMipGenOptions mipOpts{};
    mipOpts.hasAlpha = true;
    mipOpts.preserveCutoutCoverage = true;
    mipOpts.cutoutAlphaReference = 128.5f / 255.f;
    const TextureUploadPlan plan =
        pp::buildExternalImageUploadPlanFromRgba(kW, kH, rgba, mipOpts);
    require(plan.width == 4u && plan.height == 4u && plan.levels.size() == 3u,
            "expected full 4x4 -> 2x2 -> 1x1 mip chain");

    // Verify alpha bytes in mip 0 were untouched and RGB bled into adjacent transparent column x=2.
    for (std::uint32_t y = 0u; y < kH; ++y) {
        const std::size_t p2 = (static_cast<std::size_t>(y) * kW + 2u) * 4u;
        require(plan.levels[0].rgba[p2 + 3u] == 0u, "bleed must preserve transparent alpha byte");
        require(plan.levels[0].rgba[p2 + 0u] == 200u &&
                    plan.levels[0].rgba[p2 + 1u] == 180u &&
                    plan.levels[0].rgba[p2 + 2u] == 140u,
                "bleed must dilate adjacent opaque RGB into transparent edge");
    }
}

void testDinosaurShortAlphaSuffixResolutionAndSafety() {
    TempDirGuard tmp("dino_short_a");
    const fs::path root = tmp.path() / "jpg";

    // Evidenced Mission 11 dinosaur pairs in Home/models/animals/.
    writeStubJpeg(root / "Home/models/animals/gas_f_shell.jpg");
    writeStubJpeg(root / "Home/models/animals/gas_f_shell_a.jpg");
    writeStubJpeg(root / "Home/models/animals/gas_m_shell.jpg");
    writeStubJpeg(root / "Home/models/animals/gas_m_shell_a.jpg");
    writeStubJpeg(root / "Home/models/animals/sty_m.jpg");
    writeStubJpeg(root / "Home/models/animals/sty_m_a.jpg");
    writeStubJpeg(root / "Home/models/animals/sty_f.jpg");
    writeStubJpeg(root / "Home/models/animals/sty_f_a.jpg");
    writeStubJpeg(root / "Home/models/animals/igu_m.jpg");
    writeStubJpeg(root / "Home/models/animals/igu_m_a.jpg");
    writeStubJpeg(root / "Home/models/animals/Igu_F.JPG");
    writeStubJpeg(root / "Home/models/animals/IGU_F_A.JPEG");

    // Quetzalcoatlus wings layout: base STX with same-dir _a mask.
    writeStubJpeg(root / "Home/models/animals/que_f_wings.jpg");
    writeStubJpeg(root / "Home/models/animals/que_f_wings_a.jpg");

    // Edge cases: opaque variant _a, standalone _a, bare _a, cross-dir, missing _a, eggs_a.
    writeStubJpeg(root / "Home/models/props/variant.jpg");
    writeStubJpeg(root / "Home/models/props/variant_a.jpg");
    writeStubJpeg(root / "Home/models/props/only_a.jpg");
    writeStubJpeg(root / "Home/models/misc/_a.jpg");
    writeStubJpeg(root / "Home/models/dir_a/cross_a.jpg");
    writeStubJpeg(root / "Home/models/dir_b/cross.jpg");
    writeStubJpeg(root / "Home/models/dir_a/que_cross.jpg");
    writeStubJpeg(root / "Home/models/dir_b/que_cross_a.jpg");
    writeStubJpeg(root / "Home/models/animals/missing_pair.jpg");
    writeStubJpeg(root / "Home/models/world models/eggs/eggs_a.jpg");
    writeStubJpeg(root / "Home/models/world models/eggs/trex_eggs.jpg");

    const ExternalImageCorpus corpus = pp::scanExternalImageFolder(root);
    require(corpus.entries.size() == 25u, "expected 25 synthetic JPEGs in dino_short_a corpus");
    // Paired same-dir *_a companions: 6 Mission 11 dinos + que_f_wings_a + variant_a = 8.
    // Unpaired only_a, bare _a, cross-dir cross_a/que_cross_a, and eggs_a stay RGB candidates.
    require(corpus.alphaCompanionCount == 8u,
            "expected exactly 8 same-dir paired *_a alpha companions");
    require(corpus.rgbCandidateCount == 17u,
            "expected 17 RGB candidates (unpaired/cross-dir/bare *_a stay RGB)");

    for (const auto& entry : corpus.entries) {
        if (entry.normalizedStem == "igu_m_a" || entry.normalizedStem == "gas_f_shell_a" ||
            entry.normalizedStem == "que_f_wings_a") {
            require(entry.isAlphaCompanion, "same-dir paired *_a must be flagged isAlphaCompanion");
        } else if (entry.normalizedStem == "only_a" || entry.normalizedStem == "_a" ||
                   entry.normalizedStem == "cross_a" || entry.normalizedStem == "que_cross_a" ||
                   entry.normalizedStem == "eggs_a") {
            require(!entry.isAlphaCompanion,
                    "unpaired, bare, or cross-dir *_a must not be flagged isAlphaCompanion");
        }
    }

    // 1. All 6 Mission 11 dinosaur *_a.stx resolve RGB=<base>.jpg + Alpha=<base>_a.jpg,
    //    while their opaque <base>.stx counterparts remain BoundRgbOnly.
    const std::array<std::pair<std::string_view, std::string_view>, 5> mission11Lower = {{
        {"gas_f_shell", "Home/models/animals/gas_f_shell"},
        {"gas_m_shell", "Home/models/animals/gas_m_shell"},
        {"sty_m", "Home/models/animals/sty_m"},
        {"sty_f", "Home/models/animals/sty_f"},
        {"igu_m", "Home/models/animals/igu_m"},
    }};
    for (const auto& [base, relBase] : mission11Lower) {
        const ExternalImageMatchResult opaqueRes = pp::resolveExternalImagesForStex(
            corpus, std::string(base) + ".stx", false, false);
        require(opaqueRes.status == ExternalImageMatchStatus::BoundRgbOnly,
                "opaque dino base STX must bind RGB only");
        require(opaqueRes.bound() && !opaqueRes.hasAlpha() && opaqueRes.alphaImageId == 0u,
                "opaque dino base STX must not attach _a companion");
        require(opaqueRes.rgbRelativePath == (std::string(relBase) + ".jpg"),
                "opaque dino base RGB path mismatch");

        const ExternalImageMatchResult alphaRes = pp::resolveExternalImagesForStex(
            corpus, std::string(base) + "_a.stx", true, true);
        require(alphaRes.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "dino *_a.stx must bind base RGB + *_a alpha");
        require(alphaRes.bound() && alphaRes.hasAlpha() &&
                    alphaRes.rgbImageId != 0u && alphaRes.alphaImageId != 0u &&
                    alphaRes.rgbImageId != alphaRes.alphaImageId,
                "dino *_a.stx must bind distinct RGB and alpha image IDs");
        require(alphaRes.rgbRelativePath == (std::string(relBase) + ".jpg"),
                "dino *_a.stx RGB path must be same-directory <base>.jpg");
        require(alphaRes.alphaRelativePath == (std::string(relBase) + "_a.jpg"),
                "dino *_a.stx alpha path must be same-directory <base>_a.jpg");
    }

    // 2. Mixed-case + .JPEG + file; prefix resolution for igu_f_a.stx.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "file;models\\animals\\IGU_F_A.STX", true, true);
        require(res.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "file;-prefixed mixed-case IGU_F_A.STX must bind RGB + alpha");
        require(res.rgbRelativePath == "Home/models/animals/Igu_F.JPG",
                "igu_f_a.stx RGB must preserve Igu_F.JPG casing");
        require(res.alphaRelativePath == "Home/models/animals/IGU_F_A.JPEG",
                "igu_f_a.stx alpha must preserve IGU_F_A.JPEG casing");
    }

    // 3. Even when alphaCompanionRequired is false on an 8888 *_a.stx stub (e.g. mostly-white
    //    4x4 mask stub), it must still pair base RGB + _a alpha instead of binding the mask as RGB.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "igu_m_a.stx", true, false);
        require(res.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "alpha-format igu_m_a.stx must bind base RGB + _a alpha even when alpha optional");
        require(res.rgbRelativePath == "Home/models/animals/igu_m.jpg" &&
                    res.alphaRelativePath == "Home/models/animals/igu_m_a.jpg",
                "optional-alpha igu_m_a.stx bound wrong pair");
    }

    // 4. Opaque STEX ending in _a still binds its exact stem as RGB only.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "variant_a.stx", false, false);
        require(res.status == ExternalImageMatchStatus::BoundRgbOnly,
                "opaque variant_a.stx must bind variant_a.jpg as RGB only");
        require(res.rgbRelativePath == "Home/models/props/variant_a.jpg" && !res.hasAlpha(),
                "opaque variant_a.stx must not redirect to variant.jpg or attach alpha");
    }

    // 5. Standalone *_a.jpg without same-dir <base>.jpg fails closed when required,
    //    and binds RGB only when alpha is optional.
    {
        const ExternalImageMatchResult reqRes = pp::resolveExternalImagesForStex(
            corpus, "only_a.stx", true, true);
        require(reqRes.status == ExternalImageMatchStatus::MissingAlphaCompanion,
                "standalone only_a.stx without base RGB or _alpha/_mask must fail closed");
        require(!reqRes.bound() && reqRes.rgbImageId == 0u && reqRes.rgbPath.empty() &&
                    reqRes.alphaImageId == 0u && reqRes.alphaPath.empty(),
                "failed only_a.stx must clear all bound fields");

        const ExternalImageMatchResult optRes = pp::resolveExternalImagesForStex(
            corpus, "only_a.stx", true, false);
        require(optRes.status == ExternalImageMatchStatus::BoundRgbOnly &&
                    optRes.rgbRelativePath == "Home/models/props/only_a.jpg",
                "standalone only_a.stx with optional alpha must stay BoundRgbOnly");
    }

    // 6. Bare _a.stx must never strip to empty base stem.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "_a.stx", true, true);
        require(res.status == ExternalImageMatchStatus::MissingAlphaCompanion && !res.bound(),
                "bare _a.stx must fail closed as MissingAlphaCompanion");
    }

    // 7. Cross-directory base RGB must NEVER pair with *_a.jpg.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "cross_a.stx", true, true);
        require(res.status == ExternalImageMatchStatus::MissingAlphaCompanion && !res.bound() &&
                    res.rgbImageId == 0u && res.alphaImageId == 0u,
                "cross-directory cross.jpg + cross_a.jpg must never bind");
    }

    // 8. Missing *_a.jpg must fail closed as MissingRgb even when <base>.jpg exists.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "missing_pair_a.stx", true, true);
        require(res.status == ExternalImageMatchStatus::MissingRgb && !res.bound(),
                "missing *_a.jpg must fail closed as MissingRgb");
    }

    // 9. eggs_a.stx must NEVER fuzzy-match trex_eggs.jpg as its base RGB.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "eggs_a.stx", true, true);
        require(res.status == ExternalImageMatchStatus::MissingAlphaCompanion && !res.bound(),
                "eggs_a.stx must fail closed without species guessing");
    }

    // 10. Base <stem>.stx with same-directory <stem>_a.jpg (e.g. que_f_wings.stx):
    //     binds when alpha is required or explicitly hinted, stays RGB-only when optional
    //     without hint, and never crosses directories.
    {
        const ExternalImageMatchResult reqRes = pp::resolveExternalImagesForStex(
            corpus, "que_f_wings.stx", true, true);
        require(reqRes.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "que_f_wings.stx with required alpha must bind que_f_wings_a.jpg");
        require(reqRes.rgbRelativePath == "Home/models/animals/que_f_wings.jpg" &&
                    reqRes.alphaRelativePath == "Home/models/animals/que_f_wings_a.jpg",
                "que_f_wings.stx bound wrong paths");

        const ExternalImageMatchResult optNoHint = pp::resolveExternalImagesForStex(
            corpus, "que_f_wings.stx", true, false);
        require(optNoHint.status == ExternalImageMatchStatus::BoundRgbOnly && !optNoHint.hasAlpha(),
                "optional-alpha <base>.stx without hint must not speculatively attach _a.jpg");

        const ExternalImageMatchResult optHinted = pp::resolveExternalImagesForStex(
            corpus, "que_f_wings.stx", true, false, {}, "C:\\art\\que_f_wings_a.tga");
        require(optHinted.status == ExternalImageMatchStatus::BoundRgbAndAlpha &&
                    optHinted.alphaRelativePath == "Home/models/animals/que_f_wings_a.jpg",
                "explicit alphaTagHint must bind same-dir _a.jpg even when alpha optional");

        const ExternalImageMatchResult crossRes = pp::resolveExternalImagesForStex(
            corpus, "que_cross.stx", true, true);
        require(crossRes.status == ExternalImageMatchStatus::MissingAlphaCompanion &&
                    !crossRes.bound(),
                "cross-directory <base>_a.jpg must never bind to <base>.stx");
    }
}

void testDinosaurShortAlphaAmbiguityFailClosed() {
    TempDirGuard tmp("dino_short_a_ambig");
    const fs::path root = tmp.path() / "jpg";

    // 1. Same-dir base RGB .jpg + .jpeg collision next to *_a.jpg.
    writeStubJpeg(root / "Home/models/animals/base_dup.jpg");
    writeStubJpeg(root / "Home/models/animals/base_dup.jpeg");
    writeStubJpeg(root / "Home/models/animals/base_dup_a.jpg");

    // 2. Same-dir *_a.jpg + *_a.jpeg collision next to base RGB.
    writeStubJpeg(root / "Home/models/animals/alpha_dup.jpg");
    writeStubJpeg(root / "Home/models/animals/alpha_dup_a.jpg");
    writeStubJpeg(root / "Home/models/animals/alpha_dup_a.jpeg");

    // 3. Multi-directory duplicate pairs.
    writeStubJpeg(root / "Home/models/dir1/shared.jpg");
    writeStubJpeg(root / "Home/models/dir1/shared_a.jpg");
    writeStubJpeg(root / "Home/models/dir2/shared.jpg");
    writeStubJpeg(root / "Home/models/dir2/shared_a.jpg");

    // 4. Conflicting interpretation in same directory: conflict.jpg + conflict_a.jpg + conflict_a_alpha.jpg.
    writeStubJpeg(root / "Home/models/conflict/conflict.jpg");
    writeStubJpeg(root / "Home/models/conflict/conflict_a.jpg");
    writeStubJpeg(root / "Home/models/conflict/conflict_a_alpha.jpg");

    // 5. Non-conflicting <stem>_a.jpg + <stem>_a_alpha.jpg (no <stem>.jpg).
    writeStubJpeg(root / "Home/models/own/own_a.jpg");
    writeStubJpeg(root / "Home/models/own/own_a_alpha.jpg");

    // 6. Duplicate _a extension for base <stem>.stx.
    writeStubJpeg(root / "Home/models/wings/wings_dup.jpg");
    writeStubJpeg(root / "Home/models/wings/wings_dup_a.jpg");
    writeStubJpeg(root / "Home/models/wings/wings_dup_a.jpeg");

    const ExternalImageCorpus corpus = pp::scanExternalImageFolder(root);

    // 1. Duplicate base RGB (.jpg + .jpeg) fails closed as AmbiguousRgb.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "base_dup_a.stx", true, true);
        require(res.status == ExternalImageMatchStatus::AmbiguousRgb,
                "same-dir base RGB .jpg/.jpeg collision must fail closed as AmbiguousRgb");
        require(!res.bound() && res.rgbImageId == 0u && res.rgbPath.empty() &&
                    res.alphaImageId == 0u && res.alphaPath.empty(),
                "AmbiguousRgb on base_dup_a must clear all bound fields");
    }

    // 2. Duplicate *_a (.jpg + .jpeg) fails closed as AmbiguousAlphaCompanion unless exact
    //    alphaTagHint disambiguates, and mismatching rawRefHint stays AmbiguousRgb.
    {
        const ExternalImageMatchResult noHint = pp::resolveExternalImagesForStex(
            corpus, "alpha_dup_a.stx", true, true);
        require(noHint.status == ExternalImageMatchStatus::AmbiguousAlphaCompanion &&
                    !noHint.bound() && noHint.rgbImageId == 0u && noHint.alphaImageId == 0u,
                "same-dir *_a .jpg/.jpeg collision without hint must be AmbiguousAlphaCompanion");

        const ExternalImageMatchResult stemHint = pp::resolveExternalImagesForStex(
            corpus, "alpha_dup_a.stx", true, true, {}, "alpha_dup_a.tga");
        require(stemHint.status == ExternalImageMatchStatus::AmbiguousAlphaCompanion,
                "stem-only hint cannot disambiguate *_a.jpg vs *_a.jpeg");

        const ExternalImageMatchResult exactHint = pp::resolveExternalImagesForStex(
            corpus, "alpha_dup_a.stx", true, true, {}, "alpha_dup_a.jpeg");
        require(exactHint.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "exact filename hint must disambiguate *_a.jpg vs *_a.jpeg");
        require(exactHint.rgbRelativePath == "Home/models/animals/alpha_dup.jpg" &&
                    exactHint.alphaRelativePath == "Home/models/animals/alpha_dup_a.jpeg",
                "exact *_a disambiguation bound wrong paths");

        const ExternalImageMatchResult wrongDir = pp::resolveExternalImagesForStex(
            corpus, "alpha_dup_a.stx", true, true, "wrong_dir/alpha_dup_a.stx", "alpha_dup_a.jpeg");
        require(wrongDir.status == ExternalImageMatchStatus::AmbiguousRgb && !wrongDir.bound(),
                "mismatching rawRefHint must fail closed even with exact alphaTagHint");
    }

    // 3. Multi-directory duplicate pairs fail closed unless rawRefHint disambiguates safely.
    {
        const ExternalImageMatchResult noHint = pp::resolveExternalImagesForStex(
            corpus, "shared_a.stx", true, true);
        require(noHint.status == ExternalImageMatchStatus::AmbiguousRgb && !noHint.bound(),
                "multi-directory *_a pairs without rawRefHint must fail closed as AmbiguousRgb");

        const ExternalImageMatchResult unsafeHint = pp::resolveExternalImagesForStex(
            corpus, "shared_a.stx", true, true, "../dir2/shared_a.stx");
        require(unsafeHint.status == ExternalImageMatchStatus::AmbiguousRgb && !unsafeHint.bound(),
                "unsafe rawRefHint must not disambiguate multi-directory *_a pairs");

        const ExternalImageMatchResult okHint = pp::resolveExternalImagesForStex(
            corpus, "shared_a.stx", true, true, "dir2\\shared_a.stx");
        require(okHint.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "valid directory rawRefHint must disambiguate multi-directory *_a pairs");
        require(okHint.rgbRelativePath == "Home/models/dir2/shared.jpg" &&
                    okHint.alphaRelativePath == "Home/models/dir2/shared_a.jpg",
                "disambiguated multi-directory *_a pair bound wrong directory");
    }

    // 4. Conflicting interpretations (conflict + conflict_a vs conflict_a + conflict_a_alpha).
    {
        const ExternalImageMatchResult noHint = pp::resolveExternalImagesForStex(
            corpus, "conflict_a.stx", true, true);
        require(noHint.status == ExternalImageMatchStatus::AmbiguousAlphaCompanion &&
                    !noHint.bound() && noHint.rgbImageId == 0u && noHint.alphaImageId == 0u,
                "conflicting base+_a vs _a+_a_alpha without hint must fail closed");

        for (std::string_view badHint : {
                 std::string_view("conflict.jpg"),
                 std::string_view("other_a.jpg"),
                 std::string_view("../conflict_a.jpg"),
                 std::string_view("C:conflict_a.jpg"),
             }) {
            const ExternalImageMatchResult badRes = pp::resolveExternalImagesForStex(
                corpus, "conflict_a.stx", true, true, {}, badHint);
            require(badRes.status == ExternalImageMatchStatus::AmbiguousAlphaCompanion,
                    "non-matching or unsafe hint must not resolve conflict_a.stx");
        }

        const ExternalImageMatchResult directRes = pp::resolveExternalImagesForStex(
            corpus, "conflict_a.stx", true, true, {}, "conflict_a_alpha.jpg");
        require(directRes.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "conflict_a_alpha.jpg hint must select direct RGB+alpha interpretation");
        require(directRes.rgbRelativePath == "Home/models/conflict/conflict_a.jpg" &&
                    directRes.alphaRelativePath == "Home/models/conflict/conflict_a_alpha.jpg",
                "conflict direct interpretation bound wrong paths");

        const ExternalImageMatchResult shortRes = pp::resolveExternalImagesForStex(
            corpus, "conflict_a.stx", true, true, {}, "C:\\art\\conflict_a.tga");
        require(shortRes.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "conflict_a.tga hint must select base RGB + _a alpha interpretation");
        require(shortRes.rgbRelativePath == "Home/models/conflict/conflict.jpg" &&
                    shortRes.alphaRelativePath == "Home/models/conflict/conflict_a.jpg",
                "conflict short-_a interpretation bound wrong paths");
    }

    // 5. Non-conflicting own_a.jpg + own_a_alpha.jpg binds cleanly without own.jpg.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "own_a.stx", true, true);
        require(res.status == ExternalImageMatchStatus::BoundRgbAndAlpha,
                "own_a.stx with own_a_alpha.jpg and no own.jpg must bind directly");
        require(res.rgbRelativePath == "Home/models/own/own_a.jpg" &&
                    res.alphaRelativePath == "Home/models/own/own_a_alpha.jpg",
                "own_a.stx bound wrong paths");
    }

    // 6. Duplicate <base>_a.jpg/.jpeg for base <base>.stx fails closed unless exact hint given.
    {
        const ExternalImageMatchResult noHint = pp::resolveExternalImagesForStex(
            corpus, "wings_dup.stx", true, true);
        require(noHint.status == ExternalImageMatchStatus::AmbiguousAlphaCompanion,
                "wings_dup.stx with _a.jpg + _a.jpeg without hint must be AmbiguousAlphaCompanion");

        const ExternalImageMatchResult stemHintOpt = pp::resolveExternalImagesForStex(
            corpus, "wings_dup.stx", true, false, {}, "wings_dup_a.tga");
        require(stemHintOpt.status == ExternalImageMatchStatus::AmbiguousAlphaCompanion,
                "ambiguous stem hint for _a.jpg/.jpeg must fail closed even when alpha optional");

        const ExternalImageMatchResult exactHint = pp::resolveExternalImagesForStex(
            corpus, "wings_dup.stx", true, true, {}, "wings_dup_a.jpeg");
        require(exactHint.status == ExternalImageMatchStatus::BoundRgbAndAlpha &&
                    exactHint.rgbRelativePath == "Home/models/wings/wings_dup.jpg" &&
                    exactHint.alphaRelativePath == "Home/models/wings/wings_dup_a.jpeg",
                "exact hint must disambiguate wings_dup_a.jpeg");
    }
}

void testPlacedModelsEndToEndDinosaurShortAlpha() {
    TempDirGuard tmp("placed_models_dino_a");
    const fs::path modelsDir = tmp.path() / "models";
    const fs::path stxDir = tmp.path() / "stx";
    const fs::path jpgRoot = tmp.path() / "jpg";

    struct DinoPairSpec {
        const char* baseName;
        const char* opaqueStxFile;
        const char* alphaStxFile;
    };
    const std::array<DinoPairSpec, 6> pairs = {{
        {"gas_f_shell", "0104-gas_f_shell.stx", "0105-gas_f_shell_a.stx"},
        {"gas_m_shell", "0109-gas_m_shell.stx", "0110-gas_m_shell_a.stx"},
        {"sty_m", "0137-sty_m.stx", "0138-sty_m_a.stx"},
        {"sty_f", "0134-sty_f.stx", "0135-sty_f_a.stx"},
        {"igu_m", "0115-igu_m.stx", "0116-igu_m_a.stx"},
        {"igu_f", "0112-igu_f.stx", "0113-igu_f_a.stx"},
    }};

    std::vector<PlacedModelSpec> placements;
    float xPos = 0.f;
    for (const DinoPairSpec& pair : pairs) {
        const std::string base(pair.baseName);
        const std::string alphaBase = base + "_a";

        writeBinaryFile(modelsDir / (base + ".ssm"),
                        makeMinimalSsmBytes("file;" + base + ".stx"));
        writeBinaryFile(modelsDir / (alphaBase + ".ssm"),
                        makeMinimalSsmBytes("file;" + alphaBase + ".stx"));

        writeBinaryFile(
            stxDir / pair.opaqueStxFile,
            makeSyntheticStex4x4Bytes(
                "888",
                {{"TXT-RSZWrite", "Yes"}, {"TXT-RSZTest", "Yes"}},
                {{"Externalized", "Yes"}, {"ExternRGBMIP-0", base + ".jpg"}}));
        writeBinaryFile(
            stxDir / pair.alphaStxFile,
            makeSyntheticStex4x4Bytes(
                "8888",
                {
                    {"TXT-SortType", "Alpha"},
                    {"TXT-RSAlphaBlend", "Yes"},
                    {"TXT-RSZWrite", "No"},
                    {"TXT-RSCull", "None"},
                },
                {
                    {"Externalized", "Yes"},
                    {"ExternRGBMIP-0", base + ".jpg"},
                    {"ExternAlphaMIP-0", alphaBase + ".jpg"},
                },
                0u));

        writeStubJpeg(jpgRoot / "Home/models/animals" / (base + ".jpg"));
        writeStubJpeg(jpgRoot / "Home/models/animals" / (alphaBase + ".jpg"));

        placements.push_back(PlacedModelSpec{base + ".ssm", {}, "dinosaur", xPos, 0.f, 0.f, 0.f, 1.f});
        xPos += 5.f;
        placements.push_back(PlacedModelSpec{alphaBase + ".ssm", {}, "dinosaur", xPos, 0.f, 0.f, 0.f, 1.f});
        xPos += 5.f;
    }

    const SsmModelCorpus modelCorpus = pp::scanFlatSsmFolder(modelsDir);
    const StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(stxDir);
    const ExternalImageCorpus extCorpus = pp::scanExternalImageFolder(jpgRoot);

    PlacedModelAssemblyOptions opts{};
    opts.groupVisibility = ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
    opts.externalImages = &extCorpus;

    const PlacedModelScene scene = pp::assemblePlacedModels(placements, modelCorpus, stxCorpus, opts);
    require(scene.stats.assembledPlacements == 12u, "all 12 synthetic dino placements must assemble");
    require(scene.stats.externalizedStubTextureRequests == 12u,
            "expected 12 externalized dino stub requests");
    require(scene.stats.externalImageBoundRgbOnlyRequests == 6u,
            "expected 6 opaque dino RGB-only bindings");
    require(scene.stats.externalImageBoundRgbAndAlphaRequests == 6u,
            "expected all 6 dino *_a.stx stubs to bind RGB + alpha");
    require(scene.stats.externalImageMissingAlphaRequests == 0u,
            "expected 0 MissingAlphaCompanion for dino *_a.stx stubs");
    require(scene.stats.externalImageMissingRgbRequests == 0u &&
                scene.stats.externalImageAmbiguousRgbRequests == 0u &&
                scene.stats.externalImageAmbiguousAlphaRequests == 0u,
            "expected zero missing/ambiguous external matches for Mission 11 dino pairs");

    for (const DinoPairSpec& pair : pairs) {
        const std::string base(pair.baseName);
        const std::string alphaBase = base + "_a";

        const ModelTextureRequest* opaqueReq = findRequestByLabel(scene, base + ".stx");
        require(opaqueReq != nullptr, "missing opaque dino texture request");
        require(opaqueReq->externalMatchStatus == ExternalImageMatchStatus::BoundRgbOnly &&
                    opaqueReq->hasExternalImage && !opaqueReq->hasExternalAlpha,
                "opaque dino request must be BoundRgbOnly");
        require(opaqueReq->externalRgbRelativePath == ("Home/models/animals/" + base + ".jpg"),
                "opaque dino RGB path mismatch");

        const ModelTextureRequest* alphaReq = findRequestByLabel(scene, alphaBase + ".stx");
        require(alphaReq != nullptr, "missing alpha dino texture request");
        require(alphaReq->externalMatchStatus == ExternalImageMatchStatus::BoundRgbAndAlpha &&
                    alphaReq->hasExternalImage && alphaReq->hasExternalAlpha,
                "dino *_a.stx request must be BoundRgbAndAlpha");
        require(alphaReq->externalRgbRelativePath == ("Home/models/animals/" + base + ".jpg"),
                "dino *_a.stx RGB must bind same-dir <base>.jpg");
        require(alphaReq->externalAlphaRelativePath == ("Home/models/animals/" + alphaBase + ".jpg"),
                "dino *_a.stx alpha must bind same-dir <base>_a.jpg");
        require(alphaReq->externalRgbImageId != 0u &&
                    alphaReq->externalAlphaImageId != 0u &&
                    alphaReq->externalRgbImageId != alphaReq->externalAlphaImageId,
                "dino *_a.stx must bind distinct RGB and alpha image IDs");
    }
}

void testExternRgbFallbackEggsAndExactStemPrecedence() {
    TempDirGuard tmp("extern_rgb_eggs");
    const fs::path root = tmp.path() / "jpg";

    // Include singular egg.jpg alongside all 5 <species>_eggs.jpg files.
    writeStubJpeg(root / "Home/models/world models/eggs/egg.jpg");
    writeStubJpeg(root / "Home/models/world models/eggs/gastonia_eggs.jpg");
    writeStubJpeg(root / "Home/models/world models/eggs/iguanodon_eggs.jpg");
    writeStubJpeg(root / "Home/models/world models/eggs/styracosaurus_eggs.jpg");
    writeStubJpeg(root / "Home/models/world models/eggs/trex_eggs.jpg");
    writeStubJpeg(root / "Home/models/world models/eggs/Triceratops_eggs.jpg");
    writeStubJpeg(root / "Home/models/props/exact.jpg");
    writeStubJpeg(root / "Home/models/props/other.jpg");

    const ExternalImageCorpus corpus = pp::scanExternalImageFolder(root);

    // 1. Without explicit ExternRGBMIP-0, eggs.stx must NEVER guess egg.jpg or any species egg.
    {
        const ExternalImageMatchResult noHint = pp::resolveExternalImagesForStex(
            corpus, "eggs.stx", false, false);
        require(noHint.status == ExternalImageMatchStatus::MissingRgb &&
                    !noHint.bound() && noHint.rgbImageId == 0u && noHint.rgbPath.empty(),
                "eggs.stx without ExternRGBMIP-0 must stay MissingRgb (never guess egg.jpg)");

        const ExternalImageMatchResult rawPathOnly = pp::resolveExternalImagesForStex(
            corpus, "eggs.stx", false, false, "Home/models/world models/eggs/eggs.stx");
        require(rawPathOnly.status == ExternalImageMatchStatus::MissingRgb && !rawPathOnly.bound(),
                "rawRefHint alone must never cause eggs.stx to guess egg.jpg or species_eggs.jpg");
    }

    // 2. Explicit ExternRGBMIP-0 "Triceratops_eggs.jpg" (verified in 0288-eggs.stx) binds uniquely.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "eggs.stx", false, false, {}, {}, "Triceratops_eggs.jpg");
        require(res.status == ExternalImageMatchStatus::BoundRgbOnly,
                "eggs.stx with explicit ExternRGBMIP-0 Triceratops_eggs.jpg must bind RGB");
        require(res.bound() && !res.hasAlpha() && res.rgbImageId != 0u && res.alphaImageId == 0u,
                "opaque eggs.stx ExternRGBMIP-0 fallback must bind RGB only");
        require(res.rgbRelativePath == "Home/models/world models/eggs/Triceratops_eggs.jpg",
                "eggs.stx ExternRGBMIP-0 fallback bound wrong path");
    }

    // 3. Case-insensitive and whitespace-trimmed ExternRGBMIP-0 plus rawRefHint on eggs.stx.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus,
            "eggs.stx",
            false,
            false,
            "file;models\\world models\\eggs\\eggs.stx",
            {},
            "  triceratops_eggs.JPG  ");
        require(res.status == ExternalImageMatchStatus::BoundRgbOnly &&
                    res.rgbRelativePath == "Home/models/world models/eggs/Triceratops_eggs.jpg",
                "case-insensitive ExternRGBMIP-0 fallback must bind Triceratops_eggs.jpg");
    }

    // 4. Synthetic 0288-eggs.stx metadata extraction feeds resolveExternalImagesForStex cleanly.
    {
        const std::vector<char> eggsStxBytes = makeSyntheticStex4x4Bytes(
            "888",
            {{"TXT-RSZWrite", "True"}, {"TXT-RSZTest", "True"}, {"TXT-RSCull", "None"}},
            {{"Externalized", "Yes"}, {"ExternRGBMIP-0", "Triceratops_eggs.jpg"}});
        Reader reader(eggsStxBytes);
        StexTexture stex(reader);
        const StexMaterialMetadata meta = pp::inspectStexMaterialMetadata(stex, true);
        require(meta.is4x4ExternalizedStub && meta.hasExternRgbMip0Tag &&
                    meta.externRgbMip0TagValue == "Triceratops_eggs.jpg",
                "0288-eggs.stx synthetic metadata must expose ExternRGBMIP-0 Triceratops_eggs.jpg");

        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus,
            "eggs.stx",
            meta.alphaSemantics != pp::StexAlphaSemantics::Opaque,
            false,
            {},
            meta.externAlphaMip0TagValue,
            meta.externRgbMip0TagValue);
        require(res.status == ExternalImageMatchStatus::BoundRgbOnly &&
                    res.rgbRelativePath == "Home/models/world models/eggs/Triceratops_eggs.jpg",
                "0288-eggs.stx ExternRGBMIP-0 metadata must resolve Triceratops_eggs.jpg");
    }

    // 5. Missing fallback target or mismatched extension stays MissingRgb (never guesses egg.jpg).
    {
        const ExternalImageMatchResult missing = pp::resolveExternalImagesForStex(
            corpus, "eggs.stx", false, false, {}, {}, "missing_eggs.jpg");
        require(missing.status == ExternalImageMatchStatus::MissingRgb && !missing.bound(),
                "missing ExternRGBMIP-0 target must stay MissingRgb without guessing egg.jpg");

        const ExternalImageMatchResult wrongExt = pp::resolveExternalImagesForStex(
            corpus, "eggs.stx", false, false, {}, {}, "Triceratops_eggs.jpeg");
        require(wrongExt.status == ExternalImageMatchStatus::MissingRgb && !wrongExt.bound(),
                "ExternRGBMIP-0 .jpeg must not silently bind a .jpg corpus entry");
    }

    // 6. Exact stem precedence: existing stem ALWAYS wins over ExternRGBMIP-0.
    {
        const ExternalImageMatchResult exactRes = pp::resolveExternalImagesForStex(
            corpus, "exact.stx", false, false, {}, {}, "other.jpg");
        require(exactRes.status == ExternalImageMatchStatus::BoundRgbOnly &&
                    exactRes.rgbRelativePath == "Home/models/props/exact.jpg",
                "exact stem match must take precedence over ExternRGBMIP-0");

        const ExternalImageMatchResult triRes = pp::resolveExternalImagesForStex(
            corpus, "Triceratops_eggs.stx", false, false, {}, {}, "trex_eggs.jpg");
        require(triRes.status == ExternalImageMatchStatus::BoundRgbOnly &&
                    triRes.rgbRelativePath == "Home/models/world models/eggs/Triceratops_eggs.jpg",
                "exact species_eggs stem must take precedence over stale ExternRGBMIP-0");
    }

    // 7. Exact eggs.jpg stem precedence when eggs.jpg IS present alongside Triceratops_eggs.jpg.
    {
        const fs::path rootWithEggs = tmp.path() / "jpg_with_eggs";
        writeStubJpeg(rootWithEggs / "Home/models/world models/eggs/eggs.jpg");
        writeStubJpeg(rootWithEggs / "Home/models/world models/eggs/egg.jpg");
        writeStubJpeg(rootWithEggs / "Home/models/world models/eggs/Triceratops_eggs.jpg");
        const ExternalImageCorpus corpusWithEggs = pp::scanExternalImageFolder(rootWithEggs);

        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpusWithEggs, "eggs.stx", false, false, {}, {}, "Triceratops_eggs.jpg");
        require(res.status == ExternalImageMatchStatus::BoundRgbOnly &&
                    res.rgbRelativePath == "Home/models/world models/eggs/eggs.jpg",
                "exact eggs.jpg match must beat ExternRGBMIP-0 fallback");
    }
}

void testExternRgbFallbackPathSafetyAndAmbiguity() {
    TempDirGuard tmp("extern_rgb_safety");
    const fs::path root = tmp.path() / "jpg";

    writeStubJpeg(root / "Home/models/world models/eggs/Triceratops_eggs.jpg");
    writeStubJpeg(root / "Home/models/dir_a/shared.jpg");
    writeStubJpeg(root / "Home/models/dir_b/shared.jpg");
    writeStubJpeg(root / "Home/models/dir_ab/shared.jpg");
    writeStubJpeg(root / "Home/a/sub/leaf.jpg");
    writeStubJpeg(root / "Home/b/sub/leaf.jpg");
    writeStubJpeg(root / "Home/same/extdup.jpg");
    writeStubJpeg(root / "Home/same/extdup.jpeg");
    writeStubJpeg(root / "Home/models/dir_a/normal_ambig.jpg");
    writeStubJpeg(root / "Home/models/dir_b/normal_ambig.jpg");
    writeStubJpeg(root / "Home/models/world models/Skeletal_remains/skeletal_remains.jpg");
    writeStubJpeg(root / "Home/models/world models/Skeletal_remains/skeletal_remains_mask.jpg");
    writeStubJpeg(root / "Home/models/trees/models/conifer.jpg");
    writeStubJpeg(root / "Home/models/trees/models/conifer_alpha.jpg");
    writeStubJpeg(root / "Home/models/animals/igu_m.jpg");
    writeStubJpeg(root / "Home/models/animals/igu_m_a.jpg");

    const ExternalImageCorpus corpus = pp::scanExternalImageFolder(root);

    // 1. Unsafe, rooted, traversal, colon, empty-segment, or non-JPEG rgbTagHint fails closed.
    for (std::string_view badRgbHint : {
             std::string_view(""),
             std::string_view("   "),
             std::string_view("../Triceratops_eggs.jpg"),
             std::string_view("./Triceratops_eggs.jpg"),
             std::string_view("eggs/../Triceratops_eggs.jpg"),
             std::string_view("eggs/./Triceratops_eggs.jpg"),
             std::string_view("/Home/models/world models/eggs/Triceratops_eggs.jpg"),
             std::string_view("\\Home\\models\\world models\\eggs\\Triceratops_eggs.jpg"),
             std::string_view("\\\\server\\share\\Triceratops_eggs.jpg"),
             std::string_view("C:\\art\\Triceratops_eggs.jpg"),
             std::string_view("C:Triceratops_eggs.jpg"),
             std::string_view("Triceratops_eggs.jpg:stream"),
             std::string_view("Triceratops_eggs.jpg/"),
             std::string_view("Triceratops_eggs.jpg\\"),
             std::string_view("eggs//Triceratops_eggs.jpg"),
             std::string_view("Triceratops_eggs"),
             std::string_view("Triceratops_eggs.tga"),
             std::string_view("Triceratops_eggs.png"),
             std::string_view("Triceratops_eggs.stx"),
             std::string_view(".jpg"),
             std::string_view(".jpeg"),
             std::string_view("file;Triceratops_eggs.jpg"),
             std::string_view("Triceratops\n_eggs.jpg"),
         }) {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "eggs.stx", false, false, {}, {}, badRgbHint);
        require(res.status == ExternalImageMatchStatus::MissingRgb &&
                    !res.bound() && res.rgbImageId == 0u && res.rgbPath.empty(),
                "unsafe or non-JPEG ExternRGBMIP-0 fallback hint must fail closed as MissingRgb");
    }
    {
        const std::string nulRgbHint("Triceratops\0_eggs.jpg", 21u);
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "eggs.stx", false, false, {}, {}, nulRgbHint);
        require(res.status == ExternalImageMatchStatus::MissingRgb && !res.bound(),
                "embedded NUL ExternRGBMIP-0 hint must fail closed as MissingRgb");
    }

    // 2. Invalid or unsafe stxLabel must STILL fail closed even when rgbTagHint is valid.
    for (std::string_view badLabel : {
             std::string_view(""),
             std::string_view("   "),
             std::string_view("../eggs.stx"),
             std::string_view("C:eggs.stx"),
             std::string_view("eggs/"),
         }) {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, badLabel, false, false, {}, {}, "Triceratops_eggs.jpg");
        require(res.status == ExternalImageMatchStatus::MissingRgb && !res.bound(),
                "ExternRGBMIP-0 must never rescue an invalid or unsafe stxLabel");
    }
    {
        const std::string nulLabel("eg\0gs.stx", 9u);
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, nulLabel, false, false, {}, {}, "Triceratops_eggs.jpg");
        require(res.status == ExternalImageMatchStatus::MissingRgb && !res.bound(),
                "ExternRGBMIP-0 must never rescue an embedded-NUL stxLabel");
    }

    // 3. Ambiguous normal stem lookup must stay AmbiguousRgb and NEVER fall back to ExternRGBMIP-0.
    {
        const ExternalImageMatchResult multiDir = pp::resolveExternalImagesForStex(
            corpus, "normal_ambig.stx", false, false, {}, {}, "Triceratops_eggs.jpg");
        require(multiDir.status == ExternalImageMatchStatus::AmbiguousRgb && !multiDir.bound(),
                "ambiguous normal stem lookup must not fall back to ExternRGBMIP-0");

        const ExternalImageMatchResult sameDirExt = pp::resolveExternalImagesForStex(
            corpus, "extdup.stx", false, false, {}, {}, "Triceratops_eggs.jpg");
        require(sameDirExt.status == ExternalImageMatchStatus::AmbiguousRgb && !sameDirExt.bound(),
                "same-dir .jpg/.jpeg normal ambiguity must not fall back to ExternRGBMIP-0");
    }

    // 4. Ambiguous ExternRGBMIP-0 fallback fails closed unless safe relative path disambiguates.
    {
        const ExternalImageMatchResult bareAmbig = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", false, false, {}, {}, "shared.jpg");
        require(bareAmbig.status == ExternalImageMatchStatus::AmbiguousRgb &&
                    !bareAmbig.bound() && bareAmbig.rgbImageId == 0u && bareAmbig.rgbPath.empty(),
                "ambiguous bare ExternRGBMIP-0 fallback must fail closed as AmbiguousRgb");

        // Partial segment suffix must not match dir_b/shared or dir_ab/shared.
        const ExternalImageMatchResult partialSeg = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", false, false, {}, {}, "b/shared.jpg");
        require(partialSeg.status == ExternalImageMatchStatus::MissingRgb && !partialSeg.bound(),
                "partial segment suffix in ExternRGBMIP-0 must not match dir_b/dir_ab");

        // Exact safe relative directory suffix disambiguates uniquely.
        const ExternalImageMatchResult relUnique = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", false, false, {}, {}, "dir_b\\shared.jpg");
        require(relUnique.status == ExternalImageMatchStatus::BoundRgbOnly &&
                    relUnique.rgbRelativePath == "Home/models/dir_b/shared.jpg",
                "safe relative path in ExternRGBMIP-0 must disambiguate uniquely");

        // Non-unique relative suffix remains AmbiguousRgb.
        const ExternalImageMatchResult relAmbig = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", false, false, {}, {}, "sub/leaf.jpg");
        require(relAmbig.status == ExternalImageMatchStatus::AmbiguousRgb && !relAmbig.bound(),
                "non-unique relative suffix in ExternRGBMIP-0 must remain AmbiguousRgb");

        // Mismatching relative directory prefix fails closed as MissingRgb.
        const ExternalImageMatchResult wrongDir = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", false, false, {}, {}, "wrong_dir/Triceratops_eggs.jpg");
        require(wrongDir.status == ExternalImageMatchStatus::MissingRgb && !wrongDir.bound(),
                "mismatching relative directory in ExternRGBMIP-0 must fail closed as MissingRgb");

        // Same-directory .jpg + .jpeg stem collision stays AmbiguousRgb on fallback too.
        const ExternalImageMatchResult extDupBare = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", false, false, {}, {}, "extdup.jpg");
        require(extDupBare.status == ExternalImageMatchStatus::AmbiguousRgb && !extDupBare.bound(),
                "same-dir .jpg/.jpeg collision must stay AmbiguousRgb on ExternRGBMIP-0 fallback");

        const ExternalImageMatchResult extDupRel = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", false, false, {}, {}, "same/extdup.jpg");
        require(extDupRel.status == ExternalImageMatchStatus::AmbiguousRgb && !extDupRel.bound(),
                "same-dir .jpg/.jpeg collision with dir prefix must stay AmbiguousRgb");
    }

    // 5. Alpha-companion files (_mask, _alpha, paired _a) must NEVER bind as RGB via fallback.
    for (std::string_view alphaFile : {
             std::string_view("skeletal_remains_mask.jpg"),
             std::string_view("conifer_alpha.jpg"),
             std::string_view("igu_m_a.jpg"),
         }) {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", false, false, {}, {}, alphaFile);
        require(res.status == ExternalImageMatchStatus::MissingRgb && !res.bound(),
                "alpha companion entry must never bind as RGB via ExternRGBMIP-0 fallback");
    }
}

void testExternRgbFallbackAlphaPreservation() {
    TempDirGuard tmp("extern_rgb_alpha");
    const fs::path root = tmp.path() / "jpg";

    writeStubJpeg(root / "Home/models/world models/Skeletal_remains/skeletal_remains.jpg");
    writeStubJpeg(root / "Home/models/world models/Skeletal_remains/skeletal_remains_mask.jpg");
    writeStubJpeg(root / "Home/models/trees/models/conifer.jpg");
    writeStubJpeg(root / "Home/models/trees/models/conifer_alpha.jpg");
    writeStubJpeg(root / "Home/models/animals/igu_m.jpg");
    writeStubJpeg(root / "Home/models/animals/igu_m_a.jpg");
    writeStubJpeg(root / "Home/models/dual/dual.jpg");
    writeStubJpeg(root / "Home/models/dual/dual_alpha.jpg");
    writeStubJpeg(root / "Home/models/dual/dual_mask.jpg");
    writeStubJpeg(root / "Home/models/dir_a/cross.jpg");
    writeStubJpeg(root / "Home/models/dir_b/cross_mask.jpg");
    writeStubJpeg(root / "Home/models/dir_c/no_comp.jpg");
    writeStubJpeg(root / "Home/models/props/only_a.jpg");

    const ExternalImageCorpus corpus = pp::scanExternalImageFolder(root);

    // 1. Opaque STEX fallback never attaches _mask or _alpha.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", false, false, {}, {}, "skeletal_remains.jpg");
        require(res.status == ExternalImageMatchStatus::BoundRgbOnly &&
                    res.bound() && !res.hasAlpha() && res.alphaImageId == 0u &&
                    res.rgbRelativePath ==
                        "Home/models/world models/Skeletal_remains/skeletal_remains.jpg",
                "opaque STEX ExternRGBMIP-0 fallback must bind RGB only");
    }

    // 2. Alpha-bearing STEX fallback pairs same-directory _mask and _alpha companions cleanly.
    {
        const ExternalImageMatchResult maskRes = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", true, true, {}, {}, "skeletal_remains.jpg");
        require(maskRes.status == ExternalImageMatchStatus::BoundRgbAndAlpha &&
                    maskRes.rgbRelativePath ==
                        "Home/models/world models/Skeletal_remains/skeletal_remains.jpg" &&
                    maskRes.alphaRelativePath ==
                        "Home/models/world models/Skeletal_remains/skeletal_remains_mask.jpg",
                "alpha STEX ExternRGBMIP-0 fallback must pair same-dir _mask companion");

        const ExternalImageMatchResult alphaRes = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", true, true, {}, {}, "conifer.jpg");
        require(alphaRes.status == ExternalImageMatchStatus::BoundRgbAndAlpha &&
                    alphaRes.rgbRelativePath == "Home/models/trees/models/conifer.jpg" &&
                    alphaRes.alphaRelativePath == "Home/models/trees/models/conifer_alpha.jpg",
                "alpha STEX ExternRGBMIP-0 fallback must pair same-dir _alpha companion");
    }

    // 3. STX label ending in _a falling back via ExternRGBMIP-0 must NOT strip _a from RGB target.
    {
        const ExternalImageMatchResult res = pp::resolveExternalImagesForStex(
            corpus, "alias_a.stx", true, true, {}, {}, "skeletal_remains.jpg");
        require(res.status == ExternalImageMatchStatus::BoundRgbAndAlpha &&
                    res.rgbRelativePath ==
                        "Home/models/world models/Skeletal_remains/skeletal_remains.jpg" &&
                    res.alphaRelativePath ==
                        "Home/models/world models/Skeletal_remains/skeletal_remains_mask.jpg",
                "*_a.stx ExternRGBMIP-0 fallback must preserve fallback stem and _mask pairing");
    }

    // 4. Short _a companion pairing on ExternRGBMIP-0 fallback preserves required/optional semantics.
    {
        const ExternalImageMatchResult reqRes = pp::resolveExternalImagesForStex(
            corpus, "alias_a.stx", true, true, {}, {}, "igu_m.jpg");
        require(reqRes.status == ExternalImageMatchStatus::BoundRgbAndAlpha &&
                    reqRes.rgbRelativePath == "Home/models/animals/igu_m.jpg" &&
                    reqRes.alphaRelativePath == "Home/models/animals/igu_m_a.jpg",
                "required-alpha fallback to igu_m.jpg must pair same-dir igu_m_a.jpg");

        const ExternalImageMatchResult optNoHint = pp::resolveExternalImagesForStex(
            corpus, "alias_a.stx", true, false, {}, {}, "igu_m.jpg");
        require(optNoHint.status == ExternalImageMatchStatus::BoundRgbOnly &&
                    !optNoHint.hasAlpha() &&
                    optNoHint.rgbRelativePath == "Home/models/animals/igu_m.jpg",
                "optional-alpha fallback without alphaTagHint must not speculatively bind _a.jpg");

        const ExternalImageMatchResult optHinted = pp::resolveExternalImagesForStex(
            corpus, "alias_a.stx", true, false, {}, "igu_m_a.jpg", "igu_m.jpg");
        require(optHinted.status == ExternalImageMatchStatus::BoundRgbAndAlpha &&
                    optHinted.rgbRelativePath == "Home/models/animals/igu_m.jpg" &&
                    optHinted.alphaRelativePath == "Home/models/animals/igu_m_a.jpg",
                "optional-alpha fallback with explicit alphaTagHint must bind igu_m_a.jpg");
    }

    // 5. Dual _alpha/_mask ambiguity and ExternAlphaMIP-0 disambiguation preserved on fallback.
    {
        const ExternalImageMatchResult ambig = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", true, true, {}, {}, "dual.jpg");
        require(ambig.status == ExternalImageMatchStatus::AmbiguousAlphaCompanion &&
                    !ambig.bound() && ambig.rgbImageId == 0u && ambig.rgbPath.empty() &&
                    ambig.alphaImageId == 0u && ambig.alphaPath.empty(),
                "dual _alpha/_mask on ExternRGBMIP-0 fallback must fail closed as AmbiguousAlphaCompanion");

        const ExternalImageMatchResult disambig = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", true, true, {}, "dual_mask.jpg", "dual.jpg");
        require(disambig.status == ExternalImageMatchStatus::BoundRgbAndAlpha &&
                    disambig.rgbRelativePath == "Home/models/dual/dual.jpg" &&
                    disambig.alphaRelativePath == "Home/models/dual/dual_mask.jpg",
                "ExternAlphaMIP-0 must disambiguate dual _alpha/_mask on ExternRGBMIP-0 fallback");
    }

    // 6. Cross-directory alpha safety and missing-companion fail-closed preserved on fallback.
    {
        const ExternalImageMatchResult crossReq = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", true, true, {}, {}, "cross.jpg");
        require(crossReq.status == ExternalImageMatchStatus::MissingAlphaCompanion &&
                    !crossReq.bound() && crossReq.rgbImageId == 0u && crossReq.alphaImageId == 0u,
                "cross-directory _mask must never bind on ExternRGBMIP-0 fallback");

        const ExternalImageMatchResult crossOpt = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", true, false, {}, {}, "cross.jpg");
        require(crossOpt.status == ExternalImageMatchStatus::BoundRgbOnly &&
                    crossOpt.rgbRelativePath == "Home/models/dir_a/cross.jpg",
                "optional-alpha cross-directory fallback must bind RGB only");

        const ExternalImageMatchResult missingReq = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", true, true, {}, {}, "no_comp.jpg");
        require(missingReq.status == ExternalImageMatchStatus::MissingAlphaCompanion &&
                    !missingReq.bound() && missingReq.rgbImageId == 0u,
                "missing required companion on ExternRGBMIP-0 fallback must fail closed");

        const ExternalImageMatchResult missingOpt = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", true, false, {}, {}, "no_comp.jpg");
        require(missingOpt.status == ExternalImageMatchStatus::BoundRgbOnly &&
                    missingOpt.rgbRelativePath == "Home/models/dir_c/no_comp.jpg",
                "missing optional companion on ExternRGBMIP-0 fallback must bind RGB only");

        const ExternalImageMatchResult onlyAReq = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", true, true, {}, {}, "only_a.jpg");
        require(onlyAReq.status == ExternalImageMatchStatus::MissingAlphaCompanion &&
                    !onlyAReq.bound(),
                "standalone only_a.jpg fallback with required alpha must fail closed");

        const ExternalImageMatchResult onlyAOpt = pp::resolveExternalImagesForStex(
            corpus, "alias.stx", true, false, {}, {}, "only_a.jpg");
        require(onlyAOpt.status == ExternalImageMatchStatus::BoundRgbOnly &&
                    onlyAOpt.rgbRelativePath == "Home/models/props/only_a.jpg",
                "standalone only_a.jpg fallback with optional alpha must bind RGB only");
    }
}

void testPlacedModelsEndToEndCorroboratedSiblingStexRgb() {
    TempDirGuard tmp("placed_models_corroborated_sibling");
    const fs::path modelsDir = tmp.path() / "models";
    const fs::path stxDir = tmp.path() / "stx";
    const fs::path jpgRoot = tmp.path() / "jpg";

    // Synthetic SSM models for positive and negative sibling STEX corroboration cases.
    writeBinaryFile(modelsDir / "eggs.ssm",
                    makeMinimalSsmBytes("file;eggs.stx"));
    writeBinaryFile(modelsDir / "diff_eggs.ssm",
                    makeMinimalSsmBytes("file;diff_eggs.stx"));
    writeBinaryFile(modelsDir / "absent_eggs.ssm",
                    makeMinimalSsmBytes("file;absent_eggs.stx"));
    writeBinaryFile(modelsDir / "wrong_stem_eggs.ssm",
                    makeMinimalSsmBytes("file;wrong_stem_eggs.stx"));
    writeBinaryFile(modelsDir / "dup_eggs.ssm",
                    makeMinimalSsmBytes("file;dup_eggs.stx"));

    const std::vector<std::pair<std::string, std::string>> kOpaqueEggHeaderTags = {
        {"TXT-RSZWrite", "True"},
        {"TXT-RSZTest", "True"},
        {"TXT-RSCull", "None"},
    };

    // 1. Positive: 0288-eggs.stx declares ExternRGBMIP-0 = "Triceratops_eggs.jpg" and has
    //    a unique byte-identical sibling STEX (0289-triceratops_eggs.stx) whose stem matches.
    const std::vector<char> corroboratedEggsBytes = makeSyntheticStex4x4Bytes(
        "888",
        kOpaqueEggHeaderTags,
        {
            {"Externalized", "Yes"},
            {"ExternRGBMIP-0", "Triceratops_eggs.jpg"},
        });
    writeBinaryFile(stxDir / "0288-eggs.stx", corroboratedEggsBytes);
    writeBinaryFile(stxDir / "0289-triceratops_eggs.stx", corroboratedEggsBytes);

    // 2. Negative (differing sibling): 0290-diff_eggs.stx declares ExternRGBMIP-0 = "gastonia_eggs.jpg",
    //    and 0291-gastonia_eggs.stx has matching stem, size, format, and tags, but differs by 1 payload byte.
    const std::vector<char> diffEggsBytes = makeSyntheticStex4x4Bytes(
        "888",
        kOpaqueEggHeaderTags,
        {
            {"Externalized", "Yes"},
            {"ExternRGBMIP-0", "gastonia_eggs.jpg"},
        });
    std::vector<char> differingSiblingBytes = diffEggsBytes;
    require(!differingSiblingBytes.empty(), "synthetic 4x4 STEX bytes must be non-empty");
    differingSiblingBytes.back() = static_cast<char>(
        static_cast<std::uint8_t>(differingSiblingBytes.back()) ^ 0x01u);
    require(differingSiblingBytes.size() == diffEggsBytes.size() &&
                differingSiblingBytes != diffEggsBytes,
            "differing sibling STEX must have identical length and differ in payload bytes");
    {
        // Confirm the mutated sibling remains a valid parseable 4x4 Externalized STEX stub.
        Reader siblingReader(differingSiblingBytes);
        StexTexture siblingStex(siblingReader);
        const StexMaterialMetadata siblingMeta = pp::inspectStexMaterialMetadata(siblingStex, true);
        require(siblingMeta.is4x4ExternalizedStub &&
                    siblingMeta.hasExternRgbMip0Tag &&
                    siblingMeta.externRgbMip0TagValue == "gastonia_eggs.jpg",
                "mutated differing sibling must remain a valid 4x4 externalized STEX");
    }
    writeBinaryFile(stxDir / "0290-diff_eggs.stx", diffEggsBytes);
    writeBinaryFile(stxDir / "0291-gastonia_eggs.stx", differingSiblingBytes);

    // 3. Negative (absent sibling): 0292-absent_eggs.stx declares ExternRGBMIP-0 = "trex_eggs.jpg",
    //    with no trex_eggs.stx sibling present in stxDir.
    const std::vector<char> absentEggsBytes = makeSyntheticStex4x4Bytes(
        "888",
        kOpaqueEggHeaderTags,
        {
            {"Externalized", "Yes"},
            {"ExternRGBMIP-0", "trex_eggs.jpg"},
        });
    writeBinaryFile(stxDir / "0292-absent_eggs.stx", absentEggsBytes);

    // 4. Negative (byte-identical sibling with non-matching stem): 0293-wrong_stem_eggs.stx
    //    declares ExternRGBMIP-0 = "styracosaurus_eggs.jpg", while the only byte-identical
    //    sibling in stxDir is 0294-unrelated_eggs.stx (no styracosaurus_eggs.stx).
    const std::vector<char> wrongStemEggsBytes = makeSyntheticStex4x4Bytes(
        "888",
        kOpaqueEggHeaderTags,
        {
            {"Externalized", "Yes"},
            {"ExternRGBMIP-0", "styracosaurus_eggs.jpg"},
        });
    writeBinaryFile(stxDir / "0293-wrong_stem_eggs.stx", wrongStemEggsBytes);
    writeBinaryFile(stxDir / "0294-unrelated_eggs.stx", wrongStemEggsBytes);

    // 5. Negative (non-unique byte-identical siblings): 0295-dup_eggs.stx declares
    //    ExternRGBMIP-0 = "iguanodon_eggs.jpg", and two byte-identical sibling STEX files
    //    share the iguanodon_eggs stem.
    const std::vector<char> dupEggsBytes = makeSyntheticStex4x4Bytes(
        "888",
        kOpaqueEggHeaderTags,
        {
            {"Externalized", "Yes"},
            {"ExternRGBMIP-0", "iguanodon_eggs.jpg"},
        });
    writeBinaryFile(stxDir / "0295-dup_eggs.stx", dupEggsBytes);
    writeBinaryFile(stxDir / "0296-iguanodon_eggs.stx", dupEggsBytes);
    writeBinaryFile(stxDir / "0297-iguanodon_eggs.stx", dupEggsBytes);

    // External JPEG corpus containing every referenced species egg plus singular egg.jpg decoy.
    writeStubJpeg(jpgRoot / "Home/models/world models/eggs/egg.jpg");
    writeStubJpeg(jpgRoot / "Home/models/world models/eggs/Triceratops_eggs.jpg");
    writeStubJpeg(jpgRoot / "Home/models/world models/eggs/gastonia_eggs.jpg");
    writeStubJpeg(jpgRoot / "Home/models/world models/eggs/trex_eggs.jpg");
    writeStubJpeg(jpgRoot / "Home/models/world models/eggs/styracosaurus_eggs.jpg");
    writeStubJpeg(jpgRoot / "Home/models/world models/eggs/iguanodon_eggs.jpg");

    const SsmModelCorpus modelCorpus = pp::scanFlatSsmFolder(modelsDir);
    const StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(stxDir);
    const ExternalImageCorpus extCorpus = pp::scanExternalImageFolder(jpgRoot);

    PlacedModelAssemblyOptions opts{};
    opts.groupVisibility = ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
    opts.externalImages = &extCorpus;

    const std::vector<PlacedModelSpec> placements = {
        PlacedModelSpec{"eggs.ssm", {}, "prop", 0.f, 0.f, 0.f, 0.f, 1.f},
        PlacedModelSpec{"diff_eggs.ssm", {}, "prop", 10.f, 0.f, 0.f, 0.f, 1.f},
        PlacedModelSpec{"absent_eggs.ssm", {}, "prop", 20.f, 0.f, 0.f, 0.f, 1.f},
        PlacedModelSpec{"wrong_stem_eggs.ssm", {}, "prop", 30.f, 0.f, 0.f, 0.f, 1.f},
    };

    const PlacedModelScene scene = pp::assemblePlacedModels(placements, modelCorpus, stxCorpus, opts);
    require(scene.stats.assembledPlacements == 4u,
            "all 4 corroborated-sibling synthetic placements must assemble");
    require(scene.textureRequests.size() == 4u,
            "corroborating sibling STEX files must not emit extra texture requests");
    require(findRequestByLabel(scene, "triceratops_eggs.stx") == nullptr,
            "corroborating sibling STEX must not appear as a separate texture request");
    require(scene.stats.externalizedStubTextureRequests == 4u,
            "expected 4 externalized stub texture requests");
    require(scene.stats.externalImageBoundRgbOnlyRequests == 1u,
            "expected exactly 1 corroborated RGB-only binding (eggs.stx)");
    require(scene.stats.externalImageBoundRgbAndAlphaRequests == 0u,
            "expected 0 external RGB+alpha bindings");
    require(scene.stats.externalImageMissingRgbRequests == 3u,
            "expected 3 unresolved MissingRgb requests (differing, absent, wrong-stem siblings)");
    require(scene.stats.externalImageAmbiguousRgbRequests == 0u &&
                scene.stats.externalImageMissingAlphaRequests == 0u &&
                scene.stats.externalImageAmbiguousAlphaRequests == 0u &&
                scene.stats.externalImageNoRootRequests == 0u,
            "unexpected ambiguous/alpha/no-root status in corroborated sibling scene");

    const ModelTextureRequest* eggsReq = findRequestByLabel(scene, "eggs.stx");
    require(eggsReq != nullptr, "missing eggs.stx request");
    require(eggsReq->isExternalizedStub, "eggs.stx must be flagged as externalized stub");
    require(eggsReq->externalMatchStatus == ExternalImageMatchStatus::BoundRgbOnly,
            "eggs.stx corroborated by unique byte-identical sibling STEX must bind RGB");
    require(eggsReq->hasExternalImage && !eggsReq->hasExternalAlpha,
            "corroborated opaque eggs.stx must bind RGB only");
    require(eggsReq->externalRgbImageId != 0u && eggsReq->externalAlphaImageId == 0u,
            "corroborated eggs.stx image IDs mismatch");
    require(eggsReq->externalRgbRelativePath == "Home/models/world models/eggs/Triceratops_eggs.jpg",
            "corroborated eggs.stx must bind Triceratops_eggs.jpg");

    for (const char* unresolvedLabel : {"diff_eggs.stx", "absent_eggs.stx", "wrong_stem_eggs.stx"}) {
        const ModelTextureRequest* req = findRequestByLabel(scene, unresolvedLabel);
        require(req != nullptr, "missing expected unresolved texture request");
        require(req->isExternalizedStub, "unresolved test STEX must be flagged externalized stub");
        require(req->externalMatchStatus == ExternalImageMatchStatus::MissingRgb,
                "differing, absent, or wrong-stem sibling STEX must remain MissingRgb");
        require(!req->hasExternalImage && !req->hasExternalAlpha &&
                    req->externalRgbImageId == 0u && req->externalRgbPath.empty() &&
                    req->externalRgbRelativePath.empty() &&
                    req->externalAlphaImageId == 0u && req->externalAlphaPath.empty(),
                "uncorroborated ExternRGBMIP-0 request must clear all external binding fields");
    }

    // Non-unique (duplicate) byte-identical siblings must also fail closed and stay unresolved.
    {
        const std::vector<PlacedModelSpec> dupPlacements = {
            PlacedModelSpec{"dup_eggs.ssm", {}, "prop", 40.f, 0.f, 0.f, 0.f, 1.f},
        };
        const PlacedModelScene dupScene =
            pp::assemblePlacedModels(dupPlacements, modelCorpus, stxCorpus, opts);
        require(dupScene.stats.assembledPlacements == 1u &&
                    dupScene.stats.externalizedStubTextureRequests == 1u,
                "duplicate-sibling placement must assemble as 1 externalized stub");
        require(dupScene.stats.externalImageBoundRgbOnlyRequests == 0u &&
                    dupScene.stats.externalImageBoundRgbAndAlphaRequests == 0u,
                "non-unique sibling STEX must never bind an external RGB image");
        const ModelTextureRequest* dupReq = findRequestByLabel(dupScene, "dup_eggs.stx");
        require(dupReq != nullptr, "missing dup_eggs.stx request");
        require(dupReq->externalMatchStatus == ExternalImageMatchStatus::MissingRgb ||
                    dupReq->externalMatchStatus == ExternalImageMatchStatus::AmbiguousRgb,
                "non-unique byte-identical sibling STEX must stay unresolved");
        require(!dupReq->hasExternalImage && !dupReq->hasExternalAlpha &&
                    dupReq->externalRgbImageId == 0u && dupReq->externalRgbPath.empty() &&
                    dupReq->externalRgbRelativePath.empty(),
                "non-unique sibling STEX must leave external RGB fields empty");
    }

    // Null externalImages root preserves NoImageRoot cleanly even with a byte-identical sibling.
    {
        PlacedModelAssemblyOptions noRootOpts = opts;
        noRootOpts.externalImages = nullptr;
        const PlacedModelScene noRootScene =
            pp::assemblePlacedModels(placements, modelCorpus, stxCorpus, noRootOpts);
        require(noRootScene.stats.externalizedStubTextureRequests == 4u &&
                    noRootScene.stats.externalImageNoRootRequests == 4u,
                "null externalImages must report NoImageRoot for all 4 externalized stubs");
    }
}

void testColorKeyMutualExclusionAndDrawStateParity() {
    TempDirGuard tmp("colorkey_parity");
    const fs::path modelsRoot = tmp.path() / "models";
    const fs::path stxRoot = tmp.path() / "stx";
    const fs::path jpgRoot = tmp.path() / "jpg";

    // 1. STEX with TXT-RSColorKey="Yes" combined with TXT-RSAlphaBlend="Yes" (One/One additive)
    //    and TXT-RSAlphaTest="Yes" (Greater 128). Verified 1.0.0.1 Material STEX loader
    //    (0052DF5C..0052DF64, 0052E294..0052E29C) clears both ALPHABLENDENABLE and
    //    ALPHATESTENABLE when COLORKEYENABLE == 1.
    writeBinaryFile(modelsRoot / "ck_add.ssm", makeMinimalSsmBytes("file;ck_add.stx"));
    writeBinaryFile(
        stxRoot / "ck_add.stx",
        makeSyntheticStex4x4Bytes(
            "888",
            {
                {"TXT-RSColorKey", "Yes"},
                {"TXT-ColorKeyRGB", "255,0,255"},
                {"TXT-RSAlphaBlend", "Yes"},
                {"TXT-RSSrcBlend", "One"},
                {"TXT-RSDstBlend", "One"},
                {"TXT-RSAlphaTest", "Yes"},
                {"TXT-RSAlphaFunc", "Greater"},
                {"TXT-RSAlphaRef", "128"},
                {"TXT-RSZWrite", "Yes"},
            },
            {{"Externalized", "Yes"}, {"ExternRGBMIP-0", "C:\\art\\ck_add.tga"}}));
    writeStubJpeg(jpgRoot / "Home/models/props/ck_add.jpg");

    // 2. Negative control: TXT-RSColorKey="No" + additive One/One stays AlphaBlend + additive.
    writeBinaryFile(modelsRoot / "add_only.ssm", makeMinimalSsmBytes("file;add_only.stx"));
    writeBinaryFile(
        stxRoot / "add_only.stx",
        makeSyntheticStex4x4Bytes(
            "888",
            {
                {"TXT-RSColorKey", "No"},
                {"TXT-RSAlphaBlend", "Yes"},
                {"TXT-RSSrcBlend", "One"},
                {"TXT-RSDstBlend", "One"},
            },
            {{"Externalized", "Yes"}, {"ExternRGBMIP-0", "C:\\art\\add_only.tga"}}));
    writeStubJpeg(jpgRoot / "Home/models/props/add_only.jpg");

    // 3. Negative control: stock dinosaur 8888 alpha skin pattern (AlphaBlend=Yes, AlphaTest=Yes,
    //    Greater 128, ZWrite=No, Cull=None, omitted SrcBlend/DstBlend, no TXT-RSColorKey)
    //    remains AlphaTestAndBlend with ReadOnly depth.
    writeBinaryFile(modelsRoot / "dino_alpha.ssm", makeMinimalSsmBytes("file;dino_a.stx"));
    writeBinaryFile(
        stxRoot / "dino_a.stx",
        makeSyntheticStex4x4Bytes(
            "8888",
            {
                {"TXT-RSAlphaBlend", "Yes"},
                {"TXT-RSAlphaTest", "Yes"},
                {"TXT-RSAlphaFunc", "Greater"},
                {"TXT-RSAlphaRef", "128"},
                {"TXT-RSZWrite", "No"},
                {"TXT-RSCull", "None"},
            },
            {
                {"Externalized", "Yes"},
                {"ExternRGBMIP-0", "C:\\art\\dino.tga"},
                {"ExternAlphaMIP-0", "C:\\art\\dino_a.tga"},
            },
            0u));
    writeStubJpeg(jpgRoot / "Home/models/animals/dino.jpg");
    writeStubJpeg(jpgRoot / "Home/models/animals/dino_a.jpg");

    // Direct metadata & DrawState checks on ck_add.stx.
    {
        Reader r(stxRoot / "ck_add.stx");
        StexTexture stex(r);
        const StexMaterialMetadata meta = pp::inspectStexMaterialMetadata(stex, true);
        require(meta.hasColorKeyTag && meta.colorKeyEnabled && meta.hasColorKeyRgbTag,
                "ck_add.stx must record TXT-RSColorKey=Yes and TXT-ColorKeyRGB");
        require(meta.colorKeyRgb == std::array<std::uint8_t, 3>{255u, 0u, 255u},
                "ck_add.stx parsed wrong colour key RGB");
        require(meta.alphaBlendEnabled && meta.alphaTestEnabled,
                "raw parsed alpha tag booleans must remain intact");
        require(!meta.effectiveAlphaBlend && !meta.additiveBlend && !meta.usesNonStandardBlendFactors,
                "TXT-RSColorKey=Yes must clear effectiveAlphaBlend/additiveBlend per 0052DF64");

        PlacedModelAssemblyOptions opts{};
        const pp::ColorKeySpec resolvedKey = pp::resolveEffectiveColorKey(meta, "ck_add.stx", opts);
        require(resolvedKey.enabled &&
                    resolvedKey.rgb == std::array<std::uint8_t, 3>{255u, 0u, 255u},
                "resolveEffectiveColorKey must enable STEX colour key with RGB from tag");

        const pp::DrawState state = pp::deriveModelDrawState(meta, resolvedKey, opts.defaultState);
        require(state.alpha == pp::AlphaMode::AlphaTest,
                "TXT-RSColorKey=Yes must produce AlphaTest (not AlphaBlend or AlphaTestAndBlend)");
        require(std::fabs(state.alphaReference - (0.5f / 255.f)) < 1e-6f,
                "TXT-RSColorKey=Yes must use NotEqual-0 alphaReference (0.5/255), not STEX AlphaRef=128");
        require(state.depth == pp::DepthMode::ReadWrite,
                "TXT-RSColorKey=Yes with TXT-RSZWrite=Yes must keep DepthMode::ReadWrite");

        pp::ColorKeySpec noPromoteKey = resolvedKey;
        noPromoteKey.promoteOpaqueToAlphaTest = false;
        const pp::DrawState noPromoteState =
            pp::deriveModelDrawState(meta, noPromoteKey, opts.defaultState);
        require(noPromoteState.alpha == pp::AlphaMode::Opaque,
                "TXT-RSColorKey=Yes with promoteOpaqueToAlphaTest=false must clear both AlphaTest and AlphaBlend");
    }

    // Direct metadata & DrawState checks on add_only.stx and dino_a.stx.
    {
        Reader rAdd(stxRoot / "add_only.stx");
        StexTexture stexAdd(rAdd);
        const StexMaterialMetadata addMeta = pp::inspectStexMaterialMetadata(stexAdd, true);
        require(addMeta.hasColorKeyTag && !addMeta.colorKeyEnabled,
                "add_only.stx must record TXT-RSColorKey=No");
        require(addMeta.effectiveAlphaBlend && addMeta.additiveBlend &&
                    addMeta.usesNonStandardBlendFactors,
                "TXT-RSColorKey=No must preserve One/One additive blend flags");

        PlacedModelAssemblyOptions opts{};
        const pp::ColorKeySpec addKey = pp::resolveEffectiveColorKey(addMeta, "add_only.stx", opts);
        require(!addKey.enabled, "TXT-RSColorKey=No must disable effective colour key");
        const pp::DrawState addState = pp::deriveModelDrawState(addMeta, addKey, opts.defaultState);
        require(addState.alpha == pp::AlphaMode::AlphaBlend &&
                    addState.depth == pp::DepthMode::ReadOnly,
                "TXT-RSColorKey=No One/One material must remain AlphaBlend + ReadOnly");

        Reader rDino(stxRoot / "dino_a.stx");
        StexTexture stexDino(rDino);
        const StexMaterialMetadata dinoMeta = pp::inspectStexMaterialMetadata(stexDino, true);
        require(!dinoMeta.hasColorKeyTag && !dinoMeta.colorKeyEnabled,
                "dino_a.stx must have no colour key tags");
        require(dinoMeta.effectiveAlphaBlend && !dinoMeta.additiveBlend,
                "dino_a.stx must keep effectiveAlphaBlend without additiveBlend");
        const pp::ColorKeySpec dinoKey = pp::resolveEffectiveColorKey(dinoMeta, "dino_a.stx", opts);
        const pp::DrawState dinoState =
            pp::deriveModelDrawState(dinoMeta, dinoKey, opts.defaultState, true);
        require(dinoState.alpha == pp::AlphaMode::AlphaTestAndBlend &&
                    dinoState.depth == pp::DepthMode::ReadOnly &&
                    dinoState.cull == pp::CullMode::None &&
                    std::fabs(dinoState.alphaReference - (128.5f / 255.f)) < 1e-6f,
                "stock dinosaur 8888 alpha skin draw state must remain AlphaTestAndBlend/ReadOnly/CullNone/128.5");
    }

    // End-to-end scene assembly checks (including preserveCutoutMipCoverage on RGB-only colour key).
    const SsmModelCorpus modelCorpus = pp::scanFlatSsmFolder(modelsRoot);
    const StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(stxRoot);
    const ExternalImageCorpus extCorpus = pp::scanExternalImageFolder(jpgRoot);

    PlacedModelAssemblyOptions opts{};
    opts.groupVisibility = ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
    opts.externalImages = &extCorpus;

    const std::vector<PlacedModelSpec> placements = {
        PlacedModelSpec{"ck_add.ssm", {}, "prop", 0.f, 0.f, 0.f, 0.f, 1.f},
        PlacedModelSpec{"add_only.ssm", {}, "prop", 10.f, 0.f, 0.f, 0.f, 1.f},
        PlacedModelSpec{"dino_alpha.ssm", {}, "dino", 20.f, 0.f, 0.f, 0.f, 1.f},
    };
    const PlacedModelScene scene = pp::assemblePlacedModels(placements, modelCorpus, stxCorpus, opts);
    require(scene.stats.assembledPlacements == 3u && scene.batches.size() == 3u,
            "all 3 colour-key/alpha parity placements must assemble");
    require(scene.stats.batchesAlphaTest == 1u && scene.stats.batchesAlphaBlend == 2u &&
                scene.stats.batchesAdditiveBlend == 1u && scene.stats.colorKeyedTextureRequests == 1u,
            "unexpected render pass or additive/colour-key stats");

    const pp::PlacedModelBatch& ckBatch = scene.batches[0];
    require(ckBatch.pass == pp::ModelRenderPass::AlphaTest &&
                ckBatch.usesColorKey && !ckBatch.usesAdditiveBlend &&
                !ckBatch.usesNonStandardBlendFactors,
            "ck_add.ssm must route to AlphaTest with usesColorKey=true and usesAdditiveBlend=false");
    const ModelTextureRequest* ckReq = findRequestByLabel(scene, "ck_add.stx");
    require(ckReq != nullptr && ckReq->hasExternalImage && !ckReq->hasExternalAlpha &&
                ckReq->colorKey.enabled && ckReq->preserveCutoutMipCoverage &&
                std::fabs(ckReq->cutoutAlphaReference - (0.5f / 255.f)) < 1e-6f,
            "RGB-only external colour-keyed texture must enable preserveCutoutMipCoverage at 0.5/255");

    const pp::PlacedModelBatch& addBatch = scene.batches[1];
    require(addBatch.pass == pp::ModelRenderPass::AlphaBlend &&
                !addBatch.usesColorKey && addBatch.usesAdditiveBlend,
            "add_only.ssm must remain additive AlphaBlend");

    const pp::PlacedModelBatch& dinoBatch = scene.batches[2];
    require(dinoBatch.pass == pp::ModelRenderPass::AlphaBlend &&
                dinoBatch.batch.state.alpha == pp::AlphaMode::AlphaTestAndBlend &&
                !dinoBatch.usesColorKey && !dinoBatch.usesAdditiveBlend,
            "dino_alpha.ssm must remain non-additive AlphaTestAndBlend");

    // Per-basename override disabling colour key on ck_add.stx disables colour-key cutout cleanly.
    {
        PlacedModelAssemblyOptions overrideOpts = opts;
        pp::ColorKeySpec disableSpec{};
        disableSpec.enabled = false;
        overrideOpts.colorKeyOverridesByBasename["ck_add.stx"] = disableSpec;
        const std::vector<PlacedModelSpec> single = {placements[0]};
        const PlacedModelScene ovScene =
            pp::assemblePlacedModels(single, modelCorpus, stxCorpus, overrideOpts);
        require(ovScene.batches.size() == 1u &&
                    !ovScene.batches[0].usesColorKey &&
                    !ovScene.batches[0].usesAdditiveBlend &&
                    ovScene.stats.colorKeyedTextureRequests == 0u,
                "colorKeyOverridesByBasename disabling colour key must clear usesColorKey");
        const ModelTextureRequest* ovReq = findRequestByLabel(ovScene, "ck_add.stx");
        require(ovReq != nullptr && !ovReq->colorKey.enabled && !ovReq->preserveCutoutMipCoverage,
                "disabled colour-key override on RGB-only external texture must not set preserveCutoutMipCoverage");
    }
}

void testExternalImageColorKeyPreMipgenAndHaloPrevention() {
    constexpr std::uint32_t kW = 4u;
    constexpr std::uint32_t kH = 4u;

    // 4x4 alternating vertical columns: x=0,2 foreground (200,160,80), x=1,3 magenta key (255,0,255).
    // Post-mipgen keying would average 2 foreground + 2 magenta pixels into (228,80,168,255)
    // on mip 1 so keying fails and leaves opaque magenta-tainted texels; pre-mipgen keying
    // zeroes keyed alpha before alpha-weighted downsampling so mips 1..N stay pure (200,160,80).
    auto makeAlternatingRgba = [&]() {
        std::vector<std::uint8_t> rgba(static_cast<std::size_t>(kW) * kH * 4u, 255u);
        for (std::uint32_t y = 0u; y < kH; ++y) {
            for (std::uint32_t x = 0u; x < kW; ++x) {
                const std::size_t p = (static_cast<std::size_t>(y) * kW + x) * 4u;
                if ((x % 2u) == 0u) {
                    rgba[p + 0u] = 200u;
                    rgba[p + 1u] = 160u;
                    rgba[p + 2u] = 80u;
                    rgba[p + 3u] = 255u;
                } else {
                    rgba[p + 0u] = 255u;
                    rgba[p + 1u] = 0u;
                    rgba[p + 2u] = 255u;
                    rgba[p + 3u] = 255u;
                }
            }
        }
        return rgba;
    };

    pp::ColorKeySpec key{};
    key.enabled = true;
    key.rgb = {255u, 0u, 255u};
    key.bleedRgbIntoKeyedPixels = true;

    ExternalMipGenOptions mipOpts{};
    mipOpts.hasAlpha = false;
    mipOpts.preserveCutoutCoverage = true;
    mipOpts.cutoutAlphaReference = 0.5f / 255.f;

    // 1. Alternating columns with bleedRgbIntoKeyedPixels=true.
    {
        pp::ColorKeyApplyStats stats{};
        const TextureUploadPlan plan = pp::buildExternalImageUploadPlanFromRgbaWithColorKey(
            kW, kH, makeAlternatingRgba(), mipOpts, key, &stats);
        require(stats.levelsProcessed == 1u && stats.levelsModified == 1u &&
                    stats.pixelsTested == 16u && stats.pixelsKeyedOut == 8u &&
                    stats.pixelsBled == 8u,
                "unexpected pre-mipgen colour-key stats on alternating 4x4 image");
        require(plan.sourceFormat == pp::StexFormat::Rgba8888 &&
                    plan.alphaSemantics == pp::StexAlphaSemantics::MaskByte8888 &&
                    plan.levels.size() == 3u,
                "keyed external RGB plan must promote to 3-level RGBA8888 mip chain");

        const auto& mip0 = plan.levels[0].rgba;
        for (std::uint32_t y = 0u; y < kH; ++y) {
            for (std::uint32_t x = 0u; x < kW; ++x) {
                const std::size_t p = (static_cast<std::size_t>(y) * kW + x) * 4u;
                require(mip0[p + 0u] == 200u && mip0[p + 1u] == 160u && mip0[p + 2u] == 80u,
                        "mip 0 keyed pixels must bleed foreground RGB cleanly");
                const std::uint8_t expectedA = ((x % 2u) == 0u) ? 255u : 0u;
                require(mip0[p + 3u] == expectedA, "mip 0 alpha mismatch after colour keying");
            }
        }

        // Mips 1 (2x2) and 2 (1x1) must carry zero magenta contamination and downsampled alpha=128.
        for (std::size_t li = 1u; li < plan.levels.size(); ++li) {
            const auto& lvl = plan.levels[li];
            const std::size_t count =
                static_cast<std::size_t>(lvl.width) * static_cast<std::size_t>(lvl.height);
            for (std::size_t i = 0u; i < count; ++i) {
                const std::size_t p = i * 4u;
                require(lvl.rgba[p + 0u] == 200u && lvl.rgba[p + 1u] == 160u &&
                            lvl.rgba[p + 2u] == 80u,
                        "lower mip RGB must not be contaminated by colour-key magenta");
                require(lvl.rgba[p + 3u] == 128u,
                        "lower mip alpha must reflect 50% keyed coverage (128)");
            }
        }
    }

    // 2. bleedRgbIntoKeyedPixels=false keeps mip-0 keyed RGB untouched while alpha-weighted
    //    mipgen still keeps mips 1..N free of magenta contamination.
    {
        pp::ColorKeySpec noBleedKey = key;
        noBleedKey.bleedRgbIntoKeyedPixels = false;
        pp::ColorKeyApplyStats stats{};
        const TextureUploadPlan plan = pp::buildExternalImageUploadPlanFromRgbaWithColorKey(
            kW, kH, makeAlternatingRgba(), mipOpts, noBleedKey, &stats);
        require(stats.pixelsKeyedOut == 8u && stats.pixelsBled == 0u,
                "bleedRgbIntoKeyedPixels=false must report pixelsBled=0");
        const auto& mip0 = plan.levels[0].rgba;
        require(mip0[4u] == 255u && mip0[5u] == 0u && mip0[6u] == 255u && mip0[7u] == 0u,
                "bleedRgbIntoKeyedPixels=false must leave mip-0 keyed RGB untouched");
        const auto& mip1 = plan.levels[1].rgba;
        for (std::size_t i = 0u; i < 4u; ++i) {
            const std::size_t p = i * 4u;
            require(mip1[p + 0u] == 200u && mip1[p + 1u] == 160u && mip1[p + 2u] == 80u &&
                        mip1[p + 3u] == 128u,
                    "alpha-weighted mip 1 must stay magenta-free even with bleedRgbIntoKeyedPixels=false");
        }
    }

    // 3. Left-half foreground, right-half magenta: verifies mip 1 preserves exact 50% cutout
    //    layout (left opaque, right alpha=0) and zero magenta across all mip levels.
    {
        std::vector<std::uint8_t> halfRgba(static_cast<std::size_t>(kW) * kH * 4u, 255u);
        for (std::uint32_t y = 0u; y < kH; ++y) {
            for (std::uint32_t x = 0u; x < kW; ++x) {
                const std::size_t p = (static_cast<std::size_t>(y) * kW + x) * 4u;
                if (x < 2u) {
                    halfRgba[p + 0u] = 200u;
                    halfRgba[p + 1u] = 160u;
                    halfRgba[p + 2u] = 80u;
                } else {
                    halfRgba[p + 0u] = 255u;
                    halfRgba[p + 1u] = 0u;
                    halfRgba[p + 2u] = 255u;
                }
            }
        }
        pp::ColorKeyApplyStats stats{};
        const TextureUploadPlan plan = pp::buildExternalImageUploadPlanFromRgbaWithColorKey(
            kW, kH, std::move(halfRgba), mipOpts, key, &stats);
        require(stats.pixelsKeyedOut == 8u && stats.pixelsBled == 4u,
                "half-split image must key 8 pixels and 1-pass bleed 4 boundary pixels");
        const auto& mip1 = plan.levels[1].rgba;
        // (0,0) & (0,1) opaque; (1,0) & (1,1) fully transparent, all RGB=(200,160,80).
        for (std::uint32_t y = 0u; y < 2u; ++y) {
            for (std::uint32_t x = 0u; x < 2u; ++x) {
                const std::size_t p = (static_cast<std::size_t>(y) * 2u + x) * 4u;
                require(mip1[p + 0u] == 200u && mip1[p + 1u] == 160u && mip1[p + 2u] == 80u,
                        "half-split mip 1 must carry bled foreground RGB with zero magenta");
                require(mip1[p + 3u] == ((x == 0u) ? 255u : 0u),
                        "half-split mip 1 alpha must stay 255 on left and 0 on right");
            }
        }
        const auto& mip2 = plan.levels[2].rgba;
        require(mip2[0u] == 200u && mip2[1u] == 160u && mip2[2u] == 80u && mip2[3u] == 128u,
                "half-split mip 2 must stay magenta-free with alpha=128");
    }

    // 4. Enabled colour key with zero matching pixels keeps opaque RGB888 upload plan intact.
    {
        std::vector<std::uint8_t> opaqueRgba(static_cast<std::size_t>(kW) * kH * 4u, 255u);
        for (std::size_t i = 0u; i < static_cast<std::size_t>(kW) * kH; ++i) {
            opaqueRgba[i * 4u + 0u] = 64u;
            opaqueRgba[i * 4u + 1u] = 128u;
            opaqueRgba[i * 4u + 2u] = 192u;
            opaqueRgba[i * 4u + 3u] = 255u;
        }
        pp::ColorKeyApplyStats stats{};
        const TextureUploadPlan plan = pp::buildExternalImageUploadPlanFromRgbaWithColorKey(
            kW, kH, std::move(opaqueRgba), mipOpts, key, &stats);
        require(stats.levelsProcessed == 1u && stats.levelsModified == 0u &&
                    stats.pixelsKeyedOut == 0u && stats.pixelsBled == 0u,
                "unmatched colour key must report zero keyed/bled pixels");
        require(plan.sourceFormat == pp::StexFormat::Rgb888 &&
                    plan.alphaSemantics == pp::StexAlphaSemantics::Opaque,
                "unmatched colour key on opaque RGB image must remain Opaque Rgb888");
    }
}

} // namespace

int main() {
    try {
        testCorpusScanClassificationAndSafety();
        testMaskAndAlphaCompanionMatching();
        testAlphaAndMaskAmbiguityAndTagDisambiguation();
        testEggsFailClosedNoSpeciesGuessing();
        testRgbAmbiguityAndSuffixBoundaryHints();
        testPlacedModelsEndToEndMaskAndEggsAndAmbiguity();
        testCpuRgbaBleedAndMipGenSanity();
        testDinosaurShortAlphaSuffixResolutionAndSafety();
        testDinosaurShortAlphaAmbiguityFailClosed();
        testPlacedModelsEndToEndDinosaurShortAlpha();
        testExternRgbFallbackEggsAndExactStemPrecedence();
        testExternRgbFallbackPathSafetyAndAmbiguity();
        testExternRgbFallbackAlphaPreservation();
        testPlacedModelsEndToEndCorroboratedSiblingStexRgb();
        testColorKeyMutualExclusionAndDrawStateParity();
        testExternalImageColorKeyPreMipgenAndHaloPrevention();
        std::cout << "external_images_synthetic: 16/16 passed\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "external_images_synthetic failed: " << ex.what() << "\n";
        return 1;
    }
}
