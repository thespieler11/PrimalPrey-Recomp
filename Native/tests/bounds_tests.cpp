#include "assets.hpp"
#include "core/bounds.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using pp::Bounds;
using pp::ModelBounds;
using pp::Point;
using pp::Reader;
using pp::computeModelBounds;
using pp::require;

bool samePoint(Point a, Point b) noexcept {
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

void expectBounds(const Bounds& actual, Point expectedMin, Point expectedMax) {
    require(samePoint(actual.min, expectedMin) && samePoint(actual.max, expectedMax),
            "unexpected bounds");
}

template <class Action>
void expectInvalid(Action action) {
    try {
        action();
    } catch (const std::runtime_error&) {
        return;
    }
    throw std::runtime_error("malformed input accepted");
}

void checkClosedBoundary(const Bounds& box) {
    const float inf = std::numeric_limits<float>::infinity();
    const float nan = std::numeric_limits<float>::quiet_NaN();

    require(box.contains(box.min) && box.contains(box.max), "boundary corners not contained");
    require(box.contains({box.min.x, box.max.y, box.min.z}) &&
            box.contains({box.max.x, box.min.y, box.max.z}),
            "mixed corners not contained");

    require(!box.contains({std::nextafter(box.min.x, -inf), box.min.y, box.min.z}), "min.x open");
    require(!box.contains({std::nextafter(box.max.x, inf), box.max.y, box.max.z}), "max.x open");
    require(!box.contains({box.min.x, std::nextafter(box.min.y, -inf), box.min.z}), "min.y open");
    require(!box.contains({box.max.x, std::nextafter(box.max.y, inf), box.max.z}), "max.y open");
    require(!box.contains({box.min.x, box.min.y, std::nextafter(box.min.z, -inf)}), "min.z open");
    require(!box.contains({box.max.x, box.max.y, std::nextafter(box.max.z, inf)}), "max.z open");

    require(!box.contains({nan, box.min.y, box.min.z}), "NaN x accepted");
    require(!box.contains({box.min.x, nan, box.min.z}), "NaN y accepted");
    require(!box.contains({box.min.x, box.min.y, nan}), "NaN z accepted");
    require(!box.contains({inf, box.min.y, box.min.z}), "+inf x accepted");
    require(!box.contains({box.min.x, -inf, box.min.z}), "-inf y accepted");
    require(!box.contains({box.min.x, box.min.y, inf}), "+inf z accepted");
}

// Synthetic little-endian fixture builder for SSMO v1.
struct Bytes {
    std::vector<char> bytes;
    void u16(unsigned v) {
        bytes.push_back(static_cast<char>(v & 255u));
        bytes.push_back(static_cast<char>((v >> 8) & 255u));
    }
    void u32(unsigned v) { u16(v); u16(v >> 16); }
    void real(float v) {
        std::uint32_t bits = 0;
        std::memcpy(&bits, &v, sizeof bits);
        u32(bits);
    }
    void zero(unsigned n) { bytes.insert(bytes.end(), n, 0); }
    void text(const std::string& s) { bytes.insert(bytes.end(), s.begin(), s.end()); }
};

void testAsymmetricPositivesAndNegatives() {
    // Strictly positive, asymmetric across all axes (must not pull min toward origin).
    const std::vector<std::vector<Point>> positive = {{
        {1.5f, 10.25f, 100.5f},
        {4.25f, 12.75f, 103.0f},
        {2.0f, 15.5f, 101.25f},
    }};
    const ModelBounds pos = computeModelBounds(positive);
    require(pos.frames.size() == 1, "positive frame count");
    expectBounds(pos.frames[0], {1.5f, 10.25f, 100.5f}, {4.25f, 15.5f, 103.0f});
    expectBounds(pos.overall, {1.5f, 10.25f, 100.5f}, {4.25f, 15.5f, 103.0f});
    require(!pos.overall.contains({0.f, 0.f, 0.f}), "positive origin bias");
    require(pos.overall.contains({2.5f, 13.0f, 102.0f}), "positive interior");
    checkClosedBoundary(pos.overall);

    // Strictly negative, asymmetric across all axes (must not pull max toward origin).
    const std::vector<std::vector<Point>> negative = {{
        {-12.5f, -4.0f, -0.75f},
        {-3.25f, -9.5f, -2.5f},
        {-7.0f, -1.25f, -0.25f},
    }};
    const ModelBounds neg = computeModelBounds(negative);
    require(neg.frames.size() == 1, "negative frame count");
    expectBounds(neg.frames[0], {-12.5f, -9.5f, -2.5f}, {-3.25f, -1.25f, -0.25f});
    expectBounds(neg.overall, {-12.5f, -9.5f, -2.5f}, {-3.25f, -1.25f, -0.25f});
    require(!neg.overall.contains({0.f, 0.f, 0.f}), "negative origin bias");
    require(neg.overall.contains({-8.0f, -5.0f, -1.0f}), "negative interior");
    checkClosedBoundary(neg.overall);

    // Asymmetric mixed signs: X spans origin, Y strictly positive, Z strictly negative.
    const std::vector<std::vector<Point>> mixed = {{
        {-1.25f, 2.5f, -8.0f},
        {6.75f, 9.0f, -1.5f},
        {0.5f, 4.25f, -3.75f},
    }};
    const ModelBounds mix = computeModelBounds(mixed);
    require(mix.frames.size() == 1, "mixed frame count");
    expectBounds(mix.frames[0], {-1.25f, 2.5f, -8.0f}, {6.75f, 9.0f, -1.5f});
    expectBounds(mix.overall, {-1.25f, 2.5f, -8.0f}, {6.75f, 9.0f, -1.5f});
    require(!mix.overall.contains({0.f, 0.f, 0.f}), "mixed origin bias");
    require(mix.overall.contains({0.f, 5.0f, -4.0f}), "mixed interior");
    checkClosedBoundary(mix.overall);
}

void testSingletons() {
    const Point pPos{3.5f, 7.25f, 11.0f};
    const ModelBounds singlePos = computeModelBounds({{pPos}});
    require(singlePos.frames.size() == 1, "positive singleton count");
    expectBounds(singlePos.frames[0], pPos, pPos);
    expectBounds(singlePos.overall, pPos, pPos);
    require(!singlePos.overall.contains({0.f, 0.f, 0.f}), "singleton positive origin bias");
    checkClosedBoundary(singlePos.overall);

    const Point pNeg{-5.5f, -2.25f, -9.75f};
    const ModelBounds singleNeg = computeModelBounds({{pNeg, pNeg}});
    require(singleNeg.frames.size() == 1, "negative singleton count");
    expectBounds(singleNeg.frames[0], pNeg, pNeg);
    expectBounds(singleNeg.overall, pNeg, pNeg);
    require(!singleNeg.overall.contains({0.f, 0.f, 0.f}), "singleton negative origin bias");
    checkClosedBoundary(singleNeg.overall);

    // Multi-frame singletons.
    const ModelBounds multiSingle = computeModelBounds({
        {{-10.f, 4.f, 2.f}},
        {{-4.f, 9.f, 1.f}},
        {{-7.f, 6.f, 5.f}},
    });
    require(multiSingle.frames.size() == 3, "multi-frame singleton count");
    expectBounds(multiSingle.frames[0], {-10.f, 4.f, 2.f}, {-10.f, 4.f, 2.f});
    expectBounds(multiSingle.frames[1], {-4.f, 9.f, 1.f}, {-4.f, 9.f, 1.f});
    expectBounds(multiSingle.frames[2], {-7.f, 6.f, 5.f}, {-7.f, 6.f, 5.f});
    expectBounds(multiSingle.overall, {-10.f, 4.f, 1.f}, {-4.f, 9.f, 5.f});
    checkClosedBoundary(multiSingle.overall);
}

void testMultiFrameUnion() {
    const std::vector<std::vector<Point>> frames = {
        {{2.0f, -5.0f, 3.0f}, {5.0f, -2.0f, 6.0f}, {3.5f, -3.5f, 4.0f}},
        {{-4.0f, -1.0f, 1.0f}, {1.0f, 7.0f, 4.0f}, {-1.0f, 2.0f, 2.5f}},
        {{3.0f, -8.0f, 5.0f}, {9.0f, -3.0f, 12.0f}, {6.0f, -4.0f, 8.0f}},
    };
    const ModelBounds result = computeModelBounds(frames);
    require(result.frames.size() == 3, "multi-frame count");
    expectBounds(result.frames[0], {2.0f, -5.0f, 3.0f}, {5.0f, -2.0f, 6.0f});
    expectBounds(result.frames[1], {-4.0f, -1.0f, 1.0f}, {1.0f, 7.0f, 4.0f});
    expectBounds(result.frames[2], {3.0f, -8.0f, 5.0f}, {9.0f, -3.0f, 12.0f});
    expectBounds(result.overall, {-4.0f, -8.0f, 1.0f}, {9.0f, 7.0f, 12.0f});

    for (std::size_t i = 0; i < frames.size(); ++i) {
        checkClosedBoundary(result.frames[i]);
        for (Point v : frames[i]) {
            require(result.frames[i].contains(v), "frame missing own vertex");
            require(result.overall.contains(v), "overall missing frame vertex");
        }
    }
    checkClosedBoundary(result.overall);

    // Point inside overall union, outside frame 0 and frame 2.
    const Point onlyInFrame1{-3.0f, 6.0f, 2.0f};
    require(result.overall.contains(onlyInFrame1), "overall union miss");
    require(result.frames[1].contains(onlyInFrame1), "frame 1 miss");
    require(!result.frames[0].contains(onlyInFrame1), "frame 0 false positive");
    require(!result.frames[2].contains(onlyInFrame1), "frame 2 false positive");
}

void testSyntheticModelAllGroups() {
    // Minimal synthetic SSMO v1 with 2 groups, 2 frames, 4 vertices, 2 triangles.
    // A group byte of zero in frame 1 must not exclude vertices from the envelope.
    Bytes b;
    b.text("SSMO");
    b.u32(1);
    // vertices=4, triangles=2, materials=0, frames=2, clips=0, groups=2, modelTags=0
    for (unsigned n : {4u, 2u, 0u, 2u, 0u, 2u, 0u}) b.u16(n);
    // Triangle 0 in group 0: vertices 0,1,2
    b.u16(0); b.u16(1); b.u16(2); b.zero(26); b.u16(0); b.zero(2);
    // Triangle 1 in group 1: vertices 1,2,3
    b.u16(1); b.u16(2); b.u16(3); b.zero(26); b.u16(1); b.zero(2);
    // Frame 0: both group bytes 1
    b.zero(8); b.u16(2); b.text("f0");
    b.bytes.push_back(1); b.bytes.push_back(1);
    for (float n : {1.f, 2.f, 3.f, 2.f, 3.f, 4.f, 3.f, 4.f, 5.f, 4.f, 5.f, 6.f}) b.real(n);
    // Frame 1: group 1 byte set to 0, vertex 3 extends far outside group 0
    b.zero(8); b.u16(2); b.text("f1");
    b.bytes.push_back(1); b.bytes.push_back(0);
    for (float n : {1.f, 2.f, 3.f, 2.f, 3.f, 4.f, 3.f, 4.f, 5.f, 25.f, -15.f, 40.f}) b.real(n);
    // Two empty groups
    for (unsigned g = 0; g < 2; ++g) {
        b.zero(8); b.u16(0); b.u16(0); b.u16(0);
    }

    Reader reader(b.bytes);
    const pp::Model model(reader);
    const ModelBounds mb = computeModelBounds(model.frames);
    require(mb.frames.size() == 2, "synthetic model frame count");
    expectBounds(mb.frames[0], {1.f, 2.f, 3.f}, {4.f, 5.f, 6.f});
    expectBounds(mb.frames[1], {1.f, -15.f, 3.f}, {25.f, 4.f, 40.f});
    expectBounds(mb.overall, {1.f, -15.f, 3.f}, {25.f, 5.f, 40.f});
}

void testInvalidInputs() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    // Empty frames / empty vertex lists.
    expectInvalid([] { (void)computeModelBounds({}); });
    expectInvalid([] { (void)computeModelBounds({{}}); });
    expectInvalid([] { (void)computeModelBounds({{{1.f, 2.f, 3.f}}, {}}); });
    expectInvalid([] { (void)computeModelBounds({{}, {{1.f, 2.f, 3.f}}}); });

    // Mismatched vertex counts across frames.
    expectInvalid([] {
        (void)computeModelBounds({
            {{1.f, 2.f, 3.f}, {4.f, 5.f, 6.f}},
            {{1.f, 2.f, 3.f}},
        });
    });
    expectInvalid([] {
        (void)computeModelBounds({
            {{1.f, 2.f, 3.f}},
            {{1.f, 2.f, 3.f}, {4.f, 5.f, 6.f}},
        });
    });
    expectInvalid([] {
        (void)computeModelBounds({
            {{1.f, 2.f, 3.f}, {4.f, 5.f, 6.f}},
            {{2.f, 3.f, 4.f}, {5.f, 6.f, 7.f}},
            {{0.f, 0.f, 0.f}, {1.f, 1.f, 1.f}, {2.f, 2.f, 2.f}},
        });
    });

    // Non-finite values on every axis, in first vertex, later vertex, and later frame.
    const Point badPoints[] = {
        {nan, 0.f, 0.f},  {0.f, nan, 0.f},  {0.f, 0.f, nan},
        {inf, 0.f, 0.f},  {0.f, inf, 0.f},  {0.f, 0.f, inf},
        {-inf, 0.f, 0.f}, {0.f, -inf, 0.f}, {0.f, 0.f, -inf},
    };
    const Point good{1.f, -2.f, 3.f};
    for (Point bad : badPoints) {
        expectInvalid([&] { (void)computeModelBounds({{bad}}); });
        expectInvalid([&] { (void)computeModelBounds({{good, bad}}); });
        expectInvalid([&] { (void)computeModelBounds({{good, good}, {bad, good}}); });
        expectInvalid([&] { (void)computeModelBounds({{good, good}, {good, bad}}); });
    }

    // Malformed user-constructed Bounds rejected by contains().
    const Bounds inverted{{5.f, 5.f, 5.f}, {1.f, 1.f, 1.f}};
    require(!inverted.contains({3.f, 3.f, 3.f}), "inverted bounds accepted point");
    const Bounds nonFiniteMin{{-inf, 0.f, 0.f}, {1.f, 1.f, 1.f}};
    require(!nonFiniteMin.contains({0.f, 0.f, 0.f}), "non-finite min accepted point");
    const Bounds nonFiniteMax{{0.f, 0.f, 0.f}, {1.f, nan, 1.f}};
    require(!nonFiniteMax.contains({0.f, 0.f, 0.f}), "non-finite max accepted point");
}

bool hasSsmExtension(const pp::fs::path& path) {
    std::string ext = path.extension().string();
    if (ext.size() != 4) return false;
    for (char& ch : ext) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return ext == ".ssm";
}

void verifyIndependentModelBounds(const pp::Model& model, const ModelBounds& computed) {
    require(!model.frames.empty(), "corpus model has no frames");
    require(computed.frames.size() == model.frames.size(), "frame bounds count mismatch");

    const std::size_t expectedVerts = model.frames[0].size();
    require(expectedVerts > 0, "corpus frame has no vertices");

    Point refOverallMin = model.frames[0][0];
    Point refOverallMax = model.frames[0][0];
    bool overallHitMinX = false, overallHitMaxX = false;
    bool overallHitMinY = false, overallHitMaxY = false;
    bool overallHitMinZ = false, overallHitMaxZ = false;

    for (std::size_t fi = 0; fi < model.frames.size(); ++fi) {
        const auto& frame = model.frames[fi];
        require(frame.size() == expectedVerts, "corpus mismatched frame vertex count");
        const Bounds& fb = computed.frames[fi];

        Point refMin = frame[0];
        Point refMax = frame[0];
        bool hitMinX = false, hitMaxX = false;
        bool hitMinY = false, hitMaxY = false;
        bool hitMinZ = false, hitMaxZ = false;

        for (Point v : frame) {
            require(std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z),
                    "corpus non-finite vertex");

            // Independent reference bounds via std::fmin/std::fmax.
            refMin.x = std::fmin(refMin.x, v.x);
            refMin.y = std::fmin(refMin.y, v.y);
            refMin.z = std::fmin(refMin.z, v.z);
            refMax.x = std::fmax(refMax.x, v.x);
            refMax.y = std::fmax(refMax.y, v.y);
            refMax.z = std::fmax(refMax.z, v.z);

            refOverallMin.x = std::fmin(refOverallMin.x, v.x);
            refOverallMin.y = std::fmin(refOverallMin.y, v.y);
            refOverallMin.z = std::fmin(refOverallMin.z, v.z);
            refOverallMax.x = std::fmax(refOverallMax.x, v.x);
            refOverallMax.y = std::fmax(refOverallMax.y, v.y);
            refOverallMax.z = std::fmax(refOverallMax.z, v.z);

            // Per-frame and overall containment via helper and independent comparisons.
            require(fb.contains(v), "corpus frame contains() failed");
            require(computed.overall.contains(v), "corpus overall contains() failed");
            require(v.x >= fb.min.x && v.x <= fb.max.x &&
                    v.y >= fb.min.y && v.y <= fb.max.y &&
                    v.z >= fb.min.z && v.z <= fb.max.z,
                    "corpus independent frame containment failed");
            require(v.x >= computed.overall.min.x && v.x <= computed.overall.max.x &&
                    v.y >= computed.overall.min.y && v.y <= computed.overall.max.y &&
                    v.z >= computed.overall.min.z && v.z <= computed.overall.max.z,
                    "corpus independent overall containment failed");

            // Exact tightness witnesses.
            if (v.x == fb.min.x) hitMinX = true;
            if (v.x == fb.max.x) hitMaxX = true;
            if (v.y == fb.min.y) hitMinY = true;
            if (v.y == fb.max.y) hitMaxY = true;
            if (v.z == fb.min.z) hitMinZ = true;
            if (v.z == fb.max.z) hitMaxZ = true;

            if (v.x == computed.overall.min.x) overallHitMinX = true;
            if (v.x == computed.overall.max.x) overallHitMaxX = true;
            if (v.y == computed.overall.min.y) overallHitMinY = true;
            if (v.y == computed.overall.max.y) overallHitMaxY = true;
            if (v.z == computed.overall.min.z) overallHitMinZ = true;
            if (v.z == computed.overall.max.z) overallHitMaxZ = true;
        }

        expectBounds(fb, refMin, refMax);
        require(hitMinX && hitMaxX && hitMinY && hitMaxY && hitMinZ && hitMaxZ,
                "corpus frame bounds not tight");
        checkClosedBoundary(fb);
        require(computed.overall.contains(fb.min) && computed.overall.contains(fb.max),
                "corpus overall misses frame bounds");
    }

    expectBounds(computed.overall, refOverallMin, refOverallMax);
    require(overallHitMinX && overallHitMaxX && overallHitMinY && overallHitMaxY &&
            overallHitMinZ && overallHitMaxZ,
            "corpus overall bounds not tight");
    checkClosedBoundary(computed.overall);
}

void verifyCorpus(const pp::fs::path& dir) {
    require(pp::fs::exists(dir) && pp::fs::is_directory(dir), "corpus path is not a directory");

    std::vector<pp::fs::path> ssmFiles;
    for (const auto& entry : pp::fs::directory_iterator(dir)) {
        if (entry.is_symlink() || !entry.is_regular_file()) continue;
        if (hasSsmExtension(entry.path())) {
            ssmFiles.push_back(entry.path());
        }
    }
    std::sort(ssmFiles.begin(), ssmFiles.end());

    std::uint64_t modelCount = 0;
    std::uint64_t frameCount = 0;
    std::uint64_t clipCount = 0;
    std::uint64_t modelVertices = 0;
    std::uint64_t frameVertices = 0;

    for (const auto& path : ssmFiles) {
        Reader reader(path);
        const pp::Model model(reader);
        const ModelBounds computed = computeModelBounds(model.frames);
        verifyIndependentModelBounds(model, computed);

        ++modelCount;
        frameCount += static_cast<std::uint64_t>(model.frames.size());
        clipCount += static_cast<std::uint64_t>(model.clips.size());
        modelVertices += static_cast<std::uint64_t>(model.frames[0].size());
        frameVertices += static_cast<std::uint64_t>(model.frames.size()) *
                         static_cast<std::uint64_t>(model.frames[0].size());
    }

    require(modelCount == 113, "unexpected SSM model count");
    require(frameCount == 2639, "unexpected SSM frame count");
    require(clipCount == 240, "unexpected SSM clip count");

    std::cout << "corpus models=" << modelCount
              << " frames=" << frameCount
              << " clips=" << clipCount
              << " model_vertices=" << modelVertices
              << " frame_vertices=" << frameVertices << '\n';
}

} // namespace

int main(int argc, char** argv) {
    try {
        require(argc <= 2, "usage: bounds_tests [ssm_dir]");
        testAsymmetricPositivesAndNegatives();
        testSingletons();
        testMultiFrameUnion();
        testSyntheticModelAllGroups();
        testInvalidInputs();
        if (argc == 2) {
            verifyCorpus(pp::fs::path(argv[1]));
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    } catch (...) {
        std::cerr << "unknown error\n";
        return 1;
    }
}
