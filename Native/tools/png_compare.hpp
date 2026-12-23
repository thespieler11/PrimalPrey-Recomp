#pragma once

#ifndef _WIN32
#error "png_compare.hpp requires Windows (WIC)"
#endif

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <objbase.h>
#include <wincodec.h>

#if defined(__has_include)
#if __has_include("core/image_metrics.hpp")
#include "core/image_metrics.hpp"
#else
#include "../core/image_metrics.hpp"
#endif
#else
#include "core/image_metrics.hpp"
#endif

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace pp {

inline constexpr std::size_t kMaxPngDimension = 16384u;
inline constexpr std::size_t kMaxPngRgbBytes = 128u * 1024u * 1024u;

struct PngRgb {
    std::size_t width = 0;
    std::size_t height = 0;
    std::vector<std::uint8_t> rgb;
};

namespace detail {

template <typename T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() noexcept { reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    ComPtr(ComPtr&& other) noexcept : ptr_(other.ptr_) {
        other.ptr_ = nullptr;
    }

    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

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

class UniqueHandle {
public:
    explicit UniqueHandle(HANDLE handle = INVALID_HANDLE_VALUE) noexcept : handle_(handle) {}
    ~UniqueHandle() noexcept { reset(); }

    UniqueHandle(const UniqueHandle&) = delete;
    UniqueHandle& operator=(const UniqueHandle&) = delete;

    HANDLE get() const noexcept { return handle_; }
    explicit operator bool() const noexcept {
        return handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE;
    }

    void reset() noexcept {
        if (handle_ != nullptr && handle_ != INVALID_HANDLE_VALUE) {
            CloseHandle(handle_);
        }
        handle_ = INVALID_HANDLE_VALUE;
    }

private:
    HANDLE handle_ = INVALID_HANDLE_VALUE;
};

class GlobalLockGuard {
public:
    explicit GlobalLockGuard(HGLOBAL handle) noexcept
        : handle_(handle), data_(handle ? GlobalLock(handle) : nullptr) {}

    ~GlobalLockGuard() noexcept {
        if (data_ && handle_) {
            GlobalUnlock(handle_);
        }
    }

    GlobalLockGuard(const GlobalLockGuard&) = delete;
    GlobalLockGuard& operator=(const GlobalLockGuard&) = delete;

    const void* data() const noexcept { return data_; }

private:
    HGLOBAL handle_ = nullptr;
    void* data_ = nullptr;
};

inline std::string formatHResult(const std::string& context, HRESULT hr) {
    std::ostringstream oss;
    oss << context << " (HRESULT 0x" << std::hex << std::setw(8) << std::setfill('0')
        << static_cast<std::uint32_t>(hr) << ")";
    return oss.str();
}

inline std::string formatWin32Error(const std::string& context, DWORD err) {
    std::ostringstream oss;
    oss << context << " (Win32 error " << err << ")";
    return oss.str();
}

inline void throwIfFailed(HRESULT hr, const char* context) {
    if (FAILED(hr)) {
        throw std::runtime_error(formatHResult(context, hr));
    }
}

inline ComPtr<IWICImagingFactory> createWicFactory(const char* context) {
    ComPtr<IWICImagingFactory> factory;
    const HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_IWICImagingFactory,
        reinterpret_cast<void**>(factory.put()));
    if (FAILED(hr) || !factory) {
        throw std::runtime_error(
            formatHResult(std::string(context) + ": CoCreateInstance(IWICImagingFactory) failed",
                          FAILED(hr) ? hr : E_FAIL));
    }
    return factory;
}

inline std::size_t validatePngRgbSize(std::size_t width,
                                      std::size_t height,
                                      const char* context) {
    if (width == 0u || height == 0u) {
        throw std::invalid_argument(std::string(context) + ": width and height must be non-zero");
    }
    if (width > kMaxPngDimension || height > kMaxPngDimension) {
        throw std::runtime_error(std::string(context) + ": image dimensions exceed limit");
    }
    constexpr std::size_t kChannels = 3u;
    constexpr std::size_t kMaxPixels = kMaxPngRgbBytes / kChannels;
    if (width > kMaxPixels / height) {
        throw std::runtime_error(std::string(context) + ": image allocation exceeds byte limit");
    }
    const std::size_t totalBytes = width * height * kChannels;
    const std::size_t maxUint = static_cast<std::size_t>((std::numeric_limits<UINT>::max)());
    const std::size_t maxInt = static_cast<std::size_t>((std::numeric_limits<INT>::max)());
    if (width > maxInt || height > maxInt || width > maxUint / 4u || totalBytes > maxUint) {
        throw std::runtime_error(std::string(context) + ": image dimensions exceed WIC limits");
    }
    return totalBytes;
}

inline void ensurePathDoesNotExist(const std::wstring& widePath, const char* context) {
    const DWORD attrs = GetFileAttributesW(widePath.c_str());
    if (attrs != INVALID_FILE_ATTRIBUTES) {
        throw std::runtime_error(std::string(context) + ": output path already exists");
    }
    const DWORD err = GetLastError();
    if (err == ERROR_FILE_NOT_FOUND) {
        return;
    }
    throw std::runtime_error(formatWin32Error(std::string(context) + ": invalid output path", err));
}

inline void copy32bppToRgb(IWICBitmapSource* source,
                           std::size_t width,
                           std::size_t height,
                           bool isBgra,
                           std::vector<std::uint8_t>& outRgb) {
    constexpr std::size_t kStripTargetBytes = 256u * 1024u;
    const std::size_t srcRowBytes = width * 4u;
    const std::size_t dstRowBytes = width * 3u;
    const std::size_t maxStripRows = (std::max)(std::size_t{1u}, kStripTargetBytes / srcRowBytes);
    const std::size_t stripCapRows = (std::min)(height, maxStripRows);
    std::vector<std::uint8_t> strip(stripCapRows * srcRowBytes);

    for (std::size_t y = 0; y < height; y += stripCapRows) {
        const std::size_t rows = (std::min)(stripCapRows, height - y);
        WICRect rect{};
        rect.X = 0;
        rect.Y = static_cast<INT>(y);
        rect.Width = static_cast<INT>(width);
        rect.Height = static_cast<INT>(rows);

        const std::size_t srcChunkBytes = rows * srcRowBytes;
        throwIfFailed(
            source->CopyPixels(&rect,
                               static_cast<UINT>(srcRowBytes),
                               static_cast<UINT>(srcChunkBytes),
                               strip.data()),
            "readPng: CopyPixels(32bpp) failed");

        const std::size_t pixelCount = rows * width;
        std::uint8_t* dst = outRgb.data() + y * dstRowBytes;
        const std::uint8_t* src = strip.data();
        if (isBgra) {
            for (std::size_t i = 0; i < pixelCount; ++i) {
                dst[i * 3u + 0u] = src[i * 4u + 2u];
                dst[i * 3u + 1u] = src[i * 4u + 1u];
                dst[i * 3u + 2u] = src[i * 4u + 0u];
            }
        } else {
            for (std::size_t i = 0; i < pixelCount; ++i) {
                dst[i * 3u + 0u] = src[i * 4u + 0u];
                dst[i * 3u + 1u] = src[i * 4u + 1u];
                dst[i * 3u + 2u] = src[i * 4u + 2u];
            }
        }
    }
}

} // namespace detail

inline PngRgb readPng(const std::filesystem::path& path) {
    if (path.empty()) {
        throw std::invalid_argument("readPng: empty file path");
    }

    const detail::ComPtr<IWICImagingFactory> factory = detail::createWicFactory("readPng");

    detail::ComPtr<IWICStream> stream;
    detail::throwIfFailed(factory->CreateStream(stream.put()), "readPng: CreateStream failed");
    const std::wstring widePath = path.wstring();
    detail::throwIfFailed(
        stream->InitializeFromFilename(widePath.c_str(), GENERIC_READ),
        "readPng: failed to open input file");

    STATSTG stat{};
    detail::throwIfFailed(stream->Stat(&stat, STATFLAG_NONAME), "readPng: stream Stat failed");
    constexpr std::uint64_t kMaxInputFileBytes =
        static_cast<std::uint64_t>(kMaxPngRgbBytes) * 2u + 1024u * 1024u;
    if (stat.cbSize.QuadPart == 0u || stat.cbSize.QuadPart > kMaxInputFileBytes) {
        throw std::runtime_error("readPng: input file size is empty or exceeds limit");
    }

    detail::ComPtr<IWICBitmapDecoder> decoder;
    detail::throwIfFailed(
        factory->CreateDecoder(GUID_ContainerFormatPng, nullptr, decoder.put()),
        "readPng: CreateDecoder(PNG) failed");
    detail::throwIfFailed(
        decoder->Initialize(stream.get(), WICDecodeMetadataCacheOnDemand),
        "readPng: failed to decode PNG");

    UINT frameCount = 0;
    detail::throwIfFailed(decoder->GetFrameCount(&frameCount), "readPng: GetFrameCount failed");
    if (frameCount == 0u) {
        throw std::runtime_error("readPng: PNG contains no frames");
    }

    detail::ComPtr<IWICBitmapFrameDecode> frame;
    detail::throwIfFailed(decoder->GetFrame(0u, frame.put()), "readPng: GetFrame(0) failed");

    UINT w = 0;
    UINT h = 0;
    detail::throwIfFailed(frame->GetSize(&w, &h), "readPng: GetSize failed");

    const std::size_t width = static_cast<std::size_t>(w);
    const std::size_t height = static_cast<std::size_t>(h);
    const std::size_t totalRgbBytes = detail::validatePngRgbSize(width, height, "readPng");

    WICPixelFormatGUID srcFormat{};
    detail::throwIfFailed(frame->GetPixelFormat(&srcFormat), "readPng: GetPixelFormat failed");

    PngRgb out{};
    out.width = width;
    out.height = height;
    out.rgb.resize(totalRgbBytes);

    const UINT rgbStride = static_cast<UINT>(width * 3u);
    const UINT rgbSize = static_cast<UINT>(totalRgbBytes);

    if (IsEqualGUID(srcFormat, GUID_WICPixelFormat24bppRGB)) {
        detail::throwIfFailed(
            frame->CopyPixels(nullptr, rgbStride, rgbSize, out.rgb.data()),
            "readPng: CopyPixels(24bppRGB) failed");
    } else if (IsEqualGUID(srcFormat, GUID_WICPixelFormat24bppBGR)) {
        detail::throwIfFailed(
            frame->CopyPixels(nullptr, rgbStride, rgbSize, out.rgb.data()),
            "readPng: CopyPixels(24bppBGR) failed");
        for (std::size_t i = 0; i < totalRgbBytes; i += 3u) {
            std::swap(out.rgb[i], out.rgb[i + 2u]);
        }
    } else if (IsEqualGUID(srcFormat, GUID_WICPixelFormat32bppBGRA)) {
        detail::copy32bppToRgb(frame.get(), width, height, true, out.rgb);
    } else if (IsEqualGUID(srcFormat, GUID_WICPixelFormat32bppRGBA)) {
        detail::copy32bppToRgb(frame.get(), width, height, false, out.rgb);
    } else {
        detail::ComPtr<IWICFormatConverter> converter;
        detail::throwIfFailed(
            factory->CreateFormatConverter(converter.put()),
            "readPng: CreateFormatConverter failed");

        BOOL canConvert = FALSE;
        WICPixelFormatGUID dstFormat = GUID_WICPixelFormat32bppBGRA;
        bool dstIs24Rgb = false;
        detail::throwIfFailed(
            converter->CanConvert(srcFormat, dstFormat, &canConvert),
            "readPng: CanConvert failed");
        if (!canConvert) {
            dstFormat = GUID_WICPixelFormat24bppRGB;
            dstIs24Rgb = true;
            detail::throwIfFailed(
                converter->CanConvert(srcFormat, dstFormat, &canConvert),
                "readPng: CanConvert(24bppRGB) failed");
            if (!canConvert) {
                throw std::runtime_error("readPng: unsupported PNG pixel format");
            }
        }

        detail::throwIfFailed(
            converter->Initialize(frame.get(),
                                  dstFormat,
                                  WICBitmapDitherTypeNone,
                                  nullptr,
                                  0.0,
                                  WICBitmapPaletteTypeCustom),
            "readPng: format converter Initialize failed");

        if (dstIs24Rgb) {
            detail::throwIfFailed(
                converter->CopyPixels(nullptr, rgbStride, rgbSize, out.rgb.data()),
                "readPng: CopyPixels(converted 24bppRGB) failed");
        } else {
            detail::copy32bppToRgb(converter.get(), width, height, true, out.rgb);
        }
    }

    return out;
}

inline void writePng(const std::filesystem::path& path, const PngRgb& image) {
    if (path.empty()) {
        throw std::invalid_argument("writePng: empty file path");
    }

    const std::size_t expectedBytes =
        detail::validatePngRgbSize(image.width, image.height, "writePng");
    if (image.rgb.size() != expectedBytes) {
        throw std::invalid_argument("writePng: rgb buffer size does not match width * height * 3");
    }

    const std::wstring widePath = path.wstring();
    detail::ensurePathDoesNotExist(widePath, "writePng");

    const detail::ComPtr<IWICImagingFactory> factory = detail::createWicFactory("writePng");

    detail::ComPtr<IStream> memStream;
    detail::throwIfFailed(
        CreateStreamOnHGlobal(nullptr, TRUE, memStream.put()),
        "writePng: CreateStreamOnHGlobal failed");

    {
        detail::ComPtr<IWICBitmapEncoder> encoder;
        detail::throwIfFailed(
            factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, encoder.put()),
            "writePng: CreateEncoder(PNG) failed");
        detail::throwIfFailed(
            encoder->Initialize(memStream.get(), WICBitmapEncoderNoCache),
            "writePng: encoder Initialize failed");

        detail::ComPtr<IWICBitmapFrameEncode> frame;
        detail::throwIfFailed(
            encoder->CreateNewFrame(frame.put(), nullptr),
            "writePng: CreateNewFrame failed");
        detail::throwIfFailed(frame->Initialize(nullptr), "writePng: frame Initialize failed");
        detail::throwIfFailed(
            frame->SetSize(static_cast<UINT>(image.width), static_cast<UINT>(image.height)),
            "writePng: SetSize failed");

        WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
        detail::throwIfFailed(frame->SetPixelFormat(&format), "writePng: SetPixelFormat failed");
        if (!IsEqualGUID(format, GUID_WICPixelFormat24bppBGR)) {
            throw std::runtime_error("writePng: PNG encoder did not accept 24bppBGR");
        }

        constexpr std::size_t kStripTargetBytes = 256u * 1024u;
        const std::size_t rowBytes = image.width * 3u;
        const std::size_t maxStripRows = (std::max)(std::size_t{1u}, kStripTargetBytes / rowBytes);
        const std::size_t stripCapRows = (std::min)(image.height, maxStripRows);
        std::vector<std::uint8_t> bgrStrip(stripCapRows * rowBytes);

        for (std::size_t y = 0; y < image.height; y += stripCapRows) {
            const std::size_t rows = (std::min)(stripCapRows, image.height - y);
            const std::size_t chunkBytes = rows * rowBytes;
            const std::uint8_t* src = image.rgb.data() + y * rowBytes;
            for (std::size_t i = 0; i < chunkBytes; i += 3u) {
                bgrStrip[i + 0u] = src[i + 2u];
                bgrStrip[i + 1u] = src[i + 1u];
                bgrStrip[i + 2u] = src[i + 0u];
            }
            detail::throwIfFailed(
                frame->WritePixels(static_cast<UINT>(rows),
                                   static_cast<UINT>(rowBytes),
                                   static_cast<UINT>(chunkBytes),
                                   bgrStrip.data()),
                "writePng: WritePixels failed");
        }

        detail::throwIfFailed(frame->Commit(), "writePng: frame Commit failed");
        detail::throwIfFailed(encoder->Commit(), "writePng: encoder Commit failed");
    }

    STATSTG stat{};
    detail::throwIfFailed(memStream->Stat(&stat, STATFLAG_NONAME), "writePng: stream Stat failed");
    constexpr std::uint64_t kMaxEncodedBytes =
        static_cast<std::uint64_t>(kMaxPngRgbBytes) * 2u + 1024u * 1024u;
    if (stat.cbSize.QuadPart == 0u ||
        stat.cbSize.QuadPart > kMaxEncodedBytes ||
        stat.cbSize.QuadPart > static_cast<std::uint64_t>((std::numeric_limits<std::size_t>::max)())) {
        throw std::runtime_error("writePng: encoded PNG size is invalid or exceeds limit");
    }
    const std::size_t encodedSize = static_cast<std::size_t>(stat.cbSize.QuadPart);

    HGLOBAL hGlobal = nullptr;
    detail::throwIfFailed(
        GetHGlobalFromStream(memStream.get(), &hGlobal),
        "writePng: GetHGlobalFromStream failed");
    if (!hGlobal || GlobalSize(hGlobal) < encodedSize) {
        throw std::runtime_error("writePng: encoded memory buffer is invalid");
    }

    detail::GlobalLockGuard lock(hGlobal);
    if (!lock.data()) {
        throw std::runtime_error("writePng: GlobalLock failed");
    }

    detail::UniqueHandle file(CreateFileW(
        widePath.c_str(),
        GENERIC_WRITE,
        0,
        nullptr,
        CREATE_NEW,
        FILE_ATTRIBUTE_NORMAL,
        nullptr));
    if (!file) {
        const DWORD err = GetLastError();
        if (err == ERROR_FILE_EXISTS) {
            throw std::runtime_error("writePng: output file already exists");
        }
        throw std::runtime_error(detail::formatWin32Error("writePng: CreateFileW failed", err));
    }

    const auto* bytes = static_cast<const std::uint8_t*>(lock.data());
    std::size_t offset = 0;
    while (offset < encodedSize) {
        const std::size_t remaining = encodedSize - offset;
        constexpr std::size_t kMaxWriteChunk = 64u * 1024u * 1024u;
        const DWORD toWrite = static_cast<DWORD>((std::min)(remaining, kMaxWriteChunk));
        DWORD written = 0;
        if (!WriteFile(file.get(), bytes + offset, toWrite, &written, nullptr) || written == 0u) {
            const DWORD err = GetLastError();
            file.reset();
            DeleteFileW(widePath.c_str());
            throw std::runtime_error(detail::formatWin32Error("writePng: WriteFile failed", err));
        }
        offset += static_cast<std::size_t>(written);
    }
}

inline ImageMetrics comparePng(const std::filesystem::path& a,
                               const std::filesystem::path& b,
                               const std::filesystem::path& diff) {
    if (a.empty() || b.empty() || diff.empty()) {
        throw std::invalid_argument("comparePng: file paths must be non-empty");
    }

    detail::ensurePathDoesNotExist(diff.wstring(), "comparePng");

    const PngRgb imgA = readPng(a);
    const PngRgb imgB = readPng(b);
    if (imgA.width != imgB.width || imgA.height != imgB.height) {
        throw std::invalid_argument("comparePng: input PNG dimensions do not match");
    }

    ImageMetrics metrics = compareRgb(imgA.rgb, imgB.rgb, imgA.width, imgA.height);
    PngRgb diffImg{imgA.width, imgA.height, std::move(metrics.diff)};
    writePng(diff, diffImg);
    metrics.diff = std::move(diffImg.rgb);
    return metrics;
}

} // namespace pp
