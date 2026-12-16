#include "png_compare.hpp"

#include <cmath>
#include <exception>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace {

struct ComScope {
    HRESULT hr = E_FAIL;
    bool active = false;

    ComScope() noexcept : hr(CoInitializeEx(nullptr, COINIT_MULTITHREADED)) {
        active = SUCCEEDED(hr);
    }

    ~ComScope() noexcept {
        if (active) {
            CoUninitialize();
        }
    }

    ComScope(const ComScope&) = delete;
    ComScope& operator=(const ComScope&) = delete;
};

} // namespace

int wmain(int argc, wchar_t* argv[]) {
    if (argc != 4) {
        std::cerr << "Usage: FrameCompare a.png b.png diff.png\n";
        return 1;
    }

    try {
        ComScope com;
        if (FAILED(com.hr) && com.hr != RPC_E_CHANGED_MODE) {
            throw std::runtime_error(
                pp::detail::formatHResult("CoInitializeEx failed", com.hr));
        }

        const pp::ImageMetrics metrics = pp::comparePng(
            std::filesystem::path(argv[1]),
            std::filesystem::path(argv[2]),
            std::filesystem::path(argv[3]));

        std::cout << std::fixed << std::setprecision(6);
        if (std::isinf(metrics.psnr)) {
            std::cout << "PSNR: inf\n";
        } else {
            std::cout << "PSNR: " << metrics.psnr << "\n";
        }
        std::cout << "SSIM: " << metrics.ssim << "\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "FrameCompare error: " << ex.what() << "\n";
        return 1;
    } catch (...) {
        std::cerr << "FrameCompare error: unknown exception\n";
        return 1;
    }
}
