#if !defined(_WIN32)
#error "PngCompareTests requires Windows"
#endif

#include "tools/png_compare.hpp"
#include "core/image_metrics.hpp"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <objbase.h>
#include <wincodec.h>

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

namespace fs = std::filesystem;

constexpr double kPeak = 255.0;
constexpr double kPeakSq = kPeak * kPeak;
constexpr double kC1 = (0.01 * kPeak) * (0.01 * kPeak);
constexpr double kC2 = (0.03 * kPeak) * (0.03 * kPeak);

static_assert(std::is_same_v<decltype(pp::PngRgb::width), std::size_t>,
              "pp::PngRgb::width must be std::size_t");
static_assert(std::is_same_v<decltype(pp::PngRgb::height), std::size_t>,
              "pp::PngRgb::height must be std::size_t");
static_assert(std::is_same_v<decltype(pp::PngRgb::rgb), std::vector<std::uint8_t>>,
              "pp::PngRgb::rgb must be std::vector<std::uint8_t>");
static_assert(
    std::is_same_v<decltype(pp::readPng(std::declval<const fs::path&>())), pp::PngRgb>,
    "pp::readPng must accept const std::filesystem::path& and return pp::PngRgb");
static_assert(
    std::is_same_v<
        decltype(pp::writePng(std::declval<const fs::path&>(), std::declval<const pp::PngRgb&>())),
        void>,
    "pp::writePng must accept (const std::filesystem::path&, const pp::PngRgb&) and return void");
static_assert(
    std::is_same_v<
        decltype(pp::comparePng(std::declval<const fs::path&>(),
                                std::declval<const fs::path&>(),
                                std::declval<const fs::path&>())),
        pp::ImageMetrics>,
    "pp::comparePng must accept three const std::filesystem::path& and return pp::ImageMetrics");

std::string formatDouble(double value) {
    std::ostringstream oss;
    oss << std::setprecision(17) << value;
    return oss.str();
}

void require(bool condition, const char* expr, int line) {
    if (!condition) {
        throw std::runtime_error("PngCompare test failed at line " + std::to_string(line) +
                                 ": " + expr);
    }
}

#define PP_REQUIRE(cond) require((cond), #cond, __LINE__)

void requireNear(double actual, double expected, double tol, const char* expr, int line) {
    if (!std::isfinite(actual) || !std::isfinite(expected) ||
        std::abs(actual - expected) > tol) {
        throw std::runtime_error("PngCompare near check failed at line " + std::to_string(line) +
                                 " (" + expr + "): actual=" + formatDouble(actual) +
                                 " expected=" + formatDouble(expected) +
                                 " tol=" + formatDouble(tol));
    }
}

#define PP_REQUIRE_NEAR(actual, expected, tol) \
    requireNear((actual), (expected), (tol), #actual, __LINE__)

void requirePosInf(double actual, const char* expr, int line) {
    if (!std::isinf(actual) || actual <= 0.0) {
        throw std::runtime_error("PngCompare expected +infinity at line " + std::to_string(line) +
                                 " (" + expr + "): actual=" + formatDouble(actual));
    }
}

#define PP_REQUIRE_POS_INF(actual) requirePosInf((actual), #actual, __LINE__)

template <typename Fn>
void requireThrows(Fn&& fn, const char* expr, int line) {
    try {
        fn();
    } catch (const std::exception& ex) {
        if (ex.what() == nullptr || ex.what()[0] == '\0') {
            throw std::runtime_error("PngCompare threw empty exception message at line " +
                                     std::to_string(line) + " (" + expr + ")");
        }
        return;
    } catch (...) {
        throw std::runtime_error("PngCompare threw non-std::exception at line " +
                                 std::to_string(line) + " (" + expr + ")");
    }
    throw std::runtime_error("PngCompare expected exception at line " + std::to_string(line) +
                             " (" + expr + "), but none was thrown");
}

#define PP_REQUIRE_THROWS(expr) requireThrows([&]() { expr; }, #expr, __LINE__)

template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() noexcept { reset(); }
    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    T* get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

    T** put() noexcept {
        reset();
        return &ptr_;
    }

    void reset() noexcept {
        if (ptr_) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }

private:
    T* ptr_ = nullptr;
};

struct ComScope {
    bool active = false;

    ComScope() {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (SUCCEEDED(hr)) {
            active = true;
        } else if (hr != RPC_E_CHANGED_MODE) {
            throw std::runtime_error("CoInitializeEx failed");
        }
    }

    ~ComScope() noexcept {
        if (active) {
            CoUninitialize();
        }
    }

    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
};

class UniqueTempDir {
public:
    UniqueTempDir() {
        const fs::path base = fs::temp_directory_path();
        const auto pid = static_cast<std::uint64_t>(GetCurrentProcessId());
        const auto tick = static_cast<std::uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        for (std::uint64_t attempt = 0u; attempt < 1000u; ++attempt) {
            const fs::path candidate = base / ("pp_png_compare_test_" + std::to_string(pid) +
                                               "_" + std::to_string(tick) + "_" +
                                               std::to_string(attempt));
            std::error_code ec;
            if (fs::create_directory(candidate, ec) && !ec) {
                root_ = candidate;
                return;
            }
        }
        throw std::runtime_error("failed to create unique temporary directory");
    }

    ~UniqueTempDir() noexcept {
        if (!root_.empty()) {
            std::error_code ec;
            fs::remove_all(root_, ec);
        }
    }

    UniqueTempDir(const UniqueTempDir&) = delete;
    UniqueTempDir& operator=(const UniqueTempDir&) = delete;

    fs::path root() const { return root_; }

    fs::path nextFile(const std::string& tag, const std::string& ext = ".png") {
        ++seq_;
        return root_ / (std::to_string(seq_) + "_" + tag + ext);
    }

private:
    fs::path root_;
    std::uint64_t seq_ = 0u;
};

pp::PngRgb makePngRgb(std::size_t width, std::size_t height, std::vector<std::uint8_t> rgb) {
    pp::PngRgb img{};
    img.width = width;
    img.height = height;
    img.rgb = std::move(rgb);
    return img;
}

void setPixel(std::vector<std::uint8_t>& rgb,
              std::size_t width,
              std::size_t x,
              std::size_t y,
              std::uint8_t r,
              std::uint8_t g,
              std::uint8_t b) {
    const std::size_t idx = (y * width + x) * 3u;
    rgb[idx + 0u] = r;
    rgb[idx + 1u] = g;
    rgb[idx + 2u] = b;
}

std::vector<std::uint8_t> readRawBytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    PP_REQUIRE(static_cast<bool>(in));
    const std::streamoff size = in.tellg();
    PP_REQUIRE(size >= 0);
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    in.seekg(0, std::ios::beg);
    if (!bytes.empty()) {
        in.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        PP_REQUIRE(static_cast<bool>(in));
    }
    return bytes;
}

void writeRawBytes(const fs::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    PP_REQUIRE(static_cast<bool>(out));
    if (!bytes.empty()) {
        out.write(reinterpret_cast<const char*>(bytes.data()),
                  static_cast<std::streamsize>(bytes.size()));
    }
    PP_REQUIRE(static_cast<bool>(out));
}

void requirePngSignature(const fs::path& path) {
    static constexpr std::array<std::uint8_t, 8> kPngSig = {
        0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au,
    };
    const std::vector<std::uint8_t> raw = readRawBytes(path);
    PP_REQUIRE(raw.size() >= kPngSig.size());
    for (std::size_t i = 0u; i < kPngSig.size(); ++i) {
        PP_REQUIRE(raw[i] == kPngSig[i]);
    }
}

void wicWriteRawPng(const fs::path& path,
                    UINT width,
                    UINT height,
                    const WICPixelFormatGUID& format,
                    UINT stride,
                    const std::vector<std::uint8_t>& pixels) {
    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory,
                                  nullptr,
                                  CLSCTX_INPROC_SERVER,
                                  IID_IWICImagingFactory,
                                  reinterpret_cast<void**>(factory.put()));
    PP_REQUIRE(SUCCEEDED(hr) && factory);

    ComPtr<IWICStream> stream;
    hr = factory->CreateStream(stream.put());
    PP_REQUIRE(SUCCEEDED(hr) && stream);
    const std::wstring wpath = path.wstring();
    hr = stream->InitializeFromFilename(wpath.c_str(), GENERIC_WRITE);
    PP_REQUIRE(SUCCEEDED(hr));

    ComPtr<IWICBitmapEncoder> encoder;
    hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put());
    PP_REQUIRE(SUCCEEDED(hr) && encoder);
    hr = encoder->Initialize(stream.get(), WICBitmapEncoderNoCache);
    PP_REQUIRE(SUCCEEDED(hr));

    ComPtr<IWICBitmapFrameEncode> frame;
    hr = encoder->CreateNewFrame(frame.put(), nullptr);
    PP_REQUIRE(SUCCEEDED(hr) && frame);
    hr = frame->Initialize(nullptr);
    PP_REQUIRE(SUCCEEDED(hr));
    hr = frame->SetSize(width, height);
    PP_REQUIRE(SUCCEEDED(hr));

    WICPixelFormatGUID actualFmt = format;
    hr = frame->SetPixelFormat(&actualFmt);
    PP_REQUIRE(SUCCEEDED(hr) && IsEqualGUID(actualFmt, format));

    std::vector<BYTE> mutableCopy(pixels.begin(), pixels.end());
    hr = frame->WritePixels(height,
                            stride,
                            static_cast<UINT>(mutableCopy.size()),
                            mutableCopy.data());
    PP_REQUIRE(SUCCEEDED(hr));
    hr = frame->Commit();
    PP_REQUIRE(SUCCEEDED(hr));
    hr = encoder->Commit();
    PP_REQUIRE(SUCCEEDED(hr));
}

void wicWriteRgbAs24BgrPng(const fs::path& path, const pp::PngRgb& img) {
    std::vector<std::uint8_t> bgr(img.rgb.size());
    for (std::size_t i = 0u; i < img.rgb.size(); i += 3u) {
        bgr[i + 0u] = img.rgb[i + 2u];
        bgr[i + 1u] = img.rgb[i + 1u];
        bgr[i + 2u] = img.rgb[i + 0u];
    }
    const auto w = static_cast<UINT>(img.width);
    const auto h = static_cast<UINT>(img.height);
    wicWriteRawPng(path, w, h, GUID_WICPixelFormat24bppBGR, w * 3u, bgr);
}

void wicWriteRgbaPng(const fs::path& path,
                     std::size_t width,
                     std::size_t height,
                     const std::vector<std::uint8_t>& rgb,
                     const std::vector<std::uint8_t>& alpha) {
    const std::size_t pixelCount = width * height;
    PP_REQUIRE(rgb.size() == pixelCount * 3u);
    PP_REQUIRE(alpha.size() == pixelCount);
    std::vector<std::uint8_t> bgra(pixelCount * 4u);
    for (std::size_t i = 0u; i < pixelCount; ++i) {
        bgra[i * 4u + 0u] = rgb[i * 3u + 2u];
        bgra[i * 4u + 1u] = rgb[i * 3u + 1u];
        bgra[i * 4u + 2u] = rgb[i * 3u + 0u];
        bgra[i * 4u + 3u] = alpha[i];
    }
    const auto w = static_cast<UINT>(width);
    const auto h = static_cast<UINT>(height);
    wicWriteRawPng(path, w, h, GUID_WICPixelFormat32bppBGRA, w * 4u, bgra);
}

pp::PngRgb wicDecodePngRgbVia24Bgr(const fs::path& path) {
    ComPtr<IWICImagingFactory> factory;
    HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory,
                                  nullptr,
                                  CLSCTX_INPROC_SERVER,
                                  IID_IWICImagingFactory,
                                  reinterpret_cast<void**>(factory.put()));
    PP_REQUIRE(SUCCEEDED(hr) && factory);

    ComPtr<IWICBitmapDecoder> decoder;
    const std::wstring wpath = path.wstring();
    hr = factory->CreateDecoderFromFilename(wpath.c_str(),
                                            nullptr,
                                            GENERIC_READ,
                                            WICDecodeMetadataCacheOnLoad,
                                            decoder.put());
    PP_REQUIRE(SUCCEEDED(hr) && decoder);

    GUID container = {};
    hr = decoder->GetContainerFormat(&container);
    PP_REQUIRE(SUCCEEDED(hr) && IsEqualGUID(container, GUID_ContainerFormatPng));

    ComPtr<IWICBitmapFrameDecode> frame;
    hr = decoder->GetFrame(0u, frame.put());
    PP_REQUIRE(SUCCEEDED(hr) && frame);

    UINT w = 0u;
    UINT h = 0u;
    hr = frame->GetSize(&w, &h);
    PP_REQUIRE(SUCCEEDED(hr) && w > 0u && h > 0u);

    ComPtr<IWICFormatConverter> converter;
    hr = factory->CreateFormatConverter(converter.put());
    PP_REQUIRE(SUCCEEDED(hr) && converter);
    hr = converter->Initialize(frame.get(),
                               GUID_WICPixelFormat24bppBGR,
                               WICBitmapDitherTypeNone,
                               nullptr,
                               0.0,
                               WICBitmapPaletteTypeCustom);
    PP_REQUIRE(SUCCEEDED(hr));

    const UINT stride = w * 3u;
    const UINT byteCount = stride * h;
    std::vector<std::uint8_t> bgr(byteCount);
    hr = converter->CopyPixels(nullptr, stride, byteCount, bgr.data());
    PP_REQUIRE(SUCCEEDED(hr));

    std::vector<std::uint8_t> rgb(byteCount);
    for (std::size_t i = 0u; i < rgb.size(); i += 3u) {
        rgb[i + 0u] = bgr[i + 2u];
        rgb[i + 1u] = bgr[i + 1u];
        rgb[i + 2u] = bgr[i + 0u];
    }
    return makePngRgb(static_cast<std::size_t>(w), static_cast<std::size_t>(h), std::move(rgb));
}

double analyticalSsim(double muX, double muY, double varX, double varY, double covXY) {
    return ((2.0 * muX * muY + kC1) * (2.0 * covXY + kC2)) /
           ((muX * muX + muY * muY + kC1) * (varX + varY + kC2));
}

void testRoundtripAndKnownColors(UniqueTempDir& tmp) {
    // 1. 1x1 single-pixel roundtrip and independent RGB channel-order verification.
    {
        const pp::PngRgb img = makePngRgb(1u, 1u, {19u, 137u, 241u});
        const fs::path p = tmp.nextFile("rt_1x1");
        pp::writePng(p, img);
        requirePngSignature(p);

        const pp::PngRgb got = pp::readPng(p);
        PP_REQUIRE(got.width == 1u && got.height == 1u && got.rgb == img.rgb);

        const pp::PngRgb indep = wicDecodePngRgbVia24Bgr(p);
        PP_REQUIRE(indep.width == 1u && indep.height == 1u && indep.rgb == img.rgb);
    }

    // 2. Non-4-byte-aligned stride (5x3 -> stride 15) with known primary and asymmetric colors.
    {
        const std::vector<std::uint8_t> paletteRgb = {
            255u,   0u,   0u,   // pure red
              0u, 255u,   0u,   // pure green
              0u,   0u, 255u,   // pure blue
            255u, 255u,   0u,   // yellow
              0u, 255u, 255u,   // cyan
            255u,   0u, 255u,   // magenta
              0u,   0u,   0u,   // black
            255u, 255u, 255u,   // white
             17u, 131u, 241u,   // asymmetric 1
            203u,  59u,  12u,   // asymmetric 2
             64u, 128u, 192u,   // mid ramp
            250u, 100u,  25u,   // orange
             10u,  20u,  30u,   // dark distinct
            230u, 240u, 250u,   // light distinct
            123u,  45u,  67u,   // arbitrary
        };
        const pp::PngRgb expected = makePngRgb(5u, 3u, paletteRgb);

        // writePng -> independent WIC BGR decode & readPng.
        const fs::path pWrite = tmp.nextFile("known_write_5x3");
        pp::writePng(pWrite, expected);
        requirePngSignature(pWrite);

        const pp::PngRgb viaRead = pp::readPng(pWrite);
        PP_REQUIRE(viaRead.width == 5u && viaRead.height == 3u && viaRead.rgb == expected.rgb);

        const pp::PngRgb viaWic = wicDecodePngRgbVia24Bgr(pWrite);
        PP_REQUIRE(viaWic.width == 5u && viaWic.height == 3u && viaWic.rgb == expected.rgb);

        // Independent WIC BGR encode -> readPng (guards against symmetric R/B swap).
        const fs::path pIndep = tmp.nextFile("known_indep_5x3");
        wicWriteRgbAs24BgrPng(pIndep, expected);
        const pp::PngRgb readFromIndep = pp::readPng(pIndep);
        PP_REQUIRE(readFromIndep.width == 5u && readFromIndep.height == 3u &&
                   readFromIndep.rgb == expected.rgb);
    }

    // 3. Multi-tile non-aligned dimensions (17x11 -> stride 51).
    {
        std::vector<std::uint8_t> pixels(17u * 11u * 3u);
        for (std::size_t y = 0u; y < 11u; ++y) {
            for (std::size_t x = 0u; x < 17u; ++x) {
                setPixel(pixels,
                         17u,
                         x,
                         y,
                         static_cast<std::uint8_t>((x * 15u + y * 3u) & 0xFFu),
                         static_cast<std::uint8_t>((y * 23u + 11u) & 0xFFu),
                         static_cast<std::uint8_t>((255u - x * 9u - y * 7u) & 0xFFu));
            }
        }
        const pp::PngRgb img = makePngRgb(17u, 11u, std::move(pixels));
        const fs::path p = tmp.nextFile("rt_17x11");
        pp::writePng(p, img);
        const pp::PngRgb got = pp::readPng(p);
        PP_REQUIRE(got.width == 17u && got.height == 11u && got.rgb == img.rgb);
    }
}

void testIgnoreAlpha(UniqueTempDir& tmp) {
    const std::size_t w = 4u;
    const std::size_t h = 2u;
    const std::vector<std::uint8_t> rgb = {
        210u,  45u, 130u,
         15u, 200u,  90u,
        255u,   0u, 128u,
         40u,  80u, 240u,
          0u, 255u,   0u,
        100u, 150u, 200u,
        255u, 255u, 255u,
         12u,  34u,  56u,
    };
    const std::vector<std::uint8_t> variedAlpha = {0u, 1u, 64u, 128u, 192u, 254u, 0u, 255u};
    const std::vector<std::uint8_t> opaqueAlpha(w * h, 255u);

    const fs::path pVaried = tmp.nextFile("rgba_varied");
    const fs::path pOpaque = tmp.nextFile("rgba_opaque");
    const fs::path pDiff = tmp.nextFile("rgba_diff");
    wicWriteRgbaPng(pVaried, w, h, rgb, variedAlpha);
    wicWriteRgbaPng(pOpaque, w, h, rgb, opaqueAlpha);

    const pp::PngRgb gotVaried = pp::readPng(pVaried);
    PP_REQUIRE(gotVaried.width == w && gotVaried.height == h && gotVaried.rgb == rgb);

    const pp::PngRgb gotOpaque = pp::readPng(pOpaque);
    PP_REQUIRE(gotOpaque.width == w && gotOpaque.height == h && gotOpaque.rgb == rgb);

    const pp::ImageMetrics m = pp::comparePng(pVaried, pOpaque, pDiff);
    PP_REQUIRE_POS_INF(m.psnr);
    PP_REQUIRE_NEAR(m.ssim, 1.0, 1e-12);
    PP_REQUIRE(m.diff == std::vector<std::uint8_t>(w * h * 3u, 0u));

    const pp::PngRgb decodedDiff = wicDecodePngRgbVia24Bgr(pDiff);
    PP_REQUIRE(decodedDiff.width == w && decodedDiff.height == h && decodedDiff.rgb == m.diff);
}

void testCompareKnownColorsDiffAndMetrics(UniqueTempDir& tmp) {
    // 1. Identical 11x7 color images -> PSNR = +inf, SSIM = 1, all-zero decoded diff PNG.
    {
        std::vector<std::uint8_t> rgb(11u * 7u * 3u);
        for (std::size_t y = 0u; y < 7u; ++y) {
            for (std::size_t x = 0u; x < 11u; ++x) {
                setPixel(rgb,
                         11u,
                         x,
                         y,
                         static_cast<std::uint8_t>(x * 21u),
                         static_cast<std::uint8_t>(y * 35u),
                         static_cast<std::uint8_t>((x * 13u + y * 17u) & 0xFFu));
            }
        }
        const pp::PngRgb img = makePngRgb(11u, 7u, rgb);
        const fs::path pA = tmp.nextFile("ident_a");
        const fs::path pB = tmp.nextFile("ident_b");
        const fs::path pDiff = tmp.nextFile("ident_diff");
        pp::writePng(pA, img);
        pp::writePng(pB, img);

        const pp::ImageMetrics m = pp::comparePng(pA, pB, pDiff);
        PP_REQUIRE_POS_INF(m.psnr);
        PP_REQUIRE_NEAR(m.ssim, 1.0, 1e-12);
        PP_REQUIRE(m.diff == std::vector<std::uint8_t>(11u * 7u * 3u, 0u));

        const pp::PngRgb diffRead = pp::readPng(pDiff);
        const pp::PngRgb diffIndep = wicDecodePngRgbVia24Bgr(pDiff);
        PP_REQUIRE(diffRead.width == 11u && diffRead.height == 7u && diffRead.rgb == m.diff);
        PP_REQUIRE(diffIndep.width == 11u && diffIndep.height == 7u && diffIndep.rgb == m.diff);
    }

    // 2. Known per-channel colors on 8x8 with analytical PSNR, SSIM, and decoded diff PNG.
    //    R: identical ramp (diff 0, SSIM_R = 1)
    //    G: uniform shift 50 -> 150 (diff 100)
    //    B: anticorrelated checkerboard 30 <-> 230 (diff 200, negative SSIM_B)
    {
        std::vector<std::uint8_t> a(8u * 8u * 3u);
        std::vector<std::uint8_t> b(8u * 8u * 3u);
        std::vector<std::uint8_t> expectedDiff(8u * 8u * 3u);
        for (std::size_t y = 0u; y < 8u; ++y) {
            for (std::size_t x = 0u; x < 8u; ++x) {
                const auto r = static_cast<std::uint8_t>((y * 8u + x) * 3u);
                const bool even = ((x + y) % 2u) == 0u;
                setPixel(a, 8u, x, y, r, 50u, even ? 30u : 230u);
                setPixel(b, 8u, x, y, r, 150u, even ? 230u : 30u);
                setPixel(expectedDiff, 8u, x, y, 0u, 100u, 200u);
            }
        }
        const fs::path pA = tmp.nextFile("known_cmp_a");
        const fs::path pB = tmp.nextFile("known_cmp_b");
        const fs::path pDiffFwd = tmp.nextFile("known_cmp_diff_fwd");
        const fs::path pDiffRev = tmp.nextFile("known_cmp_diff_rev");
        pp::writePng(pA, makePngRgb(8u, 8u, a));
        pp::writePng(pB, makePngRgb(8u, 8u, b));

        const pp::ImageMetrics ref = pp::compareRgb(a, b, 8u, 8u);
        const double expectedMse = (0.0 + 100.0 * 100.0 + 200.0 * 200.0) / 3.0;
        const double expectedPsnr = 10.0 * std::log10(kPeakSq / expectedMse);
        const double expectedSsim =
            (1.0 +
             analyticalSsim(50.0, 150.0, 0.0, 0.0, 0.0) +
             analyticalSsim(130.0, 130.0, 10000.0, 10000.0, -10000.0)) /
            3.0;

        const pp::ImageMetrics mFwd = pp::comparePng(pA, pB, pDiffFwd);
        PP_REQUIRE(mFwd.diff == expectedDiff);
        PP_REQUIRE(mFwd.diff == ref.diff);
        PP_REQUIRE_NEAR(mFwd.psnr, expectedPsnr, 1e-10);
        PP_REQUIRE_NEAR(mFwd.ssim, expectedSsim, 1e-10);
        PP_REQUIRE_NEAR(mFwd.psnr, ref.psnr, 1e-12);
        PP_REQUIRE_NEAR(mFwd.ssim, ref.ssim, 1e-12);

        const pp::PngRgb decodedFwd = pp::readPng(pDiffFwd);
        const pp::PngRgb indepFwd = wicDecodePngRgbVia24Bgr(pDiffFwd);
        PP_REQUIRE(decodedFwd.width == 8u && decodedFwd.height == 8u &&
                   decodedFwd.rgb == expectedDiff);
        PP_REQUIRE(indepFwd.width == 8u && indepFwd.height == 8u &&
                   indepFwd.rgb == expectedDiff);

        // Symmetry check: comparePng(B, A, ...) yields identical diff, PSNR, and SSIM.
        const pp::ImageMetrics mRev = pp::comparePng(pB, pA, pDiffRev);
        PP_REQUIRE(mRev.diff == expectedDiff);
        PP_REQUIRE_NEAR(mRev.psnr, mFwd.psnr, 1e-11);
        PP_REQUIRE_NEAR(mRev.ssim, mFwd.ssim, 1e-11);
        const pp::PngRgb indepRev = wicDecodePngRgbVia24Bgr(pDiffRev);
        PP_REQUIRE(indepRev.width == 8u && indepRev.height == 8u &&
                   indepRev.rgb == expectedDiff);
    }

    // 3. Bidirectional |a - b| per channel on non-aligned 5x3 plus black vs white (PSNR = 0).
    {
        const std::vector<std::uint8_t> a = {
            255u,   0u, 100u,   10u, 200u,  50u,   0u,   0u,   0u,  80u,  90u, 100u, 250u, 120u,  15u,
              5u, 255u, 128u,  200u, 100u,  50u,  30u,  60u,  90u, 255u, 255u, 255u,  44u,  55u,  66u,
            120u,  10u, 240u,   77u,  88u,  99u, 190u,  20u,  10u,   1u,   2u,   3u, 100u, 100u, 100u,
        };
        const std::vector<std::uint8_t> b = {
              0u, 255u, 100u,   40u,  50u, 200u, 255u, 255u, 255u,  80u,  90u, 100u,  50u, 220u,  15u,
            205u,   5u, 127u,  100u, 200u,  50u,  90u,  60u,  30u,   0u,   0u,   0u,  66u,  55u,  44u,
             20u, 210u,  40u,   77u, 188u,  99u,  90u, 120u, 210u, 254u, 253u, 252u, 100u, 100u, 100u,
        };
        const fs::path pA = tmp.nextFile("bidir_a");
        const fs::path pB = tmp.nextFile("bidir_b");
        const fs::path pDiff = tmp.nextFile("bidir_diff");
        pp::writePng(pA, makePngRgb(5u, 3u, a));
        pp::writePng(pB, makePngRgb(5u, 3u, b));

        const pp::ImageMetrics ref = pp::compareRgb(a, b, 5u, 3u);
        const pp::ImageMetrics got = pp::comparePng(pA, pB, pDiff);
        PP_REQUIRE(got.diff == ref.diff);
        PP_REQUIRE_NEAR(got.psnr, ref.psnr, 1e-12);
        PP_REQUIRE_NEAR(got.ssim, ref.ssim, 1e-12);

        const pp::PngRgb decodedDiff = wicDecodePngRgbVia24Bgr(pDiff);
        PP_REQUIRE(decodedDiff.width == 5u && decodedDiff.height == 3u &&
                   decodedDiff.rgb == ref.diff);
    }

    {
        const std::vector<std::uint8_t> black(4u * 4u * 3u, 0u);
        const std::vector<std::uint8_t> white(4u * 4u * 3u, 255u);
        const fs::path pBlack = tmp.nextFile("black_4x4");
        const fs::path pWhite = tmp.nextFile("white_4x4");
        const fs::path pDiff = tmp.nextFile("bw_diff_4x4");
        pp::writePng(pBlack, makePngRgb(4u, 4u, black));
        pp::writePng(pWhite, makePngRgb(4u, 4u, white));

        const pp::ImageMetrics m = pp::comparePng(pBlack, pWhite, pDiff);
        PP_REQUIRE_NEAR(m.psnr, 0.0, 1e-12);
        PP_REQUIRE_NEAR(m.ssim, kC1 / (kPeakSq + kC1), 1e-12);
        PP_REQUIRE(m.diff == white);
        const pp::PngRgb decoded = wicDecodePngRgbVia24Bgr(pDiff);
        PP_REQUIRE(decoded.width == 4u && decoded.height == 4u && decoded.rgb == white);
    }
}

void testOverwriteRefusal(UniqueTempDir& tmp) {
    const pp::PngRgb imgA = makePngRgb(2u, 2u, {
        10u, 20u, 30u,  40u, 50u, 60u,
        70u, 80u, 90u, 100u, 110u, 120u,
    });
    const pp::PngRgb imgB = makePngRgb(2u, 2u, {
        200u, 10u, 5u, 15u, 25u, 35u,
         45u, 55u, 65u, 75u, 85u, 95u,
    });

    // 1. writePng refuses to overwrite an existing arbitrary sentinel file.
    {
        const fs::path pSentinel = tmp.nextFile("existing_sentinel");
        const std::vector<std::uint8_t> sentinel = {'K', 'E', 'E', 'P', '_', 'M', 'E', '!', '1'};
        writeRawBytes(pSentinel, sentinel);

        PP_REQUIRE_THROWS(pp::writePng(pSentinel, imgA));
        PP_REQUIRE(readRawBytes(pSentinel) == sentinel);
    }

    // 2. writePng refuses to overwrite an existing valid PNG file.
    {
        const fs::path pExistingPng = tmp.nextFile("existing_png");
        pp::writePng(pExistingPng, imgA);
        const std::vector<std::uint8_t> originalBytes = readRawBytes(pExistingPng);

        PP_REQUIRE_THROWS(pp::writePng(pExistingPng, imgB));
        PP_REQUIRE(readRawBytes(pExistingPng) == originalBytes);
        const pp::PngRgb stillA = pp::readPng(pExistingPng);
        PP_REQUIRE(stillA.width == 2u && stillA.height == 2u && stillA.rgb == imgA.rgb);
    }

    // 3. comparePng refuses to overwrite an existing diff file (sentinel and input paths).
    {
        const fs::path pA = tmp.nextFile("ow_cmp_a");
        const fs::path pB = tmp.nextFile("ow_cmp_b");
        const fs::path pDiff = tmp.nextFile("ow_cmp_diff");
        pp::writePng(pA, imgA);
        pp::writePng(pB, imgB);

        const std::vector<std::uint8_t> sentinel = {'N', 'O', '_', 'C', 'L', 'O', 'B', 'B', 'E', 'R'};
        writeRawBytes(pDiff, sentinel);
        PP_REQUIRE_THROWS(static_cast<void>(pp::comparePng(pA, pB, pDiff)));
        PP_REQUIRE(readRawBytes(pDiff) == sentinel);

        const std::vector<std::uint8_t> origA = readRawBytes(pA);
        PP_REQUIRE_THROWS(static_cast<void>(pp::comparePng(pA, pB, pA)));
        PP_REQUIRE(readRawBytes(pA) == origA);
    }
}

void testErrorHandling(UniqueTempDir& tmp) {
    // 1. readPng error cases: missing, empty, corrupt, truncated PNG header, directory path.
    {
        PP_REQUIRE_THROWS(static_cast<void>(pp::readPng(tmp.nextFile("missing"))));
        PP_REQUIRE_THROWS(static_cast<void>(pp::readPng(tmp.root())));

        const fs::path pEmpty = tmp.nextFile("empty");
        writeRawBytes(pEmpty, {});
        PP_REQUIRE_THROWS(static_cast<void>(pp::readPng(pEmpty)));

        const fs::path pJunk = tmp.nextFile("junk");
        writeRawBytes(pJunk, {'n', 'o', 't', '-', 'a', '-', 'p', 'n', 'g'});
        PP_REQUIRE_THROWS(static_cast<void>(pp::readPng(pJunk)));

        const fs::path pTrunc = tmp.nextFile("truncated");
        writeRawBytes(pTrunc, {0x89u, 0x50u, 0x4Eu, 0x47u, 0x0Du, 0x0Au, 0x1Au, 0x0Au, 0x00u, 0x00u});
        PP_REQUIRE_THROWS(static_cast<void>(pp::readPng(pTrunc)));
    }

    // 2. writePng error cases: zero dimensions, wrong RGB byte count, directory/empty path.
    {
        const fs::path pZeroW = tmp.nextFile("zero_w");
        PP_REQUIRE_THROWS(pp::writePng(pZeroW, makePngRgb(0u, 2u, {})));
        PP_REQUIRE(!fs::exists(pZeroW));

        const fs::path pZeroH = tmp.nextFile("zero_h");
        PP_REQUIRE_THROWS(pp::writePng(pZeroH, makePngRgb(2u, 0u, {})));
        PP_REQUIRE(!fs::exists(pZeroH));

        const fs::path pZeroBoth = tmp.nextFile("zero_both");
        PP_REQUIRE_THROWS(pp::writePng(pZeroBoth, makePngRgb(0u, 0u, {})));
        PP_REQUIRE(!fs::exists(pZeroBoth));

        const fs::path pShort = tmp.nextFile("short_rgb");
        PP_REQUIRE_THROWS(pp::writePng(pShort, makePngRgb(2u, 2u, std::vector<std::uint8_t>(11u, 1u))));
        PP_REQUIRE(!fs::exists(pShort));

        const fs::path pLong = tmp.nextFile("long_rgb");
        PP_REQUIRE_THROWS(pp::writePng(pLong, makePngRgb(2u, 2u, std::vector<std::uint8_t>(13u, 1u))));
        PP_REQUIRE(!fs::exists(pLong));

        const fs::path pRgbaSized = tmp.nextFile("rgba_sized");
        PP_REQUIRE_THROWS(pp::writePng(pRgbaSized, makePngRgb(2u, 2u, std::vector<std::uint8_t>(16u, 1u))));
        PP_REQUIRE(!fs::exists(pRgbaSized));

        const pp::PngRgb valid1x1 = makePngRgb(1u, 1u, {1u, 2u, 3u});
        PP_REQUIRE_THROWS(pp::writePng(tmp.root(), valid1x1));
        PP_REQUIRE_THROWS(pp::writePng(fs::path{}, valid1x1));
    }

    // 3. comparePng error cases: unequal dimensions (width, height, transposed), missing/corrupt inputs.
    {
        const fs::path p4x3 = tmp.nextFile("dim_4x3");
        const fs::path p5x3 = tmp.nextFile("dim_5x3");
        const fs::path p4x4 = tmp.nextFile("dim_4x4");
        const fs::path p3x4 = tmp.nextFile("dim_3x4");
        pp::writePng(p4x3, makePngRgb(4u, 3u, std::vector<std::uint8_t>(4u * 3u * 3u, 40u)));
        pp::writePng(p5x3, makePngRgb(5u, 3u, std::vector<std::uint8_t>(5u * 3u * 3u, 40u)));
        pp::writePng(p4x4, makePngRgb(4u, 4u, std::vector<std::uint8_t>(4u * 4u * 3u, 40u)));
        pp::writePng(p3x4, makePngRgb(3u, 4u, std::vector<std::uint8_t>(3u * 4u * 3u, 40u)));

        const fs::path dW = tmp.nextFile("diff_mismatch_w");
        PP_REQUIRE_THROWS(static_cast<void>(pp::comparePng(p4x3, p5x3, dW)));
        PP_REQUIRE(!fs::exists(dW));

        const fs::path dH = tmp.nextFile("diff_mismatch_h");
        PP_REQUIRE_THROWS(static_cast<void>(pp::comparePng(p4x3, p4x4, dH)));
        PP_REQUIRE(!fs::exists(dH));

        // Same byte count (36 bytes) but transposed dimensions (4x3 vs 3x4) must still be rejected.
        const fs::path dT = tmp.nextFile("diff_mismatch_transposed");
        PP_REQUIRE_THROWS(static_cast<void>(pp::comparePng(p4x3, p3x4, dT)));
        PP_REQUIRE(!fs::exists(dT));

        const fs::path missingA = tmp.nextFile("cmp_missing_a");
        const fs::path dMissingA = tmp.nextFile("diff_missing_a");
        PP_REQUIRE_THROWS(static_cast<void>(pp::comparePng(missingA, p4x3, dMissingA)));
        PP_REQUIRE(!fs::exists(dMissingA));

        const fs::path missingB = tmp.nextFile("cmp_missing_b");
        const fs::path dMissingB = tmp.nextFile("diff_missing_b");
        PP_REQUIRE_THROWS(static_cast<void>(pp::comparePng(p4x3, missingB, dMissingB)));
        PP_REQUIRE(!fs::exists(dMissingB));

        const fs::path corrupt = tmp.nextFile("cmp_corrupt");
        writeRawBytes(corrupt, {'b', 'a', 'd'});
        const fs::path dCorrupt = tmp.nextFile("diff_corrupt");
        PP_REQUIRE_THROWS(static_cast<void>(pp::comparePng(p4x3, corrupt, dCorrupt)));
        PP_REQUIRE(!fs::exists(dCorrupt));
    }
}

} // namespace

int main() {
    try {
        ComScope com;
        UniqueTempDir tmp;

        testRoundtripAndKnownColors(tmp);
        testIgnoreAlpha(tmp);
        testCompareKnownColorsDiffAndMetrics(tmp);
        testOverwriteRefusal(tmp);
        testErrorHandling(tmp);

        std::cout << "PngCompareTests: all synthetic tests passed\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "PngCompareTests FAILED: " << ex.what() << "\n";
        return 1;
    } catch (...) {
        std::cerr << "PngCompareTests FAILED: unknown exception\n";
        return 1;
    }
}
