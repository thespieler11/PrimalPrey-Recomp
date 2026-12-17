#define PP_EXTERNAL_IMAGES_CPU_ONLY 1
#define PP_PLACED_MODELS_CPU_ONLY 1

#include "assets.hpp"
#include "core/stex.hpp"
#include "renderer/external_images.hpp"
#include "renderer/placed_models.hpp"

#include <array>
#include <chrono>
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
        std::cout << "external_images_synthetic: 7/7 passed\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "external_images_synthetic failed: " << ex.what() << "\n";
        return 1;
    }
}
