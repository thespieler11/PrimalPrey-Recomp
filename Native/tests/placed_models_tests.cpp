#define PP_EXTERNAL_IMAGES_CPU_ONLY 1
#define PP_PLACED_MODELS_CPU_ONLY 1

#include "assets.hpp"
#include "core/geometry.hpp"
#include "renderer/placed_models.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <map>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

// ---------------------------------------------------------------------------
// Compile-time API & default invariants (no spawn yaw / default regressions)
// ---------------------------------------------------------------------------

static_assert(std::is_same_v<
                  decltype(pp::extractFrame0NormalAnchor(std::declval<const pp::Model&>())),
                  std::optional<pp::SsmNormalAnchorFrame>>,
              "1-arg extractFrame0NormalAnchor signature");
static_assert(std::is_same_v<
                  decltype(pp::extractFrame0NormalAnchor(
                      std::declval<const pp::Model&>(),
                      std::declval<pp::ModelAxisConvention>())),
                  std::optional<pp::SsmNormalAnchorFrame>>,
              "2-arg extractFrame0NormalAnchor signature");
static_assert(std::is_same_v<
                  decltype(pp::extractFrame0NormalAnchor(
                      std::declval<const pp::Model&>(),
                      std::declval<pp::ModelAxisConvention>(),
                      std::declval<const std::vector<std::uint32_t>*>())),
                  std::optional<pp::SsmNormalAnchorFrame>>,
              "3-arg extractFrame0NormalAnchor signature");
static_assert(std::is_same_v<
                  decltype(pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                      std::declval<const pp::Model&>(),
                      std::declval<std::size_t>(),
                      std::declval<std::string_view>())),
                  std::optional<unsigned>>,
              "findCorroboratedEmbeddedGroupSkinMaterialForKind24Key signature");
static_assert(std::is_same_v<
                  decltype(pp::PlacedModelAssemblyOptions::explicitGroupSkinPolicy),
                  pp::ExplicitGroupSkinOverridePolicy>,
              "PlacedModelAssemblyOptions::explicitGroupSkinPolicy type");
static_assert(std::is_same_v<
                  decltype(pp::PlacedModelInstanceReport::explicitGroupSkinOverridesRedundantAbsentGroup),
                  std::size_t>,
              "PlacedModelInstanceReport::explicitGroupSkinOverridesRedundantAbsentGroup type");
static_assert(std::is_same_v<
                  decltype(pp::PlacedModelAssemblyStats::explicitGroupSkinOverridesRedundantAbsentGroup),
                  std::size_t>,
              "PlacedModelAssemblyStats::explicitGroupSkinOverridesRedundantAbsentGroup type");
static_assert(std::is_same_v<
                  decltype(pp::PlacedModelMissedBindingsSummary::explicitSkinOverridesRedundantAbsentGroup),
                  std::size_t>,
              "PlacedModelMissedBindingsSummary::explicitSkinOverridesRedundantAbsentGroup type");

namespace {

namespace fs = std::filesystem;

constexpr double kPi = 3.14159265358979323846;

std::uint32_t floatBits(float v) noexcept {
    std::uint32_t bits = 0u;
    std::memcpy(&bits, &v, sizeof bits);
    return bits;
}

bool nearFloat(float a, float b, float tol = 1e-4f) noexcept {
    return std::isfinite(a) && std::isfinite(b) && std::abs(a - b) <= tol;
}

bool nearPoint(const pp::Point& a, const pp::Point& b, float tol = 1e-4f) noexcept {
    return nearFloat(a.x, b.x, tol) && nearFloat(a.y, b.y, tol) && nearFloat(a.z, b.z, tol);
}

void check(bool cond, const char* msg) {
    if (!cond) {
        throw std::runtime_error(std::string("placed_models_tests failed: ") + msg);
    }
}

template <class Fn>
void expectThrowsRuntime(Fn&& fn, const char* label) {
    bool threw = false;
    try {
        fn();
    } catch (const std::runtime_error&) {
        threw = true;
    }
    check(threw, label);
}

float det3x3(const pp::Matrix& m) noexcept {
    const double a = static_cast<double>(m[0][0]);
    const double b = static_cast<double>(m[0][1]);
    const double c = static_cast<double>(m[0][2]);
    const double d = static_cast<double>(m[1][0]);
    const double e = static_cast<double>(m[1][1]);
    const double f = static_cast<double>(m[1][2]);
    const double g = static_cast<double>(m[2][0]);
    const double h = static_cast<double>(m[2][1]);
    const double i = static_cast<double>(m[2][2]);
    return static_cast<float>(a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g));
}

double det3x3(const std::array<std::array<double, 3>, 3>& m) noexcept {
    return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) -
           m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) +
           m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]);
}

double dot3(const pp::Point& a, const pp::Point& b) noexcept {
    return static_cast<double>(a.x) * static_cast<double>(b.x) +
           static_cast<double>(a.y) * static_cast<double>(b.y) +
           static_cast<double>(a.z) * static_cast<double>(b.z);
}

pp::Point cross3(const pp::Point& a, const pp::Point& b) noexcept {
    return pp::Point{
        static_cast<float>(static_cast<double>(a.y) * static_cast<double>(b.z) -
                           static_cast<double>(a.z) * static_cast<double>(b.y)),
        static_cast<float>(static_cast<double>(a.z) * static_cast<double>(b.x) -
                           static_cast<double>(a.x) * static_cast<double>(b.z)),
        static_cast<float>(static_cast<double>(a.x) * static_cast<double>(b.y) -
                           static_cast<double>(a.y) * static_cast<double>(b.x)),
    };
}

void checkOrthonormalLH(const pp::SsmNormalAnchorFrame& f, float tol = 1e-4f) {
    check(f.valid, "anchor frame must be valid");
    check(nearFloat(static_cast<float>(dot3(f.right, f.right)), 1.0f, tol), "|right| == 1");
    check(nearFloat(static_cast<float>(dot3(f.up, f.up)), 1.0f, tol), "|up| == 1");
    check(nearFloat(static_cast<float>(dot3(f.forward, f.forward)), 1.0f, tol), "|forward| == 1");
    check(nearFloat(static_cast<float>(dot3(f.right, f.up)), 0.0f, tol), "right perp up");
    check(nearFloat(static_cast<float>(dot3(f.right, f.forward)), 0.0f, tol), "right perp forward");
    check(nearFloat(static_cast<float>(dot3(f.up, f.forward)), 0.0f, tol), "up perp forward");
    check(nearPoint(cross3(f.up, f.forward), f.right, tol), "up x forward == right (det +1)");
}

// Direct reference implementation of 1.0.0.1 single-axis rotations (005BBEE0/005BBF20/005BBF60),
// MatRotEuler (005BCD90: RotZ(c) * RotX(a) * RotY(b)), and 005BC200 upper-3x3 transpose.
using Mat3d = std::array<std::array<double, 3>, 3>;

Mat3d mulMat3d(const Mat3d& a, const Mat3d& b) noexcept {
    Mat3d out{};
    for (std::size_t r = 0u; r < 3u; ++r) {
        for (std::size_t c = 0u; c < 3u; ++c) {
            out[r][c] = a[r][0] * b[0][c] + a[r][1] * b[1][c] + a[r][2] * b[2][c];
        }
    }
    return out;
}

Mat3d transposeMat3d(const Mat3d& m) noexcept {
    return Mat3d{{
        {m[0][0], m[1][0], m[2][0]},
        {m[0][1], m[1][1], m[2][1]},
        {m[0][2], m[1][2], m[2][2]},
    }};
}

Mat3d stockRotX(double a) noexcept {
    const double c = std::cos(a);
    const double s = std::sin(a);
    return Mat3d{{
        {1.0, 0.0, 0.0},
        {0.0, c, -s},
        {0.0, s, c},
    }};
}

Mat3d stockRotY(double b) noexcept {
    const double c = std::cos(b);
    const double s = std::sin(b);
    return Mat3d{{
        {c, 0.0, s},
        {0.0, 1.0, 0.0},
        {-s, 0.0, c},
    }};
}

Mat3d stockRotZ(double cAngle) noexcept {
    const double c = std::cos(cAngle);
    const double s = std::sin(cAngle);
    return Mat3d{{
        {c, -s, 0.0},
        {s, c, 0.0},
        {0.0, 0.0, 1.0},
    }};
}

Mat3d stockAnchorRotInvFromEuler(double rx, double ry, double rz) noexcept {
    // 00501C1B..00501C45: MatRotEuler(-rx, ry, rz) = RotZ(rz) * RotX(-rx) * RotY(ry), then transpose.
    const Mat3d rot = mulMat3d(mulMat3d(stockRotZ(rz), stockRotX(-rx)), stockRotY(ry));
    return transposeMat3d(rot);
}

// ---------------------------------------------------------------------------
// Minimal Synthetic Binary Fixture Builders (SSMO v1 / STEX v1)
// ---------------------------------------------------------------------------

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
    void f32(float v) { u32(floatBits(v)); }
    void ascii(std::string_view s) { data.insert(data.end(), s.begin(), s.end()); }
    void fill(std::size_t n, std::uint8_t val = 0u) {
        data.insert(data.end(), n, static_cast<char>(val));
    }
    void str(std::string_view s) {
        u16(static_cast<std::uint16_t>(s.size()));
        ascii(s);
    }
};

struct SyntheticSsmTri {
    std::array<std::uint16_t, 3> idx{0u, 1u, 2u};
    std::uint16_t group = 0u;
};

struct SyntheticSsmGroup {
    std::uint32_t flags0 = 0x02u;
    std::uint32_t flags1 = 0u;
    std::string name;
    std::uint8_t frame0GroupByte = 1u;
    std::vector<std::pair<std::uint16_t, std::string>> skins;
};

struct SyntheticSsmSpec {
    std::vector<pp::Point> vertices;
    std::vector<SyntheticSsmTri> tris;
    std::vector<std::string> materials;
    std::vector<SyntheticSsmGroup> groups;
};

std::vector<char> buildSyntheticSsm(const SyntheticSsmSpec& spec) {
    ByteBuilder b;
    b.ascii("SSMO");
    b.u32(1u);
    b.u16(static_cast<std::uint16_t>(spec.vertices.size()));
    b.u16(static_cast<std::uint16_t>(spec.tris.size()));
    b.u16(static_cast<std::uint16_t>(spec.materials.size()));
    b.u16(1u); // frameCount
    b.u16(0u); // animations
    b.u16(static_cast<std::uint16_t>(spec.groups.size()));
    b.u16(0u); // modelTags

    for (const auto& t : spec.tris) {
        b.u16(t.idx[0]);
        b.u16(t.idx[1]);
        b.u16(t.idx[2]);
        b.u16(0u);
        for (float uv : std::array<float, 6>{0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f}) {
            b.f32(uv);
        }
        b.u16(t.group);
        b.u16(0u);
    }

    for (const std::string& mat : spec.materials) {
        b.u32(0u);
        b.str(mat);
    }

    b.fill(8u);
    b.str("Frame-0");
    for (const auto& g : spec.groups) {
        b.u8(g.frame0GroupByte);
    }
    for (const pp::Point& v : spec.vertices) {
        b.f32(v.x);
        b.f32(v.y);
        b.f32(v.z);
    }

    for (const auto& g : spec.groups) {
        b.u32(g.flags0);
        b.u32(g.flags1);
        b.str(g.name);
        b.u16(static_cast<std::uint16_t>(g.skins.size()));
        for (const auto& s : g.skins) {
            b.u16(s.first);
            b.str(s.second);
        }
        b.u16(0u); // groupTags
    }
    return b.data;
}

std::vector<char> buildSyntheticStex4x4(
    std::string_view format,
    const std::vector<std::pair<std::string, std::string>>& headerTags = {}) {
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
    b.u16(0u);

    const std::size_t mipEntryOffset = b.data.size();
    b.u32(kWidth);
    b.u32(kHeight);
    b.u32(rowStride);
    b.fill(16u);
    b.u32(0u);
    b.u32(0u);

    const std::uint32_t colorOffset = static_cast<std::uint32_t>(b.data.size());
    b.fill(static_cast<std::size_t>(kHeight) * static_cast<std::size_t>(rowStride), 0x80u);

    std::uint32_t alphaOffset = 0u;
    if (hasAlpha) {
        alphaOffset = static_cast<std::uint32_t>(b.data.size());
        b.fill(static_cast<std::size_t>(kWidth) * static_cast<std::size_t>(kHeight), 255u);
    }

    b.patchU32(mipEntryOffset + 28u, colorOffset);
    b.patchU32(mipEntryOffset + 32u, alphaOffset);
    return b.data;
}

void writeFileBytes(const fs::path& filePath, const std::vector<char>& bytes) {
    if (filePath.has_parent_path()) {
        std::error_code ec;
        fs::create_directories(filePath.parent_path(), ec);
        check(!ec, "create_directories failed");
    }
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    check(static_cast<bool>(out), "open temp test file failed");
    if (!bytes.empty()) {
        out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
        check(static_cast<bool>(out), "write temp test file failed");
    }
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
                "pp_placed_models_" + std::string(tag) + "_" +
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
        throw std::runtime_error("failed to create unique temp directory");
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

pp::Model makeModelFromSpec(const SyntheticSsmSpec& spec) {
    pp::Reader reader(buildSyntheticSsm(spec));
    return pp::Model(reader);
}

pp::Model makeModelFromAnchorTriangles(
    const std::array<pp::Point, 4>& verts,
    const std::array<unsigned, 3>& tri0,
    const std::array<unsigned, 3>& tri1,
    std::string groupName = "Normal",
    std::uint32_t flags0 = 0x08u,
    const std::vector<pp::Point>& extraVerts = {}) {
    SyntheticSsmSpec spec{};
    spec.vertices.assign(verts.begin(), verts.end());
    spec.vertices.insert(spec.vertices.end(), extraVerts.begin(), extraVerts.end());
    spec.tris = {
        SyntheticSsmTri{
            {static_cast<std::uint16_t>(tri0[0]),
             static_cast<std::uint16_t>(tri0[1]),
             static_cast<std::uint16_t>(tri0[2])},
            0u,
        },
        SyntheticSsmTri{
            {static_cast<std::uint16_t>(tri1[0]),
             static_cast<std::uint16_t>(tri1[1]),
             static_cast<std::uint16_t>(tri1[2])},
            0u,
        },
    };
    spec.groups = {
        SyntheticSsmGroup{flags0, 0u, std::move(groupName), 1u, {}},
    };
    return makeModelFromSpec(spec);
}

// ---------------------------------------------------------------------------
// Test 1: Axis Remap 0051DE40, Handedness, Culling Polarity, and Shading
// ---------------------------------------------------------------------------

void testAxisRemapHandednessAndWinding() {
    // Verify defaults remain untouched (no spawn yaw / default convention changes).
    const pp::ModelTransformOptions defaults{};
    check(defaults.axisConvention == pp::ModelAxisConvention::ZUpToYUpRotateXNeg90,
          "default axisConvention unchanged");
    check(!defaults.applyNormalAnchorTransform, "default applyNormalAnchorTransform unchanged");
    check(nearFloat(defaults.yawSign, 1.0f, 0.0f), "default yawSign == +1.0f");
    check(nearFloat(defaults.modelUnitScale, 1.0f, 0.0f), "default modelUnitScale == 1.0f");

    // Verify 0051DE40 remap: (x, y, z)_ssm -> (-y, +z, +x)_remap, det = -1.
    const pp::Matrix m120 =
        pp::makeModelAxisBasisMatrix(pp::ModelAxisConvention::ZUpToYUpRemap120NegYZX);
    check(nearFloat(det3x3(m120), -1.0f, 1e-6f), "Remap120NegYZX det == -1");
    const pp::Point mapped = pp::transformPoint(pp::Point{2.0f, 3.0f, 5.0f}, m120);
    check(nearPoint(mapped, pp::Point{-3.0f, 5.0f, 2.0f}, 1e-6f),
          "Remap120NegYZX maps (x,y,z) -> (-y,+z,+x)");

    // End-to-end handedness & CW shading check on a synthetic sign/panel with +Y_ssm anchor.
    // Anchor tail=(0,0,0), tip=(0,1,0), wings=(+/-0.1, 0.25, 0) in SSM space.
    // Panel lies at x in [-2, -1], tilted toward -Y_ssm / +Z_ssm with CW post-remap winding.
    TempDirGuard tmp("handedness");
    const fs::path modelDir = tmp.path() / "models";
    const fs::path stxDir = tmp.path() / "stx";

    SyntheticSsmSpec spec{};
    spec.vertices = {
        // Panel quad (indices 0..3)
        pp::Point{-1.0f, 0.2f, 2.0f},  // v0: top-right-back in canonical
        pp::Point{-2.0f, 0.2f, 2.0f},  // v1: top-left-back in canonical
        pp::Point{-2.0f, 0.0f, 1.0f},  // v2: bottom-left-front in canonical
        pp::Point{-1.0f, 0.0f, 1.0f},  // v3: bottom-right-front in canonical
        // "Normal" anchor (+Y_ssm spine, indices 4..7)
        pp::Point{0.0f, 0.0f, 0.0f},   // v4: tail
        pp::Point{0.1f, 0.25f, 0.0f},  // v5: wing1
        pp::Point{-0.1f, 0.25f, 0.0f}, // v6: wing0
        pp::Point{0.0f, 1.0f, 0.0f},   // v7: tip
    };
    spec.tris = {
        SyntheticSsmTri{{2u, 0u, 3u}, 0u},
        SyntheticSsmTri{{2u, 1u, 0u}, 0u},
        SyntheticSsmTri{{6u, 7u, 4u}, 1u},
        SyntheticSsmTri{{5u, 4u, 7u}, 1u},
    };
    spec.materials = {"file;panel.stx"};
    spec.groups = {
        SyntheticSsmGroup{0x02u, 0u, "panel", 1u, {{0u, "NewSkin"}}},
        SyntheticSsmGroup{0x08u, 0u, "Normal", 1u, {}},
    };
    writeFileBytes(modelDir / "panel_sign.ssm", buildSyntheticSsm(spec));
    writeFileBytes(stxDir / "panel.stx",
                   buildSyntheticStex4x4("888", {{"TXT-RSCull", "CCW"}}));

    const pp::SsmModelCorpus ssmCorpus = pp::scanFlatSsmFolder(modelDir);
    const pp::StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(stxDir);

    pp::PlacedModelSpec placement{};
    placement.model = "panel_sign.ssm";
    placement.x = 0.0f;
    placement.y = 0.0f;
    placement.z = 0.0f;
    placement.yawRadians = 0.0f;
    placement.scale = 1.0f;

    pp::PlacedModelAssemblyOptions opts{};
    opts.transform.axisConvention = pp::ModelAxisConvention::ZUpToYUpRemap120NegYZX;
    opts.transform.applyNormalAnchorTransform = true;
    opts.transform.groundBaseToPlacementY = false;
    opts.groupVisibility = pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;

    pp::PlacedModelScene scene =
        pp::assemblePlacedModels({placement}, ssmCorpus, stxCorpus, opts);
    check(scene.instances.size() == 1u && scene.instances[0].appliedNormalAnchor,
          "panel_sign appliedNormalAnchor");
    check(scene.batches.size() == 1u, "only visible panel group emitted (Normal hidden)");
    const pp::DrawBatch& batch = scene.batches[0].batch;
    check(batch.state.cull == pp::CullMode::Back, "TXT-RSCull=CCW maps to CullMode::Back");
    check(!batch.state.frontCounterClockwise,
          "ZUpToYUpRemap120NegYZX preserves D3D LH CW frontCounterClockwise == false");

    // Verify M_remap120 * M_anchorRotInv maps (x, y, z)_ssm -> (+x, +z, +y)_canon (det = -1).
    check(nearFloat(det3x3(batch.world), -1.0f, 1e-5f),
          "Remap120 * AnchorRotInv preserves det = -1");
    const pp::Point wp0 = pp::transformPoint(spec.vertices[0], batch.world);
    const pp::Point wp2 = pp::transformPoint(spec.vertices[2], batch.world);
    const pp::Point wp3 = pp::transformPoint(spec.vertices[3], batch.world);
    check(nearPoint(wp0, pp::Point{-1.0f, 2.0f, 0.2f}, 1e-4f), "panel v0 world pos");
    check(nearPoint(wp2, pp::Point{-2.0f, 1.0f, 0.0f}, 1e-4f), "panel v2 world pos (left)");
    check(nearPoint(wp3, pp::Point{-1.0f, 1.0f, 0.0f}, 1e-4f), "panel v3 world pos");

    // Check CW outward normal in LH world space: (wp0 - wp2) x (wp3 - wp2) points (+Y, -Z).
    const pp::Point e1{wp0.x - wp2.x, wp0.y - wp2.y, wp0.z - wp2.z};
    const pp::Point e2{wp3.x - wp2.x, wp3.y - wp2.y, wp3.z - wp2.z};
    const pp::Point nOut = cross3(e1, e2);
    check(nearFloat(nOut.x, 0.0f, 1e-4f) && nOut.y > 0.1f && nOut.z < -0.5f,
          "panel CW normal points outward (+Y, -Z)");

    // Shade with front sun (0, 1, -1) vs back sun (0, -1, 1) and verify front is brighter.
    pp::PlacedModelScene litFront = scene;
    pp::shadePlacedModelScene(litFront, pp::Point{0.0f, 1.0f, -1.0f}, {1.0f, 1.0f, 1.0f},
                              {0.2f, 0.2f, 0.2f}, 0.8f);
    pp::PlacedModelScene litBack = scene;
    pp::shadePlacedModelScene(litBack, pp::Point{0.0f, -1.0f, 1.0f}, {1.0f, 1.0f, 1.0f},
                              {0.2f, 0.2f, 0.2f}, 0.8f);
    check(static_cast<unsigned>(litFront.batches[0].batch.vertices[0].color[0]) >
              static_cast<unsigned>(litBack.batches[0].batch.vertices[0].color[0]) + 60u,
          "CW front-facing panel shades brightly toward outward normal");

    // Contrast: ZUpToYUpSwapYZ must flip frontCounterClockwise == true under Back culling.
    pp::PlacedModelAssemblyOptions swapOpts = opts;
    swapOpts.transform.axisConvention = pp::ModelAxisConvention::ZUpToYUpSwapYZ;
    swapOpts.transform.applyNormalAnchorTransform = false;
    const pp::PlacedModelScene swapScene =
        pp::assemblePlacedModels({placement}, ssmCorpus, stxCorpus, swapOpts);
    check(swapScene.batches.size() == 1u && swapScene.batches[0].batch.state.frontCounterClockwise,
          "ZUpToYUpSwapYZ flips frontCounterClockwise == true");
}

// ---------------------------------------------------------------------------
// Test 2: Stock Anchor Arrow Orientations (-X_ssm, -Y_ssm, +Y_ssm)
// ---------------------------------------------------------------------------

void testStockAnchorTemplates() {
    constexpr auto conv = pp::ModelAxisConvention::ZUpToYUpRemap120NegYZX;

    // Template A: -X_ssm spine (length ~1.0084, non-zero tail) -> post-remap -Z.
    {
        const pp::Model m = makeModelFromAnchorTriangles(
            {
                pp::Point{0.0084f, 0.0025f, 0.0065f},   // tail
                pp::Point{-1.0000f, 0.0013f, 0.0066f},  // tip
                pp::Point{-0.1880f, 0.0605f, 0.0066f},  // wing0 (closer to tail)
                pp::Point{-0.1880f, -0.0578f, 0.0066f}, // wing1
            },
            {0u, 1u, 2u},
            {3u, 1u, 0u});
        const std::vector<std::uint32_t> flags0{0x08u};
        const auto anchor = pp::extractFrame0NormalAnchor(m, conv, &flags0);
        check(anchor.has_value(), "Template A extracted");
        checkOrthonormalLH(*anchor);
        check(nearPoint(anchor->origin, pp::Point{-0.0025f, 0.0065f, 0.0084f}, 1e-4f),
              "Template A origin");
        check(nearPoint(anchor->forward, pp::Point{0.00119f, 0.00010f, -1.0f}, 1e-3f),
              "Template A forward ~ -Z");
        check(nearPoint(anchor->up, pp::Point{0.0f, 1.0f, 0.0f}, 2e-3f), "Template A up ~ +Y");
        check(nearPoint(anchor->right, pp::Point{-1.0f, 0.0f, 0.0f}, 2e-3f),
              "Template A right ~ -X");
        check(nearFloat(anchor->length, 1.0084f, 1e-3f), "Template A length ~ 1.0084");

        pp::PlacedModelSpec p{};
        p.x = 10.0f;
        p.y = 20.0f;
        p.z = 30.0f;
        p.scale = 5.0f;
        pp::ModelTransformOptions opts{};
        opts.axisConvention = conv;
        opts.applyNormalAnchorTransform = true;
        const pp::Matrix world = pp::makePlacementWorldMatrix(p, opts, nullptr, &(*anchor));
        check(nearPoint(pp::transformPoint(m.frames[0][0], world), pp::Point{10.f, 20.f, 30.f}, 1e-3f),
              "Template A tail maps to placement pos");
        check(nearPoint(pp::transformPoint(m.frames[0][1], world), pp::Point{10.f, 20.f, 35.f}, 1e-3f),
              "Template A tip maps to pos + scale * +Z");
    }

    // Template B: -Y_ssm spine (offset tail at y = -1.8541, length 1.0) -> post-remap +X.
    {
        const pp::Model m = makeModelFromAnchorTriangles(
            {
                pp::Point{0.0f, -2.8541f, 0.0f},   // tip
                pp::Point{-0.05f, -1.9541f, 0.0f}, // wing0 (closer to tail)
                pp::Point{0.0f, -1.8541f, 0.0f},   // tail
                pp::Point{0.05f, -1.9541f, 0.0f},  // wing1
            },
            {0u, 1u, 2u},
            {2u, 3u, 0u});
        const std::vector<std::uint32_t> flags0{0x08u};
        const auto anchor = pp::extractFrame0NormalAnchor(m, conv, &flags0);
        check(anchor.has_value(), "Template B extracted");
        checkOrthonormalLH(*anchor);
        check(nearPoint(anchor->origin, pp::Point{1.8541f, 0.0f, 0.0f}, 1e-4f),
              "Template B origin");
        check(nearPoint(anchor->right, pp::Point{0.0f, 0.0f, -1.0f}, 1e-4f), "Template B right");
        check(nearPoint(anchor->up, pp::Point{0.0f, 1.0f, 0.0f}, 1e-4f), "Template B up");
        check(nearPoint(anchor->forward, pp::Point{1.0f, 0.0f, 0.0f}, 1e-4f), "Template B forward");
        check(nearFloat(anchor->length, 1.0f, 1e-4f), "Template B length");
    }

    // Template C: +Y_ssm spine -> post-remap -X.
    {
        const pp::Model m = makeModelFromAnchorTriangles(
            {
                pp::Point{0.0f, 0.0f, 0.0f},    // tail
                pp::Point{0.1f, 0.25f, 0.0f},   // wing1
                pp::Point{-0.1f, 0.25f, 0.0f},  // wing0 (closer to tail)
                pp::Point{0.0f, 1.0f, 0.0f},    // tip
            },
            {2u, 3u, 0u},
            {1u, 0u, 3u});
        const std::vector<std::uint32_t> flags0{0x08u};
        const auto anchor = pp::extractFrame0NormalAnchor(m, conv, &flags0);
        check(anchor.has_value(), "Template C extracted");
        checkOrthonormalLH(*anchor);
        check(nearPoint(anchor->right, pp::Point{0.0f, 0.0f, 1.0f}, 1e-4f), "Template C right");
        check(nearPoint(anchor->up, pp::Point{0.0f, 1.0f, 0.0f}, 1e-4f), "Template C up");
        check(nearPoint(anchor->forward, pp::Point{-1.0f, 0.0f, 0.0f}, 1e-4f), "Template C forward");
        check(nearFloat(anchor->length, 1.0f, 1e-4f), "Template C length");
    }
}

// ---------------------------------------------------------------------------
// Test 3: Arbitrary 3D Tilted & Rolled Anchor Exact Parity with 0051CCDA..0051CDB7
// ---------------------------------------------------------------------------

void testArbitraryTiltedRolledAnchorEulerParity() {
    // Work directly in YUpIdentity space to construct an exact arbitrary 3D arrow with
    // non-zero yaw, pitch, roll, length = 2.5, and non-zero origin.
    const double yaw0 = 0.63;
    const double pitch0 = -0.41;
    const double roll0 = 0.52;
    const Mat3d targetRot =
        mulMat3d(mulMat3d(stockRotZ(roll0), stockRotX(pitch0)), stockRotY(yaw0));
    auto rotRow = [&](double x, double y, double z) -> pp::Point {
        return pp::Point{
            static_cast<float>(x * targetRot[0][0] + y * targetRot[1][0] + z * targetRot[2][0]),
            static_cast<float>(x * targetRot[0][1] + y * targetRot[1][1] + z * targetRot[2][1]),
            static_cast<float>(x * targetRot[0][2] + y * targetRot[1][2] + z * targetRot[2][2]),
        };
    };

    const pp::Point origin{3.25f, -1.75f, 4.5f};
    const double spineLen = 2.5;
    auto addPt = [](pp::Point a, pp::Point b) -> pp::Point {
        return pp::Point{a.x + b.x, a.y + b.y, a.z + b.z};
    };

    // Canonical arrow in local space:
    //   tail=(0,0,0), tip=(0,0,2.5), wing0=(+0.2, 0, 0.4), wing1=(-0.2, 0, 0.4).
    // Tri0 = (tail, tip, wing0): (tip - tail) x (wing0 - tail) = (0,0,2.5) x (0.2,0,0.4) = (0, +0.5, 0) (+Y).
    const pp::Point tail = origin;
    const pp::Point tip = addPt(origin, rotRow(0.0, 0.0, spineLen));
    const pp::Point wing0 = addPt(origin, rotRow(0.2, 0.0, 0.4));
    const pp::Point wing1 = addPt(origin, rotRow(-0.2, 0.0, 0.4));

    const pp::Model m = makeModelFromAnchorTriangles({tail, tip, wing0, wing1}, {0u, 1u, 2u}, {0u, 3u, 1u});
    const std::vector<std::uint32_t> flags0{0x08u};
    const auto anchor = pp::extractFrame0NormalAnchor(m, pp::ModelAxisConvention::YUpIdentity, &flags0);
    check(anchor.has_value(), "tilted/rolled anchor extracted");
    checkOrthonormalLH(*anchor, 1e-4f);
    check(nearFloat(anchor->length, static_cast<float>(spineLen), 1e-4f), "tilted/rolled length");

    // Recompute stock 0051CCDA..0051CDB7 Euler angles and 00501C1B..00501C45 transpose directly.
    const double dx = static_cast<double>(tip.x) - static_cast<double>(tail.x);
    const double dy = static_cast<double>(tip.y) - static_cast<double>(tail.y);
    const double dz = static_cast<double>(tip.z) - static_cast<double>(tail.z);
    const pp::Point rawN = cross3(
        pp::Point{tip.x - tail.x, tip.y - tail.y, tip.z - tail.z},
        pp::Point{wing0.x - tail.x, wing0.y - tail.y, wing0.z - tail.z});
    const double nLen = std::sqrt(dot3(rawN, rawN));
    const double nx = static_cast<double>(rawN.x) / nLen;
    const double ny = static_cast<double>(rawN.y) / nLen;
    const double nz = static_cast<double>(rawN.z) / nLen;

    const double ry = -std::atan2(dx, dz);
    const double cy = std::cos(ry);
    const double sy = std::sin(ry);
    const double dzPrime = dz * cy - dx * sy;
    const double nxPrime = nx * cy + nz * sy;
    const double nzPrime = nz * cy - nx * sy;
    const double rx = -std::atan2(dy, dzPrime);
    const double nyDoublePrime = ny * std::cos(rx) + nzPrime * std::sin(rx);
    const double rz = -std::atan2(-nxPrime, nyDoublePrime);

    const Mat3d refInv = stockAnchorRotInvFromEuler(rx, ry, rz);
    check(nearFloat(static_cast<float>(det3x3(refInv)), 1.0f, 1e-6f), "stock refInv det == +1");

    check(nearFloat(anchor->right.x, static_cast<float>(refInv[0][0]), 1e-4f) &&
              nearFloat(anchor->right.y, static_cast<float>(refInv[1][0]), 1e-4f) &&
              nearFloat(anchor->right.z, static_cast<float>(refInv[2][0]), 1e-4f),
          "anchor.right matches 0051CCDA..0051CDB7 + 00501C45");
    check(nearFloat(anchor->up.x, static_cast<float>(refInv[0][1]), 1e-4f) &&
              nearFloat(anchor->up.y, static_cast<float>(refInv[1][1]), 1e-4f) &&
              nearFloat(anchor->up.z, static_cast<float>(refInv[2][1]), 1e-4f),
          "anchor.up matches 0051CCDA..0051CDB7 + 00501C45");
    check(nearFloat(anchor->forward.x, static_cast<float>(refInv[0][2]), 1e-4f) &&
              nearFloat(anchor->forward.y, static_cast<float>(refInv[1][2]), 1e-4f) &&
              nearFloat(anchor->forward.z, static_cast<float>(refInv[2][2]), 1e-4f),
          "anchor.forward matches 0051CCDA..0051CDB7 + 00501C45");

    // Verify full world matrix maps tail -> pos, tip -> pos + scale * (0,0,1), up point -> pos + scale * (0,1,0).
    pp::PlacedModelSpec p{};
    p.x = -12.0f;
    p.y = 7.5f;
    p.z = 22.0f;
    p.yawRadians = 0.0f;
    p.scale = 4.0f;
    pp::ModelTransformOptions opts{};
    opts.axisConvention = pp::ModelAxisConvention::YUpIdentity;
    opts.applyNormalAnchorTransform = true;
    const pp::Matrix world = pp::makePlacementWorldMatrix(p, opts, nullptr, &(*anchor));

    check(nearPoint(pp::transformPoint(tail, world), pp::Point{-12.0f, 7.5f, 22.0f}, 1e-3f),
          "tilted/rolled tail maps to placement origin");
    check(nearPoint(pp::transformPoint(tip, world), pp::Point{-12.0f, 7.5f, 26.0f}, 1e-3f),
          "tilted/rolled tip maps to placement origin + scale * +Z");
    const pp::Point upPt = addPt(origin, rotRow(0.0, spineLen, 0.0));
    check(nearPoint(pp::transformPoint(upPt, world), pp::Point{-12.0f, 11.5f, 22.0f}, 1e-3f),
          "tilted/rolled +up point maps to placement origin + scale * +Y");
}

// ---------------------------------------------------------------------------
// Test 4: Gap 1 Regression — flags0 & 0x08 Anchor-Group Gate (0051C5F8)
// ---------------------------------------------------------------------------

void testNormalAnchorFlags0Gate() {
    constexpr auto conv = pp::ModelAxisConvention::ZUpToYUpRemap120NegYZX;

    // Direct API test: valid 2-triangle "Normal" group gated by ssmGroupFlags0 bit 0x08.
    const pp::Model singleNormal = makeModelFromAnchorTriangles(
        {
            pp::Point{0.0f, -2.0f, 0.0f},   // tip (len = 2.0)
            pp::Point{-0.1f, -0.2f, 0.0f},  // wing0
            pp::Point{0.0f, 0.0f, 0.0f},    // tail
            pp::Point{0.1f, -0.2f, 0.0f},   // wing1
        },
        {0u, 1u, 2u},
        {2u, 3u, 0u});

    const std::vector<std::uint32_t> flagsVisibleOnly{0x02u};
    const std::vector<std::uint32_t> flagsAnchorBit{0x08u};
    const std::vector<std::uint32_t> flagsCombined{0x0Au};
    const std::vector<std::uint32_t> flagsWrongSize{0x08u, 0x08u};

    check(!pp::extractFrame0NormalAnchor(singleNormal, conv, &flagsVisibleOnly).has_value(),
          "flags0=0x02 (bit 0x08 clear) must NOT extract anchor (0051C5F8 -> 0051CDC8)");
    check(pp::extractFrame0NormalAnchor(singleNormal, conv, &flagsAnchorBit).has_value(),
          "flags0=0x08 extracts anchor");
    check(pp::extractFrame0NormalAnchor(singleNormal, conv, &flagsCombined).has_value(),
          "flags0=0x0A (bit 0x08 set) extracts anchor");
    check(pp::extractFrame0NormalAnchor(singleNormal, conv).has_value(),
          "2-arg call without ssmGroupFlags0 remains backward-compatible");
    expectThrowsRuntime(
        [&]() { (void)pp::extractFrame0NormalAnchor(singleNormal, conv, &flagsWrongSize); },
        "mismatched ssmGroupFlags0 size must throw");

    // Duplicate "Normal" group name: first match has flags0=0x02, second has flags0=0x08.
    // Stock 00517840 returns first match index, whose 0051CDC8 anchor record is identity.
    SyntheticSsmSpec dupSpec{};
    dupSpec.vertices = {
        pp::Point{0.0f, -2.0f, 0.0f},   // tip (len = 2.0)
        pp::Point{-0.1f, -0.2f, 0.0f},  // wing0
        pp::Point{0.0f, 0.0f, 0.0f},    // tail
        pp::Point{0.1f, -0.2f, 0.0f},   // wing1
    };
    dupSpec.tris = {
        SyntheticSsmTri{{0u, 1u, 2u}, 0u},
        SyntheticSsmTri{{2u, 3u, 0u}, 0u},
        SyntheticSsmTri{{0u, 1u, 2u}, 1u},
        SyntheticSsmTri{{2u, 3u, 0u}, 1u},
    };
    dupSpec.groups = {
        SyntheticSsmGroup{0x02u, 0u, "Normal", 1u, {}},
        SyntheticSsmGroup{0x08u, 0u, "Normal", 1u, {}},
    };
    const std::vector<char> dupBytes = buildSyntheticSsm(dupSpec);
    pp::Reader dupReader(dupBytes);
    const pp::Model dupNormal(dupReader);
    const std::vector<std::uint32_t> dupFlags = pp::inspectSsmGroupFlags0(dupBytes);
    check(dupFlags.size() == 2u && dupFlags[0] == 0x02u && dupFlags[1] == 0x08u,
          "duplicate Normal group flags0 decoded");
    check(!pp::extractFrame0NormalAnchor(dupNormal, conv, &dupFlags).has_value(),
          "first-match Normal group with flags0=0x02 must not fall through to second Normal group");

    // End-to-end assemblePlacedModels regression: compare identical geometry with
    // flags0=0x02 (visible non-anchor) vs flags0=0x08 (anchor).
    TempDirGuard tmp("flags0_gate");
    const fs::path modelDir = tmp.path() / "models";
    const fs::path stxDir = tmp.path() / "stx";

    auto buildTestMesh = [](std::uint32_t normalFlags0) {
        SyntheticSsmSpec spec{};
        spec.vertices = {
            // Body quad (indices 0..3)
            pp::Point{0.0f, 0.0f, 0.0f},
            pp::Point{1.0f, 0.0f, 0.0f},
            pp::Point{1.0f, 0.0f, 1.0f},
            pp::Point{0.0f, 0.0f, 1.0f},
            // 2-triangle "Normal" group with non-zero origin & length 2.0 (indices 4..7)
            pp::Point{0.0f, -3.0f, 0.0f},   // tip
            pp::Point{-0.1f, -1.2f, 0.0f},  // wing0
            pp::Point{0.0f, -1.0f, 0.0f},   // tail
            pp::Point{0.1f, -1.2f, 0.0f},   // wing1
        };
        spec.tris = {
            SyntheticSsmTri{{0u, 1u, 2u}, 0u},
            SyntheticSsmTri{{0u, 2u, 3u}, 0u},
            SyntheticSsmTri{{4u, 5u, 6u}, 1u},
            SyntheticSsmTri{{6u, 7u, 4u}, 1u},
        };
        spec.materials = {"file;mat.stx"};
        spec.groups = {
            SyntheticSsmGroup{0x02u, 0u, "body", 1u, {{0u, "NewSkin"}}},
            SyntheticSsmGroup{normalFlags0, 0u, "Normal", 1u, {{0u, "NewSkin"}}},
        };
        return buildSyntheticSsm(spec);
    };

    writeFileBytes(modelDir / "normal_visible.ssm", buildTestMesh(0x02u));
    writeFileBytes(modelDir / "normal_anchor.ssm", buildTestMesh(0x08u));
    writeFileBytes(stxDir / "mat.stx", buildSyntheticStex4x4("888"));

    const pp::SsmModelCorpus ssmCorpus = pp::scanFlatSsmFolder(modelDir);
    const pp::StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(stxDir);

    pp::PlacedModelSpec pVis{};
    pVis.model = "normal_visible.ssm";
    pVis.x = 5.0f;
    pVis.y = 6.0f;
    pVis.z = 7.0f;
    pVis.scale = 4.0f;

    pp::PlacedModelSpec pAnc = pVis;
    pAnc.model = "normal_anchor.ssm";

    pp::PlacedModelAssemblyOptions opts{};
    opts.transform.axisConvention = conv;
    opts.transform.applyNormalAnchorTransform = true;
    opts.transform.groundBaseToPlacementY = false;
    opts.groupVisibility = pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;

    const pp::PlacedModelScene scene =
        pp::assemblePlacedModels({pVis, pAnc}, ssmCorpus, stxCorpus, opts);
    check(scene.instances.size() == 2u, "two placement reports emitted");

    // Placement 0 (flags0=0x02): NO anchor transform applied, both groups visible.
    check(!scene.instances[0].appliedNormalAnchor,
          "assemblePlacedModels must NOT apply anchor when Normal group lacks flags0 bit 0x08");
    check(nearFloat(scene.instances[0].normalAnchorLength, 1.0f, 1e-6f),
          "non-anchor Normal group leaves normalAnchorLength == 1.0f");
    check(scene.instances[0].emittedBatches == 2u,
          "flags0=0x02 Normal group remains visible under SsmVisibleFlagAndFrame0GroupBytes");

    // Placement 1 (flags0=0x08): anchor transform applied (length 2.0), Normal group hidden.
    check(scene.instances[1].appliedNormalAnchor,
          "assemblePlacedModels applies anchor when Normal group has flags0 bit 0x08");
    check(nearFloat(scene.instances[1].normalAnchorLength, 2.0f, 1e-4f),
          "anchor Normal group reports spine length 2.0f");
    check(scene.instances[1].emittedBatches == 1u,
          "flags0=0x08 Normal group hidden under SsmVisibleFlagAndFrame0GroupBytes");

    // Compare emitted world matrices directly against reference makePlacementWorldMatrix.
    check(scene.batches.size() == 3u, "expected 2 unanchored batches + 1 anchored batch");
    const pp::Matrix expectedNoAnchor =
        pp::makePlacementWorldMatrix(pVis, opts.transform, nullptr, nullptr);
    const pp::Matrix& actualNoAnchor = scene.batches[0].batch.world;
    for (std::size_t r = 0u; r < 4u; ++r) {
        for (std::size_t c = 0u; c < 4u; ++c) {
            check(nearFloat(actualNoAnchor[r][c], expectedNoAnchor[r][c], 1e-5f),
                  "non-anchor world matrix matches unanchored transform");
        }
    }

    // Placement 1 batch is the last batch (index 2): verify tail=(0,-1,0)_ssm maps to (5,6,7)
    // and tip=(0,-3,0)_ssm maps to (5,6,7) + scale*(0,0,1) = (5,6,11).
    const pp::Matrix& actualAnchor = scene.batches.back().batch.world;
    check(nearPoint(pp::transformPoint(pp::Point{0.0f, -1.0f, 0.0f}, actualAnchor),
                    pp::Point{5.0f, 6.0f, 7.0f}, 1e-4f),
          "anchored tail maps to placement position");
    check(nearPoint(pp::transformPoint(pp::Point{0.0f, -3.0f, 0.0f}, actualAnchor),
                    pp::Point{5.0f, 6.0f, 11.0f}, 1e-4f),
          "anchored tip maps to placement position + scale * +Z");
}

// ---------------------------------------------------------------------------
// Test 5: Gap 2 Regression — Degenerate tri0 Normal Fallback (0051CC44..0051CC92)
//         & Vertical Spine Euler Parity (0051CCDA..0051CDB7)
// ---------------------------------------------------------------------------

void testDegenerateTri0NormalAndVerticalSpines() {
    const std::vector<std::uint32_t> flags0{0x08u};

    // 5A: Horizontal spine (fwd = +X post-remap, length = 2.0, offset tail) with collinear wing0
    //     on the spine (|rawUp| == 0). Must fall back to up0 = (0, 1, 0) instead of failing.
    {
        const pp::Model m = makeModelFromAnchorTriangles(
            {
                pp::Point{0.0f, -3.0f, 0.0f}, // tip -> remap (+3, 0, 0)
                pp::Point{0.0f, -1.5f, 0.0f}, // wing0 collinear with spine, closer to tail
                pp::Point{0.0f, -1.0f, 0.0f}, // tail -> remap (+1, 0, 0)
                pp::Point{0.2f, -1.5f, 0.0f}, // wing1
            },
            {0u, 1u, 2u},
            {2u, 3u, 0u});
        const auto anchor = pp::extractFrame0NormalAnchor(
            m, pp::ModelAxisConvention::ZUpToYUpRemap120NegYZX, &flags0);
        check(anchor.has_value(), "5A: degenerate horizontal tri0 must not return nullopt");
        checkOrthonormalLH(*anchor);
        check(nearPoint(anchor->origin, pp::Point{1.0f, 0.0f, 0.0f}, 1e-5f), "5A origin");
        check(nearPoint(anchor->right, pp::Point{0.0f, 0.0f, -1.0f}, 1e-5f), "5A right");
        check(nearPoint(anchor->up, pp::Point{0.0f, 1.0f, 0.0f}, 1e-5f), "5A fallback up");
        check(nearPoint(anchor->forward, pp::Point{1.0f, 0.0f, 0.0f}, 1e-5f), "5A forward");
        check(nearFloat(anchor->length, 2.0f, 1e-5f), "5A length == 2.0");
    }

    // 5B: Vertical +Y spine with collinear wing0 (fallback up0 = (0, 1, 0) is parallel to fwd!).
    //     Stock 0051CCDA..0051CDB7 gives ry=0, rx=-pi/2, rz=0 -> right=(1,0,0), up=(0,0,-1), fwd=(0,1,0).
    {
        const pp::Model m = makeModelFromAnchorTriangles(
            {
                pp::Point{1.0f, 2.0f, 3.0f},   // tail (YUpIdentity)
                pp::Point{1.0f, 3.5f, 3.0f},   // tip (length = 1.5 along +Y)
                pp::Point{1.0f, 2.3f, 3.0f},   // wing0 collinear on spine, closer to tail
                pp::Point{1.2f, 2.3f, 3.0f},   // wing1
            },
            {0u, 1u, 2u},
            {0u, 3u, 1u});
        const auto anchor = pp::extractFrame0NormalAnchor(
            m, pp::ModelAxisConvention::YUpIdentity, &flags0);
        check(anchor.has_value(), "5B: vertical +Y spine with collinear tri0 must not return nullopt");
        checkOrthonormalLH(*anchor);
        check(nearPoint(anchor->origin, pp::Point{1.0f, 2.0f, 3.0f}, 1e-5f), "5B origin");
        check(nearPoint(anchor->right, pp::Point{1.0f, 0.0f, 0.0f}, 1e-5f), "5B right");
        check(nearPoint(anchor->up, pp::Point{0.0f, 0.0f, -1.0f}, 1e-5f), "5B up");
        check(nearPoint(anchor->forward, pp::Point{0.0f, 1.0f, 0.0f}, 1e-5f), "5B forward");
        check(nearFloat(anchor->length, 1.5f, 1e-5f), "5B length == 1.5");
    }

    // 5C: Vertical -Y spine with collinear wing0 -> ry=0, rx=+pi/2, rz=0 -> right=(1,0,0), up=(0,0,1), fwd=(0,-1,0).
    {
        const pp::Model m = makeModelFromAnchorTriangles(
            {
                pp::Point{0.0f, 2.0f, 0.0f},  // tail
                pp::Point{0.0f, 0.0f, 0.0f},  // tip (length = 2.0 along -Y)
                pp::Point{0.0f, 1.6f, 0.0f},  // wing0 collinear on spine, closer to tail
                pp::Point{0.2f, 1.6f, 0.0f},  // wing1
            },
            {0u, 1u, 2u},
            {0u, 3u, 1u});
        const auto anchor = pp::extractFrame0NormalAnchor(
            m, pp::ModelAxisConvention::YUpIdentity, &flags0);
        check(anchor.has_value(), "5C: vertical -Y spine with collinear tri0 must not return nullopt");
        checkOrthonormalLH(*anchor);
        check(nearPoint(anchor->right, pp::Point{1.0f, 0.0f, 0.0f}, 1e-5f), "5C right");
        check(nearPoint(anchor->up, pp::Point{0.0f, 0.0f, 1.0f}, 1e-5f), "5C up");
        check(nearPoint(anchor->forward, pp::Point{0.0f, -1.0f, 0.0f}, 1e-5f), "5C forward");
        check(nearFloat(anchor->length, 2.0f, 1e-5f), "5C length == 2.0");
    }

    // 5D: Vertical +Y spine with non-degenerate tri0 normal up0 = (+1, 0, 0).
    //     tri0 = (tail=(0,0,0), tip=(0,1,0), wing0=(0,0.2,0.5)):
    //     (tip-tail) x (wing0-tail) = (0,1,0) x (0,0.2,0.5) = (+0.5, 0, 0) -> up0 = (+1, 0, 0).
    //     Stock 0051CCDA..0051CDB7 gives ry=0, rx=-pi/2, rz=+pi/2 -> right=(0,0,1), up=(1,0,0), fwd=(0,1,0).
    {
        const pp::Model m = makeModelFromAnchorTriangles(
            {
                pp::Point{0.0f, 0.0f, 0.0f},   // tail
                pp::Point{0.0f, 1.0f, 0.0f},   // tip
                pp::Point{0.0f, 0.2f, 0.5f},   // wing0
                pp::Point{0.0f, 0.2f, -0.5f},  // wing1
            },
            {0u, 1u, 2u},
            {0u, 3u, 1u});
        const auto anchor = pp::extractFrame0NormalAnchor(
            m, pp::ModelAxisConvention::YUpIdentity, &flags0);
        check(anchor.has_value(), "5D: vertical +Y spine with non-degenerate normal");
        checkOrthonormalLH(*anchor);
        check(nearPoint(anchor->right, pp::Point{0.0f, 0.0f, 1.0f}, 1e-5f), "5D right");
        check(nearPoint(anchor->up, pp::Point{1.0f, 0.0f, 0.0f}, 1e-5f), "5D up");
        check(nearPoint(anchor->forward, pp::Point{0.0f, 1.0f, 0.0f}, 1e-5f), "5D forward");
    }

    // 5E: Zero-length spine (tail == tip) must safely return nullopt (prevent 1/0 NaN/Inf).
    {
        const pp::Model m = makeModelFromAnchorTriangles(
            {
                pp::Point{1.0f, 2.0f, 3.0f},
                pp::Point{1.0f, 2.0f, 3.0f},
                pp::Point{1.5f, 2.0f, 3.0f},
                pp::Point{0.5f, 2.0f, 3.0f},
            },
            {0u, 1u, 2u},
            {0u, 3u, 1u});
        check(!pp::extractFrame0NormalAnchor(m, pp::ModelAxisConvention::YUpIdentity, &flags0).has_value(),
              "5E: zero-length spine must return nullopt");
    }
}

// ---------------------------------------------------------------------------
// Test 6: Tail/Tip Tie-Break (0051C80B), Yaw Sign Convention, Grounding Bounds
// ---------------------------------------------------------------------------

void testTieBreakYawAndGroundingComposition() {
    const std::vector<std::uint32_t> flags0{0x08u};

    // Equal distance from wing0 to both shared vertices: 0051C80B (distSq0 <= distSq1) picks shared[0] as tail.
    {
        const pp::Model m = makeModelFromAnchorTriangles(
            {
                pp::Point{0.0f, 0.0f, 0.0f},  // shared[0]
                pp::Point{0.0f, 0.0f, 2.0f},  // shared[1]
                pp::Point{1.0f, 0.0f, 1.0f},  // wing0 equidistant from shared[0] and shared[1]
                pp::Point{-1.0f, 0.0f, 1.0f}, // wing1
            },
            {0u, 1u, 2u},
            {0u, 3u, 1u});
        const auto anchor = pp::extractFrame0NormalAnchor(
            m, pp::ModelAxisConvention::YUpIdentity, &flags0);
        check(anchor.has_value(), "tie-break anchor extracted");
        check(nearPoint(anchor->origin, pp::Point{0.0f, 0.0f, 0.0f}, 1e-5f),
              "distSq0 == distSq1 selects shared[0] as tail");
        check(nearPoint(anchor->forward, pp::Point{0.0f, 0.0f, 1.0f}, 1e-5f),
              "distSq0 == distSq1 forward points shared[0] -> shared[1]");
    }

    // Verify RotY(-yaw) polarity (unchanged spawn yaw): yaw = +pi/2 maps canonical +Z -> (+1, 0, 0).
    {
        pp::SsmNormalAnchorFrame identityAnchor{};
        identityAnchor.valid = true;
        identityAnchor.origin = {0.0f, 0.0f, 0.0f};
        identityAnchor.right = {1.0f, 0.0f, 0.0f};
        identityAnchor.up = {0.0f, 1.0f, 0.0f};
        identityAnchor.forward = {0.0f, 0.0f, 1.0f};
        identityAnchor.length = 2.0f;

        pp::PlacedModelSpec p{};
        p.x = 10.0f;
        p.y = 20.0f;
        p.z = 30.0f;
        p.yawRadians = static_cast<float>(kPi * 0.5);
        p.scale = 6.0f;

        pp::ModelTransformOptions opts{};
        opts.axisConvention = pp::ModelAxisConvention::YUpIdentity;
        opts.applyNormalAnchorTransform = true;
        opts.yawSign = 1.0f;

        const pp::Matrix world = pp::makePlacementWorldMatrix(p, opts, nullptr, &identityAnchor);
        // Local (0, 0, 2) / length(2) * scale(6) = (0, 0, 6); RotY(+pi/2) -> (+6, 0, 0); + pos -> (16, 20, 30).
        check(nearPoint(pp::transformPoint(pp::Point{0.0f, 0.0f, 2.0f}, world),
                        pp::Point{16.0f, 20.0f, 30.0f}, 1e-4f),
              "yaw = +pi/2 maps +Z to +X (matches 00501C7A RotY(-yaw))");
    }

    // Verify groundBaseToPlacementY + applyNormalAnchorTransform composition.
    {
        // Anchor tail at (0, 0, 2)_ssm -> remap (0, 2, 0), body bottom at z_ssm = 1.0 -> oriented min.y = -1.0.
        const pp::Model m = makeModelFromAnchorTriangles(
            {
                pp::Point{0.0f, 0.0f, 2.0f},    // tail -> remap (0, 2, 0)
                pp::Point{0.0f, -2.0f, 2.0f},   // tip  -> remap (2, 2, 0), length = 2.0
                pp::Point{-0.1f, -0.2f, 2.0f},  // wing0
                pp::Point{0.1f, -0.2f, 2.0f},   // wing1
            },
            {1u, 2u, 0u},
            {0u, 3u, 1u},
            "Normal",
            0x08u,
            {pp::Point{0.0f, 0.0f, 1.0f}});

        constexpr auto conv = pp::ModelAxisConvention::ZUpToYUpRemap120NegYZX;
        const auto anchor = pp::extractFrame0NormalAnchor(m, conv, &flags0);
        check(anchor.has_value(), "grounding anchor extracted");
        const pp::Bounds oriented = pp::computeFrame0OrientedBounds(m, conv, &(*anchor));
        check(nearFloat(oriented.min.y, -1.0f, 1e-5f), "oriented min.y == -1.0f");

        pp::PlacedModelSpec p{};
        p.x = 0.0f;
        p.y = 15.0f;
        p.z = 0.0f;
        p.scale = 4.0f; // effectiveScale = 4 / 2 = 2.0 -> groundShiftY = +2.0
        pp::ModelTransformOptions opts{};
        opts.axisConvention = conv;
        opts.applyNormalAnchorTransform = true;
        opts.groundBaseToPlacementY = true;

        const pp::Matrix world = pp::makePlacementWorldMatrix(p, opts, &oriented, &(*anchor));
        const pp::Point lowestWorld = pp::transformPoint(pp::Point{0.0f, 0.0f, 1.0f}, world);
        check(nearFloat(lowestWorld.y, 15.0f, 1e-4f),
              "groundBaseToPlacementY places oriented min.y exactly at placement.y");
    }
}

// ---------------------------------------------------------------------------
// Test 7: D3D Frustum Plane Extraction & Conservative Zero-False-Cull Bounds
// ---------------------------------------------------------------------------

pp::Matrix makeTranslationMatrix(float tx, float ty, float tz) noexcept {
    pp::Matrix m = pp::identityMatrix();
    m[3][0] = tx;
    m[3][1] = ty;
    m[3][2] = tz;
    return m;
}

pp::PlacedModelBatch makeSyntheticPlacedQuadBatch(
    std::size_t placementIndex,
    std::uint32_t modelAssetId,
    std::uint32_t textureId,
    pp::ModelRenderPass pass,
    pp::Point worldPos,
    float halfExtent,
    bool fogEnabled,
    bool usesAdditiveBlend,
    const pp::Matrix& viewProj,
    const pp::FogParams& fog) {
    pp::PlacedModelBatch pmb{};
    pmb.placementIndex = placementIndex;
    pmb.modelAssetId = modelAssetId;
    pmb.pass = pass;
    pmb.worldOrigin = worldPos;
    pmb.materialFogEnabled = fogEnabled;
    pmb.materialLit = true;
    pmb.usesAdditiveBlend = usesAdditiveBlend;

    pp::DrawBatch& b = pmb.batch;
    b.source = pp::BatchSourceKind::Model;
    b.materialGroup = 0u;
    b.layerOrdinal = 0u;
    b.texture = pp::TextureRef{textureId, true, "tex_" + std::to_string(textureId)};
    b.world = makeTranslationMatrix(worldPos.x, worldPos.y, worldPos.z);
    b.viewProjection = viewProj;
    b.fog = fog;
    if (!fogEnabled) {
        b.fog.enabled = false;
    }
    b.state.addressU = pp::AddressMode::Wrap;
    b.state.addressV = pp::AddressMode::Wrap;
    b.state.filter = pp::FilterMode::Linear;
    if (pass == pp::ModelRenderPass::Opaque) {
        b.state.alpha = pp::AlphaMode::Opaque;
        b.state.depth = pp::DepthMode::ReadWrite;
    } else if (pass == pp::ModelRenderPass::AlphaTest) {
        b.state.alpha = pp::AlphaMode::AlphaTest;
        b.state.depth = pp::DepthMode::ReadWrite;
    } else {
        b.state.alpha = pp::AlphaMode::AlphaBlend;
        b.state.depth = pp::DepthMode::ReadOnly;
    }
    b.state.alphaReference = 0.5f;
    b.state.cull = pp::CullMode::None;
    b.state.frontCounterClockwise = false;
    b.state.colorOrder = pp::ColorChannelOrder::Rgb;
    b.state.vertexColor = pp::VertexColorMode::ModulateRgb;

    const float h = halfExtent;
    const std::uint8_t tint = static_cast<std::uint8_t>((placementIndex * 37u + 53u) & 0xFFu);
    b.vertices = {
        pp::SceneVertex{pp::Point{-h, -h, 0.f}, 0.f, 0.f, {tint, 200u, 150u}, 255u},
        pp::SceneVertex{pp::Point{ h, -h, 0.f}, 1.f, 0.f, {tint, 200u, 150u}, 255u},
        pp::SceneVertex{pp::Point{ h,  h, 0.f}, 1.f, 1.f, {tint, 200u, 150u}, 255u},
        pp::SceneVertex{pp::Point{-h,  h, 0.f}, 0.f, 1.f, {tint, 200u, 150u}, 255u},
    };
    b.indices = {0u, 1u, 2u, 0u, 2u, 3u};
    return pmb;
}

void testFrustumPlaneExtractionAndConservativeBoundsClassification() {
    pp::CameraPose pose{};
    pose.eye = pp::Point{0.f, 0.f, 0.f};
    pose.lookDirection = pp::Point{0.f, 0.f, 1.f};
    pose.up = pp::Point{0.f, 1.f, 0.f};
    pose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

    pp::PerspectiveParams persp{};
    persp.verticalFovRadians = static_cast<float>(kPi * 0.5); // 90 deg -> tan(45) = 1
    persp.aspectRatio = 1.0f;
    persp.nearPlane = 1.0f;
    persp.farPlane = 100.0f;
    persp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

    const pp::CameraMatrices mats = pp::buildCameraMatrices(pose, persp);
    const pp::FrustumPlanes frustum = pp::extractD3DFrustumPlanes(mats.viewProjection);
    for (std::size_t i = 0u; i < frustum.planes.size(); ++i) {
        check(frustum.planes[i].valid, "all 6 D3D frustum planes must be valid");
    }

    auto makeBox = [](float minX, float minY, float minZ, float maxX, float maxY, float maxZ) {
        return pp::Bounds{pp::Point{minX, minY, minZ}, pp::Point{maxX, maxY, maxZ}};
    };

    check(pp::classifyBoundsAgainstFrustum(frustum, makeBox(-2.f, -2.f, 20.f, 2.f, 2.f, 25.f)) ==
              pp::FrustumRelation::Inside,
          "interior AABB classified Inside");
    check(pp::classifyBoundsAgainstFrustum(frustum, makeBox(-2.f, -2.f, -20.f, 2.f, 2.f, -5.f)) ==
              pp::FrustumRelation::Outside,
          "behind-camera AABB classified Outside");
    check(pp::classifyBoundsAgainstFrustum(frustum, makeBox(-2.f, -2.f, 120.f, 2.f, 2.f, 140.f)) ==
              pp::FrustumRelation::Outside,
          "beyond-far AABB classified Outside");
    check(pp::classifyBoundsAgainstFrustum(frustum, makeBox(-50.f, -1.f, 10.f, -20.f, 1.f, 12.f)) ==
              pp::FrustumRelation::Outside,
          "left-of-frustum AABB classified Outside");
    check(pp::classifyBoundsAgainstFrustum(frustum, makeBox(20.f, -1.f, 10.f, 50.f, 1.f, 12.f)) ==
              pp::FrustumRelation::Outside,
          "right-of-frustum AABB classified Outside");
    check(pp::classifyBoundsAgainstFrustum(frustum, makeBox(-1.f, -50.f, 10.f, 1.f, -20.f, 12.f)) ==
              pp::FrustumRelation::Outside,
          "below-frustum AABB classified Outside");
    check(pp::classifyBoundsAgainstFrustum(frustum, makeBox(-1.f, 20.f, 10.f, 1.f, 50.f, 12.f)) ==
              pp::FrustumRelation::Outside,
          "above-frustum AABB classified Outside");

    // Boundary-straddling and frustum-enclosing AABBs must never be falsely culled.
    check(pp::classifyBoundsAgainstFrustum(frustum, makeBox(-1.f, -1.f, -5.f, 1.f, 1.f, 5.f)) ==
              pp::FrustumRelation::Intersecting,
          "near-straddling AABB must not be culled");
    check(pp::classifyBoundsAgainstFrustum(frustum, makeBox(-1.f, -1.f, 95.f, 1.f, 1.f, 105.f)) ==
              pp::FrustumRelation::Intersecting,
          "far-straddling AABB must not be culled");
    check(pp::classifyBoundsAgainstFrustum(frustum, makeBox(-12.f, -1.f, 10.f, -8.f, 1.f, 10.f)) ==
              pp::FrustumRelation::Intersecting,
          "left-straddling AABB must not be culled");
    check(pp::classifyBoundsAgainstFrustum(frustum, makeBox(-500.f, -500.f, -500.f, 500.f, 500.f, 500.f)) ==
              pp::FrustumRelation::Intersecting,
          "frustum-enclosing AABB must not be culled");

    // Fail-safe behavior on inverted or non-finite bounds.
    check(pp::classifyBoundsAgainstFrustum(frustum, makeBox(5.f, 0.f, 10.f, 2.f, 1.f, 12.f)) ==
              pp::FrustumRelation::Intersecting,
          "inverted AABB fails safe as Intersecting");
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    check(pp::classifyBoundsAgainstFrustum(frustum, makeBox(nanVal, 0.f, 10.f, 2.f, 1.f, 12.f)) ==
              pp::FrustumRelation::Intersecting,
          "NaN AABB fails safe as Intersecting");

    // Oblique yaw/pitch sweep: any AABB with any corner inside clip volume must never classify Outside.
    pp::CameraPose obliquePose{};
    obliquePose.eye = pp::Point{120.f, 45.f, 310.f};
    const double yawRad = 37.0 * kPi / 180.0;
    const double pitchRad = -18.0 * kPi / 180.0;
    obliquePose.lookDirection = pp::Point{
        static_cast<float>(std::cos(pitchRad) * std::sin(yawRad)),
        static_cast<float>(std::sin(pitchRad)),
        static_cast<float>(std::cos(pitchRad) * std::cos(yawRad)),
    };
    obliquePose.up = pp::Point{0.f, 1.f, 0.f};
    obliquePose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

    pp::PerspectiveParams obliquePersp{};
    obliquePersp.verticalFovRadians = static_cast<float>(55.0 * kPi / 180.0);
    obliquePersp.aspectRatio = 16.0f / 9.0f;
    obliquePersp.nearPlane = 2.0f;
    obliquePersp.farPlane = 250.0f;
    obliquePersp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

    const pp::CameraMatrices obliqueMats = pp::buildCameraMatrices(obliquePose, obliquePersp);
    const pp::FrustumPlanes obliqueFrustum = pp::extractD3DFrustumPlanes(obliqueMats.viewProjection);

    std::size_t insideClipBoxes = 0u;
    std::size_t culledBoxes = 0u;
    for (int ix = -4; ix <= 4; ++ix) {
        for (int iy = -2; iy <= 2; ++iy) {
            for (int iz = -4; iz <= 4; ++iz) {
                const float cx = 120.f + static_cast<float>(ix * 75);
                const float cy = 45.f + static_cast<float>(iy * 45);
                const float cz = 310.f + static_cast<float>(iz * 75);
                const pp::Bounds box = makeBox(cx - 8.f, cy - 8.f, cz - 8.f,
                                               cx + 8.f, cy + 8.f, cz + 8.f);
                bool anyCornerInClip = false;
                for (int mask = 0; mask < 8; ++mask) {
                    const pp::Point corner{
                        (mask & 1) ? box.max.x : box.min.x,
                        (mask & 2) ? box.max.y : box.min.y,
                        (mask & 4) ? box.max.z : box.min.z,
                    };
                    if (pp::isInsideClipVolume(pp::transformToClip(corner, obliqueMats.viewProjection))) {
                        anyCornerInClip = true;
                        break;
                    }
                }
                const pp::FrustumRelation rel =
                    pp::classifyBoundsAgainstFrustum(obliqueFrustum, box);
                if (anyCornerInClip) {
                    ++insideClipBoxes;
                    check(rel != pp::FrustumRelation::Outside,
                          "zero-false-cull invariant violated on oblique frustum");
                }
                if (rel == pp::FrustumRelation::Outside) {
                    ++culledBoxes;
                }
            }
        }
    }
    check(insideClipBoxes > 0u && culledBoxes > 0u,
          "oblique sweep exercises both visible and culled boxes");

    pp::Matrix nanVp = mats.viewProjection;
    nanVp[0][0] = nanVal;
    expectThrowsRuntime([&]() { (void)pp::extractD3DFrustumPlanes(nanVp); },
                        "extractD3DFrustumPlanes rejects non-finite matrix");
}

// ---------------------------------------------------------------------------
// Test 8: PlacedModelVisibilityCache Culling, Zero-Copy Reuse & Parity
// ---------------------------------------------------------------------------

void testVisibilityCacheCullingZeroCopyReuseAndFrameZeroEquivalence() {
    // Wide framing camera that contains the entire synthetic scene for exact frame-zero parity.
    pp::CameraPose widePose{};
    widePose.eye = pp::Point{500.f, 400.f, -900.f};
    widePose.lookDirection = pp::Point{0.f, -0.25f, 1.f};
    widePose.up = pp::Point{0.f, 1.f, 0.f};
    widePose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

    pp::PerspectiveParams widePersp{};
    widePersp.verticalFovRadians = static_cast<float>(90.0 * kPi / 180.0);
    widePersp.aspectRatio = 16.0f / 9.0f;
    widePersp.nearPlane = 1.0f;
    widePersp.farPlane = 3000.0f;
    widePersp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;
    const pp::CameraMatrices wideMats = pp::buildCameraMatrices(widePose, widePersp);

    pp::FogParams initFog{};
    initFog.enabled = true;
    initFog.start = 20.f;
    initFog.end = 800.f;
    initFog.color = {0.7f, 0.8f, 0.9f};

    pp::PlacedModelScene scene{};
    std::size_t nextPlacement = 0u;

    // 8x8 world grid of Opaque bark (tex 10) + AlphaTest foliage (tex 20) in [10..990] x [10..990].
    for (int gz = 0; gz < 8; ++gz) {
        for (int gx = 0; gx < 8; ++gx) {
            const pp::Point pos{10.f + static_cast<float>(gx * 140), 5.f, 10.f + static_cast<float>(gz * 140)};
            scene.batches.push_back(makeSyntheticPlacedQuadBatch(
                nextPlacement, 1u, 10u, pp::ModelRenderPass::Opaque, pos, 4.f, true, false,
                wideMats.viewProjection, initFog));
            scene.batches.push_back(makeSyntheticPlacedQuadBatch(
                nextPlacement, 1u, 20u, pp::ModelRenderPass::AlphaTest, pos, 6.f, true, false,
                wideMats.viewProjection, initFog));
            ++nextPlacement;
        }
    }

    // Large cell-straddling prop centered near (500, 5, 500) with wide extent so it straddles
    // spatial grid boundaries and remains conservatively visible whenever its AABB hits frustum.
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        nextPlacement++, 2u, 10u, pp::ModelRenderPass::Opaque, pp::Point{500.f, 5.f, 520.f}, 45.f,
        true, false, wideMats.viewProjection, initFog));

    // Unfogged (TXT-RSFog="No") Opaque batches (tex 30): 2 in front of interior cam, 2 behind.
    for (float z : std::array<float, 4>{540.f, 590.f, 350.f, 200.f}) {
        scene.batches.push_back(makeSyntheticPlacedQuadBatch(
            nextPlacement++, 3u, 30u, pp::ModelRenderPass::Opaque, pp::Point{500.f, 5.f, z}, 3.f,
            false, false, wideMats.viewProjection, initFog));
    }

    // Unmerged additive Opaque batches (tex 50): 1 in front, 1 behind interior cam.
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        nextPlacement++, 4u, 50u, pp::ModelRenderPass::Opaque, pp::Point{500.f, 5.f, 560.f}, 3.f,
        true, true, wideMats.viewProjection, initFog));
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        nextPlacement++, 4u, 50u, pp::ModelRenderPass::Opaque, pp::Point{500.f, 5.f, 300.f}, 3.f,
        true, true, wideMats.viewProjection, initFog));

    // AlphaBlend batches (tex 40): 3 in front of (500,5,500) looking +Z (at +30, +80, +50),
    // 2 behind (-40, -120), 1 beyond far (+500 -> z=1000).
    const std::array<std::pair<std::size_t, float>, 6> alphaSpecs{{
        {nextPlacement + 0u, 530.f},
        {nextPlacement + 1u, 580.f},
        {nextPlacement + 2u, 550.f},
        {nextPlacement + 3u, 460.f},
        {nextPlacement + 4u, 380.f},
        {nextPlacement + 5u, 1000.f},
    }};
    for (const auto& sp : alphaSpecs) {
        scene.batches.push_back(makeSyntheticPlacedQuadBatch(
            sp.first, 5u, 40u, pp::ModelRenderPass::AlphaBlend, pp::Point{500.f, 5.f, sp.second}, 3.f,
            true, false, wideMats.viewProjection, initFog));
    }

    // Check A: Frame-zero / all-visible equivalence against mergeStaticPlacedModelBatches.
    pp::PlacedModelScene refScene = scene;
    pp::sortPlacedModelBatchesForDraw(refScene, widePose.eye);
    const pp::PlacedModelScene mergedRef = pp::mergeStaticPlacedModelBatches(refScene);

    pp::PlacedModelVisibilityCache cache = pp::PlacedModelVisibilityCache::build(refScene);
    check(cache.hasOpaqueOrAlphaTest(), "cache reports Opaque/AlphaTest present");
    check(cache.hasAlphaBlend(), "cache reports AlphaBlend present");
    check(cache.potentialDrawBatchCount() == mergedRef.batches.size(),
          "potentialDrawBatchCount matches mergedRef batch count");

    cache.updateFrame(wideMats.viewProjection, widePose.eye, &initFog);
    std::vector<const pp::PlacedModelBatch*> wideVisible;
    cache.forEachVisibleBatch(pp::ModelPassFilter::All, [&](const pp::PlacedModelBatch& pmb) {
        wideVisible.push_back(&pmb);
    });
    check(wideVisible.size() == mergedRef.batches.size(),
          "all-visible cache emits exact same batch count as mergeStaticPlacedModelBatches");
    for (std::size_t i = 0u; i < mergedRef.batches.size(); ++i) {
        const pp::PlacedModelBatch& expected = mergedRef.batches[i];
        const pp::PlacedModelBatch& actual = *wideVisible[i];
        check(actual.pass == expected.pass, "batch pass parity");
        check(actual.batch.texture.id == expected.batch.texture.id, "batch texture parity");
        check(actual.usesAdditiveBlend == expected.usesAdditiveBlend, "batch additive flag parity");
        check(actual.batch.fog.enabled == expected.batch.fog.enabled, "batch fog.enabled parity");
        check(actual.batch.vertices.size() == expected.batch.vertices.size(), "vertex count parity");
        check(actual.batch.indices == expected.batch.indices, "exact index parity");
        for (std::size_t v = 0u; v < expected.batch.vertices.size(); ++v) {
            const pp::SceneVertex& ev = expected.batch.vertices[v];
            const pp::SceneVertex& av = actual.batch.vertices[v];
            check(floatBits(av.position.x) == floatBits(ev.position.x) &&
                      floatBits(av.position.y) == floatBits(ev.position.y) &&
                      floatBits(av.position.z) == floatBits(ev.position.z) &&
                      floatBits(av.u) == floatBits(ev.u) &&
                      floatBits(av.v) == floatBits(ev.v) &&
                      av.color == ev.color &&
                      av.alpha == ev.alpha,
                  "bit-for-bit vertex parity with mergeStaticPlacedModelBatches");
        }
        if (expected.pass == pp::ModelRenderPass::AlphaBlend) {
            check(actual.placementIndex == expected.placementIndex,
                  "AlphaBlend back-to-front ordering parity");
        }
    }

    // Check B: Interior free-fly frustum + far-clip culling.
    pp::CameraPose flyPose{};
    flyPose.eye = pp::Point{500.f, 5.f, 500.f};
    flyPose.lookDirection = pp::Point{0.f, 0.f, 1.f};
    flyPose.up = pp::Point{0.f, 1.f, 0.f};
    flyPose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

    pp::PerspectiveParams flyPersp{};
    flyPersp.verticalFovRadians = static_cast<float>(55.0 * kPi / 180.0);
    flyPersp.aspectRatio = 16.0f / 9.0f;
    flyPersp.nearPlane = 1.0f;
    flyPersp.farPlane = 220.0f;
    flyPersp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;
    const pp::CameraMatrices flyMats = pp::buildCameraMatrices(flyPose, flyPersp);

    pp::FogParams flyFog{};
    flyFog.enabled = true;
    flyFog.start = 15.f;
    flyFog.end = 210.f;
    flyFog.color = {0.4f, 0.5f, 0.6f};

    cache.updateFrame(flyMats.viewProjection, flyPose.eye, &flyFog);
    const pp::PlacedModelFrameCullStats s1 = cache.lastFrameStats();
    check(s1.spatialCellsTotal > 1u && s1.spatialCellsOutside > 0u,
          "spatial grid culls off-frustum cells");
    check(s1.culledStaticChunks > s1.visibleStaticChunks && s1.visibleStaticChunks > 0u,
          "majority of off-frustum static chunks culled while visible chunks remain");
    check(s1.visibleStaticVertices < s1.totalStaticVertices / 2u &&
              s1.visibleStaticTriangles < s1.totalStaticTriangles / 2u,
          "visible static vertex/triangle upload cut by >50%");
    check(s1.visibleUnmergedOpaqueOrAlphaTestBatches == 1u,
          "behind-camera unmerged additive batch culled");
    check(s1.visibleAlphaBlendBatches == 3u && s1.culledUnmergedBatches == 4u,
          "behind-camera and beyond-far AlphaBlend batches culled");

    // Verify AlphaBlend back-to-front ordering: z=580 (idx+1), z=550 (idx+2), z=530 (idx+0).
    std::vector<std::size_t> alphaOrder;
    cache.forEachVisibleBatch(pp::ModelPassFilter::AlphaBlendOnly, [&](const pp::PlacedModelBatch& pmb) {
        alphaOrder.push_back(pmb.placementIndex);
        check(pmb.batch.fog.enabled && nearFloat(pmb.batch.fog.end, 210.f, 1e-5f),
              "visible AlphaBlend fog updated");
    });
    check(alphaOrder.size() == 3u &&
              alphaOrder[0] == nextPlacement + 1u &&
              alphaOrder[1] == nextPlacement + 2u &&
              alphaOrder[2] == nextPlacement + 0u,
          "visible AlphaBlend batches sorted strictly back-to-front");

    // Verify fogged vs unfogged (TXT-RSFog="No") static buckets preserved independently.
    bool sawFoggedOpaque = false;
    bool sawUnfoggedOpaque = false;
    cache.forEachVisibleBatch(pp::ModelPassFilter::OpaqueAndAlphaTest, [&](const pp::PlacedModelBatch& pmb) {
        pp::validateDrawBatch(pmb.batch, true);
        if (pmb.batch.texture.id == 10u) {
            sawFoggedOpaque = true;
            check(pmb.batch.fog.enabled && nearFloat(pmb.batch.fog.end, 210.f, 1e-5f),
                  "fogged static bucket tracks per-frame fog");
        }
        if (pmb.batch.texture.id == 30u) {
            sawUnfoggedOpaque = true;
            check(!pmb.batch.fog.enabled, "TXT-RSFog=No static bucket remains unfogged");
        }
    });
    check(sawFoggedOpaque && sawUnfoggedOpaque, "both fogged and unfogged visible buckets emitted");

    // Check C: Zero redundant CPU geometry copying when visible set is unchanged across frames.
    pp::FogParams flyFog2 = flyFog;
    flyFog2.end = 195.f;
    cache.updateFrame(flyMats.viewProjection, flyPose.eye, &flyFog2);
    const pp::PlacedModelFrameCullStats s2 = cache.lastFrameStats();
    check(s2.activeStaticBuckets == s1.activeStaticBuckets && s2.activeStaticBuckets > 0u,
          "steady-state frame preserves active buckets");
    check(s2.reusedStaticBuckets == s2.activeStaticBuckets && s2.rebuiltStaticBuckets == 0u,
          "unchanged visible set reuses all active buckets");
    check(s2.copiedStaticVerticesThisFrame == 0u && s2.copiedStaticIndicesThisFrame == 0u,
          "zero per-frame CPU vertex/index copying when visible set is unchanged");
    cache.forEachVisibleBatch(pp::ModelPassFilter::OpaqueAndAlphaTest, [&](const pp::PlacedModelBatch& pmb) {
        if (pmb.batch.texture.id == 10u) {
            check(nearFloat(pmb.batch.fog.end, 195.f, 1e-5f),
                  "reused bucket still receives updated per-frame fog");
        }
        if (pmb.batch.texture.id == 30u) {
            check(!pmb.batch.fog.enabled, "reused unfogged bucket stays unfogged");
        }
    });

    // Check D: Turning 180 deg switches visible AlphaBlend set and order; looking away culls all.
    pp::CameraPose backPose = flyPose;
    backPose.lookDirection = pp::Point{0.f, 0.f, -1.f};
    const pp::CameraMatrices backMats = pp::buildCameraMatrices(backPose, flyPersp);
    cache.updateFrame(backMats.viewProjection, backPose.eye, &flyFog2);
    std::vector<std::size_t> backAlphaOrder;
    cache.forEachVisibleBatch(pp::ModelPassFilter::AlphaBlendOnly, [&](const pp::PlacedModelBatch& pmb) {
        backAlphaOrder.push_back(pmb.placementIndex);
    });
    check(backAlphaOrder.size() == 2u &&
              backAlphaOrder[0] == nextPlacement + 4u && // z=380 (dist 120)
              backAlphaOrder[1] == nextPlacement + 3u,   // z=460 (dist 40)
          "180-deg turn culls +Z AlphaBlend and sorts -Z AlphaBlend back-to-front");

    pp::CameraPose awayPose{};
    awayPose.eye = pp::Point{-500.f, 5.f, -500.f};
    awayPose.lookDirection = pp::Point{0.f, 0.f, -1.f};
    awayPose.up = pp::Point{0.f, 1.f, 0.f};
    awayPose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;
    const pp::CameraMatrices awayMats = pp::buildCameraMatrices(awayPose, flyPersp);
    cache.updateFrame(awayMats.viewProjection, awayPose.eye, &flyFog2);
    const pp::PlacedModelFrameCullStats sAway = cache.lastFrameStats();
    check(sAway.visibleStaticChunks == 0u &&
              sAway.activeStaticBuckets == 0u &&
              sAway.activeStaticDrawBatches == 0u &&
              sAway.visibleUnmergedOpaqueOrAlphaTestBatches == 0u &&
              sAway.visibleAlphaBlendBatches == 0u,
          "looking away from entire zone culls all static and unmerged batches");
    std::size_t awayCount = 0u;
    cache.forEachVisibleBatch(pp::ModelPassFilter::All, [&](const pp::PlacedModelBatch&) {
        ++awayCount;
    });
    check(awayCount == 0u, "forEachVisibleBatch yields zero batches when everything is culled");

    // Returning to flyPose cleanly restores visible geometry into reused buffers.
    cache.updateFrame(flyMats.viewProjection, flyPose.eye, &flyFog);
    check(cache.lastFrameStats().visibleStaticChunks == s1.visibleStaticChunks &&
              cache.lastFrameStats().visibleAlphaBlendBatches == 3u,
          "returning to prior pose restores exact visible chunk and AlphaBlend counts");
}

// ---------------------------------------------------------------------------
// Test 9: Visibility Cache Overflow Splitting, Empty Scene & Validation
// ---------------------------------------------------------------------------

void testVisibilityCacheOverflowSplittingAndValidation() {
    pp::CameraPose pose{};
    pose.eye = pp::Point{0.f, 0.f, 0.f};
    pose.lookDirection = pp::Point{0.f, 0.f, 1.f};
    pose.up = pp::Point{0.f, 1.f, 0.f};
    pose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

    pp::PerspectiveParams persp{};
    persp.verticalFovRadians = static_cast<float>(60.0 * kPi / 180.0);
    persp.aspectRatio = 16.0f / 9.0f;
    persp.nearPlane = 1.0f;
    persp.farPlane = 200.0f;
    persp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;
    const pp::CameraMatrices mats = pp::buildCameraMatrices(pose, persp);

    pp::FogParams fog{};
    fog.enabled = true;
    fog.start = 10.f;
    fog.end = 150.f;
    fog.color = {0.5f, 0.5f, 0.5f};

    // 4 visible quads (4 verts each = 16 total) with maxVerticesPerBatch = 10 -> 2 split draw batches.
    pp::PlacedModelScene splitScene{};
    for (std::size_t i = 0u; i < 4u; ++i) {
        splitScene.batches.push_back(makeSyntheticPlacedQuadBatch(
            i, 1u, 7u, pp::ModelRenderPass::Opaque,
            pp::Point{static_cast<float>(i) * 2.f - 3.f, 0.f, 30.f},
            0.5f, true, false, mats.viewProjection, fog));
    }

    pp::PlacedModelVisibilityCache splitCache =
        pp::PlacedModelVisibilityCache::build(splitScene, 10u);
    splitCache.updateFrame(mats.viewProjection, pose.eye, &fog);
    const pp::PlacedModelFrameCullStats st1 = splitCache.lastFrameStats();
    check(st1.activeStaticBuckets == 1u && st1.activeStaticDrawBatches == 2u,
          "overflowing bucket splits into 2 active draw batches");
    std::vector<std::size_t> splitVertCounts;
    splitCache.forEachVisibleBatch(pp::ModelPassFilter::OpaqueOnly, [&](const pp::PlacedModelBatch& pmb) {
        pp::validateDrawBatch(pmb.batch, true);
        splitVertCounts.push_back(pmb.batch.vertices.size());
    });
    check(splitVertCounts.size() == 2u && splitVertCounts[0] == 8u && splitVertCounts[1] == 8u,
          "split batches pack 8+8 vertices within maxVerticesPerBatch=10");

    // Second frame with same visible set must reuse both split batches with zero copying.
    splitCache.updateFrame(mats.viewProjection, pose.eye, &fog);
    const pp::PlacedModelFrameCullStats st2 = splitCache.lastFrameStats();
    check(st2.activeStaticDrawBatches == 2u &&
              st2.reusedStaticBuckets == 1u &&
              st2.copiedStaticVerticesThisFrame == 0u &&
              st2.copiedStaticIndicesThisFrame == 0u,
          "split bucket reuses both draw batches with zero CPU copying");

    // Empty scene builds and updates cleanly.
    const pp::PlacedModelScene emptyScene{};
    pp::PlacedModelVisibilityCache emptyCache = pp::PlacedModelVisibilityCache::build(emptyScene);
    check(emptyCache.empty() && !emptyCache.hasOpaqueOrAlphaTest() && !emptyCache.hasAlphaBlend(),
          "empty scene produces empty cache");
    emptyCache.updateFrame(mats.viewProjection, pose.eye, &fog);
    check(emptyCache.lastFrameStats().activeStaticDrawBatches == 0u,
          "empty scene updateFrame produces zero draw batches");

    // Invalid argument rejection.
    expectThrowsRuntime([&]() { (void)pp::PlacedModelVisibilityCache::build(splitScene, 2u); },
                        "build rejects maxVerticesPerBatch < 3");
    const float nanVal = std::numeric_limits<float>::quiet_NaN();
    pp::Matrix badVp = mats.viewProjection;
    badVp[3][3] = nanVal;
    expectThrowsRuntime([&]() { splitCache.updateFrame(badVp, pose.eye, &fog); },
                        "updateFrame rejects non-finite viewProjection");
    expectThrowsRuntime([&]() { splitCache.updateFrame(mats.viewProjection, pp::Point{nanVal, 0.f, 0.f}, &fog); },
                        "updateFrame rejects non-finite cameraEye");
    pp::FogParams badFog = fog;
    badFog.end = badFog.start;
    expectThrowsRuntime([&]() { splitCache.updateFrame(mats.viewProjection, pose.eye, &badFog); },
                        "updateFrame rejects invalid FogParams");
    expectThrowsRuntime(
        [&]() {
            splitCache.forEachVisibleBatch(
                static_cast<pp::ModelPassFilter>(99u),
                [](const pp::PlacedModelBatch&) {});
        },
        "forEachVisibleBatch rejects invalid ModelPassFilter");
}

// ---------------------------------------------------------------------------
// Test 10: Visibility Cache Regressions — Fog State Reuse, Non-Finite
//          Transformed Vertices, and Deterministic Pass/Alpha Ordering
// ---------------------------------------------------------------------------

void testVisibilityCacheFogReuseNonFiniteVerticesAndOrder() {
    pp::CameraPose pose{};
    pose.eye = pp::Point{0.f, 0.f, 0.f};
    pose.lookDirection = pp::Point{0.f, 0.f, 1.f};
    pose.up = pp::Point{0.f, 1.f, 0.f};
    pose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

    pp::PerspectiveParams persp{};
    persp.verticalFovRadians = static_cast<float>(60.0 * kPi / 180.0);
    persp.aspectRatio = 16.0f / 9.0f;
    persp.nearPlane = 1.0f;
    persp.farPlane = 300.0f;
    persp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;
    const pp::CameraMatrices mats = pp::buildCameraMatrices(pose, persp);

    const pp::FogParams initFog{true, 20.f, 800.f, {0.7f, 0.8f, 0.9f}};
    const pp::FogParams overrideFog{true, 10.f, 120.f, {0.2f, 0.3f, 0.4f}};
    const pp::FogParams noFog{false, 0.f, 1.f, {0.f, 0.f, 0.f}};

    // 10A: frameFog == nullptr restores build-time initial fog on reused static buckets,
    //      newly split static slots, and unmerged Opaque/AlphaTest/AlphaBlend batches.
    {
        pp::PlacedModelScene scene{};
        // 4 fogged Opaque quads at z=40 (with maxVerticesPerBatch=10 -> 1 or 2 split slots).
        for (std::size_t i = 0u; i < 4u; ++i) {
            scene.batches.push_back(makeSyntheticPlacedQuadBatch(
                i, 1u, 10u, pp::ModelRenderPass::Opaque,
                pp::Point{static_cast<float>(i) * 4.f - 6.f, 0.f, 40.f},
                0.5f, true, false, mats.viewProjection, initFog));
        }
        // Unfogged static Opaque (TXT-RSFog="No").
        scene.batches.push_back(makeSyntheticPlacedQuadBatch(
            10u, 2u, 11u, pp::ModelRenderPass::Opaque,
            pp::Point{0.f, 0.f, 45.f}, 0.5f, false, false, mats.viewProjection, initFog));
        // Unmerged fogged Opaque (additive).
        scene.batches.push_back(makeSyntheticPlacedQuadBatch(
            11u, 3u, 12u, pp::ModelRenderPass::Opaque,
            pp::Point{0.f, 0.f, 50.f}, 0.5f, true, true, mats.viewProjection, initFog));
        // Unmerged fogged AlphaTest (non-affine world row).
        pp::PlacedModelBatch unmergedAt = makeSyntheticPlacedQuadBatch(
            12u, 4u, 13u, pp::ModelRenderPass::AlphaTest,
            pp::Point{0.f, 0.f, 55.f}, 0.5f, true, false, mats.viewProjection, initFog);
        unmergedAt.batch.world[3][3] = 2.0f;
        scene.batches.push_back(std::move(unmergedAt));
        // Unmerged fogged & unfogged AlphaBlend.
        scene.batches.push_back(makeSyntheticPlacedQuadBatch(
            13u, 5u, 14u, pp::ModelRenderPass::AlphaBlend,
            pp::Point{0.f, 0.f, 60.f}, 0.5f, true, false, mats.viewProjection, initFog));
        scene.batches.push_back(makeSyntheticPlacedQuadBatch(
            14u, 6u, 15u, pp::ModelRenderPass::AlphaBlend,
            pp::Point{0.f, 0.f, 65.f}, 0.5f, false, false, mats.viewProjection, initFog));

        pp::PlacedModelVisibilityCache cache =
            pp::PlacedModelVisibilityCache::build(scene, 10u);

        auto verifyFogEnd = [&](bool expectFoggedEnabled, float expectedEnd, const char* label) {
            std::size_t seen = 0u;
            cache.forEachVisibleBatch(pp::ModelPassFilter::All, [&](const pp::PlacedModelBatch& pmb) {
                ++seen;
                if (pmb.batch.texture.id == 11u || pmb.batch.texture.id == 15u) {
                    check(!pmb.batch.fog.enabled, label);
                } else {
                    check(pmb.batch.fog.enabled == expectFoggedEnabled, label);
                    if (expectFoggedEnabled) {
                        check(nearFloat(pmb.batch.fog.end, expectedEnd, 1e-5f), label);
                    }
                }
            });
            check(seen == 7u, label); // 2 split static tex10 + 1 static tex11 + 4 unmerged
        };

        // Frame 1: apply overrideFog.
        cache.updateFrame(mats.viewProjection, pose.eye, &overrideFog);
        verifyFogEnd(true, 120.f, "10A Frame 1 applies overrideFog");

        // Frame 2: same visible set with frameFog == nullptr must reuse static geometry
        //          with zero copying AND restore build-time initFog (no stale overrideFog).
        cache.updateFrame(mats.viewProjection, pose.eye, nullptr);
        const pp::PlacedModelFrameCullStats stReuse = cache.lastFrameStats();
        check(stReuse.reusedStaticBuckets == 2u && stReuse.rebuiltStaticBuckets == 0u &&
                  stReuse.copiedStaticVerticesThisFrame == 0u &&
                  stReuse.copiedStaticIndicesThisFrame == 0u,
              "10A Frame 2 reuses static buckets with zero CPU copy");
        verifyFogEnd(true, 800.f, "10A Frame 2 nullptr restores build-time initFog");

        // Frame 3: disable fog via &noFog, then Frame 4: nullptr restores initFog again.
        cache.updateFrame(mats.viewProjection, pose.eye, &noFog);
        verifyFogEnd(false, 0.f, "10A Frame 3 &noFog disables fog on fog-eligible batches");
        cache.updateFrame(mats.viewProjection, pose.eye, nullptr);
        verifyFogEnd(true, 800.f, "10A Frame 4 nullptr restores initFog after &noFog");

        // Frame 5 -> Frame 6: narrow frustum leaves only 1 split slot active under overrideFog,
        // then wide frustum re-expands to 2 split slots under nullptr -> BOTH slots restore initFog.
        pp::CameraPose narrowPose = pose;
        narrowPose.eye = pp::Point{-6.f, 0.f, 38.f};
        const pp::CameraMatrices narrowMats = pp::buildCameraMatrices(narrowPose, persp);
        cache.updateFrame(narrowMats.viewProjection, narrowPose.eye, &overrideFog);
        cache.updateFrame(mats.viewProjection, pose.eye, nullptr);
        verifyFogEnd(true, 800.f, "10A Frame 6 split-slot expansion restores initFog on all slots");
    }

    // 10B: Scene built with fog initially disabled (initFog.enabled == false) still preserves
    //      materialFogEnabled separation in StaticBatchMergeKey and responds to frameFog.
    {
        pp::PlacedModelScene scene{};
        // Same texture & DrawState, both built with noFog, differing only in materialFogEnabled.
        pp::PlacedModelBatch fogEligibleStatic = makeSyntheticPlacedQuadBatch(
            0u, 1u, 77u, pp::ModelRenderPass::Opaque,
            pp::Point{-2.f, 0.f, 40.f}, 0.5f, true, false, mats.viewProjection, noFog);
        pp::PlacedModelBatch unfoggedStatic = makeSyntheticPlacedQuadBatch(
            1u, 1u, 77u, pp::ModelRenderPass::Opaque,
            pp::Point{2.f, 0.f, 40.f}, 0.5f, false, false, mats.viewProjection, noFog);
        pp::PlacedModelBatch fogEligibleAlpha = makeSyntheticPlacedQuadBatch(
            2u, 2u, 78u, pp::ModelRenderPass::AlphaBlend,
            pp::Point{-2.f, 0.f, 50.f}, 0.5f, true, false, mats.viewProjection, noFog);
        pp::PlacedModelBatch unfoggedAlpha = makeSyntheticPlacedQuadBatch(
            3u, 3u, 79u, pp::ModelRenderPass::AlphaBlend,
            pp::Point{2.f, 0.f, 50.f}, 0.5f, false, false, mats.viewProjection, noFog);

        scene.batches = {fogEligibleStatic, unfoggedStatic, fogEligibleAlpha, unfoggedAlpha};

        pp::PlacedModelVisibilityCache cache = pp::PlacedModelVisibilityCache::build(scene);
        check(cache.staticBucketCount() == 2u,
              "10B StaticBatchMergeKey keeps materialFogEnabled true/false in separate buckets");

        cache.updateFrame(mats.viewProjection, pose.eye, &overrideFog);
        std::size_t foggedSeen = 0u;
        std::size_t unfoggedSeen = 0u;
        cache.forEachVisibleBatch(pp::ModelPassFilter::All, [&](const pp::PlacedModelBatch& pmb) {
            if (pmb.materialFogEnabled) {
                ++foggedSeen;
                check(pmb.batch.fog.enabled && nearFloat(pmb.batch.fog.end, 120.f, 1e-5f),
                      "10B materialFogEnabled=true receives frameFog even when built with noFog");
            } else {
                ++unfoggedSeen;
                check(!pmb.batch.fog.enabled,
                      "10B materialFogEnabled=false remains unfogged under frameFog");
            }
        });
        check(foggedSeen == 2u && unfoggedSeen == 2u, "10B both fogged and unfogged batches seen");

        cache.updateFrame(mats.viewProjection, pose.eye, nullptr);
        cache.forEachVisibleBatch(pp::ModelPassFilter::All, [&](const pp::PlacedModelBatch& pmb) {
            check(!pmb.batch.fog.enabled,
                  "10B nullptr restores initial disabled fog after active frameFog");
        });
    }

    // 10C: Non-finite transformed vertices (valid finite local vertices + valid finite affine
    //      world matrix whose product overflows float32) fall back cleanly to unmerged without
    //      poisoning static buckets, spatial cells, or validateDrawBatch.
    {
        pp::PlacedModelScene scene{};
        std::size_t nextIdx = 0u;
        // 20 valid finite static Opaque chunks spread across Z so spatial grid (>16 chunks) is active.
        for (int i = 0; i < 20; ++i) {
            const float z = (i < 10) ? (30.f + static_cast<float>(i) * 5.f)
                                     : (-120.f - static_cast<float>(i) * 10.f);
            const float x = static_cast<float>((i % 5) - 2) * 8.f;
            scene.batches.push_back(makeSyntheticPlacedQuadBatch(
                nextIdx++, 1u, 10u, pp::ModelRenderPass::Opaque,
                pp::Point{x, 0.f, z}, 1.f, true, false, mats.viewProjection, initFog));
        }

        // Overflowing Opaque batch sharing tex 10 (same key as valid static chunks!).
        pp::PlacedModelBatch overflowOpaque = makeSyntheticPlacedQuadBatch(
            nextIdx++, 2u, 10u, pp::ModelRenderPass::Opaque,
            pp::Point{0.f, 0.f, 40.f}, 1.f, true, false, mats.viewProjection, initFog);
        overflowOpaque.batch.vertices[0].position = pp::Point{1e30f, 0.f, 0.f};
        overflowOpaque.batch.world = pp::identityMatrix();
        overflowOpaque.batch.world[0][0] = 1e20f; // 1e30 * 1e20 -> +inf (still finite & affine!)
        pp::validateDrawBatch(overflowOpaque.batch, true);
        scene.batches.push_back(overflowOpaque);

        // Overflowing AlphaTest batch as sole batch for tex 20 (must not leave an empty static bucket).
        pp::PlacedModelBatch overflowAlphaTest = makeSyntheticPlacedQuadBatch(
            nextIdx++, 3u, 20u, pp::ModelRenderPass::AlphaTest,
            pp::Point{0.f, 0.f, 45.f}, 1.f, true, false, mats.viewProjection, initFog);
        overflowAlphaTest.batch.vertices[1].position = pp::Point{1e30f, -1e30f, 0.f};
        overflowAlphaTest.batch.world = pp::identityMatrix();
        overflowAlphaTest.batch.world[0][0] = 1e20f;
        overflowAlphaTest.batch.world[1][0] = 1e20f; // (+inf) + (-inf) -> NaN!
        pp::validateDrawBatch(overflowAlphaTest.batch, true);
        scene.batches.push_back(overflowAlphaTest);

        // mergeStaticPlacedModelBatches must also fall back cleanly and validate every batch.
        const pp::PlacedModelScene merged = pp::mergeStaticPlacedModelBatches(scene);
        check(merged.batches.size() == 3u,
              "10C mergeStaticPlacedModelBatches emits 1 merged tex10 + 2 unmerged overflow fallbacks");

        pp::PlacedModelVisibilityCache cache = pp::PlacedModelVisibilityCache::build(scene);
        check(cache.staticBucketCount() == 1u && cache.unmergedBatchCount() == 2u,
              "10C overflowing batches fall back to unmerged without leaving empty static buckets");

        cache.updateFrame(mats.viewProjection, pose.eye, &overrideFog);
        const pp::PlacedModelFrameCullStats st = cache.lastFrameStats();
        check(st.spatialCellsTotal > 1u && st.visibleStaticChunks == 10u && st.culledStaticChunks == 10u,
              "10C spatial grid remains clean and culls off-frustum finite static chunks");
        check(st.visibleUnmergedOpaqueOrAlphaTestBatches == 2u && st.culledUnmergedBatches == 0u,
              "10C overflowing fallback batches stay conservatively uncullable");

        using PassTex = std::pair<pp::ModelRenderPass, std::uint32_t>;
        std::vector<PassTex> emitted;
        cache.forEachVisibleBatch(pp::ModelPassFilter::All, [&](const pp::PlacedModelBatch& pmb) {
            pp::validateDrawBatch(pmb.batch, true);
            emitted.emplace_back(pmb.pass, pmb.batch.texture.id);
        });
        check(emitted.size() == 3u &&
                  emitted[0] == PassTex{pp::ModelRenderPass::Opaque, 10u} &&
                  emitted[1] == PassTex{pp::ModelRenderPass::Opaque, 10u} &&
                  emitted[2] == PassTex{pp::ModelRenderPass::AlphaTest, 20u},
              "10C valid merged Opaque -> unmerged overflow Opaque -> unmerged overflow AlphaTest");

        // Looking completely away culls all 20 finite static chunks while keeping uncullable fallbacks valid.
        pp::CameraPose awayPose = pose;
        awayPose.eye = pp::Point{0.f, 0.f, -500.f};
        awayPose.lookDirection = pp::Point{0.f, 0.f, -1.f};
        const pp::CameraMatrices awayMats = pp::buildCameraMatrices(awayPose, persp);
        cache.updateFrame(awayMats.viewProjection, awayPose.eye, &overrideFog);
        check(cache.lastFrameStats().visibleStaticChunks == 0u &&
                  cache.lastFrameStats().visibleUnmergedOpaqueOrAlphaTestBatches == 2u,
              "10C away view culls all finite chunks while retaining uncullable overflow fallbacks");
    }

    // 10D: Strict deterministic pass order across unsorted input scenes, filter partitioning
    //      consistency, early-stop termination, and non-finite AlphaBlend worldOrigin stability.
    {
        const float nanVal = std::numeric_limits<float>::quiet_NaN();
        pp::PlacedModelScene unsorted{};

        // Intentionally scramble order: AlphaBlend (near, NaN, tie1, far, tie2),
        // unmerged AlphaTest, static AlphaTest (25 then 21), unmerged Opaque, static Opaque (15 then 11).
        unsorted.batches.push_back(makeSyntheticPlacedQuadBatch(
            200u, 1u, 40u, pp::ModelRenderPass::AlphaBlend,
            pp::Point{0.f, 0.f, 30.f}, 0.5f, true, false, mats.viewProjection, initFog));
        pp::PlacedModelBatch nanAlpha = makeSyntheticPlacedQuadBatch(
            201u, 1u, 41u, pp::ModelRenderPass::AlphaBlend,
            pp::Point{0.f, 0.f, 40.f}, 0.5f, true, false, mats.viewProjection, initFog);
        nanAlpha.worldOrigin.x = nanVal;
        unsorted.batches.push_back(nanAlpha);
        unsorted.batches.push_back(makeSyntheticPlacedQuadBatch(
            202u, 1u, 42u, pp::ModelRenderPass::AlphaBlend,
            pp::Point{-1.f, 0.f, 60.f}, 0.5f, true, false, mats.viewProjection, initFog));
        unsorted.batches.push_back(makeSyntheticPlacedQuadBatch(
            203u, 1u, 43u, pp::ModelRenderPass::AlphaBlend,
            pp::Point{0.f, 0.f, 90.f}, 0.5f, true, false, mats.viewProjection, initFog));
        unsorted.batches.push_back(makeSyntheticPlacedQuadBatch(
            204u, 1u, 44u, pp::ModelRenderPass::AlphaBlend,
            pp::Point{1.f, 0.f, 60.f}, 0.5f, true, false, mats.viewProjection, initFog));

        pp::PlacedModelBatch unmergedAt = makeSyntheticPlacedQuadBatch(
            150u, 2u, 22u, pp::ModelRenderPass::AlphaTest,
            pp::Point{0.f, 0.f, 35.f}, 0.5f, true, false, mats.viewProjection, initFog);
        unmergedAt.batch.world[3][3] = 2.0f;
        unsorted.batches.push_back(unmergedAt);

        unsorted.batches.push_back(makeSyntheticPlacedQuadBatch(
            151u, 2u, 25u, pp::ModelRenderPass::AlphaTest,
            pp::Point{0.f, 0.f, 35.f}, 0.5f, true, false, mats.viewProjection, initFog));
        unsorted.batches.push_back(makeSyntheticPlacedQuadBatch(
            152u, 2u, 21u, pp::ModelRenderPass::AlphaTest,
            pp::Point{0.f, 0.f, 35.f}, 0.5f, true, false, mats.viewProjection, initFog));

        pp::PlacedModelBatch unmergedOp = makeSyntheticPlacedQuadBatch(
            100u, 3u, 12u, pp::ModelRenderPass::Opaque,
            pp::Point{0.f, 0.f, 35.f}, 0.5f, true, false, mats.viewProjection, initFog);
        unmergedOp.batch.world[3][3] = 2.0f;
        unsorted.batches.push_back(unmergedOp);

        unsorted.batches.push_back(makeSyntheticPlacedQuadBatch(
            101u, 3u, 15u, pp::ModelRenderPass::Opaque,
            pp::Point{0.f, 0.f, 35.f}, 0.5f, true, false, mats.viewProjection, initFog));
        unsorted.batches.push_back(makeSyntheticPlacedQuadBatch(
            102u, 3u, 11u, pp::ModelRenderPass::Opaque,
            pp::Point{0.f, 0.f, 35.f}, 0.5f, true, false, mats.viewProjection, initFog));

        pp::PlacedModelVisibilityCache cache = pp::PlacedModelVisibilityCache::build(unsorted);
        cache.updateFrame(mats.viewProjection, pose.eye, &initFog);

        using Tag = std::pair<pp::ModelRenderPass, std::uint32_t>;
        auto collect = [&](pp::ModelPassFilter filter) {
            std::vector<Tag> out;
            cache.forEachVisibleBatch(filter, [&](const pp::PlacedModelBatch& pmb) {
                out.emplace_back(pmb.pass, pmb.batch.texture.id);
            });
            return out;
        };

        const std::vector<Tag> allOrder = collect(pp::ModelPassFilter::All);
        const std::vector<Tag> expectedAll = {
            {pp::ModelRenderPass::Opaque, 11u},
            {pp::ModelRenderPass::Opaque, 15u},
            {pp::ModelRenderPass::Opaque, 12u},
            {pp::ModelRenderPass::AlphaTest, 21u},
            {pp::ModelRenderPass::AlphaTest, 25u},
            {pp::ModelRenderPass::AlphaTest, 22u},
            {pp::ModelRenderPass::AlphaBlend, 43u}, // z=90 (farthest)
            {pp::ModelRenderPass::AlphaBlend, 42u}, // z=60 tie-1 (input order preserved)
            {pp::ModelRenderPass::AlphaBlend, 44u}, // z=60 tie-2
            {pp::ModelRenderPass::AlphaBlend, 40u}, // z=30 (nearest finite)
            {pp::ModelRenderPass::AlphaBlend, 41u}, // NaN worldOrigin deterministically at tail
        };
        check(allOrder == expectedAll,
              "10D All filter enforces Opaque -> AlphaTest -> back-to-front AlphaBlend order");

        std::vector<Tag> splitPassOrder = collect(pp::ModelPassFilter::OpaqueOnly);
        const std::vector<Tag> alphaTestOrder = collect(pp::ModelPassFilter::AlphaTestOnly);
        const std::vector<Tag> alphaBlendOrder = collect(pp::ModelPassFilter::AlphaBlendOnly);
        splitPassOrder.insert(splitPassOrder.end(), alphaTestOrder.begin(), alphaTestOrder.end());
        check(splitPassOrder == collect(pp::ModelPassFilter::OpaqueAndAlphaTest),
              "10D OpaqueOnly + AlphaTestOnly matches OpaqueAndAlphaTest exactly");
        splitPassOrder.insert(splitPassOrder.end(), alphaBlendOrder.begin(), alphaBlendOrder.end());
        check(splitPassOrder == allOrder,
              "10D OpaqueOnly + AlphaTestOnly + AlphaBlendOnly matches All exactly");

        // Verify forEachVisibleBatchWhile early-stop works at every phase boundary.
        for (std::size_t limit = 1u; limit <= expectedAll.size(); ++limit) {
            std::vector<Tag> prefix;
            cache.forEachVisibleBatchWhile(pp::ModelPassFilter::All, [&](const pp::PlacedModelBatch& pmb) {
                prefix.emplace_back(pmb.pass, pmb.batch.texture.id);
                return prefix.size() < limit;
            });
            check(prefix.size() == limit, "10D forEachVisibleBatchWhile honors early stop");
            for (std::size_t k = 0u; k < limit; ++k) {
                check(prefix[k] == expectedAll[k], "10D early-stop prefix matches full order");
            }
        }

        // Verify mergeStaticPlacedModelBatches emits the exact same pass order for Opaque/AlphaTest.
        const pp::PlacedModelScene mergedUnsorted = pp::mergeStaticPlacedModelBatches(unsorted);
        check(mergedUnsorted.batches.size() == expectedAll.size(),
              "10D mergeStaticPlacedModelBatches emits same total batch count");
        for (std::size_t i = 0u; i < 6u; ++i) {
            check(mergedUnsorted.batches[i].pass == expectedAll[i].first &&
                      mergedUnsorted.batches[i].batch.texture.id == expectedAll[i].second,
                  "10D mergeStaticPlacedModelBatches Opaque/AlphaTest order matches visibility cache");
        }
        for (std::size_t i = 6u; i < mergedUnsorted.batches.size(); ++i) {
            check(mergedUnsorted.batches[i].pass == pp::ModelRenderPass::AlphaBlend,
                  "10D mergeStaticPlacedModelBatches keeps all AlphaBlend batches at tail");
        }
    }
}

// ---------------------------------------------------------------------------
// Test 11: Visibility Cache Hidden-Bucket Compaction Reuse & Subset Rebuild
// ---------------------------------------------------------------------------

void testVisibilityCacheHiddenBucketReuseAndSubsetRebuild() {
    struct CamView {
        pp::CameraPose pose{};
        pp::CameraMatrices mats{};
    };
    auto makeCam = [](pp::Point eye, pp::Point lookDir, float farPlane) -> CamView {
        CamView out{};
        out.pose.eye = eye;
        out.pose.lookDirection = lookDir;
        out.pose.up = pp::Point{0.f, 1.f, 0.f};
        out.pose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

        pp::PerspectiveParams persp{};
        persp.verticalFovRadians = static_cast<float>(60.0 * kPi / 180.0);
        persp.aspectRatio = 16.0f / 9.0f;
        persp.nearPlane = 1.0f;
        persp.farPlane = farPlane;
        persp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;
        out.mats = pp::buildCameraMatrices(out.pose, persp);
        return out;
    };

    constexpr std::size_t kMaxVerts = 10u;

    const CamView visibleCam = makeCam(pp::Point{0.f, 0.f, 0.f}, pp::Point{0.f, 0.f, 1.f}, 200.f);
    const CamView awayCam1 = makeCam(pp::Point{0.f, 0.f, -50.f}, pp::Point{0.f, 0.f, -1.f}, 200.f);
    const CamView awayCam2 = makeCam(pp::Point{15.f, 0.f, -60.f}, pp::Point{0.f, 0.f, -1.f}, 200.f);
    const CamView returnCam = makeCam(pp::Point{0.5f, 0.25f, -2.f}, pp::Point{0.f, 0.f, 1.f}, 200.f);
    const CamView subsetCam = makeCam(pp::Point{0.f, 0.f, 0.f}, pp::Point{0.f, 0.f, 1.f}, 50.f);
    const CamView mixedCam = makeCam(pp::Point{0.f, 0.f, 0.f}, pp::Point{0.f, 0.f, 1.f}, 80.f);

    const pp::FogParams initFog{true, 10.f, 190.f, {0.6f, 0.7f, 0.8f}};
    const pp::FogParams hiddenFog{true, 5.f, 95.f, {0.1f, 0.2f, 0.3f}};
    const pp::FogParams returnFog{true, 12.f, 175.f, {0.3f, 0.4f, 0.5f}};
    const pp::FogParams subsetFog{true, 8.f, 45.f, {0.2f, 0.5f, 0.6f}};

    // Bucket 0 (Opaque, tex 10, fogged): 4 quads (16 verts -> 2 split draw batches under kMaxVerts=10).
    // Bucket 1 (AlphaTest, tex 20, unfogged): 2 quads (8 verts -> 1 draw batch).
    pp::PlacedModelScene scene{};
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        0u, 1u, 10u, pp::ModelRenderPass::Opaque, pp::Point{-4.f, 0.f, 40.f}, 0.5f, true, false,
        visibleCam.mats.viewProjection, initFog));
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        1u, 1u, 10u, pp::ModelRenderPass::Opaque, pp::Point{4.f, 0.f, 40.f}, 0.5f, true, false,
        visibleCam.mats.viewProjection, initFog));
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        2u, 1u, 10u, pp::ModelRenderPass::Opaque, pp::Point{-4.f, 0.f, 120.f}, 0.5f, true, false,
        visibleCam.mats.viewProjection, initFog));
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        3u, 1u, 10u, pp::ModelRenderPass::Opaque, pp::Point{4.f, 0.f, 120.f}, 0.5f, true, false,
        visibleCam.mats.viewProjection, initFog));
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        4u, 2u, 20u, pp::ModelRenderPass::AlphaTest, pp::Point{-2.f, 2.f, 42.f}, 0.5f, false, false,
        visibleCam.mats.viewProjection, initFog));
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        5u, 2u, 20u, pp::ModelRenderPass::AlphaTest, pp::Point{2.f, 2.f, 60.f}, 0.5f, false, false,
        visibleCam.mats.viewProjection, initFog));

    pp::PlacedModelVisibilityCache cache =
        pp::PlacedModelVisibilityCache::build(scene, kMaxVerts);
    check(cache.staticBucketCount() == 2u && cache.unmergedBatchCount() == 0u,
          "11: scene builds into 2 static buckets and 0 unmerged batches");

    auto snapshotVisibleBatches = [&]() {
        std::vector<pp::PlacedModelBatch> out;
        cache.forEachVisibleBatch(pp::ModelPassFilter::All, [&](const pp::PlacedModelBatch& pmb) {
            pp::validateDrawBatch(pmb.batch, true);
            out.push_back(pmb);
        });
        return out;
    };

    auto checkExactBatchGeometry = [&](const std::vector<pp::PlacedModelBatch>& actual,
                                       const std::vector<pp::PlacedModelBatch>& expected,
                                       const pp::Matrix& expectedVp,
                                       const pp::FogParams& expectedFog,
                                       const char* label) {
        check(actual.size() == expected.size(), label);
        for (std::size_t i = 0u; i < expected.size(); ++i) {
            const pp::PlacedModelBatch& a = actual[i];
            const pp::PlacedModelBatch& e = expected[i];
            check(a.pass == e.pass &&
                      a.batch.texture.id == e.batch.texture.id &&
                      a.placementIndex == e.placementIndex &&
                      a.modelAssetId == e.modelAssetId &&
                      a.materialFogEnabled == e.materialFogEnabled &&
                      a.batch.vertices.size() == e.batch.vertices.size() &&
                      a.batch.indices == e.batch.indices,
                  label);
            for (std::size_t v = 0u; v < e.batch.vertices.size(); ++v) {
                const pp::SceneVertex& av = a.batch.vertices[v];
                const pp::SceneVertex& ev = e.batch.vertices[v];
                check(floatBits(av.position.x) == floatBits(ev.position.x) &&
                          floatBits(av.position.y) == floatBits(ev.position.y) &&
                          floatBits(av.position.z) == floatBits(ev.position.z) &&
                          floatBits(av.u) == floatBits(ev.u) &&
                          floatBits(av.v) == floatBits(ev.v) &&
                          av.color == ev.color &&
                          av.alpha == ev.alpha,
                      label);
            }
            for (std::size_t r = 0u; r < 4u; ++r) {
                for (std::size_t c = 0u; c < 4u; ++c) {
                    check(floatBits(a.batch.viewProjection[r][c]) ==
                              floatBits(expectedVp[r][c]),
                          label);
                }
            }
            if (a.materialFogEnabled) {
                check(a.batch.fog.enabled == expectedFog.enabled &&
                          nearFloat(a.batch.fog.start, expectedFog.start, 1e-5f) &&
                          nearFloat(a.batch.fog.end, expectedFog.end, 1e-5f),
                      label);
            } else {
                check(!a.batch.fog.enabled, label);
            }
        }
    };

    auto checkFullyCulled = [&](const char* label) {
        const pp::PlacedModelFrameCullStats st = cache.lastFrameStats();
        check(st.visibleStaticChunks == 0u &&
                  st.culledStaticChunks == 6u &&
                  st.activeStaticBuckets == 0u &&
                  st.activeStaticDrawBatches == 0u &&
                  st.reusedStaticBuckets == 0u &&
                  st.rebuiltStaticBuckets == 0u &&
                  st.copiedStaticVerticesThisFrame == 0u &&
                  st.copiedStaticIndicesThisFrame == 0u &&
                  st.visibleStaticVertices == 0u &&
                  st.visibleStaticTriangles == 0u,
              label);
        for (pp::ModelPassFilter filter : std::array<pp::ModelPassFilter, 5>{
                 pp::ModelPassFilter::All,
                 pp::ModelPassFilter::OpaqueOnly,
                 pp::ModelPassFilter::AlphaTestOnly,
                 pp::ModelPassFilter::OpaqueAndAlphaTest,
                 pp::ModelPassFilter::AlphaBlendOnly}) {
            std::size_t count = 0u;
            cache.forEachVisibleBatch(filter, [&](const pp::PlacedModelBatch&) { ++count; });
            check(count == 0u, label);
        }
        std::size_t whileCount = 0u;
        cache.forEachVisibleBatchWhile(pp::ModelPassFilter::All, [&](const pp::PlacedModelBatch&) {
            ++whileCount;
            return true;
        });
        check(whileCount == 0u, label);
    };

    // Frame 1: Initial visible set compacts both static buckets into 3 draw batches.
    const pp::PlacedModelScene fullRef = pp::mergeStaticPlacedModelBatches(scene, kMaxVerts);
    check(fullRef.batches.size() == 3u, "11: full reference splits into 3 static draw batches");

    cache.updateFrame(visibleCam.mats.viewProjection, visibleCam.pose.eye, &initFog);
    const pp::PlacedModelFrameCullStats sVisible = cache.lastFrameStats();
    check(sVisible.visibleStaticChunks == 6u &&
              sVisible.culledStaticChunks == 0u &&
              sVisible.activeStaticBuckets == 2u &&
              sVisible.activeStaticDrawBatches == 3u &&
              sVisible.rebuiltStaticBuckets == 2u &&
              sVisible.reusedStaticBuckets == 0u &&
              sVisible.copiedStaticVerticesThisFrame == 24u &&
              sVisible.copiedStaticIndicesThisFrame == 36u &&
              sVisible.visibleStaticVertices == 24u &&
              sVisible.visibleStaticTriangles == 12u,
          "11: initial visible frame compacts both buckets into 3 draw batches");
    const std::vector<pp::PlacedModelBatch> baseline = snapshotVisibleBatches();
    checkExactBatchGeometry(baseline, fullRef.batches, visibleCam.mats.viewProjection, initFog,
                            "11: initial visible geometry matches mergeStaticPlacedModelBatches");

    // Frames 2 & 3: Fully culled for two consecutive frames; assert zero stale submissions.
    cache.updateFrame(awayCam1.mats.viewProjection, awayCam1.pose.eye, &hiddenFog);
    checkFullyCulled("11: hidden frame 1 emits no stale submissions");

    cache.updateFrame(awayCam2.mats.viewProjection, awayCam2.pose.eye, &hiddenFog);
    checkFullyCulled("11: hidden frame 2 emits no stale submissions");

    // Frame 4: Same visible set returns after 2 hidden frames -> reuse all compacted static buckets.
    cache.updateFrame(returnCam.mats.viewProjection, returnCam.pose.eye, &returnFog);
    const pp::PlacedModelFrameCullStats sReturn = cache.lastFrameStats();
    check(sReturn.visibleStaticChunks == 6u &&
              sReturn.culledStaticChunks == 0u &&
              sReturn.activeStaticBuckets == 2u &&
              sReturn.activeStaticDrawBatches == 3u &&
              sReturn.reusedStaticBuckets == 2u &&
              sReturn.rebuiltStaticBuckets == 0u &&
              sReturn.copiedStaticVerticesThisFrame == 0u &&
              sReturn.copiedStaticIndicesThisFrame == 0u &&
              sReturn.visibleStaticVertices == 24u &&
              sReturn.visibleStaticTriangles == 12u,
          "11: returning to same visible set after 2 hidden frames reuses all static buckets without rebuild");
    const std::vector<pp::PlacedModelBatch> returned = snapshotVisibleBatches();
    checkExactBatchGeometry(returned, baseline, returnCam.mats.viewProjection, returnFog,
                            "11: returned geometry matches pre-hidden snapshot bit-for-bit with fresh VP/fog");

    // Frame 5 -> Frame 6: Hidden again, then changed subset for both buckets must rebuild
    // (including shrinking Bucket 0 from 2 split draw batches down to 1).
    cache.updateFrame(awayCam1.mats.viewProjection, awayCam1.pose.eye, &hiddenFog);
    checkFullyCulled("11: hidden frame before subset change emits no stale submissions");

    pp::PlacedModelScene subsetRefScene{};
    subsetRefScene.batches = {scene.batches[0], scene.batches[1], scene.batches[4]};
    const pp::PlacedModelScene subsetRef =
        pp::mergeStaticPlacedModelBatches(subsetRefScene, kMaxVerts);
    check(subsetRef.batches.size() == 2u, "11: subset reference compacts into 2 draw batches");

    cache.updateFrame(subsetCam.mats.viewProjection, subsetCam.pose.eye, &subsetFog);
    const pp::PlacedModelFrameCullStats sSubset = cache.lastFrameStats();
    check(sSubset.visibleStaticChunks == 3u &&
              sSubset.culledStaticChunks == 3u &&
              sSubset.activeStaticBuckets == 2u &&
              sSubset.activeStaticDrawBatches == 2u &&
              sSubset.rebuiltStaticBuckets == 2u &&
              sSubset.reusedStaticBuckets == 0u &&
              sSubset.copiedStaticVerticesThisFrame == 12u &&
              sSubset.copiedStaticIndicesThisFrame == 18u &&
              sSubset.visibleStaticVertices == 12u &&
              sSubset.visibleStaticTriangles == 6u,
          "11: changed subset after hidden rebuilds both buckets and drops stale split slot");
    const std::vector<pp::PlacedModelBatch> subsetEmitted = snapshotVisibleBatches();
    checkExactBatchGeometry(subsetEmitted, subsetRef.batches, subsetCam.mats.viewProjection,
                            subsetFog, "11: rebuilt subset geometry matches reference bit-for-bit");

    // Frame 7 -> Frame 8: Hidden again, then Bucket 0 returns with unchanged subset {0,1} (reuses)
    // while Bucket 1 returns with changed subset {4,5} (must rebuild).
    cache.updateFrame(awayCam2.mats.viewProjection, awayCam2.pose.eye, &hiddenFog);
    checkFullyCulled("11: hidden frame before mixed return emits no stale submissions");

    pp::PlacedModelScene mixedRefScene{};
    mixedRefScene.batches = {scene.batches[0], scene.batches[1], scene.batches[4], scene.batches[5]};
    const pp::PlacedModelScene mixedRef =
        pp::mergeStaticPlacedModelBatches(mixedRefScene, kMaxVerts);
    check(mixedRef.batches.size() == 2u, "11: mixed reference compacts into 2 draw batches");

    cache.updateFrame(mixedCam.mats.viewProjection, mixedCam.pose.eye, &returnFog);
    const pp::PlacedModelFrameCullStats sMixed = cache.lastFrameStats();
    check(sMixed.visibleStaticChunks == 4u &&
              sMixed.culledStaticChunks == 2u &&
              sMixed.activeStaticBuckets == 2u &&
              sMixed.activeStaticDrawBatches == 2u &&
              sMixed.reusedStaticBuckets == 1u &&
              sMixed.rebuiltStaticBuckets == 1u &&
              sMixed.copiedStaticVerticesThisFrame == 8u &&
              sMixed.copiedStaticIndicesThisFrame == 12u &&
              sMixed.visibleStaticVertices == 16u &&
              sMixed.visibleStaticTriangles == 8u,
          "11: after hidden, unchanged bucket reuses while changed bucket rebuilds");
    const std::vector<pp::PlacedModelBatch> mixedEmitted = snapshotVisibleBatches();
    checkExactBatchGeometry(mixedEmitted, mixedRef.batches, mixedCam.mats.viewProjection,
                            returnFog, "11: mixed reuse/rebuild geometry matches reference bit-for-bit");
}

// ---------------------------------------------------------------------------
// Test-Executable-Only Scoped Thread-Local One-Shot Allocation Failure Hook
// ---------------------------------------------------------------------------

struct ScopedAllocFailureState {
    bool active = false;
    std::size_t remainingBeforeFail = 0u;
    bool triggered = false;
};

thread_local ScopedAllocFailureState g_scopedAllocFailure{};

void* allocateWithScopedFailure(std::size_t size) {
    if (g_scopedAllocFailure.active) {
        if (g_scopedAllocFailure.remainingBeforeFail == 0u) {
            g_scopedAllocFailure.active = false;
            g_scopedAllocFailure.triggered = true;
            throw std::bad_alloc();
        }
        --g_scopedAllocFailure.remainingBeforeFail;
    }

    const std::size_t allocSize = (size == 0u) ? 1u : size;
    for (;;) {
        if (void* ptr = std::malloc(allocSize)) {
            return ptr;
        }
        const std::new_handler handler = std::get_new_handler();
        if (!handler) {
            throw std::bad_alloc();
        }
        handler();
    }
}

class ScopedOneShotAllocFailure {
public:
    explicit ScopedOneShotAllocFailure(std::size_t skipAllocationsBeforeFail = 0u) noexcept
        : prev_(g_scopedAllocFailure) {
        g_scopedAllocFailure.active = true;
        g_scopedAllocFailure.remainingBeforeFail = skipAllocationsBeforeFail;
        g_scopedAllocFailure.triggered = false;
    }

    ~ScopedOneShotAllocFailure() noexcept {
        g_scopedAllocFailure = prev_;
    }

    ScopedOneShotAllocFailure(const ScopedOneShotAllocFailure&) = delete;
    ScopedOneShotAllocFailure& operator=(const ScopedOneShotAllocFailure&) = delete;

    bool triggered() const noexcept { return g_scopedAllocFailure.triggered; }

private:
    ScopedAllocFailureState prev_{};
};

// ---------------------------------------------------------------------------
// Test 12: Visibility Cache Interrupted updateFrame Rebuild Rollback & Retry
// ---------------------------------------------------------------------------

void testVisibilityCacheInterruptedRebuildRollbackAndRetry() {
    check(!g_scopedAllocFailure.active, "12: alloc failure hook starts disabled");

    struct CamView {
        pp::CameraPose pose{};
        pp::CameraMatrices mats{};
    };
    auto makeCam = [](float farPlane) -> CamView {
        CamView out{};
        out.pose.eye = pp::Point{0.f, 0.f, 0.f};
        out.pose.lookDirection = pp::Point{0.f, 0.f, 1.f};
        out.pose.up = pp::Point{0.f, 1.f, 0.f};
        out.pose.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;

        pp::PerspectiveParams persp{};
        persp.verticalFovRadians = static_cast<float>(60.0 * kPi / 180.0);
        persp.aspectRatio = 16.0f / 9.0f;
        persp.nearPlane = 1.0f;
        persp.farPlane = farPlane;
        persp.convention = pp::CameraConvention::D3DLeftHandedZeroToOne;
        out.mats = pp::buildCameraMatrices(out.pose, persp);
        return out;
    };

    constexpr std::size_t kMaxVerts = 10u;

    const CamView nearCam = makeCam(70.f);
    const CamView midCam = makeCam(100.f);
    const CamView wideCam = makeCam(200.f);

    const pp::FogParams fog1{true, 10.f, 65.f, {0.2f, 0.3f, 0.4f}};
    const pp::FogParams fog2{true, 12.f, 180.f, {0.4f, 0.5f, 0.6f}};
    const pp::FogParams fog3{true, 8.f, 150.f, {0.3f, 0.6f, 0.5f}};

    // Bucket 0 (Opaque, tex 10, fogged): 2 near (z=40) + 2 far (z=120) -> 1 batch in near/mid, 2 in wide.
    // Bucket 1 (AlphaTest, tex 20, unfogged): 1 near (z=42) + 3 mid (z=82..90) -> 1 batch in near, 2 in mid/wide.
    // Unmerged: 1 additive Opaque (tex 30), 1 non-affine AlphaTest (tex 31), 2 AlphaBlend (tex 40, unsorted input).
    pp::PlacedModelScene scene{};
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        0u, 1u, 10u, pp::ModelRenderPass::Opaque, pp::Point{-4.f, 0.f, 40.f}, 0.5f, true, false,
        wideCam.mats.viewProjection, fog1));
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        1u, 1u, 10u, pp::ModelRenderPass::Opaque, pp::Point{4.f, 0.f, 40.f}, 0.5f, true, false,
        wideCam.mats.viewProjection, fog1));
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        2u, 1u, 10u, pp::ModelRenderPass::Opaque, pp::Point{-4.f, 0.f, 120.f}, 0.5f, true, false,
        wideCam.mats.viewProjection, fog1));
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        3u, 1u, 10u, pp::ModelRenderPass::Opaque, pp::Point{4.f, 0.f, 120.f}, 0.5f, true, false,
        wideCam.mats.viewProjection, fog1));

    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        4u, 2u, 20u, pp::ModelRenderPass::AlphaTest, pp::Point{-2.f, 2.f, 42.f}, 0.5f, false, false,
        wideCam.mats.viewProjection, fog1));
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        5u, 2u, 20u, pp::ModelRenderPass::AlphaTest, pp::Point{2.f, 2.f, 82.f}, 0.5f, false, false,
        wideCam.mats.viewProjection, fog1));
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        6u, 2u, 20u, pp::ModelRenderPass::AlphaTest, pp::Point{-2.f, 2.f, 86.f}, 0.5f, false, false,
        wideCam.mats.viewProjection, fog1));
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        7u, 2u, 20u, pp::ModelRenderPass::AlphaTest, pp::Point{2.f, 2.f, 90.f}, 0.5f, false, false,
        wideCam.mats.viewProjection, fog1));

    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        8u, 3u, 30u, pp::ModelRenderPass::Opaque, pp::Point{0.f, -2.f, 45.f}, 0.5f, true, true,
        wideCam.mats.viewProjection, fog1));
    pp::PlacedModelBatch unmergedAt = makeSyntheticPlacedQuadBatch(
        9u, 4u, 31u, pp::ModelRenderPass::AlphaTest, pp::Point{0.f, -2.f, 46.f}, 0.5f, true, false,
        wideCam.mats.viewProjection, fog1);
    unmergedAt.batch.world[3][3] = 2.0f;
    scene.batches.push_back(std::move(unmergedAt));
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        10u, 5u, 40u, pp::ModelRenderPass::AlphaBlend, pp::Point{-1.f, 0.f, 44.f}, 0.5f, true, false,
        wideCam.mats.viewProjection, fog1));
    scene.batches.push_back(makeSyntheticPlacedQuadBatch(
        11u, 5u, 40u, pp::ModelRenderPass::AlphaBlend, pp::Point{1.f, 0.f, 48.f}, 0.5f, true, false,
        wideCam.mats.viewProjection, fog1));

    auto makeRef = [&](const std::vector<std::size_t>& indices, pp::Point eye) {
        pp::PlacedModelScene sub{};
        sub.batches.reserve(indices.size());
        for (std::size_t idx : indices) {
            sub.batches.push_back(scene.batches[idx]);
        }
        pp::sortPlacedModelBatchesForDraw(sub, eye);
        return pp::mergeStaticPlacedModelBatches(sub, kMaxVerts);
    };

    const pp::PlacedModelScene nearRef = makeRef({0u, 1u, 4u, 8u, 9u, 10u, 11u}, nearCam.pose.eye);
    const pp::PlacedModelScene midRef =
        makeRef({0u, 1u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u}, midCam.pose.eye);
    const pp::PlacedModelScene wideRef =
        makeRef({0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 9u, 10u, 11u}, wideCam.pose.eye);
    check(nearRef.batches.size() == 6u && midRef.batches.size() == 7u && wideRef.batches.size() == 8u,
          "12: reference scenes produce expected split/unmerged batch counts");

    auto snapshotVisible = [](const pp::PlacedModelVisibilityCache& c) {
        std::vector<pp::PlacedModelBatch> out;
        c.forEachVisibleBatch(pp::ModelPassFilter::All, [&](const pp::PlacedModelBatch& pmb) {
            pp::validateDrawBatch(pmb.batch, true);
            out.push_back(pmb);
        });
        return out;
    };

    auto checkExactBatches = [](const std::vector<pp::PlacedModelBatch>& actual,
                                const std::vector<pp::PlacedModelBatch>& expected,
                                const pp::Matrix& expectedVp,
                                const pp::FogParams& expectedFog,
                                const char* label) {
        check(actual.size() == expected.size(), label);
        for (std::size_t i = 0u; i < expected.size(); ++i) {
            const pp::PlacedModelBatch& a = actual[i];
            const pp::PlacedModelBatch& e = expected[i];
            check(a.pass == e.pass &&
                      a.batch.texture.id == e.batch.texture.id &&
                      a.placementIndex == e.placementIndex &&
                      a.modelAssetId == e.modelAssetId &&
                      a.materialFogEnabled == e.materialFogEnabled &&
                      a.usesAdditiveBlend == e.usesAdditiveBlend &&
                      a.batch.vertices.size() == e.batch.vertices.size() &&
                      a.batch.indices == e.batch.indices,
                  label);
            for (std::size_t v = 0u; v < e.batch.vertices.size(); ++v) {
                const pp::SceneVertex& av = a.batch.vertices[v];
                const pp::SceneVertex& ev = e.batch.vertices[v];
                check(floatBits(av.position.x) == floatBits(ev.position.x) &&
                          floatBits(av.position.y) == floatBits(ev.position.y) &&
                          floatBits(av.position.z) == floatBits(ev.position.z) &&
                          floatBits(av.u) == floatBits(ev.u) &&
                          floatBits(av.v) == floatBits(ev.v) &&
                          av.color == ev.color &&
                          av.alpha == ev.alpha,
                      label);
            }
            for (std::size_t r = 0u; r < 4u; ++r) {
                for (std::size_t c = 0u; c < 4u; ++c) {
                    check(floatBits(a.batch.world[r][c]) == floatBits(e.batch.world[r][c]) &&
                              floatBits(a.batch.viewProjection[r][c]) ==
                                  floatBits(expectedVp[r][c]),
                          label);
                }
            }
            if (a.materialFogEnabled) {
                check(a.batch.fog.enabled == expectedFog.enabled &&
                          nearFloat(a.batch.fog.start, expectedFog.start, 1e-5f) &&
                          nearFloat(a.batch.fog.end, expectedFog.end, 1e-5f) &&
                          nearFloat(a.batch.fog.color[0], expectedFog.color[0], 1e-5f) &&
                          nearFloat(a.batch.fog.color[1], expectedFog.color[1], 1e-5f) &&
                          nearFloat(a.batch.fog.color[2], expectedFog.color[2], 1e-5f),
                      label);
            } else {
                check(!a.batch.fog.enabled, label);
            }
        }
    };

    auto checkNoDrawableFrame = [](const pp::PlacedModelVisibilityCache& c, const char* label) {
        const pp::PlacedModelFrameCullStats st = c.lastFrameStats();
        check(st.totalStaticChunks == 0u &&
                  st.visibleStaticChunks == 0u &&
                  st.culledStaticChunks == 0u &&
                  st.spatialCellsTotal == 0u &&
                  st.spatialCellsOutside == 0u &&
                  st.spatialCellsInside == 0u &&
                  st.spatialCellsIntersecting == 0u &&
                  st.totalStaticBuckets == 0u &&
                  st.activeStaticBuckets == 0u &&
                  st.activeStaticDrawBatches == 0u &&
                  st.reusedStaticBuckets == 0u &&
                  st.rebuiltStaticBuckets == 0u &&
                  st.totalStaticVertices == 0u &&
                  st.visibleStaticVertices == 0u &&
                  st.totalStaticTriangles == 0u &&
                  st.visibleStaticTriangles == 0u &&
                  st.copiedStaticVerticesThisFrame == 0u &&
                  st.copiedStaticIndicesThisFrame == 0u &&
                  st.totalUnmergedBatches == 0u &&
                  st.visibleUnmergedOpaqueOrAlphaTestBatches == 0u &&
                  st.visibleAlphaBlendBatches == 0u &&
                  st.culledUnmergedBatches == 0u,
              label);
        for (pp::ModelPassFilter filter : std::array<pp::ModelPassFilter, 5>{
                 pp::ModelPassFilter::All,
                 pp::ModelPassFilter::OpaqueOnly,
                 pp::ModelPassFilter::AlphaTestOnly,
                 pp::ModelPassFilter::OpaqueAndAlphaTest,
                 pp::ModelPassFilter::AlphaBlendOnly}) {
            std::size_t count = 0u;
            c.forEachVisibleBatch(filter, [&](const pp::PlacedModelBatch&) { ++count; });
            check(count == 0u, label);
        }
        std::size_t whileCount = 0u;
        c.forEachVisibleBatchWhile(pp::ModelPassFilter::All, [&](const pp::PlacedModelBatch&) {
            ++whileCount;
            return true;
        });
        check(whileCount == 0u, label);
    };

    auto buildPopulatedNearCache = [&]() {
        pp::PlacedModelVisibilityCache c = pp::PlacedModelVisibilityCache::build(scene, kMaxVerts);
        check(c.staticBucketCount() == 2u && c.unmergedBatchCount() == 4u,
              "12: cache builds 2 static buckets and 4 unmerged batches");
        c.updateFrame(nearCam.mats.viewProjection, nearCam.pose.eye, &fog1);
        const pp::PlacedModelFrameCullStats st = c.lastFrameStats();
        check(st.activeStaticBuckets == 2u &&
                  st.activeStaticDrawBatches == 2u &&
                  st.visibleUnmergedOpaqueOrAlphaTestBatches == 2u &&
                  st.visibleAlphaBlendBatches == 2u,
              "12: initial nearCam frame populates static and unmerged batches");
        checkExactBatches(snapshotVisible(c), nearRef.batches, nearCam.mats.viewProjection, fog1,
                          "12: initial nearCam geometry matches reference");
        return c;
    };

    // 12A: Sweep every allocation point inside a multi-bucket split-slot updateFrame rebuild.
    constexpr std::size_t kMaxAllocProbes = 256u;
    std::size_t wideFailurePoints = 0u;
    bool completedSweep = false;
    for (std::size_t skipCount = 0u; skipCount < kMaxAllocProbes; ++skipCount) {
        pp::PlacedModelVisibilityCache cache = buildPopulatedNearCache();

        bool caughtBadAlloc = false;
        bool triggered = false;
        {
            ScopedOneShotAllocFailure failGuard(skipCount);
            try {
                cache.updateFrame(wideCam.mats.viewProjection, wideCam.pose.eye, &fog2);
            } catch (const std::bad_alloc&) {
                caughtBadAlloc = true;
            }
            triggered = failGuard.triggered();
        }
        check(!g_scopedAllocFailure.active, "12A: alloc failure hook disabled outside call");

        if (!caughtBadAlloc) {
            checkExactBatches(snapshotVisible(cache), wideRef.batches, wideCam.mats.viewProjection,
                              fog2, "12A: non-throwing updateFrame commits exact wideCam geometry");
            if (!triggered) {
                completedSweep = true;
                break;
            }
            continue;
        }

        check(triggered, "12A: std::bad_alloc came from scoped one-shot hook");
        ++wideFailurePoints;
        checkNoDrawableFrame(cache, "12A: interrupted rebuild leaves no stale drawable frame or stats");

        // Retry same wideCam frame with allocation enabled.
        cache.updateFrame(wideCam.mats.viewProjection, wideCam.pose.eye, &fog2);
        const pp::PlacedModelFrameCullStats stRetry = cache.lastFrameStats();
        check(stRetry.visibleStaticChunks == 8u &&
                  stRetry.culledStaticChunks == 0u &&
                  stRetry.activeStaticBuckets == 2u &&
                  stRetry.activeStaticDrawBatches == 4u &&
                  stRetry.rebuiltStaticBuckets >= 1u &&
                  (stRetry.reusedStaticBuckets + stRetry.rebuiltStaticBuckets) == 2u &&
                  stRetry.visibleStaticVertices == 32u &&
                  stRetry.visibleStaticTriangles == 16u &&
                  stRetry.visibleUnmergedOpaqueOrAlphaTestBatches == 2u &&
                  stRetry.visibleAlphaBlendBatches == 2u &&
                  stRetry.culledUnmergedBatches == 0u,
              "12A: retry after interrupted rebuild reports exact wideCam stats");
        checkExactBatches(snapshotVisible(cache), wideRef.batches, wideCam.mats.viewProjection,
                          fog2, "12A: retry after interrupted rebuild matches wideCam bit-for-bit");

        // Steady-state frame after retry must reuse all compacted static buckets with zero copy.
        cache.updateFrame(wideCam.mats.viewProjection, wideCam.pose.eye, &fog3);
        const pp::PlacedModelFrameCullStats stSteady = cache.lastFrameStats();
        check(stSteady.activeStaticBuckets == 2u &&
                  stSteady.activeStaticDrawBatches == 4u &&
                  stSteady.reusedStaticBuckets == 2u &&
                  stSteady.rebuiltStaticBuckets == 0u &&
                  stSteady.copiedStaticVerticesThisFrame == 0u &&
                  stSteady.copiedStaticIndicesThisFrame == 0u,
              "12A: post-retry steady-state frame reuses all buckets with zero CPU copy");
        checkExactBatches(snapshotVisible(cache), wideRef.batches, wideCam.mats.viewProjection,
                          fog3, "12A: post-retry steady-state frame updates fog cleanly");
    }
    check(completedSweep && wideFailurePoints >= 3u,
          "12A: sweep exercised multiple distinct rebuild allocation failure points");

    // 12B: Mixed reuse + rebuild interruption (Bucket 0 reused before Bucket 1 throws).
    {
        pp::PlacedModelVisibilityCache cache = buildPopulatedNearCache();

        bool caughtBadAlloc = false;
        bool triggered = false;
        {
            ScopedOneShotAllocFailure failGuard(0u);
            try {
                cache.updateFrame(midCam.mats.viewProjection, midCam.pose.eye, &fog2);
            } catch (const std::bad_alloc&) {
                caughtBadAlloc = true;
            }
            triggered = failGuard.triggered();
        }
        check(!g_scopedAllocFailure.active, "12B: alloc failure hook disabled outside call");
        check(caughtBadAlloc && triggered, "12B: Bucket 1 rebuild threw std::bad_alloc");
        checkNoDrawableFrame(cache, "12B: already-reused Bucket 0 is not leaked as a partial frame");

        cache.updateFrame(midCam.mats.viewProjection, midCam.pose.eye, &fog2);
        const pp::PlacedModelFrameCullStats stRetry = cache.lastFrameStats();
        check(stRetry.visibleStaticChunks == 6u &&
                  stRetry.culledStaticChunks == 2u &&
                  stRetry.activeStaticBuckets == 2u &&
                  stRetry.activeStaticDrawBatches == 3u &&
                  stRetry.reusedStaticBuckets == 1u &&
                  stRetry.rebuiltStaticBuckets == 1u &&
                  stRetry.copiedStaticVerticesThisFrame == 16u &&
                  stRetry.copiedStaticIndicesThisFrame == 24u &&
                  stRetry.visibleUnmergedOpaqueOrAlphaTestBatches == 2u &&
                  stRetry.visibleAlphaBlendBatches == 2u,
              "12B: retry preserves intact Bucket 0 reuse while rebuilding interrupted Bucket 1");
        checkExactBatches(snapshotVisible(cache), midRef.batches, midCam.mats.viewProjection, fog2,
                          "12B: retry geometry matches midCam reference bit-for-bit");
    }

    // 12C: Interrupted rebuild followed by retry of the pre-interruption nearCam view.
    {
        pp::PlacedModelVisibilityCache cache = buildPopulatedNearCache();

        bool caughtBadAlloc = false;
        bool triggered = false;
        {
            ScopedOneShotAllocFailure failGuard(0u);
            try {
                cache.updateFrame(wideCam.mats.viewProjection, wideCam.pose.eye, &fog2);
            } catch (const std::bad_alloc&) {
                caughtBadAlloc = true;
            }
            triggered = failGuard.triggered();
        }
        check(!g_scopedAllocFailure.active, "12C: alloc failure hook disabled outside call");
        check(caughtBadAlloc && triggered, "12C: wideCam Bucket 0 rebuild threw std::bad_alloc");
        checkNoDrawableFrame(cache, "12C: interrupted wideCam leaves no stale nearCam frame");

        cache.updateFrame(nearCam.mats.viewProjection, nearCam.pose.eye, &fog3);
        const pp::PlacedModelFrameCullStats stReturn = cache.lastFrameStats();
        check(stReturn.visibleStaticChunks == 3u &&
                  stReturn.culledStaticChunks == 5u &&
                  stReturn.activeStaticBuckets == 2u &&
                  stReturn.activeStaticDrawBatches == 2u &&
                  stReturn.reusedStaticBuckets == 1u &&
                  stReturn.rebuiltStaticBuckets == 1u &&
                  stReturn.copiedStaticVerticesThisFrame == 8u &&
                  stReturn.copiedStaticIndicesThisFrame == 12u &&
                  stReturn.visibleUnmergedOpaqueOrAlphaTestBatches == 2u &&
                  stReturn.visibleAlphaBlendBatches == 2u,
              "12C: returning to nearCam rebuilds invalidated Bucket 0 and reuses untouched Bucket 1");
        checkExactBatches(snapshotVisible(cache), nearRef.batches, nearCam.mats.viewProjection,
                          fog3, "12C: returning to nearCam matches reference bit-for-bit");
    }
}

// ---------------------------------------------------------------------------
// Minimal Synthetic Catalog Builder (SCatalogItem kind 24 + STextureData)
// ---------------------------------------------------------------------------

struct SyntheticCatalogBuilder {
    ByteBuilder b;
    std::map<std::string, std::uint16_t> classSlots;
    std::uint16_t nextSlot = 1u;

    void text(std::string_view s) {
        check(s.size() < 255u, "synthetic catalog text too long");
        b.u8(static_cast<std::uint8_t>(s.size()));
        b.ascii(s);
    }

    void begin(std::uint16_t rootCount) {
        b.fill(4u);
        b.u32(2u);
        b.u8(0u);
        text("Dino");
        text("1.0");
        text("");
        b.u16(0u);
        b.u16(rootCount);
    }

    std::uint16_t emitObjectHeader(const std::string& className) {
        const auto it = classSlots.find(className);
        if (it == classSlots.end()) {
            b.u16(0xFFFFu);
            const std::uint16_t schema =
                (className == "SCatalogItem" || className == "SFrame") ? 3u : 1u;
            b.u16(schema);
            b.u16(static_cast<std::uint16_t>(className.size()));
            b.ascii(className);
            classSlots[className] = nextSlot++;
        } else {
            b.u16(static_cast<std::uint16_t>(0x8000u | it->second));
        }
        return nextSlot++;
    }

    std::uint16_t emitKind24(
        std::string_view cat,
        std::string_view item,
        std::string_view subdir,
        const std::vector<std::string>& texturePaths) {
        const std::uint16_t id = emitObjectHeader("SCatalogItem");
        b.u32(0u);
        b.u32(24u);
        text(cat);
        text(item);
        text(subdir);
        b.fill(14u);
        b.u32(1u);
        b.u16(static_cast<std::uint16_t>(texturePaths.size()));
        for (const std::string& texPath : texturePaths) {
            (void)emitObjectHeader("STextureData");
            text(texPath);
            b.fill(16u);
        }
        b.u32(0u); // tags = 0
        b.fill(6u);
        b.u16(0u); // dependencies = 0
        return id;
    }

    pp::Catalog finish() const {
        pp::Reader reader(b.data);
        return pp::Catalog(reader);
    }
};

const pp::PlacedModelBatch* findBatchByMaterialGroup(const pp::PlacedModelScene& scene,
                                                     std::uint32_t materialGroup) noexcept {
    for (const pp::PlacedModelBatch& pmb : scene.batches) {
        if (pmb.batch.materialGroup == materialGroup) {
            return &pmb;
        }
    }
    return nullptr;
}

std::string findTextureRequestFilenameById(const pp::PlacedModelScene& scene,
                                           std::uint32_t textureId) {
    for (const pp::ModelTextureRequest& req : scene.textureRequests) {
        if (req.textureId == textureId) {
            return req.stxPath.filename().string();
        }
    }
    return {};
}

// ---------------------------------------------------------------------------
// Test 13: Female Styracosaurus 'frills' Redundant Absent-Group Policy & Safety
// ---------------------------------------------------------------------------

void testExplicitGroupSkinOverridesFemaleStyracosaurusFrills() {
    // Verify default explicitGroupSkinPolicy stays StrictStock1001.
    const pp::PlacedModelAssemblyOptions defaultOpts{};
    check(defaultOpts.explicitGroupSkinPolicy ==
              pp::ExplicitGroupSkinOverridePolicy::StrictStock1001,
          "13: default explicitGroupSkinPolicy must stay StrictStock1001");

    TempDirGuard tmp("styracosaurus_frills");
    const fs::path modelDir = tmp.path() / "models";
    const fs::path stxDir = tmp.path() / "stx";

    // Mirror styrachosaurus.SSM layout:
    //   G0 "body"         (0x02 visible, sty_m.stx / sty_f.stx)
    //   G1 "Normal"       (0x08 hidden anchor, 2 tris, no skins)
    //   G2 "frills_alpha" (0x02 visible, sty_m_a.stx / sty_f_a.stx)
    SyntheticSsmSpec spec{};
    spec.vertices = {
        pp::Point{0.0f, 0.0f, 0.0f},
        pp::Point{1.0f, 0.0f, 0.0f},
        pp::Point{0.0f, 1.0f, 0.0f},
        pp::Point{0.0f, 0.0f, 1.0f},
        pp::Point{0.1f, 0.25f, 0.0f},
        pp::Point{-0.1f, 0.25f, 0.0f},
        pp::Point{0.0f, 1.0f, 0.0f},
    };
    spec.tris = {
        SyntheticSsmTri{{0u, 1u, 2u}, 0u}, // G0 body
        SyntheticSsmTri{{5u, 6u, 0u}, 1u}, // G1 Normal anchor
        SyntheticSsmTri{{4u, 0u, 6u}, 1u}, // G1 Normal anchor
        SyntheticSsmTri{{0u, 2u, 3u}, 2u}, // G2 frills_alpha
    };
    spec.materials = {
        "file;sty_m.stx",
        "file;sty_f.stx",
        "file;sty_m_a.stx",
        "file;sty_f_a.stx",
    };
    spec.groups = {
        SyntheticSsmGroup{0x02u, 0u, "body", 1u, {{0u, "male"}, {1u, "female"}}},
        SyntheticSsmGroup{0x08u, 0u, "Normal", 1u, {}},
        SyntheticSsmGroup{0x02u, 0u, "frills_alpha", 1u, {{2u, "male"}, {3u, "female"}}},
    };
    writeFileBytes(modelDir / "styrachosaurus.ssm", buildSyntheticSsm(spec));

    // Verify exact group lookup never aliases "frills" onto "frills_alpha".
    const pp::Model parsedModel = makeModelFromSpec(spec);
    check(pp::findSsmGroupByName(parsedModel, "body") == std::optional<std::size_t>(0u),
          "13: exact match body -> G0");
    check(pp::findSsmGroupByName(parsedModel, "frills_alpha") == std::optional<std::size_t>(2u),
          "13: exact match frills_alpha -> G2");
    check(!pp::findSsmGroupByName(parsedModel, "frills").has_value(),
          "13: frills must never alias onto frills_alpha");

    writeFileBytes(stxDir / "sty_m.stx", buildSyntheticStex4x4("888"));
    writeFileBytes(stxDir / "sty_f.stx", buildSyntheticStex4x4("888"));
    writeFileBytes(stxDir / "sty_m_a.stx",
                   buildSyntheticStex4x4("8888", {{"TXT-RSAlphaBlend", "Yes"}}));
    writeFileBytes(stxDir / "sty_f_a.stx",
                   buildSyntheticStex4x4("8888", {{"TXT-RSAlphaBlend", "Yes"}}));
    writeFileBytes(stxDir / "other_unused.stx", buildSyntheticStex4x4("888"));

    SyntheticCatalogBuilder cb{};
    cb.begin(3u);
    cb.emitKind24("FemaleDinos", "sty_f", "", {"textures\\dinos\\sty_f.stx"});
    cb.emitKind24("FemaleDinos", "sty_f_a", "", {"textures\\dinos\\sty_f_a.stx"});
    cb.emitKind24("FemaleDinos", "other_unused", "", {"textures\\dinos\\other_unused.stx"});
    const pp::Catalog catalog = cb.finish();

    const pp::SsmModelCorpus ssmCorpus = pp::scanFlatSsmFolder(modelDir);
    const pp::StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(stxDir);

    // Stock Dinosaurs.sss female Styracosaurus overrides (L437-448).
    pp::PlacedModelSpec placement{};
    placement.model = "styrachosaurus.ssm";
    placement.kind = "dinosaur";
    placement.groupSkinOverrides = {
        pp::PlacedModelGroupSkinOverride{"body", "FemaleDinos-sty_f--24-0"},
        pp::PlacedModelGroupSkinOverride{"frills", "FemaleDinos-sty_f--24-0"},
        pp::PlacedModelGroupSkinOverride{"frills_alpha", "FemaleDinos-sty_f_a--24-0"},
    };

    pp::PlacedModelAssemblyOptions strictOpts{};
    strictOpts.groupVisibility = pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
    strictOpts.missingMaterial = pp::MissingMaterialPolicy::Skip;

    // 13A: StrictStock1001 (default) reports missedGroup=1 and binds G0->sty_f, G2->sty_f_a.
    {
        const pp::PlacedModelScene scene =
            pp::assemblePlacedModels({placement}, ssmCorpus, stxCorpus, strictOpts, &catalog);
        check(scene.instances.size() == 1u &&
                  scene.instances[0].status == pp::PlacedModelStatus::Assembled,
              "13A: strict assembled");
        const auto& rep = scene.instances[0];
        check(rep.explicitGroupSkinOverridesApplied == 2u &&
                  rep.explicitGroupSkinOverridesMissedGroup == 1u &&
                  rep.explicitGroupSkinOverridesUnresolvedTexture == 0u &&
                  rep.explicitGroupSkinOverridesHiddenOrEmptyGroup == 0u &&
                  rep.explicitGroupSkinOverridesRedundantAbsentGroup == 0u,
              "13A: strict instance override counters");
        const pp::PlacedModelMissedBindingsSummary missed =
            pp::summarizePlacedModelMissedBindings(scene);
        check(missed.explicitSkinOverridesMissedGroup == 1u &&
                  missed.explicitSkinOverridesRedundantAbsentGroup == 0u &&
                  missed.missedExplicitSkinBindings == 1u &&
                  missed.missedSkinGroups == 1u,
              "13A: strict missed bindings summary");
        const pp::PlacedModelBatch* b0 = findBatchByMaterialGroup(scene, 0u);
        const pp::PlacedModelBatch* b2 = findBatchByMaterialGroup(scene, 2u);
        check(b0 != nullptr && b2 != nullptr && scene.batches.size() == 2u,
              "13A: only body and frills_alpha batches emitted");
        check(findTextureRequestFilenameById(scene, b0->batch.texture.id) == "sty_f.stx" &&
                  b0->pass == pp::ModelRenderPass::Opaque,
              "13A: G0 bound to opaque sty_f.stx");
        check(findTextureRequestFilenameById(scene, b2->batch.texture.id) == "sty_f_a.stx" &&
                  b2->pass == pp::ModelRenderPass::AlphaBlend,
              "13A: G2 bound to alpha sty_f_a.stx");
    }

    // 13B: ResolveCorroboratedStockDiscrepancies classifies redundant absent 'frills' cleanly
    //      with 0 missed bindings and never clobbers G2 'frills_alpha'.
    pp::PlacedModelAssemblyOptions resolvedOpts = strictOpts;
    resolvedOpts.explicitGroupSkinPolicy =
        pp::ExplicitGroupSkinOverridePolicy::ResolveCorroboratedStockDiscrepancies;
    {
        const pp::PlacedModelScene scene =
            pp::assemblePlacedModels({placement}, ssmCorpus, stxCorpus, resolvedOpts, &catalog);
        check(scene.instances.size() == 1u &&
                  scene.instances[0].status == pp::PlacedModelStatus::Assembled,
              "13B: resolved assembled");
        const auto& rep = scene.instances[0];
        check(rep.explicitGroupSkinOverridesApplied == 2u &&
                  rep.explicitGroupSkinOverridesMissedGroup == 0u &&
                  rep.explicitGroupSkinOverridesUnresolvedTexture == 0u &&
                  rep.explicitGroupSkinOverridesHiddenOrEmptyGroup == 0u &&
                  rep.explicitGroupSkinOverridesRedundantAbsentGroup == 1u,
              "13B: resolved instance counters classify frills as redundant absent group");
        check(scene.stats.explicitGroupSkinOverridesMissedGroup == 0u &&
                  scene.stats.explicitGroupSkinOverridesRedundantAbsentGroup == 1u,
              "13B: scene stats reflect redundant absent group");
        const pp::PlacedModelMissedBindingsSummary missed =
            pp::summarizePlacedModelMissedBindings(scene);
        check(missed.explicitSkinOverridesMissedGroup == 0u &&
                  missed.explicitSkinOverridesRedundantAbsentGroup == 1u &&
                  missed.missedExplicitSkinBindings == 0u &&
                  missed.missedSkinGroups == 0u,
              "13B: resolved missed bindings summary is zero-miss");
        const pp::PlacedModelBatch* b0 = findBatchByMaterialGroup(scene, 0u);
        const pp::PlacedModelBatch* b2 = findBatchByMaterialGroup(scene, 2u);
        check(b0 != nullptr && b2 != nullptr && scene.batches.size() == 2u,
              "13B: only body and frills_alpha batches emitted");
        check(findTextureRequestFilenameById(scene, b0->batch.texture.id) == "sty_f.stx" &&
                  b0->pass == pp::ModelRenderPass::Opaque,
              "13B: G0 bound to opaque sty_f.stx");
        check(findTextureRequestFilenameById(scene, b2->batch.texture.id) == "sty_f_a.stx" &&
                  b2->pass == pp::ModelRenderPass::AlphaBlend,
              "13B: G2 preserved as alpha sty_f_a.stx (frills not aliased)");

        const pp::PlacedModelScene merged = pp::mergeStaticPlacedModelBatches(scene);
        check(merged.stats.explicitGroupSkinOverridesRedundantAbsentGroup == 1u &&
                  merged.stats.explicitGroupSkinOverridesMissedGroup == 0u,
              "13B: mergeStaticPlacedModelBatches preserves redundant absent accounting");
    }

    // 13C: Negative fail-closed cases under ResolveCorroboratedStockDiscrepancies.
    {
        // (i) Visible group frills_alpha NOT overridden -> absent 'frills' MUST remain missed.
        pp::PlacedModelSpec uncovered = placement;
        uncovered.groupSkinOverrides = {
            pp::PlacedModelGroupSkinOverride{"body", "FemaleDinos-sty_f--24-0"},
            pp::PlacedModelGroupSkinOverride{"frills", "FemaleDinos-sty_f--24-0"},
        };
        const pp::PlacedModelScene scene =
            pp::assemblePlacedModels({uncovered}, ssmCorpus, stxCorpus, resolvedOpts, &catalog);
        check(scene.instances[0].explicitGroupSkinOverridesApplied == 1u &&
                  scene.instances[0].explicitGroupSkinOverridesMissedGroup == 1u &&
                  scene.instances[0].explicitGroupSkinOverridesRedundantAbsentGroup == 0u &&
                  pp::summarizePlacedModelMissedBindings(scene).missedSkinGroups == 1u,
              "13C(i): uncovered visible group keeps absent frills as real miss");
    }
    {
        // (ii) Absent 'frills' references a different valid texture -> MUST remain missed AND
        //      must NOT queue that unused texture into scene.textureRequests.
        pp::PlacedModelSpec diffTex = placement;
        diffTex.groupSkinOverrides = {
            pp::PlacedModelGroupSkinOverride{"body", "FemaleDinos-sty_f--24-0"},
            pp::PlacedModelGroupSkinOverride{"frills", "FemaleDinos-other_unused--24-0"},
            pp::PlacedModelGroupSkinOverride{"frills_alpha", "FemaleDinos-sty_f_a--24-0"},
        };
        const pp::PlacedModelScene scene =
            pp::assemblePlacedModels({diffTex}, ssmCorpus, stxCorpus, resolvedOpts, &catalog);
        check(scene.instances[0].explicitGroupSkinOverridesMissedGroup == 1u &&
                  scene.instances[0].explicitGroupSkinOverridesRedundantAbsentGroup == 0u &&
                  pp::summarizePlacedModelMissedBindings(scene).missedSkinGroups == 1u,
              "13C(ii): absent group pointing to different valid texture stays missed");
        for (const pp::ModelTextureRequest& req : scene.textureRequests) {
            check(req.stxPath.filename().string() != "other_unused.stx",
                  "13C(ii): read-only redundancy probe must not pollute textureRequests");
        }
    }
    {
        // (iii) Absent 'frills' references an unresolved texture -> MUST remain missed.
        pp::PlacedModelSpec missingTex = placement;
        missingTex.groupSkinOverrides = {
            pp::PlacedModelGroupSkinOverride{"body", "FemaleDinos-sty_f--24-0"},
            pp::PlacedModelGroupSkinOverride{"frills", "FemaleDinos-does_not_exist--24-0"},
            pp::PlacedModelGroupSkinOverride{"frills_alpha", "FemaleDinos-sty_f_a--24-0"},
        };
        const pp::PlacedModelScene scene =
            pp::assemblePlacedModels({missingTex}, ssmCorpus, stxCorpus, resolvedOpts, &catalog);
        check(scene.instances[0].explicitGroupSkinOverridesMissedGroup == 1u &&
                  scene.instances[0].explicitGroupSkinOverridesRedundantAbsentGroup == 0u,
              "13C(iii): absent group with unresolved texture stays missed");
    }
    {
        // (iv) Unsafe control character in group name -> MUST remain missed.
        pp::PlacedModelSpec unsafeGrp = placement;
        unsafeGrp.groupSkinOverrides = {
            pp::PlacedModelGroupSkinOverride{"body", "FemaleDinos-sty_f--24-0"},
            pp::PlacedModelGroupSkinOverride{std::string("frills\x01"), "FemaleDinos-sty_f--24-0"},
            pp::PlacedModelGroupSkinOverride{"frills_alpha", "FemaleDinos-sty_f_a--24-0"},
        };
        const pp::PlacedModelScene scene =
            pp::assemblePlacedModels({unsafeGrp}, ssmCorpus, stxCorpus, resolvedOpts, &catalog);
        check(scene.instances[0].explicitGroupSkinOverridesMissedGroup == 1u &&
                  scene.instances[0].explicitGroupSkinOverridesRedundantAbsentGroup == 0u,
              "13C(iv): unsafe group name stays missed");
    }
}

// ---------------------------------------------------------------------------
// Test 14: Female Troodon Corroborated Kind-24 Embedded-Stem Fallback & Guards
// ---------------------------------------------------------------------------

void testExplicitGroupSkinOverridesFemaleTroodonCorroboratedEmbeddedStem() {
    TempDirGuard tmp("troodon_embedded");
    const fs::path modelDir = tmp.path() / "models";
    const fs::path stxDir = tmp.path() / "stx";

    // Mirror troodon.SSM layout:
    //   G0 "Body"          (male: tro_m.stx, female: tro_f.stx, holo: tro_h.stx)
    //   G1 "Teeth & Claws" (male: uta_m_head_a.stx, female: uta_m_head_a.stx, holo: uta_h_head.stx)
    //   G2 "Normal"        (0x08 hidden anchor)
    SyntheticSsmSpec troSpec{};
    troSpec.vertices = {
        pp::Point{0.0f, 0.0f, 0.0f},
        pp::Point{1.0f, 0.0f, 0.0f},
        pp::Point{0.0f, 1.0f, 0.0f},
        pp::Point{0.0f, 0.0f, 1.0f},
        pp::Point{0.1f, 0.25f, 0.0f},
        pp::Point{-0.1f, 0.25f, 0.0f},
        pp::Point{0.0f, 1.0f, 0.0f},
    };
    troSpec.tris = {
        SyntheticSsmTri{{0u, 1u, 2u}, 0u}, // G0 Body
        SyntheticSsmTri{{0u, 2u, 3u}, 1u}, // G1 Teeth & Claws
        SyntheticSsmTri{{5u, 6u, 0u}, 2u}, // G2 Normal
        SyntheticSsmTri{{4u, 0u, 6u}, 2u}, // G2 Normal
    };
    troSpec.materials = {
        "file;tro_m.stx",
        "file;tro_f.stx",
        "file;tro_h.stx",
        "file;uta_m_head_a.stx",
        "file;uta_h_head.stx",
    };
    troSpec.groups = {
        SyntheticSsmGroup{0x02u, 0u, "Body", 1u, {{0u, "male"}, {1u, "female"}, {2u, "holo"}}},
        SyntheticSsmGroup{0x02u, 0u, "Teeth & Claws", 1u,
                          {{3u, "male"}, {3u, "female"}, {4u, "holo"}}},
        SyntheticSsmGroup{0x08u, 0u, "Normal", 1u, {}},
    };
    writeFileBytes(modelDir / "troodon.ssm", buildSyntheticSsm(troSpec));

    // Direct helper tests on pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key.
    {
        const pp::Model troModel = makeModelFromSpec(troSpec);
        check(pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                  troModel, 1u, "FemaleDinos-uta_m_head_a--24-0") == std::optional<unsigned>(3u),
              "14-helper: 2-part Troodon key matches G1 matId 3");
        check(pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                  troModel, 1u, "femaledinos-UTA_M_HEAD_A--24-0") == std::optional<unsigned>(3u),
              "14-helper: case-insensitive 2-part key matches G1 matId 3");
        check(pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                  troModel, 1u, "HologramDinos-uta_h_head-sub-24-0") == std::optional<unsigned>(4u),
              "14-helper: 3-part key matches G1 matId 4");
        check(!pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                   troModel, 0u, "FemaleDinos-uta_m_head_a--24-0").has_value(),
              "14-helper: wrong group does not match");
        check(!pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                   troModel, 1u, "FemaleDinos-uta_f_head_a--24-0").has_value(),
              "14-helper: unembedded stem does not match");
        check(!pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                   troModel, 1u, "uta_m_head_a.stx").has_value(),
              "14-helper: non-kind-24 ref rejected");
        check(!pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                   troModel, 1u, "FemaleDinos-none--24-0").has_value(),
              "14-helper: none item rejected");
        check(!pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                   troModel, 1u, "FemaleDinos-../uta_m_head_a--24-0").has_value(),
              "14-helper: traversal in item rejected");
        check(!pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                   troModel, 1u, "Female/Dinos-uta_m_head_a--24-0").has_value(),
              "14-helper: path separator in category rejected");
        check(!pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                   troModel, 1u, "FemaleDinos-uta_h_head-bad/sub-24-0").has_value(),
              "14-helper: path separator in subdir rejected");
        check(!pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                   troModel, 99u, "FemaleDinos-uta_m_head_a--24-0").has_value(),
              "14-helper: out-of-range groupIndex rejected");

        // Preferred category label disambiguation vs ambiguous distinct material IDs.
        SyntheticSsmSpec ambSpec{};
        ambSpec.vertices = {
            pp::Point{0.0f, 0.0f, 0.0f},
            pp::Point{1.0f, 0.0f, 0.0f},
            pp::Point{0.0f, 1.0f, 0.0f},
        };
        ambSpec.tris = {SyntheticSsmTri{{0u, 1u, 2u}, 0u}};
        ambSpec.materials = {
            "file;a\\same_stem.stx",
            "file;b\\same_stem.stx",
            "file;c\\same_stem.stx",
        };
        ambSpec.groups = {
            SyntheticSsmGroup{0x02u, 0u, "Body", 1u, {{0u, "male"}, {1u, "female"}}},
        };
        const pp::Model prefModel = makeModelFromSpec(ambSpec);
        check(pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                  prefModel, 0u, "FemaleDinos-same_stem--24-0") == std::optional<unsigned>(1u),
              "14-helper: FemaleDinos prefers embedded 'female' skin label");
        check(!pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                   prefModel, 0u, "OtherCat-same_stem--24-0").has_value(),
              "14-helper: ambiguous distinct matIds without preferred label fail closed");

        ambSpec.groups[0].skins.push_back({2u, "female"});
        const pp::Model ambFemaleModel = makeModelFromSpec(ambSpec);
        check(!pp::findCorroboratedEmbeddedGroupSkinMaterialForKind24Key(
                   ambFemaleModel, 0u, "FemaleDinos-same_stem--24-0").has_value(),
              "14-helper: duplicate preferred 'female' skins with distinct matIds fail closed");
    }

    // Auxiliary model for corrupt-catalog-STEX and ambiguous-catalog-key fail-closed tests.
    SyntheticSsmSpec guardSpec{};
    guardSpec.vertices = {
        pp::Point{0.0f, 0.0f, 0.0f},
        pp::Point{1.0f, 0.0f, 0.0f},
        pp::Point{0.0f, 1.0f, 0.0f},
    };
    guardSpec.tris = {SyntheticSsmTri{{0u, 1u, 2u}, 0u}};
    guardSpec.materials = {
        "file;valid_embed.stx",
        "file;dup_ambig.stx",
    };
    guardSpec.groups = {
        SyntheticSsmGroup{0x02u, 0u, "Body", 1u, {{0u, "female"}, {1u, "holo"}}},
    };
    writeFileBytes(modelDir / "guard_model.ssm", buildSyntheticSsm(guardSpec));

    writeFileBytes(stxDir / "tro_m.stx", buildSyntheticStex4x4("888"));
    writeFileBytes(stxDir / "tro_f.stx", buildSyntheticStex4x4("888"));
    writeFileBytes(stxDir / "tro_h.stx", buildSyntheticStex4x4("888"));
    writeFileBytes(stxDir / "0169-uta_m_head_a.stx",
                   buildSyntheticStex4x4("8888", {{"TXT-RSAlphaBlend", "Yes"}}));
    writeFileBytes(stxDir / "uta_f_head_a.stx",
                   buildSyntheticStex4x4("8888", {{"TXT-RSAlphaBlend", "Yes"}}));
    writeFileBytes(stxDir / "uta_h_head.stx", buildSyntheticStex4x4("888"));
    writeFileBytes(stxDir / "valid_embed.stx", buildSyntheticStex4x4("888"));
    writeFileBytes(stxDir / "dup_ambig.stx", buildSyntheticStex4x4("888"));
    writeFileBytes(stxDir / "corrupt_override.stx", std::vector<char>{'S', 'T', 'E', 'X'});

    // Mirror Dino.cat: has FemaleDinos-tro_f and FemaleDinos-uta_f_head_a,
    // intentionally OMITTING FemaleDinos-uta_m_head_a.
    SyntheticCatalogBuilder cb{};
    cb.begin(5u);
    cb.emitKind24("FemaleDinos", "tro_f", "", {"textures\\dinos\\tro_f.stx"});
    cb.emitKind24("FemaleDinos", "uta_f_head_a", "", {"textures\\dinos\\uta_f_head_a.stx"});
    cb.emitKind24("FemaleDinos", "valid_embed", "", {"textures\\dinos\\corrupt_override.stx"});
    cb.emitKind24("HologramDinos", "dup_ambig", "", {"textures\\dinos\\tro_m.stx"});
    cb.emitKind24("HologramDinos", "dup_ambig", "", {"textures\\dinos\\tro_f.stx"});
    const pp::Catalog catalog = cb.finish();

    const pp::SsmModelCorpus ssmCorpus = pp::scanFlatSsmFolder(modelDir);
    const pp::StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(stxDir);

    // Stock Dinosaurs.sss female Troodon overrides (L835-842).
    pp::PlacedModelSpec placement{};
    placement.model = "troodon.ssm";
    placement.kind = "dinosaur";
    placement.groupSkinOverrides = {
        pp::PlacedModelGroupSkinOverride{"body", "FemaleDinos-tro_f--24-0"},
        pp::PlacedModelGroupSkinOverride{"Teeth & Claws", "FemaleDinos-uta_m_head_a--24-0"},
    };

    pp::PlacedModelAssemblyOptions strictOpts{};
    strictOpts.groupVisibility = pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
    strictOpts.missingMaterial = pp::MissingMaterialPolicy::Skip;

    // 14A: StrictStock1001 reports unresolvedTexture=1 on Teeth & Claws while leaving G1 on default.
    {
        const pp::PlacedModelScene scene =
            pp::assemblePlacedModels({placement}, ssmCorpus, stxCorpus, strictOpts, &catalog);
        check(scene.instances.size() == 1u &&
                  scene.instances[0].status == pp::PlacedModelStatus::Assembled,
              "14A: strict assembled");
        const auto& rep = scene.instances[0];
        check(rep.explicitGroupSkinOverridesApplied == 1u &&
                  rep.explicitGroupSkinOverridesEmbeddedMatched == 0u &&
                  rep.explicitGroupSkinOverridesMissedGroup == 0u &&
                  rep.explicitGroupSkinOverridesUnresolvedTexture == 1u,
              "14A: strict instance counters");
        check(pp::summarizePlacedModelMissedBindings(scene).missedSkinGroups == 1u,
              "14A: strict missedSkinGroups == 1");
        const pp::PlacedModelBatch* b0 = findBatchByMaterialGroup(scene, 0u);
        const pp::PlacedModelBatch* b1 = findBatchByMaterialGroup(scene, 1u);
        check(b0 != nullptr && b1 != nullptr && scene.batches.size() == 2u,
              "14A: Body and Teeth & Claws emitted");
        check(findTextureRequestFilenameById(scene, b0->batch.texture.id) == "tro_f.stx",
              "14A: G0 bound to tro_f.stx");
        check(findTextureRequestFilenameById(scene, b1->batch.texture.id) == "0169-uta_m_head_a.stx",
              "14A: G1 remains on default 0169-uta_m_head_a.stx");
    }

    // 14B: ResolveCorroboratedStockDiscrepancies binds corroborated embedded uta_m_head_a.stx
    //      with 0 missed bindings (and never rewrites to uta_f_head_a.stx).
    pp::PlacedModelAssemblyOptions resolvedOpts = strictOpts;
    resolvedOpts.explicitGroupSkinPolicy =
        pp::ExplicitGroupSkinOverridePolicy::ResolveCorroboratedStockDiscrepancies;
    {
        const pp::PlacedModelScene scene =
            pp::assemblePlacedModels({placement}, ssmCorpus, stxCorpus, resolvedOpts, &catalog);
        check(scene.instances.size() == 1u &&
                  scene.instances[0].status == pp::PlacedModelStatus::Assembled,
              "14B: resolved assembled");
        const auto& rep = scene.instances[0];
        check(rep.explicitGroupSkinOverridesApplied == 2u &&
                  rep.explicitGroupSkinOverridesEmbeddedMatched == 1u &&
                  rep.explicitGroupSkinOverridesMissedGroup == 0u &&
                  rep.explicitGroupSkinOverridesUnresolvedTexture == 0u &&
                  rep.explicitGroupSkinOverridesRedundantAbsentGroup == 0u &&
                  rep.matchedGroupSkins == 1u &&
                  rep.externalSkinOverrides == 1u,
              "14B: resolved instance counters");
        const pp::PlacedModelMissedBindingsSummary missed =
            pp::summarizePlacedModelMissedBindings(scene);
        check(missed.missedExplicitSkinBindings == 0u && missed.missedSkinGroups == 0u,
              "14B: zero missed bindings");
        const pp::PlacedModelBatch* b0 = findBatchByMaterialGroup(scene, 0u);
        const pp::PlacedModelBatch* b1 = findBatchByMaterialGroup(scene, 1u);
        check(b0 != nullptr && b1 != nullptr && scene.batches.size() == 2u,
              "14B: Body and Teeth & Claws emitted");
        check(findTextureRequestFilenameById(scene, b0->batch.texture.id) == "tro_f.stx" &&
                  b0->pass == pp::ModelRenderPass::Opaque,
              "14B: G0 bound to tro_f.stx");
        check(findTextureRequestFilenameById(scene, b1->batch.texture.id) == "0169-uta_m_head_a.stx" &&
                  b1->pass == pp::ModelRenderPass::AlphaBlend,
              "14B: G1 bound to corroborated embedded 0169-uta_m_head_a.stx");
    }

    // 14C: Negative fail-closed checks under ResolveCorroboratedStockDiscrepancies.
    {
        // (i) Missing catalog key whose stem is NOT embedded on G1 stays unresolved.
        pp::PlacedModelSpec badStem = placement;
        badStem.groupSkinOverrides = {
            pp::PlacedModelGroupSkinOverride{"body", "FemaleDinos-tro_f--24-0"},
            pp::PlacedModelGroupSkinOverride{"Teeth & Claws", "FemaleDinos-missing_stem--24-0"},
        };
        const pp::PlacedModelScene scene =
            pp::assemblePlacedModels({badStem}, ssmCorpus, stxCorpus, resolvedOpts, &catalog);
        check(scene.instances[0].explicitGroupSkinOverridesApplied == 1u &&
                  scene.instances[0].explicitGroupSkinOverridesUnresolvedTexture == 1u &&
                  pp::summarizePlacedModelMissedBindings(scene).missedSkinGroups == 1u,
              "14C(i): unembedded missing stem stays unresolved");
    }
    {
        // (ii) Catalog key resolves to a corrupt STEX -> MUST NOT fall back to embedded stem.
        pp::PlacedModelSpec corruptPlace{};
        corruptPlace.model = "guard_model.ssm";
        corruptPlace.kind = "dinosaur";
        corruptPlace.groupSkinOverrides = {
            pp::PlacedModelGroupSkinOverride{"Body", "FemaleDinos-valid_embed--24-0"},
        };
        const pp::PlacedModelScene scene =
            pp::assemblePlacedModels({corruptPlace}, ssmCorpus, stxCorpus, resolvedOpts, &catalog);
        check(scene.instances[0].explicitGroupSkinOverridesApplied == 0u &&
                  scene.instances[0].explicitGroupSkinOverridesEmbeddedMatched == 0u &&
                  scene.instances[0].explicitGroupSkinOverridesUnresolvedTexture == 1u,
              "14C(ii): corrupt catalog STEX is not masked by embedded fallback");
    }
    {
        // (iii) Ambiguous catalog key -> MUST NOT fall back to embedded stem.
        pp::PlacedModelSpec ambPlace{};
        ambPlace.model = "guard_model.ssm";
        ambPlace.kind = "dinosaur";
        ambPlace.groupSkinOverrides = {
            pp::PlacedModelGroupSkinOverride{"Body", "HologramDinos-dup_ambig--24-0"},
        };
        const pp::PlacedModelScene scene =
            pp::assemblePlacedModels({ambPlace}, ssmCorpus, stxCorpus, resolvedOpts, &catalog);
        check(scene.instances[0].explicitGroupSkinOverridesApplied == 0u &&
                  scene.instances[0].explicitGroupSkinOverridesEmbeddedMatched == 0u &&
                  scene.instances[0].explicitGroupSkinOverridesUnresolvedTexture == 1u,
              "14C(iii): ambiguous catalog key fails closed");
    }
}

// ---------------------------------------------------------------------------
// Test 15: Quetzalcoatlus Female/Holo Slot-02 'none' Sentinel & Policy Checks
// ---------------------------------------------------------------------------

void testExplicitGroupSkinOverridesQuetzalcoatlusAndPolicyValidation() {
    TempDirGuard tmp("quetzalcoatlus_skins");
    const fs::path modelDir = tmp.path() / "models";
    const fs::path stxDir = tmp.path() / "stx";

    // Mirror quetzalcoatlus.SSM layout:
    //   G0 "body"   (0x02 visible, que_m_body.stx)
    //   G1 "wings"  (0x02 visible, que_m_wings.stx)
    //   G2 "Normal" (0x08 hidden anchor)
    SyntheticSsmSpec spec{};
    spec.vertices = {
        pp::Point{0.0f, 0.0f, 0.0f},
        pp::Point{1.0f, 0.0f, 0.0f},
        pp::Point{0.0f, 1.0f, 0.0f},
        pp::Point{0.0f, 0.0f, 1.0f},
        pp::Point{0.1f, 0.25f, 0.0f},
        pp::Point{-0.1f, 0.25f, 0.0f},
        pp::Point{0.0f, 1.0f, 0.0f},
    };
    spec.tris = {
        SyntheticSsmTri{{0u, 1u, 2u}, 0u}, // G0 body
        SyntheticSsmTri{{0u, 2u, 3u}, 1u}, // G1 wings
        SyntheticSsmTri{{5u, 6u, 0u}, 2u}, // G2 Normal
        SyntheticSsmTri{{4u, 0u, 6u}, 2u}, // G2 Normal
    };
    spec.materials = {
        "file;que_m_body.stx",
        "file;que_m_wings.stx",
    };
    spec.groups = {
        SyntheticSsmGroup{0x02u, 0u, "body", 1u, {{0u, "male"}}},
        SyntheticSsmGroup{0x02u, 0u, "wings", 1u, {{1u, "male"}}},
        SyntheticSsmGroup{0x08u, 0u, "Normal", 1u, {}},
    };
    writeFileBytes(modelDir / "quetzalcoatlus.ssm", buildSyntheticSsm(spec));

    writeFileBytes(stxDir / "que_m_body.stx", buildSyntheticStex4x4("888"));
    writeFileBytes(stxDir / "que_m_wings.stx",
                   buildSyntheticStex4x4("8888", {{"TXT-RSAlphaBlend", "Yes"}}));
    writeFileBytes(stxDir / "que_f_body.stx", buildSyntheticStex4x4("888"));
    writeFileBytes(stxDir / "que_f_wings.stx",
                   buildSyntheticStex4x4("8888", {{"TXT-RSAlphaBlend", "Yes"}}));
    const std::vector<std::pair<std::string, std::string>> holoTags = {
        {"TXT-RSAlphaBlend", "Yes"},
        {"TXT-RSSrcBlend", "One"},
        {"TXT-RSDstBlend", "One"},
        {"TXT-RSFog", "No"},
    };
    writeFileBytes(stxDir / "que_h_body.stx", buildSyntheticStex4x4("888", holoTags));
    writeFileBytes(stxDir / "que_h_wings.stx", buildSyntheticStex4x4("888", holoTags));

    SyntheticCatalogBuilder cb{};
    cb.begin(4u);
    cb.emitKind24("FemaleDinos", "que_f_body", "", {"textures\\dinos\\que_f_body.stx"});
    cb.emitKind24("FemaleDinos", "que_f_wings", "", {"textures\\dinos\\que_f_wings.stx"});
    cb.emitKind24("HologramDinos", "que_h_body", "", {"textures\\dinos\\que_h_body.stx"});
    cb.emitKind24("HologramDinos", "que_h_wings", "", {"textures\\dinos\\que_h_wings.stx"});
    const pp::Catalog catalog = cb.finish();

    const pp::SsmModelCorpus ssmCorpus = pp::scanFlatSsmFolder(modelDir);
    const pp::StxTextureCorpus stxCorpus = pp::scanFlatStxTextureFolder(stxDir);

    const std::array<pp::ExplicitGroupSkinOverridePolicy, 2> policies = {
        pp::ExplicitGroupSkinOverridePolicy::StrictStock1001,
        pp::ExplicitGroupSkinOverridePolicy::ResolveCorroboratedStockDiscrepancies,
    };

    for (pp::ExplicitGroupSkinOverridePolicy policy : policies) {
        pp::PlacedModelAssemblyOptions opts{};
        opts.groupVisibility = pp::ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
        opts.missingMaterial = pp::MissingMaterialPolicy::Skip;
        opts.explicitGroupSkinPolicy = policy;
        opts.fog.enabled = true;
        opts.fog.start = 100.0f;
        opts.fog.end = 500.0f;

        // 15A: Female Quetzalcoatlus (wings + body + unused slot02 sentinel) has zero misses
        //      and preserves caller fog on opaque/alpha batches.
        {
            pp::PlacedModelSpec femalePlace{};
            femalePlace.model = "quetzalcoatlus.ssm";
            femalePlace.kind = "dinosaur";
            femalePlace.groupSkinOverrides = {
                pp::PlacedModelGroupSkinOverride{"wings", "FemaleDinos-que_f_wings--24-0"},
                pp::PlacedModelGroupSkinOverride{"body", "FemaleDinos-que_f_body--24-0"},
                pp::PlacedModelGroupSkinOverride{"none", "none"},
            };
            const pp::PlacedModelScene scene =
                pp::assemblePlacedModels({femalePlace}, ssmCorpus, stxCorpus, opts, &catalog);
            check(scene.instances.size() == 1u &&
                      scene.instances[0].status == pp::PlacedModelStatus::Assembled,
                  "15A: female Quetzalcoatlus assembled");
            const auto& rep = scene.instances[0];
            check(rep.explicitGroupSkinOverridesApplied == 2u &&
                      rep.explicitGroupSkinOverridesMissedGroup == 0u &&
                      rep.explicitGroupSkinOverridesUnresolvedTexture == 0u &&
                      rep.explicitGroupSkinOverridesRedundantAbsentGroup == 0u &&
                      pp::summarizePlacedModelMissedBindings(scene).missedSkinGroups == 0u,
                  "15A: female Quetzalcoatlus zero misses under both policies");
            const pp::PlacedModelBatch* b0 = findBatchByMaterialGroup(scene, 0u);
            const pp::PlacedModelBatch* b1 = findBatchByMaterialGroup(scene, 1u);
            check(b0 != nullptr && b1 != nullptr && scene.batches.size() == 2u,
                  "15A: body and wings batches emitted");
            check(findTextureRequestFilenameById(scene, b0->batch.texture.id) == "que_f_body.stx" &&
                      b0->pass == pp::ModelRenderPass::Opaque && b0->batch.fog.enabled,
                  "15A: G0 bound to que_f_body.stx with fog enabled");
            check(findTextureRequestFilenameById(scene, b1->batch.texture.id) == "que_f_wings.stx" &&
                      b1->pass == pp::ModelRenderPass::AlphaBlend && b1->batch.fog.enabled,
                  "15A: G1 bound to que_f_wings.stx with fog enabled");
        }

        // 15B: Hologram Quetzalcoatlus including stock Dinosaurs.sss slot02 ("none"/"") +
        //      HoloSkin02 skips slot02 cleanly with zero misses and preserves additive + TXT-RSFog=No.
        {
            pp::PlacedModelSpec holoPlace{};
            holoPlace.model = "quetzalcoatlus.ssm";
            holoPlace.kind = "dinosaur";
            holoPlace.groupSkinOverrides = {
                pp::PlacedModelGroupSkinOverride{"wings", "HologramDinos-que_h_wings--24-0"},
                pp::PlacedModelGroupSkinOverride{"body", "HologramDinos-que_h_body--24-0"},
                pp::PlacedModelGroupSkinOverride{"none", "HologramDinos-que_h_wings--24-0"},
                pp::PlacedModelGroupSkinOverride{"", "HologramDinos-que_h_wings--24-0"},
            };
            const pp::PlacedModelScene scene =
                pp::assemblePlacedModels({holoPlace}, ssmCorpus, stxCorpus, opts, &catalog);
            check(scene.instances.size() == 1u &&
                      scene.instances[0].status == pp::PlacedModelStatus::Assembled,
                  "15B: holo Quetzalcoatlus assembled");
            const auto& rep = scene.instances[0];
            check(rep.explicitGroupSkinOverridesApplied == 2u &&
                      rep.explicitGroupSkinOverridesMissedGroup == 0u &&
                      rep.explicitGroupSkinOverridesUnresolvedTexture == 0u &&
                      rep.explicitGroupSkinOverridesRedundantAbsentGroup == 0u &&
                      pp::summarizePlacedModelMissedBindings(scene).missedSkinGroups == 0u,
                  "15B: holo Quetzalcoatlus skips none/empty slot02 with zero misses");
            check(scene.stats.batchesAdditiveBlend == 2u && scene.batches.size() == 2u,
                  "15B: both holo batches are additive");
            for (const pp::PlacedModelBatch& pmb : scene.batches) {
                check(pmb.usesAdditiveBlend && !pmb.materialFogEnabled && !pmb.batch.fog.enabled,
                      "15B: holo batch preserves additive blend and TXT-RSFog=No");
            }
        }
    }

    // 15C: Invalid ExplicitGroupSkinOverridePolicy enum value throws.
    {
        pp::PlacedModelAssemblyOptions invalidOpts{};
        invalidOpts.explicitGroupSkinPolicy =
            static_cast<pp::ExplicitGroupSkinOverridePolicy>(99u);
        expectThrowsRuntime(
            [&] {
                (void)pp::assemblePlacedModels(
                    std::vector<pp::PlacedModelSpec>{}, ssmCorpus, stxCorpus, invalidOpts, &catalog);
            },
            "15C: invalid ExplicitGroupSkinOverridePolicy rejected");
    }
}

} // namespace

void* operator new(std::size_t size) {
    return allocateWithScopedFailure(size);
}

void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
    try {
        return allocateWithScopedFailure(size);
    } catch (...) {
        return nullptr;
    }
}

void* operator new[](std::size_t size) {
    return allocateWithScopedFailure(size);
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
    try {
        return allocateWithScopedFailure(size);
    } catch (...) {
        return nullptr;
    }
}

void operator delete(void* ptr) noexcept {
    std::free(ptr);
}

void operator delete(void* ptr, std::size_t) noexcept {
    std::free(ptr);
}

void operator delete(void* ptr, const std::nothrow_t&) noexcept {
    std::free(ptr);
}

void operator delete[](void* ptr) noexcept {
    std::free(ptr);
}

void operator delete[](void* ptr, std::size_t) noexcept {
    std::free(ptr);
}

void operator delete[](void* ptr, const std::nothrow_t&) noexcept {
    std::free(ptr);
}

int main() {
    try {
        testAxisRemapHandednessAndWinding();
        testStockAnchorTemplates();
        testArbitraryTiltedRolledAnchorEulerParity();
        testNormalAnchorFlags0Gate();
        testDegenerateTri0NormalAndVerticalSpines();
        testTieBreakYawAndGroundingComposition();
        testFrustumPlaneExtractionAndConservativeBoundsClassification();
        testVisibilityCacheCullingZeroCopyReuseAndFrameZeroEquivalence();
        testVisibilityCacheOverflowSplittingAndValidation();
        testVisibilityCacheFogReuseNonFiniteVerticesAndOrder();
        testVisibilityCacheHiddenBucketReuseAndSubsetRebuild();
        testVisibilityCacheInterruptedRebuildRollbackAndRetry();
        testExplicitGroupSkinOverridesFemaleStyracosaurusFrills();
        testExplicitGroupSkinOverridesFemaleTroodonCorroboratedEmbeddedStem();
        testExplicitGroupSkinOverridesQuetzalcoatlusAndPolicyValidation();
        std::cout << "placed_models_tests: ALL PASSED\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: " << ex.what() << "\n";
        return 1;
    }
}
