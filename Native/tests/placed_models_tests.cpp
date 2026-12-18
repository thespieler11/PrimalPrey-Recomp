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
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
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

} // namespace

int main() {
    try {
        testAxisRemapHandednessAndWinding();
        testStockAnchorTemplates();
        testArbitraryTiltedRolledAnchorEulerParity();
        testNormalAnchorFlags0Gate();
        testDegenerateTri0NormalAndVerticalSpines();
        testTieBreakYawAndGroundingComposition();
        std::cout << "placed_models_tests: ALL PASSED\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "FAIL: " << ex.what() << "\n";
        return 1;
    }
}
