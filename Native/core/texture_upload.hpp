#pragma once
#include "core/stex.hpp"
#include <cstddef>
#include <cstdint>
#include <stdexcept>
#include <utility>
#include <vector>

namespace pp {

inline constexpr std::uint32_t kMaxTextureUploadDimension = 4096u;
inline constexpr std::uint32_t kMaxTextureUploadLevels = 13u;
inline constexpr std::size_t kMaxTextureUploadTotalBytes = 96u * 1024u * 1024u;

enum class TextureMipPolicy : std::uint8_t {
    BaseOnly,
    DeclaredLevels,
};

enum class TextureUploadError : std::uint8_t {
    None,
    InvalidPolicy,
    InvalidFormat,
    InvalidDimensions,
    InvalidMipCount,
    InvalidMipIndex,
    InvalidMipDimensions,
    InvalidPitchOrSize,
    StorageLimitExceeded,
    InvalidSourceTexture,
    MissingOrInvalidMipSpan,
    OverlappingMipSpans,
};

struct TextureUploadValidation {
    TextureUploadError error = TextureUploadError::None;
    std::uint32_t levelIndex = 0;
    std::uint32_t expectedWidth = 0;
    std::uint32_t expectedHeight = 0;
    std::uint32_t actualWidth = 0;
    std::uint32_t actualHeight = 0;

    bool ok() const noexcept { return error == TextureUploadError::None; }
};

class TextureUploadException : public std::runtime_error {
public:
    explicit TextureUploadException(TextureUploadValidation validation);

    const TextureUploadValidation& validation() const noexcept { return validation_; }

private:
    TextureUploadValidation validation_{};
};

struct TextureUploadLevel {
    std::uint32_t level = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint32_t rowPitch = 0;
    std::uint32_t slicePitch = 0;
    std::vector<std::uint8_t> rgba;
};

struct TextureUploadPlan {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    StexFormat sourceFormat = StexFormat::Rgb888;
    StexAlphaSemantics alphaSemantics = StexAlphaSemantics::Opaque;
    TextureMipPolicy mipPolicy = TextureMipPolicy::BaseOnly;
    std::vector<TextureUploadLevel> levels;

    std::uint64_t totalRgbaBytes() const noexcept {
        std::uint64_t total = 0;
        for (const auto& lvl : levels) {
            total += static_cast<std::uint64_t>(lvl.rgba.size());
        }
        return total;
    }

    std::uint64_t totalPixels() const noexcept {
        std::uint64_t total = 0;
        for (const auto& lvl : levels) {
            total += static_cast<std::uint64_t>(lvl.width) * static_cast<std::uint64_t>(lvl.height);
        }
        return total;
    }
};

const char* textureUploadErrorMessage(TextureUploadError error) noexcept;

std::uint32_t maxTextureMipLevels(std::uint32_t width, std::uint32_t height) noexcept;

std::pair<std::uint32_t, std::uint32_t> nextTextureMipDimensions(
    std::uint32_t width, std::uint32_t height) noexcept;

TextureUploadValidation inspectTextureUploadPlan(const TextureUploadPlan& plan) noexcept;

void validateTextureUploadPlan(const TextureUploadPlan& plan);

TextureUploadValidation inspectStexTextureUpload(
    const StexTexture& texture, TextureMipPolicy policy) noexcept;

TextureUploadValidation tryBuildTextureUploadPlan(
    const StexTexture& texture, TextureMipPolicy policy, TextureUploadPlan& outPlan);

TextureUploadPlan buildTextureUploadPlan(
    const StexTexture& texture, TextureMipPolicy policy);

} // namespace pp
