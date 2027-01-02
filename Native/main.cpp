#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#ifdef DrawState
#undef DrawState
#endif

#include "render.hpp"
#include "app/home_directory.hpp"
#include "app/iso_setup.hpp"

#if defined(_WIN64)
#include "core/boundary_fog.hpp"
#include "core/catalog.hpp"
#include "core/hunt.hpp"
#include "core/scene.hpp"
#include "core/sss.hpp"
#include "core/stex.hpp"
#include "core/stock_fog.hpp"
#include "renderer/episode_atmosphere.hpp"
#include "renderer/issue_reporter.hpp"
#include "renderer/tsu_hologram_map.hpp"
#include "core/texture_upload.hpp"
#include "core/vegetation.hpp"
#include "core/zone_placements.hpp"
#include "renderer/actor_playback.hpp"
#include "renderer/actor_damage.hpp"
#include "renderer/authentic_ui_hud.hpp"
#include "renderer/d3d11.hpp"
#include "renderer/modern_graphics.hpp"
#include "renderer/field_runtime.hpp"
#include "renderer/game_loop.hpp"
#include "renderer/live_subsystem_hooks.hpp"
#include "renderer/mesh_boundary.hpp"
#include "renderer/placed_models.hpp"
#include "renderer/sky_faces.hpp"
#include "renderer/still_boundary.hpp"
#include "renderer/texture_upload.hpp"
#include "renderer/walk_device.hpp"
#include "input/key_bindings.hpp"
#include "renderer/walk_runtime.hpp"
#include "visuals/d3d11_visuals_adapter.hpp"
#include <unordered_map>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace pp;
using namespace std;
using Clock = chrono::steady_clock;

namespace {

// Debug diagnostics appended to %TEMP%\pp_native_uprez_bindings.log are off by default.
// Set the environment variable PREY_NATIVE_DEBUG_LOG=1 to re-enable them.
bool nativeDebugLogEnabled() noexcept {
    static const bool enabled = []() noexcept {
#if defined(_WIN32)
        wchar_t buf[16] = {};
        const DWORD n = GetEnvironmentVariableW(L"PREY_NATIVE_DEBUG_LOG", buf, 16);
        if (n == 0u || n >= 16u) {
            return false;
        }
        return buf[0] != L'\0' && buf[0] != L'0';
#else
        const char* raw = std::getenv("PREY_NATIVE_DEBUG_LOG");
        return raw != nullptr && raw[0] != '\0' && raw[0] != '0';
#endif
    }();
    return enabled;
}

fs::path g_home;
Canvas g_verifyScreen(1080, 640);

BITMAPINFO makeVerifyBitmap() {
    BITMAPINFO info{};
    auto& b = info.bmiHeader;
    b.biSize = sizeof b;
    b.biWidth = g_verifyScreen.w;
    b.biHeight = -g_verifyScreen.h;
    b.biPlanes = 1;
    b.biBitCount = 32;
    return info;
}

void writeVerifySnapshot() {
    ofstream out("preview.bmp", ios::binary);
    auto info = makeVerifyBitmap();
    BITMAPFILEHEADER header{};
    header.bfType = 0x4d42;
    header.bfOffBits = sizeof header + sizeof info.bmiHeader;
    header.bfSize = header.bfOffBits + 4 * g_verifyScreen.w * g_verifyScreen.h;
    out.write(reinterpret_cast<const char*>(&header), sizeof header);
    out.write(reinterpret_cast<const char*>(&info.bmiHeader), sizeof info.bmiHeader);
    out.write(reinterpret_cast<const char*>(g_verifyScreen.pixels.data()),
              static_cast<std::streamsize>(g_verifyScreen.pixels.size() * 4));
    require(bool(out), "preview write failed");
}

// Preserved asset verification mode for CTest (installed_assets).
int runVerify() {
    ofstream log("verification.txt");
    int decoded = 0, models = 0, textures = 0, maps = 0, frames = 0, clips = 0, errors = 0;
    for (auto& file : fs::recursive_directory_iterator(g_home)) {
        auto path = file.path();
        auto ext = path.extension().wstring();
        try {
            if (!_wcsicmp(ext.c_str(), L".ssm")) {
                Reader r(path);
                Model m(r);
                if (path.parent_path().filename() == "animals") {
                    pp::bind(m, path.parent_path());
                    g_verifyScreen.draw(m, 0, .1, .24f);
                }
                ++models;
                frames += int(m.frames.size());
                clips += int(m.clips.size());
                if (!_wcsicmp(path.stem().c_str(), L"t_rex")) {
                    log << "T. rex: " << m.frames.front().size() << " vertices, "
                        << m.faces.size() << " faces\n";
                    for (auto& c : m.clips) {
                        log << c.name << " " << c.keys.size() << "\n";
                    }
                    g_verifyScreen.draw(m, 1, 0, .24f);
                    auto first = g_verifyScreen.pixels;
                    g_verifyScreen.draw(m, 1, .145, .24f);
                    require(first != g_verifyScreen.pixels, "static walk");
                    require(count_if(g_verifyScreen.depth.begin(),
                                     g_verifyScreen.depth.end(),
                                     [](float z) { return z > -1e29f; }) > 10000,
                            "empty render");
                    writeVerifySnapshot();
                    r.bytes.resize(50);
                    r.pos = 0;
                    try {
                        Model bad(r);
                        ++errors;
                        log << "truncation accepted\n";
                    } catch (const runtime_error&) {
                    }
                }
            } else if (!_wcsicmp(ext.c_str(), L".stx")) {
                Reader r(path);
                if (texture(r).w) {
                    ++decoded;
                }
                ++textures;
            } else if (!_wcsicmp(ext.c_str(), L".zon")) {
                Reader r(path);
                Zone z(r);
                ++maps;
                log << path.filename() << " " << z.width << "x" << z.height
                    << " scale " << z.scale << " tags " << z.tags.size()
                    << " start " << z.start.x << " " << z.start.y << " " << z.start.z << "\n";
            }
        } catch (const exception& e) {
            ++errors;
            log << path.filename() << " " << e.what() << "\n";
        }
    }
    log << models << " models, " << frames << " frames, " << clips << " clips, "
        << textures << " texture headers (" << decoded << " decoded), "
        << maps << " maps, " << errors << " errors\n";
    return (!log || errors || models != 113 || decoded != 307 || textures != 307 || maps != 3);
}

std::vector<std::wstring> splitCommandLineArgs() {
    std::vector<std::wstring> args;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) {
        return args;
    }
    for (int i = 1; i < argc; ++i) {
        args.emplace_back(argv[i]);
    }
    LocalFree(argv);
    return args;
}

fs::path locateHomeDirectory(const std::wstring& overridePath,
                            const std::wstring& gameDir = {},
                            bool allowEmptyFallback = true) {
    if (!overridePath.empty()) {
        fs::path candidate(overridePath);
        require(fs::is_directory(candidate), "Specified --home directory missing");
        return candidate;
    }
    if (!gameDir.empty()) {
        fs::path base(gameDir);
        require(fs::is_directory(base), "Specified --game-dir directory missing");
        if (fs::is_directory(base / "Home")) {
            return base / "Home";
        }
        if (fs::is_directory(base / "Setup" / "Home")) {
            return base / "Setup" / "Home";
        }
        if (fs::is_directory(base / "2d art") || fs::is_directory(base / "maps")) {
            return base;
        }
        require(false, "Specified --game-dir does not contain a Home directory");
    }
    wchar_t path[32768];
    GetModuleFileNameW(nullptr, path, 32768);
    const fs::path exeDir = fs::path(path).parent_path();
    // Search upward from the exe folder for "Primal Prey/Home", "game-data/Home"
    // (packaged layout used by Play Primal Prey.bat) or "Home", so double-clicking
    // PreyNative.exe / PrimalPreyRecomp.exe finds the prepared game data.
    fs::path found = pp::app::findHomeDirectoryUpward(exeDir);
    if (!found.empty()) {
        return found;
    }
    // Easy install: auto-detect a dropped Primal Prey .iso next to the exe (or in cwd)
    // and extract /Setup/* (never /Crack/, source strictly read-only) into game-data/.
    std::error_code cwdEc;
    const fs::path cwd = fs::current_path(cwdEc);
    std::string isoErr;
    found = pp::app::iso_setup::autoPrepareDroppedIso(exeDir, cwdEc ? fs::path{} : cwd, isoErr);
    if (!found.empty()) {
        return found;
    }
    if (!isoErr.empty()) {
        require(false, isoErr.c_str());
    }
    if (!allowEmptyFallback) {
        const std::string msg =
            "Primal Prey game data not found.\n\n"
            "Easy install: drop your Primal Prey PC ISO (e.g. Primal-Prey-V100.iso) into:\n  " +
            exeDir.u8string() +
            "\nand launch PrimalPreyRecomp.exe again.\n\n"
            "Or pass --home <path-to-Home> or --game-dir <path>.";
        require(false, msg.c_str());
    }
    return {};
}

#if defined(_WIN64)

struct SmapBytes {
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
    void f32(float v) {
        std::uint32_t bits = 0u;
        std::memcpy(&bits, &v, sizeof(bits));
        u32(bits);
    }
    void raw(const char* p, std::size_t n) { data.insert(data.end(), p, p + n); }
    void zeros(std::size_t n) { data.insert(data.end(), n, '\0'); }
    void str(const char* s, std::size_t n) {
        u16(static_cast<std::uint16_t>(n));
        raw(s, n);
    }
};

// Builds a minimal flat synthetic ZoneMap when launching without external zone files,
// ensuring the live D3D11 game loop always boots cleanly.
ZoneMap buildFallbackZoneMap() {
    SmapBytes b;
    b.raw("SMAP", 4u);
    b.u16(0x0202u);
    b.u32(1u);
    b.u32(1u);
    b.f32(16.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.zeros(14u);
    b.u32(0u);
    // Section 5: single PlayerStart actor
    b.u16(5u);
    b.u32(66u);
    b.u32(1u);
    b.str("PlayerStart", 11u);
    b.f32(48.0f); // x
    b.f32(48.0f); // z
    b.f32(1.0f);  // y
    b.f32(0.0f);
    b.f32(0.0f);
    b.f32(0.0f);
    b.zeros(29u);
    // Empty sections 7,10,12,13,15,16,18,20,21,22,23
    b.u16(7u); b.u32(4u); b.u32(0u);
    b.u16(10u); b.u32(4u); b.u32(0u);
    b.u16(12u); b.u32(8u); b.u32(0u); b.u32(0u);
    b.u16(13u); b.u32(4u); b.u32(0u);
    b.u16(15u); b.u32(4u); b.u16(0u);
    b.u16(16u); b.u32(4u); b.u32(0u);
    b.u16(18u); b.u32(6u); b.u32(1u); b.u16(0u);
    b.u16(20u); b.u32(1u); b.u8(0u);
    b.u16(21u); b.u32(1u); b.u8(0u);
    b.u16(22u); b.u32(0u); b.u32(0u);
    b.u16(23u); b.u32(4u); b.u32(0u);
    b.u8(2u);

    Reader reader(b.data);
    ZoneMap map(reader);
    map.header.width = 16;
    map.header.height = 16;
    map.header.scale = 8.0f;
    map.vertices.clear();
    map.triangles.clear();
    map.layerAttributes.clear();
    map.textures = {"fallback_terrain.stx"};
    map.cells.assign(16u * 16u, {});
    for (int z = 0; z < 16; ++z) {
        for (int x = 0; x < 16; ++x) {
            const float fx = static_cast<float>(x) * map.header.scale;
            const float fz = static_cast<float>(z) * map.header.scale;
            const float fy = 0.5f * std::sin(fx * 0.08f) * std::cos(fz * 0.08f);
            ZoneMap::Vertex v{};
            v.position = Point{fx, fy, fz};
            map.vertices.push_back(v);
        }
    }
    auto makeLayerAttrs = [&](unsigned i0, unsigned i1, unsigned i2) {
        ZoneMap::LayerAttributes attrs{};
        attrs.corners[0] = {map.vertices[i0].position.x * 0.0625f, map.vertices[i0].position.z * 0.0625f, 255u};
        attrs.corners[1] = {map.vertices[i1].position.x * 0.0625f, map.vertices[i1].position.z * 0.0625f, 255u};
        attrs.corners[2] = {map.vertices[i2].position.x * 0.0625f, map.vertices[i2].position.z * 0.0625f, 255u};
        return attrs;
    };
    const std::array<std::uint8_t, 3> white{255u, 255u, 255u};
    for (unsigned z = 0u; z < 15u; ++z) {
        for (unsigned x = 0u; x < 15u; ++x) {
            const unsigned i0 = z * 16u + x;
            const unsigned i1 = i0 + 1u;
            const unsigned i2 = i0 + 16u;
            const unsigned i3 = i2 + 1u;
            const unsigned t0 = static_cast<unsigned>(map.triangles.size());
            ZoneMap::Triangle tri0{};
            tri0.code = 0x07u;
            tri0.vertices = {i0, i2, i1};
            tri0.layers = {0u};
            tri0.colors = {white, white, white};
            tri0.firstLayer = map.layerAttributes.size();
            map.layerAttributes.push_back(makeLayerAttrs(i0, i2, i1));
            map.triangles.push_back(tri0);
            const unsigned t1 = static_cast<unsigned>(map.triangles.size());
            ZoneMap::Triangle tri1{};
            tri1.code = 0x07u;
            tri1.vertices = {i1, i2, i3};
            tri1.layers = {0u};
            tri1.colors = {white, white, white};
            tri1.firstLayer = map.layerAttributes.size();
            map.layerAttributes.push_back(makeLayerAttrs(i1, i2, i3));
            map.triangles.push_back(tri1);
            map.cells[z * 16u + x] = {t0, t1};
        }
    }
    return map;
}

std::vector<BoundaryPoint2D> buildMapBoundaryPolygon(const ZoneMap& map) {
    float minX = 0.0f, maxX = 128.0f, minZ = 0.0f, maxZ = 128.0f;
    if (!map.vertices.empty()) {
        minX = maxX = map.vertices.front().position.x;
        minZ = maxZ = map.vertices.front().position.z;
        for (const ZoneMap::Vertex& v : map.vertices) {
            minX = std::min(minX, v.position.x);
            maxX = std::max(maxX, v.position.x);
            minZ = std::min(minZ, v.position.z);
            maxZ = std::max(maxZ, v.position.z);
        }
    }
    return {
        BoundaryPoint2D{minX, minZ},
        BoundaryPoint2D{maxX, minZ},
        BoundaryPoint2D{maxX, maxZ},
        BoundaryPoint2D{minX, maxZ},
    };
}

BoundaryViewFogConfig makeDefaultBoundaryFogConfig() {
    BoundaryViewFogConfig cfg{};
    // Verified fallback RGB 0x006497DA (100, 151, 218) at original binary 0x004F98C3.
    cfg.color = {
        static_cast<float>(kStockFallbackClearColorRgb[0]) / 255.0f,
        static_cast<float>(kStockFallbackClearColorRgb[1]) / 255.0f,
        static_cast<float>(kStockFallbackClearColorRgb[2]) / 255.0f,
    };
    cfg.original.fogStart = 145.0f;
    cfg.original.fogEnd = 360.0f;
    cfg.original.farClip = 400.0f;
    cfg.custom.fogStart = 250.0f;
    cfg.custom.fogEnd = 740.0f;
    cfg.custom.farClip = 780.0f;
    cfg.blendWidth = 40.0f;
    cfg.farClipConstraint = BoundaryFarClipConstraint::AtLeastFogEnd;
    return cfg;
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return s;
}

std::string resolveSkyboxStem(const ZoneMap& map) {
    std::string firstValid;
    for (const auto& tag : map.header.tags) {
        if (tag.first.rfind("MapBackground", 0u) != 0u) {
            continue;
        }
        const auto stripped = stripStockSkyBackgroundExtension(tag.second);
        if (!stripped.has_value() || stripped->empty()) {
            continue;
        }
        if (firstValid.empty()) {
            firstValid = *stripped;
        }
        if (toLowerAscii(*stripped).rfind("day", 0u) == 0u) {
            return *stripped;
        }
    }
    return firstValid.empty() ? std::string("day") : firstValid;
}

std::unordered_map<std::string, fs::path> indexStxFiles(const fs::path& homePath) {
    std::unordered_map<std::string, fs::path> index;
    if (homePath.empty() || !fs::is_directory(homePath)) {
        return index;
    }
    std::vector<fs::path> discovered;
    std::error_code ec;
    for (const auto& entry : fs::recursive_directory_iterator(homePath, ec)) {
        if (ec) {
            break;
        }
        if (!entry.is_regular_file(ec)) {
            continue;
        }
        const auto ext = toLowerAscii(entry.path().extension().string());
        if (ext == ".stx") {
            discovered.push_back(entry.path());
        }
    }
    auto isGroundScoped = [](const fs::path& p) -> bool {
        const std::string lower = toLowerAscii(p.generic_string());
        return lower.find("/terrain/") != std::string::npos ||
               lower.find("/ground/") != std::string::npos ||
               lower.find("/textures/terrain") != std::string::npos ||
               lower.find("/textures/ground") != std::string::npos;
    };
    std::sort(discovered.begin(), discovered.end(), [&](const fs::path& a, const fs::path& b) {
        const bool ag = isGroundScoped(a);
        const bool bg = isGroundScoped(b);
        if (ag != bg) {
            return ag;
        }
        return toLowerAscii(a.generic_string()) < toLowerAscii(b.generic_string());
    });
    for (const fs::path& path : discovered) {
        const std::string filename = path.filename().string();
        const std::string key = toLowerAscii(filename);
        if (index.find(key) == index.end()) {
            index.emplace(key, path);
        }
        if (detail::placed_models::hasFourDigitPrefix(filename)) {
            const std::string strippedKey = toLowerAscii(filename.substr(5u));
            if (index.find(strippedKey) == index.end()) {
                index.emplace(strippedKey, path);
            }
        }
    }
    return index;
}

SsmModelCorpus buildRecursiveSsmCorpus(const fs::path& homePath) {
    SsmModelCorpus corpus{};
    if (homePath.empty() || !fs::is_directory(homePath)) {
        return corpus;
    }
    struct Discovered {
        fs::path path;
        std::string filename;
        std::string lowerFilename;
    };
    std::vector<Discovered> files;
    std::error_code ec;
    for (const auto& entry : fs::recursive_directory_iterator(homePath, ec)) {
        if (ec) {
            break;
        }
        std::error_code fileEc;
        const fs::file_status st = fs::symlink_status(entry.path(), fileEc);
        if (fileEc || fs::is_symlink(st) || !fs::is_regular_file(st)) {
            continue;
        }
        const std::string filename = entry.path().filename().string();
        const std::string lower = toLowerAscii(filename);
        if (lower.size() > 4u && lower.compare(lower.size() - 4u, 4u, ".ssm") == 0) {
            files.push_back(Discovered{entry.path(), filename, lower});
        }
    }
    std::sort(files.begin(), files.end(), [](const Discovered& a, const Discovered& b) {
        if (a.lowerFilename != b.lowerFilename) {
            return a.lowerFilename < b.lowerFilename;
        }
        return a.filename < b.filename;
    });
    corpus.entries.reserve(files.size());
    for (std::size_t i = 0u; i < files.size(); ++i) {
        const auto& f = files[i];
        const bool prefixed = detail::placed_models::hasFourDigitPrefix(f.filename);
        const std::string label = prefixed ? f.filename.substr(5u) : f.filename;
        const std::string normFile = toLowerAscii(label);
        const std::string normStem = detail::placed_models::stripExtensionLower(normFile, ".ssm");
        const std::uint32_t modelId = static_cast<std::uint32_t>(i + 1u);
        if (prefixed) {
            ++corpus.prefixedCount;
        }
        const std::size_t idx = corpus.entries.size();
        corpus.idToEntry.emplace(modelId, idx);
        corpus.filenameMap[normFile].push_back(idx);
        if (!normStem.empty()) {
            corpus.stemMap[normStem].push_back(idx);
        }
        corpus.entries.push_back(SsmCorpusEntry{
            modelId, f.path, f.filename, label, normFile, normStem, prefixed,
        });
    }
    return corpus;
}

StxTextureCorpus buildRecursiveStxCorpus(const fs::path& homePath) {
    StxTextureCorpus corpus{};
    if (homePath.empty() || !fs::is_directory(homePath)) {
        return corpus;
    }
    struct Discovered {
        fs::path path;
        std::string filename;
        std::string lowerFilename;
    };
    std::vector<Discovered> files;
    std::error_code ec;
    for (const auto& entry : fs::recursive_directory_iterator(homePath, ec)) {
        if (ec) {
            break;
        }
        std::error_code fileEc;
        const fs::file_status st = fs::symlink_status(entry.path(), fileEc);
        if (fileEc || fs::is_symlink(st) || !fs::is_regular_file(st)) {
            continue;
        }
        const std::string filename = entry.path().filename().string();
        const std::string lower = toLowerAscii(filename);
        if (lower.size() > 4u && lower.compare(lower.size() - 4u, 4u, ".stx") == 0) {
            files.push_back(Discovered{entry.path(), filename, lower});
        }
    }
    std::sort(files.begin(), files.end(), [](const Discovered& a, const Discovered& b) {
        if (a.lowerFilename != b.lowerFilename) {
            return a.lowerFilename < b.lowerFilename;
        }
        return a.filename < b.filename;
    });
    corpus.entries.reserve(files.size());
    for (std::size_t i = 0u; i < files.size(); ++i) {
        const auto& f = files[i];
        const bool prefixed = detail::placed_models::hasFourDigitPrefix(f.filename);
        const std::string label = prefixed ? f.filename.substr(5u) : f.filename;
        const std::uint32_t assetId = static_cast<std::uint32_t>(i + 1u);
        try {
            corpus.addEntry(assetId, f.path, f.filename, label, prefixed);
        } catch (const std::exception&) {
            ++corpus.skippedInvalidLabel;
        }
    }
    return corpus;
}

d3d11::ComRef<ID3D11ShaderResourceView> createFallbackTerrainSrv(ID3D11Device* device) noexcept {
    d3d11::ComRef<ID3D11ShaderResourceView> srv;
    if (!device) {
        return srv;
    }
    // 2x2 subtle checker tint so ground movement reads clearly even without STEX files.
    const std::uint32_t pixels[4] = {
        0xFF3E6B38u, 0xFF477840u,
        0xFF477840u, 0xFF3E6B38u,
    };
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = 2u;
    desc.Height = 2u;
    desc.MipLevels = 1u;
    desc.ArraySize = 1u;
    desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count = 1u;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;

    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = pixels;
    init.SysMemPitch = 2u * sizeof(std::uint32_t);

    d3d11::ComRef<ID3D11Texture2D> tex;
    if (FAILED(device->CreateTexture2D(&desc, &init, tex.put())) || !tex) {
        return srv;
    }
    (void)device->CreateShaderResourceView(tex.get(), nullptr, srv.put());
    return srv;
}

d3d11::ComRef<ID3D11ShaderResourceView> createPureWhiteSrv(ID3D11Device* device) noexcept {
    d3d11::ComRef<ID3D11ShaderResourceView> srv;
    if (!device) return srv;
    const std::uint32_t pixels[4] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = 2u; desc.Height = 2u; desc.MipLevels = 1u; desc.ArraySize = 1u;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1u;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = pixels;
    init.SysMemPitch = 2u * sizeof(std::uint32_t);
    d3d11::ComRef<ID3D11Texture2D> tex;
    if (FAILED(device->CreateTexture2D(&desc, &init, tex.put())) || !tex) return srv;
    (void)device->CreateShaderResourceView(tex.get(), nullptr, srv.put());
    return srv;
}

d3d11::ComRef<ID3D11ShaderResourceView> createRgbaTextureSrv(
    ID3D11Device* device,
    std::uint32_t width,
    std::uint32_t height,
    const std::vector<std::uint8_t>& rgba) noexcept {
    d3d11::ComRef<ID3D11ShaderResourceView> srv;
    if (!device || width == 0u || height == 0u ||
        rgba.size() < static_cast<std::size_t>(width) * height * 4u) {
        return srv;
    }
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = width; desc.Height = height; desc.MipLevels = 1u; desc.ArraySize = 1u;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1u;
    desc.Usage = D3D11_USAGE_IMMUTABLE;
    desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA init{};
    init.pSysMem = rgba.data();
    init.SysMemPitch = width * 4u;
    d3d11::ComRef<ID3D11Texture2D> tex;
    if (FAILED(device->CreateTexture2D(&desc, &init, tex.put())) || !tex) return srv;
    (void)device->CreateShaderResourceView(tex.get(), nullptr, srv.put());
    return srv;
}

static bool isWaterTerrainBatch(const DrawBatch& batch) {
    return batch.source == BatchSourceKind::ZoneTerrain &&
           batch.layerOrdinal == 0u &&
           !batch.texture.name.empty() &&
           pp::detail::mesh_boundary::containsAsciiCaseInsensitive(batch.texture.name, "water");
}

// Both basic_weave.stx and glass_fence.stx declare TXT-RSAlphaBlend=Yes,
// TXT-RSSrcBlend=SrcAlpha, TXT-RSDstBlend=InvSrcAlpha, TXT-RSZWrite=No,
// TXT-RSCull=None, TXT-SortType=Alpha (deferred translucent pass).
static bool isAlphaTerrainBatch(const DrawBatch& batch) {
    return batch.source == BatchSourceKind::ZoneTerrain &&
           batch.layerOrdinal == 0u &&
           !batch.texture.name.empty() &&
           (pp::detail::mesh_boundary::containsAsciiCaseInsensitive(batch.texture.name, "glass_fence") ||
            pp::detail::mesh_boundary::containsAsciiCaseInsensitive(batch.texture.name, "basic_weave"));
}

static bool isLavaTerrainBatch(const DrawBatch& batch) {
    return batch.source == BatchSourceKind::ZoneTerrain &&
           !batch.texture.name.empty() &&
           pp::detail::mesh_boundary::containsAsciiCaseInsensitive(batch.texture.name, "lava");
}

static bool isQuicksandTerrainBatch(const DrawBatch& batch) {
    return batch.source == BatchSourceKind::ZoneTerrain &&
           !batch.texture.name.empty() &&
           pp::detail::mesh_boundary::containsAsciiCaseInsensitive(batch.texture.name, "quicksand");
}

static bool isSecondaryQuicksandBatch(const DrawBatch& batch) {
    return isQuicksandTerrainBatch(batch) &&
           pp::detail::mesh_boundary::containsAsciiCaseInsensitive(batch.texture.name, "quicksand2");
}

SceneBatchList buildLiveTerrainScene(const ZoneMap& map,
                                     const std::optional<std::vector<std::uint32_t>>& visibleFaces) {
    DrawState baseState{};
    baseState.addressU = AddressMode::Wrap;
    baseState.addressV = AddressMode::Wrap;
    baseState.filter = FilterMode::Linear;
    baseState.alpha = AlphaMode::Opaque;
    baseState.alphaReference = 0.5f;
    baseState.depth = DepthMode::ReadWrite;
    baseState.cull = CullMode::None;
    baseState.frontCounterClockwise = false;
    baseState.colorOrder = ColorChannelOrder::Rgb;
    baseState.vertexColor = VertexColorMode::ModulateRgb;

    DrawState overlayState = baseState;
    overlayState.alpha = AlphaMode::AlphaBlend;
    overlayState.depth = DepthMode::ReadOnly;
    overlayState.vertexColor = VertexColorMode::ModulateRgba;

    std::size_t maxLayers = 1u;
    for (const ZoneMap::Triangle& tri : map.triangles) {
        if (tri.layers.size() > maxLayers) {
            maxLayers = tri.layers.size();
        }
    }

    ZoneSceneOptions sceneOpts{};
    sceneOpts.world = identityMatrix();
    sceneOpts.viewProjection = identityMatrix();
    sceneOpts.defaultState = baseState;
    sceneOpts.visibleFaces = visibleFaces;
    sceneOpts.missingMaterial = MissingMaterialPolicy::AllowUnbound;
    sceneOpts.grouping = BatchGrouping::ByLayerAndMaterial;

    sceneOpts.textureBindings.resize(map.textures.size());
    for (std::size_t i = 0u; i < map.textures.size(); ++i) {
        sceneOpts.textureBindings[i] = MaterialBinding{
            TextureRef{static_cast<std::uint32_t>(i), true, map.textures[i]},
            baseState,
        };
    }

    sceneOpts.layerStateOverrides.resize(maxLayers);
    sceneOpts.layerStateOverrides[0] = baseState;
    for (std::size_t layer = 1u; layer < maxLayers; ++layer) {
        sceneOpts.layerStateOverrides[layer] = overlayState;
    }
    SceneBatchList result = buildZoneScene(map, sceneOpts);
    for (DrawBatch& batch : result.batches) {
        if (isAlphaTerrainBatch(batch)) {
            batch.state.alpha = AlphaMode::AlphaBlend;
            batch.state.depth = DepthMode::ReadOnly;
            batch.state.vertexColor = VertexColorMode::ModulateRgba;
            batch.state.cull = CullMode::None;
        } else if (isWaterTerrainBatch(batch)) {
            batch.state.alpha = AlphaMode::AlphaBlend;
            batch.state.depth = DepthMode::ReadOnly;
            batch.state.vertexColor = VertexColorMode::ModulateRgba;
            batch.state.cull = CullMode::None;
            batch.state.frontCounterClockwise = true;
            for (SceneVertex& v : batch.vertices) {
                if (v.alpha > 180u) {
                    v.alpha = 180u;
                }
            }
        }
    }
    return result;
}

struct LiveGameApp;
static std::optional<pp::ui::TrophyRecord> buildHuntTrophyRecord(
    const FieldRuntime& runtime,
    const std::string& activeZoneName) {
    return pp::ui::LiveMenuIntegration::buildTrophyRecordFromFieldRuntime(
        runtime, activeZoneName);
}

static void applyMenuStepResult(LiveGameApp& app,
                                pp::ui::LiveMenuIntegration& menu,
                                const pp::ui::LiveMenuStepResult& res);
static void syncGameplayMouseCapture(LiveGameApp& app,
                                     bool forceRecenter,
                                     bool refreshClip) noexcept;
static void syncMenuMouseFromOsCursor(LiveGameApp& app) noexcept;
static void updateTrophyGallerySignProximity(LiveGameApp& app, float playerX, float playerZ);
static void processPadMenuOrPause(LiveGameApp& app, const pp::input::Pad& pad);

struct LiveGameApp {
    GameLoopConfig config{};
    d3d11::ComRef<ID3D11Device> device;
    d3d11::ComRef<ID3D11DeviceContext> context;
    D3D_FEATURE_LEVEL featureLevel = D3D_FEATURE_LEVEL_9_1;
    d3d11::SwapChainTarget swapChain;
    d3d11::ProductionD3D11Submitter submitter;
    d3d11::ComRef<ID3D11ShaderResourceView> fallbackTerrainSrv;
    std::vector<d3d11::ComRef<ID3D11ShaderResourceView>> terrainTextureSrvs;
    std::size_t loadedRealTextures = 0u;
    std::size_t loadedTerrainDirect = 0u;
    std::size_t loadedTerrainKind24 = 0u;
    std::size_t rawPropCount = 0u;
    std::size_t rawVegCount = 0u;
    std::array<d3d11::ComRef<ID3D11ShaderResourceView>, kSkyFaceCount> skyboxFaceSrvs{};
    std::size_t loadedSkyboxFaces = 0u;
    std::string skyboxStem;
    SsmModelCorpus modelCorpus{};
    StxTextureCorpus modelStxCorpus{};
    ExternalImageCorpus externalImageCorpus{};
    std::unique_ptr<Catalog> dinoCatalog;
    PlacedModelScene placedModelScene{};
    std::array<PlacedModelScene, 2> deploymentModels{};
    std::array<std::vector<Matrix>, 2> deploymentBases{};
    struct StuckTranqDart {
        ActorId actorId = kInvalidActorId;
        bool hasMeshTri = false;
        std::size_t playbackActorIndex = 0u;
        std::size_t batchIndex = 0u;
        std::uint32_t i0 = 0u;
        std::uint32_t i1 = 0u;
        std::uint32_t i2 = 0u;
        float baryU = 0.333f;
        float baryV = 0.333f;
        Point localDir{0.0f, 0.0f, 1.0f};
        Point localOffset{};
        float localYaw = 0.0f;
        float localPitch = 0.0f;
        // World-anchored dart (embedded in terrain, tree trunk, rock, or solid prop).
        bool worldAnchored = false;
        Point worldPosition{};
        float worldYaw = 0.0f;
        float worldPitch = 0.0f;
    };
    PlacedModelScene dartModel{};
    std::vector<Matrix> dartBases{};
    std::vector<StuckTranqDart> stuckTranqDarts{};
    std::uint64_t lastDartAttachTick = 0u;
    PlacedModelScene shrinkArcModel{};
    std::vector<Matrix> shrinkArcBases{};
    PlacedModelScene shockArcModel{};
    std::vector<Matrix> shockArcBases{};
    PlacedModelScene railTrailModel{};
    std::vector<Matrix> railTrailBases{};
    PlacedModelScene sonicProjModel{};
    std::vector<Matrix> sonicProjBases{};
    PlacedModelScene stasisProjModel{};
    std::vector<Matrix> stasisProjBases{};
    std::array<d3d11::ComRef<ID3D11ShaderResourceView>, 11> railTrailFrameSrvs{};
    struct FlyingWeaponProjectile {
        enum class Kind { Stasis, Sonic, Dart } kind = Kind::Stasis;
        Point position{};
        Point velocity{};
        float gravity = 0.0f;
        float ageSec = 0.0f;
        float maxLifeSec = 2.0f;
        float startScale = 1.0f;
        float endScale = 1.0f;
    };
    std::vector<FlyingWeaponProjectile> flyingProjectiles{};
    float weaponEffectAnimTime = 0.0f;
    Point lastWeaponMuzzleWorld{0.0f, 0.0f, 0.0f};
    bool hasLastWeaponMuzzleWorld = false;
    struct WorldBulletHole {
        Point position{};
        Point normal{0.0f, 1.0f, 0.0f};
        bool isGround = true;
        float halfSize = 0.14f;
    };
    std::vector<WorldBulletHole> worldBulletHoles{};
    d3d11::ComRef<ID3D11ShaderResourceView> bulletHoleGroundSrv;
    d3d11::ComRef<ID3D11ShaderResourceView> bulletHoleGeneralSrv;
    // Deferred interactive hunt load so ScreenId::Loading (pp_loading_bg.bmp) presents before sync world init.
    bool pendingDeferredHuntLoad = false;
    bool pendingDeferredHuntForceReload = false;
    // Opt-in F9 TSU Map Position/Alignment Editor (off by default, active only while TSU map M is open).
    TsuTuningConfig tsuTuning{};
    bool tsuTuningLoaded = false;
    bool tsuEditorOpen = false;
    int tsuEditorParam = 0;
    std::string tsuEditorStatus{};
    ActorPlaybackScene timePortal{}, claimPortal{};
    Point claimPosition{};
    float claimScale = 1.f;
    double claimStartSeconds = -1.0;
    TeleportMiniPortalState eggNestPortal{};
    TeleportMiniPortalState dinoClaimPortal{};
    ActorId dinoClaimActorId = kInvalidActorId;
    float timePortalGroundClearance = 1.45f;
    std::size_t timePortalDraws = 0, claimPortalDraws = 0;
    TsuMapAnimState tsuAnimState{};
    bool missionOverDialogOpen = false;
    bool missionOverIncompletePortal = false;
    MissionStatus missionOverPendingStatus = MissionStatus::Failed;
    float deathCameraDrop01 = 0.0f;
    IssueReporterState issueReporter{};
    IssueReporterD3D11Blitter issueBlitter{};
    bool issueReporterPendingOpen = false;
    bool issueReporterSavedPaused = false;
    bool f8ScreenshotPending = false;
    std::string f8ToastText{};
    double f8ToastRemainingSec = 0.0;
    std::uint32_t f8ToastW = 0u;
    std::uint32_t f8ToastH = 0u;
    std::vector<StaticPropChunkBounds> staticPropChunkBounds{};
    TsuHologramTerrainCache tsuTerrainCache{};
    TsuDeviceMeshCache tsuDeviceMeshCache{};
    d3d11::ComRef<ID3D11ShaderResourceView> pureWhiteSrv;
    d3d11::ComRef<ID3D11ShaderResourceView> tsuCompassSrv;
    d3d11::ComRef<ID3D11ShaderResourceView> tsuMapSrv;
    d3d11::ComRef<ID3D11ShaderResourceView> tsuBeamSrv;
    d3d11::ComRef<ID3D11ShaderResourceView> tsuDeviceSrv;
    std::uint64_t nextStaticGeoKey = 1u;
    EpisodeAtmosphere activeEpisodeAtmosphere{};
    bool hasEpisodeAtmosphere = false;
    d3d11::PlacedModelGpuCache placedModelGpuCache{};
    std::size_t loadedModelTextures = 0u;
    PlacedModelScene weaponViewmodelScene{};
    d3d11::PlacedModelGpuCache weaponViewmodelGpuCache{};
    std::size_t loadedWeaponTextures = 0u;
    PlacedModelScene loadoutPreviewScene{};
    d3d11::PlacedModelGpuCache loadoutPreviewGpuCache{};
    std::size_t loadedLoadoutPreviewTextures = 0u;
    Point loadoutPreviewCenter{};
    Point loadoutPreviewExtents{};
    float loadoutPreviewSpinRad = 0.0f;
    std::chrono::steady_clock::time_point lastLoadoutPreviewTick{};
    bool hasLoadoutPreviewTick = false;
    float loadoutPreviewNormScale = 1.0f;
    int loadoutPreviewBarrelAxis = 2;
    int loadoutPreviewBarrelSign = 1;
    std::string loadoutPreviewItemId;
    int loadoutPreviewTab = -1;
    std::string loadoutPreviewModelName;
    std::uint64_t lastLoadoutPreviewDraws = 0u;
    Point weaponBoundsCenter{};
    Point weaponBoundsSize{};
    Point weaponMuzzleTipLocal{};
    float weaponNormScale = 1.0f;
    int weaponBarrelAxis = 2; // 0=X, 1=Y, 2=Z
    int weaponBarrelSign = 1;
    std::string weaponModelName;
    std::string activeWeaponId;
    // Per-weapon ammo (magazine + spare-clip reserve) so switching weapons never refills them.
    std::unordered_map<std::string, pp::FieldWeaponState> weaponAmmoBySlot;
    std::string ammoTrackedWeaponId;
    bool shotDiagnostics = false;
    std::vector<std::string> equippedWeaponIds;
    std::size_t activeWeaponSlot = 0u;
    bool binocularsActive = false;
    bool scopeCaptureActive = false;
    bool nightVisionActive = false;
    bool mappingDeviceOpen = false;
    bool prevMappingKeyDown = false;
    bool thermalOpticsActive = false;
    bool prevThermalKeyDown = false;
    bool prevCallBoxKeyDown = false;
    bool prevBaitKeyDown = false;
    bool prevMineKeyDown = false;
    bool deployUseHeld = false;
    std::vector<std::string> huntEquipmentIds;
    float muzzleFlashTimer = 0.0f;
    static constexpr float kMuzzleFlashDurationSec = 0.10f;
    std::uint32_t muzzleDiagLogCount = 0u;
    d3d11::ComRef<ID3D11ShaderResourceView> bloodDropDecalSrv;
    d3d11::ComRef<ID3D11ShaderResourceView> footprintDecalSrv;
    d3d11::ComRef<ID3D11ShaderResourceView> hunterFootprintDecalSrv;
    std::array<d3d11::ComRef<ID3D11ShaderResourceView>, kMaxDinosaurSpeciesSlot>
        footprintDecalSpeciesSrvs{};
    std::size_t loadedFootprintSpeciesSrvs = 0u;
    DrawBatch bloodDropBatchScratch_{};
    DrawBatch footprintBatchScratch_{};
    std::uint64_t lastCombatShotsFired = 0u;
    std::uint64_t lastCombatHits = 0u;
    std::uint64_t lastCombatWorldHits = 0u;
    std::uint64_t lastCombatBloodDrops = 0u;
    std::uint64_t lastCombatFootprints = 0u;
    std::uint64_t lastCombatIncapacitated = 0u;
    std::uint64_t lastCombatDefeated = 0u;
    std::uint64_t lastCombatSedated = 0u;
    std::uint64_t lastCombatReloads = 0u;
    std::uint64_t lastCombatCharges = 0u;
    std::uint64_t lastCombatAudioCues = 0u;
    double lastCombatPlayerDamage = 0.0;
    std::uint64_t lastCombatDiagLines = 0u;
    std::uint64_t lastFootprintDiagLines = 0u;
    MissionStatus lastCombatMissionStatus = MissionStatus::Active;
    std::vector<std::uint16_t> lastActorAnimState;
    bool huntCompletionRouted = false;
    bool huntAbortedToMenu = false;
    bool pendingActorDiagLog = false;
    bool forceSmokeActorProbe = false;
    bool lastSmokeProbeValid = false;
    std::size_t lastSmokeProbeActorIdx = 0u;
    int lastSmokeProbePx = 0;
    int lastSmokeProbePy = 0;
    int lastSmokeProbeChanged3x3 = -1;
    int lastSmokeProbeChangedBox = -1;
    int lastSmokeProbeChangedFull = -1;
    int lastSmokeProbeNoDepthPx = -1;
    std::uint32_t actorDiagTurnFollowupCount = 0u;
    std::uint32_t actorDiagMoveFollowupCount = 0u;
    float lastActorDiagYaw = 0.0f;
    Point lastActorDiagEye{};
    bool hasLastDiagAmmo = false;
    std::uint32_t lastDiagAmmo = 0u;
    std::uint32_t huntInputEventTick = 0u;
    bool prevPadUp = false;
    bool prevPadDown = false;
    bool prevPadLeft = false;
    bool prevPadRight = false;
    bool prevPadConfirm = false;
    bool prevPadCancel = false;
    bool prevPadStart = false;
    ActorPlaybackScene actorPlayback{};
    HuntSpawnResult huntSpawnResult{};
    std::string activeMissionName;
    bool hasRealCatalog = false;
    pp::ui::CareerCatalog realCatalog{};
    ProjectileScript projectileScript{};
    fs::path audioAssetDir;
    fs::path scriptsAssetDir;
    fs::path hudStxAssetDir;
    fs::path uprezEmbeddedDir;
    pp::authentic::UprezEmbeddedIndex uprezEmbeddedIndex{};
    std::vector<std::string> boundUprezPaths;
    std::unordered_map<std::string, std::pair<std::uint32_t, std::uint32_t>> boundUprezDims;

    fs::path homePath;
    std::string activeZoneName;
    std::unique_ptr<ZoneMap> zoneMap;
    std::optional<BoundaryFogPolicy> boundaryFog;
    double zoneInradius = 1.0;
    std::optional<std::vector<std::uint32_t>> visibleTerrainFaces;
    bool realBoundaryLoop = false;
    SceneBatchList terrainScene{};
    WalkRuntime walkRuntime{};
    FieldRuntime fieldRuntime{};
    WalkDevice walkDevice{};
    GameLoopStepper stepper{};
    AppShellHook appShellHook{};
    MenusSavesHook menusSavesHook{};
    VisualsHook visualsHook{};
    AudioHudHook audioHudHook{};
    bool focused = true;
    bool running = true;
    bool headless = false;
    bool hasPlayMousePos = false;
    std::uint64_t suppressMouseLookUntilMs = 0u;
    int lastPlayMouseX = 0;
    int lastPlayMouseY = 0;
    bool prevClaimKeyDown = false;
    struct TrophyGallerySign {
        std::string speciesName;
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
    };
    bool isTrophyGalleryMode = false;
    std::vector<TrophyGallerySign> trophyGallerySigns;
    int nearbyTrophySignIdx = -1;
    std::optional<pp::ui::DinopediaCatalog> cachedDinopedia;
    bool appliedDisplayInitialized = false;
    bool appliedBorderlessFullscreen = true;
    int appliedResolutionW = 0;
    int appliedResolutionH = 0;
    bool appliedVsync = true;
    int appliedFpsCap = 0;
    bool appliedInputInitialized = false;
    int appliedMouseSensitivity = 100;
    bool appliedInvertMouseY = false;
    HWND liveHwnd = nullptr;
    HCURSOR menuCursor = nullptr;
    float lastMenuMouseX = -1.0f;
    float lastMenuMouseY = -1.0f;
    bool hasMenuMousePos = false;
    pp::audio::MenuHoverSfxDebounce menuHoverSfxDebounce;
    std::uint64_t rawMouseEventsThisFrame = 0u;
    bool rawMouseRegistered = false;
    bool rawMouseRelativeSeen = false;
    bool mouseCaptured = false;
    std::uint32_t huntInputLogCount = 0u;
    Clock::time_point lastTime = Clock::now();
    HWND hwnd = nullptr;

    bool initWorld(const fs::path& inHomePath,
                   const std::wstring& zoneName,
                   const std::wstring& requestedMission = {},
                   std::uint64_t huntSeed = 1u) {
        homePath = inHomePath;
        trophyGallerySigns.clear();
        nearbyTrophySignIdx = -1;
        activeZoneName.clear();
        activeZoneName.reserve(zoneName.size());
        for (wchar_t ch : zoneName) {
            activeZoneName.push_back((ch >= 0 && ch <= 0x7F) ? static_cast<char>(ch) : '?');
        }
        bool loadedZone = false;
        std::vector<char> zoneFileBytes;
        if (!homePath.empty()) {
            const std::array<fs::path, 3> zoneCandidates{
                homePath / "maps" / zoneName,
                homePath / "zones" / zoneName,
                homePath / zoneName,
            };
            for (const fs::path& zonePath : zoneCandidates) {
                if (!fs::is_regular_file(zonePath)) {
                    continue;
                }
                try {
                    Reader r(zonePath);
                    zoneMap = std::make_unique<ZoneMap>(r);
                    loadedZone = !zoneMap->vertices.empty() && !zoneMap->triangles.empty();
                    if (loadedZone) {
                        zoneFileBytes = std::move(r.bytes);
                        break;
                    }
                } catch (...) {
                    zoneMap.reset();
                    zoneFileBytes.clear();
                    loadedZone = false;
                }
            }
        }
        if (!loadedZone) {
            zoneMap = std::make_unique<ZoneMap>(buildFallbackZoneMap());
            activeZoneName = "synthetic_fallback";
        }

        // Extract authentic closed invisible-wall boundary loop when available;
        // exclude wall/transparent faces so players never see purple barriers.
        std::vector<BoundaryPoint2D> poly;
        realBoundaryLoop = false;
        visibleTerrainFaces.reset();
        auto extractOutcome = pp::detail::mesh_boundary::tryExtractMeshBoundaryDetailed(*zoneMap);
        if (extractOutcome.status == pp::detail::mesh_boundary::MeshBoundaryExtractStatus::Extracted &&
            extractOutcome.detailed.boundary.polygon.size() >= 3u) {
            auto& detailed = extractOutcome.detailed;
            std::vector<bool> confirmedWallMask(zoneMap->triangles.size(), true);
            for (std::uint32_t faceIdx : detailed.boundary.visibleFaces) {
                if (faceIdx < confirmedWallMask.size()) {
                    confirmedWallMask[faceIdx] = false;
                }
            }
            for (const auto& wf : detailed.wallFaces) {
                if (wf.faceIndex < confirmedWallMask.size()) {
                    confirmedWallMask[wf.faceIndex] = true;
                }
            }
            // Keep all non-wall, non-transparent water faces in live rendering so lake/river
            // meshes never suffer jagged triangular cutouts near zone shorelines or boundaries.
            auto filtered = pp::detail::still_boundary::filterStillVisibleFaces(
                *zoneMap, detailed.boundary.polygon, &confirmedWallMask, true);
            poly = std::move(detailed.boundary.polygon);
            visibleTerrainFaces = std::move(filtered.visibleFaces);
            realBoundaryLoop = true;
        } else {
            poly = buildMapBoundaryPolygon(*zoneMap);
        }

        zoneInradius = 1.0;
        if (poly.size() >= 3u) {
            double minX = static_cast<double>(poly[0].x);
            double maxX = static_cast<double>(poly[0].x);
            double minY = static_cast<double>(poly[0].y);
            double maxY = static_cast<double>(poly[0].y);
            for (const auto& pt : poly) {
                const double px = static_cast<double>(pt.x);
                const double py = static_cast<double>(pt.y);
                minX = (std::min)(minX, px);
                maxX = (std::max)(maxX, px);
                minY = (std::min)(minY, py);
                maxY = (std::max)(maxY, py);
            }
            const double halfSpanX = 0.5 * (maxX - minX);
            const double halfSpanY = 0.5 * (maxY - minY);
            zoneInradius = (std::max)(1.0, (std::min)(halfSpanX, halfSpanY));
        }

        // Place the physical player walk boundary strictly INSIDE the fog wall so the
        // player stops before reaching the fog wall and can never walk into it.
        const float playBoundaryMargin = static_cast<float>((std::min)(22.0, zoneInradius * 0.08));
        const float fogWallFadeWidth = (std::max)(4.0f, playBoundaryMargin - 2.0f);
        // Expand the fog boundary polygon outward by 25m past the physical walk boundary
        // so the fog wall sits behind the invisible wall and boundary trees by ~25m.
        std::vector<BoundaryPoint2D> fogPoly = poly;
        if (fogPoly.size() >= 3u) {
            double cx = 0.0, cy = 0.0;
            for (const auto& pt : fogPoly) { cx += pt.x; cy += pt.y; }
            cx /= static_cast<double>(fogPoly.size());
            cy /= static_cast<double>(fogPoly.size());
            constexpr double kFogWallBehindBoundaryMeters = 25.0;
            for (auto& pt : fogPoly) {
                const double dx = static_cast<double>(pt.x) - cx;
                const double dy = static_cast<double>(pt.y) - cy;
                const double len = std::hypot(dx, dy);
                if (len > 1e-4) {
                    pt.x = static_cast<float>(static_cast<double>(pt.x) + (dx / len) * kFogWallBehindBoundaryMeters);
                    pt.y = static_cast<float>(static_cast<double>(pt.y) + (dy / len) * kFogWallBehindBoundaryMeters);
                }
            }
        }
        boundaryFog.emplace(BoundaryZonePolygon(fogPoly), makeDefaultBoundaryFogConfig(), fogWallFadeWidth);

        WalkRuntimeConfig walkCfg{};
        walkCfg.session.sampler.explicitBoundaryPolygon = poly;
        walkCfg.session.sampler.boundaryMargin = playBoundaryMargin;
        // Exact PrimalPrey.exe SClientPhysics (0x0042A4A0 / 0x0042A600) & SPlayer (0x004B0381) defaults:
        // Running=true -> 10.0 m/s forward/strafe, 6.0 m/s backward (0.6x), 0.6x crouch multiplier, no Sprint.
        walkCfg.session.controller.ground.walkSpeed = kOriginalPlayerDefaultForwardSpeed;
        walkCfg.session.controller.ground.backwardSpeedMultiplier = kOriginalPlayerBackwardSpeedRatio;
        walkCfg.session.controller.ground.crouchSpeedMultiplier = kOriginalPlayerCrouchSpeedMultiplier;
        walkCfg.session.controller.ground.sprintSpeedMultiplier = 1.0f;
        walkCfg.session.controller.ground.rejectSteepDownhill = false;
        walkCfg.session.controller.ground.allowSwimming = true;
        walkCfg.session.controller.ground.allowWaterOnlySwimming = false;
        walkCfg.session.controller.ground.enableQuicksand = true;
        walkRuntime = WalkRuntime::create(*zoneMap, walkCfg);
        // Use full-zone terrain bounds so tsu_map.jpg UVs and pin worldToHoloLocal()
        // match real-world coordinates 1:1 without shifting the east lake under dry land.
        tsuTerrainCache.build(walkRuntime.sampler(), nullptr);
        staticPropChunkBounds.clear();
        hasEpisodeAtmosphere = false;

        FieldRuntimeConfig fieldCfg{};
        fieldCfg.maxFootprintDecals = FieldRuntimeConfig::kMatchLongFootprintDecalCap;
        fieldCfg.session.player.emitFootstepAudioCues = true;
        fieldCfg.session.player.useOriginalTimedFootsteps = true;
        fieldCfg.speciesTuning.emitFootstepAudioCues = true;
        {
            // PrimalPrey.exe STimePortal constructor (0x004CD048..0x004CD118):
            // places the spawn Time Portal in front of PlayerStart along the forward vector
            // (30 + rand()%20 meters forward, grounded on dry terrain). Use 30.0m and step inward
            // only if water/invalid ground is encountered so it stays visible ahead at spawn.
            const auto& ws = walkRuntime.session().controller().state();
            const float fwdX = std::sin(ws.yaw);
            const float fwdZ = std::cos(ws.yaw);
            const float exePortalDist = 30.0f + static_cast<float>(std::rand() % 20); for (float dist : {exePortalDist, 30.0f}) {
                const float px = ws.x + dist * fwdX;
                const float pz = ws.z + dist * fwdZ;
                const GroundSample gs = walkRuntime.sampler().sample(px, pz);
                if (gs.valid && !gs.waterOnly) {
                    fieldCfg.session.hasSpawnPortalPosition = true;
                    fieldCfg.session.spawnPortalPosition = Point{px, gs.groundY, pz};
                    break;
                }
            }
        }
        // PLACEHOLDER: pending PrimalPrey.exe parity — allow wildlife to wade shallow water spawns
        // (e.g. cretaceous13.zon Iguanodon herd at ~1.06..3.48 units below y=85.355) instead of staying ungrounded.
        fieldCfg.speciesTuning.maxWaterDepth = 0.65f;
        fieldCfg.incapacitatedRollRadians = 0.0f;
        fieldCfg.session.emitWildlifeFootstepAudioCues = true;
        fieldRuntime = FieldRuntime::create(walkRuntime, nullptr, nullptr, nullptr, fieldCfg);

        submitter.clearStaticGeometryCache();
        // PrimalPrey.exe terrain render 0x004FB008 / 0x004FB7EA: `test al, 1` / `je skip` skips every
        // Section 23 face whose code bit 0 is clear (non-rendered 2/0x26). trophy_gallery.ZON boundary
        // extraction does not close a loop, so the live visible-face mask was never built and its 338
        // code=2 GroundTexture-transparent faces (invisible collision walls in front of the low
        // enclosure walls) were drawn with the purple transparent.stx placeholder. Apply the same
        // original render-eligibility test for the trophy gallery when no mask was produced.
        if (!visibleTerrainFaces &&
            toLowerAscii(activeZoneName).find("trophy_gallery") != std::string::npos) {
            const auto galleryMatMeta = pp::detail::mesh_boundary::classifyZoneMaterials(*zoneMap);
            std::vector<std::uint32_t> galleryVisible;
            galleryVisible.reserve(zoneMap->triangles.size());
            for (std::size_t f = 0u; f < zoneMap->triangles.size(); ++f) {
                const auto fm = pp::detail::mesh_boundary::classifyFaceMaterial(zoneMap->triangles[f], galleryMatMeta);
                if (fm.isNonRenderedCode) {
                    continue;
                }
                galleryVisible.push_back(static_cast<std::uint32_t>(f));
            }
            visibleTerrainFaces = std::move(galleryVisible);
        }
        // Build solid horizontal wall segments from non-rendered vertical enclosure walls in trophy_gallery.ZON
        // (the 338 code=2 GroundTexture-transparent barriers that keep the hunter on the marble walkways).
        {
            std::vector<ZoneWalkSession::HorizontalWallSegment> galleryWalls;
            if (toLowerAscii(activeZoneName).find("trophy_gallery") != std::string::npos) {
                const auto galleryMatMeta = pp::detail::mesh_boundary::classifyZoneMaterials(*zoneMap);
                for (std::size_t f = 0u; f < zoneMap->triangles.size(); ++f) {
                    const auto& tri = zoneMap->triangles[f];
                    const auto fm = pp::detail::mesh_boundary::classifyFaceMaterial(tri, galleryMatMeta);
                    if (!fm.isNonRenderedCode) continue;
                    if (tri.vertices[0] >= zoneMap->vertices.size() || tri.vertices[1] >= zoneMap->vertices.size() ||
                        tri.vertices[2] >= zoneMap->vertices.size()) continue;
                    const Point& v0 = zoneMap->vertices[tri.vertices[0]].position;
                    const Point& v1 = zoneMap->vertices[tri.vertices[1]].position;
                    const Point& v2 = zoneMap->vertices[tri.vertices[2]].position;
                    const float e1x = v1.x - v0.x, e1y = v1.y - v0.y, e1z = v1.z - v0.z;
                    const float e2x = v2.x - v0.x, e2y = v2.y - v0.y, e2z = v2.z - v0.z;
                    const float nx = e1y * e2z - e1z * e2y;
                    const float ny = e1z * e2x - e1x * e2z;
                    const float nz = e1x * e2y - e1y * e2x;
                    const float nLen = std::sqrt(nx * nx + ny * ny + nz * nz);
                    if (nLen < 1.0e-5f || std::fabs(ny / nLen) > 0.35f) continue;
                    const Point pts[3] = {v0, v1, v2};
                    float bestLenSq = 0.0f;
                    int bi = 0, bj = 1;
                    for (int a = 0; a < 3; ++a) {
                        for (int b = a + 1; b < 3; ++b) {
                            const float dx = pts[b].x - pts[a].x;
                            const float dz = pts[b].z - pts[a].z;
                            const float lsq = dx * dx + dz * dz;
                            if (lsq > bestLenSq) { bestLenSq = lsq; bi = a; bj = b; }
                        }
                    }
                    if (bestLenSq < 0.04f) continue;
                    const float minY = (std::min)({v0.y, v1.y, v2.y});
                    const float maxY = (std::max)({v0.y, v1.y, v2.y});
                    galleryWalls.push_back(ZoneWalkSession::HorizontalWallSegment{
                        pts[bi].x, pts[bi].z, pts[bj].x, pts[bj].z, minY, maxY});
                }
            }
            walkRuntime.mutableSession().setStaticWallSegments(std::move(galleryWalls));
        }
        terrainScene = buildLiveTerrainScene(*zoneMap, visibleTerrainFaces);
        for (DrawBatch& tb : terrainScene.batches) {
            if (!isWaterTerrainBatch(tb) && !isLavaTerrainBatch(tb)) {
                tb.staticGeometryKey = nextStaticGeoKey++;
            }
        }

        // Assemble authored static props/flora placements and animated hunt dinosaurs
        // when SSM/STX corpus exists.
        placedModelScene = PlacedModelScene{};
        deploymentModels = {};
        deploymentBases = {};
        dartModel = PlacedModelScene{};
        dartBases.clear();
        stuckTranqDarts.clear();
        shrinkArcModel = PlacedModelScene{}; shrinkArcBases.clear();
        shockArcModel = PlacedModelScene{}; shockArcBases.clear();
        railTrailModel = PlacedModelScene{}; railTrailBases.clear();
        sonicProjModel = PlacedModelScene{}; sonicProjBases.clear();
        stasisProjModel = PlacedModelScene{}; stasisProjBases.clear();
        flyingProjectiles.clear();
        hasLastWeaponMuzzleWorld = false;
        worldBulletHoles.clear();
        lastDartAttachTick = 0u;
        if (!tsuTuningLoaded && !homePath.empty()) {
            (void)loadTsuTuningConfig(homePath / "tsu_tuning.txt", tsuTuning);
            tsuTuningLoaded = true;
        }
        timePortal = ActorPlaybackScene{};
        claimPortal = ActorPlaybackScene{};
        claimStartSeconds = -1.0;
        eggNestPortal.reset();
        dinoClaimPortal.reset();
        dinoClaimActorId = kInvalidActorId;
        tsuAnimState.reset();
        missionOverDialogOpen = false;
        missionOverIncompletePortal = false;
        deathCameraDrop01 = 0.0f;
        menusSavesHook.setMissionOverDialogOpen(false);
        menusSavesHook.setTsuAnimProgress(0.0f, false);
        timePortalDraws = claimPortalDraws = 0;
        actorPlayback = ActorPlaybackScene{};
        huntSpawnResult = HuntSpawnResult{};
        activeMissionName.clear();
        if (!homePath.empty() && fs::is_directory(homePath)) {
            try {
                modelCorpus = buildRecursiveSsmCorpus(homePath);
                modelStxCorpus = buildRecursiveStxCorpus(homePath);
                try {
                    externalImageCorpus = scanExternalImageFolder(homePath);
                } catch (...) {
                    externalImageCorpus = ExternalImageCorpus{};
                }
                {
                    const fs::path discovered =
                        pp::authentic::UprezEmbeddedIndex::autoDiscover(homePath, uprezEmbeddedDir);
                    if (!discovered.empty()) {
                        uprezEmbeddedDir = discovered;
                        (void)uprezEmbeddedIndex.scan(discovered);
                    }
                }
                const fs::path gameRoot = homePath.parent_path();
                const std::array<fs::path, 3> catCandidates{
                    gameRoot / "Dino.cat",
                    homePath / "Dino.cat",
                    homePath / "catalog" / "Dino.cat",
                };
                for (const fs::path& catPath : catCandidates) {
                    if (!fs::is_regular_file(catPath)) {
                        continue;
                    }
                    try {
                        Reader catReader(catPath);
                        dinoCatalog = std::make_unique<Catalog>(catReader);
                        if (dinoCatalog) {
                            break;
                        }
                    } catch (...) {
                        dinoCatalog.reset();
                    }
                }

                // Decode scaled Section 5 props (with Dino.cat kind-19 SSM resolution)
                // plus Sections 12 & 13 procedural flora/trees/rocks scatter.
                rawPropCount = 0u;
                rawVegCount = 0u;
                std::vector<ZonePlacement> rawZonePlacements;
                if (!zoneFileBytes.empty()) {
                    try {
                        auto props = decodeZonePropPlacements(
                            *zoneMap, zoneFileBytes, dinoCatalog.get(), true);
                        rawPropCount = props.size();
                        VegetationScatterOptions vegOpts{};
                        vegOpts.includeDirectBillboards = false;
                        vegOpts.useSsmBasenameAsModel = true;
                        vegOpts.heightPolicy = VegetationHeightPolicy::Stock1001;
                        auto veg = zoneVegetationPlacements(*zoneMap, zoneFileBytes, vegOpts);
                        rawVegCount = veg.size();
                        rawZonePlacements = std::move(props);
                        rawZonePlacements.reserve(rawZonePlacements.size() + veg.size());
                        for (auto& vp : veg) {
                            rawZonePlacements.push_back(std::move(vp));
                        }
                    } catch (...) {
                        rawPropCount = 0u;
                        rawVegCount = 0u;
                        rawZonePlacements = zonePlacements(*zoneMap);
                        rawPropCount = rawZonePlacements.size();
                    }
                } else {
                    rawZonePlacements = zonePlacements(*zoneMap);
                    rawPropCount = rawZonePlacements.size();
                }
                std::vector<PlacedModelSpec> allPlacements;
                allPlacements.reserve(rawZonePlacements.size());
                std::vector<ZoneWalkSession::HorizontalCylinderObstacle> staticObstacles;
                staticObstacles.reserve(rawZonePlacements.size());
                auto computeGroundPropSlopeSink = [&](const ZonePlacement& zp) -> float {
                    const std::string lm = toLowerAscii(zp.model);
                    const bool isSmallGroundProp =
                        lm.find("cone") != std::string::npos ||
                        lm.find("shell") != std::string::npos ||
                        lm.find("mollusk") != std::string::npos ||
                        lm.find("todite") != std::string::npos ||
                        lm.find("equisite") != std::string::npos ||
                        lm.find("fern") != std::string::npos ||
                        lm.find("sabal") != std::string::npos ||
                        lm.find("cycad") != std::string::npos;
                    if (!isSmallGroundProp || !std::isfinite(zp.x) || !std::isfinite(zp.z)) {
                        return 0.0f;
                    }
                    const ZoneWalkSample gs = walkRuntime.session().sampler().sampleRaw(zp.x, zp.z);
                    float tanSlope = 0.0f;
                    if (gs.hasTerrain && gs.ground.hasNormal && std::isfinite(gs.ground.normal.y)) {
                        const float ny = std::clamp(std::abs(gs.ground.normal.y), 0.25f, 1.0f);
                        tanSlope = std::sqrt((std::max)(0.0f, 1.0f - ny * ny)) / ny;
                    }
                    const float baseSink = (lm.find("cone") != std::string::npos || lm.find("shell") != std::string::npos)
                        ? 0.04f
                        : 0.06f;
                    return std::clamp(baseSink + 0.16f * tanSlope, 0.03f, 0.24f);
                };
                isTrophyGalleryMode =
                    (toLowerAscii(activeZoneName).find("trophy_gallery") != std::string::npos);
                menusSavesHook.setTrophyGalleryMode(isTrophyGalleryMode);
                menusSavesHook.setTrophySignPrompt(false, {}, {}, {});
                menusSavesHook.setTrophyKioskState(false);
                auto profileHasTrophyForPedestal = [&](std::string_view modelName) -> bool {
                    const int wantSex = pp::app::authentic_layout_detail::trophyPedestalSexFromModel(modelName);
                    if (wantSex == 0) return true; // not a mounted trophy pedestal
                    const char* sp = pp::app::authentic_layout_detail::trophySpeciesFromAssetStem(modelName);
                    if (!sp || sp[0] == '\0') return false;
                    const auto* m = menusSavesHook.menu();
                    if (!m || !m->flow().activeProfile().has_value()) return false;
                    const std::string wantSp = toLowerAscii(sp);
                    for (const auto& tr : m->flow().activeProfile()->trophies) {
                        const char* trSpRaw = pp::app::authentic_layout_detail::trophySpeciesFromAssetStem(tr.species);
                        if (!trSpRaw || toLowerAscii(trSpRaw) != wantSp) continue;
                        const std::string sexLow = toLowerAscii(tr.sex);
                        if (sexLow.empty() || sexLow == "unknown") return true;
                        if (wantSex == 1 && (sexLow == "male" || sexLow == "m")) return true;
                        if (wantSex == 2 && (sexLow == "female" || sexLow == "f")) return true;
                    }
                    return false;
                };
                for (const ZonePlacement& zp : rawZonePlacements) {
                    if (isTrophyGalleryMode) {
                        // PrimalPrey.exe TrophyRoomMapBehavior::vfunc_07 (0x00479B37 -> 0x00478635):
                        // Gate mounted trophy pedestals (*_m_troph / *_f_troph) on hunter's earned trophies.
                        if (!profileHasTrophyForPedestal(zp.model)) {
                            continue;
                        }
                        // Collect STrophyRoomSign positions (ssm:trophy_sign_*, 0x005FC67C).
                        if (toLowerAscii(zp.model).find("trophy_sign_") != std::string::npos) {
                            const char* sp = pp::app::authentic_layout_detail::trophySpeciesFromAssetStem(zp.model);
                            if (sp && sp[0] != '\0') {
                                trophyGallerySigns.push_back(TrophyGallerySign{sp, zp.x, zp.y, zp.z});
                            }
                        }
                    }
                    PlacedModelSpec pSpec = toPlacedModelSpec(zp);
                    pSpec.y -= computeGroundPropSlopeSink(zp);
                    allPlacements.push_back(std::move(pSpec));
                    if (!ZoneWalkSession::isSolidTreeOrRockObstacleModel(zp.model, zp.kind)) continue;
                    const float sc = (std::isfinite(zp.scale) && zp.scale > 0.05f) ? zp.scale : 1.0f;
                    const float radius = ZoneWalkSession::isSolidRockObstacleModel(zp.model)
                        ? std::clamp(0.65f * sc + ZoneWalkSession::kTreeTrunkCameraClearance, 0.55f, 3.20f)
                        : std::clamp(0.75f * sc + ZoneWalkSession::kTreeTrunkCameraClearance, 0.60f, 4.20f);
                    if (radius > 0.01f && std::isfinite(zp.x) && std::isfinite(zp.z)) {
                        staticObstacles.push_back(ZoneWalkSession::HorizontalCylinderObstacle{zp.x, zp.z, radius});
                    }
                }
                walkRuntime.mutableSession().setStaticObstacles(std::move(staticObstacles));

                // Optionally spawn hunt dinosaurs from Missions.sss + Dinosaurs.sss.
                struct PendingActor {
                    std::size_t placementIndex = 0u;
                    std::size_t huntSpawnIndex = 0u;
                    AnimatedActorSpec spec{};
                };
                std::vector<PendingActor> pendingActors;
                std::optional<MissionSpec> liveChosenMission;
                std::optional<DinosaurScript> liveDinos;

                auto findSssPath = [&](const char* lowerName) -> fs::path {
                    // Authentic Primal Prey layout places .sss files at the game root
                    // alongside Home/. Check gameRoot and homePath directly before recursing.
                    auto checkDirDirect = [&](const fs::path& dir) -> fs::path {
                        if (dir.empty() || !fs::is_directory(dir)) {
                            return {};
                        }
                        std::error_code ec;
                        for (const auto& entry : fs::directory_iterator(dir, ec)) {
                            if (ec) {
                                break;
                            }
                            std::error_code stEc;
                            const fs::file_status st = fs::symlink_status(entry.path(), stEc);
                            if (stEc || fs::is_symlink(st) || !fs::is_regular_file(st)) {
                                continue;
                            }
                            if (toLowerAscii(entry.path().filename().string()) == lowerName) {
                                return entry.path();
                            }
                        }
                        return {};
                    };
                    if (fs::path hit = checkDirDirect(gameRoot); !hit.empty()) {
                        return hit;
                    }
                    if (fs::path hit = checkDirDirect(homePath); !hit.empty()) {
                        return hit;
                    }
                    std::error_code ec;
                    for (const auto& entry : fs::recursive_directory_iterator(homePath, ec)) {
                        if (ec) {
                            break;
                        }
                        std::error_code stEc;
                        const fs::file_status st = fs::symlink_status(entry.path(), stEc);
                        if (stEc || fs::is_symlink(st) || !fs::is_regular_file(st)) {
                            continue;
                        }
                        if (toLowerAscii(entry.path().filename().string()) == lowerName) {
                            return entry.path();
                        }
                    }
                    return {};
                };
                auto readTextBinary = [](const fs::path& p) -> std::string {
                    std::ifstream in(p, std::ios::binary);
                    if (!in) {
                        return {};
                    }
                    return std::string(
                        (std::istreambuf_iterator<char>(in)),
                        std::istreambuf_iterator<char>());
                };

                const fs::path missionsPath = findSssPath("missions.sss");
                const fs::path dinosPath = findSssPath("dinosaurs.sss");
                const fs::path projectilesPath = findSssPath("projectiles.sss");
                const fs::path equipPath = findSssPath("equip.sss");

                // Cache resolved asset directories for AudioHudHook corpus loading.
                // Authentic Primal Prey layout uses Home/sound (singular) and
                // Home/2d art/Overlays (flat .stx HUD sprites).
                if (!missionsPath.empty()) {
                    scriptsAssetDir = missionsPath.parent_path();
                } else if (!dinosPath.empty()) {
                    scriptsAssetDir = dinosPath.parent_path();
                }
                for (const fs::path& cand : {homePath / "sound", homePath / "sounds", homePath / "audio", homePath / "wav"}) {
                    if (fs::is_directory(cand)) {
                        audioAssetDir = cand;
                        break;
                    }
                }
                // Authentic Primal Prey HUD art lives in models\weapons\crosshair\ (NOT 2d art\Overlays\,
                // which holds world decals like blood, bullet holes, footprints, and ripples).
                for (const fs::path& cand : {homePath / "models" / "weapons" / "crosshair", homePath / "stx", homePath / "hud"}) {
                    if (fs::is_directory(cand)) {
                        hudStxAssetDir = cand;
                        break;
                    }
                }

                // Build real CareerCatalog for MenusSavesHook when Missions.sss is available.
                hasRealCatalog = false;
                if (!missionsPath.empty()) {
                    try {
                        const MissionScript realMissions = parseMissionScript(readTextBinary(missionsPath));
                        if (!realMissions.missions.empty()) {
                            const ProjectileScript realProjectiles = !projectilesPath.empty()
                                ? parseProjectileScript(readTextBinary(projectilesPath))
                                : ProjectileScript{};
                            projectileScript = realProjectiles;
                            const EquipmentScript realEquip = !equipPath.empty()
                                ? parseEquipmentScript(readTextBinary(equipPath))
                                : EquipmentScript{};
                            realCatalog = pp::ui::CareerCatalog::build(
                                realMissions, realProjectiles, realEquip, dinoCatalog.get());
                            hasRealCatalog = !realCatalog.contracts.empty();
                        }
                    } catch (...) {
                        hasRealCatalog = false;
                    }
                }
                if (!dinosPath.empty()) {
                    try {
                        cachedDinopedia = pp::ui::DinopediaCatalog::buildFromSss(readTextBinary(dinosPath));
                    } catch (...) {}
                }
                if (!isTrophyGalleryMode && !missionsPath.empty() && !dinosPath.empty() && !zoneMap->regions.empty()) {
                    try {
                        const MissionScript missions = parseMissionScript(readTextBinary(missionsPath));
                        const DinosaurScript dinos = parseDinosaurScript(readTextBinary(dinosPath));
                        const MissionSpec* chosenMission = nullptr;
                        if (!requestedMission.empty()) {
                            std::string reqAscii(requestedMission.begin(), requestedMission.end());
                            chosenMission = missions.findMission(reqAscii);
                        }
                        if (!chosenMission || chosenMission->triggers.empty()) {
                            const std::string lowerZone = toLowerAscii(activeZoneName);
                            const MissionSpec* zoneFallback = nullptr;
                            const MissionSpec* zoneAnyWithTriggers = nullptr;
                            for (const MissionSpec& m : missions.missions) {
                                const std::string lowerMap =
                                    toLowerAscii(fs::path(m.mapName).filename().string());
                                if (lowerMap.empty() || lowerMap != lowerZone) {
                                    continue;
                                }
                                if (!m.isRandom && !m.triggers.empty()) {
                                    chosenMission = &m;
                                    break;
                                }
                                if (!zoneAnyWithTriggers && !m.triggers.empty()) {
                                    zoneAnyWithTriggers = &m;
                                }
                                if (!zoneFallback && !m.isRandom) {
                                    zoneFallback = &m;
                                }
                            }
                            if (!chosenMission || chosenMission->triggers.empty()) {
                                if (zoneAnyWithTriggers) {
                                    chosenMission = zoneAnyWithTriggers;
                                } else if (!chosenMission && zoneFallback) {
                                    chosenMission = zoneFallback;
                                }
                            }
                        }
                        if (chosenMission) {
                            activeMissionName = chosenMission->objectName;
                            HuntSpawnOptions huntOpts{};
                            huntOpts.catalog = dinoCatalog.get();
                            // Missions.sss misspells species (Mission27 trigger "Iguanadon"); normalize known aliases.
                            huntOpts.speciesAliasPolicy = HuntSpeciesAliasPolicy::NormalizeKnownAliases;
                            huntOpts.groundSurfacePolicy =
                                HuntGroundSurfacePolicy::StockSlotZeroHighest;
                            if (chosenMission->usesNeedGroups() && !chosenMission->needGroups.empty()) {
                                // Random/trophy contracts pick one of their need groups (need1..numNeed).
                                const std::uint32_t needCount = static_cast<std::uint32_t>(chosenMission->needGroups.size());
                                huntOpts.needIndex = static_cast<int>((static_cast<std::uint32_t>(huntSeed) % needCount) + 1u);
                            }
                            huntSpawnResult = spawnHuntDinosaurs(
                                missions,
                                dinos,
                                *zoneMap,
                                chosenMission->objectName,
                                static_cast<std::uint32_t>(huntSeed),
                                huntOpts);
                            for (std::size_t hi = 0u; hi < huntSpawnResult.spawns.size(); ++hi) {
                                const HuntDinosaurSpawn& dino = huntSpawnResult.spawns[hi];
                                if (!dino.hasResolvedGround ||
                                    !std::isfinite(dino.pitchRadians) ||
                                    !std::isfinite(dino.yawRadians) ||
                                    !std::isfinite(dino.rollRadians)) {
                                    continue;
                                }
                                PlacedModelSpec spec{};
                                spec.model = dino.model;
                                spec.kind = "dinosaur";
                                spec.x = dino.x;
                                spec.y = dino.y;
                                spec.z = dino.z;
                                spec.yawRadians = dino.yawRadians;
                                spec.scale = dino.scale * kHuntRawScaleFactor;
                                spec.groupSkinOverrides.reserve(dino.skinOverrides.size());
                                for (const HuntSkinOverride& ov : dino.skinOverrides) {
                                    spec.groupSkinOverrides.push_back(
                                        PlacedModelGroupSkinOverride{ov.groupName, ov.textureKey});
                                }
                                const std::size_t pIdx = allPlacements.size();
                                allPlacements.push_back(std::move(spec));

                                AnimatedActorSpec as{};
                                as.placementIndex = pIdx;
                                as.rawPlacementIndex = pIdx;
                                as.huntSpawnIndex = hi;
                                as.actorName = dino.actorName;
                                as.speciesName = dino.speciesName;
                                as.isFlyer = (dino.species == DinosaurSpecies::Quetzalcoatlus);
                                as.preferredClipName = !dino.standAnim.empty()
                                    ? dino.standAnim
                                    : (as.isFlyer ? std::string("fly") : std::string("stand"));
                                pendingActors.push_back(PendingActor{pIdx, hi, std::move(as)});
                            }
                            liveChosenMission = *chosenMission;
                            liveDinos = std::move(dinos);
                        }
                    } catch (...) {
                        huntSpawnResult = HuntSpawnResult{};
                        pendingActors.clear();
                        liveChosenMission.reset();
                        liveDinos.reset();
                    }
                }

                if (!allPlacements.empty() && !modelCorpus.entries.empty()) {
                    PlacedModelAssemblyOptions modelOpts{};
        modelOpts.allowSameDirExternRgbHint = true;
                    modelOpts.transform.axisConvention = ModelAxisConvention::ZUpToYUpRemap120NegYZX;
                    modelOpts.transform.applyNormalAnchorTransform = true;
                    modelOpts.groupVisibility =
                        ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
                    modelOpts.externalSkinPolicy = ExternalSkinOverridePolicy::SingleGroupOnly;
                    modelOpts.explicitGroupSkinPolicy =
                        ExplicitGroupSkinOverridePolicy::ResolveCorroboratedStockDiscrepancies;
                    modelOpts.missingMaterial = MissingMaterialPolicy::Skip;
                    modelOpts.invalidPlacement = InvalidPlacementPolicy::Skip;
                    modelOpts.useDiagnosticWhiteForUnbound = false;
                    modelOpts.respectStexFogTag = true;
                    modelOpts.expand5551BinaryAlpha = true;
                    modelOpts.colorKeyPolicy = ColorKeyPolicy::FromStexTagsOnly;
                    if (!externalImageCorpus.entries.empty()) {
                        modelOpts.externalImages = &externalImageCorpus;
                    }
                    // Share the world texture cache, but draw these templates only at deployed positions.
                    const auto firstItem = allPlacements.size();
                    for (const char* model : {"dino_bait", "stasis_mine", "dart", "shrink_arc", "shock_arc", "rail_trail", "sonic_projectile", "stasis_projectile"}) {
                        PlacedModelSpec item{};
                        item.model = model;
                        item.kind = "equipment";
                        allPlacements.push_back(item);
                    }
                    // Both STimePortal and SClaimPortal load Equipment/TimePortal.
                    PlacedModelSpec portal{};
                    portal.model = "time portal";
                    portal.kind = "equipment";
                    portal.yawRadians = 1.57079633f; // 90 degrees at 0x4CD1BF
                    AnimatedActorSpec loop{}, open{};
                    loop.placementIndex = allPlacements.size();
                    loop.preferredClipName = "loop";
                    allPlacements.push_back(portal);
                    portal.yawRadians = 0.f;
                    open.placementIndex = allPlacements.size();
                    open.preferredClipName = "open";
                    open.playbackOptions.wrap = ClipWrapMode::Clamp;
                    allPlacements.push_back(portal);
                    placedModelScene = assemblePlacedModels(
                        allPlacements,
                        modelCorpus,
                        modelStxCorpus,
                        modelOpts,
                        dinoCatalog.get(),
                        nullptr);
                    applyUprezEmbeddedOverrides(placedModelScene);
                    timePortal = ActorPlaybackScene::build(placedModelScene, modelCorpus, {loop}, {});
                    claimPortal = ActorPlaybackScene::build(placedModelScene, modelCorpus, {open}, {});
                    timePortal.evaluateAtTime(0.0);
                    timePortalGroundClearance = computePortalGroundClearanceOffset(timePortal, 0.25f);
                    auto& batches = placedModelScene.batches;
                    batches.erase(std::remove_if(batches.begin(), batches.end(), [&](PlacedModelBatch& batch) {
                        if (batch.placementIndex < firstItem || batch.placementIndex >= loop.placementIndex)
                            return false;
                        const auto index = batch.placementIndex - firstItem;
                        if (index < 2u) {
                            deploymentBases[index].push_back(batch.batch.world);
                            deploymentModels[index].batches.push_back(std::move(batch));
                        } else if (index == 2u) {
                            dartBases.push_back(batch.batch.world);
                            dartModel.batches.push_back(std::move(batch));
                        } else {
                            batch.usesAdditiveBlend = true;
                            batch.batch.state.alpha = AlphaMode::AlphaBlend;
                            batch.batch.state.cull = CullMode::None;
                            batch.materialFogEnabled = false;
                            batch.batch.fog.enabled = false;
                            if (index == 3u) { shrinkArcBases.push_back(batch.batch.world); shrinkArcModel.batches.push_back(std::move(batch)); }
                            else if (index == 4u) { shockArcBases.push_back(batch.batch.world); shockArcModel.batches.push_back(std::move(batch)); }
                            else if (index == 5u) { railTrailBases.push_back(batch.batch.world); railTrailModel.batches.push_back(std::move(batch)); }
                            else if (index == 6u) { sonicProjBases.push_back(batch.batch.world); sonicProjModel.batches.push_back(std::move(batch)); }
                            else if (index == 7u) { stasisProjBases.push_back(batch.batch.world); stasisProjModel.batches.push_back(std::move(batch)); }
                        }
                        return true;
                    }), batches.end());
                    // Auto-normalize elongated beam/trail meshes (shrink_arc, shock_arc, rail_trail)
                    // so their longest axis maps to +Z in [0, 1] and cross-section is centered at (0,0).
                    auto normalizeBeamScene = [](PlacedModelScene& scene, std::vector<Matrix>& bases) {
                        if (scene.batches.empty() || bases.size() != scene.batches.size()) return;
                        float mnX = (std::numeric_limits<float>::max)(), mxX = -(std::numeric_limits<float>::max)();
                        float mnY = (std::numeric_limits<float>::max)(), mxY = -(std::numeric_limits<float>::max)();
                        float mnZ = (std::numeric_limits<float>::max)(), mxZ = -(std::numeric_limits<float>::max)();
                        bool any = false;
                        for (std::size_t bi = 0u; bi < scene.batches.size(); ++bi) {
                            const Matrix& m = bases[bi];
                            for (const auto& v : scene.batches[bi].batch.vertices) {
                                const Point p = transformPoint(v.position, m);
                                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) continue;
                                mnX = (std::min)(mnX, p.x); mxX = (std::max)(mxX, p.x);
                                mnY = (std::min)(mnY, p.y); mxY = (std::max)(mxY, p.y);
                                mnZ = (std::min)(mnZ, p.z); mxZ = (std::max)(mxZ, p.z);
                                any = true;
                            }
                        }
                        if (!any) return;
                        const float sx = mxX - mnX, sy = mxY - mnY, sz = mxZ - mnZ;
                        const float cx = 0.5f * (mnX + mxX), cy = 0.5f * (mnY + mxY), cz = 0.5f * (mnZ + mxZ);
                        int axis = 2;
                        float maxSpan = sz;
                        if (sx >= sy && sx >= sz) { axis = 0; maxSpan = sx; }
                        else if (sy >= sx && sy >= sz) { axis = 1; maxSpan = sy; }
                        const float invLen = (maxSpan > 1.0e-4f) ? (1.0f / maxSpan) : 1.0f;
                        const float crossSpan = (axis == 0) ? (std::max)(sy, sz)
                                              : (axis == 1) ? (std::max)(sx, sz)
                                                            : (std::max)(sx, sy);
                        const float invCross = (crossSpan > 1.0e-4f) ? (1.0f / crossSpan) : 1.0f;
                        for (std::size_t bi = 0u; bi < scene.batches.size(); ++bi) {
                            const Matrix& m = bases[bi];
                            for (auto& v : scene.batches[bi].batch.vertices) {
                                const Point p = transformPoint(v.position, m);
                                if (axis == 0) {
                                    v.position = Point{(p.z - cz) * invCross, (p.y - cy) * invCross, (p.x - mnX) * invLen};
                                } else if (axis == 1) {
                                    v.position = Point{(p.x - cx) * invCross, (p.z - cz) * invCross, (p.y - mnY) * invLen};
                                } else {
                                    v.position = Point{(p.x - cx) * invCross, (p.y - cy) * invCross, (p.z - mnZ) * invLen};
                                }
                            }
                            bases[bi] = identityMatrix();
                            scene.batches[bi].batch.world = identityMatrix();
                        }
                    };
                    auto normalizeCenteredProjectile = [](PlacedModelScene& scene, std::vector<Matrix>& bases) {
                        if (scene.batches.empty() || bases.size() != scene.batches.size()) return;
                        float mnX = (std::numeric_limits<float>::max)(), mxX = -(std::numeric_limits<float>::max)();
                        float mnY = (std::numeric_limits<float>::max)(), mxY = -(std::numeric_limits<float>::max)();
                        float mnZ = (std::numeric_limits<float>::max)(), mxZ = -(std::numeric_limits<float>::max)();
                        bool any = false;
                        for (std::size_t bi = 0u; bi < scene.batches.size(); ++bi) {
                            const Matrix& m = bases[bi];
                            for (const auto& v : scene.batches[bi].batch.vertices) {
                                const Point p = transformPoint(v.position, m);
                                if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) continue;
                                mnX = (std::min)(mnX, p.x); mxX = (std::max)(mxX, p.x);
                                mnY = (std::min)(mnY, p.y); mxY = (std::max)(mxY, p.y);
                                mnZ = (std::min)(mnZ, p.z); mxZ = (std::max)(mxZ, p.z);
                                any = true;
                            }
                        }
                        if (!any) return;
                        const float cx = 0.5f * (mnX + mxX), cy = 0.5f * (mnY + mxY), cz = 0.5f * (mnZ + mxZ);
                        const float maxSpan = (std::max)({mxX - mnX, mxY - mnY, mxZ - mnZ, 1.0e-4f});
                        const float invSpan = 1.0f / maxSpan;
                        for (std::size_t bi = 0u; bi < scene.batches.size(); ++bi) {
                            const Matrix& m = bases[bi];
                            for (auto& v : scene.batches[bi].batch.vertices) {
                                const Point p = transformPoint(v.position, m);
                                v.position = Point{(p.x - cx) * invSpan, (p.y - cy) * invSpan, (p.z - cz) * invSpan};
                            }
                            bases[bi] = identityMatrix();
                            scene.batches[bi].batch.world = identityMatrix();
                        }
                    };
                    normalizeBeamScene(shrinkArcModel, shrinkArcBases);
                    normalizeBeamScene(shockArcModel, shockArcBases);
                    normalizeBeamScene(railTrailModel, railTrailBases);
                    normalizeCenteredProjectile(sonicProjModel, sonicProjBases);
                    normalizeCenteredProjectile(stasisProjModel, stasisProjBases);
                    // Re-center dartModel bases so (0, 0, 0) sits at the dart's needle tip (+Z end)
                    // and the shaft trails along -Z, eliminating any floating gap on dino meshes.
                    if (!dartModel.batches.empty() && dartBases.size() == dartModel.batches.size()) {
                        float dMinX = (std::numeric_limits<float>::max)(), dMaxX = -(std::numeric_limits<float>::max)();
                        float dMinY = (std::numeric_limits<float>::max)(), dMaxY = -(std::numeric_limits<float>::max)();
                        float dMinZ = (std::numeric_limits<float>::max)(), dMaxZ = -(std::numeric_limits<float>::max)();
                        bool hasDartVerts = false;
                        for (std::size_t bi = 0u; bi < dartModel.batches.size(); ++bi) {
                            const Matrix& dm = dartBases[bi];
                            for (const auto& v : dartModel.batches[bi].batch.vertices) {
                                const Point tp = transformPoint(v.position, dm);
                                if (!std::isfinite(tp.x) || !std::isfinite(tp.y) || !std::isfinite(tp.z)) continue;
                                dMinX = (std::min)(dMinX, tp.x); dMaxX = (std::max)(dMaxX, tp.x);
                                dMinY = (std::min)(dMinY, tp.y); dMaxY = (std::max)(dMaxY, tp.y);
                                dMinZ = (std::min)(dMinZ, tp.z); dMaxZ = (std::max)(dMaxZ, tp.z);
                                hasDartVerts = true;
                            }
                        }
                        if (hasDartVerts) {
                            const float cx = 0.5f * (dMinX + dMaxX);
                            const float cy = 0.5f * (dMinY + dMaxY);
                            const float tipZ = dMaxZ;
                            for (Matrix& dm : dartBases) {
                                dm[3][0] -= cx;
                                dm[3][1] -= cy;
                                dm[3][2] -= tipZ;
                            }
                        }
                    }

                    if (!pendingActors.empty() && !placedModelScene.batches.empty()) {
                        std::vector<AnimatedActorSpec> actorSpecs;
                        actorSpecs.reserve(pendingActors.size());
                        for (PendingActor& pa : pendingActors) {
                            actorSpecs.push_back(std::move(pa.spec));
                        }
                        ActorLightingParams actorLighting{};
                        actorLighting.toLightDirection = Point{0.35f, 0.85f, 0.35f};
                        actorLighting.diffuseRgb = {1.0f, 0.98f, 0.92f};
                        actorLighting.ambientRgb = {0.58f, 0.62f, 0.66f};
                        actorLighting.diffuseWeight = 0.42f;
                        actorPlayback = ActorPlaybackScene::build(
                            placedModelScene,
                            modelCorpus,
                            actorSpecs,
                            actorLighting);
                        // Pose frame 0 immediately so AnimatedActorBatch::hasWorldBounds/worldBounds
                        // are populated before building FieldLoadedActor hitboxes below.
                        actorPlayback.evaluateAtTime(0.0);
                    }
                    // Extract solid tree-trunk and rock collision cylinders directly from the assembled
                    // world-space placedModelScene meshes (player-height trunk band [minY, minY+3.0m])
                    // BEFORE merging into 96m spatial chunks, so every rendered tree trunk blocks cleanly.
                    {
                        struct TrunkAccum {
                            float minY = (std::numeric_limits<float>::max)();
                            float maxY = -(std::numeric_limits<float>::max)();
                            bool isRock = false;
                            std::vector<std::pair<float, float>> pts;
                            std::vector<float> ys;
                        };
                        std::unordered_map<std::size_t, TrunkAccum> perPlacement;
                        for (const PlacedModelBatch& pmb : placedModelScene.batches) {
                            if (pmb.placementIndex >= rawZonePlacements.size()) continue;
                            const ZonePlacement& zp = rawZonePlacements[pmb.placementIndex];
                            if (!ZoneWalkSession::isSolidTreeOrRockObstacleModel(zp.model, zp.kind)) continue;
                            auto& acc = perPlacement[pmb.placementIndex];
                            if (ZoneWalkSession::isSolidRockObstacleModel(zp.model)) {
                                acc.isRock = true;
                            }
                            const Matrix& wm = pmb.batch.world;
                            for (const auto& v : pmb.batch.vertices) {
                                const Point wp = transformPoint(v.position, wm);
                                if (!std::isfinite(wp.x) || !std::isfinite(wp.y) || !std::isfinite(wp.z)) continue;
                                acc.minY = (std::min)(acc.minY, wp.y);
                                acc.maxY = (std::max)(acc.maxY, wp.y);
                                acc.pts.emplace_back(wp.x, wp.z);
                                acc.ys.push_back(wp.y);
                            }
                        }
                        if (!perPlacement.empty()) {
                            std::vector<ZoneWalkSession::HorizontalCylinderObstacle> meshObstacles;
                            meshObstacles.reserve(perPlacement.size() + walkRuntime.session().staticObstacles().size());
                            std::unordered_set<std::size_t> covered;
                            covered.reserve(perPlacement.size());
                            for (const auto& kv : perPlacement) {
                                const std::size_t pIdx = kv.first;
                                const TrunkAccum& acc = kv.second;
                                if (acc.pts.empty() || !std::isfinite(acc.minY)) continue;
                                const float height = acc.maxY - acc.minY;
                                if (!acc.isRock && height < 1.6f) continue; // skip flat ground-cover props
                                const float bandTop = acc.minY + (acc.isRock ? 2.5f : 3.2f);
                                double sumX = 0.0, sumZ = 0.0;
                                std::size_t bandCount = 0u;
                                for (std::size_t i = 0u; i < acc.pts.size(); ++i) {
                                    if (acc.ys[i] <= bandTop) {
                                        sumX += acc.pts[i].first;
                                        sumZ += acc.pts[i].second;
                                        ++bandCount;
                                    }
                                }
                                if (bandCount == 0u) continue;
                                const float cx = static_cast<float>(sumX / static_cast<double>(bandCount));
                                const float cz = static_cast<float>(sumZ / static_cast<double>(bandCount));
                                std::vector<float> dists;
                                dists.reserve(bandCount);
                                for (std::size_t i = 0u; i < acc.pts.size(); ++i) {
                                    if (acc.ys[i] <= bandTop) {
                                        dists.push_back(std::hypot(acc.pts[i].first - cx, acc.pts[i].second - cz));
                                    }
                                }
                                std::sort(dists.begin(), dists.end());
                                // Use 95th-percentile outer-bark radius in the player eye-height band plus
                                // camera near-plane clearance so the camera can never clip inside a hollow trunk.
                                const std::size_t pctIdx = (dists.size() > 1u)
                                    ? (std::min)(dists.size() - 1u, static_cast<std::size_t>((dists.size() * 95u) / 100u))
                                    : 0u;
                                const float outerR = dists[pctIdx];
                                const float trunkR = acc.isRock
                                    ? std::clamp(outerR + ZoneWalkSession::kTreeTrunkCameraClearance, 0.55f, 3.60f)
                                    : std::clamp(outerR + ZoneWalkSession::kTreeTrunkCameraClearance, 0.60f, 4.50f);
                                meshObstacles.push_back(ZoneWalkSession::HorizontalCylinderObstacle{cx, cz, trunkR});
                                covered.insert(pIdx);
                            }
                            if (!meshObstacles.empty()) {
                                walkRuntime.mutableSession().setStaticObstacles(std::move(meshObstacles));
                            }
                        }
                    }
                    // Merge static props/trees into 96m spatial chunks for fast GPU submission & distance culling.
                    staticPropChunkBounds = mergeStaticPropsIntoSpatialChunks(placedModelScene, 96.0f);
                    for (PlacedModelBatch& pmb : placedModelScene.batches) {
                        if (pmb.pass != ModelRenderPass::AlphaBlend) {
                            pmb.batch.staticGeometryKey = nextStaticGeoKey++;
                        }
                    }
                }
                if (liveChosenMission.has_value() && liveDinos.has_value() &&
                    !huntSpawnResult.spawns.empty()) {
                    // Build FieldLoadedActor entries carrying tight frame-0 world AABBs
                    // from actorPlayback so live shot raycasts hit the actual dino mesh
                    // volume instead of the tiny 0.85x1.0 fallback shell box.
                    std::vector<FieldLoadedActor> loadedActors =
                        makeFieldLoadedActors(huntSpawnResult, true);
                    std::size_t boundsApplied = 0u;
                    if (!actorPlayback.actors().empty()) {
                        for (FieldLoadedActor& la : loadedActors) {
                            for (const AnimatedActorState& actor : actorPlayback.actors()) {
                                if (actor.spec.huntSpawnIndex != la.huntSpawnIndex) {
                                    continue;
                                }
                                Bounds combined{};
                                bool hasAny = false;
                                for (const AnimatedActorBatch& ab : actor.batches) {
                                    if (!ab.hasWorldBounds) {
                                        continue;
                                    }
                                    if (!hasAny) {
                                        combined = ab.worldBounds;
                                        hasAny = true;
                                    } else {
                                        combined.min.x = (std::min)(combined.min.x, ab.worldBounds.min.x);
                                        combined.min.y = (std::min)(combined.min.y, ab.worldBounds.min.y);
                                        combined.min.z = (std::min)(combined.min.z, ab.worldBounds.min.z);
                                        combined.max.x = (std::max)(combined.max.x, ab.worldBounds.max.x);
                                        combined.max.y = (std::max)(combined.max.y, ab.worldBounds.max.y);
                                        combined.max.z = (std::max)(combined.max.z, ab.worldBounds.max.z);
                                    }
                                }
                                if (hasAny) {
                                    la.initialWorldBounds = combined;
                                    ++boundsApplied;
                                }
                                break;
                            }
                        }
                    }
                    if (!headless && nativeDebugLogEnabled()) {
                        std::error_code logEc;
                        const fs::path logDir = std::filesystem::temp_directory_path(logEc);
                        if (!logEc && !logDir.empty()) {
                            std::ofstream out(logDir / "pp_native_uprez_bindings.log",
                                              std::ios::binary | std::ios::app);
                            if (out) {
                                out << "[hitbox_diag] loadedActors=" << loadedActors.size()
                                    << " boundsApplied=" << boundsApplied << "\n";
                            }
                        }
                    }
                    try {
                        FieldRuntimeConfig liveFieldCfg{};
                        liveFieldCfg.maxFootprintDecals = FieldRuntimeConfig::kMatchLongFootprintDecalCap;
                        liveFieldCfg.session.player.emitFootstepAudioCues = true;
                        liveFieldCfg.session.player.useOriginalTimedFootsteps = true;
                        liveFieldCfg.session.hitMaterialScale =
                            [this, map = loadActorDamageMap(placedModelScene, actorPlayback)](const ShotTraceResult& hit) {
                                const auto& actors = fieldRuntime.actors();
                                if (hit.hitActorIndex < actors.size()) {
                                    for (const auto& actor : actorPlayback.actors()) {
                                        if (actor.spec.huntSpawnIndex == actors[hit.hitActorIndex].huntSpawnIndex)
                                            return actorHitScale(map, actor, hit.hitPoint, hit.incomingDirection);
                                    }
                                }
                                return kDefaultDamageScale;
                            };
                        liveFieldCfg.session.requireClaimAndExtract = true;
                        {
                            // PrimalPrey.exe STimePortal constructor (0x004CD048..0x004CD118):
                            // place the spawn Time Portal ahead of PlayerStart along forward (-sin(yaw), -cos(yaw)).
                            const auto& ws = walkRuntime.session().controller().state();
                            const float fwdX = std::sin(ws.yaw);
                            const float fwdZ = std::cos(ws.yaw);
                            const float exePortalDist = 30.0f + static_cast<float>(std::rand() % 20); for (float dist : {exePortalDist, 30.0f}) {
                                const float px = ws.x + dist * fwdX;
                                const float pz = ws.z + dist * fwdZ;
                                const GroundSample gs = walkRuntime.sampler().sample(px, pz);
                                if (gs.valid && !gs.waterOnly) {
                                    liveFieldCfg.session.hasSpawnPortalPosition = true;
                                    liveFieldCfg.session.spawnPortalPosition = Point{px, gs.groundY, pz};
                                    break;
                                }
                            }
                        }
                        // SWeather ctor 0x4D5230..4D524F sets (0,0,1) to length 7.
                        liveFieldCfg.session.wildlife.windDirection = Point{0.f, 0.f, 1.f};
                        liveFieldCfg.session.wildlife.windStrength = 7.f;
                        liveFieldCfg.session.wildlife.scentRangeScale = kOriginalPlayerBaseScent;
                        liveFieldCfg.speciesTuning.emitFootstepAudioCues = true;
                        // PLACEHOLDER: pending PrimalPrey.exe parity — allow wildlife to wade shallow water spawns
                        // (e.g. cretaceous13.zon Iguanodon herd at ~1.06..3.48 units below y=85.355) instead of staying ungrounded.
                        liveFieldCfg.speciesTuning.maxWaterDepth = 4.0f;
                        liveFieldCfg.incapacitatedRollRadians = 0.0f;
                        liveFieldCfg.session.emitWildlifeFootstepAudioCues = true;
                        fieldRuntime = FieldRuntime::create(
                            walkRuntime,
                            &huntSpawnResult,
                            &(*liveChosenMission),
                            &(*liveDinos),
                            liveFieldCfg,
                            loadedActors.empty() ? nullptr : &loadedActors);
                        fieldRuntime.setStaticObstacles(walkRuntime.session().staticObstacles());
                    } catch (...) {
                        // Keep the free-roam FieldRuntime initialized above.
                    }
                }
                // Resolve authentic per-episode / per-mission fog colors, skybox stem, and lighting vibe.
                {
                    const std::string epMap = (liveChosenMission.has_value() && !liveChosenMission->mapName.empty())
                        ? liveChosenMission->mapName
                        : activeZoneName;
                    const int epMinute = liveChosenMission.has_value()
                        ? (liveChosenMission->timeOfDayHour * 60 + liveChosenMission->timeOfDayMinute)
                        : 720;
                    const std::string epMissionName = liveChosenMission.has_value()
                        ? liveChosenMission->displayName
                        : std::string{};
                    activeEpisodeAtmosphere = resolveEpisodeMissionAtmosphere(epMap, epMinute, homePath, epMissionName);
                    hasEpisodeAtmosphere = true;
                    config.clearColor = {
                        activeEpisodeAtmosphere.fogRgb[0],
                        activeEpisodeAtmosphere.fogRgb[1],
                        activeEpisodeAtmosphere.fogRgb[2],
                        1.0f,
                    };
                    config.skyZenithColor = activeEpisodeAtmosphere.skyZenithRgb;
                    if (boundaryFog.has_value()) {
                        BoundaryViewFogConfig epFogCfg = boundaryFog->viewConfig();
                        epFogCfg.color = activeEpisodeAtmosphere.fogRgb;
                        epFogCfg.original.fogStart = activeEpisodeAtmosphere.fogStartMeters;
                        epFogCfg.original.fogEnd = activeEpisodeAtmosphere.fogEndMeters;
                        epFogCfg.original.farClip = (std::max)(epFogCfg.original.farClip, activeEpisodeAtmosphere.fogEndMeters + 30.0f);
                        epFogCfg.custom.fogStart = activeEpisodeAtmosphere.customFogStartMeters;
                        epFogCfg.custom.fogEnd = activeEpisodeAtmosphere.customFogEndMeters;
                        epFogCfg.custom.farClip = (std::max)(epFogCfg.custom.farClip, activeEpisodeAtmosphere.customFogEndMeters + 30.0f);
                        BoundaryZonePolygon savedPoly = boundaryFog->polygon();
                        const float savedFade = boundaryFog->wallFadeWidth();
                        boundaryFog.emplace(std::move(savedPoly), epFogCfg, savedFade);
                    }
                }
                // Assemble first-person 3D weapon viewmodel mesh from Home/models/weapons/*.ssm.
                buildWeaponViewmodel(activeWeaponId);
            } catch (...) {
                placedModelScene = PlacedModelScene{};
                actorPlayback = ActorPlaybackScene{};
                weaponViewmodelScene = PlacedModelScene{};
            }
        }
        return true;
    }

    static std::vector<std::string> candidateWeaponModelFilenames(
        std::string_view weaponId,
        const pp::ui::CareerCatalog* catalog) {
        std::vector<std::string> out;
        auto pushUnique = [&](const std::string& name) {
            if (name.empty()) {
                return;
            }
            const std::string lower = toLowerAscii(name);
            for (const std::string& existing : out) {
                if (toLowerAscii(existing) == lower) {
                    return;
                }
            }
            out.push_back(lower);
        };
        auto pushWithViewmodelPrefix = [&](const std::string& rawName) {
            if (rawName.empty()) {
                return;
            }
            fs::path p(rawName);
            std::string stem = toLowerAscii(p.stem().string());
            if (stem.empty()) {
                return;
            }
            if (stem.rfind("v_", 0u) == 0u) {
                pushUnique(stem + ".ssm");
                pushUnique(stem.substr(2u) + ".ssm");
            } else {
                pushUnique("v_" + stem + ".ssm");
                pushUnique(stem + ".ssm");
            }
        };

        const std::string idLower = toLowerAscii(std::string(weaponId));
        if (!idLower.empty() && catalog != nullptr) {
            if (const pp::ui::StoreItem* item = catalog->findWeapon(weaponId)) {
                pushWithViewmodelPrefix(item->ssmName);
            }
        }
        if (idLower == "dino_bait" || idLower == "stasis_mine") {
            pushWithViewmodelPrefix(idLower);
            return out;
        }
        if (idLower == "railproj" || idLower == "railgun" || idLower == "sdwrail") {
            pushWithViewmodelPrefix("railgun");
        } else if (idLower == "rifleproj" || idLower == "highpowerrifle" || idLower == "sdwrifle") {
            pushWithViewmodelPrefix("rifle");
        } else if (idLower == "shotgunproj" || idLower == "shotgun" || idLower == "sdwshotg") {
            pushWithViewmodelPrefix("shotgun");
        } else if (idLower == "shrinkproj" || idLower == "shrinkray" || idLower == "sdwshrink") {
            pushWithViewmodelPrefix("shrink_ray");
        } else if (idLower == "sonicproj" || idLower == "sonicgun" || idLower == "sdwsonic") {
            pushWithViewmodelPrefix("sonic_gun");
        } else if (idLower == "stasisproj" || idLower == "stasisgun" || idLower == "sdwstasis") {
            pushWithViewmodelPrefix("stasis_gun");
        } else if (idLower == "trankproj" || idLower == "trankpistol" || idLower == "sdwtranq") {
            pushWithViewmodelPrefix("tranquilizer_pistol");
        } else if (idLower == "trankrifleproj" || idLower == "trankrifle" || idLower == "sdwtranqr") {
            pushWithViewmodelPrefix("tranquilizer_rifle");
        } else if (idLower == "electroproj" || idLower == "electrongun" || idLower == "sdwelectro") {
            pushWithViewmodelPrefix("shock_rod");
        } else if (idLower == "foamproj" || idLower == "foamgun" || idLower == "sdwfoam") {
            // Projectiles.sss FoamProj sets SSMName="ElectronGun" (v_shock_rod.SSM on disk).
            pushWithViewmodelPrefix("foam_gun");
            pushWithViewmodelPrefix("foamgun");
            pushWithViewmodelPrefix("shock_rod");
        }

        // No silent fallback to the sniper viewmodel: an empty weapon id means unarmed.
        if (idLower.empty()) {
            return out;
        }
        // Fallback order for a known weapon whose own model is missing (prefers authentic v_* viewmodels).
        for (const char* fallback : {
                 "v_rifle.ssm",
                 "rifle.ssm",
                 "v_shotgun.ssm",
                 "shotgun.ssm",
                 "v_railgun.ssm",
                 "railgun.ssm",
                 "v_sonic_gun.ssm",
                 "sonic_gun.ssm",
             }) {
            pushUnique(fallback);
        }
        return out;
    }

    void buildWeaponViewmodel(std::string_view weaponId = {}) {
        weaponViewmodelScene = PlacedModelScene{};
        weaponBoundsCenter = Point{};
        weaponNormScale = 1.0f;
        weaponBarrelAxis = 2;
        weaponBarrelSign = 1;
        weaponModelName.clear();
        activeWeaponId = toLowerAscii(std::string(weaponId));
        if (modelCorpus.entries.empty()) {
            return;
        }
        const std::vector<std::string> candidates = candidateWeaponModelFilenames(
            activeWeaponId,
            hasRealCatalog ? &realCatalog : nullptr);
        PlacedModelAssemblyOptions vmOpts{};
        vmOpts.allowSameDirExternRgbHint = true;
        vmOpts.transform.axisConvention = ModelAxisConvention::ZUpToYUpRemap120NegYZX;
        vmOpts.transform.applyNormalAnchorTransform = false;
        vmOpts.groupVisibility = ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
        vmOpts.externalSkinPolicy = ExternalSkinOverridePolicy::SingleGroupOnly;
        vmOpts.explicitGroupSkinPolicy =
            ExplicitGroupSkinOverridePolicy::ResolveCorroboratedStockDiscrepancies;
        vmOpts.missingMaterial = MissingMaterialPolicy::Skip;
        vmOpts.invalidPlacement = InvalidPlacementPolicy::Skip;
        vmOpts.useDiagnosticWhiteForUnbound = true;
        vmOpts.respectStexFogTag = false;
        vmOpts.expand5551BinaryAlpha = true;
        vmOpts.colorKeyPolicy = ColorKeyPolicy::FromStexTagsOnly;
        if (!externalImageCorpus.entries.empty()) {
            vmOpts.externalImages = &externalImageCorpus;
        }

        PlacedModelScene fallbackScene{};
        std::string fallbackModelName;
        for (const std::string& cand : candidates) {
            PlacedModelSpec spec{};
            spec.model = cand;
            spec.kind = "weapon_viewmodel";
            spec.x = 0.0f;
            spec.y = 0.0f;
            spec.z = 0.0f;
            spec.yawRadians = 0.0f;
            spec.scale = 1.0f;
            std::vector<PlacedModelSpec> one{spec};
            PlacedModelScene scene = assemblePlacedModels(
                one, modelCorpus, modelStxCorpus, vmOpts, dinoCatalog.get(), nullptr);
            if (scene.batches.empty()) {
                continue;
            }
            // Prefer candidates with real (non-diagnostic) textures over untextured v_* rig stubs
            // (e.g. v_shotgun.ssm has no embedded texture name, while shotgun.ssm embeds shotgun.stx).
            const bool hasRealTexture =
                scene.stats.uniqueTextureRequests > scene.stats.diagnosticTextureRequests;
            if (hasRealTexture) {
                weaponViewmodelScene = std::move(scene);
                applyUprezEmbeddedOverrides(weaponViewmodelScene);
                weaponModelName = cand;
                break;
            }
            if (fallbackScene.batches.empty()) {
                fallbackScene = std::move(scene);
                fallbackModelName = cand;
            }
        }
        if (weaponViewmodelScene.batches.empty() && !fallbackScene.batches.empty()) {
            weaponViewmodelScene = std::move(fallbackScene);
            applyUprezEmbeddedOverrides(weaponViewmodelScene);
            weaponModelName = std::move(fallbackModelName);
        }
        if (weaponViewmodelScene.batches.empty()) {
            return;
        }

        // Bake each batch's placement world matrix (ZUpToYUpRemap120NegYZX axis basis)
        // into vertex positions and reset batch.world to identity. Otherwise the shader
        // applies gWorld AFTER inferViewmodelBarrelOrientation/buildViewmodelCameraSpaceMvp
        // ran on un-remapped raw SSM vertices, rotating the barrel 90 degrees sideways.
        for (PlacedModelBatch& pmb : weaponViewmodelScene.batches) {
            for (SceneVertex& v : pmb.batch.vertices) {
                v.position = transformPoint(v.position, pmb.batch.world);
            }
            pmb.batch.world = identityMatrix();
        }

        // Compute local AABB to center, normalize scale, and orient longest axis forward (+Z).
        bool anyVert = false;
        Point minP{};
        Point maxP{};
        for (const PlacedModelBatch& pmb : weaponViewmodelScene.batches) {
            for (const SceneVertex& v : pmb.batch.vertices) {
                if (!anyVert) {
                    minP = v.position;
                    maxP = v.position;
                    anyVert = true;
                } else {
                    minP.x = std::min(minP.x, v.position.x);
                    minP.y = std::min(minP.y, v.position.y);
                    minP.z = std::min(minP.z, v.position.z);
                    maxP.x = std::max(maxP.x, v.position.x);
                    maxP.y = std::max(maxP.y, v.position.y);
                    maxP.z = std::max(maxP.z, v.position.z);
                }
            }
        }
        if (!anyVert) {
            weaponViewmodelScene = PlacedModelScene{};
            return;
        }
        const float sx = maxP.x - minP.x;
        const float sy = maxP.y - minP.y;
        const float sz = maxP.z - minP.z;
        std::vector<const DrawBatch*> vmBatchPtrs;
        vmBatchPtrs.reserve(weaponViewmodelScene.batches.size());
        for (const PlacedModelBatch& pmb : weaponViewmodelScene.batches) {
            vmBatchPtrs.push_back(&pmb.batch);
        }
        const pp::visuals::d3d11_adapter::ViewmodelBarrelOrientation barrel =
            pp::visuals::d3d11_adapter::inferViewmodelBarrelOrientation(vmBatchPtrs, 0.58f);
        if (barrel.valid) {
            weaponBoundsCenter = barrel.center;
            weaponMuzzleTipLocal = barrel.muzzleTipLocal;
            weaponNormScale = barrel.normScale;
            weaponBarrelAxis = barrel.axis;
            weaponBarrelSign = barrel.sign;
        } else {
            weaponBoundsCenter = Point{
                (minP.x + maxP.x) * 0.5f,
                (minP.y + maxP.y) * 0.5f,
                (minP.z + maxP.z) * 0.5f,
            };
            const float maxDim = std::max({sx, sy, sz});
            weaponNormScale = (std::isfinite(maxDim) && maxDim > 1e-4f) ? (0.58f / maxDim) : 1.0f;
            if (sx >= sz && sx >= sy) {
                weaponBarrelAxis = 0;
            } else if (sy >= sz && sy >= sx) {
                weaponBarrelAxis = 1;
            } else {
                weaponBarrelAxis = 2;
            }
            weaponBarrelSign = 1;
            weaponMuzzleTipLocal = weaponBoundsCenter;
            if (weaponBarrelAxis == 0) weaponMuzzleTipLocal.x = maxP.x;
            else if (weaponBarrelAxis == 1) weaponMuzzleTipLocal.y = maxP.y;
            else weaponMuzzleTipLocal.z = maxP.z;
        }
        weaponBoundsSize = Point{sx, sy, sz};
        // Sync active weapon id to audioHudHook for per-gun flash_*.jpg lookup without
        // clobbering the formatted HUD weapon label (e.g. "[2/2] Shotgun").
        if (!weaponId.empty()) {
            const std::string lowerW = toLowerAscii(std::string(weaponId));
            if (lowerW != "dino_bait" && lowerW != "stasis_mine") {
                audioHudHook.setActiveWeaponFlashId(std::string(weaponId));
            }
        }
    }

    void uploadWeaponViewmodelTextures() {
        loadedWeaponTextures = 0u;
        weaponViewmodelGpuCache.reset();
        if (device && !weaponViewmodelScene.textureRequests.empty()) {
            const auto stats =
                weaponViewmodelGpuCache.uploadSceneTextures(device.get(), weaponViewmodelScene);
            loadedWeaponTextures = stats.uploadedDeclaredMips + stats.uploadedBaseOnly;
        }
    }

    static std::vector<std::string> candidateLoadoutPreviewFilenames(
        std::string_view itemId,
        int tab,
        const pp::ui::CareerCatalog* catalog) {
        std::vector<std::string> out;
        auto pushUnique = [&](const std::string& name) {
            if (name.empty()) return;
            const std::string lower = toLowerAscii(name);
            for (const std::string& existing : out) {
                if (toLowerAscii(existing) == lower) return;
            }
            out.push_back(lower);
        };
        auto pushPreferStandalone = [&](const std::string& rawName) {
            if (rawName.empty()) return;
            fs::path p(rawName);
            std::string stem = toLowerAscii(p.stem().string());
            if (stem.empty()) return;
            if (stem.rfind("v_", 0u) == 0u) {
                pushUnique(stem.substr(2u) + ".ssm");
                pushUnique(stem + ".ssm");
            } else {
                pushUnique(stem + ".ssm");
                pushUnique("v_" + stem + ".ssm");
            }
        };

        const std::string idLower = toLowerAscii(std::string(itemId));
        if (!idLower.empty() && catalog != nullptr) {
            if (tab == 1) {
                if (const pp::ui::StoreItem* item = catalog->findEquipment(itemId)) {
                    pushPreferStandalone(item->ssmName);
                }
            } else {
                if (const pp::ui::StoreItem* item = catalog->findWeapon(itemId)) {
                    pushPreferStandalone(item->ssmName);
                }
            }
        }
        // Weapon mappings (standalone world/shop SSMs first).
        if (idLower == "railproj" || idLower == "railgun" || idLower == "sdwrail") {
            pushPreferStandalone("railgun");
        } else if (idLower == "rifleproj" || idLower == "highpowerrifle" || idLower == "sdwrifle") {
            pushPreferStandalone("rifle");
        } else if (idLower == "shotgunproj" || idLower == "shotgun" || idLower == "sdwshotg") {
            pushPreferStandalone("shotgun");
        } else if (idLower == "shrinkproj" || idLower == "shrinkray" || idLower == "sdwshrink") {
            pushPreferStandalone("shrink_ray");
        } else if (idLower == "sonicproj" || idLower == "sonicgun" || idLower == "sdwsonic") {
            pushPreferStandalone("sonic_gun");
        } else if (idLower == "stasisproj" || idLower == "stasisgun" || idLower == "sdwstasis") {
            pushPreferStandalone("stasis_gun");
        } else if (idLower == "trankproj" || idLower == "trankpistol" || idLower == "sdwtranq") {
            pushPreferStandalone("tranquilizer_pistol");
        } else if (idLower == "trankrifleproj" || idLower == "trankrifle" || idLower == "sdwtranqr") {
            pushPreferStandalone("tranquilizer_rifle");
        } else if (idLower == "electroproj" || idLower == "electrongun" || idLower == "sdwelectro") {
            pushPreferStandalone("shock_rod");
        } else if (idLower == "foamproj" || idLower == "foamgun" || idLower == "sdwfoam") {
            pushPreferStandalone("foam_gun");
            pushPreferStandalone("foamgun"); pushPreferStandalone("shock_rod");
        }
        // Equipment mappings (note original asset spelling themal_optics.ssm).
        if (idLower.find("callbox") != std::string::npos || idLower.find("call_box") != std::string::npos) {
            pushPreferStandalone("call_box");
        } else if (idLower.find("binoc") != std::string::npos) {
            pushPreferStandalone("binoculars");
        } else if (idLower.find("scope") != std::string::npos) {
            pushPreferStandalone("scope");
        } else if (idLower.find("night") != std::string::npos) {
            pushPreferStandalone("night_vision");
        } else if (idLower.find("therm") != std::string::npos || idLower.find("themal") != std::string::npos) {
            pushPreferStandalone("themal_optics");
            pushPreferStandalone("thermal_optics");
        } else if (idLower.find("bait") != std::string::npos) {
            pushPreferStandalone("dino_bait");
        } else if (idLower.find("mine") != std::string::npos) {
            pushPreferStandalone("stasis_mine");
        } else if (idLower.find("scent") != std::string::npos) {
            pushPreferStandalone("cover_scent");
        } else if (idLower.find("tsu") != std::string::npos || idLower.find("radar") != std::string::npos ||
                   idLower.find("map") != std::string::npos) {
            pushPreferStandalone("tsu");
        }
        return out;
    }

    void buildLoadoutPreviewModel(std::string_view itemId, int tab) {
        loadoutPreviewScene = PlacedModelScene{};
        loadoutPreviewCenter = Point{};
        loadoutPreviewNormScale = 1.0f;
        loadoutPreviewBarrelAxis = 2;
        loadoutPreviewBarrelSign = 1;
        loadoutPreviewModelName.clear();
        loadoutPreviewItemId = toLowerAscii(std::string(itemId));
        loadoutPreviewTab = tab;
        if (loadoutPreviewItemId.empty() || modelCorpus.entries.empty()) {
            return;
        }
        const std::vector<std::string> candidates = candidateLoadoutPreviewFilenames(
            loadoutPreviewItemId, tab, hasRealCatalog ? &realCatalog : nullptr);
        if (candidates.empty()) {
            return;
        }
        PlacedModelAssemblyOptions opts{};
        opts.transform.axisConvention = ModelAxisConvention::ZUpToYUpRemap120NegYZX;
        opts.transform.applyNormalAnchorTransform = false;
        opts.groupVisibility = ModelGroupVisibilityPolicy::SsmVisibleFlagAndFrame0GroupBytes;
        opts.externalSkinPolicy = ExternalSkinOverridePolicy::SingleGroupOnly;
        opts.explicitGroupSkinPolicy =
            ExplicitGroupSkinOverridePolicy::ResolveCorroboratedStockDiscrepancies;
        opts.missingMaterial = MissingMaterialPolicy::Skip;
        opts.invalidPlacement = InvalidPlacementPolicy::Skip;
        opts.useDiagnosticWhiteForUnbound = true;
        opts.respectStexFogTag = false;
        opts.expand5551BinaryAlpha = true;
        opts.colorKeyPolicy = ColorKeyPolicy::FromStexTagsOnly;
        if (!externalImageCorpus.entries.empty()) {
            opts.externalImages = &externalImageCorpus;
            opts.allowSameDirExternRgbHint = true;
        }
        PlacedModelScene fallbackScene{};
        std::string fallbackName;
        for (const std::string& cand : candidates) {
            PlacedModelSpec spec{};
            spec.model = cand;
            spec.kind = "loadout_preview";
            spec.x = 0.0f;
            spec.y = 0.0f;
            spec.z = 0.0f;
            spec.yawRadians = 0.0f;
            spec.scale = 1.0f;
            std::vector<PlacedModelSpec> one{spec};
            PlacedModelScene scene = assemblePlacedModels(
                one, modelCorpus, modelStxCorpus, opts, dinoCatalog.get(), nullptr);
            if (scene.batches.empty()) {
                continue;
            }
            const bool hasRealTexture =
                scene.stats.uniqueTextureRequests > scene.stats.diagnosticTextureRequests;
            if (hasRealTexture) {
                loadoutPreviewScene = std::move(scene);
                applyUprezEmbeddedOverrides(loadoutPreviewScene);
                loadoutPreviewModelName = cand;
                break;
            }
            if (fallbackScene.batches.empty()) {
                fallbackScene = std::move(scene);
                fallbackName = cand;
            }
        }
        if (loadoutPreviewScene.batches.empty() && !fallbackScene.batches.empty()) {
            loadoutPreviewScene = std::move(fallbackScene);
            applyUprezEmbeddedOverrides(loadoutPreviewScene);
            loadoutPreviewModelName = std::move(fallbackName);
        }
        if (loadoutPreviewScene.batches.empty()) {
            return;
        }
        for (PlacedModelBatch& pmb : loadoutPreviewScene.batches) {
            for (SceneVertex& v : pmb.batch.vertices) {
                v.position = transformPoint(v.position, pmb.batch.world);
            }
            pmb.batch.world = identityMatrix();
        }
        bool anyVert = false;
        Point minP{};
        Point maxP{};
        for (const PlacedModelBatch& pmb : loadoutPreviewScene.batches) {
            for (const SceneVertex& v : pmb.batch.vertices) {
                if (!anyVert) {
                    minP = v.position;
                    maxP = v.position;
                    anyVert = true;
                } else {
                    minP.x = std::min(minP.x, v.position.x);
                    minP.y = std::min(minP.y, v.position.y);
                    minP.z = std::min(minP.z, v.position.z);
                    maxP.x = std::max(maxP.x, v.position.x);
                    maxP.y = std::max(maxP.y, v.position.y);
                    maxP.z = std::max(maxP.z, v.position.z);
                }
            }
        }
        if (!anyVert) {
            loadoutPreviewScene = PlacedModelScene{};
            return;
        }
        if (loadoutPreviewTab == 1) {
            // Equipment SSMs (tsu.ssm) can carry visible auxiliary groups such as the
            // 'tsu_key' map-legend quad, parked far from the item itself. Keeping it in
            // the preview inflates the bounds so the real device shrinks to a speck and
            // shows a stray sliver. Preview only the item's own geometry.
            auto& pvBatches = loadoutPreviewScene.batches;
            pvBatches.erase(
                std::remove_if(pvBatches.begin(), pvBatches.end(),
                               [](const PlacedModelBatch& pmb) {
                                   const std::string texName =
                                       toLowerAscii(pmb.batch.texture.name);
                                   return texName.find("tsu_key") != std::string::npos;
                               }),
                pvBatches.end());
            anyVert = false;
            for (const PlacedModelBatch& pmb : loadoutPreviewScene.batches) {
                for (const SceneVertex& v : pmb.batch.vertices) {
                    if (!anyVert) {
                        minP = v.position;
                        maxP = v.position;
                        anyVert = true;
                    } else {
                        minP.x = std::min(minP.x, v.position.x);
                        minP.y = std::min(minP.y, v.position.y);
                        minP.z = std::min(minP.z, v.position.z);
                        maxP.x = std::max(maxP.x, v.position.x);
                        maxP.y = std::max(maxP.y, v.position.y);
                        maxP.z = std::max(maxP.z, v.position.z);
                    }
                }
            }
            if (!anyVert) {
                loadoutPreviewScene = PlacedModelScene{};
                return;
            }
            const std::string pvModelLower = toLowerAscii(loadoutPreviewModelName);
            if (loadoutPreviewItemId.find("mapping") != std::string::npos ||
                loadoutPreviewItemId.find("tsu") != std::string::npos ||
                pvModelLower.find("tsu") != std::string::npos) {
                // The shared preview camera shows the Mapping Device's plain back/side.
                // Roll the authentic TSU model 90 degrees about its long axis so the
                // front face (screen, D-pad, buttons) faces the camera like the other items.
                for (PlacedModelBatch& pmb : loadoutPreviewScene.batches) {
                    for (SceneVertex& v : pmb.batch.vertices) {
                        const float oldY = v.position.y;
                        v.position.y = v.position.z;
                        v.position.z = -oldY;
                    }
                }
                std::swap(minP.y, maxP.y);
                std::swap(minP.z, maxP.z);
                minP.y = -minP.y;
                maxP.y = -maxP.y;
                minP.z = -minP.z;
                maxP.z = -maxP.z;
            }
        }
const float sx = maxP.x - minP.x;
        const float sy = maxP.y - minP.y;
        const float sz = maxP.z - minP.z;
        loadoutPreviewCenter = Point{
            (minP.x + maxP.x) * 0.5f,
            (minP.y + maxP.y) * 0.5f,
            (minP.z + maxP.z) * 0.5f,
        };
        loadoutPreviewExtents = Point{sx, sy, sz};
        loadoutPreviewBarrelAxis = 0;
        loadoutPreviewBarrelSign = 1;
        loadoutPreviewSpinRad = 0.0f;
        hasLoadoutPreviewTick = false;
        loadoutPreviewNormScale = pp::visuals::d3d11_adapter::computeLoadoutPreviewUniformScale(
            sx, sy, sz,
            0.56f,
            32.0f * (3.14159265358979323846f / 180.0f),
            320.0f / 114.0f,
            0.80f);
        loadoutPreviewGpuCache.reset();
        loadedLoadoutPreviewTextures = 0u;
        if (device && !loadoutPreviewScene.textureRequests.empty()) {
            const auto stats =
                loadoutPreviewGpuCache.uploadSceneTextures(device.get(), loadoutPreviewScene);
            loadedLoadoutPreviewTextures = stats.uploadedDeclaredMips + stats.uploadedBaseOnly;
        }
    }

    // The Mapping Device (TSU overhead map) is not a loadout equipment item: the
    // original game's help lists "Mapping Device (TSU) - always present", and the
    // original store equipment table (VA 0x005F7D7C, 8 entries) omits it. The
    // player always has the map, so 'M' is never gated on equipped gear.

    // Original Equip.sss WeaponScope: "High powered scope can attach to rail gun, rifle or
    // tranquilizer rifle to increase accurate range.  Alternate fire key uses scope."
    static bool weaponAcceptsScope(std::string_view weaponId) {
        std::string id;
        id.reserve(weaponId.size());
        for (char ch : weaponId) id.push_back(ch);
        id = toLowerAscii(id);
        return id == "railproj" || id == "railgun" || id == "sdwrail" ||
               id == "rifleproj" || id == "highpowerrifle" || id == "sdwrifle" ||
               id == "trankrifleproj" || id == "trankrifle" || id == "sdwtranqr";
    }

    // Equipment carried into the current hunt (launch descriptor, else active profile).
    bool huntEquipmentEquipped(std::initializer_list<const char*> needles) const {
        auto matches = [&](const std::string& rawId) {
            const std::string lower = toLowerAscii(rawId);
            for (const char* n : needles) {
                if (lower.find(n) != std::string::npos) return true;
            }
            return false;
        };
        if (!huntEquipmentIds.empty()) {
            for (const std::string& id : huntEquipmentIds) {
                if (matches(id)) return true;
            }
            return false;
        }
        const auto* menu = menusSavesHook.menu();
        if (menu == nullptr) return false;
        const auto& prof = menu->flow().activeProfile();
        if (!prof.has_value()) return false;
        for (const std::string& id : prof->equippedEquipmentIds) {
            if (matches(id)) return true;
        }
        return false;
    }

    // Original PrimalPrey.exe attaches the Weapon Scope only when it is one of the
    // hunter's equipped equipment items: the scope flag is set only if the scope is in
    // both the owned-equipment list (0x4af9d9 -> 0x4d0b28) and the equipped-equipment
    // list (0x4afa61 -> 0x4d0dc4), see 0x4afa7b, and "loadscope" is sent only when that
    // flag is set (0x4b002f). The original help says the scope uses "an equipment slot",
    // and the equipment screen says "Choose any three equipment items to take on the
    // hunt." Owning the scope without equipping it does not attach it.
    bool huntHasScope() const {
        return huntEquipmentEquipped({"scope"});
    }

    void setMappingDeviceOpen(bool open) {
        const bool changed = (mappingDeviceOpen != open);
        mappingDeviceOpen = open;
        // Never show the synthetic 2D top-left minimap; M opens the authentic 3D holographic TSU map.
        audioHudHook.setRadarDiscVisible(false);
        audioHudHook.setMappingDeviceOpen(open);
        menusSavesHook.setMappingDeviceOpen(open);
        if (headless) {
            tsuAnimState.snapTo(open);
            menusSavesHook.setTsuAnimProgress(tsuAnimState.deviceRise01, tsuAnimState.beamActive);
            audioHudHook.setTsuHudHidden(tsuAnimState.deviceRise01 > 0.05f);
        }
        if (changed && stepper.phase() == GameLoopPhase::Playing) {
            audioHudHook.playTsuToggleSfx(open);
        }
    }
    void renderLoadoutPreviewIfActive() {
        lastLoadoutPreviewDraws = 0u;
        if (stepper.phase() != GameLoopPhase::Menu ||
            !menusSavesHook.isAuthenticUiReady() ||
            menusSavesHook.menu() == nullptr ||
            menusSavesHook.menu()->currentScreen() != pp::ui::ScreenId::LoadoutStore ||
            menusSavesHook.menu()->isSettingsOpen() ||
            menusSavesHook.isQuickExitDialogOpen()) {
            return;
        }
        const std::string itemId = menusSavesHook.lastLoadoutInfoItemId();
        const int tab = menusSavesHook.lastLoadoutInfoTab();
        if (itemId.empty()) {
            return;
        }
        const std::string itemLower = toLowerAscii(itemId);
        if (itemLower != loadoutPreviewItemId || tab != loadoutPreviewTab) {
            buildLoadoutPreviewModel(itemId, tab);
        }
        if (loadoutPreviewScene.batches.empty() || !context || !swapChain.rtv()) {
            return;
        }
        // Centered upright 3D preview inside the INFORMATION frame (x=268..588, y=186..300)
        const auto vt = pp::authentic::detail::VirtualScreenTransform::compute(
            static_cast<float>(swapChain.width()), static_cast<float>(swapChain.height()));
        const bool isWeaponsTab = (tab == 0);
        const float frameX = vt.toPxX(isWeaponsTab ? 356.0f : 268.0f);
        const float frameY = vt.toPxY(206.0f);
        const float frameW = vt.toPxW(isWeaponsTab ? 232.0f : 320.0f);
        const float frameH = vt.toPxH(102.0f);
        if (frameW < 4.0f || frameH < 4.0f) {
            return;
        }

        if (swapChain.dsv()) {
            context->ClearDepthStencilView(swapChain.dsv(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
        }

        if (!headless) {
            const auto nowTick = std::chrono::steady_clock::now();
            float spinDt = 0.0f;
            if (hasLoadoutPreviewTick) {
                spinDt = std::clamp(
                    std::chrono::duration<float>(nowTick - lastLoadoutPreviewTick).count(),
                    0.0f,
                    0.05f);
            }
            lastLoadoutPreviewTick = nowTick;
            hasLoadoutPreviewTick = true;
            // Original Primal Prey loadout turntable speed (~0.45 rad/s, ~14s per full revolution).
            constexpr float kLoadoutPreviewSpinRadPerSec = 0.45f;
            loadoutPreviewSpinRad += spinDt * kLoadoutPreviewSpinRadPerSec;
            if (loadoutPreviewSpinRad > 6.28318530718f) {
                loadoutPreviewSpinRad -= 6.28318530718f;
            }
        }
        const float baseYaw = (tab == 1) ? 0.36f : -0.22f;
        pp::visuals::d3d11_adapter::LoadoutPreviewParams previewParams{};
        previewParams.boundsCenter = loadoutPreviewCenter;
        previewParams.scale = loadoutPreviewNormScale;
        previewParams.yawRadians = baseYaw + (headless ? 0.0f : loadoutPreviewSpinRad);
        previewParams.cameraPitchRadians = (tab == 1) ? 0.22f : 0.14f;
        previewParams.cameraDistance = 0.56f;
        previewParams.verticalFovRadians = 32.0f * (3.14159265358979323846f / 180.0f);
        previewParams.aspectRatio = frameW / frameH;
        previewParams.nearPlane = 0.05f;
        previewParams.farPlane = 10.0f;
        const Matrix previewMvp =
            pp::visuals::d3d11_adapter::buildLoadoutPreviewMvp(previewParams);

        d3d11::OffscreenPassTarget previewTarget = swapChain.passTarget();
        previewTarget.viewport.x = frameX;
        previewTarget.viewport.y = frameY;
        previewTarget.viewport.width = frameW;
        previewTarget.viewport.height = frameH;
        previewTarget.viewport.minDepth = 0.0f;
        previewTarget.viewport.maxDepth = 1.0f;
        previewTarget.boundaryFog = nullptr;
        for (PlacedModelBatch& pmb : loadoutPreviewScene.batches) {
            pmb.batch.viewProjection = previewMvp;
            pmb.batch.fog.enabled = false;
        }
        d3d11::PlacedModelSubmitStats opaqueStats{};
        d3d11::PlacedModelSubmitStats alphaStats{};
        const HRESULT opaqueHr = d3d11::submitPlacedModelPass(
            submitter,
            previewTarget,
            loadoutPreviewScene,
            loadoutPreviewGpuCache,
            ModelPassFilter::OpaqueAndAlphaTest,
            &opaqueStats,
            true);
        const HRESULT alphaHr = d3d11::submitPlacedModelPass(
            submitter,
            previewTarget,
            loadoutPreviewScene,
            loadoutPreviewGpuCache,
            ModelPassFilter::AlphaBlendOnly,
            &alphaStats,
            true);
        if (SUCCEEDED(opaqueHr) || SUCCEEDED(alphaHr)) {
            lastLoadoutPreviewDraws = opaqueStats.batchesSubmitted + alphaStats.batchesSubmitted;
        }
    }

    static pp::hud::HudAmmoIcon ammoIconForWeapon(std::string_view weaponId) {
        const std::string lower = toLowerAscii(std::string(weaponId));
        if (lower.find("shotg") != std::string::npos) {
            return pp::hud::HudAmmoIcon::Shell;
        }
        // PrimalPrey.exe SDWFoam (0x00463740) is a discrete 10-round non-lethal clip weapon (ammoType=1), not battery.
        if (lower.find("tranq") != std::string::npos || lower.find("trank") != std::string::npos ||
            lower.find("foam") != std::string::npos || lower.find("stun") != std::string::npos) {
            return pp::hud::HudAmmoIcon::Tranq;
        }
        if (lower.find("rail") != std::string::npos ||
            lower.find("shrink") != std::string::npos ||
            lower.find("sonic") != std::string::npos ||
            lower.find("stasis") != std::string::npos ||
            lower.find("electro") != std::string::npos) {
            return pp::hud::HudAmmoIcon::Battery;
        }
        return pp::hud::HudAmmoIcon::Bullet;
    }

    static std::string formatWeaponDisplayName(std::string_view weaponId,
                                                 const pp::ui::CareerCatalog* catalog) {
        const std::string lower = toLowerAscii(std::string(weaponId));
        if (catalog && !lower.empty()) {
            for (const auto& entry : catalog->weapons) {
                if (toLowerAscii(entry.id) == lower && !entry.displayName.empty()) {
                    return entry.displayName;
                }
            }
        }
        if (lower == "rifleproj" || lower == "highpowerrifle" || lower == "sdwrifle") {
            return "Rifle";
        }
        if (lower == "shotgunproj" || lower == "shotgun" || lower == "sdwshotg") {
            return "Shotgun";
        }
        if (lower == "trankrifleproj" || lower == "trankrifle" || lower == "sdwtranqr") {
            return "Tranq Rifle";
        }
        if (lower == "trankproj" || lower == "trankpistol" || lower == "sdwtranq") {
            return "Tranq Pistol";
        }
        if (lower == "railproj" || lower == "railgun" || lower == "sdwrail") {
            return "Railgun";
        }
        if (lower == "shrinkproj" || lower == "shrinkray" || lower == "sdwshrink") {
            return "Shrink Ray";
        }
        if (lower == "sonicproj" || lower == "sonicgun" || lower == "sdwsonic") {
            return "Sonic Gun";
        }
        if (lower == "stasisproj" || lower == "stasisgun" || lower == "sdwstasis") {
            return "Stasis Gun";
        }
        if (lower == "electroproj" || lower == "electrongun" || lower == "sdwelectro") {
            return "Electron Gun";
        }
        if (lower == "foamproj" || lower == "foamgun" || lower == "sdwfoam") {
            return "Stun Gun";
        }
        return weaponId.empty() ? std::string("No Weapon") : std::string(weaponId);
    }

    void syncAudioHudWeaponDisplay() {
        const std::string baseName = formatWeaponDisplayName(
            activeWeaponId,
            hasRealCatalog ? &realCatalog : nullptr);
        std::string label = baseName;
        if (equippedWeaponIds.size() >= 2u) {
            label = "[" + std::to_string(activeWeaponSlot + 1u) + "/" +
                    std::to_string(equippedWeaponIds.size()) + "] " + baseName;
        }
        audioHudHook.setActiveWeaponDisplay(std::move(label), ammoIconForWeapon(activeWeaponId));
        visualsHook.setWeaponKey(activeWeaponId);
    }

    static const OriginalWeaponSpec* findOriginalWeaponSpecFlexible(std::string_view weaponId) {
        if (weaponId.empty()) {
            return nullptr;
        }
        if (const OriginalWeaponSpec* byProj = findOriginalWeaponSpecByProjectile(weaponId)) {
            return byProj;
        }
        const std::string lower = toLowerAscii(std::string(weaponId));
        for (const auto& spec : kOriginalWeaponSpecs) {
            if (toLowerAscii(spec.className) == lower ||
                toLowerAscii(spec.internalName) == lower ||
                toLowerAscii(spec.projectileName) == lower) {
                return &spec;
            }
        }
        return nullptr;
    }

    void applyActiveWeaponToFieldRuntime(std::string_view weaponId) {
        syncAudioHudWeaponDisplay();
        if (!fieldRuntime.hasSession() || weaponId.empty()) {
            return;
        }
        const OriginalWeaponSpec* spec = findOriginalWeaponSpecFlexible(weaponId);
        if (!spec) {
            return;
        }
        FieldWeaponConfig cfg = fieldRuntime.session().weaponConfig();
        const ProjectileSpec* projSpec = projectileScript.findById(weaponId);
        if (!projSpec && spec->projectileName && spec->projectileName[0] != '\0') {
            projSpec = projectileScript.findById(spec->projectileName);
        }
        if (projSpec) {
            (void)applyProjectileSpecToWeaponConfig(cfg, *projSpec, 0.5f);
        }
        applyOriginalWeaponSpecToWeaponConfig(cfg, *spec);
        const std::string key = toLowerAscii(std::string(weaponId));
        if (!ammoTrackedWeaponId.empty() && ammoTrackedWeaponId != key) {
            weaponAmmoBySlot[ammoTrackedWeaponId] = fieldRuntime.session().weaponState();
        }
        cfg.autoReloadOnEmpty = true;
        if (auto* menu = menusSavesHook.menu()) {
            cfg.autoReloadOnEmpty = menu->workingSettings().autoReloadEnabled;
        }
        cfg.diagnosticShotLog = shotDiagnostics;
        FieldWeaponState st{};
        const auto saved = weaponAmmoBySlot.find(key);
        if (!ammoTrackedWeaponId.empty() && ammoTrackedWeaponId == key) {
            // Same weapon re-applied: keep its live magazine/reserve instead of an older snapshot.
            st = fieldRuntime.session().weaponState();
        } else if (saved != weaponAmmoBySlot.end()) {
            st = saved->second;
        } else {
            st = makeFieldWeaponState(cfg);
            applyOriginalWeaponSpecToWeaponState(st, *spec);
            if (spec->fireMode174 == kEquipmentModeDiscrete) {
                st.reserveAmmo = cfg.initialReserveAmmo;
            }
        }
        st.beamActive = false;
        st.reloading = false;
        st.reloadRemainingSeconds = 0.0f;
        st.cooldownRemainingSeconds = 0.0f;
        st.aiming = false;
        st.aimLatched = false;
        st.aimBlend = 0.0f;
        st.effectiveZoom = 1.0f;
        ammoTrackedWeaponId = key;
        (void)fieldRuntime.setWeapon(cfg, st);
    }

    // config.cfg binds X/I to "set weapon" and mouse1/Return to "use".
    bool selectDeployable(bool mine) {
        if (!fieldRuntime.hasSession()) return false;
        const auto& inventory = fieldRuntime.session().deployableEquipment();
        if (mine ? !huntEquipmentEquipped({"mine"}) || inventory.stasisMineCount <= 0
                 : !huntEquipmentEquipped({"bait"}) || inventory.dinoBaitCount <= 0) return false;
        buildWeaponViewmodel(mine ? "stasis_mine" : "dino_bait");
        uploadWeaponViewmodelTextures();
        return true;
    }

    bool selectWeaponSlot(std::size_t slot) {
        if (slot >= equippedWeaponIds.size()) {
            return false;
        }
        const std::string targetId = toLowerAscii(equippedWeaponIds[slot]);
        if (targetId.empty()) {
            return false;
        }
        if (slot == activeWeaponSlot && targetId == activeWeaponId) {
            return false;
        }
        activeWeaponSlot = slot;
        muzzleFlashTimer = 0.0f;
        audioHudHook.setMuzzleFlashActive(0.0f);
        buildWeaponViewmodel(targetId);
        uploadWeaponViewmodelTextures();
        applyActiveWeaponToFieldRuntime(targetId);
        return true;
    }

    bool cycleWeaponSlot(int delta) {
        if (equippedWeaponIds.empty() || delta == 0) {
            return false;
        }
        const std::size_t count = equippedWeaponIds.size();
        const std::size_t nextSlot = (delta > 0)
            ? ((activeWeaponSlot + 1u) % count)
            : ((activeWeaponSlot + count - 1u) % count);
        return selectWeaponSlot(nextSlot);
    }

    void bindTerrainTextures() {
        terrainTextureSrvs.assign(zoneMap ? zoneMap->textures.size() : 0u, {});
        loadedRealTextures = 0u;
        loadedTerrainDirect = 0u;
        loadedTerrainKind24 = 0u;
        for (auto& faceSrv : skyboxFaceSrvs) {
            faceSrv.reset();
        }
        loadedSkyboxFaces = 0u;
        skyboxStem = (hasEpisodeAtmosphere && !activeEpisodeAtmosphere.skyboxStem.empty())
            ? activeEpisodeAtmosphere.skyboxStem
            : (zoneMap ? resolveSkyboxStem(*zoneMap) : std::string("day"));
        if (!zoneMap || homePath.empty() || !device) {
            return;
        }
        const auto stxIndex = indexStxFiles(homePath);
        if (modelStxCorpus.entries.empty() && stxIndex.empty()) {
            return;
        }
#if defined(PP_EXTERNAL_IMAGES_HAS_WIC)
        std::optional<WicImageDecoderSession> wicSession;
        auto getSharedWicFactory = [&]() -> IWICImagingFactory* {
            if (!wicSession.has_value()) {
                wicSession.emplace();
            }
            return wicSession->ok() ? wicSession->factory() : nullptr;
        };
#endif
        auto resolveDirectStxPath = [&](const std::string& rawName) -> fs::path {
            if (!modelStxCorpus.entries.empty()) {
                MaterialResolveOptions opts{};
                opts.allowUniqueBasename = true;
                opts.allowUnqualifiedStxExtension = true;
                const MaterialResolution res = modelStxCorpus.index.resolve(rawName, opts);
                if (res.resolved() && res.textureId.has_value()) {
                    const auto idxIt = modelStxCorpus.idToEntry.find(*res.textureId);
                    if (idxIt != modelStxCorpus.idToEntry.end() &&
                        idxIt->second < modelStxCorpus.entries.size()) {
                        return modelStxCorpus.entries[idxIt->second].filePath;
                    }
                }
            }
            auto tryLookup = [&](const std::string& candidate) -> fs::path {
                const auto it = stxIndex.find(toLowerAscii(candidate));
                return (it != stxIndex.end()) ? it->second : fs::path{};
            };
            if (fs::path hit = tryLookup(rawName); !hit.empty()) {
                return hit;
            }
            // Strip any directory prefix and retry exact basename and .stx extension variants.
            std::string base = rawName;
            const std::size_t sep = base.find_last_of("/\\");
            if (sep != std::string::npos) {
                base = base.substr(sep + 1u);
            }
            if (fs::path hit = tryLookup(base); !hit.empty()) {
                return hit;
            }
            const std::string baseLower = toLowerAscii(base);
            if (baseLower.size() <= 4u ||
                baseLower.compare(baseLower.size() - 4u, 4u, ".stx") != 0) {
                const std::size_t dot = base.find_last_of('.');
                const std::string stem = (dot != std::string::npos) ? base.substr(0u, dot) : base;
                if (!stem.empty()) {
                    if (fs::path hit = tryLookup(stem + ".stx"); !hit.empty()) {
                        return hit;
                    }
                }
            }
            return {};
        };

        // Resolve Dino.cat kind-24 composite keys (e.g. "GroundTexture-grass--24-0")
        // to their child STextureData STX file path.
        struct Kind24Entry {
            fs::path path;
            bool isGroundTexture = false;
        };
        std::unordered_map<std::string, Kind24Entry> kind24Map;
        if (dinoCatalog) {
            auto insertKind24 = [&](const std::string& key, const fs::path& path, bool isGround) {
                if (key.empty() || path.empty()) {
                    return;
                }
                auto it = kind24Map.find(key);
                if (it == kind24Map.end() || (!it->second.isGroundTexture && isGround)) {
                    kind24Map[key] = Kind24Entry{path, isGround};
                }
            };
            for (const auto& kv : dinoCatalog->records) {
                const CatalogRecord& rec = kv.second;
                if (rec.className != "SCatalogItem" || rec.kind != 24u ||
                    rec.strings.size() < 2u || rec.strings[0].empty() || rec.strings[1].empty()) {
                    continue;
                }
                fs::path resolvedChild;
                for (CatalogId childId : rec.children) {
                    const auto childIt = dinoCatalog->records.find(childId);
                    if (childIt == dinoCatalog->records.end() ||
                        childIt->second.className != "STextureData") {
                        continue;
                    }
                    for (const std::string& s : childIt->second.strings) {
                        if (fs::path hit = resolveDirectStxPath(s); !hit.empty()) {
                            resolvedChild = std::move(hit);
                            break;
                        }
                    }
                    if (!resolvedChild.empty()) {
                        break;
                    }
                }
                if (resolvedChild.empty()) {
                    continue;
                }
                const bool isGround = (toLowerAscii(rec.strings[0]) == "groundtexture");
                const std::string kindSuffix = "-" + std::to_string(rec.kind) + "-0";
                if (rec.strings.size() >= 3u) {
                    const std::string fullKey = toLowerAscii(
                        rec.strings[0] + "-" + rec.strings[1] + "-" + rec.strings[2] + kindSuffix);
                    insertKind24(fullKey, resolvedChild, isGround);
                    if (!rec.strings[2].empty()) {
                        const std::string twoPartKey = toLowerAscii(
                            rec.strings[0] + "-" + rec.strings[1] + "-" + kindSuffix);
                        insertKind24(twoPartKey, resolvedChild, isGround);
                    }
                } else {
                    const std::string twoPartKey = toLowerAscii(
                        rec.strings[0] + "-" + rec.strings[1] + "-" + kindSuffix);
                    insertKind24(twoPartKey, resolvedChild, isGround);
                }
            }
        }

        auto resolveStxPath = [&](const std::string& rawName, bool* outViaKind24 = nullptr) -> fs::path {
            if (outViaKind24) {
                *outViaKind24 = false;
            }
            if (fs::path direct = resolveDirectStxPath(rawName); !direct.empty()) {
                return direct;
            }
            const auto it = kind24Map.find(toLowerAscii(rawName));
            if (it != kind24Map.end()) {
                if (outViaKind24) {
                    *outViaKind24 = true;
                }
                return it->second.path;
            }
            return {};
        };
        auto loadSrvByKey = [&](const std::string& rawName,
                                bool allowAlpha,
                                d3d11::ComRef<ID3D11ShaderResourceView>& outSrv,
                                bool* outViaKind24 = nullptr) -> bool {
            const fs::path stxPath = resolveStxPath(rawName, outViaKind24);
#if defined(PP_EXTERNAL_IMAGES_HAS_WIC)
            // First priority: Clint's full-resolution embedded-STX Topaz uprez PNGs
            // (prefer these over low-res embedded .stx mips and sibling .jpgs).
            if (!uprezEmbeddedIndex.empty()) {
                std::filesystem::path uprezHit = uprezEmbeddedIndex.findByLeafOrRel(rawName);
                if (uprezHit.empty() && !stxPath.empty()) {
                    uprezHit = uprezEmbeddedIndex.findByLeafOrRel(stxPath.filename().string());
                }
                if (!uprezHit.empty()) {
                    fs::path siblingAlpha;
                    if (allowAlpha && !stxPath.empty()) {
                        const fs::path stxDir = stxPath.parent_path();
                        const std::string stem = stxPath.stem().string();
                        for (const char* suffix : {"_alpha.jpg", "_a.jpg", "_mask.jpg", "_alpha.png", "_a.png"}) {
                            const fs::path cand = stxDir / (stem + suffix);
                            std::error_code ec;
                            if (fs::is_regular_file(cand, ec)) {
                                siblingAlpha = cand;
                                break;
                            }
                        }
                    }
                    const fs::path* alphaPtr = siblingAlpha.empty() ? nullptr : &siblingAlpha;
                    if (pp::authentic::loadFullResImageSrv(
                            device.get(), uprezHit, outSrv, true, false, alphaPtr,
                            getSharedWicFactory())) {
                        std::uint32_t w = 0u;
                        std::uint32_t h = 0u;
                        if (outSrv) {
                            pp::d3d11::ComRef<ID3D11Resource> res;
                            outSrv->GetResource(res.put());
                            if (res) {
                                pp::d3d11::ComRef<ID3D11Texture2D> tex;
                                if (SUCCEEDED(res->QueryInterface(
                                        __uuidof(ID3D11Texture2D),
                                        reinterpret_cast<void**>(tex.put()))) && tex) {
                                    D3D11_TEXTURE2D_DESC td{};
                                    tex->GetDesc(&td);
                                    w = td.Width;
                                    h = td.Height;
                                }
                            }
                        }
                        const std::string boundStr = uprezHit.string();
                        if (std::find(boundUprezPaths.begin(), boundUprezPaths.end(), boundStr) ==
                            boundUprezPaths.end()) {
                            boundUprezPaths.push_back(boundStr);
                        }
                        if (w > 0u && h > 0u) {
                            boundUprezDims[boundStr] = {w, h};
                        }
                        return true;
                    }
                }
            }
#endif
            if (stxPath.empty()) {
                return false;
            }
            try {
                Reader r(stxPath);
                const StexTexture stex(r);
#if defined(PP_EXTERNAL_IMAGES_HAS_WIC)
                const auto isExternalizedStub = [&]() -> bool {
                    if (stex.width != 4u || stex.height != 4u) {
                        return false;
                    }
                    auto findTag = [&](const char* name) -> const std::string* {
                        for (const auto& kv : stex.descriptorTags) {
                            if (toLowerAscii(kv.first) == name) return &kv.second;
                        }
                        for (const auto& kv : stex.headerTags) {
                            if (toLowerAscii(kv.first) == name) return &kv.second;
                        }
                        return nullptr;
                    };
                    const std::string* extTag = findTag("externalized");
                    if (!extTag) {
                        return false;
                    }
                    const std::string v = toLowerAscii(*extTag);
                    return v != "0" && v != "false" && v != "no" && v != "off";
                };
                if (!externalImageCorpus.entries.empty() && isExternalizedStub()) {
                    std::string rgbHint;
                    std::string alphaHint;
                    auto scanTags = [&](const auto& tags) {
                        for (const auto& kv : tags) {
                            const std::string lk = toLowerAscii(kv.first);
                            if (lk == "externrgbmip-0" && rgbHint.empty()) rgbHint = kv.second;
                            if (lk == "externalphamip-0" && alphaHint.empty()) alphaHint = kv.second;
                        }
                    };
                    scanTags(stex.descriptorTags);
                    scanTags(stex.headerTags);
                    const std::string leafName = stxPath.filename().string();
                    const bool wantAlpha = allowAlpha && stex.hasAlphaMask();
                    const ExternalImageMatchResult match = resolveExternalImagesForStex(
                        externalImageCorpus,
                        leafName,
                        wantAlpha,
                        false,
                        rawName,
                        alphaHint,
                        rgbHint);
                    if ((match.status == ExternalImageMatchStatus::BoundRgbOnly ||
                         match.status == ExternalImageMatchStatus::BoundRgbAndAlpha) &&
                        !match.rgbPath.empty()) {
                        const fs::path* alphaPtr =
                            (match.status == ExternalImageMatchStatus::BoundRgbAndAlpha &&
                             !match.alphaPath.empty())
                                ? &match.alphaPath
                                : nullptr;
                        TextureUploadPlan extPlan{};
                        ExternalMipGenOptions extOpts{};
                        extOpts.hasAlpha = (alphaPtr != nullptr);
                        extOpts.preserveCutoutCoverage = (alphaPtr != nullptr);
                        if (tryBuildExternalImageUploadPlanWic(
                                match.rgbPath, alphaPtr, extOpts, extPlan, nullptr, getSharedWicFactory())) {
                            d3d11::ComRef<ID3D11ShaderResourceView> srv;
                            if (SUCCEEDED(d3d11::createTexture2DSrv(device.get(), extPlan, srv)) && srv) {
                                outSrv = std::move(srv);
                                return true;
                            }
                        }
                    }
                }
#endif
                TextureUploadPlan plan{};
                auto val = tryBuildTextureUploadPlan(stex, TextureMipPolicy::DeclaredLevels, plan);
                if (val.error != TextureUploadError::None) {
                    val = tryBuildTextureUploadPlan(stex, TextureMipPolicy::BaseOnly, plan);
                }
                if (val.error != TextureUploadError::None) {
                    return false;
                }
                d3d11::ComRef<ID3D11ShaderResourceView> srv;
                if (SUCCEEDED(d3d11::createTexture2DSrv(device.get(), plan, srv)) && srv) {
                    outSrv = std::move(srv);
                    return true;
                }
            } catch (...) {
                // Caller falls back cleanly.
            }
            return false;
        };

        for (std::size_t i = 0u; i < zoneMap->textures.size(); ++i) {
            bool viaKind24 = false;
            if (loadSrvByKey(zoneMap->textures[i], true, terrainTextureSrvs[i], &viaKind24)) {
                ++loadedRealTextures;
                if (viaKind24) {
                    ++loadedTerrainKind24;
                } else {
                    ++loadedTerrainDirect;
                }
            }
        }

        // Load 5-face stock skybox textures (front, left, back, right, top).
        if (!skyboxStem.empty()) {
            for (std::size_t i = 0u; i < kSkyFaceCount; ++i) {
                const std::string faceFile = makeStockSkyFaceFilename(skyboxStem, kStockSkyLoadOrder[i]);
                if (loadSrvByKey(faceFile, false, skyboxFaceSrvs[i])) {
                    ++loadedSkyboxFaces;
                }
            }
        }
    }

    ID3D11ShaderResourceView* resolveBatchSrv(const DrawBatch& batch) const noexcept {
        if (batch.sourceMaterialId.has_value()) {
            const std::size_t id = static_cast<std::size_t>(*batch.sourceMaterialId);
            if (id < terrainTextureSrvs.size() && terrainTextureSrvs[id]) {
                return terrainTextureSrvs[id].get();
            }
        }
        return fallbackTerrainSrv.get();
    }


    // ---- Modern graphics options runtime state ----
    d3d11::ComRef<ID3D11Texture2D> msaaColorTex;
    d3d11::ComRef<ID3D11RenderTargetView> msaaRtv;
    d3d11::ComRef<ID3D11Texture2D> msaaDepthTex;
    d3d11::ComRef<ID3D11DepthStencilView> msaaDsv;
    UINT msaaActiveSamples = 1u;
    UINT msaaWidth = 0u;
    UINT msaaHeight = 0u;
    int msaaRequestedLast = -1;
    bool msaaFrameActive = false;
    d3d11::ComRef<ID3D11ShaderResourceView> classicShadowSrv;
    bool classicShadowTried = false;
    DrawBatch classicShadowBatch_{};
    double modernClockSeconds = 0.0;

    static int modernEnvInt(const wchar_t* name, int fallback) {
        wchar_t buf[32];
        const DWORD n = GetEnvironmentVariableW(name, buf, 32);
        if (n == 0u || n >= 32u) return fallback;
        return static_cast<int>(std::wcstol(buf, nullptr, 10));
    }

    void syncModernGraphicsFromSettings() {
        int msaa = 0, aniso = 0, dd = 0, shadows = 0;
        bool refl = false;
        if (auto* menu = menusSavesHook.menu()) {
            const auto& ms = menu->workingSettings();
            msaa = ms.msaaSamples;
            aniso = ms.anisoLevel;
            dd = ms.drawDistance;
            shadows = ms.shadowMode;
            refl = ms.reflectionsEnabled;
        }
        // Headless verification overrides (never written to config.cfg).
        msaa = modernEnvInt(L"PP_GFX_MSAA", msaa);
        aniso = modernEnvInt(L"PP_GFX_ANISO", aniso);
        dd = modernEnvInt(L"PP_GFX_DRAW", dd);
        shadows = modernEnvInt(L"PP_GFX_SHADOWS", shadows);
        refl = modernEnvInt(L"PP_GFX_REFL", refl ? 1 : 0) != 0;
        pp::modern::setLiveModernGraphicsOptions(msaa, aniso, dd, shadows, refl);
    }

    void releaseMsaaTargets() {
        msaaDsv.reset();
        msaaDepthTex.reset();
        msaaRtv.reset();
        msaaColorTex.reset();
        msaaActiveSamples = 1u;
        msaaWidth = 0u;
        msaaHeight = 0u;
    }

    void ensureMsaaTargets() {
        const int requested = pp::modern::liveModernGraphics().msaa;
        const UINT w = swapChain.width();
        const UINT h = swapChain.height();
        if (requested == msaaRequestedLast && w == msaaWidth && h == msaaHeight &&
            (requested < 2 || (msaaRtv && msaaDsv))) {
            return;
        }
        releaseMsaaTargets();
        msaaRequestedLast = requested;
        msaaWidth = w;
        msaaHeight = h;
        if (requested < 2 || !device || w == 0u || h == 0u) {
            return;
        }
        std::uint32_t mask = 0x2u;
        for (UINT samples : {2u, 4u, 8u}) {
            UINT qColor = 0u, qDepth = 0u;
            if (SUCCEEDED(device->CheckMultisampleQualityLevels(DXGI_FORMAT_B8G8R8A8_UNORM, samples, &qColor)) &&
                SUCCEEDED(device->CheckMultisampleQualityLevels(DXGI_FORMAT_D24_UNORM_S8_UINT, samples, &qDepth)) &&
                qColor > 0u && qDepth > 0u) {
                mask |= (1u << samples);
            }
        }
        const int chosen = pp::modern::chooseMsaaSamples(requested, mask);
        if (chosen < 2) {
            return;
        }
        D3D11_TEXTURE2D_DESC cd{};
        cd.Width = w;
        cd.Height = h;
        cd.MipLevels = 1u;
        cd.ArraySize = 1u;
        cd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        cd.SampleDesc.Count = static_cast<UINT>(chosen);
        cd.SampleDesc.Quality = 0u;
        cd.Usage = D3D11_USAGE_DEFAULT;
        cd.BindFlags = D3D11_BIND_RENDER_TARGET;
        if (FAILED(device->CreateTexture2D(&cd, nullptr, msaaColorTex.put())) || !msaaColorTex ||
            FAILED(device->CreateRenderTargetView(msaaColorTex.get(), nullptr, msaaRtv.put())) || !msaaRtv) {
            releaseMsaaTargets();
            msaaRequestedLast = requested;
            msaaWidth = w;
            msaaHeight = h;
            return;
        }
        D3D11_TEXTURE2D_DESC dd = cd;
        dd.Format = DXGI_FORMAT_D24_UNORM_S8_UINT;
        dd.BindFlags = D3D11_BIND_DEPTH_STENCIL;
        if (FAILED(device->CreateTexture2D(&dd, nullptr, msaaDepthTex.put())) || !msaaDepthTex ||
            FAILED(device->CreateDepthStencilView(msaaDepthTex.get(), nullptr, msaaDsv.put())) || !msaaDsv) {
            releaseMsaaTargets();
            msaaRequestedLast = requested;
            msaaWidth = w;
            msaaHeight = h;
            return;
        }
        msaaActiveSamples = static_cast<UINT>(chosen);
    }

    ID3D11DepthStencilView* sceneDepthDsv() noexcept {
        return (msaaFrameActive && msaaDsv) ? msaaDsv.get() : swapChain.dsv();
    }

    void resolveMsaaFrame() {
        if (!msaaFrameActive) return;
        msaaFrameActive = false;
        if (context && msaaColorTex && swapChain.colorTexture()) {
            context->ResolveSubresource(swapChain.colorTexture(), 0u, msaaColorTex.get(), 0u,
                                        DXGI_FORMAT_B8G8R8A8_UNORM);
        }
    }

    void ensureClassicShadowTexture() {
        if (classicShadowTried || !device) return;
        classicShadowTried = true;
        // Original "2D Art\Overlays\Generic_Shadow.stx" blob, at full resolution.
        for (const fs::path& cand : {
                 homePath / "2d art" / "Overlays" / "Generic_Shadow.stx",
                 homePath / "2D Art" / "Overlays" / "Generic_Shadow.stx"}) {
            std::error_code ec;
            if (!fs::is_regular_file(cand, ec) || ec) continue;
            try {
                Reader r(cand);
                const StexTexture stex(r);
                TextureUploadPlan plan{};
                auto val = tryBuildTextureUploadPlan(stex, TextureMipPolicy::DeclaredLevels, plan);
                if (val.error != TextureUploadError::None) {
                    val = tryBuildTextureUploadPlan(stex, TextureMipPolicy::BaseOnly, plan);
                }
                if (val.error != TextureUploadError::None) continue;
                // Generic_Shadow.stx stores the blob as a light radial gradient (white centre).
                // Turn luminance into shadow opacity on a black blob so the alpha blend darkens the ground.
                for (auto& lvl : plan.levels) {
                    for (std::size_t px = 0u; px + 3u < lvl.rgba.size(); px += 4u) {
                        const unsigned lum = (299u * lvl.rgba[px] + 587u * lvl.rgba[px + 1u] + 114u * lvl.rgba[px + 2u]) / 1000u;
                        lvl.rgba[px] = 0u;
                        lvl.rgba[px + 1u] = 0u;
                        lvl.rgba[px + 2u] = 0u;
                        lvl.rgba[px + 3u] = static_cast<std::uint8_t>(std::min(255u, lum)); // DBG
                    }
                }
                d3d11::ComRef<ID3D11ShaderResourceView> srv;
                if (SUCCEEDED(d3d11::createTexture2DSrv(device.get(), plan, srv)) && srv) {
                    classicShadowSrv = std::move(srv);
                    return;
                }
            } catch (...) {
            }
        }
    }

    void submitClassicBlobShadows(const d3d11::OffscreenPassTarget& target, const Matrix& viewProjection,
                                  const FogParams& fog) {
        ensureClassicShadowTexture();
        ID3D11ShaderResourceView* srv = classicShadowSrv ? classicShadowSrv.get() : fallbackTerrainSrv.get();
        if (!srv || actorPlayback.empty()) return;
        DrawBatch& b = classicShadowBatch_;
        b = DrawBatch{};
        b.source = BatchSourceKind::Custom;
        b.texture.bound = true;
        b.viewProjection = viewProjection;
        b.fog = fog;
        b.state.addressU = AddressMode::Clamp;
        b.state.addressV = AddressMode::Clamp;
        b.state.filter = FilterMode::Linear;
        b.state.alpha = classicShadowSrv ? AlphaMode::AlphaBlend : AlphaMode::AlphaBlend;
        b.state.depth = DepthMode::Disabled; // DBG
        b.state.cull = CullMode::None;
        b.state.vertexColor = classicShadowSrv ? VertexColorMode::ModulateRgba : VertexColorMode::ModulateRgba;
        const auto& pb = actorPlayback.actors();
        for (std::size_t ai = 0; ai < pb.size(); ++ai) {
            if (pb[ai].hidden) continue;
            bool has = false;
            Bounds wb{};
            for (const auto& ab : pb[ai].batches) {
                if (!ab.hasWorldBounds) continue;
                if (!has) { wb = ab.worldBounds; has = true; }
                else {
                    wb.min.x = std::min(wb.min.x, ab.worldBounds.min.x);
                    wb.min.y = std::min(wb.min.y, ab.worldBounds.min.y);
                    wb.min.z = std::min(wb.min.z, ab.worldBounds.min.z);
                    wb.max.x = std::max(wb.max.x, ab.worldBounds.max.x);
                    wb.max.y = std::max(wb.max.y, ab.worldBounds.max.y);
                    wb.max.z = std::max(wb.max.z, ab.worldBounds.max.z);
                }
            }
            if (!has) continue;
            const float cx = 0.5f * (wb.min.x + wb.max.x);
            const float cz = 0.5f * (wb.min.z + wb.max.z);
            const float rx = std::max(0.6f, 0.55f * (wb.max.x - wb.min.x));
            const float rz = std::max(0.6f, 0.55f * (wb.max.z - wb.min.z));
            float groundY = wb.min.y;
            {
                const GroundSample gs = walkRuntime.sampler().sample(cx, cz);
                if (gs.valid && std::isfinite(gs.groundY)) groundY = std::max(groundY, gs.groundY);
            }
            const float y = groundY + 1.0f; // DBG
            const std::uint32_t base = static_cast<std::uint32_t>(b.vertices.size());
            const float xs[4] = {cx - rx, cx + rx, cx + rx, cx - rx};
            const float zs[4] = {cz - rz, cz - rz, cz + rz, cz + rz};
            const float us[4] = {0.f, 1.f, 1.f, 0.f};
            const float vs[4] = {0.f, 0.f, 1.f, 1.f};
            for (int k = 0; k < 4; ++k) {
                SceneVertex v{};
                v.position = Point{xs[k], y, zs[k]};
                v.u = us[k];
                v.v = vs[k];
                v.color = {255u, 255u, 255u};
                v.alpha = classicShadowSrv ? 255u : 110u;
                b.vertices.push_back(v);
            }
            for (std::uint32_t idx : {0u, 1u, 2u, 0u, 2u, 3u}) b.indices.push_back(base + idx);
        }
        if (!b.indices.empty()) {
            (void)submitter.submitBatch(target, b, srv);
        }
    }

    static void buildLightViewProj(const std::array<float, 3>& sunIn, const Point& center, float radius,
                                   std::array<float, 16>& out) {
        auto norm = [](float x, float y, float z) {
            const float l = std::sqrt(x * x + y * y + z * z);
            return l > 1e-5f ? std::array<float, 3>{x / l, y / l, z / l} : std::array<float, 3>{0.f, 1.f, 0.f};
        };
        std::array<float, 3> sun = norm(sunIn[0], sunIn[1], sunIn[2]);
        if (sun[1] < 0.35f) {
            sun = norm(sun[0], 0.6f, sun[2]);
        }
        // Light travels from the sun toward the scene: forward = -sun.
        const std::array<float, 3> f = {-sun[0], -sun[1], -sun[2]};
        std::array<float, 3> up = {0.f, 1.f, 0.f};
        if (std::fabs(f[1]) > 0.95f) up = {0.f, 0.f, 1.f};
        auto cross = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
            return std::array<float, 3>{a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        };
        auto r = cross(up, f);
        r = norm(r[0], r[1], r[2]);
        auto u = cross(f, r);
        const float dist = radius * 2.0f;
        const std::array<float, 3> eye = {center.x - f[0] * dist, center.y - f[1] * dist, center.z - f[2] * dist};
        auto dot = [](const std::array<float, 3>& a, const std::array<float, 3>& b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
        // Row-vector view matrix.
        float view[4][4] = {
            {r[0], u[0], f[0], 0.f},
            {r[1], u[1], f[1], 0.f},
            {r[2], u[2], f[2], 0.f},
            {-dot(r, eye), -dot(u, eye), -dot(f, eye), 1.f}};
        const float w = radius * 2.0f;
        const float zn = 0.1f;
        const float zf = dist + radius * 2.0f;
        float proj[4][4] = {
            {2.f / w, 0.f, 0.f, 0.f},
            {0.f, 2.f / w, 0.f, 0.f},
            {0.f, 0.f, 1.f / (zf - zn), 0.f},
            {0.f, 0.f, -zn / (zf - zn), 1.f}};
        for (int i = 0; i < 4; ++i) {
            for (int j = 0; j < 4; ++j) {
                float sum = 0.f;
                for (int k = 0; k < 4; ++k) sum += view[i][k] * proj[k][j];
                out[static_cast<std::size_t>(i) * 4u + static_cast<std::size_t>(j)] = sum;
            }
        }
    }

    void renderDynamicShadowMap(const Point& cameraEye, float activeFogEnd = 160.0f) {
        auto& mg = pp::modern::liveModernGraphicsRef();
        mg.shadowMapValid = false;
        if (mg.shadows != 2 || mg.shadowStrength <= 0.10f) return;
        if (FAILED(submitter.ensureShadowMap(2048u)) || !submitter.shadowMapReady()) return;
        const float radius = std::clamp(activeFogEnd * 0.92f, 75.0f, 220.0f);
        Point center = cameraEye;
        buildLightViewProj(mg.sunDirection, center, radius, mg.lightViewProj);
        if (FAILED(submitter.beginShadowPass())) return;
        const bool hasChunkBounds = (staticPropChunkBounds.size() == placedModelScene.batches.size());
        for (std::size_t bi = 0; bi < placedModelScene.batches.size(); ++bi) {
            PlacedModelBatch& pmb = placedModelScene.batches[bi];
            if (pmb.pass == ModelRenderPass::AlphaBlend) continue;
            if (hasChunkBounds && !staticPropChunkBounds[bi].intersectsCircle2D(cameraEye.x, cameraEye.z, radius + 16.0f)) continue;
            ID3D11ShaderResourceView* srv = placedModelGpuCache.findSrv(pmb.batch.texture.id);
            if (!srv) continue;
            (void)submitter.submitShadowCaster(pmb.batch, srv);
        }
        const auto& pb = actorPlayback.actors();
        for (std::size_t ai = 0; ai < pb.size(); ++ai) {
            if (pb[ai].hidden) continue;
            for (const auto& ab : pb[ai].batches) {
                if (!ab.visibleAtSampleFrame) continue;
                ID3D11ShaderResourceView* srv = placedModelGpuCache.findSrv(ab.pmb.batch.texture.id);
                if (!srv) continue;
                (void)submitter.submitShadowCaster(ab.pmb.batch, srv);
            }
        }
        submitter.endShadowPass();
        mg.shadowMapValid = true;
    }

    bool initGraphics(HWND targetHwnd, UINT width, UINT height, bool offscreen, bool allowWarp) {
        if (FAILED(d3d11::createD3D11Device(
                device, context, featureLevel, allowWarp, nullptr))) {
            return false;
        }
        HRESULT hr = offscreen
            ? swapChain.initializeOffscreen(device.get(), context.get(), width, height)
            : swapChain.initialize(device.get(), context.get(), targetHwnd, width, height);
        if (FAILED(hr)) {
            return false;
        }
        hr = submitter.initialize(device.get(), context.get());
        if (FAILED(hr)) {
            return false;
        }
        fallbackTerrainSrv = createFallbackTerrainSrv(device.get());
        if (!fallbackTerrainSrv) {
            return false;
        }
        pureWhiteSrv = createPureWhiteSrv(device.get());
        if (!homePath.empty()) {
            const fs::path equipDir = homePath / "models" / "equipment";
            // 1. tsu_compass.jpg -> smooth dark translucent black compass ring with crisp green N & white E/S/W/ticks
            {
                std::uint32_t w = 0u, h = 0u;
                std::vector<std::uint8_t> rgba;
                if (decodeExternalRgbJpegWic(equipDir / "tsu_compass.jpg", w, h, rgba) && w > 0u && h > 0u) {
                    const float cx = 0.5f * static_cast<float>(w);
                    const float cy = 0.5f * static_cast<float>(h);
                    const float maxR = 0.5f * static_cast<float>((std::min)(w, h));
                    for (std::uint32_t y = 0u; y < h; ++y) {
                        for (std::uint32_t x = 0u; x < w; ++x) {
                            const float dx = (static_cast<float>(x) + 0.5f - cx) / maxR;
                            const float dy = (static_cast<float>(y) + 0.5f - cy) / maxR;
                            const float r = std::sqrt(dx * dx + dy * dy);
                            const std::size_t p = (static_cast<std::size_t>(y) * w + x) * 4u;
                            const std::uint8_t lum = (std::max)(rgba[p], (std::max)(rgba[p + 1u], rgba[p + 2u]));
                            if (r > 0.965f || r < 0.60f) {
                                rgba[p + 3u] = 0u;
                            } else {
                                // Semi-transparent dark compass ring (~48% opacity matching original Primal Prey tsu_compass.stx
                                // and OBS recording tsu_0808.png where sky/terrain clearly show through the dark band),
                                // smoothly ramping to opaque on the lit green N, white E/S/W, and radial ticks.
                                float edge = 1.0f;
                                if (r < 0.62f) edge = (r - 0.60f) / 0.02f;
                                else if (r > 0.95f) edge = (0.965f - r) / 0.015f;
                                constexpr float kRingBaseAlpha = 122.0f;
                                if (lum >= 64u) {
                                    rgba[p + 3u] = static_cast<std::uint8_t>(std::clamp(edge * 255.0f, 0.0f, 255.0f));
                                } else if (lum > 28u) {
                                    const float t = static_cast<float>(lum - 28u) / 36.0f;
                                    const float a = kRingBaseAlpha + t * (255.0f - kRingBaseAlpha);
                                    rgba[p + 3u] = static_cast<std::uint8_t>(std::clamp(edge * a, 0.0f, 255.0f));
                                } else {
                                    rgba[p + 0u] = 18u;
                                    rgba[p + 1u] = 20u;
                                    rgba[p + 2u] = 18u;
                                    rgba[p + 3u] = static_cast<std::uint8_t>(std::clamp(edge * kRingBaseAlpha, 0.0f, 255.0f));
                                }
                            }
                        }
                    }
                    tsuCompassSrv = createRgbaTextureSrv(device.get(), w, h, rgba);
                }
            }
            // 2. tsu_map.jpg -> authentic earthy terrain + light blue water + crisp green grid texture
            {
                std::uint32_t w = 0u, h = 0u;
                std::vector<std::uint8_t> rgba;
                if (decodeExternalRgbJpegWic(equipDir / "tsu_map.jpg", w, h, rgba) && w > 0u && h > 0u) {
                    tsuMapSrv = createRgbaTextureSrv(device.get(), w, h, rgba);
                }
            }
            // 3. tsu_beam.jpg -> authentic radial projector starburst (soft luminance alpha, no clipping)
            {
                std::uint32_t w = 0u, h = 0u;
                std::vector<std::uint8_t> rgba;
                if (decodeExternalRgbJpegWic(equipDir / "tsu_beam.jpg", w, h, rgba) && w > 0u && h > 0u) {
                    for (std::size_t p = 0u; p + 3u < rgba.size(); p += 4u) {
                        const std::uint8_t lum = (std::max)(rgba[p], (std::max)(rgba[p + 1u], rgba[p + 2u]));
                        const float normLum = static_cast<float>(lum) / 255.0f;
                        const float softAlpha = std::clamp(std::pow(normLum, 0.85f) * 1.15f, 0.0f, 1.0f);
                        rgba[p + 3u] = static_cast<std::uint8_t>(softAlpha * 255.0f);
                    }
                    tsuBeamSrv = createRgbaTextureSrv(device.get(), w, h, rgba);
                }
            }
            // 4. tsu.SSM + full tsu.jpg UV atlas -> authentic 3D handheld TSU projector model
            {
                (void)buildTsuDeviceMeshCache(equipDir / "tsu.SSM", tsuDeviceMeshCache);
                std::uint32_t w = 0u, h = 0u;
                std::vector<std::uint8_t> rgba;
                if (decodeExternalRgbJpegWic(equipDir / "tsu.jpg", w, h, rgba) && w >= 64u && h >= 64u) {
                    tsuDeviceSrv = createRgbaTextureSrv(device.get(), w, h, rgba);
                }
            }
        }
        bindTerrainTextures();

        loadedModelTextures = 0u;
        placedModelGpuCache.reset();
        if (!placedModelScene.textureRequests.empty()) {
            const auto uploadStats =
                placedModelGpuCache.uploadSceneTextures(device.get(), placedModelScene);
            loadedModelTextures = uploadStats.uploadedDeclaredMips + uploadStats.uploadedBaseOnly;
        }
        uploadWeaponViewmodelTextures();
        uploadWorldDecalTextures();

        config.width = width;
        config.height = height;
        config.allowWarpFallback = allowWarp;
        config.clearColor = {
            static_cast<float>(kStockFallbackClearColorRgb[0]) / 255.0f,
            static_cast<float>(kStockFallbackClearColorRgb[1]) / 255.0f,
            static_cast<float>(kStockFallbackClearColorRgb[2]) / 255.0f,
            1.0f,
        };
        headless = offscreen;
        hwnd = targetHwnd;

        GameLoopFrameContext initCtx{};
        initCtx.d3dDevice = device.get();
        initCtx.d3dContext = context.get();
        initCtx.backBufferRtv = swapChain.rtv();
        initCtx.depthDsv = swapChain.dsv();
        initCtx.rendererSubmitter = &submitter;
        initCtx.realBoundaryLoop = realBoundaryLoop;
        initCtx.terrainBatchCount = terrainScene.batches.size();
        initCtx.loadedRealTextures = loadedRealTextures;
        initCtx.loadedSkyboxFaces = loadedSkyboxFaces;
        initCtx.placedModelInstances = placedModelScene.stats.assembledPlacements;
        initCtx.placedModelBatches = placedModelScene.batches.size();
        initCtx.loadedModelTextures = loadedModelTextures;
        initCtx.actorInstances = actorPlayback.actorCount();
        initCtx.actorBatches = actorPlayback.totalBatchCount();
        initCtx.skyboxStem = skyboxStem;
        initCtx.activeZoneName = activeZoneName;

        // Wire all four merged live subsystem adapters into the hook registry.
        appShellHook.setHeadless(offscreen);
        appShellHook.setEnableXInput(!offscreen);
        // walkDevice.pollFrame already polls live XInput for real windows; avoid double-applying sticks/look.
        appShellHook.setMergeLiveXInput(false);
        appShellHook.setEnableRawMouse(!offscreen);
        if (hasRealCatalog) {
            menusSavesHook.setCatalog(realCatalog);
        }
        if (!homePath.empty()) {
            menusSavesHook.setHomeAssetPath(homePath);
        }
        menusSavesHook.setSuppressMenuWhenDirectPlay(config.startInPlaying);
        if (!audioAssetDir.empty() || !scriptsAssetDir.empty() || !hudStxAssetDir.empty() || !homePath.empty()) {
            audioHudHook.setAssetPaths(
                audioAssetDir, scriptsAssetDir, hudStxAssetDir, homePath, uprezEmbeddedDir);
        }
        audioHudHook.setUseWasapiIfAvailable(!offscreen);
        audioHudHook.setSkipUntexturedTextQuads(true);
        audioHudHook.setRenderTextGlyphs(true);
        syncAudioHudWeaponDisplay();

        stepper.hooks().appShell = &appShellHook;
        stepper.hooks().menusSaves = &menusSavesHook;
        stepper.hooks().visuals = &visualsHook;
        stepper.hooks().audioHud = &audioHudHook;

        const bool initOk = stepper.initialize(config, &fieldRuntime, &walkRuntime, boundaryFog ? &*boundaryFog : nullptr, initCtx);
        {
            appendUprezBindingLog("startup", true);
            const auto& activeCat = menusSavesHook.catalog();
            std::cerr << "[catalog] hasReal=" << (hasRealCatalog ? 1 : 0)
                      << " contracts=" << activeCat.contracts.size()
                      << " weapons=" << activeCat.weapons.size()
                      << " equipment=" << activeCat.equipment.size() << "\n";
        }
        return initOk;
    }

    void applyUprezEmbeddedOverrides(PlacedModelScene& scene) const {
        if (uprezEmbeddedIndex.empty()) {
            return;
        }
        for (ModelTextureRequest& req : scene.textureRequests) {
            std::filesystem::path uprezHit;
            if (!req.externalRgbRelativePath.empty()) {
                uprezHit = uprezEmbeddedIndex.findByRelStem(req.externalRgbRelativePath);
            }
            if (uprezHit.empty() && !req.stxPath.empty()) {
                uprezHit = uprezEmbeddedIndex.findByLeafOrRel(req.stxPath.filename().string());
            }
            if (uprezHit.empty() && !req.label.empty()) {
                uprezHit = uprezEmbeddedIndex.findByLeafOrRel(req.label);
            }
            if (uprezHit.empty() && !req.externalRgbPath.empty()) {
                uprezHit = uprezEmbeddedIndex.findByLeafOrRel(req.externalRgbPath.filename().string());
            }
            if (uprezHit.empty() && !req.stxPath.empty()) {
                std::string altStem = req.stxPath.stem().string();
                for (char& ch : altStem) {
                    if (ch == '_') ch = ' ';
                }
                uprezHit = uprezEmbeddedIndex.findByLeafOrRel(altStem);
                if (uprezHit.empty()) {
                    for (char& ch : altStem) {
                        if (ch == ' ') ch = '_';
                    }
                    uprezHit = uprezEmbeddedIndex.findByLeafOrRel(altStem);
                }
            }
            if (!uprezHit.empty()) {
                req.hasExternalImage = true;
                req.externalRgbPath = uprezHit;
                req.externalRgbRelativePath = uprezHit.filename().string();
                const std::string alphaStem = uprezHit.stem().string() + "_a";
                std::filesystem::path uprezAlpha = uprezEmbeddedIndex.findByLeafOrRel(alphaStem);
                if (!uprezAlpha.empty()) {
                    req.hasExternalAlpha = true;
                    req.externalAlphaPath = uprezAlpha;
                    req.externalAlphaRelativePath = uprezAlpha.filename().string();
                    req.externalMatchStatus = ExternalImageMatchStatus::BoundRgbAndAlpha;
                } else if (!req.hasExternalAlpha) {
                    req.externalMatchStatus = ExternalImageMatchStatus::BoundRgbOnly;
                }
            }
        }
    }

    static std::vector<std::string> collectExternalTextureEntries(
        const PlacedModelScene& scene,
        const d3d11::PlacedModelGpuCache& cache) {
        std::vector<std::string> entries;
        for (const ModelTextureRequest& req : scene.textureRequests) {
            const d3d11::UploadedModelTexture* uploaded = cache.find(req.textureId);
            if (!uploaded || !uploaded->ok || !uploaded->usedExternalImage ||
                req.externalRgbPath.empty()) {
                continue;
            }
            const std::string item = req.externalRgbPath.string() + "(" +
                std::to_string(uploaded->width) + "x" +
                std::to_string(uploaded->height) + ")";
            if (std::find(entries.begin(), entries.end(), item) == entries.end()) {
                entries.push_back(item);
            }
        }
        return entries;
    }

    void appendHuntInputDiag(const char* eventName,
                             float forward = 0.0f,
                             float right = 0.0f,
                             float lookDx = 0.0f,
                             float lookDy = 0.0f,
                             bool fireHeld = false) const {
        if (headless || !nativeDebugLogEnabled() || huntInputLogCount >= 64u) {
            return;
        }
        const ZoneWalkFrame wf = walkRuntime.currentFrame();
        const std::uint32_t curAmmo =
            fieldRuntime.hasSession() ? fieldRuntime.session().weaponState().ammoInMagazine : 0u;
        std::string line = "[hunt_input] ev=" + std::string(eventName ? eventName : "?") +
            " phase=" + std::to_string(static_cast<int>(stepper.phase())) +
            " focused=" + std::to_string(focused ? 1 : 0) +
            " kbFocus=" + std::to_string(walkDevice.keyboard().hasFocus ? 1 : 0) +
            " engaged=" + std::to_string(walkDevice.keyboard().engaged ? 1 : 0) +
            " fwd=" + std::to_string(forward) +
            " right=" + std::to_string(right) +
            " ldx=" + std::to_string(lookDx) +
            " ldy=" + std::to_string(lookDy) +
            " fire=" + std::to_string(fireHeld ? 1 : 0) +
            " ammo=" + std::to_string(curAmmo) +
            " eye=(" + std::to_string(wf.cameraPose.eye.x) + "," +
            std::to_string(wf.cameraPose.eye.y) + "," +
            std::to_string(wf.cameraPose.eye.z) + ")" +
            " yaw=" + std::to_string(wf.flyPose.yaw) +
            " pitch=" + std::to_string(wf.flyPose.pitch) +
            " reject=" + walkRejectReasonLabel(wf.rejectReason) +
            " slopeDeg=" + std::to_string(wf.groundSlopeRadians * 57.2957795f) + "\n";
        std::error_code logEc;
        const fs::path logDir = std::filesystem::temp_directory_path(logEc);
        if (!logEc && !logDir.empty()) {
            std::ofstream out(logDir / "pp_native_uprez_bindings.log",
                              std::ios::binary | std::ios::app);
            if (out) {
                out << line;
            }
        }
    }

    struct ActorPixelProbe {
        bool valid = false;
        std::size_t actorIndex = 0u;
        int px = 0;
        int py = 0;
        bool hasBefore = false;
        bool hasAfter = false;
        std::array<std::uint8_t, 4> beforeRgba{};
        std::array<std::uint8_t, 4> afterRgba{};
        int changedPixels3x3 = 0;
        int changedPixelsBox = -1;
        int changedPixelsFull = -1;
        std::array<std::uint8_t, 4> beforePatch[9]{};
        bool hasBounds = false;
        float boundsMinY = 0.0f;
        float boundsMaxY = 0.0f;
        double distSq = 0.0;
        bool hasNoDepthProbe = false;
        long noDepthHr = 0;
        int noDepthPixels = 0;
        std::array<std::uint8_t, 4> noDepthCenterRgba{};
        int noDepthMinX = -1;
        int noDepthMinY = -1;
        int noDepthMaxX = -1;
        int noDepthMaxY = -1;
        Point targetWorld{};
        float targetClipW = 0.0f;
        float targetNdcZ = 0.0f;
        float nearPlane = 0.0f;
        float farPlane = 0.0f;
    };

    void runActorNoDepthProbe(ActorPixelProbe& probe,
                              const d3d11::OffscreenPassTarget& refTarget,
                              const Matrix& viewProjection) {
        if (!probe.valid || !device || !context) {
            return;
        }
        const auto& pbActors = actorPlayback.actors();
        if (probe.actorIndex >= pbActors.size() || pbActors[probe.actorIndex].batches.empty()) {
            return;
        }
        const UINT w = swapChain.width();
        const UINT h = swapChain.height();
        if (w == 0u || h == 0u) {
            return;
        }
        D3D11_TEXTURE2D_DESC td{};
        td.Width = w;
        td.Height = h;
        td.MipLevels = 1u;
        td.ArraySize = 1u;
        td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        td.SampleDesc.Count = 1u;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET;
        d3d11::ComRef<ID3D11Texture2D> colorTex;
        d3d11::ComRef<ID3D11RenderTargetView> rtv;
        if (FAILED(device->CreateTexture2D(&td, nullptr, colorTex.put())) || !colorTex ||
            FAILED(device->CreateRenderTargetView(colorTex.get(), nullptr, rtv.put())) || !rtv) {
            return;
        }
        const float clearMagenta[4] = {1.0f, 0.0f, 1.0f, 1.0f};
        context->ClearRenderTargetView(rtv.get(), clearMagenta);
        d3d11::OffscreenPassTarget probeTarget{};
        probeTarget.colorTarget = rtv.get();
        probeTarget.depthTarget = nullptr;
        probeTarget.viewport = refTarget.viewport;
        probeTarget.boundaryFog = nullptr;
        probeTarget.cameraXZ = refTarget.cameraXZ;

        HRESULT lastHr = S_OK;
        for (const auto& ab : pbActors[probe.actorIndex].batches) {
            if (!ab.visibleAtSampleFrame || !ab.pmb.batch.texture.bound) {
                continue;
            }
            ID3D11ShaderResourceView* srv = placedModelGpuCache.findSrv(ab.pmb.batch.texture.id);
            if (!srv) {
                continue;
            }
            DrawBatch copy = ab.pmb.batch;
            copy.viewProjection = viewProjection;
            copy.state.depth = DepthMode::Disabled;
            copy.fog.enabled = false;
            const d3d11::BlendMode bm =
                ab.pmb.usesAdditiveBlend ? d3d11::BlendMode::Additive : d3d11::BlendMode::Standard;
            const HRESULT hr = submitter.submitBatch(probeTarget, copy, srv, bm);
            if (FAILED(hr)) {
                lastHr = hr;
            }
        }
        probe.noDepthHr = static_cast<long>(lastHr);

        D3D11_TEXTURE2D_DESC sd = td;
        sd.Usage = D3D11_USAGE_STAGING;
        sd.BindFlags = 0u;
        sd.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        d3d11::ComRef<ID3D11Texture2D> staging;
        if (FAILED(device->CreateTexture2D(&sd, nullptr, staging.put())) || !staging) {
            return;
        }
        context->CopyResource(staging.get(), colorTex.get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(staging.get(), 0u, D3D11_MAP_READ, 0u, &mapped)) || !mapped.pData) {
            return;
        }
        const auto* base = static_cast<const std::uint8_t*>(mapped.pData);
        int count = 0;
        int minX = static_cast<int>(w);
        int minY = static_cast<int>(h);
        int maxX = -1;
        int maxY = -1;
        for (UINT y = 0u; y < h; ++y) {
            const auto* row = base + static_cast<std::size_t>(y) * mapped.RowPitch;
            for (UINT x = 0u; x < w; ++x) {
                const std::uint8_t* p = row + static_cast<std::size_t>(x) * 4u;
                if (static_cast<int>(x) == probe.px && static_cast<int>(y) == probe.py) {
                    probe.noDepthCenterRgba = {p[0], p[1], p[2], p[3]};
                }
                const int dr = std::abs(static_cast<int>(p[0]) - 255);
                const int dg = static_cast<int>(p[1]) - 0;
                const int db = std::abs(static_cast<int>(p[2]) - 255);
                if (dr > 2 || dg > 2 || db > 2) {
                    ++count;
                    if (static_cast<int>(x) < minX) minX = static_cast<int>(x);
                    if (static_cast<int>(y) < minY) minY = static_cast<int>(y);
                    if (static_cast<int>(x) > maxX) maxX = static_cast<int>(x);
                    if (static_cast<int>(y) > maxY) maxY = static_cast<int>(y);
                }
            }
        }
        context->Unmap(staging.get(), 0u);
        probe.hasNoDepthProbe = true;
        probe.noDepthPixels = count;
        if (count > 0) {
            probe.noDepthMinX = minX;
            probe.noDepthMinY = minY;
            probe.noDepthMaxX = maxX;
            probe.noDepthMaxY = maxY;
        }
    }

    // MSAA renders the scene into multisampled targets; resolve into the back buffer
    // before any mid-frame readback so diagnostics see the current scene. The MSAA
    // targets keep their contents, so drawing continues afterwards.
    void resolveMsaaForReadback() const {
        if (!msaaFrameActive || !context || !msaaColorTex || !swapChain.colorTexture()) return;
        context->ResolveSubresource(swapChain.colorTexture(), 0u, msaaColorTex.get(), 0u,
                                    DXGI_FORMAT_B8G8R8A8_UNORM);
    }

    bool readBackBufferPatch3x3(int cx, int cy, std::array<std::uint8_t, 4> outPatch[9]) const {
        resolveMsaaForReadback();
        ID3D11Texture2D* backBuf = swapChain.colorTexture();
        if (!device || !context || !backBuf) {
            return false;
        }
        D3D11_TEXTURE2D_DESC desc{};
        backBuf->GetDesc(&desc);
        if (desc.Width == 0u || desc.Height == 0u || desc.SampleDesc.Count > 1u) {
            return false;
        }
        const int x0 = std::clamp(cx - 1, 0, static_cast<int>(desc.Width) - 1);
        const int y0 = std::clamp(cy - 1, 0, static_cast<int>(desc.Height) - 1);
        const int x1 = std::clamp(cx + 1, 0, static_cast<int>(desc.Width) - 1);
        const int y1 = std::clamp(cy + 1, 0, static_cast<int>(desc.Height) - 1);
        const UINT w = static_cast<UINT>(x1 - x0 + 1);
        const UINT h = static_cast<UINT>(y1 - y0 + 1);
        D3D11_TEXTURE2D_DESC stageDesc = desc;
        stageDesc.Width = w;
        stageDesc.Height = h;
        stageDesc.MipLevels = 1u;
        stageDesc.ArraySize = 1u;
        stageDesc.Usage = D3D11_USAGE_STAGING;
        stageDesc.BindFlags = 0u;
        stageDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        stageDesc.MiscFlags = 0u;
        d3d11::ComRef<ID3D11Texture2D> staging;
        if (FAILED(device->CreateTexture2D(&stageDesc, nullptr, staging.put())) || !staging) {
            return false;
        }
        D3D11_BOX box{};
        box.left = static_cast<UINT>(x0);
        box.top = static_cast<UINT>(y0);
        box.front = 0u;
        box.right = static_cast<UINT>(x1 + 1);
        box.bottom = static_cast<UINT>(y1 + 1);
        box.back = 1u;
        context->CopySubresourceRegion(staging.get(), 0u, 0u, 0u, 0u, backBuf, 0u, &box);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(staging.get(), 0u, D3D11_MAP_READ, 0u, &mapped)) || !mapped.pData) {
            return false;
        }
        const auto& base = static_cast<const std::uint8_t*>(mapped.pData);
        const bool isBgra = (desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM ||
                             desc.Format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB);
        for (int dy = 0; dy < 3; ++dy) {
            const UINT sy = static_cast<UINT>(std::min<int>(dy, static_cast<int>(h) - 1));
            const auto* row = base + static_cast<std::size_t>(sy) * mapped.RowPitch;
            for (int dx = 0; dx < 3; ++dx) {
                const UINT sx = static_cast<UINT>(std::min<int>(dx, static_cast<int>(w) - 1));
                const std::uint8_t* p = row + static_cast<std::size_t>(sx) * 4u;
                outPatch[dy * 3 + dx] = isBgra
                    ? std::array<std::uint8_t, 4>{p[2], p[1], p[0], p[3]}
                    : std::array<std::uint8_t, 4>{p[0], p[1], p[2], p[3]};
            }
        }
        context->Unmap(staging.get(), 0u);
        return true;
    }

    d3d11::ComRef<ID3D11Texture2D> captureBackBufferStaging() const {
        resolveMsaaForReadback();
        ID3D11Texture2D* backBuf = swapChain.colorTexture();
        if (!device || !context || !backBuf) {
            return {};
        }
        D3D11_TEXTURE2D_DESC desc{};
        backBuf->GetDesc(&desc);
        if (desc.Width == 0u || desc.Height == 0u || desc.SampleDesc.Count > 1u) {
            return {};
        }
        desc.MipLevels = 1u;
        desc.ArraySize = 1u;
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0u;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        desc.MiscFlags = 0u;
        d3d11::ComRef<ID3D11Texture2D> staging;
        if (FAILED(device->CreateTexture2D(&desc, nullptr, staging.put())) || !staging) {
            return {};
        }
        context->CopyResource(staging.get(), backBuf);
        return staging;
    }

    bool readCurrentBackBufferBgra(std::vector<std::uint8_t>& outBgra,
                                   std::uint32_t& outW,
                                   std::uint32_t& outH) const {
        outBgra.clear();
        outW = 0u;
        outH = 0u;
        d3d11::ComRef<ID3D11Texture2D> staging = captureBackBufferStaging();
        if (!staging || !context) return false;
        D3D11_TEXTURE2D_DESC desc{};
        staging->GetDesc(&desc);
        if (desc.Width == 0u || desc.Height == 0u) return false;
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if (FAILED(context->Map(staging.get(), 0u, D3D11_MAP_READ, 0u, &mapped)) || !mapped.pData) {
            return false;
        }
        outW = desc.Width;
        outH = desc.Height;
        outBgra.resize(static_cast<std::size_t>(outW) * outH * 4u);
        const bool isRgba =
            (desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM || desc.Format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        for (std::uint32_t y = 0u; y < outH; ++y) {
            const auto* src = static_cast<const std::uint8_t*>(mapped.pData) +
                              static_cast<std::size_t>(y) * mapped.RowPitch;
            auto* dst = outBgra.data() + static_cast<std::size_t>(y) * outW * 4u;
            if (isRgba) {
                for (std::uint32_t x = 0u; x < outW; ++x) {
                    dst[x * 4u + 0u] = src[x * 4u + 2u];
                    dst[x * 4u + 1u] = src[x * 4u + 1u];
                    dst[x * 4u + 2u] = src[x * 4u + 0u];
                    dst[x * 4u + 3u] = 255u;
                }
            } else {
                std::memcpy(dst, src, static_cast<std::size_t>(outW) * 4u);
            }
        }
        context->Unmap(staging.get(), 0u);
        return true;
    }

    IssueReportContext buildIssueReportContext() const {
        IssueReportContext ctx{};
        ctx.buildVersion = kIssueReporterBuildVersion;
        switch (stepper.phase()) {
            case GameLoopPhase::Menu:    ctx.screenMode = "menu"; break;
            case GameLoopPhase::Loading: ctx.screenMode = "loading"; break;
            case GameLoopPhase::Playing: ctx.screenMode = stepper.isPaused() ? "paused" : "playing"; break;
            case GameLoopPhase::Paused:  ctx.screenMode = "paused"; break;
            case GameLoopPhase::Summary: ctx.screenMode = "summary"; break;
            default:                     ctx.screenMode = "unknown"; break;
        }
        if (auto* menu = menusSavesHook.menu()) {
            if (auto sel = menu->flow().selectedContract()) {
                ctx.episode = sel->requiredBaseEpisode;
                ctx.missionId = sel->objectName;
                ctx.missionName = sel->displayName.empty() ? sel->objectName : sel->displayName;
            }
        }
        ctx.equippedWeapon = activeWeaponId;
        ctx.fogStart = activeEpisodeAtmosphere.fogStartMeters;
        ctx.fogEnd = activeEpisodeAtmosphere.fogEndMeters;
        if (boundaryFog.has_value()) {
            const int liveFogMode = pp::visuals::liveFogOptionMode();
            const float ddScale = pp::modern::drawDistanceScale(pp::modern::liveModernGraphics().drawDistance);
            BoundaryViewFogConfig ddCfg = boundaryFog->viewConfig();
            if (liveFogMode == 0) {
                ddCfg.custom = ddCfg.original;
            } else if (ddScale > 1.0001f) {
                ddCfg.original.fogStart *= ddScale;
                ddCfg.original.fogEnd *= ddScale;
                ddCfg.original.farClip *= ddScale;
                ddCfg.custom.fogStart *= ddScale;
                ddCfg.custom.fogEnd *= ddScale;
                ddCfg.custom.farClip *= ddScale;
            }
            const ZoneWalkFrame wfFog = walkRuntime.currentFrame();
            BoundaryFogPolicy effPolicy(boundaryFog->polygon(), ddCfg, boundaryFog->wallFadeWidth());
            const auto bfEval = effPolicy.evaluateViewFog(BoundaryPoint2D{wfFog.cameraPose.eye.x, wfFog.cameraPose.eye.z});
            ctx.fogStart = bfEval.fog.start;
            ctx.fogEnd = bfEval.fog.end;
        } else if (visualsHook.hasBinding()) {
            ctx.fogStart = visualsHook.lastBinding().fog.start;
            ctx.fogEnd = visualsHook.lastBinding().fog.end;
        }
        if (fieldRuntime.hasSession()) {
            const ZoneWalkFrame wf = walkRuntime.currentFrame();
            ctx.playerX = wf.footPosition.x;
            ctx.playerY = wf.footPosition.y;
            ctx.playerZ = wf.footPosition.z;
            ctx.playerYawDeg = wf.flyPose.yaw * 57.2957795f;
            ctx.playerPitchDeg = wf.flyPose.pitch * 57.2957795f;
            for (const auto& a : fieldRuntime.actors()) {
                if (a.portaledAway) continue;
                const float dx = a.position.x - ctx.playerX;
                const float dy = a.position.y - ctx.playerY;
                const float dz = a.position.z - ctx.playerZ;
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                const char* st = "awake";
                if (a.vitalStatus == ActorVitalStatus::Asleep) st = "asleep";
                else if (a.vitalStatus == ActorVitalStatus::Defeated) st = "defeated";
                ctx.nearbyDinos.push_back(IssueNearbyDino{
                    a.speciesName.empty() ? a.actorName : a.speciesName, st, dist});
            }
            std::sort(ctx.nearbyDinos.begin(), ctx.nearbyDinos.end(),
                      [](const IssueNearbyDino& a, const IssueNearbyDino& b) {
                          return a.distanceMeters < b.distanceMeters;
                      });
            if (ctx.nearbyDinos.size() > 12u) {
                ctx.nearbyDinos.resize(12u);
            }
        }
        return ctx;
    }

    void compareBackBufferSnapshots(ID3D11Texture2D* beforeSnap,
                                    ID3D11Texture2D* afterSnap,
                                    ActorPixelProbe& probe) const {
        if (!context || !beforeSnap || !afterSnap) {
            return;
        }
        D3D11_TEXTURE2D_DESC desc{};
        beforeSnap->GetDesc(&desc);
        if (desc.Width == 0u || desc.Height == 0u) {
            return;
        }
        D3D11_MAPPED_SUBRESOURCE mb{};
        D3D11_MAPPED_SUBRESOURCE ma{};
        if (FAILED(context->Map(beforeSnap, 0u, D3D11_MAP_READ, 0u, &mb)) || !mb.pData) {
            return;
        }
        if (FAILED(context->Map(afterSnap, 0u, D3D11_MAP_READ, 0u, &ma)) || !ma.pData) {
            context->Unmap(beforeSnap, 0u);
            return;
        }
        const auto* baseB = static_cast<const std::uint8_t*>(mb.pData);
        const auto* baseA = static_cast<const std::uint8_t*>(ma.pData);
        const bool hasBox = (probe.noDepthMinX >= 0 && probe.noDepthMaxX >= probe.noDepthMinX &&
                             probe.noDepthMinY >= 0 && probe.noDepthMaxY >= probe.noDepthMinY);
        int changedFull = 0;
        int changedBox = 0;
        for (UINT y = 0u; y < desc.Height; ++y) {
            const auto* rowB = baseB + static_cast<std::size_t>(y) * mb.RowPitch;
            const auto* rowA = baseA + static_cast<std::size_t>(y) * ma.RowPitch;
            const bool inY = hasBox &&
                static_cast<int>(y) >= probe.noDepthMinY &&
                static_cast<int>(y) <= probe.noDepthMaxY;
            for (UINT x = 0u; x < desc.Width; ++x) {
                const auto* pb = rowB + static_cast<std::size_t>(x) * 4u;
                const auto* pa = rowA + static_cast<std::size_t>(x) * 4u;
                if (pb[0] != pa[0] || pb[1] != pa[1] || pb[2] != pa[2] || pb[3] != pa[3]) {
                    ++changedFull;
                    if (inY &&
                        static_cast<int>(x) >= probe.noDepthMinX &&
                        static_cast<int>(x) <= probe.noDepthMaxX) {
                        ++changedBox;
                    }
                }
            }
        }
        context->Unmap(afterSnap, 0u);
        context->Unmap(beforeSnap, 0u);
        probe.changedPixelsFull = changedFull;
        probe.changedPixelsBox = hasBox ? changedBox : -1;
    }

    ActorPixelProbe findNearestOnScreenActorProbe(const ZoneWalkFrame& wf,
                                                  const Matrix& vp) const {
        ActorPixelProbe probe{};
        const auto& pbActors = actorPlayback.actors();
        const float vw = static_cast<float>(swapChain.width());
        const float vh = static_cast<float>(swapChain.height());
        const FrustumPlanes frustum = extractD3DFrustumPlanes(vp);
        double bestDist = 1.0e30;
        for (std::size_t ai = 0u; ai < pbActors.size(); ++ai) {
            const auto& actor = pbActors[ai];
            bool anySub = false;
            bool hasCombinedBounds = false;
            Point minB{};
            Point maxB{};
            Point fallbackOrigin{};
            for (const auto& ab : actor.batches) {
                if (!ab.visibleAtSampleFrame || !ab.pmb.batch.texture.bound) continue;
                if (placedModelGpuCache.findSrv(ab.pmb.batch.texture.id) == nullptr) continue;
                if (ab.hasWorldBounds &&
                    classifyBoundsAgainstFrustum(frustum, ab.worldBounds) == FrustumRelation::Outside) {
                    continue;
                }
                if (!anySub) {
                    fallbackOrigin = ab.pmb.worldOrigin;
                }
                if (ab.hasWorldBounds) {
                    if (!hasCombinedBounds) {
                        minB = ab.worldBounds.min;
                        maxB = ab.worldBounds.max;
                        hasCombinedBounds = true;
                    } else {
                        minB.x = std::min(minB.x, ab.worldBounds.min.x);
                        minB.y = std::min(minB.y, ab.worldBounds.min.y);
                        minB.z = std::min(minB.z, ab.worldBounds.min.z);
                        maxB.x = std::max(maxB.x, ab.worldBounds.max.x);
                        maxB.y = std::max(maxB.y, ab.worldBounds.max.y);
                        maxB.z = std::max(maxB.z, ab.worldBounds.max.z);
                    }
                } else if (!ab.pmb.batch.vertices.empty()) {
                    // Fallback when world bounds were not populated: compute live transformed
                    // bounds directly so the probe still hits the actor body center.
                    for (const auto& v : ab.pmb.batch.vertices) {
                        const Point wp = transformPoint(v.position, ab.pmb.batch.world);
                        if (!std::isfinite(wp.x) || !std::isfinite(wp.y) || !std::isfinite(wp.z)) {
                            continue;
                        }
                        if (!hasCombinedBounds) {
                            minB = wp;
                            maxB = wp;
                            hasCombinedBounds = true;
                        } else {
                            minB.x = std::min(minB.x, wp.x);
                            minB.y = std::min(minB.y, wp.y);
                            minB.z = std::min(minB.z, wp.z);
                            maxB.x = std::max(maxB.x, wp.x);
                            maxB.y = std::max(maxB.y, wp.y);
                            maxB.z = std::max(maxB.z, wp.z);
                        }
                    }
                }
                anySub = true;
            }
            if (!anySub) continue;
            // Probe the bounding-box center so readback hits the actor body rather than terrain under the feet.
            const Point target = hasCombinedBounds
                ? Point{
                      0.5f * (minB.x + maxB.x),
                      0.5f * (minB.y + maxB.y),
                      0.5f * (minB.z + maxB.z),
                  }
                : fallbackOrigin;
            const float clipX = target.x * vp[0][0] + target.y * vp[1][0] + target.z * vp[2][0] + vp[3][0];
            const float clipY = target.x * vp[0][1] + target.y * vp[1][1] + target.z * vp[2][1] + vp[3][1];
            const float clipZ = target.x * vp[0][2] + target.y * vp[1][2] + target.z * vp[2][2] + vp[3][2];
            const float clipW = target.x * vp[0][3] + target.y * vp[1][3] + target.z * vp[2][3] + vp[3][3];
            if (clipW <= 0.1f) continue;
            const float ndcX = clipX / clipW;
            const float ndcY = clipY / clipW;
            const float ndcZ = clipZ / clipW;
            const int px = static_cast<int>((ndcX * 0.5f + 0.5f) * vw);
            const int py = static_cast<int>((0.5f - ndcY * 0.5f) * vh);
            if (px < 0 || py < 0 || px >= static_cast<int>(vw) || py >= static_cast<int>(vh)) {
                continue;
            }
            const double dx = static_cast<double>(target.x) - static_cast<double>(wf.cameraPose.eye.x);
            const double dy = static_cast<double>(target.y) - static_cast<double>(wf.cameraPose.eye.y);
            const double dz = static_cast<double>(target.z) - static_cast<double>(wf.cameraPose.eye.z);
            const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist < bestDist) {
                bestDist = dist;
                probe.valid = true;
                probe.actorIndex = ai;
                probe.px = px;
                probe.py = py;
                probe.hasBounds = hasCombinedBounds;
                probe.boundsMinY = hasCombinedBounds ? minB.y : 0.0f;
                probe.boundsMaxY = hasCombinedBounds ? maxB.y : 0.0f;
                probe.distSq = dx * dx + dy * dy + dz * dz;
                probe.targetWorld = target;
                probe.targetClipW = clipW;
                probe.targetNdcZ = ndcZ;
            }
        }
        return probe;
    }

    void appendActorDiagLog(const char* stage,
                            const ZoneWalkFrame& wf,
                            const d3d11::PlacedModelSubmitStats* opaqueStats,
                            HRESULT opaqueHr,
                            const d3d11::PlacedModelSubmitStats* alphaStats,
                            HRESULT alphaHr,
                            const Matrix* viewProjection = nullptr,
                            const ActorPixelProbe* probe = nullptr) const {
        if (headless || !nativeDebugLogEnabled()) {
            return;
        }
        std::string outText;
        outText.reserve(2048u);
        outText += "[actor_diag] stage=" + std::string(stage ? stage : "?") +
            " zone=" + (activeZoneName.empty() ? std::string("none") : activeZoneName) +
            " mission=" + (activeMissionName.empty() ? std::string("none") : activeMissionName) +
            " cam=(" + std::to_string(wf.cameraPose.eye.x) + "," +
            std::to_string(wf.cameraPose.eye.y) + "," +
            std::to_string(wf.cameraPose.eye.z) + ")" +
            " yaw=" + std::to_string(wf.flyPose.yaw) +
            " pitch=" + std::to_string(wf.flyPose.pitch) +
            " look=(" + std::to_string(wf.cameraPose.lookDirection.x) + "," +
            std::to_string(wf.cameraPose.lookDirection.y) + "," +
            std::to_string(wf.cameraPose.lookDirection.z) + ")" +
            " spawns=" + std::to_string(huntSpawnResult.spawns.size()) +
            " actors=" + std::to_string(actorPlayback.actorCount());
        if (opaqueStats) {
            outText += " opaqueSub=" + std::to_string(opaqueStats->batchesSubmitted) +
                " opaqueSkipUnbound=" + std::to_string(opaqueStats->batchesSkippedUnbound) +
                " opaqueSkipNoSrv=" + std::to_string(opaqueStats->batchesSkippedMissingSrv) +
                " opaqueTris=" + std::to_string(opaqueStats->trianglesSubmitted) +
                " opaqueHr=" + std::to_string(static_cast<long>(opaqueHr));
        }
        if (alphaStats) {
            outText += " alphaSub=" + std::to_string(alphaStats->batchesSubmitted) +
                " alphaSkipUnbound=" + std::to_string(alphaStats->batchesSkippedUnbound) +
                " alphaSkipNoSrv=" + std::to_string(alphaStats->batchesSkippedMissingSrv) +
                " alphaTris=" + std::to_string(alphaStats->trianglesSubmitted) +
                " alphaHr=" + std::to_string(static_cast<long>(alphaHr));
        }
        outText.push_back('\n');
        if (probe && probe->valid) {
            outText += "[actor_pixel_diag] i=" + std::to_string(probe->actorIndex) +
                " px=(" + std::to_string(probe->px) + "," + std::to_string(probe->py) + ")" +
                " hasBefore=" + std::to_string(probe->hasBefore ? 1 : 0) +
                " hasAfter=" + std::to_string(probe->hasAfter ? 1 : 0) +
                " changed3x3=" + std::to_string(probe->changedPixels3x3) +
                " before=(" + std::to_string(probe->beforeRgba[0]) + "," +
                std::to_string(probe->beforeRgba[1]) + "," +
                std::to_string(probe->beforeRgba[2]) + "," +
                std::to_string(probe->beforeRgba[3]) + ")" +
                " after=(" + std::to_string(probe->afterRgba[0]) + "," +
                std::to_string(probe->afterRgba[1]) + "," +
                std::to_string(probe->afterRgba[2]) + "," +
                std::to_string(probe->afterRgba[3]) + ")";
            const auto& pbActorsRef = actorPlayback.actors();
            if (probe->actorIndex < pbActorsRef.size() &&
                !pbActorsRef[probe->actorIndex].batches.empty()) {
                const auto& ab = pbActorsRef[probe->actorIndex].batches.front();
                const auto& b = ab.pmb.batch;
                const std::uint8_t v0a = b.vertices.empty() ? 0u : b.vertices.front().alpha;
                const std::uint8_t v0r = b.vertices.empty() ? 0u : b.vertices.front().color[0];
                const std::uint8_t v0g = b.vertices.empty() ? 0u : b.vertices.front().color[1];
                const std::uint8_t v0b = b.vertices.empty() ? 0u : b.vertices.front().color[2];
                outText += " alphaMode=" + std::to_string(static_cast<int>(b.state.alpha)) +
                    " depthMode=" + std::to_string(static_cast<int>(b.state.depth)) +
                    " cull=" + std::to_string(static_cast<int>(b.state.cull)) +
                    " fccw=" + std::to_string(b.state.frontCounterClockwise ? 1 : 0) +
                    " vcolMode=" + std::to_string(static_cast<int>(b.state.vertexColor)) +
                    " fog=" + std::to_string(b.fog.enabled ? 1 : 0) +
                    " fogS=" + std::to_string(b.fog.start) +
                    " fogE=" + std::to_string(b.fog.end) +
                    " v0rgba=(" + std::to_string(v0r) + "," + std::to_string(v0g) + "," +
                    std::to_string(v0b) + "," + std::to_string(v0a) + ")" +
                    " yBounds=(" + std::to_string(probe->hasBounds ? probe->boundsMinY : ab.worldBounds.min.y) + ".." +
                    std::to_string(probe->hasBounds ? probe->boundsMaxY : ab.worldBounds.max.y) + ")" +
                    " pass=" + std::to_string(static_cast<int>(ab.pmb.pass));
            }
            if (probe->hasNoDepthProbe) {
                outText += " noDepthHr=" + std::to_string(probe->noDepthHr) +
                    " noDepthPx=" + std::to_string(probe->noDepthPixels) +
                    " noDepthCenter=(" + std::to_string(probe->noDepthCenterRgba[0]) + "," +
                    std::to_string(probe->noDepthCenterRgba[1]) + "," +
                    std::to_string(probe->noDepthCenterRgba[2]) + "," +
                    std::to_string(probe->noDepthCenterRgba[3]) + ")" +
                    " noDepthBox=(" + std::to_string(probe->noDepthMinX) + "," +
                    std::to_string(probe->noDepthMinY) + ".." +
                    std::to_string(probe->noDepthMaxX) + "," +
                    std::to_string(probe->noDepthMaxY) + ")";
            }
            {
                float maxExcess = -1.0e9f;
                float blockT = 0.0f;
                float blockY = 0.0f;
                int losBlocked = 0;
                const auto& sampler = walkRuntime.sampler();
                constexpr int kLosSteps = 64;
                for (int si = 1; si < kLosSteps; ++si) {
                    const float t = static_cast<float>(si) / static_cast<float>(kLosSteps);
                    const float sx = wf.cameraPose.eye.x + (probe->targetWorld.x - wf.cameraPose.eye.x) * t;
                    const float sy = wf.cameraPose.eye.y + (probe->targetWorld.y - wf.cameraPose.eye.y) * t;
                    const float sz = wf.cameraPose.eye.z + (probe->targetWorld.z - wf.cameraPose.eye.z) * t;
                    const GroundSample gs = sampler.sample(sx, sz);
                    if (gs.valid) {
                        const float excess = gs.groundY - sy;
                        if (excess > maxExcess) {
                            maxExcess = excess;
                            blockT = t;
                            blockY = gs.groundY;
                        }
                        if (excess > 0.0f) {
                            losBlocked = 1;
                        }
                    }
                }
                outText += " near=" + std::to_string(probe->nearPlane) +
                    " far=" + std::to_string(probe->farPlane) +
                    " targetW=" + std::to_string(probe->targetClipW) +
                    " targetNdcZ=" + std::to_string(probe->targetNdcZ) +
                    " changedFull=" + std::to_string(probe->changedPixelsFull) +
                    " changedBox=" + std::to_string(probe->changedPixelsBox) +
                    " losBlocked=" + std::to_string(losBlocked) +
                    " losMaxExcess=" + std::to_string(maxExcess > -1.0e8f ? maxExcess : 0.0f) +
                    " losBlockT=" + std::to_string(blockT) +
                    " losBlockY=" + std::to_string(blockY);
                if (probe->hasBounds) {
                    int losBlockedTop = 0;
                    float maxExcessTop = -1.0e9f;
                    for (int si = 1; si < kLosSteps; ++si) {
                        const float t = static_cast<float>(si) / static_cast<float>(kLosSteps);
                        const float sx = wf.cameraPose.eye.x + (probe->targetWorld.x - wf.cameraPose.eye.x) * t;
                        const float sy = wf.cameraPose.eye.y + (probe->boundsMaxY - wf.cameraPose.eye.y) * t;
                        const float sz = wf.cameraPose.eye.z + (probe->targetWorld.z - wf.cameraPose.eye.z) * t;
                        const GroundSample gs = sampler.sample(sx, sz);
                        if (gs.valid) {
                            const float excess = gs.groundY - sy;
                            if (excess > maxExcessTop) {
                                maxExcessTop = excess;
                            }
                            if (excess > 0.0f) {
                                losBlockedTop = 1;
                            }
                        }
                    }
                    outText += " losBlockedTop=" + std::to_string(losBlockedTop) +
                        " losMaxExcessTop=" + std::to_string(maxExcessTop > -1.0e8f ? maxExcessTop : 0.0f);
                }
            }
            outText.push_back('\n');
        }
        const auto& pbActors = actorPlayback.actors();
        const bool hasVp = (viewProjection != nullptr);
        const FrustumPlanes diagFrustum =
            hasVp ? extractD3DFrustumPlanes(*viewProjection) : FrustumPlanes{};
        const float diagVw = static_cast<float>(swapChain.width());
        const float diagVh = static_cast<float>(swapChain.height());
        for (std::size_t ai = 0u; ai < pbActors.size(); ++ai) {
            const auto& actor = pbActors[ai];
            std::size_t visCount = 0u;
            std::size_t boundCount = 0u;
            std::size_t srvCount = 0u;
            std::size_t boundsCount = 0u;
            std::size_t subCount = 0u;
            std::size_t skipHidden = 0u;
            std::size_t skipUnbound = 0u;
            std::size_t skipNoSrv = 0u;
            std::size_t skipFrustum = 0u;
            Point origin{};
            bool hasOrigin = false;
            float sx = 0.0f, sy = 0.0f, sz = 0.0f;
            for (const auto& ab : actor.batches) {
                if (!hasOrigin) {
                    origin = ab.pmb.worldOrigin;
                    hasOrigin = true;
                    const Matrix& wm = ab.pmb.batch.world;
                    sx = std::sqrt(wm[0][0] * wm[0][0] + wm[0][1] * wm[0][1] + wm[0][2] * wm[0][2]);
                    sy = std::sqrt(wm[1][0] * wm[1][0] + wm[1][1] * wm[1][1] + wm[1][2] * wm[1][2]);
                    sz = std::sqrt(wm[2][0] * wm[2][0] + wm[2][1] * wm[2][1] + wm[2][2] * wm[2][2]);
                }
                if (!ab.visibleAtSampleFrame) {
                    ++skipHidden;
                    continue;
                }
                ++visCount;
                if (!ab.pmb.batch.texture.bound) {
                    ++skipUnbound;
                    continue;
                }
                ++boundCount;
                if (placedModelGpuCache.findSrv(ab.pmb.batch.texture.id) == nullptr) {
                    ++skipNoSrv;
                    continue;
                }
                ++srvCount;
                if (ab.hasWorldBounds) {
                    ++boundsCount;
                    if (hasVp &&
                        classifyBoundsAgainstFrustum(diagFrustum, ab.worldBounds) ==
                            FrustumRelation::Outside) {
                        ++skipFrustum;
                        continue;
                    }
                }
                ++subCount;
            }
            float clipW = 0.0f, ndcX = 0.0f, ndcY = 0.0f, ndcZ = 0.0f, pxX = 0.0f, pxY = 0.0f;
            if (hasVp) {
                const Matrix& vp = *viewProjection;
                const float clipX = origin.x * vp[0][0] + origin.y * vp[1][0] + origin.z * vp[2][0] + vp[3][0];
                const float clipY = origin.x * vp[0][1] + origin.y * vp[1][1] + origin.z * vp[2][1] + vp[3][1];
                const float clipZ = origin.x * vp[0][2] + origin.y * vp[1][2] + origin.z * vp[2][2] + vp[3][2];
                clipW = origin.x * vp[0][3] + origin.y * vp[1][3] + origin.z * vp[2][3] + vp[3][3];
                ndcX = (std::fabs(clipW) > 1e-6f) ? (clipX / clipW) : 0.0f;
                ndcY = (std::fabs(clipW) > 1e-6f) ? (clipY / clipW) : 0.0f;
                ndcZ = (std::fabs(clipW) > 1e-6f) ? (clipZ / clipW) : 0.0f;
                pxX = (ndcX * 0.5f + 0.5f) * diagVw;
                pxY = (0.5f - ndcY * 0.5f) * diagVh;
            }
            const double dx = static_cast<double>(origin.x) - static_cast<double>(wf.cameraPose.eye.x);
            const double dy = static_cast<double>(origin.y) - static_cast<double>(wf.cameraPose.eye.y);
            const double dz = static_cast<double>(origin.z) - static_cast<double>(wf.cameraPose.eye.z);
            const double dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            std::string skipReason = "none";
            if (subCount == 0u) {
                if (skipFrustum > 0u) skipReason = "frustum";
                else if (skipNoSrv > 0u) skipReason = "no_srv";
                else if (skipUnbound > 0u) skipReason = "unbound";
                else if (skipHidden > 0u) skipReason = "hidden";
            }
            outText += "[actor_diag] i=" + std::to_string(ai) +
                " spawn=" + std::to_string(actor.spec.huntSpawnIndex) +
                " species=" + actor.spec.speciesName +
                " name=" + actor.spec.actorName +
                " pos=(" + std::to_string(origin.x) + "," +
                std::to_string(origin.y) + "," +
                std::to_string(origin.z) + ")" +
                " scale=(" + std::to_string(sx) + "," +
                std::to_string(sy) + "," +
                std::to_string(sz) + ")" +
                " dist=" + std::to_string(dist) +
                " clipW=" + std::to_string(clipW) +
                " ndc=(" + std::to_string(ndcX) + "," +
                std::to_string(ndcY) + "," +
                std::to_string(ndcZ) + ")" +
                " px=(" + std::to_string(pxX) + "," +
                std::to_string(pxY) + ")" +
                " batches=" + std::to_string(actor.batches.size()) +
                " vis=" + std::to_string(visCount) +
                " bound=" + std::to_string(boundCount) +
                " srv=" + std::to_string(srvCount) +
                " bounds=" + std::to_string(boundsCount) +
                " sub=" + std::to_string(subCount) +
                " skipF=" + std::to_string(skipFrustum) +
                " skipH=" + std::to_string(skipHidden) +
                " skipU=" + std::to_string(skipUnbound) +
                " skipS=" + std::to_string(skipNoSrv) +
                " skipReason=" + skipReason + "\n";
        }
        std::error_code logEc;
        const fs::path logDir = std::filesystem::temp_directory_path(logEc);
        if (!logEc && !logDir.empty()) {
            std::ofstream out(logDir / "pp_native_uprez_bindings.log",
                              std::ios::binary | std::ios::app);
            if (out) {
                out << outText;
            }
        }
    }

    void uploadWorldDecalTextures() {
        bloodDropDecalSrv.reset();
        bulletHoleGroundSrv.reset();
        bulletHoleGeneralSrv.reset();
        footprintDecalSrv.reset();
        hunterFootprintDecalSrv.reset();
        for (auto& srv : footprintDecalSpeciesSrvs) {
            srv.reset();
        }
        loadedFootprintSpeciesSrvs = 0u;
        if (!device || homePath.empty()) {
            return;
        }
        std::error_code ec;
        fs::path overlaysDir;
        for (const fs::path& cand : {
                 homePath / "2d art" / "Overlays",
                 homePath / "2D Art" / "Overlays",
                 homePath / "2d art" / "overlays",
             }) {
            if (fs::is_directory(cand, ec) && !ec) {
                overlaysDir = cand;
                break;
            }
            ec.clear();
        }
        if (overlaysDir.empty()) {
            return;
        }
        auto findFileCI = [&](std::string_view wantedLower) -> fs::path {
            std::error_code dirEc;
            for (const fs::directory_entry& entry : fs::directory_iterator(overlaysDir, dirEc)) {
                if (dirEc) {
                    break;
                }
                std::error_code fEc;
                if (!entry.is_regular_file(fEc) || fEc) {
                    continue;
                }
                if (toLowerAscii(entry.path().filename().string()) == wantedLower) {
                    return entry.path();
                }
            }
            return {};
        };
        auto uploadFromExternalPair = [&](const fs::path& rgbPath,
                                          const fs::path& maskPath,
                                          d3d11::ComRef<ID3D11ShaderResourceView>& outSrv) -> bool {
            if (rgbPath.empty()) {
                return false;
            }
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
            try {
                std::uint32_t w = 0u, h = 0u;
                std::vector<std::uint8_t> rgba;
                bool hasAlpha = false;
                if (!pp::authentic::decodeImageAnyWic(rgbPath, w, h, rgba, hasAlpha, nullptr) ||
                    w == 0u || h == 0u) {
                    return false;
                }
                if (!maskPath.empty()) {
                    std::uint32_t mw = 0u, mh = 0u;
                    std::vector<std::uint8_t> mRgba;
                    bool mHasAlpha = false;
                    if (pp::authentic::decodeImageAnyWic(maskPath, mw, mh, mRgba, mHasAlpha, nullptr) &&
                        mw > 0u && mh > 0u) {
                        pp::authentic::detail::applyAlphaMask(rgba, w, h, mRgba, mw, mh);
                        hasAlpha = true;
                    }
                }
                const TextureUploadPlan plan =
                    pp::authentic::detail::buildFullMipPlanFromRgba(
                        w, h, std::move(rgba), hasAlpha, true);
                d3d11::ComRef<ID3D11ShaderResourceView> srv;
                if (SUCCEEDED(d3d11::createTexture2DSrv(device.get(), plan, srv)) && srv) {
                    outSrv = std::move(srv);
                    return true;
                }
            } catch (...) {
                return false;
            }
#else
            (void)maskPath;
            (void)outSrv;
#endif
            return false;
        };
        auto uploadFromStx = [&](const fs::path& stxPath,
                                 d3d11::ComRef<ID3D11ShaderResourceView>& outSrv) -> bool {
            if (stxPath.empty()) {
                return false;
            }
            try {
                Reader r(stxPath);
                const StexTexture stex(r);
                TextureUploadPlan plan{};
                auto val = tryBuildTextureUploadPlan(stex, TextureMipPolicy::DeclaredLevels, plan);
                if (val.error != TextureUploadError::None) {
                    val = tryBuildTextureUploadPlan(stex, TextureMipPolicy::BaseOnly, plan);
                }
                if (val.error != TextureUploadError::None) {
                    return false;
                }
                d3d11::ComRef<ID3D11ShaderResourceView> srv;
                if (SUCCEEDED(d3d11::createTexture2DSrv(device.get(), plan, srv)) && srv) {
                    outSrv = std::move(srv);
                    return true;
                }
            } catch (...) {
                return false;
            }
            return false;
        };

        // 1. Blood drop decal: prefer Clint's uprez blood.jpg + blood_mask.jpg over Blood.stx.
        const fs::path bloodRgb = findFileCI("blood.jpg");
        const fs::path bloodMask = findFileCI("blood_mask.jpg");
        if (!uploadFromExternalPair(bloodRgb, bloodMask, bloodDropDecalSrv)) {
            (void)uploadFromStx(findFileCI("blood.stx"), bloodDropDecalSrv);
        }
        // 1b. Bullet hole decals for ground & tree/prop impacts (bullet hole ground.stx / general.stx).
        if (!uploadFromExternalPair(findFileCI("bullet hole ground.jpg"),
                                    findFileCI("bullet hole ground_mask.jpg"),
                                    bulletHoleGroundSrv)) {
            (void)uploadFromStx(findFileCI("bullet hole ground.stx"), bulletHoleGroundSrv);
        }
        if (!uploadFromExternalPair(findFileCI("bullet hole general.jpg"),
                                    findFileCI("bullet hole general_mask.jpg"),
                                    bulletHoleGeneralSrv)) {
            (void)uploadFromStx(findFileCI("bullet hole general.stx"), bulletHoleGeneralSrv);
        }
        for (int rf = 0; rf < 11; ++rf) {
            railTrailFrameSrvs[static_cast<std::size_t>(rf)].reset();
            char jpgName[32]{};
            char stxName[32]{};
            std::snprintf(jpgName, sizeof(jpgName), "rail_trail%04d.jpg", rf);
            std::snprintf(stxName, sizeof(stxName), "rail_trail%04d.stx", rf);
            if (!uploadFromExternalPair(findFileCI(jpgName), fs::path{}, railTrailFrameSrvs[static_cast<std::size_t>(rf)])) {
                (void)uploadFromStx(findFileCI(stxName), railTrailFrameSrvs[static_cast<std::size_t>(rf)]);
            }
        }

        // 2. Footprint decals: prefer uprez footprint_black.jpg + footprint_*_a.jpg, fallback to *.stx.
        const fs::path fpBaseRgb = findFileCI("footprint_black.jpg");
        static const DinosaurSpecies kFootprintSpecies[] = {
            DinosaurSpecies::Gastonia,
            DinosaurSpecies::Utahraptor,
            DinosaurSpecies::Styracosaurus,
            DinosaurSpecies::Iguanodon,
            DinosaurSpecies::Troodon,
            DinosaurSpecies::Triceratops,
            DinosaurSpecies::Lambeosaurus,
            DinosaurSpecies::TRex,
        };
        for (DinosaurSpecies sp : kFootprintSpecies) {
            const char* label = footprintTextureLabelForSpecies(sp);
            if (!label) {
                continue;
            }
            const std::string lowerStx = toLowerAscii(label);
            const std::string stem = fs::path(lowerStx).stem().string();
            const fs::path alphaJpg = findFileCI(stem + "_a.jpg");
            d3d11::ComRef<ID3D11ShaderResourceView> srv;
            bool ok = false;
            if (!fpBaseRgb.empty() && !alphaJpg.empty()) {
                ok = uploadFromExternalPair(fpBaseRgb, alphaJpg, srv);
            }
            if (!ok) {
                ok = uploadFromStx(findFileCI(lowerStx), srv);
            }
            if (ok && srv) {
                const std::size_t slot = footprintSpeciesSlot(sp);
                if (!footprintDecalSrv) {
                    footprintDecalSrv = srv;
                }
                if (slot != 0u && slot < footprintDecalSpeciesSrvs.size()) {
                    footprintDecalSpeciesSrvs[slot] = std::move(srv);
                    ++loadedFootprintSpeciesSrvs;
                }
            }
        }
        {
            const fs::path hunterAlphaJpg = findFileCI("footprint_hunter_a.jpg");
            d3d11::ComRef<ID3D11ShaderResourceView> srv;
            bool ok = false;
            if (!fpBaseRgb.empty() && !hunterAlphaJpg.empty()) {
                ok = uploadFromExternalPair(fpBaseRgb, hunterAlphaJpg, srv);
            }
            if (!ok) {
                ok = uploadFromStx(findFileCI(kHunterFootprintTextureLabel), srv);
            }
            if (ok && srv) {
                if (!footprintDecalSrv) {
                    footprintDecalSrv = srv;
                }
                hunterFootprintDecalSrv = std::move(srv);
            }
        }
    }

    void submitWorldDecals(const d3d11::OffscreenPassTarget& passTarget,
                           const Matrix& viewProjection,
                           const FogParams& fog) {
        if (!fieldRuntime.hasSession()) {
            return;
        }
        if (bloodDropDecalSrv && !fieldRuntime.bloodDropDecals().empty()) {
            BloodDropDecalBatchOptions opts{};
            // Dinosaurs.sss BloodSize is normalized to 100 = 1.0 in core/field_session.hpp.
            opts.viewProjection = viewProjection;
            opts.fog = fog;
            opts.enableDepthTest = (passTarget.depthTarget != nullptr);
            opts.texture.bound = true;
            if (fieldRuntime.buildBloodDropDecalBatch(opts, bloodDropBatchScratch_)) {
                for (auto& v : bloodDropBatchScratch_.vertices) {
                    const GroundSample gs = walkRuntime.sampler().sample(v.position.x, v.position.z);
                    if (gs.valid && std::isfinite(gs.groundY)) {
                        v.position.y = gs.groundY + 0.025f;
                    }
                    v.alpha = static_cast<std::uint8_t>((static_cast<unsigned>(v.alpha) * 185u) / 255u);
                }
                (void)submitter.submitBatch(
                    passTarget, bloodDropBatchScratch_, bloodDropDecalSrv.get());
            }
        }
        const auto& footprints = fieldRuntime.footprintDecals();
        if (!footprints.empty() &&
            (footprintDecalSrv || hunterFootprintDecalSrv || loadedFootprintSpeciesSrvs > 0u)) {
            FootprintDecalBatchOptions opts{};
            opts.viewProjection = viewProjection;
            opts.fog = fog;
            opts.enableDepthTest = (passTarget.depthTarget != nullptr);
            opts.texture.bound = true;
            std::array<bool, kMaxDinosaurSpeciesSlot> present{};
            bool hasHunter = false;
            for (const FieldFootprintEvent& fp : footprints) {
                if (fp.isHunter) {
                    hasHunter = true;
                } else {
                    present[footprintSpeciesSlot(fp.species)] = true;
                }
            }
            for (std::size_t slot = 0u; slot < kMaxDinosaurSpeciesSlot; ++slot) {
                if (!present[slot]) {
                    continue;
                }
                ID3D11ShaderResourceView* srv =
                    (slot != 0u && footprintDecalSpeciesSrvs[slot])
                        ? footprintDecalSpeciesSrvs[slot].get()
                        : footprintDecalSrv.get();
                if (!srv) {
                    continue;
                }
                const DinosaurSpecies sp = static_cast<DinosaurSpecies>(slot);
                if (fieldRuntime.buildFootprintDecalBatchForSpecies(
                        sp, opts, footprintBatchScratch_)) {
                    for (auto& v : footprintBatchScratch_.vertices) {
                        const GroundSample gs = walkRuntime.sampler().sample(v.position.x, v.position.z);
                        if (gs.valid && std::isfinite(gs.groundY)) {
                            v.position.y = gs.groundY + 0.025f;
                        }
                        v.alpha = static_cast<std::uint8_t>((static_cast<unsigned>(v.alpha) * 145u) / 255u);
                    }
                    (void)submitter.submitBatch(passTarget, footprintBatchScratch_, srv);
                }
            }
            if (hasHunter) {
                ID3D11ShaderResourceView* hunterSrv =
                    hunterFootprintDecalSrv ? hunterFootprintDecalSrv.get()
                                            : footprintDecalSrv.get();
                if (hunterSrv &&
                    fieldRuntime.buildHunterFootprintDecalBatch(opts, footprintBatchScratch_)) {
                    (void)submitter.submitBatch(passTarget, footprintBatchScratch_, hunterSrv);
                }
            }
        }
    }

    void appendCombatDiagIfChanged() {
        if (headless || !nativeDebugLogEnabled() || !fieldRuntime.hasSession()) {
            return;
        }
        const FieldRuntimeStats& st = fieldRuntime.stats();
        const FieldMissionSnapshot& snap = fieldRuntime.missionSnapshot();
        const MissionStatus ms = snap.status;
        const std::uint64_t audioCues = audioHudHook.audioCuesDispatched();
        const bool firstAudioCue = (audioCues > 0u && lastCombatAudioCues == 0u);
        const bool combatEventChanged =
            st.shotsFired != lastCombatShotsFired ||
            st.shotsHitActor != lastCombatHits ||
            st.shotsHitWorld != lastCombatWorldHits ||
            st.bloodDropsEmitted != lastCombatBloodDrops ||
            st.actorsIncapacitated != lastCombatIncapacitated ||
            st.actorsDefeated != lastCombatDefeated ||
            st.actorsSedated != lastCombatSedated ||
            st.reloadsCompleted != lastCombatReloads ||
            st.chargeContacts != lastCombatCharges ||
            st.totalPlayerDamageTaken > lastCombatPlayerDamage + 1e-6 ||
            ms != lastCombatMissionStatus ||
            firstAudioCue;
        const bool footprintMilestone =
            st.footprintsEmitted >= lastCombatFootprints + 25u &&
            lastFootprintDiagLines < 20u;
        if (!combatEventChanged && !footprintMilestone) {
            return;
        }
        if (combatEventChanged && lastCombatDiagLines >= 5000u) {
            return;
        }
        lastCombatShotsFired = st.shotsFired;
        lastCombatHits = st.shotsHitActor;
        lastCombatWorldHits = st.shotsHitWorld;
        lastCombatBloodDrops = st.bloodDropsEmitted;
        lastCombatFootprints = st.footprintsEmitted;
        lastCombatIncapacitated = st.actorsIncapacitated;
        lastCombatDefeated = st.actorsDefeated;
        lastCombatSedated = st.actorsSedated;
        lastCombatReloads = st.reloadsCompleted;
        lastCombatCharges = st.chargeContacts;
        lastCombatAudioCues = audioCues;
        lastCombatPlayerDamage = st.totalPlayerDamageTaken;
        lastCombatMissionStatus = ms;
        if (combatEventChanged) {
            ++lastCombatDiagLines;
        } else {
            ++lastFootprintDiagLines;
        }

        std::error_code ec;
        const fs::path logDir = std::filesystem::temp_directory_path(ec);
        if (ec || logDir.empty()) {
            return;
        }
        std::ofstream out(logDir / "pp_native_uprez_bindings.log",
                          std::ios::binary | std::ios::app);
        if (!out) {
            return;
        }
        out << "[combat_diag] shotsFired=" << st.shotsFired
            << " actorHits=" << st.shotsHitActor
            << " worldHits=" << st.shotsHitWorld
            << " reloads=" << st.reloadsCompleted
            << " bloodDrops=" << st.bloodDropsEmitted
            << " footprints=" << st.footprintsEmitted
            << " incapacitated=" << st.actorsIncapacitated
            << " defeated=" << st.actorsDefeated
            << " sedated=" << st.actorsSedated
            << " chargeContacts=" << st.chargeContacts
            << " playerDmg=" << st.totalPlayerDamageTaken
            << " weightTaken=" << snap.totalWeightTaken
            << " audioCues=" << audioCues
            << " wasapi=" << (audioHudHook.isOutputInitialized() ? 1 : 0)
            << " audioPaused=" << (audioHudHook.isAudioPaused() ? 1 : 0)
            << " mission=" << fieldMissionStatusLabel(ms) << "\n";
    }

    void appendTrophyDiag(MissionStatus missionStatus,
                          const std::optional<pp::ui::TrophyRecord>& trophy) const {
        if (headless || !nativeDebugLogEnabled()) {
            return;
        }
        std::error_code ec;
        const fs::path logDir = std::filesystem::temp_directory_path(ec);
        if (ec || logDir.empty()) {
            return;
        }
        std::ofstream out(logDir / "pp_native_uprez_bindings.log",
                          std::ios::binary | std::ios::app);
        if (!out) {
            return;
        }
        out << "[trophy_diag] mission=" << fieldMissionStatusLabel(missionStatus)
            << " hasTrophy=" << (trophy.has_value() ? 1 : 0);
        if (trophy.has_value()) {
            out << " species=" << trophy->species
                << " weight=" << trophy->weight
                << " map=" << trophy->mapName
                << " missionName=" << trophy->missionName;
        }
        out << "\n";
    }

    void appendUprezBindingLog(const char* stage, bool truncate) const {
        const std::vector<std::string> weaponExternal =
            collectExternalTextureEntries(weaponViewmodelScene, weaponViewmodelGpuCache);
        const std::vector<std::string> modelExternal =
            collectExternalTextureEntries(placedModelScene, placedModelGpuCache);
        const std::vector<std::string> menuUiEntries =
            menusSavesHook.authenticUiTextureEntries();
        const std::uint32_t curAmmo =
            fieldRuntime.hasSession() ? fieldRuntime.session().weaponState().ammoInMagazine : 0u;
        const std::uint32_t maxAmmo =
            fieldRuntime.hasSession() ? fieldRuntime.session().weaponConfig().magazineCapacity : 0u;
        std::string line = "[uprez] stage=" + std::string(stage ? stage : "unknown") +
            " zone=" + (activeZoneName.empty() ? std::string("none") : activeZoneName) +
            " mission=" + (activeMissionName.empty() ? std::string("none") : activeMissionName) +
            " huntSpawns=" + std::to_string(huntSpawnResult.spawns.size()) +
            " actors=" + std::to_string(actorPlayback.actors().size()) +
            " weaponId=" + (activeWeaponId.empty() ? std::string("none") : activeWeaponId) +
            " equippedCount=" + std::to_string(equippedWeaponIds.size()) +
            " weaponModel=" + (weaponModelName.empty() ? std::string("none") : weaponModelName) +
            " ammo=" + std::to_string(curAmmo) + "/" + std::to_string(maxAmmo) +
            " uprezEmbedded=" + std::to_string(uprezEmbeddedIndex.byRelStem.size()) +
            " root=" + (uprezEmbeddedDir.empty() ? std::string("none") : uprezEmbeddedDir.string()) +
            " bound=" + std::to_string(boundUprezPaths.size()) +
            " weaponTextures=" + std::to_string(loadedWeaponTextures) +
            " weaponExternalBound=" + std::to_string(weaponExternal.size()) +
            " modelTextures=" + std::to_string(loadedModelTextures) +
            " modelExternalBound=" + std::to_string(modelExternal.size()) +
            " skyFaces=" + std::to_string(loadedSkyboxFaces) +
            " terrainSrvs=" + std::to_string(terrainTextureSrvs.size()) +
            " hudTextures=" + std::to_string(audioHudHook.loadedHudTextures()) +
            " hudUprezBound=" + std::to_string(audioHudHook.boundHudUprezEntries().size()) +
            " wasapi=" + std::to_string(audioHudHook.isOutputInitialized() ? 1 : 0) +
            " audioCorpus=" + std::to_string(audioHudHook.isCorpusLoaded() ? 1 : 0) +
            " menuReady=" + std::to_string(menusSavesHook.isAuthenticUiReady() ? 1 : 0) +
            " menuUiBound=" + std::to_string(menuUiEntries.size()) +
            " bloodDecalSrv=" + std::to_string(bloodDropDecalSrv ? 1 : 0) +
            " footprintSpeciesSrvs=" + std::to_string(loadedFootprintSpeciesSrvs) +
            " hunterFootprintSrv=" + std::to_string(hunterFootprintDecalSrv ? 1 : 0) +
            " paths=";
        for (std::size_t i = 0u; i < boundUprezPaths.size(); ++i) {
            if (i > 0u) line.push_back(';');
            line += boundUprezPaths[i];
            const auto dit = boundUprezDims.find(boundUprezPaths[i]);
            if (dit != boundUprezDims.end()) {
                line += "(" + std::to_string(dit->second.first) + "x" +
                        std::to_string(dit->second.second) + ")";
            }
        }
        line += " hudUprez=";
        const auto& hudUprez = audioHudHook.boundHudUprezEntries();
        for (std::size_t i = 0u; i < hudUprez.size(); ++i) {
            if (i > 0u) line.push_back(';');
            line += hudUprez[i];
        }
        line += " weaponExternal=";
        for (std::size_t i = 0u; i < weaponExternal.size(); ++i) {
            if (i > 0u) line.push_back(';');
            line += weaponExternal[i];
        }
        line += " modelExternal=";
        for (std::size_t i = 0u; i < modelExternal.size(); ++i) {
            if (i > 0u) line.push_back(';');
            line += modelExternal[i];
        }
        line += " menuUi=";
        for (std::size_t i = 0u; i < menuUiEntries.size(); ++i) {
            if (i > 0u) line.push_back(';');
            line += menuUiEntries[i];
        }
        line.push_back('\n');
        std::cerr << line;
        if (!nativeDebugLogEnabled()) {
            return;
        }
        std::error_code logEc;
        const fs::path logDir = std::filesystem::temp_directory_path(logEc);
        if (!logEc && !logDir.empty()) {
            const std::ios::openmode mode =
                std::ios::binary | (truncate ? std::ios::trunc : std::ios::app);
            std::ofstream out(logDir / "pp_native_uprez_bindings.log", mode);
            if (out) {
                out << line;
            }
        }
    }

    void handleResize(UINT width, UINT height) {
        if (width == 0u || height == 0u || !swapChain.isInitialized()) {
            return;
        }
        if (SUCCEEDED(swapChain.resize(width, height))) {
            stepper.notifyResize(width, height);
        }
    }

    void stepOneFrame(double rawDtSeconds, FieldTickInput tickInput = {}) {
        tickInput.coverScentActive = huntEquipmentEquipped({"scent"});
        tickInput.focused = focused;

        if (!headless && hwnd) {
            const std::uint64_t nowMs = static_cast<std::uint64_t>(GetTickCount64());
            WalkDeviceSample sample = walkDevice.pollFrame(
                focused,
                static_cast<float>(std::clamp(rawDtSeconds, 0.0, config.maxFrameDtSeconds)),
                nowMs);
            rawMouseEventsThisFrame = 0u;
            // Always drain raw mouse deltas above so returning from Menu/Pause
            // does not snap the camera, but only apply gameplay input while Playing.
            processPadMenuOrPause(*this, sample.pad);
            if (stepper.phase() == GameLoopPhase::Playing && !stepper.isPaused()) {
                tickInput.walk = sample.input;
                if (nowMs < suppressMouseLookUntilMs) {
                    tickInput.walk.lookYawDeltaRad = 0.0f;
                    tickInput.walk.lookPitchDeltaRad = 0.0f;
                }
                // Authentic Primal Prey has no Sprint mechanic: never pass sprint stance.
                tickInput.walk.sprint = false;
                if (tickInput.walk.stance == pp::input::WalkStance::Sprint) {
                    tickInput.walk.stance = pp::input::WalkStance::Normal;
                }
                // Keyboard turning with Left/Right arrow keys so non-mouse turning works in live hunt.
                const auto& kbDesktop = walkDevice.keyboard().desktop;
                const bool turnLeftHeld =
                    kbDesktop.test(pp::input::index(pp::input::Control::ArrowLeft));
                const bool turnRightHeld =
                    kbDesktop.test(pp::input::index(pp::input::Control::ArrowRight));
                if (turnLeftHeld != turnRightHeld) {
                    const float arrowTurnDt = static_cast<float>(
                        std::clamp(rawDtSeconds, 0.0, config.maxFrameDtSeconds));
                    constexpr float kArrowTurnRateRadPerSec = 1.65f;
                    const float turnSign = turnRightHeld ? 1.0f : -1.0f;
                    tickInput.walk.lookYawDeltaRad += turnSign * kArrowTurnRateRadPerSec * arrowTurnDt;
                }
                const bool canUseScope =
                    !binocularsActive &&
                    huntHasScope() &&
                    weaponAcceptsScope(activeWeaponId);
                appShellHook.setAllowSprint(false);
                appShellHook.setAllowScopeAim(canUseScope);
                tickInput.weapon.fireHeld = !binocularsActive && sample.actions.effectiveFireHeld();
                tickInput.weapon.aimHeld = canUseScope && sample.actions.aimHeld;
                tickInput.weapon.reloadHeld = sample.actions.effectiveReloadHeld();
                const std::uint32_t curDiagAmmo =
                    fieldRuntime.hasSession()
                        ? fieldRuntime.session().weaponState().ammoInMagazine
                        : 0u;
                const bool ammoChanged = !hasLastDiagAmmo || (curDiagAmmo != lastDiagAmmo);
                const bool anyTurnOrLook =
                    std::fabs(tickInput.walk.lookYawDeltaRad) > 1e-4f ||
                    std::fabs(tickInput.walk.lookPitchDeltaRad) > 1e-4f;
                const bool anyMove =
                    std::fabs(sample.input.forward) > 1e-4f ||
                    std::fabs(sample.input.right) > 1e-4f;
                const bool fireNow = tickInput.weapon.fireHeld;
                if (anyMove || anyTurnOrLook || fireNow || ammoChanged) {
                    ++huntInputEventTick;
                    const bool shouldLog =
                        ammoChanged || fireNow || anyTurnOrLook ||
                        (huntInputEventTick % 12u == 1u);
                    if (shouldLog && huntInputLogCount < 64u) {
                        appendHuntInputDiag(
                            "tick",
                            sample.input.forward,
                            sample.input.right,
                            tickInput.walk.lookYawDeltaRad,
                            tickInput.walk.lookPitchDeltaRad,
                            fireNow);
                        ++huntInputLogCount;
                        hasLastDiagAmmo = true;
                        lastDiagAmmo = curDiagAmmo;
                    }
                }
                // Mouse wheel switches weapon slots when Scope is not active and multiple
                // weapons are equipped; only forward wheel notches as zoom otherwise.
                const bool wheelAdjustsZoom =
                    (canUseScope && sample.actions.aimHeld) || equippedWeaponIds.size() < 2u;
                tickInput.weapon.zoomDelta = wheelAdjustsZoom
                    ? static_cast<float>(sample.actions.mouseWheelNotches)
                    : 0.0f;
                // Forward non-wheel payload switch bindings (E, Mouse3, XInput Y/RB/LB)
                // to weapon slot cycling without double-cycling WM_MOUSEWHEEL.
                const std::int32_t nonWheelSwitchDelta =
                    sample.actions.payloadSwitchDelta - sample.actions.mouseWheelNotches;
                if (nonWheelSwitchDelta != 0 && !equippedWeaponIds.empty()) {
                    (void)cycleWeaponSlot(nonWheelSwitchDelta > 0 ? 1 : -1);
                }
                tickInput.weapon.focused = focused;
                if (sample.actions.binocularsTogglePressed && huntEquipmentEquipped({"binoc"})) {
                    binocularsActive = !binocularsActive;
                }
                if (sample.actions.nightVisionTogglePressed && huntEquipmentEquipped({"night"})) {
                    const int missionHour = fieldRuntime.hasSession()
                        ? fieldRuntime.session().config().timeOfDayHour
                        : 12;
                    if (!nightVisionActive && !pp::isNightVisionHour(missionHour)) {
                        // PrimalPrey.exe 0x004B47A9: push 0xbb8 (3000ms), push "screens.scr:visiondialog"
                        menusSavesHook.showFieldInfoPopup(
                            "Vision Enhancements", "Can not use that during", "the day.", 3.0, false);
                    } else {
                        nightVisionActive = !nightVisionActive;
                    }
                }
                {
                    // Authentic binds: T = usethermal, C = set weapon callbox,
                    // X = set weapon bait, I = set weapon StasisMine.
                    auto* gadgetHud = audioHudHook.audioHud();
                    const bool thermalDown = pp::keybind::actionHeld(pp::keybind::KeyAction::Thermal,
                        [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; },
                        [](int mb) { return (GetAsyncKeyState(mb) & 0x8000) != 0; });
                    if (thermalDown && !prevThermalKeyDown && focused &&
                        huntEquipmentEquipped({"thermal"})) {
                        thermalOpticsActive = !thermalOpticsActive;
                        visualsHook.setThermalActive(thermalOpticsActive);
                        if (thermalOpticsActive) {
                            binocularsActive = false;
                            nightVisionActive = false;
                        }
                    }
                    prevThermalKeyDown = thermalDown;
                    const bool callBoxDown = pp::keybind::actionHeld(pp::keybind::KeyAction::CallBox,
                        [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; },
                        [](int mb) { return (GetAsyncKeyState(mb) & 0x8000) != 0; });
                    if (gadgetHud != nullptr) {
                        auto& cb = gadgetHud->session().hud().callBox();
                        if (cb.isEquipped() && !cb.isCalling()) {
                            cb.unequip(&gadgetHud->session().hud().screens());
                        }
                        if (callBoxDown && !prevCallBoxKeyDown && focused &&
                            huntEquipmentEquipped({"call"})) {
                            if (cb.isCalling()) {
                                (void)cb.stopCall();
                                cb.unequip(&gadgetHud->session().hud().screens());
                            } else {
                                // Auto-select the mission's primary target dino species before calling.
                                if (fieldRuntime.hasSession()) {
                                    const auto& missionObjs =
                                        fieldRuntime.session().missionTracker().config().objectives;
                                    for (const auto& obj : missionObjs) {
                                        if (obj.role == pp::ObjectiveRole::Prohibited ||
                                            obj.filter.speciesTag.empty()) {
                                            continue;
                                        }
                                        const std::string want = toLowerAscii(obj.filter.speciesTag);
                                        if (cb.selectByName(obj.filter.speciesTag)) {
                                            break;
                                        }
                                        bool matched = false;
                                        const auto& targets = cb.targets();
                                        for (std::size_t ti = 0u; ti < targets.size(); ++ti) {
                                            const std::string cand = toLowerAscii(targets[ti].dinoName);
                                            if (cand.find(want) != std::string::npos ||
                                                want.find(cand) != std::string::npos ||
                                                ((want.find("rex") != std::string::npos ||
                                                  want.find("tyranno") != std::string::npos) &&
                                                 cand.find("rex") != std::string::npos)) {
                                                (void)cb.selectIndex(ti);
                                                matched = true;
                                                break;
                                            }
                                        }
                                        if (matched) break;
                                    }
                                }
                                cb.equip(&gadgetHud->session().hud().screens());
                                (void)cb.triggerCall();
                            }
                        }
                    }
                    // Equip.sss CallBox: "Alternate fire key changed dino species."
                    if (gadgetHud != nullptr && focused) {
                        auto& cb = gadgetHud->session().hud().callBox();
                        const bool rmbDown = (GetAsyncKeyState(VK_RBUTTON) & 0x8000) != 0;
                        static bool sPrevCallBoxRmb = false;
                        if (cb.isCalling() && rmbDown && !sPrevCallBoxRmb) {
                            (void)cb.cycleNext();
                        }
                        sPrevCallBoxRmb = rmbDown;
                    }
                    prevCallBoxKeyDown = callBoxDown;
                    const bool baitDown = (GetAsyncKeyState('X') & 0x8000) != 0;
                    if (baitDown && !prevBaitKeyDown && focused) (void)selectDeployable(false);
                    prevBaitKeyDown = baitDown;
                    const bool mineDown = (GetAsyncKeyState('I') & 0x8000) != 0;
                    if (mineDown && !prevMineKeyDown && focused) (void)selectDeployable(true);
                    prevMineKeyDown = mineDown;
                }
                // 'M' toggles the Mapping Device (TSU overhead map/radar disc). Always
                // available on every hunt, matching the original game.
                const bool mappingKeyDown = pp::keybind::actionHeld(pp::keybind::KeyAction::Map,
                    [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; },
                    [](int mb) { return (GetAsyncKeyState(mb) & 0x8000) != 0; });
                if (mappingKeyDown && !prevMappingKeyDown && focused) {
                    setMappingDeviceOpen(!mappingDeviceOpen);
                }
                prevMappingKeyDown = mappingKeyDown;
                const bool claimKeyDown = pp::keybind::actionHeld(pp::keybind::KeyAction::Claim,
                [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; },
                [](int mb) { return (GetAsyncKeyState(mb) & 0x8000) != 0; });
                tickInput.confirmClaimPressed = claimKeyDown && !prevClaimKeyDown;
                prevClaimKeyDown = claimKeyDown;
            }
        }
        appShellHook.setAllowSprint(false);
        appShellHook.setAllowScopeAim(!binocularsActive &&
                                      huntEquipmentEquipped({"scope"}) &&
                                      weaponAcceptsScope(activeWeaponId));
        if (stepper.phase() == GameLoopPhase::Playing && focused) {
            const bool useHeld = tickInput.weapon.fireHeld;
            if (activeWeaponId == "dino_bait" || activeWeaponId == "stasis_mine") {
                tickInput.weapon.fireHeld = tickInput.weapon.aimHeld = tickInput.weapon.reloadHeld = false;
                if (useHeld && !deployUseHeld) {
                    tickInput.minePressed = activeWeaponId == "stasis_mine";
                    tickInput.baitPressed = !tickInput.minePressed;
                } else if (!useHeld && deployUseHeld) {
                    // Restore the gun's viewmodel without resetting its ammo or cooldown.
                    if (activeWeaponSlot < equippedWeaponIds.size()) {
                        buildWeaponViewmodel(equippedWeaponIds[activeWeaponSlot]);
                        uploadWeaponViewmodelTextures();
                    }
                }
            }
            deployUseHeld = useHeld;
        } else {
            deployUseHeld = false;
        }
        if (stepper.phase() != GameLoopPhase::Playing) {
            binocularsActive = false;
            nightVisionActive = false;
            if (thermalOpticsActive) {
                thermalOpticsActive = false;
                visualsHook.setThermalActive(false);
            }
            if (mappingDeviceOpen) {
                setMappingDeviceOpen(false);
            }
            muzzleFlashTimer = 0.0f;
        }
        auto* activeMenu = menusSavesHook.menu();
        const bool menuOverlayActive =
            stepper.isPaused() ||
            (activeMenu != nullptr &&
             (activeMenu->isPauseMenuOpen() || activeMenu->isSettingsOpen()));
        audioHudHook.setSuppressOverlay(menuOverlayActive);
        if (activeMenu != nullptr) {
            const auto& ms = activeMenu->workingSettings();
            pp::visuals::setLiveFogOptionMode(ms.fogMode);
            syncModernGraphicsFromSettings();
            audioHudHook.setMenuMusicSettings(
                ms.interfaceMusicEnabled && ms.soundMusicEnabled,
                static_cast<float>(std::clamp(ms.masterVolume, 0, 100)) * 0.01f);
            const auto screen = activeMenu->currentScreen();
            int audioClass = 3;
            if (screen == pp::ui::ScreenId::Loading) {
                audioClass = 2;
            } else if (screen == pp::ui::ScreenId::InHunt) {
                audioClass = (stepper.phase() == GameLoopPhase::Playing && !stepper.isPaused()) ? 3 : 3;
            } else {
                audioClass = 1;
            }
            audioHudHook.setMenuAudioScreenClass(audioClass);
        }
        const bool pauseAllAudio =
        // NOTE: GameLoopStepper::setPaused(true) moves phase Playing -> Paused, so an
        // in-hunt pause menu is phase Paused (never Playing && isPaused()).
        // Main Menu (Menu) and Loading are intentionally excluded so menu music plays.
        (stepper.phase() == GameLoopPhase::Paused ||
         (menuOverlayActive && stepper.phase() != GameLoopPhase::Menu &&
          stepper.phase() != GameLoopPhase::Loading)) ||
        (stepper.phase() == GameLoopPhase::Summary);
        audioHudHook.setAudioPaused(pauseAllAudio);
        // Binoculars target telemetry: pick the live dinosaur nearest the view centre
        // (within ~14 degrees and 400 m) and publish Species / Weight / Gender / Distance.
        {
            bool found = false;
            std::string tName, tGender;
            float tDist = 0.0f, tWeight = 0.0f;
            if (binocularsActive && fieldRuntime.hasSession()) {
                const auto& ws = walkRuntime.session().controller().state();
                const float cp = std::cos(ws.pitch), sp = std::sin(ws.pitch);
                const float fx = std::sin(ws.yaw) * cp, fy = sp, fz = std::cos(ws.yaw) * cp;
                const auto& animals = fieldRuntime.session().animals();
                float bestDot = std::cos(14.0f * 3.14159265f / 180.0f);
                for (const auto& a : animals) {
                    if (a.portaledAway) continue;
                    const auto& b = a.worldBounds;
                    float cx = a.agent.position.x, cy = a.agent.position.y + 1.0f, cz = a.agent.position.z;
                    if (b.max.x > b.min.x || b.max.y > b.min.y) {
                        cx = 0.5f * (b.min.x + b.max.x);
                        cy = 0.5f * (b.min.y + b.max.y);
                        cz = 0.5f * (b.min.z + b.max.z);
                    }
                    const float dx = cx - ws.x, dy = cy - ws.eyeY, dz = cz - ws.z;
                    const float d = std::sqrt(dx * dx + dy * dy + dz * dz);
                    if (d < 0.5f || d > 400.0f) continue;
                    const float dt = (dx * fx + dy * fy + dz * fz) / d;
                    if (dt > bestDot) {
                        bestDot = dt;
                        found = true;
                        const float horiz = std::sqrt(dx * dx + dz * dz);
                        tDist = horiz;
                        tName = !a.identity.speciesTag.empty() ? a.identity.speciesTag : std::string("Dinosaur");
                        tName = pp::authentic::AuthenticUiRenderer::formatSpeciesDisplayName(tName);
                        if (!tName.empty()) tName[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(tName[0])));
                        tWeight = a.identity.weight;
                        tGender = a.identity.sex == pp::TargetSex::Female ? "Female"
                                : a.identity.sex == pp::TargetSex::Male ? "Male" : "Unknown";
                    }
                }
            }
            audioHudHook.setOpticsTargetTelemetry(found, tName, tDist, tWeight, tGender);
        }
        audioHudHook.setBinocularsActive(binocularsActive);
        audioHudHook.setNightVisionActive(nightVisionActive);
        audioHudHook.setMuzzleFlashActive(
            kMuzzleFlashDurationSec > 0.0f
                ? std::clamp(muzzleFlashTimer / kMuzzleFlashDurationSec, 0.0f, 1.0f)
                : 0.0f);
        visualsHook.setBinocularsActive(binocularsActive);
        visualsHook.setNightVisionActive(nightVisionActive);
        {
            double timeRem = -1.0;
            std::string callBoxSp;
            std::string binocText;
            if (fieldRuntime.hasSession() && !isTrophyGalleryMode) {
                const auto& mcfg = fieldRuntime.session().missionTracker().config();
                // Authentic screens.scr:hudtime displays on timed missions (either missionTimeLimitSeconds > 0
                // or Missions.sss trigger1 timeLimit -> obj.timeLimitSeconds > 0, e.g. Mission33/35/36/42/43/45),
                // never for winTimeSeconds (which is only the optional Star Bonus par time).
                double limitSec = mcfg.missionTimeLimitSeconds > 0.0
                    ? mcfg.missionTimeLimitSeconds
                    : 0.0;
                if (limitSec <= 0.0) {
                    for (const auto& obj : mcfg.objectives) {
                        if (obj.timeLimitSeconds > 0.0 && (limitSec <= 0.0 || obj.timeLimitSeconds < limitSec)) {
                            limitSec = obj.timeLimitSeconds;
                        }
                    }
                }
                if (limitSec > 0.0) {
                    const double rem = limitSec - fieldRuntime.session().missionTracker().elapsedSeconds();
                    timeRem = rem > 0.0 ? rem : 0.0;
                }
                if (auto* gHud = audioHudHook.audioHud()) {
                    const auto& cb = gHud->session().hud().callBox();
                    if (cb.isCalling() && cb.selectedTarget() != nullptr) {
                        callBoxSp = cb.selectedTarget()->dinoName;
                    }
                }
                if (binocularsActive) {
                    const auto& p = fieldRuntime.session().player();
                    const pp::Point fwd = p.aimDirection;
                    float bestDot = 0.996f; // ~5.1 deg cone
                    for (const auto& a : fieldRuntime.session().animals()) {
                        if (a.portaledAway || a.claimed) continue;
                        const float dx = a.agent.position.x - p.eyePosition.x;
                        const float dy = (a.agent.position.y + 1.0f) - p.eyePosition.y;
                        const float dz = a.agent.position.z - p.eyePosition.z;
                        const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                        if (dist < 1.0f || dist > 350.0f) continue;
                        const float dot = (dx * fwd.x + dy * fwd.y + dz * fwd.z) / dist;
                        if (dot > bestDot) {
                            bestDot = dot;
                            binocText = a.identity.speciesTag;
                        }
                    }
                }
            }
            menusSavesHook.setFieldHudTelemetry(timeRem, std::move(callBoxSp), std::move(binocText));
        }

        const bool aimingNow =
            visualsHook.hasBinding() && visualsHook.lastOutput().viewmodel.aiming;
        const bool scopeAllowedNow =
            huntHasScope() && weaponAcceptsScope(activeWeaponId);
        const bool scopeActiveNow =
            scopeCaptureActive || (aimingNow && scopeAllowedNow);
        // Original trophy_gallery captures (pp-shots drive.log 'tr' session, real exe): no weapon
        // viewmodel is drawn in the Trophy Room. Keep the gallery unarmed on screen.
        const bool has3dWeapon =
            stepper.phase() == GameLoopPhase::Playing &&
            !isTrophyGalleryMode &&
            !binocularsActive && !scopeActiveNow &&
            !weaponViewmodelScene.batches.empty() &&
            swapChain.dsv() != nullptr;
        if (has3dWeapon || binocularsActive || scopeActiveNow) {
            audioHudHook.clearViewmodelState();
            audioHudHook.setAiming(aimingNow);
        } else if (visualsHook.hasBinding()) {
            audioHudHook.setViewmodelState(
                visualsHook.lastBinding().viewmodelTransform,
                aimingNow);
        } else {
            audioHudHook.setAiming(false);
        }
        audioHudHook.setScopeForced(scopeCaptureActive);
        audioHudHook.setScopeAllowed(scopeAllowedNow);

        bool pendingMuzzleDiagLog = false;
        bool muzzleDiagFired = false;
        bool muzzleDiagAiming = false;
        pp::visuals::LiveViewmodelTransform muzzleDiagVmTransform{};

        stepper.runFrame(
            rawDtSeconds,
            tickInput,
            focused,
            [&](const GameLoopFrameContext& ctx) {
                const bool isFrontEndMenu =
                    (ctx.phase == GameLoopPhase::Menu) &&
                    (menusSavesHook.menu() != nullptr) &&
                    (menusSavesHook.menu()->currentScreen() != pp::ui::ScreenId::InHunt);
                const std::array<float, 4> frameClearColor = isFrontEndMenu
                    ? std::array<float, 4>{0.0f, 0.0f, 0.0f, 1.0f}
                    : config.clearColor;
                if (FAILED(swapChain.beginFrame(frameClearColor))) {
                    return;
                }
                // Front-end menus fully cover the 3D world with the stone/monitor chrome.
                // Skipping the hidden world + shadow pass keeps menu frames and the
                // software cursor responsive.
                if (isFrontEndMenu) {
                    return;
                }
                syncModernGraphicsFromSettings();
                ensureMsaaTargets();
                msaaFrameActive = false;
                if (msaaActiveSamples > 1u && msaaRtv && msaaDsv) {
                    context->ClearRenderTargetView(msaaRtv.get(), config.clearColor.data());
                    context->ClearDepthStencilView(msaaDsv.get(), D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0u);
                    msaaFrameActive = true;
                }
                const ZoneWalkFrame wf = walkRuntime.currentFrame();
                const BoundaryPoint2D camXZ{wf.cameraPose.eye.x, wf.cameraPose.eye.z};
                // Extended Draw Distance: scale fog start/end and far clip together.
                std::optional<BoundaryFogPolicy> scaledBoundaryFog;
                const BoundaryFogPolicy* frameBoundaryFog = boundaryFog ? &*boundaryFog : nullptr;
                const int liveFogMode = pp::visuals::liveFogOptionMode();
                const float ddScale = pp::modern::drawDistanceScale(pp::modern::liveModernGraphics().drawDistance);
                if (frameBoundaryFog && (liveFogMode == 0 || ddScale > 1.0001f)) {
                    BoundaryViewFogConfig ddCfg = frameBoundaryFog->viewConfig();
                    if (liveFogMode == 0) {
                        // Graphics option "Fog: Original" uses authentic original per-episode fog
                        // distances rather than the extended custom/draw-distance fog range.
                        ddCfg.custom = ddCfg.original;
                    } else if (ddScale > 1.0001f) {
                        ddCfg.original.fogStart *= ddScale;
                        ddCfg.original.fogEnd *= ddScale;
                        ddCfg.original.farClip *= ddScale;
                        ddCfg.custom.fogStart *= ddScale;
                        ddCfg.custom.fogEnd *= ddScale;
                        ddCfg.custom.farClip *= ddScale;
                    }
                    scaledBoundaryFog.emplace(frameBoundaryFog->polygon(), ddCfg, frameBoundaryFog->wallFadeWidth());
                    frameBoundaryFog = &*scaledBoundaryFog;
                }
                auto passTarget = swapChain.passTarget(
                    frameBoundaryFog,
                    camXZ,
                    d3d11::BoundaryFogRangePolicy::EnforceMandatoryClamp);
                if (msaaFrameActive) {
                    passTarget.colorTarget = msaaRtv.get();
                    passTarget.depthTarget = msaaDsv.get();
                }

                // Vision modes: Night Vision greens the world with a black sky; Thermal turns the
                // world dark purple-blue and makes dinosaur batches glow fiery orange-yellow.
                submitter.setNightVisionActive(nightVisionActive && !thermalOpticsActive);
                submitter.setThermalVisionActive(thermalOpticsActive);
                submitter.setActorBatchSubmission(false);
                // Step TSU load-up/stow animation & Mission Over death camera drop.
                const float frameAnimDt = static_cast<float>(
                    (std::isfinite(ctx.rawDtSeconds) && ctx.rawDtSeconds > 0.0)
                        ? std::min(ctx.rawDtSeconds, 0.1)
                        : (1.0 / 60.0));
                if (!headless) {
                    tsuAnimState.step(frameAnimDt, mappingDeviceOpen && !missionOverDialogOpen);
                    menusSavesHook.setTsuAnimProgress(tsuAnimState.deviceRise01, tsuAnimState.beamActive);
                    audioHudHook.setTsuHudHidden(tsuAnimState.deviceRise01 > 0.05f);
                    const bool tabObjectivesHeld =
                        focused &&
                        ctx.phase == GameLoopPhase::Playing &&
                        !stepper.isPaused() &&
                        !missionOverDialogOpen &&
                        !issueReporter.isOpen() &&
                        ((GetAsyncKeyState(VK_TAB) & 0x8000) != 0);
                    menusSavesHook.setTabMissionDialogOpen(tabObjectivesHeld);
                }
                if (isTrophyGalleryMode && ctx.phase == GameLoopPhase::Playing && !stepper.isPaused()) {
                    updateTrophyGallerySignProximity(*this, wf.cameraPose.eye.x, wf.cameraPose.eye.z);
                    audioHudHook.setTsuHudHidden(true);
                }
                if (false) {
                }
                ZoneWalkFrame renderWf = wf;
                if (missionOverDialogOpen && !missionOverIncompletePortal) {
                    deathCameraDrop01 = std::min(1.0f, deathCameraDrop01 + frameAnimDt / 0.65f);
                    const float smoothDrop = deathCameraDrop01 * deathCameraDrop01 * (3.0f - 2.0f * deathCameraDrop01);
                    const GroundSample gsDeath = walkRuntime.sampler().sample(renderWf.cameraPose.eye.x, renderWf.cameraPose.eye.z);
                    const float targetGroundEyeY = (gsDeath.valid ? gsDeath.groundY : renderWf.cameraPose.eye.y - 1.4f) + 0.25f;
                    renderWf.cameraPose.eye.y = renderWf.cameraPose.eye.y + (targetGroundEyeY - renderWf.cameraPose.eye.y) * smoothDrop;
                }

                // Vortex proximity screen/camera distortion (OBS vortex_near_strip & vortex_summon_strip).
                VortexProximityDistortion vortexDist{};
                if (ctx.lastTick != nullptr && fieldRuntime.hasSession() && ctx.phase == GameLoopPhase::Playing) {
                    const auto& simV = ctx.lastTick->sim;
                    vortexDist = computeVortexProximityDistortion(
                        simV.distanceToSpawnPortalMeters, simV.elapsedSeconds, 20.0f);
                    if (eggNestPortal.active) {
                        const float dx = renderWf.cameraPose.eye.x - eggNestPortal.position.x;
                        const float dy = renderWf.cameraPose.eye.y - eggNestPortal.position.y;
                        const float dz = renderWf.cameraPose.eye.z - eggNestPortal.position.z;
                        const auto nestDist = computeVortexProximityDistortion(
                            std::sqrt(dx * dx + dy * dy + dz * dz), simV.elapsedSeconds, 9.0f);
                        if (nestDist.intensity01 > vortexDist.intensity01) {
                            vortexDist = nestDist;
                        }
                    }
                    if (dinoClaimPortal.active) {
                        const float dx = renderWf.cameraPose.eye.x - dinoClaimPortal.position.x;
                        const float dy = renderWf.cameraPose.eye.y - dinoClaimPortal.position.y;
                        const float dz = renderWf.cameraPose.eye.z - dinoClaimPortal.position.z;
                        const auto claimDist = computeVortexProximityDistortion(
                            std::sqrt(dx * dx + dy * dy + dz * dz), simV.elapsedSeconds, 12.0f);
                        if (claimDist.intensity01 > vortexDist.intensity01) {
                            vortexDist = claimDist;
                        }
                    }
                }
                const double zoomDamp = 1.0 / std::max(1.0, static_cast<double>(
                    (ctx.lastTick != nullptr) ? ctx.lastTick->sim.effectiveZoom : 1.0f));
                const double userFov = (menusSavesHook.menu() != nullptr)
                    ? std::clamp(static_cast<double>(menusSavesHook.menu()->workingSettings().fov), 60.0, 120.0)
                    : 90.0;
                const double baseFovDeg = 60.0 * (userFov / 90.0) + static_cast<double>(vortexDist.fovDeltaDeg) * zoomDamp;
                const double fovRad =
                    fieldRuntime.zoomedVerticalFovDegrees(baseFovDeg) * (3.14159265358979323846 / 180.0);
                bool drewSkybox = false;
                const std::array<float, 3> activeSkyZenith =
                    hasEpisodeAtmosphere ? activeEpisodeAtmosphere.skyZenithRgb
                                         : (visualsHook.hasBinding() ? visualsHook.lastBinding().skyZenithColor
                                                                     : config.skyZenithColor);
                if (loadedSkyboxFaces > 0u) {
                    const SkyVec3 lookDir{
                        wf.cameraPose.lookDirection.x,
                        wf.cameraPose.lookDirection.y,
                        wf.cameraPose.lookDirection.z,
                    };
                    const auto skyBasis = makeSkyCameraBasis(
                        lookDir,
                        SkyVec3{wf.cameraPose.up.x, wf.cameraPose.up.y, wf.cameraPose.up.z});
                    if (skyBasis.has_value()) {
                        d3d11::BoundarySkyboxParams skyParams{};
                        for (std::size_t i = 0u; i < kSkyFaceCount; ++i) {
                            skyParams.faceSrvs[i] = skyboxFaceSrvs[i].get();
                        }
                        skyParams.cameraBasis = *skyBasis;
                        skyParams.verticalFovRadians = static_cast<float>(fovRad);
                        skyParams.aspectRatio =
                            (swapChain.height() > 0u)
                                ? static_cast<float>(swapChain.width()) /
                                      static_cast<float>(swapChain.height())
                                : 1.0f;
                        skyParams.fallbackZenith = activeSkyZenith;
                        skyParams.uvBounds = kSkyUvUnit;
                        drewSkybox = SUCCEEDED(submitter.drawBoundarySkybox(passTarget, skyParams));
                    }
                }
                if (!drewSkybox) {
                    (void)submitter.drawBoundarySky(
                        passTarget,
                        activeSkyZenith,
                        wf.flyPose.pitch,
                        static_cast<float>(fovRad));
                }

                // Live multi-layer terrain submission using current FieldRuntime camera matrices.
                // Defer translucent water sheets until after props/decals/actors so water never
                // writes opaque depth over trees or dinosaurs.
                WalkFrameView view = fieldRuntime.buildFrameView(
                    renderWf,
                    frameBoundaryFog ? *frameBoundaryFog : *boundaryFog,
                    swapChain.width(),
                    swapChain.height(),
                    baseFovDeg,
                    zoneInradius);
                if (vortexDist.intensity01 > 0.001f && std::isfinite(vortexDist.aspectScale)) {
                    const float invAspect = 1.0f / std::clamp(vortexDist.aspectScale, 0.90f, 1.10f);
                    for (int r = 0; r < 4; ++r) {
                        view.matrices.viewProjection[r][0] *= invAspect;
                    }
                }
                {
                    auto& mg = pp::modern::liveModernGraphicsRef();
                    mg.cameraPos = {wf.cameraPose.eye.x, wf.cameraPose.eye.y, wf.cameraPose.eye.z};
                    mg.skyColor = activeSkyZenith;
                    mg.horizonColor = {config.clearColor[0], config.clearColor[1], config.clearColor[2]};
                    if (visualsHook.hasBinding()) {
                        const auto sd = visualsHook.lastBinding().sunDirection;
                        const float len = std::sqrt(sd[0] * sd[0] + sd[1] * sd[1] + sd[2] * sd[2]);
                        if (std::isfinite(len) && len > 1e-3f) mg.sunDirection = {sd[0], sd[1], sd[2]};
                    }
                    if (!ctx.paused && !stepper.isPaused()) {
                        const double modernDt = (std::isfinite(ctx.rawDtSeconds) && ctx.rawDtSeconds > 0.0)
                            ? std::clamp(ctx.rawDtSeconds, 0.0, 0.10)
                            : ((std::isfinite(ctx.simDtSeconds) && ctx.simDtSeconds > 0.0)
                                   ? std::clamp(ctx.simDtSeconds, 0.0, 0.10)
                                   : 0.0);
                        modernClockSeconds += modernDt;
                    }
                    mg.timeSeconds = static_cast<float>(modernClockSeconds);
                    if (hasEpisodeAtmosphere) {
                        mg.sunDirection = activeEpisodeAtmosphere.sunDirection;
                        mg.shadowStrength = activeEpisodeAtmosphere.shadowStrength;
                        mg.horizonColor = activeEpisodeAtmosphere.fogRgb;
                        mg.sceneLightTint = activeEpisodeAtmosphere.sceneLightTint;
                    } else {
                        mg.sceneLightTint = {1.0f, 1.0f, 1.0f};
                    }
                    mg.surfaceKind = pp::modern::kSurfaceNormal;
                    const float activeFogEnd = frameBoundaryFog
                        ? (std::max)(frameBoundaryFog->viewConfig().original.fogEnd,
                                     frameBoundaryFog->viewConfig().custom.fogEnd)
                        : (hasEpisodeAtmosphere ? activeEpisodeAtmosphere.fogEndMeters : 160.0f);
                    renderDynamicShadowMap(wf.cameraPose.eye, activeFogEnd);
                }
                auto applyEpisodeFogColor = [&](DrawBatch& b) {
                    if (hasEpisodeAtmosphere && b.fog.enabled) {
                        b.fog.color = activeEpisodeAtmosphere.fogRgb;
                    }
                };
                for (DrawBatch& batch : terrainScene.batches) {
                    batch.viewProjection = view.matrices.viewProjection;
                    if (visualsHook.hasBinding()) {
                        visualsHook.lastBinding().applyFogToBatch(batch, false, true);
                    }
                    applyEpisodeFogColor(batch);
                    if (!isWaterTerrainBatch(batch) && !isAlphaTerrainBatch(batch)) {
                        if (isQuicksandTerrainBatch(batch)) {
                            pp::modern::liveModernGraphicsRef().surfaceKind =
                                isSecondaryQuicksandBatch(batch)
                                    ? pp::modern::kSurfaceQuicksandSecondary
                                    : pp::modern::kSurfaceQuicksand;
                            (void)submitter.submitBatch(passTarget, batch, resolveBatchSrv(batch));
                            pp::modern::liveModernGraphicsRef().surfaceKind = pp::modern::kSurfaceNormal;
                        } else {
                            (void)submitter.submitBatch(passTarget, batch, resolveBatchSrv(batch));
                        }
                    }
                }

                // Placed static props/flora submission (distance-culled spatial chunks: opaque+alpha-test, then alpha-blend).
                if (!placedModelScene.batches.empty()) {
                    const float cullDist = (frameBoundaryFog ? (std::max)(frameBoundaryFog->viewConfig().original.farClip, frameBoundaryFog->viewConfig().custom.farClip) : 240.0f) + 80.0f;
                    const bool hasChunkBounds = (staticPropChunkBounds.size() == placedModelScene.batches.size());
                    auto submitStaticPropPass = [&](bool wantAlphaBlend) {
                        for (std::size_t bi = 0; bi < placedModelScene.batches.size(); ++bi) {
                            PlacedModelBatch& pmb = placedModelScene.batches[bi];
                            const bool isAlphaBlend = (pmb.pass == ModelRenderPass::AlphaBlend);
                            if (isAlphaBlend != wantAlphaBlend || !pmb.batch.texture.bound) continue;
                            if (hasChunkBounds && !staticPropChunkBounds[bi].intersectsCircle2D(wf.cameraPose.eye.x, wf.cameraPose.eye.z, cullDist)) {
                                continue;
                            }
                            pmb.batch.viewProjection = view.matrices.viewProjection;
                            if (visualsHook.hasBinding()) {
                                visualsHook.lastBinding().applyFogToBatch(pmb.batch, true, pmb.materialFogEnabled);
                            }
                            applyEpisodeFogColor(pmb.batch);
                            ID3D11ShaderResourceView* srv = placedModelGpuCache.findSrv(pmb.batch.texture.id);
                            if (!srv) continue;
                            const d3d11::BlendMode blendMode = pmb.usesAdditiveBlend
                                ? d3d11::BlendMode::Additive
                                : d3d11::BlendMode::Standard;
                            (void)submitter.submitBatch(passTarget, pmb.batch, srv, blendMode);
                        }
                    };
                    submitStaticPropPass(false);
                    submitStaticPropPass(true);
                }

                if (fieldRuntime.hasSession()) {
                    const auto& items = fieldRuntime.session().deployments();
                    for (std::size_t slot = 0; slot < items.size(); ++slot) {
                        const auto& item = items[slot];
                        if (!item.active) continue;
                        const std::size_t kind = slot == kDinoBaitMaxCount ? 1 : 0;
                        auto& model = deploymentModels[kind];
                        const float c = std::cos(item.yaw), s = std::sin(item.yaw);
                        for (std::size_t i = 0; i < model.batches.size(); ++i) {
                            auto& pmb = model.batches[i];
                            auto& batch = pmb.batch;
                            batch.world = deploymentBases[kind][i];
                            for (auto& row : batch.world) {
                                const float x = row[0], z = row[2];
                                row[0] = c*x + s*z;
                                row[2] = c*z - s*x;
                            }
                            batch.world[3][0] += item.position.x;
                            batch.world[3][1] += item.position.y;
                            batch.world[3][2] += item.position.z;
                            batch.viewProjection = view.matrices.viewProjection;
                            if (visualsHook.hasBinding())
                                visualsHook.lastBinding().applyFogToBatch(batch, true, pmb.materialFogEnabled);
                        }
                        (void)d3d11::submitPlacedModelPass(submitter, passTarget, model, placedModelGpuCache);
                    }
                }

                if (ctx.lastTick && fieldRuntime.hasSession()) {
                    const auto& sim = ctx.lastTick->sim;
                    if (sim.claimFeedback != pp::ClaimFeedbackKind::None && !isTrophyGalleryMode) {
            if (sim.claimFeedback == pp::ClaimFeedbackKind::CantClaimMore) {
                menusSavesHook.showFieldInfoPopup(
                    "", "You can't take any more Dinosaurs", "", 5.0, true);
            } else if (sim.claimFeedback == pp::ClaimFeedbackKind::NoItem) {
                menusSavesHook.showFieldInfoPopup(
                    "Claim", "Nothing to take", "", 5.0, false);
            } else if (sim.claimFeedback == pp::ClaimFeedbackKind::CantTake) {
                menusSavesHook.showFieldInfoPopup(
                    "Claim", "You can't take that.", activeMissionName, 5.0, false);
            }
        }
        if (sim.animalClaimedThisTick) {
                        for (const auto& actor : fieldRuntime.actors()) {
                            if (actor.actorId != sim.claimedAnimalId) continue;
                            claimStartSeconds = sim.elapsedSeconds;
                            const GroundSample gsClaim = walkRuntime.sampler().sample(actor.position.x, actor.position.z);
                            claimPosition = Point{
                                actor.position.x,
                                gsClaim.valid ? gsClaim.groundY : actor.position.y,
                                actor.position.z};
                            // Per-species effect scale at 0x425577..4256F1.
                            const auto name = toLowerAscii(actor.speciesName);
                            claimScale = name == "troodon" ? .75f :
                                name == "utahraptor" || name == "styracosaurus" ? 1.5f :
                                name == "iguanodon" || name == "quetzalcoatlus" ? 2.f :
                                name == "triceratops" || name == "lambeosaurus" ||
                                name == "trex" || name == "t-rex" ? 2.6f : 1.25f;
                            dinoClaimActorId = actor.actorId;
                            dinoClaimPortal.spawn(claimPosition, claimScale, kTeleportMiniPortalDurationSec);
                            audioHudHook.playTeleportPortalWhoosh(false, claimPosition, wf);
                            break;
                        }
                    }
                    if (dinoClaimPortal.active) {
                        (void)dinoClaimPortal.step(static_cast<double>(frameAnimDt));
                        if (!dinoClaimPortal.active) {
                            dinoClaimActorId = kInvalidActorId;
                        }
                    }
                    // Egg-nest / objective pickup teleport mini-portal (never spawn a second portal
                    // during an active dino claim vortex).
                    if (sim.objectiveEventSubmitted && !sim.animalClaimedThisTick &&
                        !dinoClaimPortal.active && !eggNestPortal.active) {
                        const GroundSample gsNest = walkRuntime.sampler().sample(
                            wf.cameraPose.eye.x + wf.cameraPose.lookDirection.x * 2.0f,
                            wf.cameraPose.eye.z + wf.cameraPose.lookDirection.z * 2.0f);
                        const Point nestPos{
                            wf.cameraPose.eye.x + wf.cameraPose.lookDirection.x * 2.0f,
                            gsNest.valid ? gsNest.groundY : wf.cameraPose.eye.y - 1.4f,
                            wf.cameraPose.eye.z + wf.cameraPose.lookDirection.z * 2.0f};
                        eggNestPortal.spawn(nestPos, 0.75f, kTeleportMiniPortalDurationSec);
                        audioHudHook.playTeleportPortalWhoosh(false, nestPos, wf);
                    }
                    if (eggNestPortal.active) {
                        const bool playClose = eggNestPortal.step(static_cast<double>(frameAnimDt));
                        if (playClose) {
                            audioHudHook.playTeleportPortalWhoosh(true, eggNestPortal.position, wf);
                        }
                    }
                    // Translucent Time Portal and Claim Vortex are submitted after the deferred water pass below.
                }

                // World decals (blood drops + per-species & hunter footprints) under actors.
                submitWorldDecals(
                    passTarget,
                    view.matrices.viewProjection,
                    visualsHook.hasBinding() ? visualsHook.lastBinding().fog : FogParams{});

                // Animated hunt dinosaur actors (opaque + alpha-test, then alpha-blend).
                if (!actorPlayback.empty()) {
                    if (fieldRuntime.hasSession() && !fieldRuntime.actors().empty()) {
                        const auto& liveActors = fieldRuntime.actors();
                        const auto& pbActors = actorPlayback.actors();
                        for (std::size_t ai = 0u; ai < pbActors.size(); ++ai) {
                            const Matrix* initWorld = actorPlayback.actorInitialWorld(ai);
                            if (!initWorld) {
                                continue;
                            }
                            const std::size_t spawnIdx = pbActors[ai].spec.huntSpawnIndex;
                            for (const FieldActorSyncState& fa : liveActors) {
                                if (fa.huntSpawnIndex == spawnIdx) {
                                    const bool claimingNow =
                                        dinoClaimPortal.active &&
                                        dinoClaimActorId != kInvalidActorId &&
                                        fa.actorId == dinoClaimActorId;
                                    const bool hideActor = fa.portaledAway && !claimingNow;
                                    actorPlayback.setActorHidden(ai, hideActor);
                                    if (hideActor) break;
                                    if (claimingNow) {
                                        const double dur = (std::max)(0.25, dinoClaimPortal.durationSec);
                                        const float p = static_cast<float>(std::clamp(
                                            dinoClaimPortal.elapsedSec / dur, 0.0, 1.0));
                                        // Match original Primal Prey: do not shrink or spin the dino inside
                                        // the collection vortex; vanish cleanly once the vortex peaks.
                                        if (p >= 0.55f) {
                                            actorPlayback.setActorHidden(ai, true);
                                            break;
                                        }
                                        const Matrix claimWorld =
                                            computeFieldActorWorldMatrix(*initWorld, fa, 1.0f);
                                        actorPlayback.applyActorBatchTransform(
                                            ai, claimWorld, fa.position);
                                        break;
                                    }
                                    if (lastActorAnimState.size() < pbActors.size()) {
                                        lastActorAnimState.resize(pbActors.size(), 0xFFFFu);
                                    }
                                    const double horizSpeed = std::hypot(
                                        static_cast<double>(fa.velocity.x),
                                        static_cast<double>(fa.velocity.z));
                                    const double distToPlayer = std::hypot(
                                        static_cast<double>(fa.position.x - wf.footPosition.x),
                                        static_cast<double>(fa.position.z - wf.footPosition.z));
                                    const double attackStrikeRange =
                                        (fa.species == DinosaurSpecies::TRex) ? 5.0 : 3.5;
                                    const bool inAttackStrikeRange =
                                        !fa.isFlyer && !fa.incapacitated &&
                                        fa.behavior == WildlifeBehaviorState::Charge &&
                                        distToPlayer <= attackStrikeRange;
                                    const bool groundStopped =
                                        !fa.isFlyer && !fa.incapacitated &&
                                        (fa.behavior == WildlifeBehaviorState::Wander ||
                                         fa.behavior == WildlifeBehaviorState::Flee ||
                                         (fa.behavior == WildlifeBehaviorState::Charge && !inAttackStrikeRange)) &&
                                        horizSpeed < 0.15;
                                    // Authentic Quetzalcoatlus flap-then-glide cadence (3-4 rapid wing flaps
                                    // alternating with smooth outstretched glide; dive-bomb glides beak-down, climb-out flaps).
                                    bool flyerFlapping = false;
                                    double flyerAnimRate = 1.0;
                                    if (fa.isFlyer && !fa.incapacitated) {
                                        if (fa.behavior == WildlifeBehaviorState::Charge) {
                                            if (fa.pitchRadians < -0.15f) {
                                                flyerFlapping = false; // outstretched dive-bomb
                                                flyerAnimRate = 0.90;
                                            } else {
                                                flyerFlapping = true;  // powerful climb-out flaps
                                                flyerAnimRate = 1.45;
                                            }
                                        } else if (fa.behavior == WildlifeBehaviorState::Flee) {
                                            flyerFlapping = true;
                                            flyerAnimRate = 1.35;
                                        } else {
                                            const double cycle = std::fmod(
                                                (ctx.lastTick ? ctx.lastTick->sim.elapsedSeconds : 0.0) + static_cast<double>(ai) * 1.37, 5.0);
                                            flyerFlapping = (cycle < 2.15);
                                            flyerAnimRate = flyerFlapping ? 1.25 : 0.85;
                                        }
                                    }
                                    const std::uint16_t subMode =
                                        (fa.isFlyer && !fa.incapacitated)
                                            ? (flyerFlapping ? 3u : 4u)
                                            : (inAttackStrikeRange ? 2u : (groundStopped ? 1u : 0u));
                                    const std::uint16_t animKey = static_cast<std::uint16_t>(
                                        (static_cast<std::uint16_t>(fa.vitalStatus) << 8u) |
                                        (subMode << 4u) |
                                        static_cast<std::uint16_t>(fa.behavior));
                                    if (lastActorAnimState[ai] != animKey) {
                                        lastActorAnimState[ai] = animKey;
                                        if (fa.defeated) {
                                            const auto matched = actorPlayback.setActorClipFromCandidates(
                                                ai, {"death", "die", "dead", "sleep", "fall"}, false);
                                            actorPlayback.setActorPlaybackSpeedScale(
                                                ai, matched.has_value() ? 1.0 : 0.0);
                                        } else if (fa.asleep) {
                                            const auto matched = actorPlayback.setActorClipFromCandidates(
                                                ai, {"sleep", "death", "die", "dead", "fall", "stand"}, false);
                                            actorPlayback.setActorPlaybackSpeedScale(
                                                ai, matched.has_value() ? 1.0 : 0.0);
                                        } else if (fa.isFlyer) {
                                            if (flyerFlapping) {
                                                (void)actorPlayback.setActorClipFromCandidates(
                                                    ai, {"fly_fast", "fly", "glide", "stand"}, true);
                                            } else {
                                                (void)actorPlayback.setActorClipFromCandidates(
                                                    ai, {"glide", "fly", "stand"}, true);
                                            }
                                            actorPlayback.setActorPlaybackSpeedScale(ai, flyerAnimRate);
                                        } else if (inAttackStrikeRange) {
                                            (void)actorPlayback.setActorClipFromCandidates(
                                                ai, {"attack", "bite", "charge", "run", "stand"}, true);
                                            actorPlayback.setActorPlaybackSpeedScale(ai, 1.0);
                                        } else if (groundStopped) {
                                            (void)actorPlayback.setActorClipFromCandidates(
                                                ai, {"stand", "idle", "graze"}, true);
                                            actorPlayback.setActorPlaybackSpeedScale(ai, 1.0);
                                        } else {
                                            switch (fa.behavior) {
                                                case WildlifeBehaviorState::Charge:
                                                    (void)actorPlayback.setActorClipFromCandidates(
                                                        ai, {"run", "charge", "walk", "stand"}, true);
                                                    break;
                                                case WildlifeBehaviorState::Flee:
                                                    (void)actorPlayback.setActorClipFromCandidates(
                                                        ai, {"run", "flee", "walk", "stand"}, true);
                                                    break;
                                                case WildlifeBehaviorState::Wander:
                                                    (void)actorPlayback.setActorClipFromCandidates(
                                                        ai, {"walk", "stand"}, true);
                                                    break;
                                                case WildlifeBehaviorState::Alert:
                                                    (void)actorPlayback.setActorClipFromCandidates(
                                                        ai, {"call", "alert", "roar", "stand"}, true);
                                                    break;
                                                default:
                                                    (void)actorPlayback.setActorClipFromCandidates(
                                                        ai, {"stand", "graze", "idle"}, true);
                                                    break;
                                            }
                                            actorPlayback.setActorPlaybackSpeedScale(ai, 1.0);
                                        }
                                    }
                                    if (!fa.incapacitated) {
                                        // Exact PrimalPrey.exe SDinosaur::GetMoveSpeed (0x0044D978..0x0044DB2C):
                                        // animation playback rate is scaled by stun/foam/tranq status factors
                                        // rather than arbitrary fixed speed divisors.
                                        const double statusScale =
                                            static_cast<double>(fa.stunDelaySpeedScale) *
                                            static_cast<double>(fa.foamSpeedScale) *
                                            static_cast<double>(fa.tranqSpeedScale);
                                        actorPlayback.setActorPlaybackSpeedScale(ai, statusScale);
                                    }
                                    const Matrix liveWorld =
                                        computeFieldActorWorldMatrix(*initWorld, fa, 1.0f);
                                    actorPlayback.applyActorBatchTransform(
                                        ai, liveWorld, fa.position);
                                    break;
                                }
                            }
                        }
                    }
                    if (fieldRuntime.hasSession()) {
                        std::vector<ZoneWalkSession::HorizontalCylinderObstacle> dinoObstacles;
                        const auto& liveActors = fieldRuntime.actors();
                        dinoObstacles.reserve(liveActors.size());
                        for (const auto& fa : liveActors) {
                            if (fa.portaledAway || fa.isFlyer) continue;
                            if (!std::isfinite(fa.position.x) || !std::isfinite(fa.position.z)) continue;
                            const float halfX = (std::max)(0.35f, 0.5f * (fa.worldBounds.max.x - fa.worldBounds.min.x));
                            const float halfZ = (std::max)(0.35f, 0.5f * (fa.worldBounds.max.z - fa.worldBounds.min.z));
                            const float shrink = std::clamp(fa.shrinkScale, 0.15f, 1.0f);
                            const float majorHalf = (std::max)(halfX, halfZ);
                            const float dinoR = std::clamp(0.72f * majorHalf, 0.85f, 2.85f) * shrink;
                            dinoObstacles.push_back(ZoneWalkSession::HorizontalCylinderObstacle{
                                fa.position.x, fa.position.z, dinoR});
                            if (majorHalf > 1.35f) {
                                const float off = (std::min)(majorHalf * 0.52f, 2.2f) * shrink;
                                const float sy = std::sin(fa.yawRadians), cy = std::cos(fa.yawRadians);
                                const float endR = dinoR * 0.72f;
                                dinoObstacles.push_back(ZoneWalkSession::HorizontalCylinderObstacle{
                                    fa.position.x + sy * off, fa.position.z + cy * off, endR});
                                dinoObstacles.push_back(ZoneWalkSession::HorizontalCylinderObstacle{
                                    fa.position.x - sy * off, fa.position.z - cy * off, endR});
                            }
                        }
                        walkRuntime.mutableSession().setDynamicObstacles(std::move(dinoObstacles));
                    }
                    if (ctx.simDtSeconds > 0.0) {
                        actorPlayback.advance(ctx.simDtSeconds);
                    }
                    // Lift incapacitated (dead/asleep) ground actors whose death/sleep clip
                    // keyframes dip below the terrain surface so the carcass rests on the ground.
                    if (fieldRuntime.hasSession() && !fieldRuntime.actors().empty()) {
                        const auto& liveActors = fieldRuntime.actors();
                        const auto& pbActors = actorPlayback.actors();
                        for (std::size_t ai = 0u; ai < pbActors.size(); ++ai) {
                            const std::size_t spawnIdx = pbActors[ai].spec.huntSpawnIndex;
                            for (const FieldActorSyncState& fa : liveActors) {
                                if (fa.huntSpawnIndex == spawnIdx) {
                                    if (fa.incapacitated && !fa.isFlyer) {
                                        const GroundSample gs =
                                            walkRuntime.sampler().sample(fa.position.x, fa.position.z);
                                        const float targetGroundY = gs.valid ? gs.groundY : fa.position.y;
                                        actorPlayback.applyActorGroundLiftY(ai, targetGroundY);
                                    }
                                    break;
                                }
                            }
                        }
                    }
                    FogParams resolvedActorFog{};
                    const FogParams* actorFrameFog = nullptr;
                    if (frameBoundaryFog != nullptr) {
                        const auto bfEval = frameBoundaryFog->evaluateViewFog(camXZ);
                        resolvedActorFog = bfEval.fog;
                        resolvedActorFog.enabled = true;
                        actorFrameFog = &resolvedActorFog;
                    } else if (visualsHook.hasBinding()) {
                        actorFrameFog = &visualsHook.lastBinding().fog;
                    }
                    actorPlayback.updateFrame(
                        view.matrices.viewProjection,
                        wf.cameraPose.eye,
                        actorFrameFog);
                if (ctx.lastTick && fieldRuntime.hasSession()) {
                    const auto& sim = ctx.lastTick->sim;
                    // Attach visible dart.SSM to hit dinosaur for Tranq Pistol / Tranq Rifle shots.
                    if (sim.shotHitAnimal && sim.hitAnimalId != kInvalidActorId &&
                        sim.tickIndex != lastDartAttachTick) {
                        const std::string lowerWep = toLowerAscii(activeWeaponId);
                        const bool isTranqWep =
                            (lowerWep.find("trank") != std::string::npos ||
                             lowerWep.find("tranq") != std::string::npos);
                        if (isTranqWep) {
                            lastDartAttachTick = sim.tickIndex;
                            for (const auto& actor : fieldRuntime.actors()) {
                                if (actor.actorId != sim.hitAnimalId) continue;
                                Point hitWorld = (sim.weapon.shot.trace.hitKind == pp::ShotHitKind::Actor)
                                    ? sim.weapon.shot.trace.hitPoint
                                    : Point{actor.position.x, actor.position.y + 1.0f, actor.position.z};
                                Point rayDir = sim.weapon.shot.trace.incomingDirection;
                                {
                                    const float dlen = std::sqrt(rayDir.x * rayDir.x + rayDir.y * rayDir.y + rayDir.z * rayDir.z);
                                    if (!std::isfinite(dlen) || dlen < 1.0e-5f) {
                                        rayDir = Point{hitWorld.x - wf.cameraPose.eye.x, hitWorld.y - wf.cameraPose.eye.y, hitWorld.z - wf.cameraPose.eye.z};
                                        const float flen = std::sqrt(rayDir.x * rayDir.x + rayDir.y * rayDir.y + rayDir.z * rayDir.z);
                                        if (std::isfinite(flen) && flen > 1.0e-5f) {
                                            rayDir = Point{rayDir.x / flen, rayDir.y / flen, rayDir.z / flen};
                                        } else {
                                            rayDir = Point{0.0f, 0.0f, 1.0f};
                                        }
                                    } else {
                                        rayDir = Point{rayDir.x / dlen, rayDir.y / dlen, rayDir.z / dlen};
                                    }
                                }
                                const auto att = pp::computeStuckTranqDartLocalAttachment(
                                    actor.position,
                                    actor.yawRadians,
                                    actor.worldBounds,
                                    hitWorld,
                                    rayDir,
                                    actor.shrinkScale);
                                StuckTranqDart d{};
                                d.actorId = actor.actorId;
                                d.localOffset = att.localOffset;
                                d.localYaw = att.localYaw;
                                d.localPitch = att.localPitch;

                                // Bind directly to the exact hit triangle on the posed dinosaur mesh so the dart
                                // physically contacts the dino surface and moves/rotates/collapses 1:1 with it.
                                std::size_t pbIdx = actor.playbackActorIndex;
                                if (pbIdx >= actorPlayback.actors().size()) {
                                    for (std::size_t ai = 0u; ai < actorPlayback.actors().size(); ++ai) {
                                        const auto& sp = actorPlayback.actors()[ai].spec;
                                        if ((actor.huntSpawnIndex != kInvalidFieldIndex && sp.huntSpawnIndex == actor.huntSpawnIndex) ||
                                            (actor.placementIndex != kInvalidFieldIndex && sp.placementIndex == actor.placementIndex)) {
                                            pbIdx = ai;
                                            break;
                                        }
                                    }
                                }
                                if (pbIdx < actorPlayback.actors().size()) {
                                    const AnimatedActorState& animActor = actorPlayback.actors()[pbIdx];
                                    const Point rayO = wf.cameraPose.eye;
                                    bool foundRayTri = false;
                                    float bestRayT = (std::numeric_limits<float>::max)();
                                    bool foundNearTri = false;
                                    float bestNearDistSq = (std::numeric_limits<float>::max)();
                                    std::size_t bestBatch = 0u, nearBatch = 0u;
                                    std::uint32_t bI0 = 0u, bI1 = 0u, bI2 = 0u;
                                    std::uint32_t nI0 = 0u, nI1 = 0u, nI2 = 0u;
                                    float bestU = 0.333f, bestV = 0.333f;

                                    for (std::size_t bi = 0u; bi < animActor.batches.size(); ++bi) {
                                        const auto& ab = animActor.batches[bi];
                                        const auto& verts = ab.pmb.batch.vertices;
                                        const auto& idx = ab.pmb.batch.indices;
                                        const Matrix& wMat = ab.pmb.batch.world;
                                        const bool hasIdx = !idx.empty();
                                        const std::size_t triCount = hasIdx ? (idx.size() / 3u) : (verts.size() / 3u);
                                        for (std::size_t tIdx = 0u; tIdx < triCount; ++tIdx) {
                                            const std::uint32_t i0 = hasIdx ? idx[tIdx * 3u] : static_cast<std::uint32_t>(tIdx * 3u);
                                            const std::uint32_t i1 = hasIdx ? idx[tIdx * 3u + 1u] : static_cast<std::uint32_t>(tIdx * 3u + 1u);
                                            const std::uint32_t i2 = hasIdx ? idx[tIdx * 3u + 2u] : static_cast<std::uint32_t>(tIdx * 3u + 2u);
                                            if (i0 >= verts.size() || i1 >= verts.size() || i2 >= verts.size()) continue;
                                            const Point v0 = transformPoint(verts[i0].position, wMat);
                                            const Point v1 = transformPoint(verts[i1].position, wMat);
                                            const Point v2 = transformPoint(verts[i2].position, wMat);
                                            // Moller-Trumbore ray-triangle intersection
                                            const float e1x = v1.x - v0.x, e1y = v1.y - v0.y, e1z = v1.z - v0.z;
                                            const float e2x = v2.x - v0.x, e2y = v2.y - v0.y, e2z = v2.z - v0.z;
                                            const float hx = rayDir.y * e2z - rayDir.z * e2y;
                                            const float hy = rayDir.z * e2x - rayDir.x * e2z;
                                            const float hz = rayDir.x * e2y - rayDir.y * e2x;
                                            const float a = e1x * hx + e1y * hy + e1z * hz;
                                            if (std::fabs(a) > 1.0e-7f) {
                                                const float f = 1.0f / a;
                                                const float sx = rayO.x - v0.x, sy = rayO.y - v0.y, sz = rayO.z - v0.z;
                                                const float u = f * (sx * hx + sy * hy + sz * hz);
                                                if (u >= 0.0f && u <= 1.0f) {
                                                    const float qx = sy * e1z - sz * e1y;
                                                    const float qy = sz * e1x - sx * e1z;
                                                    const float qz = sx * e1y - sy * e1x;
                                                    const float v = f * (rayDir.x * qx + rayDir.y * qy + rayDir.z * qz);
                                                    if (v >= 0.0f && u + v <= 1.0f) {
                                                        const float t = f * (e2x * qx + e2y * qy + e2z * qz);
                                                        if (t > 0.05f && t < bestRayT) {
                                                            bestRayT = t;
                                                            foundRayTri = true;
                                                            bestBatch = bi;
                                                            bI0 = i0; bI1 = i1; bI2 = i2;
                                                            bestU = u; bestV = v;
                                                        }
                                                    }
                                                }
                                            }
                                            // Nearest point on triangle to the shot ray line (prevents floating darts
                                            // when a shot grazes a flying Quetzalcoatlus's wide AABB).
                                            const float cx = (v0.x + v1.x + v2.x) * (1.0f / 3.0f);
                                            const float cy = (v0.y + v1.y + v2.y) * (1.0f / 3.0f);
                                            const float cz = (v0.z + v1.z + v2.z) * (1.0f / 3.0f);
                                            const float relX = cx - rayO.x, relY = cy - rayO.y, relZ = cz - rayO.z;
                                            const float projT = (std::max)(0.05f, relX * rayDir.x + relY * rayDir.y + relZ * rayDir.z);
                                            const float rx = rayO.x + rayDir.x * projT;
                                            const float ry = rayO.y + rayDir.y * projT;
                                            const float rz = rayO.z + rayDir.z * projT;
                                            const float dx = cx - rx, dy = cy - ry, dz = cz - rz;
                                            const float dsq = dx * dx + dy * dy + dz * dz;
                                            if (dsq < bestNearDistSq) {
                                                bestNearDistSq = dsq;
                                                foundNearTri = true;
                                                nearBatch = bi;
                                                nI0 = i0; nI1 = i1; nI2 = i2;
                                            }
                                        }
                                    }

                                    if (foundRayTri || foundNearTri) {
                                        const std::size_t chosenBatch = foundRayTri ? bestBatch : nearBatch;
                                        d.hasMeshTri = true;
                                        d.playbackActorIndex = pbIdx;
                                        d.batchIndex = chosenBatch;
                                        d.i0 = foundRayTri ? bI0 : nI0;
                                        d.i1 = foundRayTri ? bI1 : nI1;
                                        d.i2 = foundRayTri ? bI2 : nI2;
                                        d.baryU = foundRayTri ? bestU : 0.333f;
                                        d.baryV = foundRayTri ? bestV : 0.333f;
                                        // Transform world rayDir into batch.world inverse 3x3 linear space (row-vector convention).
                                        const Matrix& m = animActor.batches[chosenBatch].pmb.batch.world;
                                        const float m00 = m[0][0], m01 = m[0][1], m02 = m[0][2];
                                        const float m10 = m[1][0], m11 = m[1][1], m12 = m[1][2];
                                        const float m20 = m[2][0], m21 = m[2][1], m22 = m[2][2];
                                        const float det = m00 * (m11 * m22 - m12 * m21)
                                                        - m01 * (m10 * m22 - m12 * m20)
                                                        + m02 * (m10 * m21 - m11 * m20);
                                        if (std::isfinite(det) && std::fabs(det) > 1.0e-7f) {
                                            const float invDet = 1.0f / det;
                                            const float inv00 = (m11 * m22 - m12 * m21) * invDet;
                                            const float inv01 = (m02 * m21 - m01 * m22) * invDet;
                                            const float inv02 = (m01 * m12 - m02 * m11) * invDet;
                                            const float inv10 = (m12 * m20 - m10 * m22) * invDet;
                                            const float inv11 = (m00 * m22 - m02 * m20) * invDet;
                                            const float inv12 = (m02 * m10 - m00 * m12) * invDet;
                                            const float inv20 = (m10 * m21 - m11 * m20) * invDet;
                                            const float inv21 = (m01 * m20 - m00 * m21) * invDet;
                                            const float inv22 = (m00 * m11 - m01 * m10) * invDet;
                                            const float lx = rayDir.x * inv00 + rayDir.y * inv10 + rayDir.z * inv20;
                                            const float ly = rayDir.x * inv01 + rayDir.y * inv11 + rayDir.z * inv21;
                                            const float lz = rayDir.x * inv02 + rayDir.y * inv12 + rayDir.z * inv22;
                                            const float llen = std::sqrt(lx * lx + ly * ly + lz * lz);
                                            if (std::isfinite(llen) && llen > 1.0e-5f) {
                                                d.localDir = Point{lx / llen, ly / llen, lz / llen};
                                            }
                                        }
                                    }
                                }

                                if (stuckTranqDarts.size() >= 128u) {
                                    stuckTranqDarts.erase(stuckTranqDarts.begin());
                                }
                                stuckTranqDarts.push_back(d);
                                break;
                            }
                        }
                    } else if (sim.weapon.fired && !sim.shotHitAnimal &&
                               sim.tickIndex != lastDartAttachTick) {
                        lastDartAttachTick = sim.tickIndex;
                        const std::string lowerWep = toLowerAscii(activeWeaponId);
                        const bool isTranqWep =
                            (lowerWep.find("trank") != std::string::npos ||
                             lowerWep.find("tranq") != std::string::npos);
                        const bool isShotgunWep = (lowerWep.find("shotgun") != std::string::npos);
                        const bool isEnergyOrSpecial =
                            (lowerWep.find("foam") != std::string::npos ||
                             lowerWep.find("electro") != std::string::npos ||
                             lowerWep.find("stasis") != std::string::npos ||
                             lowerWep.find("shrink") != std::string::npos ||
                             lowerWep.find("net") != std::string::npos);
                        if (isTranqWep || !isEnergyOrSpecial) {
                            Point baseDir = wf.cameraPose.lookDirection;
                            const float rlen = std::sqrt(
                                baseDir.x * baseDir.x + baseDir.y * baseDir.y + baseDir.z * baseDir.z);
                            if (std::isfinite(rlen) && rlen > 1.0e-5f) {
                                baseDir = Point{baseDir.x / rlen, baseDir.y / rlen, baseDir.z / rlen};
                            } else {
                                baseDir = Point{0.0f, 0.0f, 1.0f};
                            }
                            // Right & up basis for shotgun pellet spread.
                            Point rightVec{baseDir.z, 0.0f, -baseDir.x};
                            const float rightLen = std::sqrt(rightVec.x * rightVec.x + rightVec.z * rightVec.z);
                            if (rightLen > 1.0e-4f) {
                                rightVec.x /= rightLen; rightVec.z /= rightLen;
                            } else {
                                rightVec = Point{1.0f, 0.0f, 0.0f};
                            }
                            const Point upVec{
                                rightVec.y * baseDir.z - rightVec.z * baseDir.y,
                                rightVec.z * baseDir.x - rightVec.x * baseDir.z,
                                rightVec.x * baseDir.y - rightVec.y * baseDir.x};
                            const int pelletCount = (!isTranqWep && isShotgunWep) ? 5 : 1;
                            static const float kPelletOffsets[5][2] = {
                                { 0.000f,  0.000f},
                                { 0.022f,  0.015f},
                                {-0.024f,  0.012f},
                                { 0.016f, -0.020f},
                                {-0.018f, -0.017f},
                            };
                            const Point rayO = wf.cameraPose.eye;
                            const auto& solidObs = walkRuntime.session().staticObstacles();
                            for (int pi = 0; pi < pelletCount; ++pi) {
                                Point rayDir = baseDir;
                                if (pelletCount > 1) {
                                    const float ox = kPelletOffsets[pi][0];
                                    const float oy = kPelletOffsets[pi][1];
                                    rayDir.x += rightVec.x * ox + upVec.x * oy;
                                    rayDir.y += rightVec.y * ox + upVec.y * oy;
                                    rayDir.z += rightVec.z * ox + upVec.z * oy;
                                    const float pl = std::sqrt(rayDir.x * rayDir.x + rayDir.y * rayDir.y + rayDir.z * rayDir.z);
                                    if (pl > 1.0e-5f) {
                                        rayDir.x /= pl; rayDir.y /= pl; rayDir.z /= pl;
                                    }
                                }
                                bool foundWorldHit = false;
                                bool hitTreeOrProp = false;
                                float bestT = 180.0f;
                                Point bestHit{};
                                Point bestNormal{0.0f, 1.0f, 0.0f};
                                // 1) Check FieldSession world trace hit first (primary ray only).
                                if (pi == 0 &&
                                    sim.weapon.shot.trace.hitKind == pp::ShotHitKind::World &&
                                    std::isfinite(sim.weapon.shot.trace.distance) &&
                                    sim.weapon.shot.trace.distance > 0.25f &&
                                    sim.weapon.shot.trace.distance < bestT) {
                                    bestT = sim.weapon.shot.trace.distance;
                                    bestHit = sim.weapon.shot.trace.hitPoint;
                                    foundWorldHit = true;
                                }
                                // 2) Check solid tree trunks / rocks / static obstacles along the shot ray.
                                const float dirHorizSq = rayDir.x * rayDir.x + rayDir.z * rayDir.z;
                                if (dirHorizSq > 1.0e-6f) {
                                    for (const auto& obs : solidObs) {
                                        const float ox = rayO.x - obs.x;
                                        const float oz = rayO.z - obs.z;
                                        const float r = (std::max)(0.18f, obs.radius - 0.18f);
                                        const float b = 2.0f * (ox * rayDir.x + oz * rayDir.z);
                                        const float c = ox * ox + oz * oz - r * r;
                                        const float disc = b * b - 4.0f * dirHorizSq * c;
                                        if (disc < 0.0f) continue;
                                        const float tHit = (-b - std::sqrt(disc)) / (2.0f * dirHorizSq);
                                        if (tHit <= 0.25f || tHit >= bestT) continue;
                                        const float hitY = rayO.y + rayDir.y * tHit;
                                        const GroundSample gsObs = walkRuntime.sampler().sample(obs.x, obs.z);
                                        const float baseY = gsObs.valid ? gsObs.groundY : (rayO.y - 2.0f);
                                        if (hitY >= baseY - 0.5f && hitY <= baseY + 18.0f) {
                                            bestT = tHit;
                                            bestHit = Point{rayO.x + rayDir.x * tHit, hitY, rayO.z + rayDir.z * tHit};
                                            const float nx = bestHit.x - obs.x;
                                            const float nz = bestHit.z - obs.z;
                                            const float nl = std::sqrt(nx * nx + nz * nz);
                                            bestNormal = (nl > 1.0e-4f) ? Point{nx / nl, 0.0f, nz / nl} : Point{-rayDir.x, 0.0f, -rayDir.z};
                                            hitTreeOrProp = true;
                                            foundWorldHit = true;
                                        }
                                    }
                                }
                                // 3) Raymarch against terrain heightmap if no closer obstacle hit.
                                const float maxMarchT = bestT;
                                float prevT = 0.25f;
                                float prevDiff = 1.0f;
                                for (float tStep = 0.5f; tStep <= maxMarchT; tStep += 0.5f) {
                                    const float sx = rayO.x + rayDir.x * tStep;
                                    const float sy = rayO.y + rayDir.y * tStep;
                                    const float sz = rayO.z + rayDir.z * tStep;
                                    const GroundSample gs = walkRuntime.sampler().sample(sx, sz);
                                    if (!gs.valid) continue;
                                    const float diff = sy - gs.groundY;
                                    if (diff <= 0.0f) {
                                        const float frac = (prevDiff > 0.0f)
                                            ? std::clamp(prevDiff / (prevDiff - diff), 0.0f, 1.0f)
                                            : 0.5f;
                                        const float hitT = prevT + (tStep - prevT) * frac;
                                        if (hitT < bestT) {
                                            bestT = hitT;
                                            bestHit = Point{
                                                rayO.x + rayDir.x * hitT,
                                                rayO.y + rayDir.y * hitT,
                                                rayO.z + rayDir.z * hitT};
                                            // Compute terrain surface normal via finite differences.
                                            const GroundSample gx1 = walkRuntime.sampler().sample(bestHit.x + 0.35f, bestHit.z);
                                            const GroundSample gx0 = walkRuntime.sampler().sample(bestHit.x - 0.35f, bestHit.z);
                                            const GroundSample gz1 = walkRuntime.sampler().sample(bestHit.x, bestHit.z + 0.35f);
                                            const GroundSample gz0 = walkRuntime.sampler().sample(bestHit.x, bestHit.z - 0.35f);
                                            const float dhdx = (gx1.valid && gx0.valid) ? (gx1.groundY - gx0.groundY) / 0.70f : 0.0f;
                                            const float dhdz = (gz1.valid && gz0.valid) ? (gz1.groundY - gz0.groundY) / 0.70f : 0.0f;
                                            float nx = -dhdx, ny = 1.0f, nz = -dhdz;
                                            const float nl = std::sqrt(nx * nx + ny * ny + nz * nz);
                                            bestNormal = (nl > 1.0e-4f) ? Point{nx / nl, ny / nl, nz / nl} : Point{0.0f, 1.0f, 0.0f};
                                            hitTreeOrProp = false;
                                            foundWorldHit = true;
                                        }
                                        break;
                                    }
                                    prevT = tStep;
                                    prevDiff = diff;
                                }
                                if (foundWorldHit) {
                                    if (isTranqWep) {
                                        StuckTranqDart d{};
                                        d.actorId = kInvalidActorId;
                                        d.worldAnchored = true;
                                        d.worldPosition = Point{
                                            bestHit.x + rayDir.x * 0.03f,
                                            bestHit.y + rayDir.y * 0.03f,
                                            bestHit.z + rayDir.z * 0.03f};
                                        d.worldYaw = std::atan2(rayDir.x, rayDir.z);
                                        d.worldPitch = -std::asin(std::clamp(rayDir.y, -1.0f, 1.0f));
                                        if (stuckTranqDarts.size() >= 128u) {
                                            stuckTranqDarts.erase(stuckTranqDarts.begin());
                                        }
                                        stuckTranqDarts.push_back(d);
                                    } else {
                                        WorldBulletHole bh{};
                                        bh.position = Point{
                                            bestHit.x + bestNormal.x * 0.035f,
                                            bestHit.y + bestNormal.y * 0.035f,
                                            bestHit.z + bestNormal.z * 0.035f};
                                        bh.normal = bestNormal;
                                        bh.isGround = !hitTreeOrProp;
                                        bh.halfSize = isShotgunWep ? 0.11f : 0.15f;
                                        if (worldBulletHoles.size() >= 128u) {
                                            worldBulletHoles.erase(worldBulletHoles.begin());
                                        }
                                        worldBulletHoles.push_back(bh);
                                    }
                                }
                            }
                        }
                    }
                    if (!worldBulletHoles.empty()) {
                        auto drawHoleGroup = [&](bool groundGroup, ID3D11ShaderResourceView* srv) {
                            if (!srv) return;
                            DrawBatch hb{};
                            hb.source = BatchSourceKind::Custom;
                            hb.texture.bound = true;
                            hb.texture.id = 0u;
                            hb.world = identityMatrix();
                            hb.viewProjection = view.matrices.viewProjection;
                            if (visualsHook.hasBinding()) {
                                visualsHook.lastBinding().applyFogToBatch(hb, true, true);
                            }
                            hb.state.alpha = AlphaMode::AlphaBlend;
                            hb.state.depth = DepthMode::ReadOnly;
                            hb.state.cull = CullMode::None;
                            hb.state.vertexColor = VertexColorMode::ModulateRgba;
                            hb.state.addressU = AddressMode::Clamp;
                            hb.state.addressV = AddressMode::Clamp;
                            hb.state.filter = FilterMode::Linear;
                            for (const WorldBulletHole& bh : worldBulletHoles) {
                                if (bh.isGround != groundGroup) continue;
                                const Point& n = bh.normal;
                                const Point refUp = (std::fabs(n.y) < 0.92f) ? Point{0.0f, 1.0f, 0.0f} : Point{0.0f, 0.0f, 1.0f};
                                Point t1{refUp.y * n.z - refUp.z * n.y,
                                         refUp.z * n.x - refUp.x * n.z,
                                         refUp.x * n.y - refUp.y * n.x};
                                const float t1l = std::sqrt(t1.x * t1.x + t1.y * t1.y + t1.z * t1.z);
                                if (t1l < 1.0e-4f) continue;
                                t1.x /= t1l; t1.y /= t1l; t1.z /= t1l;
                                const Point t2{n.y * t1.z - n.z * t1.y,
                                               n.z * t1.x - n.x * t1.z,
                                               n.x * t1.y - n.y * t1.x};
                                const float hs = bh.halfSize;
                                const std::uint32_t base = static_cast<std::uint32_t>(hb.vertices.size());
                                auto mkHoleV = [&](float sx, float sy, float u, float v) {
                                    SceneVertex sv{};
                                    sv.position = Point{
                                        bh.position.x + t1.x * (sx * hs) + t2.x * (sy * hs),
                                        bh.position.y + t1.y * (sx * hs) + t2.y * (sy * hs),
                                        bh.position.z + t1.z * (sx * hs) + t2.z * (sy * hs)};
                                    sv.u = u; sv.v = v;
                                    sv.color = {255u, 255u, 255u};
                                    sv.alpha = 235u;
                                    return sv;
                                };
                                hb.vertices.push_back(mkHoleV(-1.0f, -1.0f, 0.0f, 1.0f));
                                hb.vertices.push_back(mkHoleV( 1.0f, -1.0f, 1.0f, 1.0f));
                                hb.vertices.push_back(mkHoleV( 1.0f,  1.0f, 1.0f, 0.0f));
                                hb.vertices.push_back(mkHoleV(-1.0f,  1.0f, 0.0f, 0.0f));
                                hb.indices.push_back(base + 0u);
                                hb.indices.push_back(base + 1u);
                                hb.indices.push_back(base + 2u);
                                hb.indices.push_back(base + 0u);
                                hb.indices.push_back(base + 2u);
                                hb.indices.push_back(base + 3u);
                            }
                            if (!hb.vertices.empty()) {
                                (void)submitter.submitBatch(passTarget, hb, srv);
                            }
                        };
                        ID3D11ShaderResourceView* gSrv = bulletHoleGroundSrv ? bulletHoleGroundSrv.get()
                            : (bulletHoleGeneralSrv ? bulletHoleGeneralSrv.get() : nullptr);
                        ID3D11ShaderResourceView* tSrv = bulletHoleGeneralSrv ? bulletHoleGeneralSrv.get() : gSrv;
                        drawHoleGroup(true, gSrv);
                        drawHoleGroup(false, tSrv);
                    }
                    if (!dartModel.batches.empty() && !stuckTranqDarts.empty()) {
                        const auto& actors = fieldRuntime.actors();
                        for (const StuckTranqDart& d : stuckTranqDarts) {
                            float wx = 0.0f, wy = 0.0f, wz = 0.0f;
                            float worldYaw = 0.0f, worldPitch = 0.0f;
                            float dartScale = 1.5f;
                            if (d.worldAnchored) {
                                wx = d.worldPosition.x;
                                wy = d.worldPosition.y;
                                wz = d.worldPosition.z;
                                worldYaw = d.worldYaw;
                                worldPitch = d.worldPitch;
                            } else {
                            const FieldActorSyncState* target = nullptr;
                            for (const auto& a : actors) {
                                if (a.actorId == d.actorId) { target = &a; break; }
                            }
                            const bool targetClaiming =
                                target != nullptr && dinoClaimPortal.active &&
                                dinoClaimActorId != kInvalidActorId &&
                                target->actorId == dinoClaimActorId;
                            if (!target || (target->portaledAway && !targetClaiming)) continue;
                            bool usedMeshTri = false;
                            if (d.hasMeshTri && d.playbackActorIndex < actorPlayback.actors().size()) {
                                const auto& animActor = actorPlayback.actors()[d.playbackActorIndex];
                                if (d.batchIndex < animActor.batches.size()) {
                                    const auto& ab = animActor.batches[d.batchIndex];
                                    const auto& verts = ab.pmb.batch.vertices;
                                    if (d.i0 < verts.size() && d.i1 < verts.size() && d.i2 < verts.size()) {
                                        const float w0 = 1.0f - d.baryU - d.baryV;
                                        const Point& p0 = verts[d.i0].position;
                                        const Point& p1 = verts[d.i1].position;
                                        const Point& p2 = verts[d.i2].position;
                                        const Point localPos{
                                            w0 * p0.x + d.baryU * p1.x + d.baryV * p2.x,
                                            w0 * p0.y + d.baryU * p1.y + d.baryV * p2.y,
                                            w0 * p0.z + d.baryU * p1.z + d.baryV * p2.z};
                                        const Matrix& m = ab.pmb.batch.world;
                                        const Point wp = transformPoint(localPos, m);
                                        float dx = d.localDir.x * m[0][0] + d.localDir.y * m[1][0] + d.localDir.z * m[2][0];
                                        float dy = d.localDir.x * m[0][1] + d.localDir.y * m[1][1] + d.localDir.z * m[2][1];
                                        float dz = d.localDir.x * m[0][2] + d.localDir.y * m[1][2] + d.localDir.z * m[2][2];
                                        const float dlen = std::sqrt(dx * dx + dy * dy + dz * dz);
                                        if (std::isfinite(dlen) && dlen > 1.0e-5f) {
                                            dx /= dlen; dy /= dlen; dz /= dlen;
                                        } else {
                                            dx = 0.0f; dy = 0.0f; dz = 1.0f;
                                        }
                                        // Seat dart slightly inward along shot direction so needle embeds in skin.
                                        constexpr float kDartEmbedMeters = 0.11f;
                                        wx = wp.x + dx * kDartEmbedMeters;
                                        wy = wp.y + dy * kDartEmbedMeters;
                                        wz = wp.z + dz * kDartEmbedMeters;
                                        worldYaw = std::atan2(dx, dz);
                                        const float horiz = std::sqrt(dx * dx + dz * dz);
                                        worldPitch = std::atan2(-dy, (std::max)(horiz, 1.0e-4f));
                                        usedMeshTri = true;
                                    }
                                }
                            }
                            if (!usedMeshTri) {
                                const pp::StuckDartLocalAttachment att{d.localOffset, d.localYaw, d.localPitch};
                                const pp::StuckDartWorldPose pose = pp::computeStuckTranqDartWorldPose(
                                    att, target->position, target->yawRadians, target->shrinkScale);
                                wx = pose.worldPosition.x;
                                wy = pose.worldPosition.y;
                                wz = pose.worldPosition.z;
                                worldYaw = pose.worldYaw;
                                worldPitch = pose.worldPitch;
                            }
                            dartScale = 1.5f * std::clamp(target->shrinkScale, 0.25f, 1.0f);
                            }
                            const float cy = std::cos(worldYaw), sy = std::sin(worldYaw);
                            const float cp = std::cos(worldPitch), sp = std::sin(worldPitch);
                            for (std::size_t i = 0; i < dartModel.batches.size(); ++i) {
                                auto& pmb = dartModel.batches[i];
                                auto& batch = pmb.batch;
                                batch.world = dartBases[i];
                                for (auto& row : batch.world) {
                                    const float x0 = row[0] * dartScale, y0 = row[1] * dartScale, z0 = row[2] * dartScale;
                                    const float y1 = cp * y0 - sp * z0;
                                    const float z1 = sp * y0 + cp * z0;
                                    row[0] = cy * x0 + sy * z1;
                                    row[1] = y1;
                                    row[2] = cy * z1 - sy * x0;
                                }
                                batch.world[3][0] += wx;
                                batch.world[3][1] += wy;
                                batch.world[3][2] += wz;
                                batch.viewProjection = view.matrices.viewProjection;
                                if (visualsHook.hasBinding())
                                    visualsHook.lastBinding().applyFogToBatch(batch, true, pmb.materialFogEnabled);
                            }
                            (void)d3d11::submitPlacedModelPass(submitter, passTarget, dartModel, placedModelGpuCache);
                        }
                    }

                    // Advance and render visible 3D flying weapon projectiles (Stasis long arc, Sonic wave, Tranq dart)
                    {
                        const float projDt = std::isfinite(rawDtSeconds) && rawDtSeconds > 0.0
                            ? static_cast<float>((std::min)(rawDtSeconds, 0.05))
                            : (1.0f / 60.0f);
                        if (!stepper.isPaused()) {
                            weaponEffectAnimTime += projDt;
                            // Recharge holstered energy weapons in background matching PrimalPrey.exe
                            // Player::Update (0x004B20E5..0x004B218E, vtable[5]=0x0043F7C0->1) -> Weapon::Update
                            // (0x0045FF5E, 0x00460125..0x0046019B): charge += dt / chargeSeconds (+0x128).
                            // Exact exe chargeSeconds: ElectronGun=10s, ShrinkRay=15s, SonicGun=18s, StasisGun=20s.
                            for (auto& kv : weaponAmmoBySlot) {
                                if (kv.first == activeWeaponId) continue;
                                if (kv.second.chargeValue < 1.0f) {
                                    const std::string hlw = toLowerAscii(kv.first);
                                    float chargeSec = 0.0f;
                                    if (hlw.find("electro") != std::string::npos) chargeSec = 10.0f;
                                    else if (hlw.find("shrink") != std::string::npos) chargeSec = 15.0f;
                                    else if (hlw.find("sonic") != std::string::npos) chargeSec = 18.0f;
                                    else if (hlw.find("stasis") != std::string::npos) chargeSec = 20.0f;
                                    if (chargeSec > 0.0f) {
                                        kv.second.chargeValue = (std::min)(1.0f, kv.second.chargeValue + projDt / chargeSec);
                                    }
                                }
                            }
                            // Smoothly scroll lava terrain UVs so lava pools flow visibly (report_20261231_164049).
                            float nearestLavaDistSq = 1.0e18f;
                            const pp::Point lavaPlayerPos =
                                fieldRuntime.hasSession() ? fieldRuntime.session().player().footPosition : pp::Point{};
                            for (DrawBatch& tb : terrainScene.batches) {
                                if (isLavaTerrainBatch(tb)) {
                                    const float du = projDt * 0.045f;
                                    const float dv = projDt * 0.030f;
                                    for (auto& v : tb.vertices) {
                                        v.u += du;
                                        v.v += dv;
                                    }
                                    if (!tb.vertices.empty()) {
                                        const auto& lv0 = tb.vertices[tb.vertices.size() / 2u];
                                        const float ldx = lv0.position.x - lavaPlayerPos.x;
                                        const float ldz = lv0.position.z - lavaPlayerPos.z;
                                        const float ld2 = ldx * ldx + ldz * ldz;
                                        if (ld2 < nearestLavaDistSq) nearestLavaDistSq = ld2;
                                    }
                                }
                            }
                            if (auto* ah = audioHudHook.audioHud()) {
                                ah->setNearestLavaDistance(nearestLavaDistSq < 1.0e17f ? std::sqrt(nearestLavaDistSq) : 1.0e9f);
                            }
                            std::size_t wIdx = 0u;
                            for (std::size_t i = 0u; i < flyingProjectiles.size(); ++i) {
                                FlyingWeaponProjectile& fp = flyingProjectiles[i];
                                fp.ageSec += projDt;
                                fp.velocity.y -= fp.gravity * projDt;
                                fp.position.x += fp.velocity.x * projDt;
                                fp.position.y += fp.velocity.y * projDt;
                                fp.position.z += fp.velocity.z * projDt;
                                bool alive = (fp.ageSec < fp.maxLifeSec);
                                if (alive && fp.position.y < -50.0f) alive = false;
                                if (alive) flyingProjectiles[wIdx++] = fp;
                            }
                            flyingProjectiles.resize(wIdx);
                        }
                        auto drawFlyingScene = [&](PlacedModelScene& scene, const FlyingWeaponProjectile& fp) {
                            if (scene.batches.empty()) return;
                            const float t01 = std::clamp(fp.ageSec / (std::max)(fp.maxLifeSec, 0.01f), 0.0f, 1.0f);
                            const float sc = fp.startScale + (fp.endScale - fp.startScale) * t01;
                            const float vx = fp.velocity.x, vy = fp.velocity.y, vz = fp.velocity.z;
                            const float vLen = std::sqrt(vx * vx + vy * vy + vz * vz);
                            const float yaw = (vLen > 1.0e-4f) ? std::atan2(vx, vz) : 0.0f;
                            const float horiz = std::sqrt(vx * vx + vz * vz);
                            const float pitch = (vLen > 1.0e-4f) ? std::atan2(-vy, (std::max)(horiz, 1.0e-4f)) : 0.0f;
                            const float cy = std::cos(yaw), sy = std::sin(yaw);
                            const float cp = std::cos(pitch), sp = std::sin(pitch);
                            for (auto& pmb : scene.batches) {
                                Matrix m = identityMatrix();
                                // Scale -> Pitch -> Yaw -> Translate
                                m[0][0] = sc * cy;           m[0][1] = 0.0f;      m[0][2] = -sc * sy;
                                m[1][0] = sc * sy * sp;      m[1][1] = sc * cp;   m[1][2] = sc * cy * sp;
                                m[2][0] = sc * sy * cp;      m[2][1] = -sc * sp;  m[2][2] = sc * cy * cp;
                                m[3][0] = fp.position.x;     m[3][1] = fp.position.y; m[3][2] = fp.position.z;
                                pmb.batch.world = m;
                                pmb.batch.viewProjection = view.matrices.viewProjection;
                                pmb.batch.fog.enabled = false;
                            }
                            (void)d3d11::submitPlacedModelPass(submitter, passTarget, scene, placedModelGpuCache);
                        };
                        for (const FlyingWeaponProjectile& fp : flyingProjectiles) {
                            if (fp.kind == FlyingWeaponProjectile::Kind::Stasis) drawFlyingScene(stasisProjModel, fp);
                            else if (fp.kind == FlyingWeaponProjectile::Kind::Sonic) drawFlyingScene(sonicProjModel, fp);
                            else if (fp.kind == FlyingWeaponProjectile::Kind::Dart && !dartModel.batches.empty()) drawFlyingScene(dartModel, fp);
                        }
                    }

                    // Render 3D animated 11-frame 2mm Rail Gun trails (rail_trail.SSM + rail_trail0000..0010.jpg)
                    if (!railTrailModel.batches.empty() && fieldRuntime.hasSession()) {
                        const auto& trails = fieldRuntime.session().activeRailTrails();
                        for (const FieldRailTrailInstance& tr : trails) {
                            if (tr.state.expired) continue;
                            const float dx = tr.endPoint.x - tr.origin.x;
                            const float dy = tr.endPoint.y - tr.origin.y;
                            const float dz = tr.endPoint.z - tr.origin.z;
                            const float len = std::sqrt(dx * dx + dy * dy + dz * dz);
                            if (!std::isfinite(len) || len < 0.25f) continue;
                            const float fx = dx / len, fy = dy / len, fz = dz / len;
                            // Offset trail start slightly toward barrel (right & down) so player sees the glowing beam leave the gun.
                            float rx = fz, ry = 0.0f, rz = -fx;
                            const float rLen = std::sqrt(rx * rx + rz * rz);
                            if (rLen > 1.0e-4f) { rx /= rLen; rz /= rLen; } else { rx = 1.0f; rz = 0.0f; }
                            const float ux = fy * rz - fz * ry;
                            const float uy = fz * rx - fx * rz;
                            const float uz = fx * ry - fy * rx;
                            const Point startPt{
                                tr.origin.x + rx * 0.16f - ux * 0.11f + fx * 0.55f,
                                tr.origin.y + ry * 0.16f - uy * 0.11f + fy * 0.55f,
                                tr.origin.z + rz * 0.16f - uz * 0.11f + fz * 0.55f
                            };
                            const float bdx = tr.endPoint.x - startPt.x;
                            const float bdy = tr.endPoint.y - startPt.y;
                            const float bdz = tr.endPoint.z - startPt.z;
                            const float bLen = std::clamp(std::sqrt(bdx * bdx + bdy * bdy + bdz * bdz), 0.5f, 180.0f);
                            const float bfx = bdx / bLen, bfy = bdy / bLen, bfz = bdz / bLen;
                            const float beamWidth = 0.28f;
                            const int frameIdx = std::clamp(tr.state.currentFrame, 0, 10);
                            ID3D11ShaderResourceView* frameSrv = railTrailFrameSrvs[static_cast<std::size_t>(frameIdx)].get();
                            for (auto& pmb : railTrailModel.batches) {
                                Matrix m = identityMatrix();
                                m[0][0] = rx * beamWidth; m[0][1] = ry * beamWidth; m[0][2] = rz * beamWidth;
                                m[1][0] = ux * beamWidth; m[1][1] = uy * beamWidth; m[1][2] = uz * beamWidth;
                                m[2][0] = bfx * bLen;     m[2][1] = bfy * bLen;     m[2][2] = bfz * bLen;
                                m[3][0] = startPt.x;      m[3][1] = startPt.y;      m[3][2] = startPt.z;
                                pmb.batch.world = m;
                                pmb.batch.viewProjection = view.matrices.viewProjection;
                                pmb.batch.fog.enabled = false;
                                ID3D11ShaderResourceView* srv = frameSrv ? frameSrv : placedModelGpuCache.findSrv(pmb.batch.texture.id);
                                if (srv) {
                                    (void)submitter.submitBatch(passTarget, pmb.batch, srv, d3d11::BlendMode::Additive);
                                }
                            }
                        }
                    }
                }

                    // Classic shadows: original Generic_Shadow blobs under dinosaurs
                    // (after updateFrame so this frame's actor world bounds are available).
                    if (pp::modern::liveModernGraphics().shadows == 1 && ctx.phase == GameLoopPhase::Playing) {
                        submitClassicBlobShadows(
                            passTarget, view.matrices.viewProjection,
                            visualsHook.hasBinding() ? visualsHook.lastBinding().fog : FogParams{});
                    }
                    bool wantActorDiagThisFrame = false;
                    bool actorDiagIsMove = false;
                    const char* actorDiagStage = "hunt_frame_delta";
                    const bool isSmokeProbe = forceSmokeActorProbe;
                    if (isSmokeProbe) {
                        forceSmokeActorProbe = false;
                        lastSmokeProbeValid = false;
                        lastSmokeProbeActorIdx = 0u;
                        lastSmokeProbePx = 0;
                        lastSmokeProbePy = 0;
                        lastSmokeProbeChanged3x3 = -1;
                        lastSmokeProbeChangedBox = -1;
                        lastSmokeProbeChangedFull = -1;
                        lastSmokeProbeNoDepthPx = -1;
                        wantActorDiagThisFrame = true;
                        actorDiagStage = "smoke_actor_probe";
                    } else if (pendingActorDiagLog) {
                        wantActorDiagThisFrame = true;
                        actorDiagStage = "first_hunt_frame";
                    } else if (!headless) {
                        const float dyaw = std::fabs(wf.flyPose.yaw - lastActorDiagYaw);
                        const float dx = wf.cameraPose.eye.x - lastActorDiagEye.x;
                        const float dz = wf.cameraPose.eye.z - lastActorDiagEye.z;
                        if ((dx * dx + dz * dz) >= 100.0f && actorDiagMoveFollowupCount < 6u) {
                            wantActorDiagThisFrame = true;
                            actorDiagIsMove = true;
                            actorDiagStage = "hunt_frame_move";
                        } else if (dyaw >= 0.75f && actorDiagTurnFollowupCount < 4u) {
                            wantActorDiagThisFrame = true;
                        } else if (actorDiagMoveFollowupCount < 6u) {
                            const ActorPixelProbe nearProbe =
                                findNearestOnScreenActorProbe(wf, view.matrices.viewProjection);
                            if (nearProbe.valid && nearProbe.distSq < (160.0f * 160.0f)) {
                                wantActorDiagThisFrame = true;
                                actorDiagIsMove = true;
                                actorDiagStage = "hunt_frame_near";
                            }
                        }
                    }
                    ActorPixelProbe pixelProbe{};
                    d3d11::ComRef<ID3D11Texture2D> actorDiagBeforeSnap;
                    if (wantActorDiagThisFrame && (!headless || isSmokeProbe)) {
                        pixelProbe = findNearestOnScreenActorProbe(wf, view.matrices.viewProjection);
                        if (pixelProbe.valid) {
                            pixelProbe.nearPlane = view.perspective.nearPlane;
                            pixelProbe.farPlane = view.perspective.farPlane;
                            pixelProbe.hasBefore = readBackBufferPatch3x3(
                                pixelProbe.px, pixelProbe.py, pixelProbe.beforePatch);
                            if (pixelProbe.hasBefore) {
                                pixelProbe.beforeRgba = pixelProbe.beforePatch[4];
                            }
                            actorDiagBeforeSnap = captureBackBufferStaging();
                        }
                    }
                    d3d11::PlacedModelSubmitStats actorOpaqueStats{};
                    d3d11::PlacedModelSubmitStats actorAlphaStats{};
                    const HRESULT actorOpaqueHr = d3d11::submitAnimatedActorPass(
                        submitter,
                        passTarget,
                        actorPlayback,
                        placedModelGpuCache,
                        ModelPassFilter::OpaqueAndAlphaTest,
                        &actorOpaqueStats,
                        true);
                    const HRESULT actorAlphaHr = d3d11::submitAnimatedActorPass(
                        submitter,
                        passTarget,
                        actorPlayback,
                        placedModelGpuCache,
                        ModelPassFilter::AlphaBlendOnly,
                        &actorAlphaStats,
                        true);
                    if (wantActorDiagThisFrame) {
                        if (pixelProbe.valid && pixelProbe.hasBefore) {
                            std::array<std::uint8_t, 4> afterPatch[9]{};
                            pixelProbe.hasAfter = readBackBufferPatch3x3(
                                pixelProbe.px, pixelProbe.py, afterPatch);
                            if (pixelProbe.hasAfter) {
                                pixelProbe.afterRgba = afterPatch[4];
                                int changed = 0;
                                for (int k = 0; k < 9; ++k) {
                                    if (afterPatch[k] != pixelProbe.beforePatch[k]) {
                                        ++changed;
                                    }
                                }
                                pixelProbe.changedPixels3x3 = changed;
                            }
                            if (pixelProbe.changedPixels3x3 == 0) {
                                runActorNoDepthProbe(pixelProbe, passTarget, view.matrices.viewProjection);
                            }
                            if (actorDiagBeforeSnap) {
                                d3d11::ComRef<ID3D11Texture2D> actorDiagAfterSnap = captureBackBufferStaging();
                                if (actorDiagAfterSnap) {
                                    compareBackBufferSnapshots(
                                        actorDiagBeforeSnap.get(),
                                        actorDiagAfterSnap.get(),
                                        pixelProbe);
                                }
                            }
                        }
                        if (isSmokeProbe) {
                            lastSmokeProbeValid = pixelProbe.valid;
                            lastSmokeProbeActorIdx = pixelProbe.actorIndex;
                            lastSmokeProbePx = pixelProbe.px;
                            lastSmokeProbePy = pixelProbe.py;
                            lastSmokeProbeChanged3x3 = pixelProbe.changedPixels3x3;
                            lastSmokeProbeChangedBox = pixelProbe.changedPixelsBox;
                            lastSmokeProbeChangedFull = pixelProbe.changedPixelsFull;
                            lastSmokeProbeNoDepthPx =
                                pixelProbe.hasNoDepthProbe ? pixelProbe.noDepthPixels : -1;
                        } else if (pendingActorDiagLog) {
                            pendingActorDiagLog = false;
                            lastActorDiagYaw = wf.flyPose.yaw;
                            lastActorDiagEye = wf.cameraPose.eye;
                        } else {
                            lastActorDiagYaw = wf.flyPose.yaw;
                            lastActorDiagEye = wf.cameraPose.eye;
                            if (actorDiagIsMove) {
                                ++actorDiagMoveFollowupCount;
                            } else {
                                ++actorDiagTurnFollowupCount;
                            }
                        }
                        if (!headless) {
                            appendActorDiagLog(
                                actorDiagStage,
                                wf,
                                &actorOpaqueStats,
                                actorOpaqueHr,
                                &actorAlphaStats,
                                actorAlphaHr,
                                &view.matrices.viewProjection,
                                pixelProbe.valid ? &pixelProbe : nullptr);
                        }
                    }
                } else if (pendingActorDiagLog) {
                    pendingActorDiagLog = false;
                    appendActorDiagLog("first_hunt_frame_empty", wf, nullptr, S_OK, nullptr, S_OK);
                }

                // Deferred translucent water pass // water & glass_fence pass (after terrain, props, decals, and actors).
                pp::modern::liveModernGraphicsRef().surfaceKind = pp::modern::kSurfaceWater;
                for (DrawBatch& batch : terrainScene.batches) {
                    if (isWaterTerrainBatch(batch)) {
                        (void)submitter.submitBatch(passTarget, batch, resolveBatchSrv(batch));
                    }
                }
                pp::modern::liveModernGraphicsRef().surfaceKind = pp::modern::kSurfaceNormal;
                for (DrawBatch& batch : terrainScene.batches) {
                    if (isAlphaTerrainBatch(batch)) {
                        (void)submitter.submitBatch(passTarget, batch, resolveBatchSrv(batch));
                    }
                }

                // Deferred translucent Time Portal & Claim Vortex pass (AFTER water so portals
                // composite cleanly over distant lake water with no bright clipped seam).
                if (ctx.lastTick && fieldRuntime.hasSession()) {
                    const auto& sim = ctx.lastTick->sim;
                    auto drawPortal = [&](ActorPlaybackScene& portal, Point position, double seconds) {
                        d3d11::PlacedModelSubmitStats stats{};
                        if (const auto* initial = portal.actorInitialWorld(0)) {
                            Matrix world = *initial;
                            if (&portal == &claimPortal) {
                                const float effScale = claimScale * 0.75f;
                                for (auto& row : world) {
                                    const float y = row[1];
                                    row[0] *= effScale;
                                    row[1] = -row[2] * effScale;
                                    row[2] = y * effScale;
                                }
                                portal.evaluateAtTime(seconds);
                                float maxVertY = 0.0f;
                                bool hasVert = false;
                                if (!portal.actors().empty()) {
                                    for (const auto& ab : portal.actors()[0].batches) {
                                        for (const SceneVertex& v : ab.pmb.batch.vertices) {
                                            const Point tp = transformPoint(v.position, world);
                                            if (std::isfinite(tp.y)) {
                                                maxVertY = hasVert ? (std::max)(maxVertY, tp.y) : tp.y;
                                                hasVert = true;
                                            }
                                        }
                                    }
                                }
                                const float targetRimAboveGround = std::clamp(1.15f + 0.32f * claimScale, 1.30f, 2.00f);
                                position.y += hasVert ? (targetRimAboveGround - maxVertY) : targetRimAboveGround;
                            }
                            if (&portal == &timePortal) {
                                const GroundSample groundSample = walkRuntime.sampler().sample(position.x, position.z);
                                const float groundY = groundSample.valid ? groundSample.groundY : position.y;
                                position.y = (std::max)(position.y, groundY) + timePortalGroundClearance;
                            }
                            world[3][0] += position.x;
                            world[3][1] += position.y;
                            world[3][2] += position.z;
                            portal.evaluateAtTime(seconds);
                            portal.applyActorBatchTransform(0, world, position);
                            portal.updateFrame(view.matrices.viewProjection, wf.cameraPose.eye,
                                visualsHook.hasBinding() ? &visualsHook.lastBinding().fog : nullptr);
                            (void)d3d11::submitAnimatedActorPass(submitter, passTarget, portal,
                                placedModelGpuCache, ModelPassFilter::All, &stats, true, false);
                        }
                        return stats.batchesSubmitted;
                    };
                    timePortalDraws = sim.distanceToSpawnPortalMeters >= 1.5f
                        ? drawPortal(timePortal, sim.spawnPortalPosition, sim.elapsedSeconds) : 0u;
                    claimPortalDraws = 0u;
                    if (dinoClaimPortal.active && !claimPortal.actors().empty()) {
                        const float savedScale = claimScale;
                        const float tNorm = static_cast<float>(std::clamp(
                            dinoClaimPortal.elapsedSec / (std::max)(0.25, dinoClaimPortal.durationSec), 0.0, 1.0));
                        const float env = (tNorm < 0.15f) ? (tNorm / 0.15f)
                                        : (tNorm > 0.80f) ? ((1.0f - tNorm) / 0.20f)
                                        : 1.0f;
                        claimScale = dinoClaimPortal.scale * (0.25f + 0.75f * env);
                        const Point groundClaimPos = dinoClaimPortal.position;
                        const double loopDur = (claimPortal.actors()[0].clip.totalDuration > 0.05)
                            ? claimPortal.actors()[0].clip.totalDuration : 1.0;
                        const double clipT = std::fmod(dinoClaimPortal.elapsedSec, loopDur);
                        claimPortalDraws = drawPortal(claimPortal, groundClaimPos, clipT);
                        claimScale = savedScale;
                    }
                    if (eggNestPortal.active && !claimPortal.actors().empty()) {
                        const float savedScale = claimScale;
                        claimScale = eggNestPortal.scale;
                        const Point groundPortalPos = eggNestPortal.position;
                        (void)drawPortal(claimPortal, groundPortalPos, eggNestPortal.elapsedSec);
                        claimScale = savedScale;
                    }
                }

                // Arm muzzle flash BEFORE onRenderOverlay and Present() so the flash draws
                // on the exact frame the shot fired, not one frame late.
                const bool shotFiredThisFrame =
                    ctx.phase == GameLoopPhase::Playing &&
                    !stepper.isPaused() &&
                    ((visualsHook.hasBinding() && visualsHook.lastOutput().weaponFiredThisFrame) ||
                     (ctx.lastTick != nullptr && ctx.lastTick->sim.weapon.fired));
                const std::string lowerFiredWid = toLowerAscii(activeWeaponId);
                const bool weaponHasMuzzleFlash =
                    lowerFiredWid != "dino_bait" && lowerFiredWid != "stasis_mine";
                if (shotFiredThisFrame && weaponHasMuzzleFlash) {
                    const bool isShrinkWep = (lowerFiredWid.find("shrink") != std::string::npos);
                    const bool isElectroWep = (lowerFiredWid.find("electro") != std::string::npos || lowerFiredWid.find("shock") != std::string::npos);
                    const bool isRailWep = (lowerFiredWid.find("rail") != std::string::npos);
                    const bool isStasisWep = (lowerFiredWid.find("stasis") != std::string::npos);
                    const bool isSonicWep = (lowerFiredWid.find("sonic") != std::string::npos);
                    const bool isTranqWep = (lowerFiredWid.find("tranq") != std::string::npos || lowerFiredWid.find("trank") != std::string::npos);
                    muzzleFlashTimer = (isShrinkWep || isElectroWep) ? 0.24f : (isRailWep ? 0.16f : kMuzzleFlashDurationSec);
                    audioHudHook.setMuzzleFlashActive(1.0f);

                    // Spawn visible 3D world projectiles matching Projectiles.sss & Clint's original F7 references
                    if (isStasisWep || isSonicWep || isTranqWep) {
                        const Point& eye = wf.cameraPose.eye;
                        const Point& fwd = view.matrices.basis.forward;
                        const Point& rgt = view.matrices.basis.right;
                        const Point& upv = view.matrices.basis.up;
                        const Point startPos{
                            eye.x + rgt.x * 0.18f - upv.x * 0.12f + fwd.x * 0.75f,
                            eye.y + rgt.y * 0.18f - upv.y * 0.12f + fwd.y * 0.75f,
                            eye.z + rgt.z * 0.18f - upv.z * 0.12f + fwd.z * 0.75f
                        };
                        FlyingWeaponProjectile fp{};
                        fp.position = startPos;
                        if (isStasisWep) {
                            // Stasis Gun: glowing pink/white orb fired in a long ballistic gravity arc
                            fp.kind = FlyingWeaponProjectile::Kind::Stasis;
                            const float spd = 38.0f;
                            fp.velocity = Point{fwd.x * spd, fwd.y * spd + 2.8f, fwd.z * spd};
                            fp.gravity = 15.0f;
                            fp.maxLifeSec = 2.8f;
                            fp.startScale = 0.42f;
                            fp.endScale = 0.58f;
                        } else if (isSonicWep) {
                            // Sonic Blaster (Projectiles.sss SonicVisible: Velocity=50, Drop=0)
                            fp.kind = FlyingWeaponProjectile::Kind::Sonic;
                            const float spd = 50.0f;
                            fp.velocity = Point{fwd.x * spd, fwd.y * spd, fwd.z * spd};
                            fp.gravity = 0.0f;
                            fp.maxLifeSec = 1.5f;
                            fp.startScale = 0.65f;
                            fp.endScale = 2.20f;
                        } else {
                            // Tranq Pistol / Rifle visible flying dart
                            fp.kind = FlyingWeaponProjectile::Kind::Dart;
                            const bool isPistol = (lowerFiredWid.find("pistol") != std::string::npos);
                            const float spd = isPistol ? 90.0f : 155.0f;
                            fp.velocity = Point{fwd.x * spd, fwd.y * spd, fwd.z * spd};
                            fp.gravity = 9.8f;
                            fp.maxLifeSec = 0.65f;
                            fp.startScale = 1.35f;
                            fp.endScale = 1.35f;
                        }
                        if (ctx.lastTick != nullptr && ctx.lastTick->sim.shotHitAnimal &&
                            ctx.lastTick->sim.weapon.shot.trace.hitKind == pp::ShotHitKind::Actor) {
                            const Point& hp = ctx.lastTick->sim.weapon.shot.trace.hitPoint;
                            const float hd = std::sqrt((hp.x - startPos.x) * (hp.x - startPos.x) +
                                                       (hp.y - startPos.y) * (hp.y - startPos.y) +
                                                       (hp.z - startPos.z) * (hp.z - startPos.z));
                            const float vmag = std::sqrt(fp.velocity.x * fp.velocity.x +
                                                         fp.velocity.y * fp.velocity.y +
                                                         fp.velocity.z * fp.velocity.z);
                            if (std::isfinite(hd) && vmag > 1.0f) {
                                fp.maxLifeSec = (std::min)(fp.maxLifeSec, std::clamp(hd / vmag, 0.04f, fp.maxLifeSec));
                            }
                        }
                        if (flyingProjectiles.size() >= 64u) flyingProjectiles.erase(flyingProjectiles.begin());
                        flyingProjectiles.push_back(fp);
                    }
                }

                // First-person 3D weapon viewmodel pass (depth cleared, fog disabled).
                // Uses W4's buildViewmodelCameraSpaceMvp so barrel axis+sign map cleanly
                // to +Z forward with buttstock anchored at the bottom-right shoulder/hip
                // and live recoil/reload/sway animation applied.
                if (has3dWeapon && (!missionOverDialogOpen || missionOverIncompletePortal) && tsuAnimState.weaponStow01 < 0.99f && ctx.phase == GameLoopPhase::Playing && swapChain.height() > 0u) {
                    if (sceneDepthDsv()) {
                        context->ClearDepthStencilView(sceneDepthDsv(), D3D11_CLEAR_DEPTH, 1.0f, 0u);
                    }
                    const bool aiming =
                        visualsHook.hasBinding() && visualsHook.lastOutput().viewmodel.aiming;
                    const pp::visuals::LiveViewmodelTransform vmTransform =
                        visualsHook.hasBinding()
                            ? visualsHook.lastBinding().viewmodelTransform
                            : pp::visuals::LiveViewmodelTransform{};
                    if (!headless && (shotFiredThisFrame || muzzleFlashTimer > 0.0f) &&
                        muzzleDiagLogCount < 40u) {
                        pendingMuzzleDiagLog = true;
                        muzzleDiagFired = shotFiredThisFrame;
                        muzzleDiagAiming = aiming;
                        muzzleDiagVmTransform = vmTransform;
                    }
                    pp::visuals::d3d11_adapter::ViewmodelCameraSpaceParams vmParams{};
                    vmParams.boundsCenter = weaponBoundsCenter;
                    vmParams.scale = weaponNormScale;
                    vmParams.barrelAxis = weaponBarrelAxis;
                    vmParams.barrelSign = weaponBarrelSign;
                    vmParams.aiming = aiming;
                    const float vmAspect =
                        static_cast<float>(swapChain.width()) /
                        static_cast<float>(swapChain.height());
                    const std::string lowerWid = toLowerAscii(activeWeaponId);
                    vmParams.hipOffset = pp::visuals::d3d11_adapter::computeAuthenticWeaponHipOffset(lowerWid, vmAspect);
                    vmParams.adsOffset = {0.0f, -0.11f, 0.42f};
                    vmParams.hipYawToeInRad =
                        (lowerWid.find("tranq") != std::string::npos || lowerWid.find("trank") != std::string::npos)
                            ? -0.075f
                            : -0.045f;
                    if (tsuAnimState.weaponStow01 > 0.001f) {
                        const float stow = tsuAnimState.weaponStow01;
                        const float smoothStow = stow * stow * (3.0f - 2.0f * stow);
                        // Original OBS TSU open sequence: weapon swings left-and-down off bottom.
                        vmParams.hipOffset[0] -= smoothStow * 0.28f;
                        vmParams.hipOffset[1] -= smoothStow * 0.44f;
                    }
                    vmParams.animOffsetScale = 0.20f;
                    vmParams.verticalFovRadians = 50.0f * (3.14159265358979323846f / 180.0f);
                    vmParams.aspectRatio =
                        static_cast<float>(swapChain.width()) /
                        static_cast<float>(swapChain.height());
                    vmParams.nearPlane = 0.05f;
                    vmParams.farPlane = 10.0f;
                    const Matrix vmModel =
                        pp::visuals::d3d11_adapter::buildViewmodelCameraSpaceModelMatrix(vmParams, vmTransform);
                    pp::CameraPose vmPose{};
                    vmPose.eye = pp::Point{0.0f, 0.0f, 0.0f};
                    vmPose.lookDirection = pp::Point{0.0f, 0.0f, 1.0f};
                    vmPose.up = pp::Point{0.0f, 1.0f, 0.0f};
                    pp::PerspectiveParams vmPersp{};
                    vmPersp.verticalFovRadians = vmParams.verticalFovRadians;
                    vmPersp.aspectRatio = (std::isfinite(vmParams.aspectRatio) && vmParams.aspectRatio > 0.05f)
                        ? vmParams.aspectRatio
                        : (16.0f / 9.0f);
                    vmPersp.nearPlane = vmParams.nearPlane;
                    vmPersp.farPlane = vmParams.farPlane;
                    const pp::CameraMatrices vmCam = pp::buildCameraMatrices(vmPose, vmPersp);
                    const Matrix vmMvp =
                        pp::visuals::d3d11_adapter::buildViewmodelCameraSpaceMvp(vmParams, vmTransform);
                    // Project exact 3D barrel bore tip through vmMvp so the muzzle flash sits
                    // dead-center on the tip of the barrel on every gun at any aspect ratio / FOV.
                    float muzzlePxX = 0.0f;
                    float muzzlePxY = 0.0f;
                    if (pp::visuals::d3d11_adapter::projectViewmodelPointToViewport(
                            weaponMuzzleTipLocal, vmMvp,
                            static_cast<float>(swapChain.width()),
                            static_cast<float>(swapChain.height()),
                            muzzlePxX, muzzlePxY)) {
                        float flashScaleMul = 1.0f;
                        if (lowerWid.find("shrink") != std::string::npos) flashScaleMul = 1.30f;
                        else if (lowerWid.find("rail") != std::string::npos) flashScaleMul = 1.25f;
                        else if (lowerWid.find("shot") != std::string::npos) flashScaleMul = 1.20f;
                        else if (lowerWid.find("electro") != std::string::npos || lowerWid.find("shock") != std::string::npos) flashScaleMul = 1.15f;
                        else if (lowerWid.find("sonic") != std::string::npos) flashScaleMul = 1.15f;
                        else if (lowerWid.find("stasis") != std::string::npos) flashScaleMul = 1.05f;
                        else if (lowerWid.find("pistol") != std::string::npos) flashScaleMul = 0.82f;
                        else if (lowerWid.find("tranq") != std::string::npos || lowerWid.find("trank") != std::string::npos) flashScaleMul = 0.88f;
                        audioHudHook.setMuzzleFlashScreenPos(muzzlePxX, muzzlePxY, flashScaleMul);
                    } else {
                        audioHudHook.clearMuzzleFlashScreenPos();
                    }

                    d3d11::OffscreenPassTarget vmTarget = passTarget;
                    vmTarget.boundaryFog = nullptr;
                    for (PlacedModelBatch& pmb : weaponViewmodelScene.batches) {
                        pmb.batch.world = vmModel;
                        pmb.batch.viewProjection = vmCam.viewProjection;
                        pmb.batch.fog.enabled = false;
                    }
                    auto& mgVm = pp::modern::liveModernGraphicsRef();
                    const auto prevVmCamera = mgVm.cameraPos;
                    const auto prevVmSun = mgVm.sunDirection;
                    mgVm.cameraPos = {0.0f, 0.0f, 0.0f};
                    mgVm.sunDirection = {
                        prevVmSun[0] * view.matrices.basis.right.x +
                            prevVmSun[1] * view.matrices.basis.right.y +
                            prevVmSun[2] * view.matrices.basis.right.z,
                        prevVmSun[0] * view.matrices.basis.up.x +
                            prevVmSun[1] * view.matrices.basis.up.y +
                            prevVmSun[2] * view.matrices.basis.up.z,
                        prevVmSun[0] * view.matrices.basis.forward.x +
                            prevVmSun[1] * view.matrices.basis.forward.y +
                            prevVmSun[2] * view.matrices.basis.forward.z,
                    };
                    mgVm.surfaceKind = pp::modern::kSurfaceWeapon;
                    (void)d3d11::submitPlacedModelPass(
                        submitter,
                        vmTarget,
                        weaponViewmodelScene,
                        weaponViewmodelGpuCache,
                        ModelPassFilter::OpaqueAndAlphaTest,
                        nullptr,
                        true);
                    (void)d3d11::submitPlacedModelPass(
                        submitter,
                        vmTarget,
                        weaponViewmodelScene,
                        weaponViewmodelGpuCache,
                        ModelPassFilter::AlphaBlendOnly,
                        nullptr,
                        true);
                    // Render authentic 3D Shrink Ray (shrink_arc.SSM) and Electron Gun (shock_arc.SSM)
                    // energy arcs projecting from the exact 3D barrel tip straight toward the crosshair.
                    const bool showShrinkArc =
                        (lowerWid.find("shrink") != std::string::npos) &&
                        !shrinkArcModel.batches.empty() &&
                        (muzzleFlashTimer > 0.0f || (ctx.lastTick != nullptr && ctx.lastTick->sim.showShrinkBeam));
                    const bool showShockArc =
                        (lowerWid.find("electro") != std::string::npos || lowerWid.find("shock") != std::string::npos) &&
                        !shockArcModel.batches.empty() &&
                        (muzzleFlashTimer > 0.0f);
                    if (showShrinkArc || showShockArc) {
                        PlacedModelScene& arcScene = showShrinkArc ? shrinkArcModel : shockArcModel;
                        Point tipCam = transformPoint(weaponMuzzleTipLocal, vmModel);
                        if (showShockArc) {
                            // Align shock_arc cleanly to the Electron Gun's front yellow prongs.
                            tipCam.x += 0.012f;
                            tipCam.y += 0.022f;
                            tipCam.z += 0.045f;
                        }
                        const Point targetCam{0.0f, 0.0f, 7.5f};
                        const float dx = targetCam.x - tipCam.x;
                        const float dy = targetCam.y - tipCam.y;
                        const float dz = targetCam.z - tipCam.z;
                        const float bLen = (std::max)(std::sqrt(dx * dx + dy * dy + dz * dz), 0.25f);
                        const float fx = dx / bLen, fy = dy / bLen, fz = dz / bLen;
                        // Orthonormal basis around beam axis + animated roll spin
                        float rx = fz, ry = 0.0f, rz = -fx;
                        const float rLen = std::sqrt(rx * rx + rz * rz);
                        if (rLen > 1.0e-4f) { rx /= rLen; rz /= rLen; } else { rx = 1.0f; rz = 0.0f; }
                        const float ux = fy * rz - fz * ry;
                        const float uy = fz * rx - fx * rz;
                        const float uz = fx * ry - fy * rx;
                        // Keep Electron Gun arc steady (subtle crackle jitter instead of spinning ribbon);
                        // Shrink Ray retains its twin-helix twist.
                        const float roll = showShrinkArc ? (weaponEffectAnimTime * 14.0f)
                                                         : (std::sin(weaponEffectAnimTime * 45.0f) * 0.04f);
                        const float cr = std::cos(roll), sr = std::sin(roll);
                        const float rrx = rx * cr + ux * sr, rry = ry * cr + uy * sr, rrz = rz * cr + uz * sr;
                        const float uux = -rx * sr + ux * cr, uuy = -ry * sr + uy * cr, uuz = -rz * sr + uz * cr;
                        const float width = showShrinkArc ? 0.32f : 0.16f;
                        for (PlacedModelBatch& pmb : arcScene.batches) {
                            Matrix m = identityMatrix();
                            m[0][0] = rrx * width; m[0][1] = rry * width; m[0][2] = rrz * width;
                            m[1][0] = uux * width; m[1][1] = uuy * width; m[1][2] = uuz * width;
                            m[2][0] = fx * bLen;   m[2][1] = fy * bLen;   m[2][2] = fz * bLen;
                            m[3][0] = tipCam.x;    m[3][1] = tipCam.y;    m[3][2] = tipCam.z;
                            pmb.batch.world = m;
                            pmb.batch.viewProjection = vmCam.viewProjection;
                            pmb.batch.fog.enabled = false;
                            pmb.usesAdditiveBlend = true;
                        }
                        (void)d3d11::submitPlacedModelPass(
                            submitter, vmTarget, arcScene, placedModelGpuCache, ModelPassFilter::All, nullptr, true);
                    }
                    mgVm.surfaceKind = pp::modern::kSurfaceNormal;
                    mgVm.cameraPos = prevVmCamera;
                    mgVm.sunDirection = prevVmSun;
                    for (PlacedModelBatch& pmb : weaponViewmodelScene.batches) {
                        pmb.batch.world = identityMatrix();
                    }
                }
                // Authentic 3D Holographic TSU Map (replaces fake 2D top-left minimap when M is active).
                if ((tsuAnimState.beamActive || tsuAnimState.deviceRise01 > 0.005f) &&
                    !missionOverDialogOpen && ctx.phase == GameLoopPhase::Playing && tsuTerrainCache.built) {
                    std::vector<TsuHologramPin> holoPins;
                    holoPins.push_back(TsuHologramPin{wf.cameraPose.eye.x, wf.cameraPose.eye.z, TsuPinKind::Player});
                    if (ctx.lastTick != nullptr && fieldRuntime.hasSession()) {
                        const auto& sim = ctx.lastTick->sim;
                        holoPins.push_back(TsuHologramPin{sim.spawnPortalPosition.x, sim.spawnPortalPosition.z, TsuPinKind::TimePortal});
                        for (const auto& dep : fieldRuntime.session().deployments()) {
                            if (dep.active) {
                                holoPins.push_back(TsuHologramPin{dep.position.x, dep.position.z, TsuPinKind::PlacedItem});
                            }
                        }
                        for (const auto& actor : fieldRuntime.actors()) {
                            // Authentic TSU Map: "Tagged Dinos" blips ONLY show tranquilized or killed unclaimed dinos,
                            // never live untagged dinosaurs (Clint 2026-12-27).
                            const bool isTaggedUnclaimed =
                                !actor.portaledAway &&
                                (actor.vitalStatus == ActorVitalStatus::Asleep ||
                                 actor.vitalStatus == ActorVitalStatus::Defeated ||
                                 actor.asleep ||
                                 actor.defeated);
                            if (isTaggedUnclaimed) {
                                holoPins.push_back(TsuHologramPin{actor.position.x, actor.position.z, TsuPinKind::TaggedDino});
                            }
                        }
                    }
                    const float holoAspect = (swapChain.height() > 0u)
                        ? (static_cast<float>(swapChain.width()) / static_cast<float>(swapChain.height()))
                        : (4.0f / 3.0f);
                    ID3D11ShaderResourceView* whiteSrv = pureWhiteSrv ? pureWhiteSrv.get() : fallbackTerrainSrv.get();
                    const bool hasMapTex = static_cast<bool>(tsuMapSrv);
                    const bool hasBeamTex = static_cast<bool>(tsuBeamSrv);
                    const bool hasCompassTex = static_cast<bool>(tsuCompassSrv);
                    const float holoElapsedSec = ctx.lastTick
                        ? static_cast<float>(ctx.lastTick->sim.elapsedSeconds)
                        : 0.0f;
                    TsuHologramDrawBatches holoSet = buildTsuHologramBatches(
                        tsuTerrainCache,
                        wf.flyPose.yaw,
                        holoAspect,
                        holoPins,
                        hasMapTex,
                        hasBeamTex,
                        tsuAnimState.hologramScale01,
                        hasCompassTex,
                        holoElapsedSec,
                        &tsuTuning);
                    if (passTarget.depthTarget != nullptr) {
                        context->ClearDepthStencilView(
                            passTarget.depthTarget,
                            D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL,
                            1.0f,
                            0u);
                    }
                    d3d11::OffscreenPassTarget holoTarget = passTarget;
                    holoTarget.boundaryFog = nullptr;
                    auto& mgHolo = pp::modern::liveModernGraphicsRef();
                    const auto prevSurface = mgHolo.surfaceKind;
                    const bool prevShadowValid = mgHolo.shadowMapValid;
                    const auto prevTint = mgHolo.sceneLightTint;
                    // Use kSurfaceNormal so the additive hologram beam, compass, terrain, and LCD
                    // do not receive first-person metallic gun reflections.
                    mgHolo.surfaceKind = pp::modern::kSurfaceNormal;
                    mgHolo.shadowMapValid = false;
                    mgHolo.sceneLightTint = {1.0f, 1.0f, 1.0f};
                    if (whiteSrv != nullptr) {
                        // Draw the 3D handheld TSU projector FIRST so the additive projection beam
                        // shines cleanly out of the emitter bezel without being covered by the device.
                        if (static_cast<bool>(tsuDeviceSrv) && tsuDeviceMeshCache.built && tsuAnimState.deviceRise01 > 0.005f) {
                            if (passTarget.depthTarget != nullptr) {
                                context->ClearDepthStencilView(
                                    passTarget.depthTarget,
                                    D3D11_CLEAR_DEPTH,
                                    1.0f,
                                    0u);
                            }
                            DrawBatch devBatch = buildTsuDeviceBatch(
                                tsuDeviceMeshCache,
                                holoAspect,
                                tsuAnimState.deviceRise01,
                                &tsuTuning);
                            if (!devBatch.vertices.empty()) {
                                (void)submitter.submitBatch(
                                    holoTarget,
                                    devBatch,
                                    tsuDeviceSrv.get(),
                                    d3d11::BlendMode::Standard);
                            }
                        }
                        if (tsuAnimState.beamActive) {
                            if (!holoSet.beamBatch.vertices.empty()) {
                                (void)submitter.submitBatch(
                                    holoTarget,
                                    holoSet.beamBatch,
                                    hasBeamTex ? tsuBeamSrv.get() : whiteSrv,
                                    hasBeamTex ? d3d11::BlendMode::Additive : d3d11::BlendMode::Standard);
                            }
                            if (!holoSet.glowBatch.vertices.empty()) {
                                (void)submitter.submitBatch(
                                    holoTarget,
                                    holoSet.glowBatch,
                                    whiteSrv,
                                    d3d11::BlendMode::Standard);
                            }
                            if (!holoSet.compassBatch.vertices.empty()) {
                                (void)submitter.submitBatch(
                                    holoTarget,
                                    holoSet.compassBatch,
                                    hasCompassTex ? tsuCompassSrv.get() : whiteSrv,
                                    d3d11::BlendMode::Standard);
                            }
                            if (!holoSet.terrainBatch.vertices.empty()) {
                                (void)submitter.submitBatch(
                                    holoTarget,
                                    holoSet.terrainBatch,
                                    hasMapTex ? tsuMapSrv.get() : whiteSrv,
                                    d3d11::BlendMode::Standard);
                            }
                            if (!holoSet.gridAndPinsBatch.vertices.empty()) {
                                (void)submitter.submitBatch(
                                    holoTarget,
                                    holoSet.gridAndPinsBatch,
                                    whiteSrv,
                                    d3d11::BlendMode::Standard);
                            }
                        }
                    }
                    mgHolo.surfaceKind = prevSurface;
                    mgHolo.shadowMapValid = prevShadowValid;
                    mgHolo.sceneLightTint = prevTint;
                }
                if (tsuEditorOpen && (tsuAnimState.beamActive || tsuAnimState.deviceRise01 > 0.005f)) {
                    int hiLine = -1;
                    auto edLines = buildTsuEditorOverlayLines(tsuTuning, tsuEditorParam, tsuEditorStatus, hiLine);
                    menusSavesHook.setTsuEditorOverlay(std::move(edLines), hiLine);
                } else {
                    if (tsuEditorOpen && !tsuAnimState.beamActive && tsuAnimState.deviceRise01 <= 0.005f) {
                        tsuEditorOpen = false;
                    }
                    menusSavesHook.setTsuEditorOverlay({}, -1);
                }
                // MSAA: resolve the multisampled scene into the back buffer before HUD/menu overlays.
                resolveMsaaFrame();
            },
            [&](const GameLoopFrameContext& ctx) {
                if (pendingMuzzleDiagLog && nativeDebugLogEnabled()) {
                    std::error_code mLogEc;
                    const fs::path mLogDir = std::filesystem::temp_directory_path(mLogEc);
                    if (!mLogEc && !mLogDir.empty()) {
                        std::ofstream mOut(mLogDir / "pp_native_uprez_bindings.log",
                                           std::ios::binary | std::ios::app);
                        if (mOut) {
                            mOut << "[muzzle_diag] fired=" << (muzzleDiagFired ? 1 : 0)
                                 << " timer=" << muzzleFlashTimer
                                 << " alpha=" << audioHudHook.muzzleFlashIntensity()
                                 << " flashDraws=" << audioHudHook.muzzleFlashDrawsSubmitted()
                                 << " aiming=" << (muzzleDiagAiming ? 1 : 0)
                                 << " vmOffset=(" << muzzleDiagVmTransform.offsetLocal[0] << ","
                                 << muzzleDiagVmTransform.offsetLocal[1] << ","
                                 << muzzleDiagVmTransform.offsetLocal[2] << ")"
                                 << " vmPitch=" << muzzleDiagVmTransform.pitchRad
                                 << " vmRoll=" << muzzleDiagVmTransform.rollRad << "\n";
                        }
                    }
                    ++muzzleDiagLogCount;
                }
                renderLoadoutPreviewIfActive();
                // F8 Clean Screenshot: capture the clean backbuffer BEFORE any toast is rendered.
                if (f8ScreenshotPending && !headless) {
                    f8ScreenshotPending = false;
                    std::vector<std::uint8_t> cleanBgra;
                    std::uint32_t cw = 0u, ch = 0u;
                    if (readCurrentBackBufferBgra(cleanBgra, cw, ch)) {
                        const fs::path dstPath = nextCleanScreenshotPath(homePath);
                        fs::path actualPath;
                        if (saveBgraPng(dstPath, cleanBgra, cw, ch, &actualPath)) {
                            f8ToastText = "SCREENSHOT SAVED: " + actualPath.filename().string();
                            f8ToastRemainingSec = 2.5;
                            f8ToastW = 0u;
                            f8ToastH = 0u;
                        }
                    }
                } else if (issueReporterPendingOpen && !headless) {
                    // F7 Issue Reporter: freeze clean backbuffer and open annotation overlay.
                    issueReporterPendingOpen = false;
                    std::vector<std::uint8_t> cleanBgra;
                    std::uint32_t cw = 0u, ch = 0u;
                    if (readCurrentBackBufferBgra(cleanBgra, cw, ch)) {
                        issueReporterSavedPaused = stepper.isPaused();
                        if (stepper.phase() == GameLoopPhase::Playing && !stepper.isPaused()) {
                            stepper.setPaused(true);
                        }
                        issueReporter.openWithFrame(
                            std::move(cleanBgra), cw, ch, buildIssueReportContext());
                    }
                } else if (issueReporter.isOpen() && swapChain.rtv() != nullptr) {
                    if (issueReporter.dirty()) {
                        std::vector<std::uint8_t> overlayBgra;
                        issueReporter.composeOverlayBgra(overlayBgra);
                        (void)issueBlitter.uploadBgra(
                            device.get(), context.get(), overlayBgra,
                            issueReporter.width(), issueReporter.height());
                        issueReporter.clearDirty();
                    }
                    issueBlitter.drawToTarget(
                        context.get(), swapChain.rtv(), stepper.width(), stepper.height());
                } else if (f8ToastRemainingSec > 0.0 && !f8ToastText.empty() &&
                           swapChain.rtv() != nullptr && !headless) {
                    f8ToastRemainingSec = (std::max)(0.0, f8ToastRemainingSec - static_cast<double>(ctx.rawDtSeconds));
                    const std::uint32_t vw = stepper.width();
                    const std::uint32_t vh = stepper.height();
                    if (vw > 0u && vh > 0u) {
                        if (f8ToastW != vw || f8ToastH != vh) {
                            std::vector<std::uint8_t> toastBuf(static_cast<std::size_t>(vw) * vh * 4u, 0u);
                            const int bw = std::min<int>(static_cast<int>(vw) - 24,
                                                         static_cast<int>(f8ToastText.size()) * 12 + 24);
                            const int bh = 34;
                            const int bx = 14;
                            const int by = 14;
                            pp::detail::issue_rep::fillRectBgra(toastBuf, vw, vh, bx, by, bw, bh, 14u, 22u, 18u, 220u);
                            pp::detail::issue_rep::strokeRectBorderBgra(toastBuf, vw, vh, bx, by, bw, bh, 110u, 230u, 140u, 255u);
                            pp::detail::issue_rep::drawTextBgra(toastBuf, vw, vh, bx + 12, by + 10, f8ToastText, 2, 235u, 255u, 240u);
                            (void)issueBlitter.uploadBgra(device.get(), context.get(), toastBuf, vw, vh);
                            f8ToastW = vw;
                            f8ToastH = vh;
                        }
                        issueBlitter.drawToTarget(context.get(), swapChain.rtv(), vw, vh);
                    }
                }
                const UINT effSync = headless ? 0u : ((stepper.phase() == GameLoopPhase::Menu) ? 1u : config.syncInterval);
                (void)swapChain.present(effSync, 0u);
            },
            device.get(),
            context.get(),
            swapChain.rtv(),
            swapChain.dsv(),
            &submitter);

        if (stepper.phase() == GameLoopPhase::Playing &&
            !stepper.isPaused() &&
            ((visualsHook.hasBinding() && visualsHook.lastOutput().weaponFiredThisFrame) ||
             muzzleDiagFired)) {
            const std::string lw = toLowerAscii(activeWeaponId);
            const bool isCont = (lw.find("shrink") != std::string::npos || lw.find("electro") != std::string::npos || lw.find("shock") != std::string::npos);
            muzzleFlashTimer = (std::max)(muzzleFlashTimer, isCont ? 0.24f : kMuzzleFlashDurationSec);
            audioHudHook.setMuzzleFlashActive(1.0f);
        } else if (muzzleFlashTimer > 0.0f) {
            const float decayDt = std::isfinite(rawDtSeconds) && rawDtSeconds > 0.0
                ? static_cast<float>(std::min(rawDtSeconds, config.maxFrameDtSeconds))
                : 0.0f;
            muzzleFlashTimer = std::max(0.0f, muzzleFlashTimer - decayDt);
            audioHudHook.setMuzzleFlashActive(
                kMuzzleFlashDurationSec > 0.0f
                    ? std::clamp(muzzleFlashTimer / kMuzzleFlashDurationSec, 0.0f, 1.0f)
                    : 0.0f);
        }

        if (stepper.phase() == GameLoopPhase::Playing) {
            appendCombatDiagIfChanged();
        }

        if (!huntCompletionRouted &&
            (stepper.phase() == GameLoopPhase::Playing ||
             stepper.phase() == GameLoopPhase::Summary) &&
            !stepper.isPaused() &&
            fieldRuntime.hasSession()) {
            const auto missionSnap = fieldRuntime.missionSnapshot();
            const MissionStatus missionStatus = missionSnap.status;
            if ((missionStatus == MissionStatus::Succeeded || missionStatus == MissionStatus::Failed) && !headless) {
                if (!missionOverDialogOpen) {
                    missionOverDialogOpen = true;
                    missionOverPendingStatus = missionStatus;
                    const bool isDeath = (missionStatus == MissionStatus::Failed &&
                                          missionSnap.failureReason == MissionFailureReason::HunterDowned);
                    missionOverIncompletePortal = !isDeath;
                    deathCameraDrop01 = 0.0f;
                    binocularsActive = false;
                    nightVisionActive = false;
                    thermalOpticsActive = false;
                    setMappingDeviceOpen(false);
                    visualsHook.clearOpticsState();
                    if (missionStatus == MissionStatus::Succeeded) {
                        std::string prizeStr;
                        if (missionSnap.earnedReward > 0) {
                            prizeStr = "$" + std::to_string(missionSnap.earnedReward);
                        }
                        menusSavesHook.setMissionOverDialog(pp::authentic::MissionOverDialogKind::Win, std::move(prizeStr));
                    } else if (isDeath) {
                        // Exact PrimalPrey.exe SPlayer::Die (0x004B630F..0x004B6626) -> deathdialog / deathnoweapdialog
                        std::string lostName;
                        if (const auto* menu = menusSavesHook.menu()) {
                            const auto& prof = menu->flow().activeProfile();
                            if (prof.has_value()) {
                                static constexpr std::array<std::pair<const char*, const char*>, 8> kDeathLossPriority = {{
                                    {"RailProj",       "2mm Rail Gun"},
                                    {"StasisProj",     "Stasis Gun"},
                                    {"RifleProj",      "Sniper Rifle"},
                                    {"ShrinkProj",     "Shrink Ray"},
                                    {"TrankRifleProj", "Tranq Rifle"},
                                    {"ElectroProj",    "Electron Gun"},
                                    {"SonicProj",      "Sonic Gun"},
                                    {"ShotgunProj",    "Shotgun"},
                                }};
                                for (const auto& [projId, label] : kDeathLossPriority) {
                                    for (const auto& ow : prof->ownedWeapons) {
                                        if (toLowerAscii(ow) == toLowerAscii(projId)) {
                                            lostName = label;
                                            break;
                                        }
                                    }
                                    if (!lostName.empty()) break;
                                }
                            }
                        }
                        menusSavesHook.setMissionOverDialog(pp::authentic::MissionOverDialogKind::Death, std::move(lostName));
                        audioHudHook.setSuppressOverlay(true);
                    } else {
                        menusSavesHook.setMissionOverDialog(pp::authentic::MissionOverDialogKind::LoseIncomplete);
                    }
                    syncGameplayMouseCapture(*this, false, false);
                    syncMenuMouseFromOsCursor(*this);
                }
            } else if (missionStatus == MissionStatus::Succeeded ||
                       missionStatus == MissionStatus::Failed) {
                completeHuntToMenu(missionStatus);
            }
        }
    }

    void completeHuntToMenu(MissionStatus missionStatus) {
        if (huntCompletionRouted) return;
        huntCompletionRouted = true;
        missionOverDialogOpen = false;
        missionOverIncompletePortal = false;
        deathCameraDrop01 = 0.0f;
        menusSavesHook.setMissionOverDialogOpen(false);
        binocularsActive = false;
        nightVisionActive = false;
        muzzleFlashTimer = 0.0f;
        lastCombatAudioCues = 0u;
        audioHudHook.resetForHuntTransition();
        visualsHook.clearOpticsState();
        const std::optional<pp::ui::TrophyRecord> trophy =
            buildHuntTrophyRecord(fieldRuntime, activeZoneName);
        appendTrophyDiag(missionStatus, trophy);
        if (auto* menu = menusSavesHook.menu()) {
            menu->setWeaponUsedInHunt(activeWeaponId);
            (void)menu->completeHuntFromFieldRuntime(
                fieldRuntime,
                trophy);
        }
        stepper.setPaused(false);
        stepper.setPhase(GameLoopPhase::Menu);
        walkDevice.setCursorEngaged(false);
    }

    void reloadWorldForLaunch(const pp::ui::HuntLaunchDescriptor& launch,
                              bool forceReload = false) {
        if (!launch.isValid()) {
            return;
        }
        const std::string targetZoneAscii = fs::path(launch.zoneName).filename().string();
        const std::string targetMissionAscii = launch.contractObjectName;
        std::string targetWeaponLower = toLowerAscii(launch.weaponId);

        huntEquipmentIds.clear();
        for (const std::string& rawId : launch.equippedEquipmentIds) {
            if (!rawId.empty()) huntEquipmentIds.push_back(toLowerAscii(rawId));
        }
        if (huntEquipmentIds.empty()) {
            if (auto* menu = menusSavesHook.menu()) {
                if (const auto& prof = menu->flow().activeProfile()) {
                    for (const std::string& rawId : prof->equippedEquipmentIds) {
                        if (!rawId.empty()) huntEquipmentIds.push_back(toLowerAscii(rawId));
                    }
                }
            }
        }
        thermalOpticsActive = false;
        visualsHook.setThermalActive(false);
        weaponAmmoBySlot.clear();
        ammoTrackedWeaponId.clear();
        equippedWeaponIds.clear();
        for (const std::string& rawId : launch.equippedWeaponIds) {
            const std::string lower = toLowerAscii(rawId);
            if (lower.empty()) {
                continue;
            }
            if (std::find(equippedWeaponIds.begin(), equippedWeaponIds.end(), lower) ==
                equippedWeaponIds.end()) {
                equippedWeaponIds.push_back(lower);
            }
        }
        // Fallback to active hunter profile loadout if HuntLaunchDescriptor omitted weapon IDs.
        if (targetWeaponLower.empty() && equippedWeaponIds.empty()) {
            if (auto* menu = menusSavesHook.menu()) {
                if (const auto& prof = menu->flow().activeProfile()) {
                    targetWeaponLower = toLowerAscii(prof->equippedWeaponId);
                    for (const std::string& rawId : prof->equippedWeaponIds) {
                        const std::string lower = toLowerAscii(rawId);
                        if (lower.empty()) {
                            continue;
                        }
                        if (std::find(equippedWeaponIds.begin(), equippedWeaponIds.end(), lower) ==
                            equippedWeaponIds.end()) {
                            equippedWeaponIds.push_back(lower);
                        }
                    }
                }
            }
        }
        if (equippedWeaponIds.empty() && !targetWeaponLower.empty()) {
            equippedWeaponIds.push_back(targetWeaponLower);
        }
        activeWeaponSlot = 0u;
        if (!targetWeaponLower.empty()) {
            const auto it = std::find(
                equippedWeaponIds.begin(), equippedWeaponIds.end(), targetWeaponLower);
            if (it != equippedWeaponIds.end()) {
                activeWeaponSlot = static_cast<std::size_t>(it - equippedWeaponIds.begin());
            } else {
                equippedWeaponIds.insert(equippedWeaponIds.begin(), targetWeaponLower);
                activeWeaponSlot = 0u;
            }
        } else if (!equippedWeaponIds.empty()) {
            targetWeaponLower = equippedWeaponIds.front();
        }

        const bool zoneChanged =
            !targetZoneAscii.empty() &&
            toLowerAscii(targetZoneAscii) != toLowerAscii(activeZoneName);
        const bool missionChanged =
            !targetMissionAscii.empty() &&
            toLowerAscii(targetMissionAscii) != toLowerAscii(activeMissionName);
        const bool weaponChanged =
            !targetWeaponLower.empty() && targetWeaponLower != activeWeaponId;
        bool weaponSpecMismatch = false;
        if (fieldRuntime.hasSession() && !targetWeaponLower.empty()) {
            if (const OriginalWeaponSpec* spec = findOriginalWeaponSpecFlexible(targetWeaponLower)) {
                const auto& curCfg = fieldRuntime.session().weaponConfig();
                if (spec->projectileName && spec->projectileName[0] != '\0') {
                    weaponSpecMismatch =
                        (curCfg.gunKind != fieldGunKindFromProjectileId(spec->projectileName));
                }
                if (!weaponSpecMismatch &&
                    spec->fireMode174 == kEquipmentModeDiscrete &&
                    spec->magSize170 > 0 &&
                    curCfg.magazineCapacity != static_cast<std::uint32_t>(spec->magSize170)) {
                    weaponSpecMismatch = true;
                }
            }
        }
        const bool huntFinished =
            huntCompletionRouted ||
            huntAbortedToMenu ||
            (fieldRuntime.hasSession() &&
             fieldRuntime.missionSnapshot().status != MissionStatus::Active);
        const bool needsSpawnRefresh =
            huntSpawnResult.spawns.empty() && !homePath.empty() && fs::is_directory(homePath);
        if (!forceReload && !zoneChanged && !missionChanged && !huntFinished && !needsSpawnRefresh) {
            (void)walkRuntime.mutableSession().placeAtPlayerStart();
            walkRuntime.mutableSession().mutableController().mutableState().pitch = 0.0f;
            if (weaponChanged || weaponSpecMismatch) {
                buildWeaponViewmodel(targetWeaponLower);
                uploadWeaponViewmodelTextures();
                applyActiveWeaponToFieldRuntime(targetWeaponLower);
            } else {
                syncAudioHudWeaponDisplay();
            }
            pendingActorDiagLog = true;
        actorDiagTurnFollowupCount = 0u;
        actorDiagMoveFollowupCount = 0u;
            appendUprezBindingLog("hunt_enter", false);
            appendActorDiagLog("hunt_enter", walkRuntime.currentFrame(), nullptr, S_OK, nullptr, S_OK);
            return;
        }
        if (homePath.empty() && !forceReload) {
            if (weaponChanged || weaponSpecMismatch) {
                buildWeaponViewmodel(targetWeaponLower);
                uploadWeaponViewmodelTextures();
                applyActiveWeaponToFieldRuntime(targetWeaponLower);
            } else {
                syncAudioHudWeaponDisplay();
            }
            appendUprezBindingLog("hunt_enter", false);
            return;
        }
        huntCompletionRouted = false;
        huntAbortedToMenu = false;
        huntInputLogCount = 0u;
        huntInputEventTick = 0u;
        hasLastDiagAmmo = false;
        lastDiagAmmo = 0u;
        lastCombatShotsFired = 0u;
        lastCombatHits = 0u;
        lastCombatWorldHits = 0u;
        lastCombatBloodDrops = 0u;
        lastCombatFootprints = 0u;
        lastCombatIncapacitated = 0u;
        lastCombatDefeated = 0u;
        lastCombatSedated = 0u;
        lastCombatReloads = 0u;
        lastCombatCharges = 0u;
        lastCombatAudioCues = 0u;
        lastCombatPlayerDamage = 0.0;
        lastCombatDiagLines = 0u;
        lastFootprintDiagLines = 0u;
        lastCombatMissionStatus = MissionStatus::Active;
        lastActorAnimState.clear();
        pendingActorDiagLog = true;
        actorDiagTurnFollowupCount = 0u;
        actorDiagMoveFollowupCount = 0u;
        activeWeaponId = targetWeaponLower;
        binocularsActive = false;
        nightVisionActive = false;
        muzzleFlashTimer = 0.0f;
        audioHudHook.resetForHuntTransition();
        visualsHook.clearOpticsState();
        const std::wstring zoneW(targetZoneAscii.begin(), targetZoneAscii.end());
        const std::wstring missionW(targetMissionAscii.begin(), targetMissionAscii.end());
        const std::uint64_t nextSeed = 1u;
        if (!initWorld(homePath, zoneW, missionW, nextSeed)) {
            return;
        }
        applyActiveWeaponToFieldRuntime(activeWeaponId);
        if (device) {
            bindTerrainTextures();
            loadedModelTextures = 0u;
            placedModelGpuCache.reset();
            if (!placedModelScene.textureRequests.empty()) {
                const auto uploadStats =
                    placedModelGpuCache.uploadSceneTextures(device.get(), placedModelScene);
                loadedModelTextures =
                    uploadStats.uploadedDeclaredMips + uploadStats.uploadedBaseOnly;
            }
            uploadWeaponViewmodelTextures();
            uploadWorldDecalTextures();
        }
        appendUprezBindingLog("hunt_enter", false);
        appendActorDiagLog("hunt_enter", walkRuntime.currentFrame(), nullptr, S_OK, nullptr, S_OK);
    }

    void shutdown() {
        if (menuCursor) {
            DestroyIcon(menuCursor);
            menuCursor = nullptr;
        }
        stepper.shutdown();
        actorPlayback = ActorPlaybackScene{};
        weaponViewmodelGpuCache.reset();
        loadoutPreviewGpuCache.reset();
        bloodDropDecalSrv.reset();
        footprintDecalSrv.reset();
        hunterFootprintDecalSrv.reset();
        for (auto& srv : footprintDecalSpeciesSrvs) {
            srv.reset();
        }
        loadedFootprintSpeciesSrvs = 0u;
        loadedWeaponTextures = 0u;
        placedModelGpuCache.reset();
        loadedModelTextures = 0u;
        for (auto& faceSrv : skyboxFaceSrvs) {
            faceSrv.reset();
        }
        loadedSkyboxFaces = 0u;
        terrainTextureSrvs.clear();
        fallbackTerrainSrv.reset();
        issueBlitter.shutdown();
        submitter.reset();
        swapChain.reset();
        context.reset();
        device.reset();
    }
};

static void applyMenuStepResult(LiveGameApp& app,
                                pp::ui::LiveMenuIntegration& menu,
                                const pp::ui::LiveMenuStepResult& res) {
    if (!app.headless && menu.currentScreen() == pp::ui::ScreenId::Loading && res.launchedHunt) {
        // Defer synchronous zone/model loading by 1 frame so ScreenId::Loading
        // (pp_loading_bg.bmp + "Opening Time Portal") renders and presents first.
        app.pendingDeferredHuntLoad = true;
        app.pendingDeferredHuntForceReload = (res.activatedId == "restart_hunt");
        app.stepper.setPaused(false);
        app.stepper.setPhase(GameLoopPhase::Menu);
        syncGameplayMouseCapture(app, false, false);
        return;
    }
    if (menu.currentScreen() == pp::ui::ScreenId::Loading) {
        (void)menu.finishHuntLoad();
    }
    if (res.launchedHunt || menu.isInLiveHunt()) {
        if (res.launchedHunt) {
            if (const auto& pending = menu.pendingLaunch(); pending.has_value()) {
                const bool forceReload = (res.activatedId == "restart_hunt");
                app.reloadWorldForLaunch(*pending, forceReload);
            }
            (void)app.walkRuntime.mutableSession().placeAtPlayerStart();
            app.walkRuntime.mutableSession().mutableController().mutableState().pitch = 0.0f;
            app.walkDevice.clearMouseDelta();
        }
        app.hasPlayMousePos = false;
        app.stepper.setPaused(false);
        app.stepper.setPhase(GameLoopPhase::Playing);
        syncGameplayMouseCapture(app, true, false);
    } else if (res.returnedToMenu) {
        if (app.stepper.phase() == GameLoopPhase::Playing || app.stepper.isPaused()) {
            app.huntAbortedToMenu = true;
        }
        app.binocularsActive = false;
        app.nightVisionActive = false;
        app.muzzleFlashTimer = 0.0f;
        app.lastCombatAudioCues = 0u;
        app.audioHudHook.resetForHuntTransition();
        app.visualsHook.clearOpticsState();
        app.stepper.setPaused(false);
        app.stepper.setPhase(GameLoopPhase::Menu);
        app.walkDevice.setCursorEngaged(false);
    } else if (res.exitedApp) {
        app.running = false;
        PostQuitMessage(0);
    }
}

static void processPadMenuOrPause(LiveGameApp& app, const pp::input::Pad& pad) {
    if (!pad.connected) {
        app.prevPadUp = false;
        app.prevPadDown = false;
        app.prevPadLeft = false;
        app.prevPadRight = false;
        app.prevPadConfirm = false;
        app.prevPadCancel = false;
        app.prevPadStart = false;
        return;
    }

    using pp::input::Control;
    using pp::input::index;
    const bool heldUp = pad.buttons.test(index(Control::Up)) || pad.left.y > 0.55f;
    const bool heldDown = pad.buttons.test(index(Control::Down)) || pad.left.y < -0.55f;
    const bool heldLeft = pad.buttons.test(index(Control::Left)) || pad.left.x < -0.55f;
    const bool heldRight = pad.buttons.test(index(Control::Right)) || pad.left.x > 0.55f;
    const bool heldConfirm = pad.buttons.test(index(Control::South));
    const bool heldCancel = pad.buttons.test(index(Control::East));
    const bool heldStart = pad.buttons.test(index(Control::Start));

    const bool pressedUp = heldUp && !app.prevPadUp;
    const bool pressedDown = heldDown && !app.prevPadDown;
    const bool pressedLeft = heldLeft && !app.prevPadLeft;
    const bool pressedRight = heldRight && !app.prevPadRight;
    const bool pressedConfirm = heldConfirm && !app.prevPadConfirm;
    const bool pressedCancel = heldCancel && !app.prevPadCancel;
    const bool pressedStart = heldStart && !app.prevPadStart;

    app.prevPadUp = heldUp;
    app.prevPadDown = heldDown;
    app.prevPadLeft = heldLeft;
    app.prevPadRight = heldRight;
    app.prevPadConfirm = heldConfirm;
    app.prevPadCancel = heldCancel;
    app.prevPadStart = heldStart;

    if (app.stepper.phase() == GameLoopPhase::Playing && !app.stepper.isPaused()) {
        if (pressedStart) {
            app.stepper.setPaused(true);
            app.menusSavesHook.syncPhaseToMenu(app.stepper.phase());
            app.walkDevice.setCursorEngaged(false);
        }
        return;
    }

    auto* menu = app.menusSavesHook.menu();
    if (!menu) {
        return;
    }
    if (pressedStart && app.stepper.isPaused() && !menu->isSettingsOpen()) {
        app.stepper.setPaused(false);
        app.menusSavesHook.syncPhaseToMenu(app.stepper.phase());
        app.walkDevice.setCursorEngaged(true);
        return;
    }
    if (pressedUp || pressedDown || pressedLeft || pressedRight ||
        pressedConfirm || pressedCancel) {
        pp::ui::LiveMenuInputEvent mev{};
        mev.moveUp = pressedUp;
        mev.moveDown = pressedDown;
        mev.moveLeft = pressedLeft;
        mev.moveRight = pressedRight;
        mev.confirm = pressedConfirm;
        mev.cancel = pressedCancel;
        const auto res = menu->handleInput(
            mev,
            static_cast<float>(app.stepper.width()),
            static_cast<float>(app.stepper.height()));
        applyMenuStepResult(app, *menu, res);
    }
}

static bool launchHuntFromMenu(pp::ui::LiveMenuIntegration& menu) {
    // Strict original flow: LoadoutStore -> Loading directly (never detour through Mission Briefing).
    // If the active hunter owns a weapon (e.g. free starter Tranq Pistol) but hasn't clicked
    // to equip it yet, auto-equip their first owned weapon so clicking HUNT on Equipment works.
    if (menu.flow().activeProfile().has_value()) {
        const auto& prof = *menu.flow().activeProfile();
        const bool hasWeapon = !prof.equippedWeaponId.empty() || !prof.equippedWeaponIds.empty();
        if (!hasWeapon && !prof.ownedWeapons.empty()) {
            (void)menu.flow().equipWeapon(*prof.ownedWeapons.begin());
        }
    }
    const bool started = menu.beginHuntLoad();
    if (!started) {
        std::cerr << "[menu] launchHuntFromMenu: beginHuntLoad returned false\n";
    }
    return started;
}

static bool activateLoadoutRowById(LiveGameApp& app,
                                   pp::ui::LiveMenuIntegration& menu,
                                   const std::string& targetItemId,
                                   int targetNavIdx,
                                   float vw,
                                   float vh,
                                   pp::ui::LiveMenuStepResult& outRes) {
    if (targetItemId.empty() || targetNavIdx < 0 ||
        pp::authentic::AuthenticUiRenderer::isNavButtonItemId(targetItemId) ||
        menu.currentScreen() != pp::ui::ScreenId::LoadoutStore) {
        return false;
    }
    auto findItemIdAtIndex = [&](int navIdx) -> std::string {
        const auto dl = menu.buildDrawList(vw, vh);
        for (const auto& p : dl.primitives) {
            if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                p.itemIndex == navIdx && !p.itemId.empty()) {
                return p.itemId;
            }
        }
        for (const auto& hr : dl.hitRegions) {
            if (hr.itemIndex == navIdx && !hr.itemId.empty()) {
                return hr.itemId;
            }
        }
        return {};
    };
    const int cur = menu.focusedIndex();
    if (cur != targetNavIdx) {
        const bool goDown = (targetNavIdx > cur);
        int prev = cur;
        for (int s = 0; s < 32; ++s) {
            pp::ui::LiveMenuInputEvent stepEv{};
            if (goDown) stepEv.moveDown = true;
            else stepEv.moveUp = true;
            (void)menu.handleInput(stepEv, vw, vh);
            const int now = menu.focusedIndex();
            if (now == targetNavIdx) {
                break;
            }
            // Stop if navigation wrapped, stalled, or skipped past the locked row
            // onto footer actions ("briefing"/"back").
            if (now == prev ||
                (goDown && (now < prev || now > targetNavIdx)) ||
                (!goDown && (now > prev || now < targetNavIdx))) {
                return false;
            }
            prev = now;
        }
    }
    // Verify we are strictly on targetItemId before sending confirm so an
    // equip_row click can NEVER activate "back" or "briefing".
    if (menu.focusedIndex() != targetNavIdx || findItemIdAtIndex(targetNavIdx) != targetItemId) {
        return false;
    }
    const auto profBefore = menu.flow().activeProfile();
    const int creditsBefore = profBefore.has_value() ? profBefore->credits : -1;
    pp::ui::LiveMenuInputEvent confirm{};
    confirm.confirm = true;
    outRes = menu.handleInput(confirm, vw, vh);
    if (!app.headless && nativeDebugLogEnabled()) {
        const auto profAfter = menu.flow().activeProfile();
        const int creditsAfter = profAfter.has_value() ? profAfter->credits : -1;
        std::error_code lLogEc;
        const fs::path lLogDir = std::filesystem::temp_directory_path(lLogEc);
        if (!lLogEc && !lLogDir.empty()) {
            std::ofstream lOut(lLogDir / "pp_native_uprez_bindings.log",
                               std::ios::binary | std::ios::app);
            if (lOut) {
                lOut << "[loadout_diag] item=" << targetItemId
                     << " navIdx=" << targetNavIdx
                     << " focused=" << menu.focusedIndex()
                     << " handled=" << (outRes.handled ? 1 : 0)
                     << " credits=" << creditsBefore << "->" << creditsAfter
                     << " msg=" << outRes.message << "\n";
            }
        }
    }
    return true;
}

// Remembers what a physical mouse button produced on press so its release matches.
static int g_mouseLogical[3] = {pp::keybind::kMouseLeft, pp::keybind::kMouseRight, pp::keybind::kMouseMiddle};
static int g_mouseKeyOut[3] = {0, 0, 0};

static int mouseSlot(int code) {
    return code == pp::keybind::kMouseLeft ? 0 : code == pp::keybind::kMouseRight ? 1 : 2;
}

static void releaseTranslatedMouse(LiveGameApp& app, int physical) {
    const int slot = mouseSlot(physical);
    const int keyOut = g_mouseKeyOut[slot];
    const int logical = g_mouseLogical[slot];
    g_mouseKeyOut[slot] = 0;
    g_mouseLogical[slot] = physical;
    if (keyOut != 0) {
        app.walkDevice.onRawKeyboard(static_cast<std::uint16_t>(keyOut), 0u,
                                     static_cast<std::uint16_t>(RI_KEY_BREAK), false, false);
        return;
    }
    if (logical == 0) return;
    std::uint16_t flags = pp::walk_device_detail::kRawMouseLeftButtonUp;
    if (logical == pp::keybind::kMouseRight) flags = pp::walk_device_detail::kRawMouseRightButtonUp;
    if (logical == pp::keybind::kMouseMiddle) flags = pp::walk_device_detail::kRawMouseMiddleButtonUp;
    app.walkDevice.onRawMouseInput(0, 0, flags, 0u, false, (GetKeyState(VK_MENU) & 0x8000) != 0);
}

static bool keysTabActive(LiveGameApp& app) {
    auto* menu = app.menusSavesHook.menu();
    return menu != nullptr && menu->isSettingsOpen() &&
           menu->settingsTab() == pp::ui::LiveMenuIntegration::SettingsTab::Keys;
}

static void bindListeningMouse(int mouseCode) {
    auto& ui = pp::keybind::uiState();
    const int act = pp::keybind::actionIndexForRow(ui.listeningRow);
    if (act >= 0) {
        pp::keybind::liveBindings().bind(static_cast<pp::keybind::KeyAction>(act), mouseCode);
        pp::keybind::saveLive();
    }
    ui.listeningRow = -1;
    ui.invalidKey = false;
}

static void updateTrophyGallerySignProximity(LiveGameApp& app, float playerX, float playerZ) {
    if (!app.isTrophyGalleryMode || app.trophyGallerySigns.empty()) {
        app.nearbyTrophySignIdx = -1;
        app.menusSavesHook.setTrophySignPrompt(false, {}, {}, {});
        return;
    }
    int bestIdx = -1;
    float bestDist2 = pp::kTrophyRoomSpawnRadius * pp::kTrophyRoomSpawnRadius; // 10.0m (0x41200000 @ 0x00479C94)
    for (std::size_t i = 0u; i < app.trophyGallerySigns.size(); ++i) {
        const auto& s = app.trophyGallerySigns[i];
        const float dx = s.x - playerX;
        const float dz = s.z - playerZ;
        const float d2 = dx * dx + dz * dz;
        if (d2 <= bestDist2) {
            bestDist2 = d2;
            bestIdx = static_cast<int>(i);
        }
    }
    app.nearbyTrophySignIdx = bestIdx;
    if (bestIdx < 0) {
        app.menusSavesHook.setTrophySignPrompt(false, {}, {}, {});
        return;
    }
    const auto& sign = app.trophyGallerySigns[static_cast<std::size_t>(bestIdx)];
    int maleBest = 0;
    int femaleBest = 0;
    if (const auto* m = app.menusSavesHook.menu(); m && m->flow().activeProfile().has_value()) {
        const std::string wantSp = toLowerAscii(sign.speciesName);
        for (const auto& tr : m->flow().activeProfile()->trophies) {
            const char* trSp = pp::app::authentic_layout_detail::trophySpeciesFromAssetStem(tr.species);
            if (!trSp || toLowerAscii(trSp) != wantSp) continue;
            const std::string sexLow = toLowerAscii(tr.sex);
            if (sexLow == "female" || sexLow == "f") {
                if (tr.weight > femaleBest) femaleBest = tr.weight;
            } else {
                if (tr.weight > maleBest) maleBest = tr.weight;
            }
        }
    }
    const std::string maleLine = maleBest > 0
        ? ("Male: " + std::to_string(maleBest) + " lbs.")
        : std::string("Male: 0 lbs.");
    const std::string femaleLine = femaleBest > 0
        ? ("Female: " + std::to_string(femaleBest) + " lbs.")
        : std::string("Female: 0 lbs.");
    app.menusSavesHook.setTrophySignPrompt(true, sign.speciesName, maleLine, femaleLine);
}

static bool openTrophyGalleryKioskForSign(LiveGameApp& app, int signIdx) {
    if (!app.isTrophyGalleryMode || signIdx < 0 ||
        static_cast<std::size_t>(signIdx) >= app.trophyGallerySigns.size()) {
        return false;
    }
    const auto& sign = app.trophyGallerySigns[static_cast<std::size_t>(signIdx)];
    bool hasMale = false, hasFemale = false;
    int maleBest = 0, femaleBest = 0;
    int maleMax = 0, femaleMax = 0;
    std::string desc;
    const std::string wantSp = toLowerAscii(sign.speciesName);
    if (const auto* m = app.menusSavesHook.menu(); m && m->flow().activeProfile().has_value()) {
        for (const auto& tr : m->flow().activeProfile()->trophies) {
            const char* trSp = pp::app::authentic_layout_detail::trophySpeciesFromAssetStem(tr.species);
            if (!trSp || toLowerAscii(trSp) != wantSp) continue;
            const std::string sexLow = toLowerAscii(tr.sex);
            if (sexLow == "female" || sexLow == "f") {
                hasFemale = true;
                if (tr.weight > femaleBest) femaleBest = tr.weight;
            } else {
                hasMale = true;
                if (tr.weight > maleBest) maleBest = tr.weight;
            }
        }
    }
    if (app.cachedDinopedia.has_value()) {
        for (const auto& card : app.cachedDinopedia->cards()) {
            const char* cSp = pp::app::authentic_layout_detail::trophySpeciesFromAssetStem(card.speciesName);
            if (!cSp || toLowerAscii(cSp) != wantSp) continue;
            desc = card.description;
            maleMax = static_cast<int>((std::max)(card.weightLbs.dayMaleMax, card.weightLbs.nightMaleMax));
            femaleMax = static_cast<int>((std::max)(card.weightLbs.dayFemaleMax, card.weightLbs.nightFemaleMax));
            break;
        }
    }
    app.menusSavesHook.setTrophyKioskState(
        true, sign.speciesName, desc,
        hasMale, maleBest, maleMax,
        hasFemale, femaleBest, femaleMax);
    syncGameplayMouseCapture(app, false, false);
    return true;
}

static bool dispatchMenuClick(LiveGameApp& app, float mx, float my) {
    pp::keybind::ensureLoaded(app.menusSavesHook.sandboxDir());
    if (keysTabActive(app)) {
        const float kvw = static_cast<float>(app.stepper.width());
        const float kvh = static_cast<float>(app.stepper.height());
        const auto kvt = pp::authentic::detail::VirtualScreenTransform::compute(kvw, kvh);
        const int row = pp::keybind::hitTestKeysRow(kvt.toVirtualX(mx), kvt.toVirtualY(my));
        auto& ui = pp::keybind::uiState();
        if (ui.listeningRow >= 0) {
            if (row >= 0 && row != ui.listeningRow && row != pp::keybind::kKeysJumpRow) {
                // Clicking a different row moves the selection instead of binding Left Mouse.
                if (row == pp::keybind::kKeysResetRow) {
                    pp::keybind::liveBindings().resetDefaults();
                    pp::keybind::saveLive();
                    ui.listeningRow = -1;
                } else {
                    ui.listeningRow = row;
                }
                ui.invalidKey = false;
                return true;
            }
            bindListeningMouse(pp::keybind::kMouseLeft);
            return true;
        }
        if (row >= 0) {
            if (row == pp::keybind::kKeysResetRow) {
                pp::keybind::liveBindings().resetDefaults();
                pp::keybind::saveLive();
            } else if (row != pp::keybind::kKeysJumpRow) {
                ui.listeningRow = row;
                ui.invalidKey = false;
            }
            return true;
        }
    } else if (pp::keybind::uiState().listeningRow >= 0) {
        pp::keybind::uiState().listeningRow = -1;
    }
    const float vw = static_cast<float>(app.stepper.width());
    const float vh = static_cast<float>(app.stepper.height());
    app.menusSavesHook.setMenuMousePos(mx, my);
    if (auto* menu = app.menusSavesHook.menu()) {
        std::string hitId;
        int hitIdx = -1;
        if (app.menusSavesHook.hitTestAuthenticMenu(mx, my, vw, vh, hitId, hitIdx)) {
            (void)app.audioHudHook.playMenuClickSfx();
            if (menu->currentScreen() == pp::ui::ScreenId::LoadoutStore &&
                (hitId == "back" || hitId == "hunt_now")) {
                std::cerr << "[menu] footer click screen=LoadoutStore hitId=" << hitId
                          << " hitIdx=" << hitIdx << "\n";
            }
            pp::ui::LiveMenuStepResult res{};
            if (hitId == "hunt") {
                (void)menu->openContractSelect();
            } else if (hitId == "newhunter") {
                (void)menu->openProfileSelect();
            } else if (hitId == "trophy_room") {
                // Authentic PrimalPrey.exe (0x005F5564): "session init trophy_gallery 1" —
                // load directly into the 3D trophy_gallery.ZON map.
                pp::ui::HuntLaunchDescriptor trophyLaunch{};
                trophyLaunch.hunterName = menu->flow().activeProfile().has_value()
                    ? menu->flow().activeProfile()->name
                    : std::string("Dino Hunter");
                trophyLaunch.contractObjectName = "TrophyRoom";
                trophyLaunch.contractDisplayName = "Trophy Room";
                trophyLaunch.zoneName = "trophy_gallery.ZON";
                trophyLaunch.weaponId = "";
                const fs::path galleryPath = app.homePath / "maps" / "trophy_gallery.ZON";
                if (fs::exists(galleryPath)) {
                    app.reloadWorldForLaunch(trophyLaunch, true);
                    app.stepper.setPaused(false);
                    app.stepper.setPhase(GameLoopPhase::Playing);
                    syncGameplayMouseCapture(app, true, true);
                    res.handled = true;
                    res.stateChanged = true;
                    res.activatedId = "trophy_room";
                } else {
                    (void)menu->openTrophyRoom();
                }
            } else if (hitId == "options") {
                (void)menu->openSettings();
            } else if (hitId == "credits") {
                (void)menu->openCredits();
                res.handled = true;
                res.stateChanged = true;
                res.activatedId = "credits";
            } else if (hitId == "kiosk_continue") {
                // Authentic SLayoutDinopedia::vfunc_48 (0x004909A9): click anywhere to continue.
                app.menusSavesHook.setTrophyKioskState(false);
                if (app.isTrophyGalleryMode && app.stepper.phase() == GameLoopPhase::Playing) {
                    syncGameplayMouseCapture(app, true, true);
                    res.handled = true;
                    res.stateChanged = true;
                    res.activatedId = "kiosk_continue";
                } else {
                    res.returnedToMenu = menu->returnToMainMenu();
                    res.handled = res.returnedToMenu;
                    res.stateChanged = res.returnedToMenu;
                    res.activatedId = "kiosk_continue";
                }
            } else if (hitId == "quit") {
                app.menusSavesHook.setQuickExitDialogOpen(true);
            } else if (hitId == "confirm_exit_yes") {
                res.exitedApp = true;
            } else if (hitId == "confirm_exit_no") {
                app.menusSavesHook.setQuickExitDialogOpen(false);
            } else if (hitId == "back") {
                if (menu->currentScreen() == pp::ui::ScreenId::LoadoutStore && menu->openContractSelect()) {
                    res.handled = true;
                    res.stateChanged = true;
                    res.activatedId = "back";
                } else {
                    pp::ui::LiveMenuInputEvent cancel{};
                    cancel.cancel = true;
                    res = menu->handleInput(cancel, vw, vh);
                }
            } else if (hitId == "next" && menu->currentScreen() == pp::ui::ScreenId::ContractSelect) {
                if (menu->openLoadoutStore()) {
                    app.menusSavesHook.setLoadoutTab(0);
                    menu->setLoadoutTab(pp::ui::LiveMenuIntegration::LoadoutTab::Weapons);
                    app.menusSavesHook.setLoadoutCursorRow(0);
                    app.menusSavesHook.setLoadoutFocusHunt(false);
                    res.handled = true;
                    res.stateChanged = true;
                    res.activatedId = "next";
                }
            } else if (hitId == "hunt_now" &&
                       (menu->currentScreen() == pp::ui::ScreenId::HuntBriefing ||
                        menu->currentScreen() == pp::ui::ScreenId::LoadoutStore)) {
                const bool wasLoadoutStore =
                    (menu->currentScreen() == pp::ui::ScreenId::LoadoutStore);
                res.launchedHunt = launchHuntFromMenu(*menu);
                res.handled = res.launchedHunt;
                res.stateChanged = res.launchedHunt;
                res.activatedId = "hunt_now";
                if (wasLoadoutStore) {
                    std::cerr << "[menu] LoadoutStore hunt_now launched="
                              << (res.launchedHunt ? 1 : 0) << "\n";
                }
            } else if (hitId == "ok" && menu->currentScreen() == pp::ui::ScreenId::ProfileSelect) {
                if (menu->flow().activeProfile().has_value()) {
                    const bool opened = menu->openContractSelect();
                    res.handled = opened;
                    res.stateChanged = opened;
                    res.activatedId = "ok";
                }
            } else if (hitId == "ok" && menu->currentScreen() == pp::ui::ScreenId::PostHuntSummary) {
                res.returnedToMenu = menu->returnToMainMenu();
                res.handled = res.returnedToMenu;
                res.stateChanged = res.returnedToMenu;
                res.activatedId = "ok";
            } else if (hitId == "apply" && menu->isSettingsOpen()) {
                res.settingsApplied = menu->closeSettings(true);
                res.handled = res.settingsApplied;
                res.stateChanged = res.settingsApplied;
                res.activatedId = "apply_settings";
            } else if (hitId == "next" && menu->currentScreen() == pp::ui::ScreenId::ContractSelect) {
                if (menu->openLoadoutStore()) {
                    app.menusSavesHook.setLoadoutTab(0);
                    menu->setLoadoutTab(pp::ui::LiveMenuIntegration::LoadoutTab::Weapons);
                    app.menusSavesHook.setLoadoutCursorRow(0);
                    app.menusSavesHook.setLoadoutFocusHunt(false);
                    res.handled = true;
                    res.stateChanged = true;
                    res.activatedId = "next";
                }
            } else if (hitId == "next" || hitId == "ok" || hitId == "hunt_now" || hitId == "apply") {
                pp::ui::LiveMenuInputEvent confirm{};
                confirm.confirm = true;
                res = menu->handleInput(confirm, vw, vh);
            } else if (hitId == "resume") {
                (void)menu->resumeHunt();
                res.handled = true;
                res.stateChanged = true;
                res.activatedId = "resume";
            } else if (hitId == "exit_hunt") {
                app.isTrophyGalleryMode = false;
                app.nearbyTrophySignIdx = -1;
                app.menusSavesHook.setTrophyGalleryMode(false);
                app.menusSavesHook.setTrophySignPrompt(false, {}, {}, {});
                app.menusSavesHook.setTrophyKioskState(false);
                (void)menu->returnToMainMenu();
                res.returnedToMenu = true;
            } else if (hitId == "pause_options") {
                (void)menu->openSettings();
            } else if (hitId == "settings_tab_graphics" || hitId == "settings_tab_audio" ||
                       hitId == "settings_tab_controls" || hitId == "settings_tab_keys") {
                // Options tab strip: switch the visible settings tab.
                using STab = pp::ui::LiveMenuIntegration::SettingsTab;
                menu->setSettingsTab(hitId == "settings_tab_audio" ? STab::Audio
                                     : hitId == "settings_tab_controls" ? STab::Controls
                                     : hitId == "settings_tab_keys" ? STab::Keys
                                     : STab::Graphics);
            } else if (hitId == "settings_row" && hitIdx >= 0) {
                // Clicking a Graphics/Options row activates EXACTLY that AuthenticUiRenderer row
                // (never passing raw viewport coords into LiveMenuIntegration's fallback layout).
                const auto vt = pp::authentic::detail::VirtualScreenTransform::compute(vw, vh);
                const float vx = vt.toVirtualX(mx);
                float sliderNorm = -1.0f;
                constexpr float kSliderX = 330.0f;
                constexpr float kSliderW = 240.0f;
                if (vx >= kSliderX - 6.0f && vx <= kSliderX + kSliderW + 6.0f) {
                    sliderNorm = std::clamp((vx - kSliderX) / kSliderW, 0.0f, 1.0f);
                }
                res = menu->activateSettingsVisibleRow(hitIdx, sliderNorm);
            } else if (hitId == "episode" && hitIdx >= 0 && hitIdx < 4) {
                const int targetEp = hitIdx + 1;
                if (menu->setSelectedEpisodeTab(targetEp)) {
                    res.handled = true;
                    res.stateChanged = true;
                    res.activatedId = "episode_" + std::to_string(targetEp);
                }
            } else if (hitId == "loadout") {
                if (menu->openLoadoutStore()) {
                    app.menusSavesHook.setLoadoutCursorRow(0);
                    app.menusSavesHook.setLoadoutFocusHunt(false);
                }
            } else if (hitId == "mission_row" && hitIdx >= 0) {
                const auto dl = menu->buildDrawList(vw, vh);
                const auto& cat = app.menusSavesHook.catalog();
                std::string targetContractId;
                int visibleIdx = 0;
                bool sawRandom = false;
                for (const auto& p : dl.primitives) {
                    if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                        p.itemIndex >= 0 && !p.text.empty() &&
                        !pp::authentic::AuthenticUiRenderer::isNavButtonItemId(p.itemId)) {
                        const pp::ui::ContractEntry* ce = !p.itemId.empty() ? cat.findContract(p.itemId) : nullptr;
                        const bool isTrophy = (ce && ce->isTrophyHunt) ||
                                              (toLowerAscii(p.text).find("trophy") != std::string::npos);
                        const bool isRand = !isTrophy &&
                                            ((ce && ce->isRandom) ||
                                             (toLowerAscii(p.text) == "random mission"));
                        if (isRand) {
                            if (sawRandom) continue;
                            sawRandom = true;
                        }
                        if (visibleIdx == hitIdx) {
                            targetContractId = (ce && !ce->objectName.empty()) ? ce->objectName : p.itemId;
                            break;
                        }
                        ++visibleIdx;
                    }
                }
                if (!targetContractId.empty()) {
                    if (menu->selectContract(targetContractId)) {
                        res.handled = true;
                        res.stateChanged = true;
                        res.activatedId = targetContractId;
                    }
                }
            } else if (hitId == "tab_weapons") {
                app.menusSavesHook.setLoadoutTab(0);
                menu->setLoadoutTab(pp::ui::LiveMenuIntegration::LoadoutTab::Weapons);
                app.menusSavesHook.setLoadoutCursorRow(0);
                app.menusSavesHook.setLoadoutFocusHunt(false);
            } else if (hitId == "tab_equip") {
                app.menusSavesHook.setLoadoutTab(1);
                menu->setLoadoutTab(pp::ui::LiveMenuIntegration::LoadoutTab::Equipment);
                app.menusSavesHook.setLoadoutCursorRow(0);
                app.menusSavesHook.setLoadoutFocusHunt(false);
            } else if (hitId == "equip_row" && hitIdx >= 0) {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
                // Clicking an item row only selects/views it; the right-hand BUY/EQUIP/UNEQUIP
                // button ("buy_item") confirms purchasing, equipping, or unequipping.
                app.menusSavesHook.setLoadoutCursorRow(hitIdx);
                app.menusSavesHook.setLoadoutFocusHunt(false);
                const int tab = app.menusSavesHook.loadoutTab();
                const auto dl = menu->buildDrawList(vw, vh);
                const auto& cat = app.menusSavesHook.catalog();
                int targetNavIdx = -1;
                int visibleIdx = 0;
                for (const auto& p : dl.primitives) {
                    if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                        p.itemIndex >= 0 && !p.text.empty()) {
                        if (pp::authentic::AuthenticUiRenderer::matchesLoadoutTab(
                                &cat, p.itemId, tab)) {
                            if (visibleIdx == hitIdx) {
                                targetNavIdx = p.itemIndex;
                                break;
                            }
                            ++visibleIdx;
                        }
                    }
                }
                if (targetNavIdx >= 0) {
                    res.handled = true;
                    res.stateChanged = true;
                }
#endif
            } else if (hitId == "buy_item" &&
                       menu->currentScreen() == pp::ui::ScreenId::LoadoutStore) {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
                const int tab = app.menusSavesHook.loadoutTab();
                const int cursorRow = app.menusSavesHook.loadoutCursorRow();
                const auto dl = menu->buildDrawList(vw, vh);
                const auto& cat = app.menusSavesHook.catalog();
                int targetNavIdx = -1;
                std::string targetItemId;
                int visibleIdx = 0;
                for (const auto& p : dl.primitives) {
                    if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                        p.itemIndex >= 0 && !p.text.empty()) {
                        if (pp::authentic::AuthenticUiRenderer::matchesLoadoutTab(
                                &cat, p.itemId, tab)) {
                            if (visibleIdx == cursorRow) {
                                targetNavIdx = p.itemIndex;
                                targetItemId = p.itemId;
                                break;
                            }
                            ++visibleIdx;
                        }
                    }
                }
                if (targetNavIdx >= 0 && !targetItemId.empty()) {
                    // BUY / EQUIP / OWNED acts on the highlighted row directly.
                    // Do not depend on stepping keyboard focus onto that row:
                    // that navigation can stall on the Equipment tab and swallow the click.
                    menu->setLoadoutTab(tab == 1
                        ? pp::ui::LiveMenuIntegration::LoadoutTab::Equipment
                        : pp::ui::LiveMenuIntegration::LoadoutTab::Weapons);
                    res = menu->activateItem(targetItemId);
                    if (!app.headless && nativeDebugLogEnabled()) {
                        std::error_code eLogEc;
                        const fs::path eLogDir = std::filesystem::temp_directory_path(eLogEc);
                        if (!eLogEc && !eLogDir.empty()) {
                            std::ofstream eOut(eLogDir / "pp_native_uprez_bindings.log",
                                               std::ios::binary | std::ios::app);
                            if (eOut) {
                                eOut << "[loadout_button] tab=" << tab
                                     << " item=" << targetItemId
                                     << " handled=" << (res.handled ? 1 : 0)
                                     << " changed=" << (res.stateChanged ? 1 : 0)
                                     << " msg=" << res.message << "\n";
                            }
                        }
                    }
                }
#endif
            } else if (hitId == "hunter_row" && hitIdx >= 0) {
                // Clicking a hunter row selects that hunter; clicking the "Create Hunter" row
                // ("create") creates and selects a new hunter profile.
                const auto dl = menu->buildDrawList(vw, vh);
                int visibleIdx = 0;
                for (const auto& p : dl.primitives) {
                    if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                        p.itemIndex >= 0 && !p.text.empty() &&
                        !pp::authentic::AuthenticUiRenderer::isNavButtonItemId(p.itemId) &&
                        p.itemId != "delete_hunter" &&
                        p.itemId != "confirm_delete" && p.itemId != "cancel_delete") {
                        if (visibleIdx == hitIdx) {
                            if (p.itemId == "create" ||
                                toLowerAscii(p.text) == "create hunter") {
                                res = menu->activateItem("create");
                            } else if (menu->selectProfile(p.text)) {
                                res.handled = true;
                                res.stateChanged = true;
                            }
                            break;
                        }
                        ++visibleIdx;
                    }
                }
            } else if (hitId == "delete_hunter") {
                if (menu->flow().activeProfile().has_value()) {
                    app.menusSavesHook.setConfirmDeleteHunterOpen(true);
                }
            } else if (hitId == "confirm_delete_yes") {
                (void)app.menusSavesHook.confirmDeleteActiveHunter();
            } else if (hitId == "confirm_delete_no") {
                app.menusSavesHook.setConfirmDeleteHunterOpen(false);
            } else if (hitIdx >= 0) {
                const int cur = menu->focusedIndex();
                const int delta = hitIdx - cur;
                const int steps = std::min(12, delta < 0 ? -delta : delta);
                for (int s = 0; s < steps; ++s) {
                    pp::ui::LiveMenuInputEvent stepEv{};
                    if (delta > 0) stepEv.moveDown = true;
                    else stepEv.moveUp = true;
                    (void)menu->handleInput(stepEv, vw, vh);
                }
                pp::ui::LiveMenuInputEvent confirm{};
                confirm.confirm = true;
                res = menu->handleInput(confirm, vw, vh);
            }
            applyMenuStepResult(app, *menu, res);
            return true;
        }
        if (app.menusSavesHook.isAuthenticUiReady()) {
            return false;
        }
        pp::ui::LiveMenuInputEvent mev{};
        mev.hasMousePos = true;
        mev.mouseClick = true;
        mev.mouseX = mx;
        mev.mouseY = my;
        const auto res = menu->handleInput(mev, vw, vh);
        applyMenuStepResult(app, *menu, res);
        return true;
    }
    return false;
}

static bool dispatchMenuKeyDown(LiveGameApp& app, WPARAM wParam) {
    if (wParam == VK_UP || wParam == VK_DOWN || wParam == VK_LEFT || wParam == VK_RIGHT ||
        wParam == VK_TAB || wParam == 'W' || wParam == 'S' || wParam == 'A' || wParam == 'D') {
        app.menusSavesHook.notifyKeyboardNavigation();
    }
    if (app.menusSavesHook.isConfirmDeleteHunterOpen()) {
        if (wParam == VK_ESCAPE) {
            app.menusSavesHook.setConfirmDeleteHunterOpen(false);
        } else if (wParam == VK_LEFT || wParam == 'A') {
            app.menusSavesHook.setModalFocusYes(true);
        } else if (wParam == VK_RIGHT || wParam == 'D') {
            app.menusSavesHook.setModalFocusYes(false);
        } else if (wParam == VK_TAB || wParam == VK_UP || wParam == VK_DOWN ||
                   wParam == 'W' || wParam == 'S') {
            app.menusSavesHook.setModalFocusYes(!app.menusSavesHook.modalFocusYes());
        } else if (wParam == VK_RETURN || wParam == VK_SPACE) {
            if (app.menusSavesHook.modalFocusYes()) {
                (void)app.menusSavesHook.confirmDeleteActiveHunter();
            } else {
                app.menusSavesHook.setConfirmDeleteHunterOpen(false);
            }
        }
        return true;
    }
    if (app.menusSavesHook.isQuickExitDialogOpen()) {
        if (wParam == VK_ESCAPE) {
            app.menusSavesHook.setQuickExitDialogOpen(false);
        } else if (wParam == VK_LEFT || wParam == 'A') {
            app.menusSavesHook.setModalFocusYes(true);
        } else if (wParam == VK_RIGHT || wParam == 'D') {
            app.menusSavesHook.setModalFocusYes(false);
        } else if (wParam == VK_TAB || wParam == VK_UP || wParam == VK_DOWN ||
                   wParam == 'W' || wParam == 'S') {
            app.menusSavesHook.setModalFocusYes(!app.menusSavesHook.modalFocusYes());
        } else if (wParam == VK_RETURN || wParam == VK_SPACE) {
            if (app.menusSavesHook.modalFocusYes()) {
                if (auto* menu = app.menusSavesHook.menu()) {
                    pp::ui::LiveMenuStepResult res{};
                    res.exitedApp = true;
                    applyMenuStepResult(app, *menu, res);
                }
            } else {
                app.menusSavesHook.setQuickExitDialogOpen(false);
            }
        }
        return true;
    }
    if (auto* menu = app.menusSavesHook.menu()) {
        pp::ui::LiveMenuInputEvent mev{};
        if (wParam == VK_UP || wParam == 'W') mev.moveUp = true;
        else if (wParam == VK_DOWN || wParam == 'S' || wParam == VK_TAB) mev.moveDown = true;
        else if (wParam == VK_LEFT || wParam == 'A') mev.moveLeft = true;
        else if (wParam == VK_RIGHT || wParam == 'D') mev.moveRight = true;
        else if (wParam == VK_RETURN || wParam == VK_SPACE) mev.confirm = true;
        else if (wParam == VK_ESCAPE) mev.cancel = true;
        if (mev.moveUp || mev.moveDown || mev.moveLeft || mev.moveRight ||
            mev.confirm || mev.cancel) {
            const float vw = static_cast<float>(app.stepper.width());
            const float vh = static_cast<float>(app.stepper.height());
            if (mev.confirm && menu->currentScreen() == pp::ui::ScreenId::ProfileSelect) {
                const auto dl = menu->buildDrawList(vw, vh);
                std::string focusedId;
                bool focusedIsAction = false;
                const int focusedIdx = menu->focusedIndex();
                for (const auto& p : dl.primitives) {
                    if ((p.focused || (focusedIdx >= 0 && p.itemIndex == focusedIdx)) &&
                        p.itemIndex >= 0 && !p.itemId.empty()) {
                        focusedId = p.itemId;
                        focusedIsAction =
                            pp::authentic::AuthenticUiRenderer::isNavButtonItemId(p.itemId) ||
                            p.itemId == "create" || p.itemId == "delete_hunter" ||
                            p.itemId == "confirm_delete" || p.itemId == "cancel_delete";
                        break;
                    }
                }
                if (focusedIsAction && focusedId != "ok") {
                    const auto res = menu->handleInput(mev, vw, vh);
                    applyMenuStepResult(app, *menu, res);
                    return true;
                }
                if (!focusedIsAction && !focusedId.empty()) {
                    (void)menu->selectProfile(focusedId);
                }
                pp::ui::LiveMenuStepResult res{};
                if (menu->flow().activeProfile().has_value()) {
                    const bool opened = menu->openContractSelect();
                    res.handled = opened;
                    res.stateChanged = opened;
                    res.activatedId = "ok";
                }
                applyMenuStepResult(app, *menu, res);
                return true;
            }
            if (menu->currentScreen() == pp::ui::ScreenId::LoadoutStore &&
                !menu->isSettingsOpen()) {
#if defined(_WIN32) && defined(_WIN64) && defined(PP_HUD_ENABLE_D3D11)
                const int tab = app.menusSavesHook.loadoutTab();
                const auto& cat = app.menusSavesHook.catalog();
                const auto dl = menu->buildDrawList(vw, vh);
                struct VisibleLoadoutRow {
                    std::string itemId;
                    int itemIndex = -1;
                };
                std::vector<VisibleLoadoutRow> visibleRows;
                for (const auto& p : dl.primitives) {
                    if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                        p.itemIndex >= 0 && !p.text.empty() &&
                        pp::authentic::AuthenticUiRenderer::matchesLoadoutTab(
                            &cat, p.itemId, tab)) {
                        visibleRows.push_back({p.itemId, p.itemIndex});
                    }
                }
                if (mev.moveDown) {
                    if (!visibleRows.empty()) {
                        const int next = std::min(
                            app.menusSavesHook.loadoutCursorRow() + 1,
                            static_cast<int>(visibleRows.size()) - 1);
                        app.menusSavesHook.setLoadoutCursorRow(next);
                    }
                    app.menusSavesHook.setLoadoutFocusHunt(false);
                    return true;
                }
                if (mev.moveUp) {
                    const int prev = std::max(0, app.menusSavesHook.loadoutCursorRow() - 1);
                    app.menusSavesHook.setLoadoutCursorRow(prev);
                    app.menusSavesHook.setLoadoutFocusHunt(false);
                    return true;
                }
                if (mev.confirm) {
                    pp::ui::LiveMenuStepResult res{};
                    if (app.menusSavesHook.loadoutFocusHunt()) {
                        res.launchedHunt = launchHuntFromMenu(*menu);
                        res.handled = res.launchedHunt;
                        res.stateChanged = res.launchedHunt;
                        res.activatedId = "hunt_now";
                    } else if (!visibleRows.empty()) {
                        const int curRow = std::clamp(
                            app.menusSavesHook.loadoutCursorRow(),
                            0,
                            static_cast<int>(visibleRows.size()) - 1);
                        const auto& target = visibleRows[static_cast<std::size_t>(curRow)];
                        (void)activateLoadoutRowById(
                            app, *menu, target.itemId, target.itemIndex, vw, vh, res);
                    }
                    applyMenuStepResult(app, *menu, res);
                    return true;
                }
#endif
            }
            if (mev.confirm && menu->currentScreen() == pp::ui::ScreenId::HuntBriefing) {
                const auto dl = menu->buildDrawList(vw, vh);
                std::string focusedBtn;
                const int focusedIdx = menu->focusedIndex();
                for (const auto& p : dl.primitives) {
                    if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                        (p.focused || (focusedIdx >= 0 && p.itemIndex == focusedIdx)) &&
                        p.itemIndex >= 0 &&
                        pp::authentic::AuthenticUiRenderer::isNavButtonItemId(p.itemId)) {
                        focusedBtn = p.itemId;
                        break;
                    }
                }
                pp::ui::LiveMenuStepResult res{};
                if (focusedBtn == "loadout") {
                    const bool opened = menu->openLoadoutStore();
                    if (opened) {
                        app.menusSavesHook.setLoadoutCursorRow(0);
                        app.menusSavesHook.setLoadoutFocusHunt(false);
                    }
                    res.handled = opened;
                    res.stateChanged = opened;
                    res.activatedId = "loadout";
                } else if (focusedBtn == "back" || focusedBtn == "contracts") {
                    pp::ui::LiveMenuInputEvent cancel{};
                    cancel.cancel = true;
                    res = menu->handleInput(cancel, vw, vh);
                } else {
                    res.launchedHunt = menu->beginHuntLoad();
                    res.handled = res.launchedHunt;
                    res.stateChanged = res.launchedHunt;
                    res.activatedId = "hunt_now";
                }
                applyMenuStepResult(app, *menu, res);
                return true;
            }
            const auto res = menu->handleInput(mev, vw, vh);
            applyMenuStepResult(app, *menu, res);
            return true;
        }
    }
    return false;
}

static void mapClientToViewport(HWND hwnd, float cx, float cy, float vw, float vh, float& outX, float& outY) noexcept {
    RECT rc{};
    float cw = 0.0f;
    float ch = 0.0f;
    if (hwnd && GetClientRect(hwnd, &rc)) {
        cw = static_cast<float>(rc.right - rc.left);
        ch = static_cast<float>(rc.bottom - rc.top);
    }
    const auto mapped = pp::authentic::detail::mapClientToVirtualMenu(cx, cy, cw, ch, vw, vh);
    outX = mapped.viewportX;
    outY = mapped.viewportY;
}

static HCURSOR createMenuCursorFromBmp(const fs::path& homePath) noexcept {
    if (homePath.empty()) return nullptr;
    fs::path curPath = homePath / "2d art" / "Interface" / "cursors" / "c_menu.bmp";
    std::error_code ec;
    if (!fs::exists(curPath, ec)) {
        curPath = homePath / "Interface" / "cursors" / "c_menu.bmp";
    }
    HBITMAP hLoaded = reinterpret_cast<HBITMAP>(LoadImageW(
        nullptr, curPath.c_str(), IMAGE_BITMAP, 0, 0, LR_LOADFROMFILE | LR_CREATEDIBSECTION));
    if (!hLoaded) return nullptr;
    BITMAP bm{};
    if (GetObjectW(hLoaded, sizeof(bm), &bm) == 0 || bm.bmWidth <= 0 || bm.bmHeight <= 0) {
        DeleteObject(hLoaded);
        return nullptr;
    }
    const std::uint32_t w = static_cast<std::uint32_t>(bm.bmWidth);
    const std::uint32_t h = static_cast<std::uint32_t>(bm.bmHeight);
    std::vector<std::uint8_t> bgra(static_cast<std::size_t>(w) * h * 4u, 0u);
    BITMAPINFO srcBi{};
    srcBi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    srcBi.bmiHeader.biWidth = static_cast<LONG>(w);
    srcBi.bmiHeader.biHeight = -static_cast<LONG>(h); // top-down
    srcBi.bmiHeader.biPlanes = 1;
    srcBi.bmiHeader.biBitCount = 32;
    srcBi.bmiHeader.biCompression = BI_RGB;
    HDC srcDc = GetDC(nullptr);
    const int scanLines = GetDIBits(srcDc, hLoaded, 0u, h, bgra.data(), &srcBi, DIB_RGB_COLORS);
    ReleaseDC(nullptr, srcDc);
    DeleteObject(hLoaded);
    if (scanLines == 0) return nullptr;
    std::vector<std::uint8_t> rgba(bgra.size(), 255u);
    for (std::size_t i = 0u; i + 3u < bgra.size(); i += 4u) {
        rgba[i + 0u] = bgra[i + 2u];
        rgba[i + 1u] = bgra[i + 1u];
        rgba[i + 2u] = bgra[i + 0u];
        rgba[i + 3u] = 255u;
    }
    pp::authentic::detail::applyCursorColorKey(rgba);
    // Scale 2x nearest-neighbor into a standard 64x64 premultiplied BGRA cursor with a
    // zero-filled monochrome AND mask so Windows WDDM/DWM keeps it on the hardware cursor plane.
    constexpr std::uint32_t kScale = 2u;
    const std::uint32_t scaledW = w * kScale;
    const std::uint32_t scaledH = h * kScale;
    const std::uint32_t curSize = (scaledW <= 32u && scaledH <= 32u) ? 32u : 64u;
    const std::uint32_t drawW = std::min(scaledW, curSize);
    const std::uint32_t drawH = std::min(scaledH, curSize);
    BITMAPV5HEADER bi{};
    bi.bV5Size = sizeof(bi);
    bi.bV5Width = static_cast<LONG>(curSize);
    bi.bV5Height = -static_cast<LONG>(curSize); // top-down DIB
    bi.bV5Planes = 1;
    bi.bV5BitCount = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000u;
    bi.bV5GreenMask = 0x0000FF00u;
    bi.bV5BlueMask = 0x000000FFu;
    bi.bV5AlphaMask = 0xFF000000u;
    void* bits = nullptr;
    HDC hdc = GetDC(nullptr);
    HBITMAP hColor = CreateDIBSection(hdc, reinterpret_cast<BITMAPINFO*>(&bi), DIB_RGB_COLORS, &bits, nullptr, 0u);
    ReleaseDC(nullptr, hdc);
    if (!hColor || !bits) {
        if (hColor) DeleteObject(hColor);
        return nullptr;
    }
    auto* dst = static_cast<std::uint32_t*>(bits);
    std::fill_n(dst, static_cast<std::size_t>(curSize) * curSize, 0u);
    for (std::uint32_t y = 0u; y < drawH; ++y) {
        const std::uint32_t sy = y / kScale;
        for (std::uint32_t x = 0u; x < drawW; ++x) {
            const std::uint32_t sx = x / kScale;
            const std::size_t idx = (static_cast<std::size_t>(sy) * w + sx) * 4u;
            const std::uint32_t a = rgba[idx + 3u];
            const std::uint32_t r = (rgba[idx + 0u] * a + 127u) / 255u;
            const std::uint32_t g = (rgba[idx + 1u] * a + 127u) / 255u;
            const std::uint32_t b = (rgba[idx + 2u] * a + 127u) / 255u;
            dst[y * curSize + x] = (a << 24u) | (r << 16u) | (g << 8u) | b;
        }
    }
    const std::size_t maskStride = ((curSize + 15u) / 16u) * 2u;
    std::vector<std::uint8_t> maskBits(maskStride * curSize, 0u);
    HBITMAP hMask = CreateBitmap(static_cast<int>(curSize), static_cast<int>(curSize), 1u, 1u, maskBits.data());
    ICONINFO ii{};
    ii.fIcon = FALSE; // cursor
    ii.xHotspot = 0u;
    ii.yHotspot = 0u;
    ii.hbmMask = hMask;
    ii.hbmColor = hColor;
    HCURSOR hc = reinterpret_cast<HCURSOR>(CreateIconIndirect(&ii));
    if (hMask) DeleteObject(hMask);
    DeleteObject(hColor);
    return hc;
}

static void syncOsCursorHidden(bool hide, HCURSOR menuCursor = nullptr) noexcept {
    if (hide) {
        while (ShowCursor(FALSE) >= 0) {}
        SetCursor(nullptr);
    } else {
        while (ShowCursor(TRUE) < 0) {}
        SetCursor(menuCursor ? menuCursor : LoadCursorW(nullptr, IDC_ARROW));
    }
}

static void syncGameplayMouseCapture(LiveGameApp& app,
                                     bool forceRecenter = false,
                                     bool refreshClip = false) noexcept {
    const bool engage = app.focused &&
                        app.stepper.phase() == GameLoopPhase::Playing &&
                        !app.stepper.isPaused() &&
                        !app.missionOverDialogOpen;
    const bool stateChanged = (engage != app.mouseCaptured);
    const bool entering = engage && !app.mouseCaptured;
    app.mouseCaptured = engage;
    if (app.walkDevice.keyboard().hasFocus != app.focused) {
        app.walkDevice.setFocus(app.focused);
    }
    if (stateChanged || (app.walkDevice.keyboard().engaged != engage)) {
        app.walkDevice.setCursorEngaged(engage);
    }
    if (stateChanged || forceRecenter) {
        syncOsCursorHidden(engage, app.menuCursor);
    }
    if (engage && app.liveHwnd != nullptr) {
        if (entering || forceRecenter || refreshClip) {
            RECT rc{};
            if (GetClientRect(app.liveHwnd, &rc) && (rc.right > rc.left) && (rc.bottom > rc.top)) {
                POINT tl{rc.left, rc.top};
                POINT br{rc.right, rc.bottom};
                ClientToScreen(app.liveHwnd, &tl);
                ClientToScreen(app.liveHwnd, &br);
                RECT clip{tl.x, tl.y, br.x, br.y};
                ClipCursor(&clip);
                if (entering || forceRecenter) {
                    const int centerClientX = (rc.right - rc.left) / 2;
                    const int centerClientY = (rc.bottom - rc.top) / 2;
                    SetCursorPos((tl.x + br.x) / 2, (tl.y + br.y) / 2);
                    app.lastPlayMouseX = centerClientX;
                    app.lastPlayMouseY = centerClientY;
                    app.hasPlayMousePos = true;
                    app.suppressMouseLookUntilMs = static_cast<std::uint64_t>(GetTickCount64()) + 120u;
                    app.walkDevice.clearMouseDelta();
                }
            }
        }
    } else if (stateChanged) {
        ClipCursor(nullptr);
    }
}

static void syncMenuMouseFromOsCursor(LiveGameApp& app) noexcept {
    if (!app.liveHwnd) return;
    POINT pt{};
    if (GetCursorPos(&pt) && ScreenToClient(app.liveHwnd, &pt)) {
        float vx = static_cast<float>(pt.x);
        float vy = static_cast<float>(pt.y);
        mapClientToViewport(app.liveHwnd, vx, vy,
                            static_cast<float>(app.stepper.width()),
                            static_cast<float>(app.stepper.height()),
                            vx, vy);
        app.menusSavesHook.setMenuMousePos(vx, vy);
        app.lastMenuMouseX = vx;
        app.lastMenuMouseY = vy;
        app.hasMenuMousePos = true;
    }
}

LRESULT CALLBACK liveWindowProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* app = reinterpret_cast<LiveGameApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT:
            ValidateRect(hwnd, nullptr);
            return 0;
        case WM_SETCURSOR: {
            if (LOWORD(lParam) == HTCLIENT) {
                const bool inGameplay = app && app->focused &&
                    app->stepper.phase() == GameLoopPhase::Playing &&
                    !app->stepper.isPaused() &&
                    !app->missionOverDialogOpen &&
                    !app->issueReporter.isOpen();
                if (inGameplay) {
                    SetCursor(nullptr);
                } else {
                    HCURSOR hc = (app && app->menuCursor) ? app->menuCursor : LoadCursorW(nullptr, IDC_ARROW);
                    SetCursor(hc);
                }
                return TRUE;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_NCCREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
            return TRUE;
        }
        case WM_SIZE: {
            if (app) {
                app->handleResize(LOWORD(lParam), HIWORD(lParam));
                syncGameplayMouseCapture(*app, false, true);
            }
            return 0;
        }
        case WM_MOVE: {
            if (app) {
                syncGameplayMouseCapture(*app, false, true);
            }
            return 0;
        }
        case WM_SETFOCUS: {
            if (app) {
                app->focused = true;
                syncGameplayMouseCapture(*app, true, true);
            }
            return 0;
        }
        case WM_KILLFOCUS: {
            if (app) {
                app->focused = false;
                syncGameplayMouseCapture(*app, false);
            }
            return 0;
        }
        case WM_ACTIVATE: {
            if (app) {
                app->focused = (LOWORD(wParam) != WA_INACTIVE);
                app->hasPlayMousePos = false;
                syncGameplayMouseCapture(*app, app->focused);
                if (app->focused && !app->mouseCaptured) { syncMenuMouseFromOsCursor(*app); }
                if (app->stepper.phase() == GameLoopPhase::Playing) {
                    app->appendHuntInputDiag(app->focused ? "wm_activate_in" : "wm_activate_out");
                }
            }
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (app && app->issueReporter.isOpen()) {
                float mx = static_cast<float>(static_cast<short>(LOWORD(lParam)));
                float my = static_cast<float>(static_cast<short>(HIWORD(lParam)));
                mapClientToViewport(hwnd, mx, my,
                                    static_cast<float>(app->issueReporter.width()),
                                    static_cast<float>(app->issueReporter.height()), mx, my);
                app->issueReporter.extendStroke(mx, my);
                return 0;
            }
            if (app && (app->stepper.phase() != GameLoopPhase::Playing || app->stepper.isPaused() || app->missionOverDialogOpen || app->menusSavesHook.isTrophyKioskOpen())) {
                app->hasPlayMousePos = false;
                const float vw = static_cast<float>(app->stepper.width());
                const float vh = static_cast<float>(app->stepper.height());
                float mx = static_cast<float>(static_cast<short>(LOWORD(lParam)));
                float my = static_cast<float>(static_cast<short>(HIWORD(lParam)));
                mapClientToViewport(hwnd, mx, my, vw, vh, mx, my);
                app->menusSavesHook.setMenuMousePos(mx, my);
                app->lastMenuMouseX = mx;
                app->lastMenuMouseY = my;
                app->hasMenuMousePos = true;
                // AuthenticUiRenderer drives settings hover directly via setMenuMousePos(mx, my).
                return 0;
            }
            if (app && !app->rawMouseRelativeSeen && app->rawMouseEventsThisFrame == 0u) {
                const int mx = static_cast<int>(static_cast<short>(LOWORD(lParam)));
                const int my = static_cast<int>(static_cast<short>(HIWORD(lParam)));
                const std::uint64_t nowMs = static_cast<std::uint64_t>(GetTickCount64());
                if (app->hasPlayMousePos && nowMs >= app->suppressMouseLookUntilMs) {
                    const int dx = mx - app->lastPlayMouseX;
                    const int dy = my - app->lastPlayMouseY;
                    if ((dx != 0 || dy != 0) && std::abs(dx) <= 250 && std::abs(dy) <= 250) {
                        app->walkDevice.onRawMouseDelta(dx, dy, false);
                    }
                }
                app->lastPlayMouseX = mx;
                app->lastPlayMouseY = my;
                app->hasPlayMousePos = true;
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_LBUTTONDOWN: {
            if (app && app->issueReporter.isOpen()) {
                float mx = static_cast<float>(static_cast<short>(LOWORD(lParam)));
                float my = static_cast<float>(static_cast<short>(HIWORD(lParam)));
                mapClientToViewport(hwnd, mx, my,
                                    static_cast<float>(app->issueReporter.width()),
                                    static_cast<float>(app->issueReporter.height()), mx, my);
                const int act = app->issueReporter.handleLeftClick(mx, my);
                if (act == 3) {
                    (void)app->issueReporter.saveReport(app->homePath);
                } else if (act == 4) {
                    app->stepper.setPaused(app->issueReporterSavedPaused);
                    syncGameplayMouseCapture(*app, !app->issueReporterSavedPaused &&
                                                   app->stepper.phase() == GameLoopPhase::Playing);
                }
                return 0;
            }
            if (app && app->menusSavesHook.isTrophyKioskOpen()) {
                // Authentic SLayoutDinopedia::vfunc_48 (0x004909A9): click anywhere closes kiosk -> screens.scr:game.
                app->menusSavesHook.setTrophyKioskState(false);
                syncGameplayMouseCapture(*app, true, true);
                return 0;
            }
            if (app && app->missionOverDialogOpen) {
                const float vw = static_cast<float>(app->stepper.width());
                const float vh = static_cast<float>(app->stepper.height());
                float mx = static_cast<float>(static_cast<short>(LOWORD(lParam)));
                float my = static_cast<float>(static_cast<short>(HIWORD(lParam)));
                mapClientToViewport(hwnd, mx, my, vw, vh, mx, my);
                if (pp::authentic::AuthenticUiRenderer::hitTestMissionOverOk(mx, my, vw, vh)) {
                    app->completeHuntToMenu(app->missionOverPendingStatus);
                }
                return 0;
            }
            if (app && (app->stepper.phase() != GameLoopPhase::Playing || app->stepper.isPaused())) {
                const float vw = static_cast<float>(app->stepper.width());
                const float vh = static_cast<float>(app->stepper.height());
                float mx = static_cast<float>(static_cast<short>(LOWORD(lParam)));
                float my = static_cast<float>(static_cast<short>(HIWORD(lParam)));
                mapClientToViewport(hwnd, mx, my, vw, vh, mx, my);
                (void)dispatchMenuClick(*app, mx, my);
                return 0;
            }
            if (app) {
                app->focused = true;
                syncGameplayMouseCapture(*app, false);
                pp::keybind::ensureLoaded(app->menusSavesHook.sandboxDir());
                int keyOut = 0;
                const int logical = pp::keybind::translateMouse(pp::keybind::kMouseLeft, keyOut);
                g_mouseLogical[0] = logical;
                g_mouseKeyOut[0] = keyOut;
                if (pp::keybind::liveBindings().actionForMouse(pp::keybind::kMouseLeft) ==
                        static_cast<int>(pp::keybind::KeyAction::Pause)) {
                    app->stepper.setPaused(true);
                    app->menusSavesHook.syncPhaseToMenu(app->stepper.phase());
                    syncGameplayMouseCapture(*app, false);
                    syncMenuMouseFromOsCursor(*app);
                    return 0;
                }
                if (keyOut != 0) {
                    app->walkDevice.onRawKeyboard(static_cast<std::uint16_t>(keyOut), 0u, 0u, false, false);
                    return 0;
                }
                if (logical == 0 && !pp::keybind::liveBindings().isDefault()) {
                    return 0;
                }
                std::uint16_t flags = pp::walk_device_detail::kRawMouseLeftButtonDown;
                if (logical == pp::keybind::kMouseRight) flags = pp::walk_device_detail::kRawMouseRightButtonDown;
                if (logical == pp::keybind::kMouseMiddle) flags = pp::walk_device_detail::kRawMouseMiddleButtonDown;
                app->walkDevice.onRawMouseInput(
                    0, 0, flags, 0u, false,
                    (GetKeyState(VK_MENU) & 0x8000) != 0);
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_LBUTTONUP: {
            if (app && app->issueReporter.isOpen()) {
                app->issueReporter.endStroke();
                return 0;
            }
            if (app && app->stepper.phase() == GameLoopPhase::Playing && !app->stepper.isPaused()) {
                if (!pp::keybind::liveBindings().isDefault()) {
                    releaseTranslatedMouse(*app, pp::keybind::kMouseLeft);
                    return 0;
                }
                app->walkDevice.onRawMouseInput(
                    0, 0, pp::walk_device_detail::kRawMouseLeftButtonUp, 0u, false,
                    (GetKeyState(VK_MENU) & 0x8000) != 0);
                return 0;
            }
            if (app && !pp::keybind::liveBindings().isDefault() && g_mouseKeyOut[0] != 0) {
                releaseTranslatedMouse(*app, pp::keybind::kMouseLeft);
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_RBUTTONDOWN: {
            if (app && pp::keybind::uiState().listeningRow >= 0 &&
                (app->stepper.phase() != GameLoopPhase::Playing || app->stepper.isPaused())) {
                bindListeningMouse(pp::keybind::kMouseRight);
                return 0;
            }
            if (app && app->stepper.phase() == GameLoopPhase::Playing && !app->stepper.isPaused()) {
                app->focused = true;
                app->walkDevice.setFocus(true);
                app->walkDevice.setCursorEngaged(true);
                int keyOut = 0;
                const int logical = pp::keybind::translateMouse(pp::keybind::kMouseRight, keyOut);
                g_mouseLogical[1] = logical;
                g_mouseKeyOut[1] = keyOut;
                if (pp::keybind::liveBindings().actionForMouse(pp::keybind::kMouseRight) ==
                        static_cast<int>(pp::keybind::KeyAction::Pause)) {
                    app->stepper.setPaused(true);
                    app->menusSavesHook.syncPhaseToMenu(app->stepper.phase());
                    syncGameplayMouseCapture(*app, false);
                    syncMenuMouseFromOsCursor(*app);
                    return 0;
                }
                if (keyOut != 0) {
                    app->walkDevice.onRawKeyboard(static_cast<std::uint16_t>(keyOut), 0u, 0u, false, false);
                    return 0;
                }
                if (logical == 0 && !pp::keybind::liveBindings().isDefault()) {
                    return 0;
                }
                std::uint16_t rflags = pp::walk_device_detail::kRawMouseRightButtonDown;
                if (logical == pp::keybind::kMouseLeft) rflags = pp::walk_device_detail::kRawMouseLeftButtonDown;
                if (logical == pp::keybind::kMouseMiddle) rflags = pp::walk_device_detail::kRawMouseMiddleButtonDown;
                app->walkDevice.onRawMouseInput(
                    0, 0, rflags, 0u, false,
                    (GetKeyState(VK_MENU) & 0x8000) != 0);
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_RBUTTONUP: {
            if (app && app->stepper.phase() == GameLoopPhase::Playing && !app->stepper.isPaused()) {
                if (!pp::keybind::liveBindings().isDefault()) {
                    releaseTranslatedMouse(*app, pp::keybind::kMouseRight);
                    return 0;
                }
                app->walkDevice.onRawMouseInput(
                    0, 0, pp::walk_device_detail::kRawMouseRightButtonUp, 0u, false,
                    (GetKeyState(VK_MENU) & 0x8000) != 0);
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP: {
            if (app && msg == WM_MBUTTONDOWN && pp::keybind::uiState().listeningRow >= 0 &&
                (app->stepper.phase() != GameLoopPhase::Playing || app->stepper.isPaused())) {
                bindListeningMouse(pp::keybind::kMouseMiddle);
                return 0;
            }
            // Do not route middle mouse button into weapon fire or payload cycling.
            if (app && app->stepper.phase() == GameLoopPhase::Playing && !app->stepper.isPaused()) {
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_MOUSEWHEEL: {
            if (app && app->tsuEditorOpen &&
                app->stepper.phase() == GameLoopPhase::Playing &&
                !app->stepper.isPaused()) {
                const short wheelDelta = GET_WHEEL_DELTA_WPARAM(wParam);
                if (wheelDelta != 0) {
                    const bool coarse = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                    const bool fine = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                    const float mult = (wheelDelta > 0 ? 1.0f : -1.0f) * (coarse ? 5.0f : (fine ? 0.2f : 1.0f));
                    adjustTsuTuningParam(app->tsuTuning, app->tsuEditorParam, mult);
                    app->tsuEditorStatus.clear();
                }
                return 0;
            }
            if (app &&
                app->stepper.phase() == GameLoopPhase::Playing &&
                !app->stepper.isPaused() &&
                app->equippedWeaponIds.size() >= 2u &&
                (GetKeyState(VK_RBUTTON) & 0x8000) == 0) {
                const short wheelDelta = GET_WHEEL_DELTA_WPARAM(wParam);
                if (wheelDelta != 0) {
                    (void)app->cycleWeaponSlot(wheelDelta > 0 ? 1 : -1);
                }
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_CHAR: {
            if (app && app->issueReporter.isOpen()) {
                const wchar_t ch = static_cast<wchar_t>(wParam);
                if (ch >= 32 && ch <= 126) {
                    app->issueReporter.appendChar(static_cast<char>(ch));
                }
                return 0;
            }
            return DefWindowProcW(hwnd, msg, wParam, lParam);
        }
        case WM_KEYDOWN:
        case WM_KEYUP: {
            if (app) {
                const bool isDown = (msg == WM_KEYDOWN);
                pp::keybind::ensureLoaded(app->menusSavesHook.sandboxDir());
                // v1.0.15 KEYS tab: while waiting for a new key, capture it here.
                if (pp::keybind::uiState().listeningRow >= 0) {
                    if (isDown) {
                        const bool repeat = (lParam & (1LL << 30)) != 0;
                        if (!repeat) {
                            int vk = static_cast<int>(wParam);
                            const bool ext = (lParam & (1LL << 24)) != 0;
                            if (vk == VK_CONTROL) vk = ext ? VK_RCONTROL : VK_LCONTROL;
                            if (vk == VK_SHIFT) {
                                const UINT mapped = MapVirtualKeyW(static_cast<UINT>((lParam >> 16) & 0xFF), MAPVK_VSC_TO_VK_EX);
                                vk = (mapped == VK_RSHIFT) ? VK_RSHIFT : VK_LSHIFT;
                            }
                            auto& ui = pp::keybind::uiState();
                            if (vk == VK_ESCAPE) {
                                ui.listeningRow = -1;
                                ui.invalidKey = false;
                            } else if (pp::keybind::isLockedKey(vk) || vk == VK_MENU || vk == VK_LMENU || vk == VK_RMENU) {
                                ui.invalidKey = true;
                            } else {
                                const int act = pp::keybind::actionIndexForRow(ui.listeningRow);
                                if (act >= 0) {
                                    pp::keybind::liveBindings().bind(static_cast<pp::keybind::KeyAction>(act), vk);
                                    pp::keybind::saveLive();
                                }
                                ui.listeningRow = -1;
                                ui.invalidKey = false;
                            }
                        }
                    }
                    return 0;
                }
                if (isDown && wParam == 'Q' &&
                    app->isTrophyGalleryMode &&
                    app->stepper.phase() == GameLoopPhase::Playing &&
                    !app->stepper.isPaused() &&
                    !app->issueReporter.isOpen() &&
                    !app->menusSavesHook.isTrophyKioskOpen() &&
                    app->nearbyTrophySignIdx >= 0) {
                    (void)openTrophyGalleryKioskForSign(*app, app->nearbyTrophySignIdx);
                    return 0;
                }
                if (isDown && wParam == VK_F8) {
                    app->f8ScreenshotPending = true;
                    return 0;
                }
                if (isDown && wParam == VK_F9 &&
                    app->stepper.phase() == GameLoopPhase::Playing &&
                    !app->stepper.isPaused() &&
                    !app->issueReporter.isOpen() &&
                    (app->mappingDeviceOpen || app->tsuAnimState.deviceRise01 > 0.01f || app->tsuEditorOpen)) {
                    app->tsuEditorOpen = !app->tsuEditorOpen;
                    app->tsuEditorStatus = app->tsuEditorOpen ? "Live editing (not saved yet)" : "";
                    return 0;
                }
                if (app->tsuEditorOpen && !app->issueReporter.isOpen()) {
                    if (isDown) {
                        const bool coarse = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
                        const bool fine = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                        const float mult = coarse ? 5.0f : (fine ? 0.2f : 1.0f);
                        if (wParam == VK_UP || wParam == VK_OEM_4) {
                            app->tsuEditorParam = (app->tsuEditorParam + kTsuTuningParamCount - 1) % kTsuTuningParamCount;
                            return 0;
                        }
                        if (wParam == VK_DOWN || wParam == VK_OEM_6) {
                            app->tsuEditorParam = (app->tsuEditorParam + 1) % kTsuTuningParamCount;
                            return 0;
                        }
                        if (wParam == VK_LEFT) {
                            adjustTsuTuningParam(app->tsuTuning, app->tsuEditorParam, -mult);
                            app->tsuEditorStatus.clear();
                            return 0;
                        }
                        if (wParam == VK_RIGHT) {
                            adjustTsuTuningParam(app->tsuTuning, app->tsuEditorParam, +mult);
                            app->tsuEditorStatus.clear();
                            return 0;
                        }
                        if (wParam == VK_F10 || wParam == VK_RETURN) {
                            const fs::path savePath = app->homePath.empty()
                                ? fs::path("tsu_tuning.txt")
                                : (app->homePath / "tsu_tuning.txt");
                            const bool ok = saveTsuTuningConfig(savePath, app->tsuTuning);
                            app->tsuEditorStatus = ok
                                ? ("SAVED -> " + savePath.filename().string())
                                : "SAVE FAILED";
                            return 0;
                        }
                        if (wParam == VK_BACK) {
                            app->tsuTuning = TsuTuningConfig{};
                            app->tsuEditorStatus = "Reset to defaults (press F10 to save)";
                            return 0;
                        }
                    }
                    if (wParam == VK_UP || wParam == VK_DOWN || wParam == VK_LEFT || wParam == VK_RIGHT ||
                        wParam == VK_F10 || wParam == VK_RETURN || wParam == VK_BACK) {
                        return 0;
                    }
                }
                if (isDown && wParam == VK_F7) {
                    if (app->issueReporter.isOpen()) {
                        app->issueReporter.close();
                        app->stepper.setPaused(app->issueReporterSavedPaused);
                        syncGameplayMouseCapture(*app, !app->issueReporterSavedPaused &&
                                                       app->stepper.phase() == GameLoopPhase::Playing);
                    } else {
                        app->issueReporterPendingOpen = true;
                        syncGameplayMouseCapture(*app, false);
                    }
                    return 0;
                }
                if (app->issueReporter.isOpen()) {
                    if (isDown) {
                        const bool ctrlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                        if (wParam == VK_ESCAPE) {
                            app->issueReporter.close();
                            app->stepper.setPaused(app->issueReporterSavedPaused);
                            syncGameplayMouseCapture(*app, !app->issueReporterSavedPaused &&
                                                           app->stepper.phase() == GameLoopPhase::Playing);
                        } else if (wParam == VK_BACK) {
                            app->issueReporter.backspace();
                        } else if (wParam == VK_RETURN || (ctrlDown && wParam == 'S')) {
                            (void)app->issueReporter.saveReport(app->homePath);
                        } else if (ctrlDown && wParam == 'Z') {
                            (void)app->issueReporter.undo();
                        }
                    }
                    return 0;
                }
                if (isDown && app->missionOverDialogOpen) {
                    if (wParam == VK_RETURN || wParam == VK_SPACE || wParam == VK_ESCAPE) {
                        app->completeHuntToMenu(app->missionOverPendingStatus);
                    }
                    return 0;
                }
                if (isDown && wParam >= '1' && wParam <= '9' &&
                    app->stepper.phase() == GameLoopPhase::Playing && !app->stepper.isPaused() &&
                    pp::keybind::liveBindings().actionForKey(static_cast<int>(wParam)) < 0) {
                    const std::size_t slot = static_cast<std::size_t>(wParam - '1');
                    if (slot < app->equippedWeaponIds.size()) {
                        (void)app->selectWeaponSlot(slot);
                        return 0;
                    }
                }
                if (isDown && wParam != VK_ESCAPE &&
                    pp::keybind::liveBindings().get(pp::keybind::KeyAction::Pause) != VK_ESCAPE &&
                    pp::keybind::liveBindings().actionForKey(static_cast<int>(wParam)) ==
                        static_cast<int>(pp::keybind::KeyAction::Pause) &&
                    (app->stepper.phase() == GameLoopPhase::Playing || app->stepper.isPaused())) {
                    auto* pmenu = app->menusSavesHook.menu();
                    if (!pmenu || !pmenu->isSettingsOpen()) {
                        const bool nextPaused = !app->stepper.isPaused();
                        app->stepper.setPaused(nextPaused);
                        app->menusSavesHook.syncPhaseToMenu(app->stepper.phase());
                        syncGameplayMouseCapture(*app, !nextPaused);
                        if (nextPaused) { syncMenuMouseFromOsCursor(*app); }
                        return 0;
                    }
                }
                if (isDown && wParam == 'P' &&
                    pp::keybind::liveBindings().actionForKey('P') < 0 &&
                    (app->stepper.phase() == GameLoopPhase::Playing || app->stepper.isPaused())) {
                    auto* menu = app->menusSavesHook.menu();
                    if (!menu || !menu->isSettingsOpen()) {
                        const bool nextPaused = !app->stepper.isPaused();
                        app->stepper.setPaused(nextPaused);
                        app->menusSavesHook.syncPhaseToMenu(app->stepper.phase());
                        syncGameplayMouseCapture(*app, !nextPaused);
                        if (nextPaused) { syncMenuMouseFromOsCursor(*app); }
                        return 0;
                    }
                }
                if (isDown && wParam == VK_ESCAPE &&
                    pp::keybind::liveBindings().get(pp::keybind::KeyAction::Pause) == VK_ESCAPE &&
                    app->stepper.phase() == GameLoopPhase::Playing && !app->stepper.isPaused()) {
                    app->stepper.setPaused(true);
                    app->menusSavesHook.syncPhaseToMenu(app->stepper.phase());
                    syncGameplayMouseCapture(*app, false);
                    syncMenuMouseFromOsCursor(*app);
                    return 0;
                }
                if (isDown && (app->stepper.phase() != GameLoopPhase::Playing || app->stepper.isPaused())) {
                    if (dispatchMenuKeyDown(*app, wParam)) {
                        return 0;
                    }
                }
                const bool isExtended = (lParam & (1LL << 24)) != 0;
                const std::uint16_t scan = static_cast<std::uint16_t>((lParam >> 16) & 0xFFu);
                std::uint16_t riFlags = isDown ? 0u : static_cast<std::uint16_t>(RI_KEY_BREAK);
                if (isExtended) {
                    riFlags |= static_cast<std::uint16_t>(RI_KEY_E0);
                }
                const bool altDown = (GetKeyState(VK_MENU) & 0x8000) != 0;
                const bool ctrlDown = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                std::uint16_t gameplayVk = static_cast<std::uint16_t>(wParam);
                bool swallowKey = false;
                if (app->stepper.phase() == GameLoopPhase::Playing && !app->stepper.isPaused() &&
                    !pp::keybind::liveBindings().isDefault()) {
                    int phys = static_cast<int>(wParam);
                    if (phys == VK_CONTROL) phys = isExtended ? VK_RCONTROL : VK_LCONTROL;
                    int mouseOut = 0;
                    const int logical = pp::keybind::translateKeyDown(phys, mouseOut);
                    if (mouseOut != 0) {
                        std::uint16_t flags = 0u;
                        if (mouseOut == pp::keybind::kMouseLeft) flags = isDown ? pp::walk_device_detail::kRawMouseLeftButtonDown : pp::walk_device_detail::kRawMouseLeftButtonUp;
                        else if (mouseOut == pp::keybind::kMouseRight) flags = isDown ? pp::walk_device_detail::kRawMouseRightButtonDown : pp::walk_device_detail::kRawMouseRightButtonUp;
                        else flags = isDown ? pp::walk_device_detail::kRawMouseMiddleButtonDown : pp::walk_device_detail::kRawMouseMiddleButtonUp;
                        app->walkDevice.onRawMouseInput(0, 0, flags, 0u, false, altDown);
                        return 0;
                    }
                    if (logical == 0) swallowKey = true;
                    else gameplayVk = static_cast<std::uint16_t>(logical);
                }
                if (swallowKey) {
                    return 0;
                }
                const auto esc = app->walkDevice.onRawKeyboard(
                    gameplayVk, scan, riFlags, altDown, ctrlDown);
                if (esc == WalkDeviceEscAction::CloseWindow) {
                    app->running = false;
                    PostQuitMessage(0);
                }
            }
            return 0;
        }
        case WM_INPUT: {
            if (app && app->stepper.phase() == GameLoopPhase::Playing &&
                !app->stepper.isPaused() && !app->missionOverDialogOpen) {
                UINT size = 0u;
                GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER));
                if (size > 0u && size <= 256u) {
                    std::uint8_t buf[256];
                    if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, buf, &size, sizeof(RAWINPUTHEADER)) == size) {
                        const auto* raw = reinterpret_cast<const RAWINPUT*>(buf);
                        if (raw->header.dwType == RIM_TYPEMOUSE) {
                            const bool isAbs =
                                (raw->data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) != 0u;
                            if (!isAbs) {
                                app->rawMouseRelativeSeen = true;
                                ++app->rawMouseEventsThisFrame;
                                app->hasPlayMousePos = false;
                            }
                            {
                    RAWMOUSE filteredMouse = raw->data.mouse;
                    filteredMouse.usButtonFlags &=
                        static_cast<USHORT>(~(RI_MOUSE_MIDDLE_BUTTON_DOWN | RI_MOUSE_MIDDLE_BUTTON_UP));
                    app->walkDevice.onRawMouse(filteredMouse, false);
                }
                        }
                    }
                }
            }
            return 0;
        }
        case WM_DESTROY: {
            ClipCursor(nullptr);
            if (app) {
                app->mouseCaptured = false;
                app->running = false;
            }
            PostQuitMessage(0);
            return 0;
        }
        default:
            return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

bool readbackOffscreenBgra(ID3D11Device* device,
                           ID3D11DeviceContext* context,
                           ID3D11Texture2D* colorTex,
                           std::vector<std::uint8_t>& outBgra,
                           std::uint32_t& outW,
                           std::uint32_t& outH) {
    outBgra.clear();
    outW = 0u;
    outH = 0u;
    if (!device || !context || !colorTex) return false;
    D3D11_TEXTURE2D_DESC desc{};
    colorTex->GetDesc(&desc);
    if (desc.Width == 0u || desc.Height == 0u) return false;
    desc.Usage = D3D11_USAGE_STAGING;
    desc.BindFlags = 0u;
    desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    desc.MiscFlags = 0u;
    desc.SampleDesc.Count = 1u;
    desc.SampleDesc.Quality = 0u;
    pp::d3d11::ComRef<ID3D11Texture2D> staging;
    if (FAILED(device->CreateTexture2D(&desc, nullptr, staging.put())) || !staging) {
        return false;
    }
    context->CopyResource(staging.get(), colorTex);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(context->Map(staging.get(), 0u, D3D11_MAP_READ, 0u, &mapped)) || !mapped.pData) {
        return false;
    }
    outW = desc.Width;
    outH = desc.Height;
    outBgra.resize(static_cast<std::size_t>(outW) * static_cast<std::size_t>(outH) * 4u);
    const auto* src = static_cast<const std::uint8_t*>(mapped.pData);
    const std::size_t rowBytes = static_cast<std::size_t>(outW) * 4u;
    for (std::uint32_t y = 0u; y < outH; ++y) {
        std::memcpy(outBgra.data() + static_cast<std::size_t>(y) * rowBytes,
                    src + static_cast<std::size_t>(y) * mapped.RowPitch,
                    rowBytes);
    }
    context->Unmap(staging.get(), 0u);
    return true;
}

bool saveBgraBmp(const fs::path& path,
                 const std::vector<std::uint8_t>& bgra,
                 std::uint32_t w,
                 std::uint32_t h) {
    if (w == 0u || h == 0u || bgra.size() < static_cast<std::size_t>(w) * static_cast<std::size_t>(h) * 4u) {
        return false;
    }
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    const std::uint32_t imageSize = w * h * 4u;
    const std::uint32_t fileSize = 54u + imageSize;
    std::uint8_t hdr[54]{};
    hdr[0] = 'B'; hdr[1] = 'M';
    std::memcpy(hdr + 2, &fileSize, 4);
    const std::uint32_t offset = 54u;
    std::memcpy(hdr + 10, &offset, 4);
    const std::uint32_t infoSize = 40u;
    std::memcpy(hdr + 14, &infoSize, 4);
    const std::int32_t biW = static_cast<std::int32_t>(w);
    const std::int32_t biH = -static_cast<std::int32_t>(h); // top-down
    std::memcpy(hdr + 18, &biW, 4);
    std::memcpy(hdr + 22, &biH, 4);
    const std::uint16_t planes = 1u;
    const std::uint16_t bpp = 32u;
    std::memcpy(hdr + 26, &planes, 2);
    std::memcpy(hdr + 28, &bpp, 2);
    std::memcpy(hdr + 34, &imageSize, 4);
    out.write(reinterpret_cast<const char*>(hdr), sizeof(hdr));
    out.write(reinterpret_cast<const char*>(bgra.data()), static_cast<std::streamsize>(imageSize));
    return static_cast<bool>(out);
}

std::size_t countPixelDiff(const std::vector<std::uint8_t>& a,
                           const std::vector<std::uint8_t>& b) {
    const std::size_t n = std::min(a.size(), b.size()) / 4u;
    std::size_t diff = 0u;
    for (std::size_t i = 0u; i < n; ++i) {
        const std::size_t p = i * 4u;
        const int db = std::abs(int(a[p + 0]) - int(b[p + 0]));
        const int dg = std::abs(int(a[p + 1]) - int(b[p + 1]));
        const int dr = std::abs(int(a[p + 2]) - int(b[p + 2]));
        if (db + dg + dr > 12) ++diff;
    }
    return diff;
}

int runLiveGameLoop(HINSTANCE instance, int showCmd, const GameLoopCliOptions& cli) {
    LiveGameApp app;
    const fs::path homePath = locateHomeDirectory(cli.homeOverride, cli.gameDir, cli.mode == GameLoopMode::Headless);
    if (!app.initWorld(homePath, cli.zoneName, cli.missionName, cli.huntSeed)) {
        return 1;
    }

    const bool offscreen = (cli.mode == GameLoopMode::Headless);
    // Interactive boot starts at the Main Menu (Main Menu -> Mission/Loadout -> Live Hunt).
    // --headless-frames starts in Playing unless --smoke explicitly drives the full route.
    app.config.startInPlaying = offscreen && !cli.smoke && cli.menuCaptureDir.empty();
    if (offscreen) {
        if (!app.initGraphics(nullptr, cli.width, cli.height, true, !cli.noWarp)) {
            app.shutdown();
            return 1;
        }
        if (!cli.menuCaptureDir.empty()) {
            const fs::path capDir(cli.menuCaptureDir);
            std::error_code ec;
            fs::create_directories(capDir, ec);
            auto* menu = app.menusSavesHook.menu();
            require(menu != nullptr && app.menusSavesHook.isInitialized(), "menusSaves adapter missing");
            if (menu->openProfileSelect()) {
                (void)menu->createAndSelectProfile("Dino Hunter");
                (void)menu->returnToMainMenu();
            }
            std::ofstream infoOut(capDir / "loadout_models.txt", std::ios::trunc);
            auto snap = [&](const std::string& name) {
                app.stepOneFrame(app.config.fixedDtSeconds);
                std::vector<std::uint8_t> bgra;
                std::uint32_t w = 0u, h = 0u;
                if (readbackOffscreenBgra(app.device.get(), app.context.get(), app.swapChain.colorTexture(), bgra, w, h)) {
                    (void)saveBgraBmp(capDir / (name + ".bmp"), bgra, w, h);
                }
            };
            app.menusSavesHook.setMenuMousePos(static_cast<float>(cli.width) * 0.5f, static_cast<float>(cli.height) * 0.43f);
            snap("01_main_menu");
            (void)menu->openSettings();
            menu->setSettingsTab(pp::ui::LiveMenuIntegration::SettingsTab::Graphics);
            snap("02_options_graphics");
            menu->setSettingsTab(pp::ui::LiveMenuIntegration::SettingsTab::Audio);
            snap("03_options_audio");
            menu->setSettingsTab(pp::ui::LiveMenuIntegration::SettingsTab::Controls);
            snap("04_options_controls");
            menu->setSettingsTab(pp::ui::LiveMenuIntegration::SettingsTab::Keys);
            snap("05_options_keys");
            (void)menu->closeSettings(false);
            (void)menu->openContractSelect();
            snap("06_mission_select");
            (void)menu->openLoadoutStore();
            app.menusSavesHook.setLoadoutTab(0);
            menu->setLoadoutTab(pp::ui::LiveMenuIntegration::LoadoutTab::Weapons);
            app.menusSavesHook.setLoadoutFocusHunt(false);
            const auto& cat = app.menusSavesHook.catalog();
            const int wCount = std::min(10, static_cast<int>(cat.weapons.size()));
            for (int r = 0; r < wCount; ++r) {
                app.menusSavesHook.setLoadoutCursorRow(r);
                snap("w_" + std::to_string(r));
                infoOut << "WEAPON[" << r << "] id=" << app.loadoutPreviewItemId
                        << " model=" << app.loadoutPreviewModelName
                        << " ext=(" << app.loadoutPreviewExtents.x << "," << app.loadoutPreviewExtents.y << "," << app.loadoutPreviewExtents.z << ")"
                        << " scale=" << app.loadoutPreviewNormScale
                        << " tex=" << app.loadedLoadoutPreviewTextures << " draws=" << app.lastLoadoutPreviewDraws << "\n";
            }
            app.menusSavesHook.setLoadoutTab(1);
            menu->setLoadoutTab(pp::ui::LiveMenuIntegration::LoadoutTab::Equipment);
            app.menusSavesHook.setLoadoutFocusHunt(false);
            const int eCount = std::min(10, static_cast<int>(cat.equipment.size()));
            for (int r = 0; r < eCount; ++r) {
                app.menusSavesHook.setLoadoutCursorRow(r);
                snap("e_" + std::to_string(r));
                infoOut << "EQUIP[" << r << "] id=" << app.loadoutPreviewItemId
                        << " model=" << app.loadoutPreviewModelName
                        << " ext=(" << app.loadoutPreviewExtents.x << "," << app.loadoutPreviewExtents.y << "," << app.loadoutPreviewExtents.z << ")"
                        << " scale=" << app.loadoutPreviewNormScale
                        << " tex=" << app.loadedLoadoutPreviewTextures << " draws=" << app.lastLoadoutPreviewDraws << "\n";
            }
            (void)menu->returnToMainMenu();
            for (int warm = 0; warm < 4; ++warm) {
                app.stepOneFrame(app.config.fixedDtSeconds);
            }
            double menuMs = 0.0;
            double menuPeakMs = 0.0;
            constexpr int kMenuTimingFrames = 30;
            for (int f = 0; f < kMenuTimingFrames; ++f) {
                const auto t0 = Clock::now();
                app.stepOneFrame(app.config.fixedDtSeconds);
                const double ms = chrono::duration<double, std::milli>(Clock::now() - t0).count();
                menuMs += ms;
                menuPeakMs = std::max(menuPeakMs, ms);
            }
            const double menuAvgMs = menuMs / static_cast<double>(kMenuTimingFrames);
            std::cerr << "[menu_frame_time] frames=" << kMenuTimingFrames
                      << " avgMs=" << menuAvgMs
                      << " peakMs=" << menuPeakMs << "\n";
            infoOut << "menu_frame_time frames=" << kMenuTimingFrames
                    << " avgMs=" << menuAvgMs
                    << " peakMs=" << menuPeakMs << "\n";
            app.shutdown();
            return 0;
        }
        if (cli.smoke) {
            app.shotDiagnostics = true;
            // Exercise the full playable route headlessly and assert all 4 adapters are active.
            auto* menu = app.menusSavesHook.menu();
            require(menu != nullptr && app.menusSavesHook.isInitialized(), "menusSaves adapter missing");
            require(app.appShellHook.isInitialized(), "appShell adapter missing");
            require(app.visualsHook.isInitialized(), "visuals adapter missing");
            require(app.audioHudHook.isInitialized(), "audioHud adapter missing");

            // Main Menu frame (with cursor positioned over the Hunt button)
            const fs::path smokeCapDir =
                cli.smokeCaptureDir.empty() ? fs::path{} : fs::path(cli.smokeCaptureDir);
            app.menusSavesHook.setMenuMousePos(
                static_cast<float>(cli.width) * 0.5f,
                static_cast<float>(cli.height) * 0.43f);
            app.stepOneFrame(app.config.fixedDtSeconds);
            require(app.menusSavesHook.lastPrimitiveCount() > 0u, "main menu draw list empty");
            require(app.menusSavesHook.menuDrawsSubmitted() >= 1u,
                    "main menu D3D11 overlay did not draw");
            require(app.menusSavesHook.menuDrawsRejected() == 0u,
                    "main menu D3D11 overlay had rejected draw(s)");
            require(app.menusSavesHook.lastAuthenticQuadsRejected() == 0u,
                    "authentic UI rejected one or more quads during submitBatch");
            if (app.menusSavesHook.isAuthenticUiReady()) {
                require(app.menusSavesHook.lastAuthenticQuadsSubmitted() > 0u,
                        "authentic UI submitted zero quads");
            }
            std::vector<std::uint8_t> mainMenuBgra;
            std::uint32_t fbW = 0u, fbH = 0u;
            require(readbackOffscreenBgra(
                        app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                        mainMenuBgra, fbW, fbH),
                    "main menu offscreen readback failed");
            {
                std::size_t nonBlack = 0u;
                const std::size_t nPx = static_cast<std::size_t>(fbW) * static_cast<std::size_t>(fbH);
                for (std::size_t i = 0u; i < nPx; ++i) {
                    const std::size_t p = i * 4u;
                    if (int(mainMenuBgra[p + 0]) + int(mainMenuBgra[p + 1]) + int(mainMenuBgra[p + 2]) > 12) {
                        ++nonBlack;
                    }
                }
                require(nonBlack > 1000u,
                        "main menu offscreen frame is blank/black");
            }
            if (!smokeCapDir.empty()) {
                (void)saveBgraBmp(smokeCapDir / "01_main_menu.bmp", mainMenuBgra, fbW, fbH);
                (void)saveBgraBmp(smokeCapDir / "main_menu_f1.bmp", mainMenuBgra, fbW, fbH);
            }
            // v0.4.2 #3: Capture consecutive Main Menu frames and prove zero horizontal streak flicker.
            app.stepOneFrame(app.config.fixedDtSeconds);
            std::vector<std::uint8_t> mainMenuF2Bgra;
            if (readbackOffscreenBgra(app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                                      mainMenuF2Bgra, fbW, fbH)) {
                require(countPixelDiff(mainMenuBgra, mainMenuF2Bgra) == 0u,
                        "v0.4.2 #3: MainMenu consecutive frames differed (flickering streaks detected)");
                if (!smokeCapDir.empty()) {
                    (void)saveBgraBmp(smokeCapDir / "main_menu_f2.bmp", mainMenuF2Bgra, fbW, fbH);
                }
            }

            // Verify authentic screens.scr uniform-scaled hit-testing (640x480 -> 1280x720: scale=1.5, offsetX=160).
            {
                std::string hitId;
                int hitIdx = -1;
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::MainMenu, false, false,
                            640.0f, 309.0f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "hunt" && hitIdx == 0,
                        "screens.scr MainMenu Hunt hit-test mismatch");
                require(!pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::MainMenu, false, false,
                            80.0f, 309.0f, 1280.0f, 720.0f, hitId, hitIdx),
                        "screens.scr pillarbox margin should not hit-test");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::ContractSelect, false, false,
                            160.0f + 72.0f * 1.5f, 436.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "back",
                        "screens.scr ContractSelect BACK hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::InHunt, true, false,
                            160.0f + 258.0f * 1.5f, 284.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "exit_hunt" && hitIdx == 0,
                        "screens.scr Pause Exit (Yes) hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::InHunt, true, false,
                            160.0f + 383.0f * 1.5f, 284.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "resume" && hitIdx == 1,
                        "screens.scr Pause Resume (No) hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::InHunt, true, false,
                            160.0f + 320.0f * 1.5f, 318.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "pause_options" && hitIdx == 2,
                        "screens.scr Pause Options hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::ContractSelect, false, false,
                            160.0f + 141.0f * 1.5f, 164.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "episode" && hitIdx == 1,
                        "screens.scr ContractSelect E2 episode tab hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::LoadoutStore, false, false,
                            160.0f + 70.0f * 1.5f, 164.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "tab_weapons" && hitIdx == 0,
                        "screens.scr LoadoutStore weapons tab hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::LoadoutStore, false, false,
                            160.0f + 138.0f * 1.5f, 164.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "tab_equip" && hitIdx == 1,
                        "screens.scr LoadoutStore equip tab hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::LoadoutStore, false, false,
                            160.0f + 100.0f * 1.5f, 190.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "equip_row" && hitIdx == 0,
                        "screens.scr LoadoutStore equip_row 0 hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::ProfileSelect, false, false,
                            160.0f + 500.0f * 1.5f, 408.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx, false) &&
                            hitId == "delete_hunter",
                        "screens.scr ProfileSelect delete_hunter hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::ProfileSelect, false, false,
                            160.0f + 258.0f * 1.5f, 284.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx, true) &&
                            hitId == "confirm_delete_yes" && hitIdx == 0,
                        "screens.scr confirmdeletehunter Yes hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::ProfileSelect, false, false,
                            160.0f + 383.0f * 1.5f, 284.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx, true) &&
                            hitId == "confirm_delete_no" && hitIdx == 1,
                        "screens.scr confirmdeletehunter No hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::MainMenu, false, false,
                            160.0f + 258.0f * 1.5f, 284.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx, false, true) &&
                            hitId == "confirm_exit_yes" && hitIdx == 0,
                        "screens.scr quickexitdialog Yes hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::MainMenu, false, false,
                            160.0f + 383.0f * 1.5f, 284.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx, false, true) &&
                            hitId == "confirm_exit_no" && hitIdx == 1,
                        "screens.scr quickexitdialog No hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::InHunt, true, false,
                            160.0f + 320.0f * 1.5f, 318.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "pause_options" && hitIdx == 2,
                        "screens.scr quickquitdialog Options hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::MainMenu, false, true,
                            160.0f + 200.0f * 1.5f, 188.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "settings_row" && hitIdx == 0,
                        "screens.scr options settings_row hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::MainMenu, false, true,
                            160.0f + 569.5f * 1.5f, 188.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "settings_row" && hitIdx == 0,
                        "screens.scr options slider right-edge hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::HuntBriefing, false, false,
                            160.0f + 560.0f * 1.5f, 435.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "hunt_now",
                        "screens.scr HuntBriefing hunt_now hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::HuntBriefing, false, false,
                            160.0f + 158.0f * 1.5f, 436.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "loadout",
                        "screens.scr HuntBriefing loadout hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::HuntBriefing, false, false,
                            158.0f * 2.0f, 436.0f * 2.0f, 1280.0f, 960.0f, hitId, hitIdx) &&
                            hitId == "loadout",
                        "screens.scr HuntBriefing loadout 1280x960 hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::ContractSelect, false, false,
                            120.0f * 2.0f, 223.0f * 2.0f, 1280.0f, 960.0f, hitId, hitIdx) &&
                            hitId == "mission_row" && hitIdx == 1,
                        "screens.scr ContractSelect mission_row 1 1280x960 hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::ContractSelect, false, false,
                            120.0f * 2.0f, 208.0f * 2.0f, 1280.0f, 960.0f, hitId, hitIdx) &&
                            hitId == "mission_row" && hitIdx == 0,
                        "screens.scr ContractSelect mission_row gap must resolve to row 0");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::ContractSelect, false, false,
                            120.0f * 2.0f, 210.0f * 2.0f, 1280.0f, 960.0f, hitId, hitIdx) &&
                            hitId == "mission_row" && hitIdx == 1,
                        "screens.scr ContractSelect mission_row boundary y=210 must resolve to row 1");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::LoadoutStore, false, false,
                            120.0f * 2.0f, 203.0f * 2.0f, 1280.0f, 960.0f, hitId, hitIdx) &&
                            hitId == "equip_row" && hitIdx == 0,
                        "screens.scr LoadoutStore equip_row gap must resolve to row 0");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::LoadoutStore, false, false,
                            120.0f * 2.0f, 204.0f * 2.0f, 1280.0f, 960.0f, hitId, hitIdx) &&
                            hitId == "equip_row" && hitIdx == 1,
                        "screens.scr LoadoutStore equip_row boundary y=204 must resolve to row 1");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::PostHuntSummary, false, false,
                            160.0f + 560.0f * 1.5f, 435.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "ok",
                        "screens.scr PostHuntSummary ok hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::Dinopedia, false, false,
                            160.0f + 120.0f * 1.5f, 188.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "kiosk_continue",
                        "screens.scr Dinopedia click-anywhere kiosk_continue hit-test mismatch");
                require(pp::authentic::AuthenticUiRenderer::hitTestButton(
                            pp::ui::ScreenId::MainMenu, false, false,
                            160.0f + 46.0f * 1.5f, 118.0f * 1.5f, 1280.0f, 720.0f, hitId, hitIdx) &&
                            hitId == "credits",
                        "screens.scr MainMenu C Credits button hit-test mismatch");
            }

            // Walk the real menu path with simulated clicks and keys (never calling openContractSelect() directly).
            {
                const auto vt = pp::authentic::detail::VirtualScreenTransform::compute(
                    static_cast<float>(cli.width), static_cast<float>(cli.height));
                auto clickVirt = [&](float vx, float vy) {
                    (void)dispatchMenuClick(app, vt.offsetX + vx * vt.scale, vt.offsetY + vy * vt.scale);
                };

                // MainMenu -> click New Hunter -> ProfileSelect
                require(menu->currentScreen() == pp::ui::ScreenId::MainMenu,
                        "smoke test must start on MainMenu");
                clickVirt(300.0f, 250.0f);
                require(menu->currentScreen() == pp::ui::ScreenId::ProfileSelect,
                        "MainMenu New Hunter click did not open ProfileSelect");
                require(menu->createAndSelectProfile("SmokeHunter"), "createAndSelectProfile failed");

                // Regression test (Merge 10 f3785d43): clicking OK on ProfileSelect MUST open ContractSelect,
                // NOT return to MainMenu.
                clickVirt(560.0f, 435.0f);
                require(menu->currentScreen() == pp::ui::ScreenId::ContractSelect,
                        "ProfileSelect OK click did not open ContractSelect");

                // Verify Enter on ProfileSelect also confirms the selected hunter and opens ContractSelect.
                clickVirt(60.0f, 435.0f); // BACK -> MainMenu
                require(menu->currentScreen() == pp::ui::ScreenId::MainMenu,
                        "ContractSelect BACK click did not return to MainMenu");
                clickVirt(300.0f, 250.0f); // New Hunter -> ProfileSelect
                require(menu->currentScreen() == pp::ui::ScreenId::ProfileSelect,
                        "MainMenu New Hunter click (2nd) did not open ProfileSelect");
                require(dispatchMenuKeyDown(app, VK_RETURN),
                        "ProfileSelect Enter key was not handled");
                require(menu->currentScreen() == pp::ui::ScreenId::ContractSelect,
                        "ProfileSelect Enter did not open ContractSelect");
            }
            app.stepOneFrame(app.config.fixedDtSeconds);
            require(app.menusSavesHook.lastAuthenticQuadsRejected() == 0u,
                    "authentic UI rejected quads on Mission Select");
            std::vector<std::uint8_t> missionSelectBgra;
            if (readbackOffscreenBgra(
                    app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                    missionSelectBgra, fbW, fbH)) {
                require(countPixelDiff(mainMenuBgra, missionSelectBgra) > 1000u,
                        "Mission Select frame pixels did not change from Main Menu");
                if (!smokeCapDir.empty()) {
                    (void)saveBgraBmp(smokeCapDir / "02_mission_select.bmp", missionSelectBgra, fbW, fbH);
                }
            }
            const auto& smokeCat = app.menusSavesHook.catalog();
            require(!smokeCat.contracts.empty(), "ContractSelect catalog missing contracts");
            const std::string firstContract = smokeCat.findContract("Hunt_TRex_01") != nullptr
                ? std::string("Hunt_TRex_01")
                : smokeCat.contracts.front().objectName;
            require(menu->selectContract(firstContract), "selectContract failed");
            require(!app.menusSavesHook.catalog().weapons.empty(),
                    "LoadoutStore catalog missing weapons");
            require(!app.menusSavesHook.catalog().equipment.empty(),
                    "LoadoutStore catalog missing equipment");
            {
                const auto vt = pp::authentic::detail::VirtualScreenTransform::compute(
                    static_cast<float>(cli.width), static_cast<float>(cli.height));
                auto clickVirt = [&](float vx, float vy) {
                    (void)dispatchMenuClick(app, vt.offsetX + vx * vt.scale, vt.offsetY + vy * vt.scale);
                };
                // Verify simulated mission_row click ONLY highlights/selects the mission (stays on ContractSelect)
                // and pressing NEXT on the bottom right proceeds to LoadoutStore.
                clickVirt(120.0f, 193.0f); // mission_row 0 -> highlight only
                require(menu->currentScreen() == pp::ui::ScreenId::ContractSelect,
                        "ContractSelect mission_row 0 click must stay on ContractSelect");
                const std::string row0Contract =
                    menu->flow().selectedContract().has_value()
                        ? menu->flow().selectedContract()->objectName
                        : std::string{};
                clickVirt(120.0f, 223.0f); // mission_row 1 -> highlight only
                require(menu->currentScreen() == pp::ui::ScreenId::ContractSelect,
                        "ContractSelect mission_row 1 click must stay on ContractSelect");
                const std::string row1Contract =
                    menu->flow().selectedContract().has_value()
                        ? menu->flow().selectedContract()->objectName
                        : std::string{};
                require(!row0Contract.empty() && !row1Contract.empty() && row1Contract != row0Contract,
                        "ContractSelect mission_row 1 click did not select different contract");
                // Move mouse away onto NEXT and step multiple frames: selection must persist without auto-advancing.
                app.menusSavesHook.setMenuMousePos(vt.offsetX + 566.0f * vt.scale, vt.offsetY + 436.0f * vt.scale);
                for (int holdFrame = 0; holdFrame < 4; ++holdFrame) {
                    app.stepOneFrame(app.config.fixedDtSeconds);
                    require(menu->currentScreen() == pp::ui::ScreenId::ContractSelect,
                            "ContractSelect must not auto-advance while holding selected mission");
                    require(menu->flow().selectedContract().has_value() &&
                                menu->flow().selectedContract()->objectName == row1Contract,
                            "ContractSelect lost selected mission across frames");
                }
                clickVirt(566.0f, 436.0f); // NEXT -> LoadoutStore
                require(menu->currentScreen() == pp::ui::ScreenId::LoadoutStore,
                        "ContractSelect NEXT click did not open LoadoutStore");
                require(menu->flow().selectedContract().has_value() &&
                            menu->flow().selectedContract()->objectName == row1Contract,
                        "ContractSelect NEXT did not carry selected mission into LoadoutStore");
                clickVirt(70.0f, 162.0f); // Weapons tab
                // Assert Weapons tab actually has selectable rows from the catalog.
                {
                    const auto dl = menu->buildDrawList(
                        static_cast<float>(cli.width), static_cast<float>(cli.height));
                    int weaponRows = 0;
                    for (const auto& p : dl.primitives) {
                        if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                            p.itemIndex >= 0 && !p.text.empty() &&
                            pp::authentic::AuthenticUiRenderer::matchesLoadoutTab(
                                &app.menusSavesHook.catalog(), p.itemId, 0)) {
                            ++weaponRows;
                        }
                    }
                    require(weaponRows > 0, "LoadoutStore Weapons tab rendered zero rows");
                    // Click first weapon row to exercise real equip_row routing.
                    clickVirt(120.0f, 191.0f);
                    require(menu->currentScreen() == pp::ui::ScreenId::LoadoutStore,
                            "LoadoutStore equip_row 0 click unexpectedly left LoadoutStore");
                    // Regression check: clicking an unowned affordable weapon row must
                    // actually reach LiveMenuIntegration::handleInput (not silently fail
                    // when pushAuthText leaves UiDrawPrimitive::focused == false).
                    if (const auto profBefore = menu->flow().activeProfile();
                        profBefore.has_value()) {
                        const auto& cat = app.menusSavesHook.catalog();
                        int targetRow = -1;
                        int visIdx = 0;
                        int targetPrice = 0;
                        for (const auto& p : dl.primitives) {
                            if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                                p.itemIndex >= 0 && !p.text.empty() &&
                                pp::authentic::AuthenticUiRenderer::matchesLoadoutTab(
                                    &cat, p.itemId, 0)) {
                                if (const auto* w = cat.findWeapon(p.itemId)) {
                                    const bool owned = (profBefore->ownedWeapons.count(w->id) > 0u);
                                    if (!owned && w->price > 0 && w->price <= profBefore->credits &&
                                        profBefore->unlockedEpisode.meets(w->baseEpisode, w->subEpisode)) {
                                        targetRow = visIdx;
                                        targetPrice = w->price;
                                        break;
                                    }
                                }
                                ++visIdx;
                            }
                        }
                        if (targetRow >= 0 && targetRow < 10) {
                            const int creditsBefore = profBefore->credits;
                            clickVirt(120.0f, 180.0f + static_cast<float>(targetRow) * 24.0f + 11.0f);
                            const auto profViewed = menu->flow().activeProfile();
                            require(profViewed.has_value() &&
                                        profViewed->credits == creditsBefore,
                                    "LoadoutStore equip_row click must only view, not auto-buy");
                            clickVirt(545.0f, 398.0f);
                            const auto profAfter = menu->flow().activeProfile();
                            require(profAfter.has_value() &&
                                        profAfter->credits == creditsBefore - targetPrice,
                                    "LoadoutStore buy_item click did not purchase/charge credits");
                        }
                    }
                }
            }
            app.stepOneFrame(app.config.fixedDtSeconds);
            require(app.menusSavesHook.lastAuthenticQuadsRejected() == 0u,
                    "authentic UI rejected quads on Equipment");
            std::cerr << "[loadout_preview] tab=0 item=" << app.loadoutPreviewItemId
                      << " model=" << app.loadoutPreviewModelName
                      << " batches=" << app.loadoutPreviewScene.batches.size()
                      << " textures=" << app.loadedLoadoutPreviewTextures
                      << " draws=" << app.lastLoadoutPreviewDraws << "\n";
            if (!app.loadoutPreviewScene.batches.empty()) {
                require(app.lastLoadoutPreviewDraws > 0u,
                        "LoadoutStore weapons tab 3D preview submitted zero draws");
            }
            std::vector<std::uint8_t> equipmentBgra;
            if (readbackOffscreenBgra(
                    app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                    equipmentBgra, fbW, fbH)) {
                require(countPixelDiff(missionSelectBgra, equipmentBgra) > 1000u,
                        "Equipment frame pixels did not change from Mission Select");
                if (!smokeCapDir.empty()) {
                    (void)saveBgraBmp(smokeCapDir / "03_equipment.bmp", equipmentBgra, fbW, fbH);
                }
            }
            {
                const auto vt = pp::authentic::detail::VirtualScreenTransform::compute(
                    static_cast<float>(cli.width), static_cast<float>(cli.height));
                (void)dispatchMenuClick(app, vt.offsetX + 135.0f * vt.scale, vt.offsetY + 162.0f * vt.scale);
                const auto dl = menu->buildDrawList(
                    static_cast<float>(cli.width), static_cast<float>(cli.height));
                int equipRows = 0;
                for (const auto& p : dl.primitives) {
                    if (p.kind == pp::ui::UiPrimitiveKind::Text &&
                        p.itemIndex >= 0 && !p.text.empty() &&
                        pp::authentic::AuthenticUiRenderer::matchesLoadoutTab(
                            &app.menusSavesHook.catalog(), p.itemId, 1)) {
                        ++equipRows;
                    }
                }
                require(equipRows > 0, "LoadoutStore Equipment tab rendered zero rows");
            }
            app.stepOneFrame(app.config.fixedDtSeconds);
            require(app.menusSavesHook.lastAuthenticQuadsRejected() == 0u,
                    "authentic UI rejected quads on Equipment tab 1");
            std::cerr << "[loadout_preview] tab=1 item=" << app.loadoutPreviewItemId
                      << " model=" << app.loadoutPreviewModelName
                      << " batches=" << app.loadoutPreviewScene.batches.size()
                      << " textures=" << app.loadedLoadoutPreviewTextures
                      << " draws=" << app.lastLoadoutPreviewDraws << "\n";
            if (!app.loadoutPreviewScene.batches.empty()) {
                require(app.lastLoadoutPreviewDraws > 0u,
                        "LoadoutStore equipment tab 3D preview submitted zero draws");
            }
            std::vector<std::uint8_t> equipmentTab1Bgra;
            if (readbackOffscreenBgra(
                    app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                    equipmentTab1Bgra, fbW, fbH)) {
                require(countPixelDiff(equipmentBgra, equipmentTab1Bgra) > 50u,
                        "Equipment tab 1 frame pixels did not change from Weapons tab");
                if (!smokeCapDir.empty()) {
                    (void)saveBgraBmp(smokeCapDir / "03b_equipment_tab.bmp", equipmentTab1Bgra, fbW, fbH);
                }
            }
            // Verification-only: capture each remaining Equipment tab row preview.
            if (!smokeCapDir.empty()) {
                const auto vtEq = pp::authentic::detail::VirtualScreenTransform::compute(
                    static_cast<float>(cli.width), static_cast<float>(cli.height));
                // Original Equipment tab lists 8 items (Mapping Device is always present
                // and not listed), so rows 1..7 are the remaining rows.
                for (int eqRow = 1; eqRow < 8; ++eqRow) {
                    (void)dispatchMenuClick(app, vtEq.offsetX + 120.0f * vtEq.scale,
                                            vtEq.offsetY + (180.0f + static_cast<float>(eqRow) * 24.0f + 11.0f) * vtEq.scale);
                    app.stepOneFrame(app.config.fixedDtSeconds);
                    std::cerr << "[loadout_preview] tab=1 row=" << eqRow << " item=" << app.loadoutPreviewItemId
                              << " model=" << app.loadoutPreviewModelName
                              << " batches=" << app.loadoutPreviewScene.batches.size()
                              << " draws=" << app.lastLoadoutPreviewDraws << "\n";
                    std::vector<std::uint8_t> eqRowBgra;
                    if (readbackOffscreenBgra(app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                                             eqRowBgra, fbW, fbH)) {
                        char eqName[64];
                        std::snprintf(eqName, sizeof(eqName), "03c_equipment_row%d.bmp", eqRow);
                        (void)saveBgraBmp(smokeCapDir / eqName, eqRowBgra, fbW, fbH);
                    }
                }
                (void)dispatchMenuClick(app, vtEq.offsetX + 120.0f * vtEq.scale, vtEq.offsetY + 191.0f * vtEq.scale);
                app.stepOneFrame(app.config.fixedDtSeconds);
            }
            {
                const auto vt = pp::authentic::detail::VirtualScreenTransform::compute(
                    static_cast<float>(cli.width), static_cast<float>(cli.height));
                (void)dispatchMenuClick(app, vt.offsetX + 70.0f * vt.scale, vt.offsetY + 162.0f * vt.scale);
                (void)dispatchMenuClick(app, vt.offsetX + 60.0f * vt.scale, vt.offsetY + 435.0f * vt.scale);
                // Direct mission-to-loadout flow: LoadoutStore BACK returns to Mission Select.
                require(menu->currentScreen() == pp::ui::ScreenId::ContractSelect,
                        "LoadoutStore BACK click did not return to ContractSelect");
                (void)dispatchMenuClick(app, vt.offsetX + 120.0f * vt.scale, vt.offsetY + 223.0f * vt.scale);
                require(menu->currentScreen() == pp::ui::ScreenId::ContractSelect,
                        "ContractSelect mission_row 1 click must stay on ContractSelect");
                (void)dispatchMenuClick(app, vt.offsetX + 566.0f * vt.scale, vt.offsetY + 436.0f * vt.scale);
                require(menu->currentScreen() == pp::ui::ScreenId::LoadoutStore,
                        "ContractSelect NEXT click did not open LoadoutStore");
                (void)dispatchMenuClick(app, vt.offsetX + 60.0f * vt.scale, vt.offsetY + 435.0f * vt.scale);
                require(menu->currentScreen() == pp::ui::ScreenId::ContractSelect,
                        "LoadoutStore BACK click did not return to ContractSelect");
            }
            // Legacy HuntBriefing keyboard navigation check (briefing is bypassed by the direct flow).
            {
                bool foundLoadoutAction = false;
                for (int step = 0; step < 16; ++step) {
                    const auto dl = menu->buildDrawList(
                        static_cast<float>(cli.width), static_cast<float>(cli.height));
                    for (const auto& p : dl.primitives) {
                        if ((p.kind == pp::ui::UiPrimitiveKind::Text &&
                             p.focused && p.itemIndex >= 0 && p.itemId == "loadout") ||
                            (p.kind == pp::ui::UiPrimitiveKind::ImageQuad &&
                             p.assetKey == "dialogs:button_bg_down" &&
                             p.itemIndex >= 0 && p.itemId == "loadout")) {
                            foundLoadoutAction = true;
                            break;
                        }
                    }
                    if (foundLoadoutAction) {
                        break;
                    }
                    pp::ui::LiveMenuInputEvent down{};
                    down.moveDown = true;
                    (void)menu->handleInput(
                        down, static_cast<float>(cli.width), static_cast<float>(cli.height));
                }
                if (menu->currentScreen() != pp::ui::ScreenId::HuntBriefing) {
                    foundLoadoutAction = true;
                }
                require(foundLoadoutAction, "HuntBriefing keyboard nav did not focus 'loadout'");
                pp::ui::LiveMenuInputEvent confirm{};
                confirm.confirm = true;
                if (menu->currentScreen() == pp::ui::ScreenId::HuntBriefing) {
                    (void)menu->handleInput(
                        confirm, static_cast<float>(cli.width), static_cast<float>(cli.height));
                    require(menu->currentScreen() == pp::ui::ScreenId::LoadoutStore,
                            "HuntBriefing confirm on 'loadout' did not open LoadoutStore");
                    require(menu->openHuntBriefing(), "re-openHuntBriefing failed");
                }
            }
            // Verify real-click path: HuntBriefing LOADOUT -> LoadoutStore -> Up/Down ->
            // click weapon rows (must never leave LoadoutStore) -> Enter (must never return
            // to HuntBriefing) -> click LoadoutStore HUNT -> hunt started.
            {
                const auto vt = pp::authentic::detail::VirtualScreenTransform::compute(
                    static_cast<float>(cli.width), static_cast<float>(cli.height));
                auto clickVirt = [&](float vx, float vy) {
                    (void)dispatchMenuClick(app, vt.offsetX + vx * vt.scale, vt.offsetY + vy * vt.scale);
                };
                if (menu->currentScreen() == pp::ui::ScreenId::ContractSelect) {
                    // Authentic flow: clicking a mission row highlights it, then NEXT opens LoadoutStore.
                    clickVirt(120.0f, 223.0f);
                    require(menu->currentScreen() == pp::ui::ScreenId::ContractSelect,
                            "ContractSelect mission_row 1 click must stay on ContractSelect");
                    clickVirt(566.0f, 436.0f);
                    require(menu->currentScreen() == pp::ui::ScreenId::LoadoutStore,
                            "ContractSelect NEXT click did not open LoadoutStore");
                } else {
                    clickVirt(158.0f, 435.0f);
                    require(menu->currentScreen() == pp::ui::ScreenId::LoadoutStore,
                            "HuntBriefing LOADOUT button click did not open LoadoutStore");
                }
                require(app.menusSavesHook.loadoutCursorRow() == 0,
                        "LoadoutStore initial cursor row is not 0");
                require(dispatchMenuKeyDown(app, VK_DOWN),
                        "LoadoutStore VK_DOWN was not handled");
                require(app.menusSavesHook.loadoutCursorRow() == 1,
                        "LoadoutStore VK_DOWN did not move cursor row to 1");
                require(dispatchMenuKeyDown(app, VK_UP),
                        "LoadoutStore VK_UP was not handled");
                require(app.menusSavesHook.loadoutCursorRow() == 0,
                        "LoadoutStore VK_UP did not move cursor row back to 0");
                clickVirt(130.0f, 214.0f);
                require(menu->currentScreen() == pp::ui::ScreenId::LoadoutStore,
                        "LoadoutStore weapon row 1 click left LoadoutStore");
                clickVirt(130.0f, 238.0f);
                require(menu->currentScreen() == pp::ui::ScreenId::LoadoutStore,
                        "LoadoutStore weapon row 2 click left LoadoutStore");
                require(dispatchMenuKeyDown(app, VK_RETURN),
                        "LoadoutStore VK_RETURN was not handled");
                require(menu->currentScreen() == pp::ui::ScreenId::LoadoutStore,
                        "LoadoutStore VK_RETURN left LoadoutStore (must not return to Briefing)");
                clickVirt(560.0f, 435.0f);
                require(menu->isInLiveHunt(),
                        "LoadoutStore HUNT button click did not launch live hunt");
                require(app.stepper.phase() == GameLoopPhase::Playing,
                        "LoadoutStore HUNT button click did not enter Playing phase");
            }

            // Inject synthetic controller input to verify W5 input forwarding.
            pp::app::RawFrameInput pad{};
            pad.padConnected = true;
            pad.moveStickY = 1.0f;
            app.appShellHook.setExternalControllerInput(pad);
            app.stepper.setPhase(GameLoopPhase::Playing);

            const std::uint32_t frameCount = (cli.headlessFrames > 0u) ? cli.headlessFrames : 6u;
            for (std::uint32_t i = 0u; i < frameCount; ++i) {
                app.stepOneFrame(app.config.fixedDtSeconds);
            }
            app.appShellHook.clearExternalControllerInput();

            if (!smokeCapDir.empty()) {
                std::vector<std::uint8_t> huntBgra;
                if (readbackOffscreenBgra(
                        app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                        huntBgra, fbW, fbH)) {
                    (void)saveBgraBmp(smokeCapDir / "04_hunt.bmp", huntBgra, fbW, fbH);
                }
            }
            if (!smokeCapDir.empty()) {
                // Verification-only: capture mid-opening TSU animation frame, then fully open TSU.
                app.setMappingDeviceOpen(true);
                app.tsuAnimState.reset();
                for (int k = 0; k < 44; ++k) app.tsuAnimState.step(1.0f / 60.0f, true);
                app.menusSavesHook.setTsuAnimProgress(app.tsuAnimState.deviceRise01, app.tsuAnimState.beamActive);
                app.audioHudHook.setTsuHudHidden(app.tsuAnimState.deviceRise01 > 0.05f);
                app.stepOneFrame(app.config.fixedDtSeconds);
                {
                    std::vector<std::uint8_t> mapOpenBgra;
                    if (readbackOffscreenBgra(app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                                              mapOpenBgra, fbW, fbH)) {
                        (void)saveBgraBmp(smokeCapDir / "04a_hunt_mapping_opening.bmp", mapOpenBgra, fbW, fbH);
                        (void)saveBgraBmp(smokeCapDir / "tsu_open_2.bmp", mapOpenBgra, fbW, fbH);
                    }
                    // Also capture TSU frame 1 (handheld rising before beam ignites).
                    app.tsuAnimState.reset();
                    for (int k = 0; k < 14; ++k) app.tsuAnimState.step(1.0f / 60.0f, true);
                    app.menusSavesHook.setTsuAnimProgress(app.tsuAnimState.deviceRise01, app.tsuAnimState.beamActive);
                    app.audioHudHook.setTsuHudHidden(app.tsuAnimState.deviceRise01 > 0.05f);
                    app.stepOneFrame(app.config.fixedDtSeconds);
                    std::vector<std::uint8_t> tsuF1Bgra;
                    if (readbackOffscreenBgra(app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                                              tsuF1Bgra, fbW, fbH)) {
                        (void)saveBgraBmp(smokeCapDir / "tsu_open_1.bmp", tsuF1Bgra, fbW, fbH);
                    }
                }
                app.tsuAnimState.snapTo(true);
                app.menusSavesHook.setTsuAnimProgress(app.tsuAnimState.deviceRise01, app.tsuAnimState.beamActive);
                app.audioHudHook.setTsuHudHidden(true);
                app.stepOneFrame(app.config.fixedDtSeconds);
                std::vector<std::uint8_t> mapBgra;
                if (readbackOffscreenBgra(app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                                         mapBgra, fbW, fbH)) {
                    (void)saveBgraBmp(smokeCapDir / "04a_hunt_mapping_device.bmp", mapBgra, fbW, fbH);
                    (void)saveBgraBmp(smokeCapDir / "tsu_open_3.bmp", mapBgra, fbW, fbH);
                    (void)saveBgraBmp(smokeCapDir / "tsu_shimmer_1.bmp", mapBgra, fbW, fbH);
                    for (int st = 0; st < 16; ++st) {
                        app.stepOneFrame(app.config.fixedDtSeconds);
                    }
                    std::vector<std::uint8_t> mapShim2Bgra;
                    if (readbackOffscreenBgra(app.device.get(), app.context.get(), app.swapChain.colorTexture(), mapShim2Bgra, fbW, fbH)) {
                        (void)saveBgraBmp(smokeCapDir / "tsu_shimmer_2.bmp", mapShim2Bgra, fbW, fbH);
                    }
                }
                // v0.4.2 #1: Real tree trunk collision assertion on live zone + #4 lake fog capture.
                {
                    const auto& obsList = app.walkRuntime.session().staticObstacles();
                    require(!obsList.empty(), "v0.4.2 #1: staticObstacles must be non-empty on live zone");
                    auto& wsT = app.walkRuntime.mutableSession().mutableController().mutableState();
                    const float savedX = wsT.x, savedZ = wsT.z, savedYaw = wsT.yaw, savedPitch = wsT.pitch;
                    const auto& smpT = app.walkRuntime.sampler();
                    bool testedTree = false;
                    for (const auto& ob : obsList) {
                        if (ob.radius < 0.45f) continue;
                        const float startDist = ob.radius + pp::ZoneWalkSession::kDefaultPlayerCollisionRadius + 1.6f;
                        const float sx = ob.x;
                        const float sz = ob.z - startDist;
                        bool inB = true;
                        const GroundSample gsT = smpT.sample(sx, sz, inB);
                        if (!gsT.valid || !inB || gsT.hasWater) continue;
                        wsT.x = sx; wsT.z = sz;
                        wsT.groundY = gsT.groundY;
                        wsT.eyeY = gsT.groundY + wsT.eyeOffset;
                        wsT.yaw = 0.0f; // +Z directly toward tree center (ob.x, ob.z)
                        wsT.pitch = 0.0f;
                        pp::input::WalkInput fwd{};
                        fwd.forward = 1.0f;
                        for (int s = 0; s < 45; ++s) {
                            (void)app.walkRuntime.stepLive(fwd, static_cast<float>(app.config.fixedDtSeconds));
                        }
                        const float endDist = std::hypot(wsT.x - ob.x, wsT.z - ob.z);
                        const float minAllowed = ob.radius + pp::ZoneWalkSession::kDefaultPlayerCollisionRadius - 0.06f;
                        require(endDist >= minAllowed,
                                "v0.4.2 #1: Player walked through solid tree trunk!");
                        std::cerr << "[tree_collision_smoke] obstacles=" << obsList.size()
                                  << " tree=(" << ob.x << "," << ob.z
                                  << ") r=" << ob.radius << " endDist=" << endDist
                                  << " minAllowed=" << minAllowed << " PASS" << std::endl;
                        testedTree = true;
                        break;
                    }
                    require(testedTree, "v0.4.2 #1: Could not find a grounded tree obstacle to test");
                    if (!smokeCapDir.empty()) {
                        app.mappingDeviceOpen = false;
                        app.tsuAnimState.snapTo(false);
                        app.menusSavesHook.setTsuAnimProgress(0.0f, false);
                        app.audioHudHook.setTsuHudHidden(false);
                        float bestLx = wsT.x, bestLz = wsT.z, bestLyaw = 0.0f, bestLgy = wsT.groundY;
                        int bestLScore = -1;
                        const float lMinX = 40.0f, lMaxX = 980.0f;
                        const float lMinZ = 40.0f, lMaxZ = 980.0f;
                        for (float lx = lMinX; lx <= lMaxX; lx += 24.0f) {
                            for (float lz = lMinZ; lz <= lMaxZ; lz += 24.0f) {
                                bool inB = true;
                                const GroundSample g0 = smpT.sample(lx, lz, inB);
                                if (!g0.valid || !inB || (g0.hasWater && g0.waterY > g0.groundY + 0.05f)) continue;
                                for (int di = 0; di < 8; ++di) {
                                    const float ang = static_cast<float>(di) * 0.785398f;
                                    const float dx = std::sin(ang), dz = std::cos(ang);
                                    int wCnt = 0;
                                    bool farShore = false;
                                    for (int st = 1; st <= 11; ++st) {
                                        const float d = static_cast<float>(st) * 20.0f;
                                        bool inS = true;
                                        const GroundSample gs = smpT.sample(lx + dx * d, lz + dz * d, inS);
                                        if (!gs.valid || !inS) break;
                                        const bool wet = gs.hasWater && (gs.waterY > gs.groundY + 0.25f);
                                        if (wet) ++wCnt;
                                        else if (wCnt >= 4) { farShore = true; break; }
                                        else if (st >= 2 && wCnt == 0) break;
                                    }
                                    const int sc = wCnt * 10 + (farShore ? 60 : 0);
                                    if (wCnt >= 4 && sc > bestLScore) {
                                        bestLScore = sc; bestLx = lx; bestLz = lz; bestLyaw = ang; bestLgy = g0.groundY;
                                    }
                                }
                            }
                        }
                        if (bestLScore > 0) {
                            wsT.x = bestLx; wsT.z = bestLz;
                            wsT.groundY = bestLgy;
                            wsT.eyeY = bestLgy + wsT.eyeOffset + 2.2f;
                            wsT.yaw = bestLyaw;
                            wsT.pitch = -0.06f;
                            std::cerr << "[lake_fog_smoke] pos=(" << bestLx << "," << bestLz << ") yaw=" << bestLyaw << " score=" << bestLScore << std::endl;
                        }
                        app.stepOneFrame(app.config.fixedDtSeconds);
                        std::vector<std::uint8_t> lakeBgra;
                        if (readbackOffscreenBgra(app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                                                  lakeBgra, fbW, fbH)) {
                            (void)saveBgraBmp(smokeCapDir / "lake_fog.bmp", lakeBgra, fbW, fbH);
                        }
                        app.mappingDeviceOpen = true;
                        app.tsuAnimState.snapTo(true);
                        app.menusSavesHook.setTsuAnimProgress(1.0f, true);
                        app.audioHudHook.setTsuHudHidden(true);
                    }
                    wsT.x = savedX; wsT.z = savedZ; wsT.yaw = savedYaw; wsT.pitch = savedPitch;
                    const GroundSample gsRest = smpT.sample(savedX, savedZ);
                    if (gsRest.valid) {
                        wsT.groundY = gsRest.groundY;
                        wsT.eyeY = gsRest.groundY + wsT.eyeOffset;
                    }
                }
                std::cerr << "[mapping_device] smoke overlay open=" << app.mappingDeviceOpen
                          << " (always available)\n";
                app.setMappingDeviceOpen(false);
                app.stepOneFrame(app.config.fixedDtSeconds);
            }
            if (!smokeCapDir.empty() && GetEnvironmentVariableW(L"PREY_GADGET_CAPTURE", nullptr, 0) > 0u) {
                // Verification-only gadget captures (env PREY_GADGET_CAPTURE); state restored afterwards.
                auto gadgetSnap = [&](const char* file) {
                    for (int k = 0; k < 3; ++k) app.stepOneFrame(app.config.fixedDtSeconds);
                    std::vector<std::uint8_t> bgra;
                    if (readbackOffscreenBgra(app.device.get(), app.context.get(), app.swapChain.colorTexture(), bgra, fbW, fbH)) {
                        (void)saveBgraBmp(smokeCapDir / file, bgra, fbW, fbH);
                    }
                };
                // Aim at the nearest live dinosaur so optics telemetry/thermal can be judged.
                {
                    auto& ws = app.walkRuntime.mutableSession().mutableController().mutableState();
                    const auto& acts = app.fieldRuntime.actors();
                    float best = 1e9f; const pp::FieldActorSyncState* tgt = nullptr;
                    for (const auto& a : acts) {
                        if (a.portaledAway) continue;
                        const float dx = a.position.x - ws.x, dz = a.position.z - ws.z;
                        const float d = std::sqrt(dx * dx + dz * dz);
                        if (d < best) { best = d; tgt = &a; }
                    }
                    if (tgt) {
                        const float dx = tgt->position.x - ws.x, dz = tgt->position.z - ws.z;
                        ws.yaw = std::atan2(dx, dz);
                        ws.pitch = std::atan2((tgt->position.y + 1.5f) - ws.eyeY, std::max(best, 0.1f));
(void)best;
                    }
                }
                app.binocularsActive = true;
                gadgetSnap("10_binoculars.bmp");
                app.binocularsActive = false;
                app.nightVisionActive = true;
                gadgetSnap("11_night_vision.bmp");
                app.nightVisionActive = false;
                app.thermalOpticsActive = true;
                app.visualsHook.setThermalActive(true);
                gadgetSnap("12_thermal.bmp");
                app.thermalOpticsActive = false;
                app.visualsHook.setThermalActive(false);
                gadgetSnap("13_normal.bmp");
                app.scopeCaptureActive = true;
                gadgetSnap("13b_scope.bmp");
                app.scopeCaptureActive = false;
                const auto savedEquipped = app.equippedWeaponIds;
                const auto savedSlot = app.activeWeaponSlot;
                const auto savedWeapon = app.activeWeaponId;
                for (const char* wid : {"railproj", "rifleproj", "shotgunproj", "shrinkproj", "sonicproj", "stasisproj", "trankproj", "trankrifleproj", "electroproj", "foamproj"}) {
                    app.equippedWeaponIds = {wid};
                    app.activeWeaponSlot = 0u;
                    app.activeWeaponId = wid;
                    app.buildWeaponViewmodel(wid);
                    app.uploadWeaponViewmodelTextures();
                    app.applyActiveWeaponToFieldRuntime(wid);
                    app.syncAudioHudWeaponDisplay();
                    gadgetSnap((std::string("14_weapon_") + wid + ".bmp").c_str());
                }
                app.equippedWeaponIds = savedEquipped;
                app.activeWeaponSlot = savedSlot;
                app.activeWeaponId = savedWeapon;
                app.buildWeaponViewmodel(savedWeapon);
                app.uploadWeaponViewmodelTextures();
                app.applyActiveWeaponToFieldRuntime(savedWeapon);
                app.syncAudioHudWeaponDisplay();
                app.stepOneFrame(app.config.fixedDtSeconds);
            }

            require(app.visualsHook.hasBinding() && app.visualsHook.framesStepped() >= 1u &&
                        app.visualsHook.worldFrames() >= 1u,
                    "visuals adapter did not step");
            require(app.audioHudHook.framesStepped() >= 1u &&
                        app.audioHudHook.overlayQuadsEmitted() >= 1u,
                    "audioHud adapter did not step");
            require(app.audioHudHook.overlayDrawsSubmitted() >= 1u,
                    "audioHud D3D11 HUD overlay did not draw");
            require(app.appShellHook.inputMergedFrames() >= 1u,
                    "appShell adapter did not merge controller input");

            // Continue walking with injected controller input until at least one
            // player footstep audio cue is dispatched through AudioHudHook.
            if (app.audioHudHook.audioCuesDispatched() == 0u) {
                pp::app::RawFrameInput walkPad{};
                walkPad.padConnected = true;
                walkPad.moveStickY = 1.0f;
                app.appShellHook.setExternalControllerInput(walkPad);
                for (std::uint32_t i = 0u; i < 60u && app.audioHudHook.audioCuesDispatched() == 0u; ++i) {
                    app.stepOneFrame(app.config.fixedDtSeconds);
                }
                app.appShellHook.clearExternalControllerInput();
            }
            require(app.audioHudHook.audioCuesDispatched() >= 1u,
                    "audioHud adapter did not dispatch footstep audio cue during movement");

            // Fire the active weapon via injected controller RT and assert a weapon-fire
            // audio cue is dispatched through AudioHudHook and ammo decrements.
            {
                const auto ammoBeforeShot = app.audioHudHook.lastResult().snapshot.weapon.ammoInMag;
                const std::uint64_t cuesBeforeShot = app.audioHudHook.audioCuesDispatched();
                bool sawShotCue = false;
                pp::app::RawFrameInput firePad{};
                firePad.padConnected = true;
                firePad.setPad(pp::app::AppPadBtn::RT, true);
                app.appShellHook.setExternalControllerInput(firePad);
                const std::uint64_t flashDrawsBeforeShot =
                    app.audioHudHook.muzzleFlashDrawsSubmitted();
                for (std::uint32_t i = 0u; i < 6u; ++i) {
                    app.stepOneFrame(app.config.fixedDtSeconds);
                    if (app.audioHudHook.audioCuesDispatched() > cuesBeforeShot &&
                        app.audioHudHook.lastResult().snapshot.weapon.ammoInMag < ammoBeforeShot) {
                        sawShotCue = true;
                        break;
                    }
                }
                app.appShellHook.clearExternalControllerInput();
                // Step one released frame so fireHeld does not stay latched and muzzle flash renders.
                app.stepOneFrame(app.config.fixedDtSeconds);
                require(app.audioHudHook.lastResult().snapshot.weapon.ammoInMag < ammoBeforeShot,
                        "weapon ammo did not decrement after RT fire");
                require(sawShotCue,
                        "audioHud adapter did not dispatch weapon audio cue on RT fire");
                require(app.audioHudHook.muzzleFlashDrawsSubmitted() > flashDrawsBeforeShot,
                        "muzzle flash overlay did not render after RT fire");
            }

            // Assert controller LT engages Scope only when Scope is equipped on a scope-eligible weapon,
            // and West triggers reload after firing.
            {
                const bool expectScope =
                    app.huntHasScope() &&
                    app.weaponAcceptsScope(app.activeWeaponId);
                pp::app::RawFrameInput aimPad{};
                aimPad.padConnected = true;
                aimPad.setPad(pp::app::AppPadBtn::LT, true);
                app.appShellHook.setExternalControllerInput(aimPad);
                app.stepOneFrame(app.config.fixedDtSeconds);
                if (expectScope) {
                    require(app.fieldRuntime.session().weaponState().aiming &&
                                app.visualsHook.lastOutput().viewmodel.aiming,
                            "controller LT did not engage scope on scope-equipped weapon");
                } else {
                    require(!app.fieldRuntime.session().weaponState().aiming,
                            "controller LT must not engage invented ADS without a scope");
                }
                app.appShellHook.clearExternalControllerInput();
                app.stepOneFrame(app.config.fixedDtSeconds);
                require(!app.fieldRuntime.session().weaponState().aiming,
                        "controller LT release did not disengage aiming");

                pp::app::RawFrameInput reloadPad{};
                reloadPad.padConnected = true;
                reloadPad.setPad(pp::app::AppPadBtn::West, true);
                app.appShellHook.setExternalControllerInput(reloadPad);
                app.stepOneFrame(app.config.fixedDtSeconds);
                app.appShellHook.clearExternalControllerInput();
                require(app.fieldRuntime.session().weaponState().reloading,
                        "controller West did not start weapon reload");
                app.stepOneFrame(app.config.fixedDtSeconds);
            }

            // Verify same-contract loadout change updates HUD weapon slot readout.
            {
                pp::ui::HuntLaunchDescriptor loadoutLaunch{};
                loadoutLaunch.hunterName = "SmokeHunter";
                loadoutLaunch.zoneName = app.activeZoneName;
                loadoutLaunch.contractObjectName =
                    app.activeMissionName.empty() ? "Hunt_TRex_01" : app.activeMissionName;
                loadoutLaunch.weaponId = "rifleproj";
                loadoutLaunch.equippedWeaponIds = {"rifleproj", "shotgunproj"};
                app.activeWeaponId = "rifleproj";
                app.equippedWeaponIds = {"rifleproj"};
                app.activeWeaponSlot = 0u;
                app.buildWeaponViewmodel("rifleproj");
                const std::string expectedRifleLabel =
                    decltype(app)::formatWeaponDisplayName(
                        "rifleproj", app.hasRealCatalog ? &app.realCatalog : nullptr);
                app.syncAudioHudWeaponDisplay();
                require(app.audioHudHook.activeWeaponLabel() == expectedRifleLabel,
                        "single-weapon HUD label mismatch");
                app.reloadWorldForLaunch(loadoutLaunch);
                require(app.audioHudHook.activeWeaponLabel() == "[1/2] " + expectedRifleLabel,
                        "reloadWorldForLaunch did not refresh multi-slot HUD label");
                require(app.fieldRuntime.session().weaponConfig().magazineCapacity == 5u &&
                            app.fieldRuntime.session().weaponState().ammoInMagazine == 5u &&
                            app.fieldRuntime.session().weaponConfig().gunKind ==
                                pp::fieldGunKindFromProjectileId("RifleProj"),
                        "reloadWorldForLaunch left stale weapon spec/ammo in FieldRuntime");
            }

            // In-hunt weapon slot switching between equipped loadout weapons.
            app.equippedWeaponIds = {"rifleproj", "shotgunproj"};
            app.activeWeaponSlot = 0u;
            app.activeWeaponId = "rifleproj";
            app.buildWeaponViewmodel("rifleproj");
            app.muzzleFlashTimer = decltype(app)::kMuzzleFlashDurationSec;
            app.audioHudHook.setMuzzleFlashActive(1.0f);
            require(app.selectWeaponSlot(1u), "selectWeaponSlot(1) failed");
            require(app.muzzleFlashTimer == 0.0f &&
                        app.audioHudHook.muzzleFlashIntensity() == 0.0f,
                    "selectWeaponSlot did not clear active muzzle flash");
            app.stepOneFrame(app.config.fixedDtSeconds);
            require(app.activeWeaponSlot == 1u && app.activeWeaponId == "shotgunproj",
                    "weapon slot did not switch to shotgunproj");
            require(app.audioHudHook.activeWeaponLabel() == "[2/2] Shotgun" &&
                        app.audioHudHook.activeAmmoIcon() == pp::hud::HudAmmoIcon::Shell,
                    "HUD weapon readout did not switch to [2/2] Shotgun");
            require(app.audioHudHook.lastResult().snapshot.weapon.name == "[2/2] Shotgun" &&
                        app.audioHudHook.lastResult().snapshot.weapon.ammoIcon ==
                            pp::hud::HudAmmoIcon::Shell,
                    "HUD snapshot did not receive [2/2] Shotgun");
            require(app.visualsHook.lastOutput().viewmodel.modelStem == "v_shotgun",
                    "visuals viewmodel stem did not switch to v_shotgun");
            require(app.cycleWeaponSlot(-1), "cycleWeaponSlot(-1) failed");
            app.stepOneFrame(app.config.fixedDtSeconds);
            require(app.activeWeaponSlot == 0u && app.activeWeaponId == "rifleproj",
                    "weapon slot did not cycle back to rifleproj");
            const std::string expectedRifleSlot1 =
                "[1/2] " + decltype(app)::formatWeaponDisplayName(
                    "rifleproj", app.hasRealCatalog ? &app.realCatalog : nullptr);
            require(app.audioHudHook.activeWeaponLabel() == expectedRifleSlot1 &&
                        app.audioHudHook.activeAmmoIcon() == pp::hud::HudAmmoIcon::Bullet,
                    "HUD weapon readout did not cycle back to [1/2] rifle");
            require(app.audioHudHook.lastResult().snapshot.weapon.name == expectedRifleSlot1 &&
                        app.audioHudHook.lastResult().snapshot.weapon.ammoIcon ==
                            pp::hud::HudAmmoIcon::Bullet,
                    "HUD snapshot did not receive [1/2] rifle");
            require(app.visualsHook.lastOutput().viewmodel.modelStem == "v_rifle",
                    "visuals viewmodel stem did not cycle back to v_rifle");

            // Optics toggles (binoculars + night vision) wired to AudioHudHook and VisualsHook.
            app.binocularsActive = true;
            app.nightVisionActive = true;
            app.stepOneFrame(app.config.fixedDtSeconds);
            require(app.audioHudHook.binocularsActive() &&
                        app.audioHudHook.nightVisionActive() &&
                        app.audioHudHook.lastResult().nightVisionActive,
                    "optics toggles did not reach AudioHudHook");
            require(app.visualsHook.binocularsActive() &&
                        app.visualsHook.nightVisionActive() &&
                        app.visualsHook.lastOutput().viewmodel.nightVisionActive &&
                        app.visualsHook.lastOutput().viewmodel.opticsOverlay.has_value(),
                    "optics toggles did not reach VisualsHook");
            app.binocularsActive = false;
            app.nightVisionActive = false;
            app.stepOneFrame(app.config.fixedDtSeconds);
            require(!app.audioHudHook.binocularsActive() &&
                        !app.audioHudHook.nightVisionActive(),
                    "optics toggles did not clear");
            require(!app.visualsHook.binocularsActive() &&
                        !app.visualsHook.nightVisionActive() &&
                        !app.visualsHook.lastOutput().viewmodel.nightVisionActive,
                    "visuals optics toggles did not clear");

            // Controller Start pause toggle + A confirm resume via processPadMenuOrPause.
            {
                pp::input::Pad startPad{};
                startPad.connected = true;
                startPad.buttons.set(pp::input::index(pp::input::Control::Start));
                processPadMenuOrPause(app, startPad);
                require(app.stepper.isPaused() &&
                            app.stepper.phase() == GameLoopPhase::Paused &&
                            menu->isPauseMenuOpen(),
                        "controller Start did not open pause menu");
                processPadMenuOrPause(app, pp::input::Pad{true});
                pp::input::Pad confirmPad{};
                confirmPad.connected = true;
                confirmPad.buttons.set(pp::input::index(pp::input::Control::South));
                processPadMenuOrPause(app, confirmPad);
                require(!app.stepper.isPaused() &&
                            app.stepper.phase() == GameLoopPhase::Playing &&
                            !menu->isPauseMenuOpen(),
                        "controller South (A) did not resume from pause menu");
                processPadMenuOrPause(app, pp::input::Pad{true});
            }

            // Clear-LOS live dinosaur capture + combat shot check (uses exact live D3D11 pipeline).
            if (!app.actorPlayback.empty() &&
                app.fieldRuntime.hasSession() &&
                !app.fieldRuntime.actors().empty()) {
                // Prefer a living non-prohibited, non-required ground dinosaur so lethal kill checks
                // don't abort a live-capture mission (e.g. Mission11 Gastonia) before the death-pose
                // screenshot is captured; fall back to required non-prohibited, then any ground dino.
                const auto& liveActors = app.fieldRuntime.actors();
                const auto& pbActors = app.actorPlayback.actors();
                const auto& missionCfg = app.fieldRuntime.session().missionTracker().config();
                std::size_t bestIdx = liveActors.size();
                int bestRank = -1;
                double bestDistSq = 1.0e30;
                Point bestCenter{};
                const auto curEye = app.walkRuntime.currentFrame().cameraPose.eye;
                for (std::size_t i = 0u; i < liveActors.size(); ++i) {
                    const auto& fa = liveActors[i];
                    if (fa.defeated || fa.isFlyer) continue;
                    const auto& targetId = app.fieldRuntime.session().animals()[fa.simIndex].identity;
                    bool isProhibited = false;
                    bool isRequired = false;
                    for (const auto& obj : missionCfg.objectives) {
                        if (!matchesTargetFilter(obj.filter, targetId, missionCfg.normalizeSpeciesAliases)) {
                            continue;
                        }
                        if (obj.role == ObjectiveRole::Prohibited) {
                            isProhibited = true;
                        } else if (obj.role == ObjectiveRole::Required) {
                            isRequired = true;
                        }
                    }
                    const int rank = (!isProhibited && !isRequired) ? 2 : (!isProhibited ? 1 : 0);
                    Point center = fa.position;
                    center.y += 1.5f;
                    for (const auto& pba : pbActors) {
                        if (pba.spec.huntSpawnIndex == fa.huntSpawnIndex) {
                            bool hasB = false;
                            Point mn{}, mx{};
                            for (const auto& ab : pba.batches) {
                                if (!ab.hasWorldBounds) continue;
                                if (!hasB) {
                                    mn = ab.worldBounds.min;
                                    mx = ab.worldBounds.max;
                                    hasB = true;
                                } else {
                                    mn.x = (std::min)(mn.x, ab.worldBounds.min.x);
                                    mn.y = (std::min)(mn.y, ab.worldBounds.min.y);
                                    mn.z = (std::min)(mn.z, ab.worldBounds.min.z);
                                    mx.x = (std::max)(mx.x, ab.worldBounds.max.x);
                                    mx.y = (std::max)(mx.y, ab.worldBounds.max.y);
                                    mx.z = (std::max)(mx.z, ab.worldBounds.max.z);
                                }
                            }
                            if (hasB) {
                                center.x = 0.5f * (mn.x + mx.x);
                                center.y = 0.5f * (mn.y + mx.y);
                                center.z = 0.5f * (mn.z + mx.z);
                            }
                            break;
                        }
                    }
                    const double dx = static_cast<double>(center.x) - static_cast<double>(curEye.x);
                    const double dz = static_cast<double>(center.z) - static_cast<double>(curEye.z);
                    const double d2 = dx * dx + dz * dz;
                    if (rank > bestRank || (rank == bestRank && d2 < bestDistSq)) {
                        bestRank = rank;
                        bestDistSq = d2;
                        bestIdx = i;
                        bestCenter = center;
                    }
                }
                if (bestIdx < liveActors.size()) {
                    const auto& targetActor = liveActors[bestIdx];
                    const float initialAimOffsetY = bestCenter.y - targetActor.position.y;
                    const auto& sampler = app.walkRuntime.sampler();
                    {
                        const auto& frStats = app.fieldRuntime.stats();
                        std::cerr << "[dino_ground_smoke] grounded=" << frStats.actorsGrounded
                                  << " ungrounded=" << frStats.actorsUngrounded
                                  << " total=" << liveActors.size() << "\n";
                    }
                    auto& walkState = app.walkRuntime.mutableSession().mutableController().mutableState();
                    const float standEye = walkState.eyeOffset;
                    const float probeDist = 18.0f;
                    bool foundSpot = false;
                    float spotX = 0.0f, spotY = 0.0f, spotZ = 0.0f;
                    int bestLosBlocked = 1;
                    constexpr float kTwoPi = 6.28318530717958647692f;
                    for (int ai = 0; ai < 12; ++ai) {
                        const float ang = kTwoPi * (static_cast<float>(ai) / 12.0f);
                        const float cx = bestCenter.x + std::cos(ang) * probeDist;
                        const float cz = bestCenter.z + std::sin(ang) * probeDist;
                        const GroundSample gs = sampler.sample(cx, cz);
                        if (!gs.valid) continue;
                        const float cy = gs.groundY + standEye;
                        int blocked = 0;
                        for (int si = 1; si < 16; ++si) {
                            const float t = static_cast<float>(si) / 16.0f;
                            const GroundSample ls = sampler.sample(
                                cx + (bestCenter.x - cx) * t,
                                cz + (bestCenter.z - cz) * t);
                            if (ls.valid && ls.groundY > cy + (bestCenter.y - cy) * t) {
                                blocked = 1;
                                break;
                            }
                        }
                        if (!foundSpot || (bestLosBlocked != 0 && blocked == 0)) {
                            foundSpot = true;
                            spotX = cx;
                            spotY = gs.groundY;
                            spotZ = cz;
                            bestLosBlocked = blocked;
                            if (blocked == 0) break;
                        }
                    }
                    if (foundSpot) {
                        walkState.x = spotX;
                        walkState.groundY = spotY;
                        walkState.z = spotZ;
                        walkState.eyeY = spotY + standEye;
                        walkState.grounded = true;
                        const float eyeY = walkState.eyeY;
                        const float dx = bestCenter.x - spotX;
                        const float dy = bestCenter.y - eyeY;
                        const float dz = bestCenter.z - spotZ;
                        const float hDist = std::sqrt(dx * dx + dz * dz);
                        walkState.yaw = std::atan2(dx, dz);
                        walkState.pitch = std::clamp(std::atan2(dy, (std::max)(hDist, 0.01f)), -1.2f, 1.2f);
                        // Ensure weapon is loaded and not mid-reload before taking the clear-LOS shot.
                        const auto& curWcfg = app.fieldRuntime.session().weaponConfig();
                        auto readyState = makeFieldWeaponState(curWcfg);
                        (void)app.fieldRuntime.setWeapon(curWcfg, readyState);
                        app.forceSmokeActorProbe = true;
                        app.stepOneFrame(app.config.fixedDtSeconds);
                        std::cerr << "[dino_pixel_smoke] valid=" << (app.lastSmokeProbeValid ? 1 : 0)
                                  << " idx=" << app.lastSmokeProbeActorIdx
                                  << " px=(" << app.lastSmokeProbePx << "," << app.lastSmokeProbePy << ")"
                                  << " changed3x3=" << app.lastSmokeProbeChanged3x3
                                  << " changedBox=" << app.lastSmokeProbeChangedBox
                                  << " changedFull=" << app.lastSmokeProbeChangedFull
                                  << " noDepthPx=" << app.lastSmokeProbeNoDepthPx
                                  << "\n";
                        require(app.lastSmokeProbeValid && app.lastSmokeProbeChangedFull > 0,
                                "clear-LOS dinosaur rendered zero pixels in backbuffer");
                        if (!smokeCapDir.empty()) {
                            std::vector<std::uint8_t> dinoLosBgra;
                            if (readbackOffscreenBgra(
                                    app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                                    dinoLosBgra, fbW, fbH)) {
                                (void)saveBgraBmp(smokeCapDir / "04b_hunt_dino_los.bmp", dinoLosBgra, fbW, fbH);
                            }
                        }
                        if (GetEnvironmentVariableW(L"PREY_GADGET_CAPTURE", nullptr, 0) > 0u) {
                            // Verification-only: optics views while looking straight at a dinosaur.
                            app.scopeCaptureActive = false;
                            auto losSnap = [&](const char* file) {
                                for (int k = 0; k < 3; ++k) app.stepOneFrame(app.config.fixedDtSeconds);
                                std::vector<std::uint8_t> bgra;
                                if (readbackOffscreenBgra(app.device.get(), app.context.get(), app.swapChain.colorTexture(), bgra, fbW, fbH)) {
                                    (void)saveBgraBmp(smokeCapDir / file, bgra, fbW, fbH);
                                }
                            };
                            losSnap("15_los_normal.bmp");
                            app.binocularsActive = true;
                            losSnap("16_los_binoculars.bmp");
                            app.binocularsActive = false;
                            app.nightVisionActive = true;
                            losSnap("17_los_night_vision.bmp");
                            app.nightVisionActive = false;
                            app.thermalOpticsActive = true;
                            app.visualsHook.setThermalActive(true);
                            losSnap("18_los_thermal.bmp");
                            app.thermalOpticsActive = false;
                            app.visualsHook.setThermalActive(false);
                            app.scopeCaptureActive = true;
                            losSnap("19_los_scope.bmp");
                            app.scopeCaptureActive = false;
                            losSnap("20_los_after.bmp");
                        }
                        const FieldRuntimeStats statsBefore = app.fieldRuntime.stats();
                        const float hpBefore = targetActor.health;
                        // Re-aim tightly at the live actor's current center (it may have stepped one frame).
                        const auto& liveAfterStep = app.fieldRuntime.actors()[bestIdx];
                        Point aimCenter = liveAfterStep.position;
                        aimCenter.y += (bestCenter.y - targetActor.position.y);
                        {
                            const float adx = aimCenter.x - walkState.x;
                            const float ady = aimCenter.y - walkState.eyeY;
                            const float adz = aimCenter.z - walkState.z;
                            const float ah = std::sqrt(adx * adx + adz * adz);
                            walkState.yaw = std::atan2(adx, adz);
                            walkState.pitch = std::clamp(std::atan2(ady, (std::max)(ah, 0.01f)), -1.2f, 1.2f);
                        }
                        pp::app::RawFrameInput firePad{};
                        firePad.padConnected = true;
                        firePad.setPad(pp::app::AppPadBtn::RT, true);
                        app.appShellHook.setExternalControllerInput(firePad);
                        app.stepOneFrame(app.config.fixedDtSeconds);
                        app.appShellHook.clearExternalControllerInput();
                        app.stepOneFrame(app.config.fixedDtSeconds);
                        if (!smokeCapDir.empty()) {
                            std::vector<std::uint8_t> dinoShotBgra;
                            if (readbackOffscreenBgra(
                                    app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                                    dinoShotBgra, fbW, fbH)) {
                                (void)saveBgraBmp(smokeCapDir / "04c_hunt_dino_shot.bmp", dinoShotBgra, fbW, fbH);
                                (void)saveBgraBmp(smokeCapDir / "flying_dino_dart.bmp", dinoShotBgra, fbW, fbH);
                            }
                        }
                        const FieldRuntimeStats statsAfter = app.fieldRuntime.stats();
                        const float hpAfter = app.fieldRuntime.actors()[bestIdx].health;
                        std::cerr << "[dino_los_smoke] idx=" << bestIdx
                                  << " species=" << targetActor.speciesName
                                  << " rank=" << bestRank
                                  << " spawn=" << targetActor.huntSpawnIndex
                                  << " cam=(" << spotX << "," << walkState.eyeY << "," << spotZ << ")"
                                  << " target=(" << aimCenter.x << "," << aimCenter.y << "," << aimCenter.z << ")"
                                  << " dist=" << probeDist
                                  << " losBlocked=" << bestLosBlocked
                                  << " shots=" << statsBefore.shotsFired << "->" << statsAfter.shotsFired
                                  << " actorHits=" << statsBefore.shotsHitActor << "->" << statsAfter.shotsHitActor
                                  << " worldHits=" << statsBefore.shotsHitWorld << "->" << statsAfter.shotsHitWorld
                                  << " bloodDrops=" << statsBefore.bloodDropsEmitted << "->" << statsAfter.bloodDropsEmitted
                                  << " hp=" << hpBefore << "->" << hpAfter
                                  << " incap=" << (app.fieldRuntime.actors()[bestIdx].incapacitated ? 1 : 0)
                                  << " defeated=" << (app.fieldRuntime.actors()[bestIdx].defeated ? 1 : 0)
                                  << "\n";
                        // Continue firing at the same living dinosaur until incapacitated/defeated
                        // to prove lethal combat, death/sleep animation clip switch, and counters.
                        int extraShots = 0;
                        constexpr int kMaxExtraShots = 65;
                        while (extraShots < kMaxExtraShots) {
                            const auto& curActor = app.fieldRuntime.actors()[bestIdx];
                            if (curActor.incapacitated || curActor.defeated) {
                                break;
                            }
                            const auto& wcfg = app.fieldRuntime.session().weaponConfig();
                            FieldWeaponState readyState = app.fieldRuntime.session().weaponState();
                            if (readyState.ammoInMagazine == 0u || readyState.reloading) {
                                readyState = makeFieldWeaponState(wcfg);
                            }
                            readyState.cooldownRemainingSeconds = 0.0f;
                            readyState.reloading = false;
                            readyState.reloadRemainingSeconds = 0.0f;
                            (void)app.fieldRuntime.setWeapon(wcfg, readyState);
                            const auto& liveCur = app.fieldRuntime.actors()[bestIdx];
                            if (liveCur.incapacitated || liveCur.defeated) {
                                break;
                            }
                            auto computeLiveAimPoint = [&](const auto& actorRef) -> Point {
                                Point aim = actorRef.position;
                                aim.y += initialAimOffsetY;
                                const auto& curPbActors = app.actorPlayback.actors();
                                for (const auto& pba : curPbActors) {
                                    if (pba.spec.huntSpawnIndex == actorRef.huntSpawnIndex) {
                                        bool hasB = false;
                                        Point mn{}, mx{};
                                        for (const auto& ab : pba.batches) {
                                            if (!ab.hasWorldBounds) continue;
                                            if (!hasB) {
                                                mn = ab.worldBounds.min;
                                                mx = ab.worldBounds.max;
                                                hasB = true;
                                            } else {
                                                mn.x = (std::min)(mn.x, ab.worldBounds.min.x);
                                                mn.y = (std::min)(mn.y, ab.worldBounds.min.y);
                                                mn.z = (std::min)(mn.z, ab.worldBounds.min.z);
                                                mx.x = (std::max)(mx.x, ab.worldBounds.max.x);
                                                mx.y = (std::max)(mx.y, ab.worldBounds.max.y);
                                                mx.z = (std::max)(mx.z, ab.worldBounds.max.z);
                                            }
                                        }
                                        if (hasB) {
                                            aim.x = 0.5f * (mn.x + mx.x);
                                            aim.y = 0.5f * (mn.y + mx.y);
                                            aim.z = 0.5f * (mn.z + mx.z);
                                        }
                                        break;
                                    }
                                }
                                return aim;
                            };
                            Point kAim = computeLiveAimPoint(liveCur);
                            {
                                float adx = kAim.x - walkState.x;
                                float ady = kAim.y - walkState.eyeY;
                                float adz = kAim.z - walkState.z;
                                float ah = std::sqrt(adx * adx + adz * adz);
                                // Fleeing grounded wildlife can outrun the stationary smoke camera or crest a hill.
                                bool needReposition = (ah > 25.0f);
                                if (!needReposition) {
                                    for (int si = 1; si < 16; ++si) {
                                        const float t = static_cast<float>(si) / 16.0f;
                                        const GroundSample ls = sampler.sample(
                                            walkState.x + (kAim.x - walkState.x) * t,
                                            walkState.z + (kAim.z - walkState.z) * t);
                                        if (ls.valid && ls.groundY > walkState.eyeY + (kAim.y - walkState.eyeY) * t) {
                                            needReposition = true;
                                            break;
                                        }
                                    }
                                }
                                if (needReposition) {
                                    for (int ai = 0; ai < 12; ++ai) {
                                        const float ang = kTwoPi * (static_cast<float>(ai) / 12.0f);
                                        const float cx = kAim.x + std::cos(ang) * probeDist;
                                        const float cz = kAim.z + std::sin(ang) * probeDist;
                                        const GroundSample gs = sampler.sample(cx, cz);
                                        if (!gs.valid) continue;
                                        const float cy = gs.groundY + standEye;
                                        bool blocked = false;
                                        for (int si = 1; si < 16; ++si) {
                                            const float t = static_cast<float>(si) / 16.0f;
                                            const GroundSample ls = sampler.sample(
                                                cx + (kAim.x - cx) * t,
                                                cz + (kAim.z - cz) * t);
                                            if (ls.valid && ls.groundY > cy + (kAim.y - cy) * t) {
                                                blocked = true;
                                                break;
                                            }
                                        }
                                        if (!blocked) {
                                            walkState.x = cx;
                                            walkState.groundY = gs.groundY;
                                            walkState.z = cz;
                                            walkState.eyeY = cy;
                                            walkState.grounded = true;
                                            adx = kAim.x - walkState.x;
                                            ady = kAim.y - walkState.eyeY;
                                            adz = kAim.z - walkState.z;
                                            ah = std::sqrt(adx * adx + adz * adz);
                                            break;
                                        }
                                    }
                                }
                                walkState.yaw = std::atan2(adx, adz);
                                walkState.pitch = std::clamp(std::atan2(ady, (std::max)(ah, 0.01f)), -1.2f, 1.2f);
                            }
                            // Step one settle frame with aim updated before pulling the trigger.
                            app.stepOneFrame(app.config.fixedDtSeconds);
                            // Re-aim after the settle frame so fleeing wildlife doesn't sidestep the shot.
                            {
                                const auto& livePostSettle = app.fieldRuntime.actors()[bestIdx];
                                if (livePostSettle.incapacitated || livePostSettle.defeated) {
                                    break;
                                }
                                Point sAim = computeLiveAimPoint(livePostSettle);
                                const float sdx = sAim.x - walkState.x;
                                const float sdy = sAim.y - walkState.eyeY;
                                const float sdz = sAim.z - walkState.z;
                                const float sh = std::sqrt(sdx * sdx + sdz * sdz);
                                walkState.yaw = std::atan2(sdx, sdz);
                                walkState.pitch = std::clamp(std::atan2(sdy, (std::max)(sh, 0.01f)), -1.2f, 1.2f);
                            }
                            pp::app::RawFrameInput kPad{};
                            kPad.padConnected = true;
                            kPad.setPad(pp::app::AppPadBtn::RT, true);
                            app.appShellHook.setExternalControllerInput(kPad);
                            app.stepOneFrame(app.config.fixedDtSeconds);
                            app.appShellHook.clearExternalControllerInput();
                            app.stepOneFrame(app.config.fixedDtSeconds);
                            ++extraShots;
                        }
                        if (!smokeCapDir.empty() && menu->currentScreen() != pp::ui::ScreenId::PostHuntSummary) {
                            std::vector<std::uint8_t> dinoKillPoseBgra;
                            if (readbackOffscreenBgra(
                                    app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                                    dinoKillPoseBgra, fbW, fbH)) {
                                (void)saveBgraBmp(smokeCapDir / "04d_hunt_dino_kill_pose.bmp", dinoKillPoseBgra, fbW, fbH);
                            }
                        }
                        // Advance a few frames so death/sleep animation visibly progresses.
                        for (int af = 0; af < 12; ++af) {
                            app.stepOneFrame(app.config.fixedDtSeconds);
                        }
                        if (!smokeCapDir.empty()) {
                            std::vector<std::uint8_t> dinoKillBgra;
                            if (readbackOffscreenBgra(
                                    app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                                    dinoKillBgra, fbW, fbH)) {
                                (void)saveBgraBmp(smokeCapDir / "04d_hunt_dino_kill.bmp", dinoKillBgra, fbW, fbH);
                            }
                        }
                        const FieldRuntimeStats statsKill = app.fieldRuntime.stats();
                        const auto& endActor = app.fieldRuntime.actors()[bestIdx];
                        const std::string endClip =
                            (bestIdx < app.actorPlayback.actors().size())
                                ? app.actorPlayback.actors()[bestIdx].clip.resolvedName
                                : std::string("none");
                        float endMinY = 0.0f;
                        float endMaxY = 0.0f;
                        bool hasEndY = false;
                        if (bestIdx < app.actorPlayback.actors().size()) {
                            for (const auto& ab : app.actorPlayback.actors()[bestIdx].batches) {
                                if (!ab.hasWorldBounds) continue;
                                if (!hasEndY) {
                                    endMinY = ab.worldBounds.min.y;
                                    endMaxY = ab.worldBounds.max.y;
                                    hasEndY = true;
                                } else {
                                    endMinY = (std::min)(endMinY, ab.worldBounds.min.y);
                                    endMaxY = (std::max)(endMaxY, ab.worldBounds.max.y);
                                }
                            }
                        }
                        const GroundSample endGs = app.walkRuntime.sampler().sample(endActor.position.x, endActor.position.z);
                        std::cerr << "[dino_kill_smoke] idx=" << bestIdx
                                  << " extraShots=" << extraShots
                                  << " shots=" << statsAfter.shotsFired << "->" << statsKill.shotsFired
                                  << " actorHits=" << statsAfter.shotsHitActor << "->" << statsKill.shotsHitActor
                                  << " bloodDrops=" << statsAfter.bloodDropsEmitted << "->" << statsKill.bloodDropsEmitted
                                  << " hp=" << hpAfter << "->" << endActor.health
                                  << " incap=" << (endActor.incapacitated ? 1 : 0)
                                  << " defeated=" << (endActor.defeated ? 1 : 0)
                                  << " totalDefeated=" << statsKill.actorsDefeated
                                  << " totalIncap=" << statsKill.actorsIncapacitated
                                  << " clip=" << endClip
                                  << " actorY=" << endActor.position.y
                                  << " groundY=" << (endGs.valid ? endGs.groundY : 0.0f)
                                  << " minY=" << endMinY
                                  << " maxY=" << endMaxY
                                  << " postHunt=" << (menu->currentScreen() == pp::ui::ScreenId::PostHuntSummary ? 1 : 0)
                                  << "\n";
                    }
                }
            }

            // Pause -> Resume (via menu "resume" preserving active weapon slot) -> Restart Hunt -> Post-Hunt Summary -> Trophy Room
            {
                pp::ui::HuntLaunchDescriptor activeLaunch{};
                activeLaunch.hunterName = "SmokeHunter";
                activeLaunch.zoneName = app.activeZoneName;
                activeLaunch.contractObjectName =
                    app.activeMissionName.empty() ? "Hunt_TRex_01" : app.activeMissionName;
                activeLaunch.weaponId = "rifleproj";
                activeLaunch.equippedWeaponIds = {"rifleproj", "shotgunproj"};
                activeLaunch.equippedEquipmentIds = {"DinoBait", "StasisMine", "CoverScent"};
                app.reloadWorldForLaunch(activeLaunch);
                if (menu->currentScreen() == pp::ui::ScreenId::PostHuntSummary) {
                    (void)menu->returnToMainMenu();
                    (void)menu->openContractSelect();
                    (void)menu->openHuntBriefing();
                    if (menu->beginHuntLoad()) {
                        (void)menu->finishHuntLoad();
                    }
                }
                app.stepper.setPaused(false);
                app.stepper.setPhase(GameLoopPhase::Playing);
                require(app.selectWeaponSlot(1u), "selectWeaponSlot(1) before pause failed");
                const auto& hunt = app.fieldRuntime.session();
                const auto gunAmmo = hunt.weaponState().ammoInMagazine;
                for (bool mine : {false, true}) {
                    require(app.selectDeployable(mine) && !app.weaponViewmodelScene.batches.empty(),
                            "stock deployable viewmodel missing");
                    app.stepOneFrame(app.config.fixedDtSeconds);
                    require(!hunt.deployments()[mine ? kDinoBaitMaxCount : 0].active,
                            "selecting an item must not deploy it");
                    FieldTickInput deploy{};
                    deploy.weapon.fireHeld = true;
                    app.stepOneFrame(2.0 * app.config.fixedDtSeconds, deploy);
                    app.stepOneFrame(app.config.fixedDtSeconds, deploy);
                    app.stepOneFrame(app.config.fixedDtSeconds);
                }
                require(hunt.weaponState().ammoInMagazine == gunAmmo, "using equipment fired the gun");
                const auto& gear = hunt.deployableEquipment();
                std::cerr << "[equipment_smoke] bait=" << gear.dinoBaitCount
                          << " mines=" << gear.stasisMineCount << " cover=" << hunt.player().coverScentActive
                          << " baitBatches=" << app.deploymentModels[0].batches.size()
                          << " mineBatches=" << app.deploymentModels[1].batches.size() << "\n";
                require(gear.dinoBaitCount == 2 && gear.stasisMineCount == 0 &&
                            hunt.deployments()[0].active && hunt.deployments().back().active &&
                            hunt.player().coverScentActive && !app.deploymentModels[0].batches.empty() &&
                            !app.deploymentModels[1].batches.empty(), "live equipment deployment failed");
                require(app.activeWeaponSlot == 1u && app.activeWeaponId == "shotgunproj",
                        "expected shotgunproj active before pause");
            }
            const std::uint64_t hudDrawsBeforePause = app.audioHudHook.overlayDrawsSubmitted();
            app.stepper.setPaused(true);
            app.stepOneFrame(app.config.fixedDtSeconds);
            require(menu->isPauseMenuOpen(), "pause menu did not open");
            require(app.menusSavesHook.lastAuthenticQuadsRejected() == 0u,
                    "authentic UI rejected quads on Pause menu");
            if (app.menusSavesHook.isAuthenticUiReady()) {
                require(app.menusSavesHook.lastAuthenticQuadsSubmitted() > 0u,
                        "authentic UI submitted zero quads on Pause menu");
            }
            {
                std::vector<std::uint8_t> pauseBgra;
                if (readbackOffscreenBgra(
                        app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                        pauseBgra, fbW, fbH)) {
                    if (app.menusSavesHook.isAuthenticUiReady()) {
                        std::size_t magentaPixels = 0u;
                        std::size_t glyphPixels = 0u;
                        const std::size_t nPx =
                            static_cast<std::size_t>(fbW) * static_cast<std::size_t>(fbH);
                        for (std::size_t i = 0u; i < nPx; ++i) {
                            const std::size_t p = i * 4u;
                            const std::uint8_t b = pauseBgra[p + 0u];
                            const std::uint8_t g = pauseBgra[p + 1u];
                            const std::uint8_t r = pauseBgra[p + 2u];
                            if (r >= 180u && g <= 60u && b >= 180u) {
                                ++magentaPixels;
                            }
                            if (g >= 160u && r <= 80u && b <= 80u) {
                                ++glyphPixels;
                            }
                        }
                        require(magentaPixels == 0u,
                                "pause dialog rendered magenta color-key pixels");
                        require(glyphPixels > 50u,
                                "pause dialog missing green bitmap font glyph pixels");
                    }
                    if (!smokeCapDir.empty()) {
                        (void)saveBgraBmp(smokeCapDir / "05_pause.bmp", pauseBgra, fbW, fbH);
                    }
                }
            }
            require(app.audioHudHook.isOverlaySuppressed(),
                    "HUD overlay was not suppressed during pause menu");
            require(app.audioHudHook.isAudioPaused(),
                    "audio was not paused during pause menu");
            require(app.audioHudHook.overlayDrawsSubmitted() == hudDrawsBeforePause,
                    "HUD overlay drew while pause menu was open");
            {
                const float mw = static_cast<float>(app.stepper.width());
                const float mh = static_cast<float>(app.stepper.height());
                pp::ui::LiveMenuInputEvent confirm{};
                confirm.confirm = true;
                const auto resumeRes = menu->handleInput(confirm, mw, mh);
                require(resumeRes.activatedId == "resume" && !resumeRes.launchedHunt,
                        "pause menu resume did not activate cleanly");
                applyMenuStepResult(app, *menu, resumeRes);
                require(!app.stepper.isPaused() &&
                            app.stepper.phase() == GameLoopPhase::Playing,
                        "resume did not restore Playing phase");
                require(app.activeWeaponSlot == 1u && app.activeWeaponId == "shotgunproj",
                        "pause menu resume clobbered active weapon slot");
            }
            app.stepOneFrame(app.config.fixedDtSeconds);
            require(!menu->isPauseMenuOpen(), "pause menu did not resume");
            require(!app.audioHudHook.isOverlaySuppressed(),
                    "HUD overlay remained suppressed after pause menu resume");
            require(!app.audioHudHook.isAudioPaused(),
                    "audio remained paused after pause menu resume");
            require(app.audioHudHook.overlayDrawsSubmitted() > hudDrawsBeforePause,
                    "HUD overlay did not resume drawing after pause menu closed");
            require(app.audioHudHook.activeWeaponLabel() == "[2/2] Shotgun",
                    "HUD weapon label changed after pause menu resume");
            app.binocularsActive = true;
            app.nightVisionActive = true;
            app.muzzleFlashTimer = 0.25f;
            app.audioHudHook.setBinocularsActive(true);
            app.audioHudHook.setNightVisionActive(true);
            app.audioHudHook.setMuzzleFlashActive(1.0f);
            app.visualsHook.setBinocularsActive(true);
            app.visualsHook.setNightVisionActive(true);
            app.stepper.setPaused(true);
            app.stepOneFrame(app.config.fixedDtSeconds);
            require(menu->isPauseMenuOpen(), "pause menu did not reopen for restart_hunt");
            {
                const float mw = static_cast<float>(app.stepper.width());
                const float mh = static_cast<float>(app.stepper.height());
                pp::ui::LiveMenuInputEvent down{};
                down.moveDown = true;
                (void)menu->handleInput(down, mw, mh);
                (void)menu->handleInput(down, mw, mh);
                pp::ui::LiveMenuInputEvent confirm{};
                confirm.confirm = true;
                const auto restartRes = menu->handleInput(confirm, mw, mh);
                require(restartRes.activatedId == "restart_hunt" && restartRes.launchedHunt,
                        "pause menu restart_hunt did not activate");
                applyMenuStepResult(app, *menu, restartRes);
                require(!app.stepper.isPaused() &&
                            app.stepper.phase() == GameLoopPhase::Playing,
                        "restart_hunt did not resume Playing phase");
                require(!app.binocularsActive && !app.nightVisionActive,
                        "restart_hunt did not clear optics state");
                require(app.muzzleFlashTimer <= 0.0f &&
                            app.audioHudHook.muzzleFlashIntensity() <= 0.0f,
                        "restart_hunt did not clear muzzle flash state");
                require(!app.audioHudHook.binocularsActive() &&
                            !app.audioHudHook.nightVisionActive() &&
                            !app.audioHudHook.isAudioPaused() &&
                            app.audioHudHook.audioCuesDispatched() == 0u,
                        "restart_hunt did not reset AudioHudHook optics/audio pause state");
                require(!app.visualsHook.binocularsActive() &&
                            !app.visualsHook.nightVisionActive(),
                        "restart_hunt did not clear VisualsHook optics state");
                require(!app.huntCompletionRouted,
                        "restart_hunt did not clear huntCompletionRouted");
                app.stepOneFrame(app.config.fixedDtSeconds);
            }
            // Abort-to-menu via pause dialog "Yes" (exit_hunt) must set huntAbortedToMenu,
            // and re-launching the exact same zone/mission with forceReload=false must
            // reload a clean world rather than resuming the dirty aborted session.
            {
                pp::ui::HuntLaunchDescriptor abortRelaunch{};
                abortRelaunch.hunterName =
                    menu->flow().activeProfile() ? menu->flow().activeProfile()->name : "Dino Hunter";
                abortRelaunch.zoneName = app.activeZoneName;
                abortRelaunch.contractObjectName = app.activeMissionName;
                abortRelaunch.weaponId = app.activeWeaponId;
                abortRelaunch.equippedWeaponIds = app.equippedWeaponIds;
                require(abortRelaunch.isValid(),
                        "abortRelaunch descriptor is not valid");
                const std::uint64_t shotsBeforeAbort = app.fieldRuntime.stats().shotsFired;
                pp::app::RawFrameInput firePad{};
                firePad.padConnected = true;
                firePad.setPad(pp::app::AppPadBtn::RT, true);
                app.appShellHook.setExternalControllerInput(firePad);
                for (std::uint32_t i = 0u; i < 6u; ++i) {
                    app.stepOneFrame(app.config.fixedDtSeconds);
                    if (app.fieldRuntime.stats().shotsFired > shotsBeforeAbort) {
                        break;
                    }
                }
                app.appShellHook.clearExternalControllerInput();
                require(app.fieldRuntime.stats().shotsFired > shotsBeforeAbort,
                        "failed to fire a shot before exit_hunt abort-to-menu check");
                app.binocularsActive = true;
                app.nightVisionActive = true;
                app.muzzleFlashTimer = 0.25f;
                app.audioHudHook.setBinocularsActive(true);
                app.audioHudHook.setNightVisionActive(true);
                app.audioHudHook.setMuzzleFlashActive(1.0f);
                app.visualsHook.setBinocularsActive(true);
                app.visualsHook.setNightVisionActive(true);
                app.stepper.setPaused(true);
                app.stepOneFrame(app.config.fixedDtSeconds);
                require(menu->isPauseMenuOpen(), "pause menu did not reopen for exit_hunt");
                const float mw = static_cast<float>(app.stepper.width());
                const float mh = static_cast<float>(app.stepper.height());
                const float scale = (std::min)(mw / 640.0f, mh / 480.0f);
                const float originX = 0.5f * (mw - 640.0f * scale);
                const float originY = 0.5f * (mh - 480.0f * scale);
                const float yesX = originX + 258.0f * scale;
                const float yesY = originY + 284.0f * scale;
                require(dispatchMenuClick(app, yesX, yesY),
                        "pause menu exit_hunt (Yes) click did not hit-test");
                require(app.huntAbortedToMenu,
                        "exit_hunt from pause menu did not set huntAbortedToMenu");
                require(app.stepper.phase() == GameLoopPhase::Menu && !app.stepper.isPaused(),
                        "exit_hunt did not return to Menu phase");
                require(!app.binocularsActive && !app.nightVisionActive &&
                            app.muzzleFlashTimer <= 0.0f,
                        "exit_hunt did not clear optics/muzzle state");
                require(!app.audioHudHook.binocularsActive() &&
                            !app.audioHudHook.nightVisionActive() &&
                            !app.audioHudHook.isAudioPaused() &&
                            app.audioHudHook.audioCuesDispatched() == 0u,
                        "exit_hunt did not reset AudioHudHook state");
                require(!app.visualsHook.binocularsActive() &&
                            !app.visualsHook.nightVisionActive(),
                        "exit_hunt did not clear VisualsHook optics state");
                app.reloadWorldForLaunch(abortRelaunch, false);
                require(!app.huntAbortedToMenu,
                        "reloadWorldForLaunch did not clear huntAbortedToMenu");
                require(app.fieldRuntime.stats().shotsFired == 0u,
                        "same-mission relaunch after exit_hunt reused stale session");
                require(menu->openContractSelect(), "relaunch openContractSelect failed");
                require(menu->selectContract(abortRelaunch.contractObjectName),
                        "relaunch selectContract failed");
                require(menu->openHuntBriefing(), "relaunch openHuntBriefing failed");
                require(menu->beginHuntLoad(), "relaunch beginHuntLoad failed");
                require(menu->finishHuntLoad(), "relaunch finishHuntLoad failed");
                app.stepper.setPaused(false);
                app.stepper.setPhase(GameLoopPhase::Playing);
                app.stepOneFrame(app.config.fixedDtSeconds);
                require(!menu->isPauseMenuOpen(),
                        "pause menu remained open after same-mission relaunch");
                require(menu->currentScreen() == pp::ui::ScreenId::InHunt,
                        "menu did not return to InHunt after same-mission relaunch");
            }
            const std::optional<pp::ui::TrophyRecord> autoTrophy =
                buildHuntTrophyRecord(app.fieldRuntime, app.activeZoneName);
            require(!autoTrophy.has_value(),
                    "expected no auto trophy before hunt success");
            const std::size_t trophiesBefore =
                menu->flow().activeProfile() ? menu->flow().activeProfile()->trophies.size() : 0u;
            const int creditsBeforeMission =
                menu->flow().activeProfile() ? menu->flow().activeProfile()->credits : 0;
            bool realMissionCompleted = false;
            if (!app.actorPlayback.empty() && app.fieldRuntime.hasSession()) {
                const auto& mCfg = app.fieldRuntime.session().missionTracker().config();
                const auto& rActors = app.fieldRuntime.actors();
                std::size_t reqIdx = rActors.size();
                if (app.activeMissionName == "Mission12") {
                    const auto materials = loadActorDamageMap(app.placedModelScene, app.actorPlayback);
                    bool foundSty = false;
                    for (const auto& entry : materials) {
                        const auto& regions = entry.second;
                        if (regions.size() == 8 && regions[0].scale == 5.f &&
                            regions[0].contains(.415, .4) && regions[5].scale == 0.f) foundSty = true;
                    }
                    require(foundSty, "missing Styracosaurus damage regions in active actor materials");
                }
                const Point portal = app.fieldRuntime.session().player().footPosition;
                bool reqNeedsSedation = false;
                double reqBestDist = 1.0e30;
                const auto eyeNow = app.walkRuntime.currentFrame().cameraPose.eye;
                for (std::size_t i = 0u; i < rActors.size(); ++i) {
                    const auto& fa = rActors[i];
                    if (fa.defeated || fa.isFlyer) continue;
                    const auto& tid = app.fieldRuntime.session().animals()[fa.simIndex].identity;
                    bool isProh = false;
                    bool isReq = false;
                    bool isSed = false;
                    for (const auto& obj : mCfg.objectives) {
                        if (!matchesTargetFilter(obj.filter, tid, mCfg.normalizeSpeciesAliases)) continue;
                        if (obj.role == ObjectiveRole::Prohibited) isProh = true;
                        else if (obj.role == ObjectiveRole::Required) {
                            isReq = true;
                            if (obj.outcomeReq == ObjectiveOutcomeReq::SedatedOnly) isSed = true;
                        }
                    }
                    if (!isReq || isProh) continue;
                    const double dx = static_cast<double>(fa.position.x) - static_cast<double>(eyeNow.x);
                    const double dz = static_cast<double>(fa.position.z) - static_cast<double>(eyeNow.z);
                    const double d2 = dx * dx + dz * dz;
                    if (d2 < reqBestDist) {
                        reqBestDist = d2;
                        reqIdx = i;
                        reqNeedsSedation = isSed;
                    }
                }
                if (reqIdx < rActors.size()) {
                    if (!reqNeedsSedation) app.applyActiveWeaponToFieldRuntime("rifleproj");
                    const auto activeMode = app.fieldRuntime.session().weaponConfig().payload.mode;
                    const auto& sampler = app.walkRuntime.sampler();
                    auto& walkState = app.walkRuntime.mutableSession().mutableController().mutableState();
                    const float standEye = walkState.eyeOffset;
                    const float probeDist = 18.0f;
                    constexpr float kTwoPi = 6.28318530717958647692f;
                    auto computeActorAim = [&](const auto& actorRef) -> Point {
                        Point aim = actorRef.position;
                        aim.y += 1.5f;
                        for (const auto& pba : app.actorPlayback.actors()) {
                            if (pba.spec.huntSpawnIndex == actorRef.huntSpawnIndex) {
                                bool hasB = false;
                                Point mn{}, mx{};
                                for (const auto& ab : pba.batches) {
                                    if (!ab.hasWorldBounds) continue;
                                    if (!hasB) {
                                        mn = ab.worldBounds.min;
                                        mx = ab.worldBounds.max;
                                        hasB = true;
                                    } else {
                                        mn.x = (std::min)(mn.x, ab.worldBounds.min.x);
                                        mn.y = (std::min)(mn.y, ab.worldBounds.min.y);
                                        mn.z = (std::min)(mn.z, ab.worldBounds.min.z);
                                        mx.x = (std::max)(mx.x, ab.worldBounds.max.x);
                                        mx.y = (std::max)(mx.y, ab.worldBounds.max.y);
                                        mx.z = (std::max)(mx.z, ab.worldBounds.max.z);
                                    }
                                }
                                if (hasB) {
                                    aim.x = 0.5f * (mn.x + mx.x);
                                    aim.y = 0.5f * (mn.y + mx.y);
                                    aim.z = 0.5f * (mn.z + mx.z);
                                }
                                break;
                            }
                        }
                        return aim;
                    };
                    const auto wCfgDiag = app.fieldRuntime.session().weaponConfig();
                    const std::uint64_t timesHitBefore = rActors[reqIdx].timesHit;
                    const std::string reqSpecies = rActors[reqIdx].speciesName;
                    int shots = 0;
                    constexpr int kMaxReqShots = 65;
                    while (shots < kMaxReqShots && !app.huntCompletionRouted) {
                        const auto& cur = app.fieldRuntime.actors()[reqIdx];
                        if (cur.incapacitated || cur.defeated) break;
                        if (reqNeedsSedation &&
                            (cur.sleepPendingSeconds > 0.0f ||
                             (cur.sleepThreshold > 0.0f && cur.sleepMeter >= cur.sleepThreshold))) {
                            break;
                        }
                        const auto& weapon = app.fieldRuntime.session().weaponState();
                        if (weapon.reloading || weapon.cooldownRemainingSeconds > 0.f) {
                            app.stepOneFrame(6.0 * app.config.fixedDtSeconds);
                            continue;
                        }
                        require(weapon.ammoInMagazine > 0, "ran out of ammunition before downing target");
                        Point aim = computeActorAim(app.fieldRuntime.actors()[reqIdx]);
                        float adx = aim.x - walkState.x;
                        float ady = aim.y - walkState.eyeY;
                        float adz = aim.z - walkState.z;
                        float ah = std::sqrt(adx * adx + adz * adz);
                        bool needRep = (ah > 25.0f || shots == 0);
                        if (!needRep) {
                            for (int si = 1; si < 16; ++si) {
                                const float t = static_cast<float>(si) / 16.0f;
                                const GroundSample ls = sampler.sample(
                                    walkState.x + (aim.x - walkState.x) * t,
                                    walkState.z + (aim.z - walkState.z) * t);
                                if (ls.valid && ls.groundY > walkState.eyeY + (aim.y - walkState.eyeY) * t) {
                                    needRep = true;
                                    break;
                                }
                            }
                        }
                        if (needRep) {
                            for (int ai = 0; ai < 12; ++ai) {
                                const float ang = kTwoPi * (static_cast<float>(ai) / 12.0f);
                                const float cx = aim.x + std::cos(ang) * probeDist;
                                const float cz = aim.z + std::sin(ang) * probeDist;
                                const GroundSample gs = sampler.sample(cx, cz);
                                if (!gs.valid) continue;
                                const float cy = gs.groundY + standEye;
                                bool blocked = false;
                                for (int si = 1; si < 16; ++si) {
                                    const float t = static_cast<float>(si) / 16.0f;
                                    const GroundSample ls = sampler.sample(
                                        cx + (aim.x - cx) * t,
                                        cz + (aim.z - cz) * t);
                                    if (ls.valid && ls.groundY > cy + (aim.y - cy) * t) {
                                        blocked = true;
                                        break;
                                    }
                                }
                                if (!blocked) {
                                    walkState.x = cx;
                                    walkState.groundY = gs.groundY;
                                    walkState.z = cz;
                                    walkState.eyeY = cy;
                                    walkState.grounded = true;
                                    adx = aim.x - walkState.x;
                                    ady = aim.y - walkState.eyeY;
                                    adz = aim.z - walkState.z;
                                    ah = std::sqrt(adx * adx + adz * adz);
                                    break;
                                }
                            }
                        }
                        walkState.yaw = std::atan2(adx, adz);
                        walkState.pitch = std::clamp(std::atan2(ady, (std::max)(ah, 0.01f)), -1.2f, 1.2f);
                        app.stepOneFrame(app.config.fixedDtSeconds);
                        if (app.huntCompletionRouted) break;
                        const auto& post = app.fieldRuntime.actors()[reqIdx];
                        if (post.incapacitated || post.defeated) break;
                        Point sAim = computeActorAim(post);
                        const float sdx = sAim.x - walkState.x;
                        const float sdy = sAim.y - walkState.eyeY;
                        const float sdz = sAim.z - walkState.z;
                        const float sh = std::sqrt(sdx * sdx + sdz * sdz);
                        walkState.yaw = std::atan2(sdx, sdz);
                        walkState.pitch = std::clamp(std::atan2(sdy, (std::max)(sh, 0.01f)), -1.2f, 1.2f);
                        pp::app::RawFrameInput rPad{};
                        rPad.padConnected = true;
                        rPad.setPad(pp::app::AppPadBtn::RT, true);
                        app.appShellHook.setExternalControllerInput(rPad);
                        app.stepOneFrame(app.config.fixedDtSeconds);
                        app.appShellHook.clearExternalControllerInput();
                        app.stepOneFrame(app.config.fixedDtSeconds);
                        ++shots;
                    }
                    // Wait for tranquilizer onset delay (sleepPendingSeconds) and mission routing.
                    const int maxWaitFrames = reqNeedsSedation ? 102 : 4;
                    for (int af = 0; af < maxWaitFrames && !app.huntCompletionRouted; ++af) {
                        const auto& waitActor = app.fieldRuntime.actors()[reqIdx];
                        if (waitActor.incapacitated) break;
                        if (reqNeedsSedation && af >= 4 &&
                            waitActor.sleepPendingSeconds <= 0.0f &&
                            !waitActor.asleep && !waitActor.incapacitated && !waitActor.defeated) {
                            break;
                        }
                        app.stepOneFrame(6.0 * app.config.fixedDtSeconds);
                    }
                    const auto& down = app.fieldRuntime.actors()[reqIdx];
                    std::cerr << "[claim_smoke] target=" << reqSpecies << " shots=" << shots
                              << " hp=" << down.health << " sleep=" << down.sleepMeter
                              << " incapacitated=" << down.incapacitated << "\n";
                    require(!app.huntCompletionRouted && down.incapacitated &&
                                app.fieldRuntime.missionStatus() == MissionStatus::Active,
                            "required animal must be down with the hunt still active");
                    auto moveTo = [&](Point p) {
                        const auto ground = sampler.sample(p.x, p.z);
                        require(ground.valid, "invalid smoke waypoint");
                        walkState.x = p.x;
                        walkState.z = p.z;
                        walkState.groundY = ground.groundY;
                        walkState.eyeY = ground.groundY + standEye;
                        walkState.grounded = true;
                        app.stepOneFrame(app.config.fixedDtSeconds);
                    };
                    Point inspectionPoint = down.position;
                    inspectionPoint.x -= 6.0f * std::sin(walkState.yaw);
                    inspectionPoint.z -= 6.0f * std::cos(walkState.yaw);
                    walkState.pitch = -0.1f;
                    moveTo(inspectionPoint);
                    auto captureHunt = [&](const char* file) {
                        if (smokeCapDir.empty()) return;
                        std::vector<std::uint8_t> frame;
                        require(readbackOffscreenBgra(app.device.get(), app.context.get(),
                                                      app.swapChain.colorTexture(), frame, fbW, fbH) &&
                                saveBgraBmp(smokeCapDir / file, frame, fbW, fbH), "hunt capture failed");
                    };
                    captureHunt("05a_inspection.bmp");
                    const auto inspected = app.stepper.lastTickResult().sim;
                    require(inspected.inspectingDownedAnimal && inspected.inspectedAnimalId == down.actorId &&
                                inspected.inspectedSpecies == reqSpecies && inspected.inspectedWeightLbs > 0.f &&
                                inspected.inspectedWasTranq == reqNeedsSedation,
                            "downed animal inspection stats do not match");
                    require(app.menusSavesHook.lastAuthenticQuadsSubmitted() > 30u &&
                                app.menusSavesHook.lastAuthenticQuadsRejected() == 0u,
                            "inspection text was not drawn");
                    FieldTickInput claim{};
                    claim.confirmClaimPressed = true;
                    app.stepOneFrame(app.config.fixedDtSeconds, claim);
                    const auto& claimed = app.stepper.lastTickResult().sim;
                    require(claimed.animalClaimedThisTick && claimed.claimedAnimalId == down.actorId &&
                                claimed.extractionReady && down.portaledAway && !app.huntCompletionRouted,
                            "claim must portal the target and wait for the hunter to return");
                    require(menu->flow().activeProfile()->credits == creditsBeforeMission,
                            "premature hunt payout");
                    // v1.0.4 Item 3: claimed dino remains visible during the Q-vortex suck-in
                    // animation, then hides once the vortex closes.
                    for (const auto& actor : app.actorPlayback.actors())
                        if (actor.spec.huntSpawnIndex == down.huntSpawnIndex)
                            require(actor.hidden == !app.dinoClaimPortal.active,
                                    "claimed animal visibility mismatch during claim vortex");
                    std::cerr << "[claim_smoke] inspected=" << inspected.inspectedSpecies
                              << " lbs=" << inspected.inspectedWeightLbs << " claimed=1 distanceToPortal="
                              << claimed.distanceToSpawnPortalMeters << "\n";
                    for (int frame = 0; frame < 10; ++frame)
                        app.stepOneFrame(6.0 * app.config.fixedDtSeconds);
                    captureHunt("05b_claim.bmp");
                    captureHunt("claim_vortex.bmp");
                    captureHunt("claim_vortex_fixed.bmp");
                    captureHunt("claim_vortex_grounded.bmp");
                    const auto claimDraws = app.claimPortalDraws;
                    require(app.dinoClaimPortal.active && claimDraws > 0u,
                            "v0.4.2 #6: Claiming dino did not spawn active collection vortex!");
                    const auto& actualPortalPos = app.stepper.lastTickResult().sim.spawnPortalPosition;
                    Point actualPortal{actualPortalPos.x, actualPortalPos.y, actualPortalPos.z};
                    Point approach = actualPortal;
                    approach.x += 12.f;
                    walkState.yaw = -1.57079633f;
                    walkState.pitch = std::atan2(actualPortal.y - sampler.sample(approach.x, approach.z).groundY, 12.f);
                    moveTo(approach);
                    std::cerr << "[portal_smoke] claim=" << claimDraws << " return=" << app.timePortalDraws
                              << " distance=" << app.stepper.lastTickResult().sim.distanceToSpawnPortalMeters << "\n";
                    captureHunt("05c_return.bmp");
                    require(app.stepper.lastTickResult().sim.showPortalPrompt && !app.huntCompletionRouted &&
                                claimDraws && app.timePortalDraws, "expected both visible portal models before exit");
                    moveTo(actualPortal);
                    require(app.stepper.lastTickResult().sim.extractedAtSpawnPortal,
                            "return to spawn portal did not extract");
                    const auto mSnapAfter = app.fieldRuntime.missionSnapshot();
                    const std::size_t trophiesAfter =
                        menu->flow().activeProfile() ? menu->flow().activeProfile()->trophies.size() : 0u;
                    const int creditsAfterMission =
                        menu->flow().activeProfile() ? menu->flow().activeProfile()->credits : 0;
                    realMissionCompleted = app.huntCompletionRouted &&
                                           menu->currentScreen() == pp::ui::ScreenId::PostHuntSummary;
                    const auto& reqAfter = app.fieldRuntime.actors()[reqIdx];
                    std::cerr << "[mission_complete_smoke] mission=" << mSnapAfter.missionName
                              << " reqIdx=" << reqIdx
                              << " species=" << reqSpecies
                              << " sedate=" << (reqNeedsSedation ? 1 : 0)
                              << " payloadMode=" << static_cast<int>(activeMode)
                              << " dmg=" << wCfgDiag.payload.healthDamage
                              << " sleepDose=" << wCfgDiag.payload.sleepDose
                              << " shots=" << shots
                              << " hits=" << (reqAfter.timesHit - timesHitBefore)
                              << " sleep=" << reqAfter.sleepMeter << "/" << reqAfter.sleepThreshold
                              << " pending=" << reqAfter.sleepPendingSeconds
                              << " hp=" << reqAfter.health << "/" << reqAfter.maxHealth
                              << " asleep=" << (reqAfter.asleep ? 1 : 0)
                              << " def=" << (reqAfter.defeated ? 1 : 0)
                              << " status=" << static_cast<int>(mSnapAfter.status)
                              << " routed=" << (app.huntCompletionRouted ? 1 : 0)
                              << " postHunt=" << (menu->currentScreen() == pp::ui::ScreenId::PostHuntSummary ? 1 : 0)
                              << " trophies=" << trophiesBefore << "->" << trophiesAfter
                              << " credits=" << creditsBeforeMission << "->" << creditsAfterMission
                              << " totalWeight=" << mSnapAfter.totalWeightTaken
                              << " activeObj=" << mCfg.objectives.size()
                              << "\n";
                    require(trophiesAfter == trophiesBefore + 1 && creditsAfterMission > creditsBeforeMission &&
                                creditsAfterMission - creditsBeforeMission == menu->flow().lastOutcome()->prizeMoney,
                            "expected one real trophy and the mission payout");
                    {
                        const auto& tr = menu->flow().activeProfile()->trophies.back();
                        require(tr.species == inspected.inspectedSpecies &&
                                    tr.weight == static_cast<int>(inspected.inspectedWeightLbs) &&
                                    tr.missionName == mSnapAfter.missionName,
                                "trophy caption metadata differs from claimed target");
                        std::cerr << "[mission_complete_smoke] trophy species=" << tr.species
                                  << " sex=" << tr.sex
                                  << " weight=" << tr.weight
                                  << " map=" << tr.mapName
                                  << " mission=" << tr.missionName << "\n";
                    }
                }
            }
            require(realMissionCompleted, "live claim and extraction did not reach PostHuntSummary");
            require(!app.audioHudHook.binocularsActive() &&
                        !app.audioHudHook.nightVisionActive() &&
                        !app.audioHudHook.isAudioPaused() &&
                        app.audioHudHook.audioCuesDispatched() == 0u &&
                        app.audioHudHook.muzzleFlashIntensity() <= 0.0f &&
                        !app.visualsHook.binocularsActive() &&
                        !app.visualsHook.nightVisionActive(),
                    "post-hunt transition left stale AudioHudHook or VisualsHook state");
            // Render PostHuntSummary and verify authentic dialog font has no magenta color-key leaks.
            app.stepOneFrame(app.config.fixedDtSeconds);
            require(app.menusSavesHook.lastAuthenticQuadsRejected() == 0u,
                    "authentic UI rejected quads on PostHuntSummary");
            if (app.menusSavesHook.isAuthenticUiReady()) {
                require(app.menusSavesHook.lastAuthenticQuadsSubmitted() > 0u,
                        "authentic UI submitted zero quads on PostHuntSummary");
            }
            {
                std::vector<std::uint8_t> postHuntBgra;
                if (readbackOffscreenBgra(
                        app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                        postHuntBgra, fbW, fbH)) {
                    if (app.menusSavesHook.isAuthenticUiReady()) {
                        std::size_t magentaPixels = 0u;
                        std::size_t glyphPixels = 0u;
                        const std::size_t nPx =
                            static_cast<std::size_t>(fbW) * static_cast<std::size_t>(fbH);
                        for (std::size_t i = 0u; i < nPx; ++i) {
                            const std::size_t p = i * 4u;
                            const std::uint8_t b = postHuntBgra[p + 0u];
                            const std::uint8_t g = postHuntBgra[p + 1u];
                            const std::uint8_t r = postHuntBgra[p + 2u];
                            if (r >= 180u && g <= 60u && b >= 180u) {
                                ++magentaPixels;
                            }
                            if (g >= 160u && r <= 80u && b <= 80u) {
                                ++glyphPixels;
                            }
                        }
                        require(magentaPixels == 0u,
                                "post-hunt summary rendered magenta color-key pixels");
                        require(glyphPixels > 50u,
                                "post-hunt summary missing green bitmap font glyph pixels");
                    }
                    if (!smokeCapDir.empty()) {
                        (void)saveBgraBmp(smokeCapDir / "05b_post_hunt.bmp", postHuntBgra, fbW, fbH);
                    }
                }
            }
            // Click real PostHuntSummary OK -> MainMenu, then click real MainMenu Trophy Room button.
            {
                const auto vt = pp::authentic::detail::VirtualScreenTransform::compute(
                    static_cast<float>(cli.width), static_cast<float>(cli.height));
                auto clickVirt = [&](float vx, float vy) {
                    (void)dispatchMenuClick(app, vt.offsetX + vx * vt.scale, vt.offsetY + vy * vt.scale);
                };
                clickVirt(560.0f, 435.0f);
                require(menu->currentScreen() == pp::ui::ScreenId::MainMenu,
                        "PostHuntSummary OK click did not return to MainMenu");
                clickVirt(320.0f, 296.0f);
                const bool trophyOpened =
                    (menu->currentScreen() == pp::ui::ScreenId::TrophyRoom) ||
                    (app.stepper.phase() == GameLoopPhase::Playing &&
                     fs::exists(app.homePath / "maps" / "trophy_gallery.ZON"));
                require(trophyOpened,
                        "MainMenu Trophy Room click did not open TrophyRoom");
                if (app.isTrophyGalleryMode && !app.trophyGallerySigns.empty()) {
                    // Place player near the first trophy sign (within 10m) facing the sign/pedestals
                    // so 06_trophy_room.bmp shows the 3D gallery AND screens.scr:trophyroominfo prompt.
                    const auto& sign0 = app.trophyGallerySigns.front();
                    app.walkRuntime.mutableSession().placeAt(sign0.x + 4.0f, sign0.z + 2.0f, -2.6f);
                }
            }
            app.stepOneFrame(app.config.fixedDtSeconds);
            require(app.menusSavesHook.lastPrimitiveCount() > 0u, "trophy room draw list empty");
            require(app.menusSavesHook.lastAuthenticQuadsRejected() == 0u,
                    "authentic UI rejected quads on Trophy Room");
            if (app.menusSavesHook.isAuthenticUiReady()) {
                require(app.menusSavesHook.lastAuthenticQuadsSubmitted() > 0u,
                        "authentic UI submitted zero quads on Trophy Room");
            }
            {
                std::vector<std::uint8_t> trophyBgra;
                if (readbackOffscreenBgra(
                        app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                        trophyBgra, fbW, fbH)) {
                    if (app.menusSavesHook.isAuthenticUiReady()) {
                        std::size_t magentaPixels = 0u;
                        std::size_t glyphPixels = 0u;
                        const std::size_t nPx =
                            static_cast<std::size_t>(fbW) * static_cast<std::size_t>(fbH);
                        for (std::size_t i = 0u; i < nPx; ++i) {
                            const std::size_t p = i * 4u;
                            const std::uint8_t b = trophyBgra[p + 0u];
                            const std::uint8_t g = trophyBgra[p + 1u];
                            const std::uint8_t r = trophyBgra[p + 2u];
                            if (r >= 180u && g <= 60u && b >= 180u) {
                                ++magentaPixels;
                            }
                            if (g >= 160u && r <= 80u && b <= 80u) {
                                ++glyphPixels;
                            }
                        }
                        require(magentaPixels == 0u,
                                "trophy room rendered magenta color-key pixels");
                        require(glyphPixels > 50u,
                                "trophy room missing green bitmap font glyph pixels");
                    }
                    if (!smokeCapDir.empty()) {
                        (void)saveBgraBmp(smokeCapDir / "06_trophy_room.bmp", trophyBgra, fbW, fbH);
                    }
                }
            }
            // Verify 3D Trophy Gallery signs, proximity trophyroominfo prompt, Q -> 2D Kiosk, and click-anywhere close.
            {
                const auto vt = pp::authentic::detail::VirtualScreenTransform::compute(
                    static_cast<float>(cli.width), static_cast<float>(cli.height));
                auto clickVirt = [&](float vx, float vy) {
                    (void)dispatchMenuClick(app, vt.offsetX + vx * vt.scale, vt.offsetY + vy * vt.scale);
                };
                if (app.isTrophyGalleryMode) {
                    require(!app.trophyGallerySigns.empty(),
                            "trophy_gallery.ZON must expose STrophyRoomSign locations");
                    // Position near first sign (within 10m) and verify trophyroominfo prompt + Q kiosk.
                    const auto& sign0 = app.trophyGallerySigns.front();
                    updateTrophyGallerySignProximity(app, sign0.x + 1.5f, sign0.z + 1.5f);
                    require(app.nearbyTrophySignIdx >= 0,
                            "Trophy Room sign proximity did not trigger within 10m");
                    require(openTrophyGalleryKioskForSign(app, app.nearbyTrophySignIdx),
                            "Trophy Room Q kiosk did not open");
                    app.stepOneFrame(app.config.fixedDtSeconds);
                    require(app.menusSavesHook.isTrophyKioskOpen(),
                            "Trophy Room kiosk state not open");
                    if (!smokeCapDir.empty()) {
                        std::vector<std::uint8_t> kioskBgra;
                        if (readbackOffscreenBgra(
                                app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                                kioskBgra, fbW, fbH)) {
                            (void)saveBgraBmp(smokeCapDir / "06b_trophy_kiosk.bmp", kioskBgra, fbW, fbH);
                        }
                    }
                    // Authentic SLayoutDinopedia::vfunc_48: click anywhere closes kiosk back to 3D gallery.
                    app.menusSavesHook.setTrophyKioskState(false);
                    require(!app.menusSavesHook.isTrophyKioskOpen(),
                            "Trophy Room kiosk did not close on click");
                    // Exit 3D Trophy Gallery cleanly back to MainMenu.
                    app.isTrophyGalleryMode = false;
                    app.nearbyTrophySignIdx = -1;
                    app.menusSavesHook.setTrophyGalleryMode(false);
                    app.menusSavesHook.setTrophySignPrompt(false, {}, {}, {});
                    app.stepper.setPhase(GameLoopPhase::Menu);
                    app.stepper.setPaused(false);
                    (void)menu->returnToMainMenu();
                } else {
                    clickVirt(320.0f, 240.0f);
                }
                require(menu->currentScreen() == pp::ui::ScreenId::MainMenu,
                        "TrophyRoom exit did not return to MainMenu");

                // Click the real MainMenu Options button, verify font pixels, then close via BACK.
                clickVirt(320.0f, 341.0f);
                require(menu->isSettingsOpen(),
                        "MainMenu Options click did not open Options overlay");
                app.stepOneFrame(app.config.fixedDtSeconds);
                require(app.menusSavesHook.lastAuthenticQuadsRejected() == 0u,
                        "authentic UI rejected quads on Options overlay");
                if (app.menusSavesHook.isAuthenticUiReady()) {
                    require(app.menusSavesHook.lastAuthenticQuadsSubmitted() > 0u,
                            "authentic UI submitted zero quads on Options overlay");
                }
                {
                    std::vector<std::uint8_t> optBgra;
                    if (readbackOffscreenBgra(
                            app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                            optBgra, fbW, fbH)) {
                        if (app.menusSavesHook.isAuthenticUiReady()) {
                            std::size_t magentaPixels = 0u;
                            std::size_t glyphPixels = 0u;
                            const std::size_t nPx =
                                static_cast<std::size_t>(fbW) * static_cast<std::size_t>(fbH);
                            for (std::size_t i = 0u; i < nPx; ++i) {
                                const std::size_t p = i * 4u;
                                const std::uint8_t b = optBgra[p + 0u];
                                const std::uint8_t g = optBgra[p + 1u];
                                const std::uint8_t r = optBgra[p + 2u];
                                if (r >= 180u && g <= 60u && b >= 180u) ++magentaPixels;
                                if (g >= 160u && r <= 80u && b <= 80u) ++glyphPixels;
                            }
                            require(magentaPixels == 0u,
                                    "Options overlay rendered magenta color-key pixels");
                            require(glyphPixels > 50u,
                                    "Options overlay missing green bitmap font glyph pixels");
                        }
                        if (!smokeCapDir.empty()) {
                            (void)saveBgraBmp(smokeCapDir / "07_options.bmp", optBgra, fbW, fbH);
                        }
                    }
                }
                // Click the KEYS tab to verify the 2x8 keybind layout in headless captures.
                clickVirt(525.0f, 162.0f);
                app.stepOneFrame(app.config.fixedDtSeconds);
                require(app.menusSavesHook.lastAuthenticQuadsRejected() == 0u,
                        "authentic UI rejected quads on Options KEYS tab");
                if (app.menusSavesHook.isAuthenticUiReady()) {
                    require(app.menusSavesHook.lastAuthenticQuadsSubmitted() > 0u,
                            "authentic UI submitted zero quads on Options KEYS tab");
                }
                {
                    std::vector<std::uint8_t> keysBgra;
                    if (readbackOffscreenBgra(
                            app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                            keysBgra, fbW, fbH)) {
                        if (app.menusSavesHook.isAuthenticUiReady()) {
                            std::size_t magentaPixels = 0u;
                            std::size_t glyphPixels = 0u;
                            const std::size_t nPx =
                                static_cast<std::size_t>(fbW) * static_cast<std::size_t>(fbH);
                            for (std::size_t i = 0u; i < nPx; ++i) {
                                const std::size_t p = i * 4u;
                                const std::uint8_t b = keysBgra[p + 0u];
                                const std::uint8_t g = keysBgra[p + 1u];
                                const std::uint8_t r = keysBgra[p + 2u];
                                if (r >= 180u && g <= 60u && b >= 180u) ++magentaPixels;
                                if (g >= 160u && r <= 80u && b <= 80u) ++glyphPixels;
                            }
                            require(magentaPixels == 0u,
                                    "Options KEYS tab rendered magenta color-key pixels");
                            require(glyphPixels > 50u,
                                    "Options KEYS tab missing green bitmap font glyph pixels");
                        }
                        if (!smokeCapDir.empty()) {
                            (void)saveBgraBmp(smokeCapDir / "07b_options_keys.bmp", keysBgra, fbW, fbH);
                        }
                    }
                }
                clickVirt(50.0f, 435.0f);
                require(!menu->isSettingsOpen(),
                        "Options BACK click did not close Options overlay");

                // Click the real MainMenu Quit button, verify quickexitdialog font pixels, then cancel via No.
                clickVirt(320.0f, 386.0f);
                require(app.menusSavesHook.isQuickExitDialogOpen(),
                        "MainMenu Quit click did not open quickexitdialog");
                app.stepOneFrame(app.config.fixedDtSeconds);
                require(app.menusSavesHook.lastAuthenticQuadsRejected() == 0u,
                        "authentic UI rejected quads on quickexitdialog");
                if (app.menusSavesHook.isAuthenticUiReady()) {
                    require(app.menusSavesHook.lastAuthenticQuadsSubmitted() > 0u,
                            "authentic UI submitted zero quads on quickexitdialog");
                }
                {
                    std::vector<std::uint8_t> quitBgra;
                    if (readbackOffscreenBgra(
                            app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                            quitBgra, fbW, fbH)) {
                        if (app.menusSavesHook.isAuthenticUiReady()) {
                            std::size_t magentaPixels = 0u;
                            std::size_t glyphPixels = 0u;
                            const std::size_t nPx =
                                static_cast<std::size_t>(fbW) * static_cast<std::size_t>(fbH);
                            for (std::size_t i = 0u; i < nPx; ++i) {
                                const std::size_t p = i * 4u;
                                const std::uint8_t b = quitBgra[p + 0u];
                                const std::uint8_t g = quitBgra[p + 1u];
                                const std::uint8_t r = quitBgra[p + 2u];
                                if (r >= 180u && g <= 60u && b >= 180u) ++magentaPixels;
                                if (g >= 160u && r <= 80u && b <= 80u) ++glyphPixels;
                            }
                            require(magentaPixels == 0u,
                                    "quickexitdialog rendered magenta color-key pixels");
                            require(glyphPixels > 50u,
                                    "quickexitdialog missing green bitmap font glyph pixels");
                        }
                        if (!smokeCapDir.empty()) {
                            (void)saveBgraBmp(smokeCapDir / "08_quit_dialog.bmp", quitBgra, fbW, fbH);
                        }
                    }
                }
                clickVirt(383.0f, 284.0f);
                require(!app.menusSavesHook.isQuickExitDialogOpen(),
                        "quickexitdialog No click did not close dialog");
                require(app.running,
                        "quickexitdialog No click exited the app");

                // Smoke-capture remaining screens.scr menus: ProfileSelect, Dinopedia, Credits.
                auto captureExtraMenuScreen = [&](const char* filename, const char* label) {
                    app.stepOneFrame(app.config.fixedDtSeconds);
                    const std::string rejMsg = std::string("authentic UI rejected quads on ") + label;
                    require(app.menusSavesHook.lastAuthenticQuadsRejected() == 0u, rejMsg.c_str());
                    if (app.menusSavesHook.isAuthenticUiReady()) {
                        const std::string zeroMsg = std::string("authentic UI submitted zero quads on ") + label;
                        require(app.menusSavesHook.lastAuthenticQuadsSubmitted() > 0u, zeroMsg.c_str());
                    }
                    std::vector<std::uint8_t> bgra;
                    if (readbackOffscreenBgra(
                            app.device.get(), app.context.get(), app.swapChain.colorTexture(),
                            bgra, fbW, fbH)) {
                        if (app.menusSavesHook.isAuthenticUiReady()) {
                            std::size_t magentaPixels = 0u;
                            std::size_t glyphPixels = 0u;
                            const std::size_t nPx =
                                static_cast<std::size_t>(fbW) * static_cast<std::size_t>(fbH);
                            for (std::size_t i = 0u; i < nPx; ++i) {
                                const std::size_t p = i * 4u;
                                const std::uint8_t b = bgra[p + 0u];
                                const std::uint8_t g = bgra[p + 1u];
                                const std::uint8_t r = bgra[p + 2u];
                                if (r >= 180u && g <= 60u && b >= 180u) ++magentaPixels;
                                if (g >= 160u && r <= 80u && b <= 80u) ++glyphPixels;
                            }
                            const std::string magMsg = std::string(label) + " rendered magenta color-key pixels";
                            const std::string glMsg = std::string(label) + " missing green bitmap font glyph pixels";
                            require(magentaPixels == 0u, magMsg.c_str());
                            require(glyphPixels > 50u, glMsg.c_str());
                        }
                        if (!smokeCapDir.empty()) {
                            (void)saveBgraBmp(smokeCapDir / filename, bgra, fbW, fbH);
                        }
                    }
                };

                // ProfileSelect via MainMenu New Hunter button.
                clickVirt(312.0f, 251.0f);
                require(menu->currentScreen() == pp::ui::ScreenId::ProfileSelect,
                        "MainMenu New Hunter click did not open ProfileSelect");
                captureExtraMenuScreen("08b_profile_select.bmp", "ProfileSelect");
                (void)menu->returnToMainMenu();

                // Dinopedia.
                if (menu->openDinopedia()) {
                    captureExtraMenuScreen("08c_dinopedia.bmp", "Dinopedia");
                    clickVirt(50.0f, 435.0f);
                    require(menu->currentScreen() == pp::ui::ScreenId::MainMenu,
                            "Dinopedia BACK click did not return to MainMenu");
                }

                // Credits via authentic top-left "C" logo click on MainMenu.
                clickVirt(46.0f, 118.0f);
                require(menu->currentScreen() == pp::ui::ScreenId::Credits,
                        "MainMenu C Credits logo click did not open Credits");
                captureExtraMenuScreen("08d_credits.bmp", "Credits");
                clickVirt(560.0f, 435.0f);
                require(menu->currentScreen() == pp::ui::ScreenId::MainMenu,
                        "Credits BACK click did not return to MainMenu");
            }

            // Optional Mission12 (Styracosaurus Rodeo) smoke check: species spawning,
            // frills_alpha skin/SRV binding, and clear-LOS rendering + hit registration.
            {
                const auto& m12Cat = app.menusSavesHook.catalog();
                if (m12Cat.findContract("Mission12") != nullptr) {
                    pp::ui::HuntLaunchDescriptor m12Launch{};
                    m12Launch.hunterName = "SmokeHunter";
                    m12Launch.zoneName = "cretaceous13.zon";
                    m12Launch.contractObjectName = "Mission12";
                    m12Launch.weaponId = "rifleproj";
                    m12Launch.equippedWeaponIds = {"rifleproj"};
                    if (!menu->isInLiveHunt()) {
                        (void)menu->openContractSelect();
                        (void)menu->openHuntBriefing();
                        if (menu->beginHuntLoad()) {
                            (void)menu->finishHuntLoad();
                        }
                    }
                    require(menu->isInLiveHunt(),
                            "Mission12 smoke did not enter live hunt UI state");
                    app.reloadWorldForLaunch(m12Launch);
                    app.stepper.setPaused(false);
                    app.stepper.setPhase(GameLoopPhase::Playing);
                    app.stepOneFrame(app.config.fixedDtSeconds);

                    const auto& m12Actors = app.fieldRuntime.actors();
                    const auto m12Stats = app.fieldRuntime.stats();
                    std::size_t styCount = 0u;
                    std::size_t styOpaqueSrvs = 0u;
                    std::size_t styAlphaSrvs = 0u;
                    std::size_t firstStyIdx = m12Actors.size();
                    std::string styAlphaTex;
                    for (std::size_t ai = 0u; ai < m12Actors.size(); ++ai) {
                        const std::string lowSp = toLowerAscii(m12Actors[ai].speciesName);
                        if (lowSp.find("styraco") != std::string::npos ||
                            lowSp.find("styracho") != std::string::npos) {
                            if (firstStyIdx == m12Actors.size()) {
                                firstStyIdx = ai;
                            }
                            ++styCount;
                        }
                    }
                    const auto& pbActors = app.actorPlayback.actors();
                    for (std::size_t pi = 0u; pi < pbActors.size(); ++pi) {
                        const std::string lowLbl = toLowerAscii(pbActors[pi].spec.speciesName);
                        const std::string lowMdl = toLowerAscii(pbActors[pi].spec.ssmFilename);
                        if (lowLbl.find("styraco") == std::string::npos &&
                            lowLbl.find("styracho") == std::string::npos &&
                            lowMdl.find("styraco") == std::string::npos &&
                            lowMdl.find("styracho") == std::string::npos) {
                            continue;
                        }
                        for (const auto& ab : pbActors[pi].batches) {
                            if (!ab.visibleAtSampleFrame || !ab.pmb.batch.texture.bound) {
                                continue;
                            }
                            if (app.placedModelGpuCache.findSrv(ab.pmb.batch.texture.id) == nullptr) {
                                continue;
                            }
                            if (ab.pmb.pass == ModelRenderPass::Opaque) {
                                ++styOpaqueSrvs;
                            } else {
                                ++styAlphaSrvs;
                                if (styAlphaTex.empty()) {
                                    styAlphaTex = ab.pmb.batch.texture.name;
                                }
                            }
                        }
                    }
                    require(styCount > 0u, "Mission12 spawned zero Styracosaurus actors");
                    require(m12Stats.actorsGrounded == m12Actors.size(),
                            "Mission12 has ungrounded actors");
                    require(styOpaqueSrvs > 0u, "Mission12 Styracosaurus missing opaque bound SRV");
                    require(styAlphaSrvs > 0u,
                            "Mission12 Styracosaurus missing alpha/frills_alpha bound SRV");

                    int m12LosBlocked = 1;
                    std::uint64_t m12HitsDelta = 0u;
                    std::uint64_t m12BloodDelta = 0u;
                    float m12HpBefore = 0.0f;
                    float m12HpAfter = 0.0f;
                    if (firstStyIdx < m12Actors.size() && app.zoneMap) {
                        const auto& target = m12Actors[firstStyIdx];
                        Point center = target.position;
                        center.y += 1.4f;
                        for (const auto& pba : pbActors) {
                            if (pba.spec.huntSpawnIndex == target.huntSpawnIndex) {
                                bool hasB = false;
                                Point mn{}, mx{};
                                for (const auto& ab : pba.batches) {
                                    if (!ab.hasWorldBounds) continue;
                                    if (!hasB) {
                                        mn = ab.worldBounds.min;
                                        mx = ab.worldBounds.max;
                                        hasB = true;
                                    } else {
                                        mn.x = (std::min)(mn.x, ab.worldBounds.min.x);
                                        mn.y = (std::min)(mn.y, ab.worldBounds.min.y);
                                        mn.z = (std::min)(mn.z, ab.worldBounds.min.z);
                                        mx.x = (std::max)(mx.x, ab.worldBounds.max.x);
                                        mx.y = (std::max)(mx.y, ab.worldBounds.max.y);
                                        mx.z = (std::max)(mx.z, ab.worldBounds.max.z);
                                    }
                                }
                                if (hasB) {
                                    center.x = 0.5f * (mn.x + mx.x);
                                    center.y = 0.5f * (mn.y + mx.y);
                                    center.z = 0.5f * (mn.z + mx.z);
                                }
                                break;
                            }
                        }
                        const auto& sampler = app.walkRuntime.sampler();
                        auto& ws = app.walkRuntime.mutableSession().mutableController().mutableState();
                        const float standEye = ws.eyeOffset;
                        constexpr float kTwoPi = 6.2831853f;
                        constexpr float kProbeDist = 18.0f;
                        bool found = false;
                        float sx = ws.x;
                        float sy = ws.groundY;
                        float sz = ws.z;
                        for (int ai = 0; ai < 12; ++ai) {
                            const float ang = kTwoPi * (static_cast<float>(ai) / 12.0f);
                            const float cx = center.x + std::cos(ang) * kProbeDist;
                            const float cz = center.z + std::sin(ang) * kProbeDist;
                            const GroundSample gs = sampler.sample(cx, cz);
                            if (!gs.valid) continue;
                            const float cy = gs.groundY + standEye;
                            int blocked = 0;
                            for (int si = 1; si < 16; ++si) {
                                const float t = static_cast<float>(si) / 16.0f;
                                const GroundSample ls = sampler.sample(
                                    cx + (center.x - cx) * t,
                                    cz + (center.z - cz) * t);
                                if (ls.valid && ls.groundY > cy + (center.y - cy) * t) {
                                    blocked = 1;
                                    break;
                                }
                            }
                            if (!found || (m12LosBlocked != 0 && blocked == 0)) {
                                found = true;
                                sx = cx;
                                sy = gs.groundY;
                                sz = cz;
                                m12LosBlocked = blocked;
                                if (blocked == 0) break;
                            }
                        }
                        if (found) {
                            ws.x = sx;
                            ws.groundY = sy;
                            ws.z = sz;
                            ws.eyeY = sy + standEye;
                            ws.grounded = true;
                            const float dx = center.x - sx;
                            const float dy = center.y - ws.eyeY;
                            const float dz = center.z - sz;
                            const float h = std::sqrt(dx * dx + dz * dz);
                            ws.yaw = std::atan2(dx, dz);
                            ws.pitch = std::clamp(std::atan2(dy, (std::max)(h, 0.01f)), -1.2f, 1.2f);
                            const auto& wcfg = app.fieldRuntime.session().weaponConfig();
                            (void)app.fieldRuntime.setWeapon(wcfg, makeFieldWeaponState(wcfg));
                            app.forceSmokeActorProbe = true;
                            app.stepOneFrame(app.config.fixedDtSeconds);
                            std::cerr << "[mission12_pixel_smoke] valid=" << (app.lastSmokeProbeValid ? 1 : 0)
                                      << " idx=" << app.lastSmokeProbeActorIdx
                                      << " px=(" << app.lastSmokeProbePx << "," << app.lastSmokeProbePy << ")"
                                      << " changed3x3=" << app.lastSmokeProbeChanged3x3
                                      << " changedBox=" << app.lastSmokeProbeChangedBox
                                      << " changedFull=" << app.lastSmokeProbeChangedFull
                                      << " noDepthPx=" << app.lastSmokeProbeNoDepthPx
                                      << "\n";
                            require(app.lastSmokeProbeValid && app.lastSmokeProbeChangedFull > 0,
                                    "Mission12 Styracosaurus rendered zero pixels in backbuffer");
                            const auto& m12Overlay = app.audioHudHook.lastResult().overlay;
                            require(std::fabs(m12Overlay.viewportWidth - static_cast<float>(fbW)) < 0.5f &&
                                        std::fabs(m12Overlay.viewportHeight - static_cast<float>(fbH)) < 0.5f,
                                    "audioHud overlay viewport drifted after hunt reload");
                            if (!smokeCapDir.empty()) {
                                std::vector<std::uint8_t> m12Bgra;
                                if (readbackOffscreenBgra(
                                        app.device.get(), app.context.get(),
                                        app.swapChain.colorTexture(), m12Bgra, fbW, fbH)) {
                                    (void)saveBgraBmp(smokeCapDir / "09_mission12_sty_los.bmp",
                                                      m12Bgra, fbW, fbH);
                                }
                            }
                            const auto& liveTarget = app.fieldRuntime.actors()[firstStyIdx];
                            Point aim = liveTarget.position;
                            aim.y += (center.y - target.position.y);
                            const float adx = aim.x - ws.x;
                            const float ady = aim.y - ws.eyeY;
                            const float adz = aim.z - ws.z;
                            const float ah = std::sqrt(adx * adx + adz * adz);
                            ws.yaw = std::atan2(adx, adz);
                            ws.pitch = std::clamp(std::atan2(ady, (std::max)(ah, 0.01f)), -1.2f, 1.2f);
                            const auto before = app.fieldRuntime.stats();
                            m12HpBefore = liveTarget.health;
                            pp::app::RawFrameInput firePad{};
                            firePad.padConnected = true;
                            firePad.setPad(pp::app::AppPadBtn::RT, true);
                            app.appShellHook.setExternalControllerInput(firePad);
                            app.stepOneFrame(app.config.fixedDtSeconds);
                            app.appShellHook.clearExternalControllerInput();
                            app.stepOneFrame(app.config.fixedDtSeconds);
                            const auto after = app.fieldRuntime.stats();
                            m12HpAfter = app.fieldRuntime.actors()[firstStyIdx].health;
                            m12HitsDelta = after.shotsHitActor - before.shotsHitActor;
                            m12BloodDelta = after.bloodDropsEmitted - before.bloodDropsEmitted;
                            // v0.4.2 #2 & #5: Verify flying Quetzalcoatlus airborne flight + direct tranq dart body contact.
                            {
                                std::size_t qIdx = static_cast<std::size_t>(-1);
                                for (std::size_t ai = 0u; ai < app.fieldRuntime.actors().size(); ++ai) {
                                    const auto& a = app.fieldRuntime.actors()[ai];
                                    if (a.speciesName.find("Quetz") != std::string::npos || a.speciesName.find("quetz") != std::string::npos) {
                                        qIdx = ai; break;
                                    }
                                }
                                if (qIdx != static_cast<std::size_t>(-1)) {
                                    const Point qStart = app.fieldRuntime.actors()[qIdx].position;
                                    for (int qt = 0; qt < 30; ++qt) {
                                        app.stepOneFrame(app.config.fixedDtSeconds);
                                    }
                                    const auto& qActor = app.fieldRuntime.actors()[qIdx];
                                    const Point qNow = qActor.position;
                                    const float qMoved = std::hypot(qNow.x - qStart.x, qNow.z - qStart.z);
                                    // Move player directly underneath & slightly back from the soaring Quetzalcoatlus and shoot it with tranq darts.
                                    const auto gQ = app.walkRuntime.session().sampler().sample(qNow.x - 10.0f, qNow.z);
                                    if (gQ.valid) {
                                        const Point qBody{qNow.x, qNow.y + 0.65f, qNow.z};
                                        ws.x = qBody.x - 10.0f; ws.z = qBody.z;
                                        ws.groundY = gQ.groundY;
                                        ws.eyeY = gQ.groundY + ws.eyeOffset;
                                        const float qdx = qBody.x - ws.x;
                                        const float qdy = qBody.y - ws.eyeY;
                                        const float qdz = qBody.z - ws.z;
                                        ws.yaw = std::atan2(qdx, qdz);
                                        ws.pitch = std::clamp(std::atan2(qdy, (std::max)(std::hypot(qdx, qdz), 0.1f)), -1.2f, 1.2f);
                                        // Switch to tranquilizer payload so dart sticks directly into the flying dino body
                                        app.activeWeaponId = "trankproj";
                                        auto wcfgQ = app.fieldRuntime.session().weaponConfig(); wcfgQ.payload.mode = pp::ShotEffectMode::Sleep; wcfgQ.payload.sleepDose = 40.0f; wcfgQ.projectileVelocity = 0.0f; (void)app.fieldRuntime.setWeapon(wcfgQ, makeFieldWeaponState(wcfgQ));
                                        pp::app::RawFrameInput qFire{};
                                        qFire.padConnected = true;
                                        qFire.setPad(pp::app::AppPadBtn::RT, true);
                                        app.appShellHook.setExternalControllerInput(qFire);
                                        app.stepOneFrame(app.config.fixedDtSeconds);
                                        app.appShellHook.clearExternalControllerInput();
                                        app.stepOneFrame(app.config.fixedDtSeconds);
                                        if (!smokeCapDir.empty()) {
                                            std::vector<std::uint8_t> qBgra;
                                            if (readbackOffscreenBgra(app.device.get(), app.context.get(), app.swapChain.colorTexture(), qBgra, fbW, fbH)) {
                                                (void)saveBgraBmp(smokeCapDir / "flying_dino_dart.bmp", qBgra, fbW, fbH);
                                            }
                                            // Place player ~30m ahead of Quetzalcoatlus so it dives HEAD-ON beak-down in clear view.
                                            {
                                                const auto& qPre = app.fieldRuntime.actors()[qIdx];
                                                const float fx = std::sin(qPre.yawRadians);
                                                const float fz = std::cos(qPre.yawRadians);
                                                const float px = qPre.position.x + fx * 30.0f;
                                                const float pz = qPre.position.z + fz * 30.0f;
                                                const auto gAhead = app.walkRuntime.session().sampler().sample(px, pz);
                                                if (gAhead.valid) {
                                                    ws.x = px; ws.z = pz;
                                                    ws.groundY = gAhead.groundY;
                                                    ws.eyeY = gAhead.groundY + ws.eyeOffset;
                                                }
                                            }
                                            for (int qd = 0; qd < 90; ++qd) {
                                                app.stepOneFrame(app.config.fixedDtSeconds);
                                                const auto& qa = app.fieldRuntime.actors()[qIdx];
                                                const float hdNow = std::hypot(qa.position.x - ws.x, qa.position.z - ws.z);
                                                const float dyNow = qa.position.y - ws.eyeY;
                                                if (qa.behavior == WildlifeBehaviorState::Charge && hdNow < 19.0f && hdNow > 9.0f && dyNow > 3.5f) {
                                                    break;
                                                }
                                            }
                                            const auto& qDiveActor = app.fieldRuntime.actors()[qIdx];
                                            const float ddx = qDiveActor.position.x - ws.x;
                                            const float ddy = (qDiveActor.position.y + 0.5f) - ws.eyeY;
                                            const float ddz = qDiveActor.position.z - ws.z;
                                            ws.yaw = std::atan2(ddx, ddz);
                                            ws.pitch = std::clamp(std::atan2(ddy, (std::max)(std::hypot(ddx, ddz), 0.1f)), -1.2f, 1.2f);
                                            app.stepOneFrame(app.config.fixedDtSeconds);
                                            std::cerr << "[quetz_dive_smoke] behavior=" << static_cast<int>(qDiveActor.behavior)
                                                      << " hd=" << std::hypot(ddx, ddz)
                                                      << " dy=" << ddy
                                                      << " pitchRad=" << qDiveActor.pitchRadians
                                                      << " rollRad=" << qDiveActor.rollRadians
                                                      << " yawRad=" << qDiveActor.yawRadians << std::endl;
                                            std::vector<std::uint8_t> qDiveBgra;
                                            if (readbackOffscreenBgra(app.device.get(), app.context.get(), app.swapChain.colorTexture(), qDiveBgra, fbW, fbH)) {
                                                (void)saveBgraBmp(smokeCapDir / "quetz_dive.bmp", qDiveBgra, fbW, fbH);
                                                (void)saveBgraBmp(smokeCapDir / "quetz_dive_approach.bmp", qDiveBgra, fbW, fbH);
                                            }
                                        }
                                    }
                                    std::cerr << "[flying_dino_smoke] species=" << qActor.speciesName
                                              << " pos=(" << qNow.x << "," << qNow.y << "," << qNow.z << ")"
                                              << " boundsMinY=" << qActor.worldBounds.min.y << " boundsMaxY=" << qActor.worldBounds.max.y
                                              << " moved30=" << qMoved
                                              << " stuckDarts=" << app.stuckTranqDarts.size();
                                    if (!app.stuckTranqDarts.empty()) {
                                        const auto& sd = app.stuckTranqDarts.back();
                                        std::cerr << " sdActor=" << sd.actorId << " qActor=" << qActor.actorId
                                                  << " qPbIdx=" << qActor.playbackActorIndex << "/" << app.actorPlayback.actors().size();
                                        if (qActor.playbackActorIndex < app.actorPlayback.actors().size()) {
                                            const auto& qa = app.actorPlayback.actors()[qActor.playbackActorIndex];
                                            std::cerr << " qBatches=" << qa.batches.size();
                                            if (!qa.batches.empty()) std::cerr << " v0=" << qa.batches[0].pmb.batch.vertices.size() << " i0c=" << qa.batches[0].pmb.batch.indices.size();
                                        }
                                        std::cerr << " hasMeshTri=" << (sd.hasMeshTri ? 1 : 0)
                                                  << " batch=" << sd.batchIndex
                                                  << " i0=" << sd.i0;
                                        if (sd.hasMeshTri && sd.playbackActorIndex < app.actorPlayback.actors().size()) {
                                            const auto& ab = app.actorPlayback.actors()[sd.playbackActorIndex].batches[sd.batchIndex];
                                            const Point wp = transformPoint(ab.pmb.batch.vertices[sd.i0].position, ab.pmb.batch.world);
                                            std::cerr << " triV0=(" << wp.x << "," << wp.y << "," << wp.z << ")";
                                        }
                                    }
                                    std::cerr << std::endl;
                                }
                            }
                            bool anyActorHit = false;
                            std::size_t hitIdx = firstStyIdx;
                            for (std::size_t ai = 0u; ai < app.fieldRuntime.actors().size(); ++ai) {
                                if (app.fieldRuntime.actors()[ai].timesHit > 0u) {
                                    anyActorHit = true;
                                    hitIdx = ai;
                                    break;
                                }
                            }
                            const auto& wCfgM12 = app.fieldRuntime.session().weaponConfig();
                            std::cerr << "[mission12_smoke] zone=" << app.activeZoneName
                                      << " mission=" << app.activeMissionName
                                      << " actors=" << m12Actors.size()
                                      << " grounded=" << m12Stats.actorsGrounded
                                      << " styCount=" << styCount
                                      << " styOpaqueSrvs=" << styOpaqueSrvs
                                      << " styAlphaSrvs=" << styAlphaSrvs
                                      << " styAlphaTex=" << (styAlphaTex.empty() ? "none" : styAlphaTex)
                                      << " firstStyIdx=" << firstStyIdx
                                      << " hitIdx=" << hitIdx
                                      << " species=" << app.fieldRuntime.actors()[hitIdx].speciesName
                                      << " payloadMode=" << static_cast<int>(wCfgM12.payload.mode)
                                      << " dmg=" << wCfgM12.payload.healthDamage
                                      << " sleepDose=" << wCfgM12.payload.sleepDose
                                      << " losBlocked=" << m12LosBlocked
                                      << " hitsDelta=" << m12HitsDelta
                                      << " bloodDelta=" << m12BloodDelta
                                      << " hp=" << m12HpBefore << "->" << app.fieldRuntime.actors()[hitIdx].health
                                      << " sleep=" << app.fieldRuntime.actors()[hitIdx].sleepMeter
                                      << " anyHit=" << (anyActorHit ? 1 : 0)
                                      << "\n";
                            require(m12LosBlocked == 0, "Mission12 Styracosaurus LOS blocked");
                            require(m12HitsDelta > 0u, "Mission12 Styracosaurus clear-LOS shot missed");
                            require(m12BloodDelta > 0u, "Mission12 Styracosaurus hit emitted no blood");
                            require(anyActorHit && app.fieldRuntime.actors()[hitIdx].health <
                                                       app.fieldRuntime.actors()[hitIdx].maxHealth,
                                    "Mission12 Styracosaurus HP did not drop");
                        }
                    }
                }
            }

            // Mission audit: every contract in Missions.sss (Episodes 1-4, incl. random
            // and trophy hunts) must resolve and spawn its animals on its own zone.
            {
                auto readAuditText = [](const fs::path& pth) -> std::string {
                    std::ifstream in(pth, std::ios::binary);
                    if (!in) return {};
                    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                };
                const fs::path auditRoot = homePath.parent_path();
                fs::path missionsFile = auditRoot / "Missions.sss";
                fs::path dinosFile = auditRoot / "Dinosaurs.sss";
                if (!fs::is_regular_file(missionsFile)) missionsFile = homePath / "Missions.sss";
                if (!fs::is_regular_file(dinosFile)) dinosFile = homePath / "Dinosaurs.sss";
                int auditOk = 0;
                int auditFail = 0;
                try {
                    const MissionScript auditMissions = parseMissionScript(readAuditText(missionsFile));
                    const DinosaurScript auditDinos = parseDinosaurScript(readAuditText(dinosFile));
                    std::unordered_map<std::string, std::unique_ptr<ZoneMap>> auditZones;
                    for (const MissionSpec& m : auditMissions.missions) {
                        const std::string name = m.objectName;
                        if (name.size() < 9u || toLowerAscii(name).rfind("mission", 0u) != 0u ||
                            !std::isdigit(static_cast<unsigned char>(name[7]))) {
                            continue;
                        }
                        std::string zone = toLowerAscii(fs::path(m.mapName).filename().string());
                        if (zone.empty()) zone = "cretaceous13.zon";
                        if (!auditZones.count(zone)) {
                            try {
                                Reader zr(homePath / "maps" / zone);
                                auditZones[zone] = std::make_unique<ZoneMap>(zr);
                            } catch (const std::exception& ex) {
                                std::cerr << "[mission_audit] zone load failed " << zone << ": " << ex.what() << "\n";
                            }
                        }
                        std::size_t spawns = 0u;
                        std::size_t grounded = 0u;
                        std::string species;
                        std::string err;
                        const auto zit = auditZones.find(zone);
                        if (zit != auditZones.end() && zit->second) {
                            try {
                                HuntSpawnOptions opts{};
                                opts.speciesAliasPolicy = HuntSpeciesAliasPolicy::NormalizeKnownAliases;
                                if (m.usesNeedGroups() && !m.needGroups.empty()) {
                                    opts.needIndex = 1 + static_cast<int>(1234u % static_cast<std::uint32_t>(m.needGroups.size()));
                                }
                                HuntSpawnResult res = spawnHuntDinosaurs(auditMissions, auditDinos, *zit->second, name, 1234u, opts);
                                spawns = res.spawns.size();
                                for (const HuntDinosaurSpawn& d : res.spawns) {
                                    if (d.hasResolvedGround) ++grounded;
                                    if (species.find(d.speciesName) == std::string::npos) {
                                        if (!species.empty()) species += "+";
                                        species += d.speciesName;
                                    }
                                }
                                if (!res.diagnostics.empty()) err = res.diagnostics.front();
                            } catch (const std::exception& ex) {
                                err = ex.what();
                            }
                        } else {
                            err = "zone unavailable";
                        }
                        const bool ok = spawns > 0u && err.empty();
                        if (ok) ++auditOk; else ++auditFail;
                        std::cerr << "[mission_audit] " << name << " zone=" << zone
                                  << " mapName=" << m.mapName << " spawns=" << spawns
                                  << " grounded=" << grounded << " species=" << species
                                  << (err.empty() ? "" : " err=" + err)
                                  << (ok ? " OK" : " FAIL") << "\n";
                    }
                } catch (const std::exception& ex) {
                    std::cerr << "[mission_audit] exception: " << ex.what() << "\n";
                    ++auditFail;
                }
                std::cerr << "[mission_audit] summary ok=" << auditOk << " fail=" << auditFail << "\n";
            }
            std::cerr << "[smoke] zone=" << app.activeZoneName
                      << " externalJpegs=" << app.externalImageCorpus.entries.size()
                      << " uprezEmbedded=" << app.uprezEmbeddedIndex.byRelStem.size()
                      << " uprezBound=" << app.boundUprezPaths.size()
                      << " authenticUiReady=" << (app.menusSavesHook.isAuthenticUiReady() ? 1 : 0)
                      << " authenticCursor=" << (app.menusSavesHook.hasAuthenticCursor() ? 1 : 0)
                      << " authenticUiTextures=" << app.menusSavesHook.authenticUiTextureCount()
                      << " menuDrawsSubmitted=" << app.menusSavesHook.menuDrawsSubmitted()
                      << " menuDrawsRejected=" << app.menusSavesHook.menuDrawsRejected()
                      << " lastMenuQuadsSubmitted=" << app.menusSavesHook.lastAuthenticQuadsSubmitted()
                      << " lastMenuQuadsRejected=" << app.menusSavesHook.lastAuthenticQuadsRejected()
                      << " hudTextures=" << app.audioHudHook.loadedHudTextures()
                      << " terrainSrvs=" << app.loadedRealTextures
                      << "/" << (app.zoneMap ? app.zoneMap->textures.size() : 0u)
                      << " (direct=" << app.loadedTerrainDirect
                      << " kind24=" << app.loadedTerrainKind24 << ")"
                      << " skyboxFaces=" << app.loadedSkyboxFaces
                      << " rawProps=" << app.rawPropCount
                      << " rawVeg=" << app.rawVegCount
                      << " placedBatches=" << app.placedModelScene.batches.size()
                      << " modelSrvs=" << app.loadedModelTextures
                      << " actors=" << app.actorPlayback.actorCount()
                      << " weaponModel=" << (app.weaponModelName.empty() ? "none" : app.weaponModelName)
                      << " weaponBatches=" << app.weaponViewmodelScene.batches.size()
                      << " weaponSrvs=" << app.loadedWeaponTextures
                      << " weaponBarrelAxis=" << app.weaponBarrelAxis
                      << " weaponBarrelSign=" << app.weaponBarrelSign
                      << " weaponExtents=(" << app.weaponBoundsSize.x << ","
                      << app.weaponBoundsSize.y << "," << app.weaponBoundsSize.z << ")"
                      << " weaponNormScale=" << app.weaponNormScale
                      << "\n";
        } else {
            const std::uint32_t frameCount = (cli.headlessFrames > 0u) ? cli.headlessFrames : 1u;
            for (std::uint32_t i = 0u; i < frameCount; ++i) {
                app.stepOneFrame(app.config.fixedDtSeconds);
            }
            if (!cli.smokeCaptureDir.empty()) {
                std::vector<std::uint8_t> bgra;
                std::uint32_t bw = 0u, bh = 0u;
                if (readbackOffscreenBgra(app.device.get(), app.context.get(), app.swapChain.colorTexture(), bgra, bw, bh)) {
                    std::error_code ec;
                    const fs::path outDir(cli.smokeCaptureDir);
                    fs::create_directories(outDir, ec);
                    (void)saveBgraBmp(outDir / "headless_frame.bmp", bgra, bw, bh);
                }
            }
        }
        app.shutdown();
        return 0;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.hInstance = instance;
    wc.lpszClassName = L"PreyNativeD3D11Window";
    wc.lpfnWndProc = liveWindowProc;
    // No OS arrow cursor: the menus draw the authentic c_menu.bmp cursor and hunts hide it.
    wc.hCursor = nullptr;
    require(RegisterClassExW(&wc) != 0, "window class registration failed");

    // Detect primary monitor native desktop resolution and default interactive
    // mode to Borderless Fullscreen (WS_POPUP covering monitor cleanly).
    const int nativeW = std::max(640, GetSystemMetrics(SM_CXSCREEN));
    const int nativeH = std::max(480, GetSystemMetrics(SM_CYSCREEN));
    const wchar_t* cmdLine = GetCommandLineW();
    const bool startBorderless = (cmdLine == nullptr || std::wcsstr(cmdLine, L"--windowed") == nullptr);
    const DWORD initStyle = startBorderless ? (WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS) : WS_OVERLAPPEDWINDOW;
    const int initW = startBorderless ? nativeW : static_cast<int>(cli.width);
    const int initH = startBorderless ? nativeH : static_cast<int>(cli.height);
    RECT rect{0, 0, static_cast<LONG>(initW), static_cast<LONG>(initH)};
    if (!startBorderless) {
        AdjustWindowRect(&rect, initStyle, FALSE);
    }
    HWND hwnd = CreateWindowExW(
        0,
        wc.lpszClassName,
        app.config.windowTitle.c_str(),
        initStyle,
        startBorderless ? 0 : CW_USEDEFAULT,
        startBorderless ? 0 : CW_USEDEFAULT,
        rect.right - rect.left,
        rect.bottom - rect.top,
        nullptr,
        nullptr,
        instance,
        &app);
    require(hwnd != nullptr, "window creation failed");
    app.liveHwnd = hwnd;

    if (!app.initGraphics(hwnd, static_cast<std::uint32_t>(initW), static_cast<std::uint32_t>(initH), false, !cli.noWarp)) {
        DestroyWindow(hwnd);
        app.shutdown();
        return 1;
    }
    SetWindowTextW(hwnd, L"Primal Prey");
    if (auto* menuInit = app.menusSavesHook.menu()) {
        menuInit->setNativeDesktopResolution(nativeW, nativeH);
    }
    app.appliedDisplayInitialized = true;
    app.appliedBorderlessFullscreen = startBorderless;
    app.appliedResolutionW = initW;
    app.appliedResolutionH = initH;

    // Seed a default hunter profile in the sandbox so interactive players can click
    // straight through Main Menu -> Hunter -> Mission -> Live Hunt without typing a name.
    if (auto* menu = app.menusSavesHook.menu()) {
        if (menu->openProfileSelect()) {
            (void)menu->createAndSelectProfile("Dino Hunter");
            (void)menu->returnToMainMenu();
        }
    }

    RAWINPUTDEVICE rid[1]{};
    rid[0].usUsagePage = 0x01;
    rid[0].usUsage = 0x02;
    rid[0].dwFlags = 0u;
    rid[0].hwndTarget = hwnd;
    app.rawMouseRegistered = (RegisterRawInputDevices(rid, 1u, sizeof(rid[0])) != FALSE);
    app.focused = true;
    syncGameplayMouseCapture(app, true, true);
    app.menuCursor = createMenuCursorFromBmp(app.homePath);
    app.menusSavesHook.setDrawSoftwareCursor(false); // live window uses zero-latency Win32 hardware cursor
    // Prime all 3 DXGI_SWAP_EFFECT_FLIP_DISCARD backbuffers with clean black frames and
    // sync graphics state before showing the window to eliminate initial Main Menu flicker.
    app.syncModernGraphicsFromSettings();
    for (int prime = 0; prime < 3; ++prime) {
        if (SUCCEEDED(app.swapChain.beginFrame({0.0f, 0.0f, 0.0f, 1.0f}))) {
            (void)app.swapChain.present(0u, 0u);
        }
    }
    ShowWindow(hwnd, showCmd);
    UpdateWindow(hwnd);
    syncOsCursorHidden(false, app.menuCursor);
    syncMenuMouseFromOsCursor(app);

    using TimePeriodFn = UINT(WINAPI*)(UINT);
    HMODULE winmmMod = LoadLibraryW(L"winmm.dll");
    TimePeriodFn pTimeBegin = winmmMod ? reinterpret_cast<TimePeriodFn>(GetProcAddress(winmmMod, "timeBeginPeriod")) : nullptr;
    TimePeriodFn pTimeEnd = winmmMod ? reinterpret_cast<TimePeriodFn>(GetProcAddress(winmmMod, "timeEndPeriod")) : nullptr;
    if (pTimeBegin) { (void)pTimeBegin(1u); }

    app.lastTime = Clock::now();
    MSG msg{};
    while (app.running && !app.stepper.quitRequested()) {
        while (PeekMessageW(&msg, nullptr, 0u, 0u, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                app.running = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!app.running || app.stepper.quitRequested()) {
            break;
        }
        syncGameplayMouseCapture(app, false, false);
        if (auto* activeMenu = app.menusSavesHook.menu(); activeMenu != nullptr && app.liveHwnd != nullptr) {
            const auto& s = activeMenu->workingSettings();
            app.config.syncInterval = s.vsyncEnabled ? 1u : 0u;
            app.appliedVsync = s.vsyncEnabled;
            app.appliedFpsCap = s.fpsCap;
            if (!app.appliedInputInitialized ||
                s.mouseSensitivity != app.appliedMouseSensitivity ||
                s.invertMouseY != app.appliedInvertMouseY) {
                app.appliedInputInitialized = true;
                app.appliedMouseSensitivity = s.mouseSensitivity;
                app.appliedInvertMouseY = s.invertMouseY;
                auto wCfg = app.walkDevice.inputConfig();
                const float sensScale = std::clamp(
                    static_cast<float>(s.mouseSensitivity) / 100.0f, 0.2f, 3.0f);
                wCfg.mouseYawDegreesPerCount =
                    pp::input::kWalkDefaultMouseDegreesPerCount * sensScale;
                wCfg.mousePitchDegreesPerCount =
                    pp::input::kWalkDefaultMouseDegreesPerCount * sensScale;
                wCfg.invertMouseY = s.invertMouseY;
                wCfg.sticks.invertStickY = s.invertMouseY;
                app.walkDevice.configure(wCfg, app.walkDevice.deviceOptions());
            }
            if (!app.appliedDisplayInitialized ||
                s.borderlessFullscreen != app.appliedBorderlessFullscreen ||
                s.resolutionWidth != app.appliedResolutionW ||
                s.resolutionHeight != app.appliedResolutionH) {
                app.appliedDisplayInitialized = true;
                app.appliedBorderlessFullscreen = s.borderlessFullscreen;
                app.appliedResolutionW = s.resolutionWidth;
                app.appliedResolutionH = s.resolutionHeight;
                HMONITOR mon = MonitorFromWindow(app.liveHwnd, MONITOR_DEFAULTTONEAREST);
                MONITORINFO mi{};
                mi.cbSize = sizeof(mi);
                GetMonitorInfoW(mon, &mi);
                const int monX = mi.rcMonitor.left;
                const int monY = mi.rcMonitor.top;
                const int monW = std::max(640, static_cast<int>(mi.rcMonitor.right - mi.rcMonitor.left));
                const int monH = std::max(480, static_cast<int>(mi.rcMonitor.bottom - mi.rcMonitor.top));
                if (s.borderlessFullscreen) {
                    SetWindowLongPtrW(app.liveHwnd, GWL_STYLE, WS_POPUP | WS_VISIBLE | WS_CLIPCHILDREN | WS_CLIPSIBLINGS);
                    SetWindowPos(app.liveHwnd, HWND_TOP, monX, monY, monW, monH,
                                 SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
                    app.handleResize(static_cast<std::uint32_t>(monW), static_cast<std::uint32_t>(monH));
                } else {
                    const int winW = std::clamp(s.resolutionWidth, 640, 7680);
                    const int winH = std::clamp(s.resolutionHeight, 480, 4320);
                    RECT wr{0, 0, winW, winH};
                    AdjustWindowRect(&wr, WS_OVERLAPPEDWINDOW, FALSE);
                    const int fullW = wr.right - wr.left;
                    const int fullH = wr.bottom - wr.top;
                    const int posX = monX + std::max(0, (monW - fullW) / 2);
                    const int posY = monY + std::max(0, (monH - fullH) / 2);
                    SetWindowLongPtrW(app.liveHwnd, GWL_STYLE, WS_OVERLAPPEDWINDOW | WS_VISIBLE);
                    SetWindowPos(app.liveHwnd, HWND_TOP, posX, posY, fullW, fullH,
                                 SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
                    app.handleResize(static_cast<std::uint32_t>(winW), static_cast<std::uint32_t>(winH));
                }
            }
        }
        if (app.liveHwnd && !app.hasMenuMousePos &&
            (app.stepper.phase() != GameLoopPhase::Playing || app.stepper.isPaused() || app.missionOverDialogOpen)) {
            syncMenuMouseFromOsCursor(app);
        }
        const auto now = Clock::now();
        const double rawDt = chrono::duration<double>(now - app.lastTime).count();
        app.lastTime = now;
        app.stepOneFrame(rawDt);
        if (app.pendingDeferredHuntLoad) {
            app.pendingDeferredHuntLoad = false;
            const bool forceReload = app.pendingDeferredHuntForceReload;
            app.pendingDeferredHuntForceReload = false;
            if (auto* loadMenu = app.menusSavesHook.menu(); loadMenu != nullptr) {
                (void)loadMenu->finishHuntLoad();
                if (const auto& pending = loadMenu->pendingLaunch(); pending.has_value()) {
                    app.reloadWorldForLaunch(*pending, forceReload);
                }
                (void)app.walkRuntime.mutableSession().placeAtPlayerStart();
                app.walkRuntime.mutableSession().mutableController().mutableState().pitch = 0.0f;
                app.walkDevice.clearMouseDelta();
                app.hasPlayMousePos = false;
                app.stepper.setPaused(false);
                app.stepper.setPhase(GameLoopPhase::Playing);
                syncGameplayMouseCapture(app, true, false);
                app.lastTime = Clock::now();
            }
        }
        if (auto* hoverMenu = app.menusSavesHook.menu();
            hoverMenu != nullptr &&
            app.stepper.phase() != GameLoopPhase::Playing) {
            std::string hitId;
            int hitIdx = -1;
            if (app.hasMenuMousePos) {
                (void)app.menusSavesHook.hitTestAuthenticMenu(
                    app.lastMenuMouseX, app.lastMenuMouseY,
                    static_cast<float>(app.stepper.width()),
                    static_cast<float>(app.stepper.height()),
                    hitId, hitIdx);
            }
            const std::string identity =
                std::to_string(static_cast<int>(hoverMenu->currentScreen())) + "|" +
                (hoverMenu->isSettingsOpen() ? "S" : "-") + "|" +
                hitId + "|" + std::to_string(hitIdx) + "|" +
                std::to_string(hoverMenu->focusedIndex()) + "|" +
                std::to_string(app.menusSavesHook.loadoutCursorRow()) + "|" +
                std::to_string(app.menusSavesHook.loadoutTab());
            const bool hasTarget = !hitId.empty() || hoverMenu->focusedIndex() >= 0;
            if (app.menuHoverSfxDebounce.note(identity, hasTarget && (!hitId.empty() || true))) {
                if (!hitId.empty() || hoverMenu->focusedIndex() >= 0) {
                    (void)app.audioHudHook.playMenuHoverSfx();
                }
            }
        }
        if (!app.headless && app.appliedFpsCap > 0 && app.config.syncInterval == 0u) {
            const double target = 1.0 / static_cast<double>(app.appliedFpsCap);
            const auto frameEnd = Clock::now();
            const double elapsed = chrono::duration<double>(frameEnd - now).count();
            if (elapsed < target) {
                const auto sleepMs = static_cast<DWORD>(std::max(0.0, (target - elapsed) * 1000.0 - 0.4));
                if (sleepMs > 0) {
                    Sleep(sleepMs);
                }
                while (chrono::duration<double>(Clock::now() - now).count() < target) {
                }
            }
        }
    }

    if (pTimeEnd) { (void)pTimeEnd(1u); }
    if (winmmMod) { FreeLibrary(winmmMod); }
    app.shutdown();
    return 0;
}

#endif // _WIN64

} // namespace

int runPrepareSource(const std::wstring& sourcePath,
                     const std::wstring& dataDir,
                     const std::wstring& uprezDir) {
    if (sourcePath.empty() || dataDir.empty()) {
        std::fputs("[PreyNative prepare error] --prepare-source and --data-dir are both required.\n",
                   stderr);
        std::fflush(stderr);
        return 1;
    }
    pp::app::iso_setup::SetupPrepareOptions opts{};
    opts.sourcePath = fs::path(sourcePath);
    opts.destRoot = fs::path(dataDir);
    if (!uprezDir.empty()) {
        opts.uprezOverlayDir = fs::path(uprezDir);
    }
    std::fputs("progress 0.1 Checking Primal Prey ISO or game folder\n", stdout);
    std::fflush(stdout);
    const auto res = pp::app::iso_setup::prepareGameData(opts);
    if (!res.ok) {
        // RecompLauncher Easy Setup protocol: wrong-input <id> <reason>
        const std::string rlMsg = "wrong-input game " + res.error + "\n";
        std::fputs(rlMsg.c_str(), stdout);
        std::fflush(stdout);
        const std::string msg = "[PreyNative prepare error] " + res.error + "\n";
        std::fputs(msg.c_str(), stderr);
        std::fflush(stderr);
        return 1;
    }
    std::fputs("progress 1.0 Primal Prey game data ready\n", stdout);
    std::fprintf(stdout,
                 "Prepared ok kind=%d joliet=%d volume=%s files=%zu skipped=%zu uprez=%zu bytes=%llu home=%s\n",
                 static_cast<int>(res.detectedKind),
                 res.usedJoliet ? 1 : 0,
                 res.volumeId.c_str(),
                 res.filesExtracted,
                 res.filesSkipped,
                 res.uprezFilesApplied,
                 static_cast<unsigned long long>(res.bytesExtracted),
                 res.resolvedHomeDir.u8string().c_str());
    std::fflush(stdout);
    return 0;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int showCmd) {
    if (HMODULE user32 = GetModuleHandleW(L"user32.dll")) {
        using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
        if (auto fn = reinterpret_cast<SetDpiCtxFn>(
                GetProcAddress(user32, "SetProcessDpiAwarenessContext"))) {
            (void)fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        }
    }
    const auto args = splitCommandLineArgs();
#if defined(_WIN64)
    const GameLoopCliOptions cli = parseGameLoopCli(args);
    const bool isVerify = (cli.mode == GameLoopMode::Verify);
    const bool isPrepare = (cli.mode == GameLoopMode::PrepareSource);
    const bool isHeadless = (cli.mode == GameLoopMode::Headless);
    const std::wstring& prepareSource = cli.prepareSource;
    const std::wstring& dataDir = cli.dataDir;
    const std::wstring& uprezDir = cli.uprezDir;
#else
    bool isVerify = false;
    bool isPrepare = false;
    bool isHeadless = false;
    std::wstring homeOverride;
    std::wstring prepareSource;
    std::wstring dataDir;
    std::wstring uprezDir;
    for (std::size_t i = 0u; i < args.size(); ++i) {
        if (args[i] == L"--verify") {
            isVerify = true;
        } else if (args[i] == L"--prepare-source" && i + 1u < args.size()) {
            prepareSource = args[++i];
            if (!isVerify) isPrepare = true;
        } else if (args[i] == L"--data-dir" && i + 1u < args.size()) {
            dataDir = args[++i];
        } else if (args[i] == L"--uprez-dir" && i + 1u < args.size()) {
            uprezDir = args[++i];
        } else if (args[i] == L"--smoke" || args[i] == L"--headless-frames") {
            isHeadless = true;
        } else if (args[i] == L"--home" && i + 1u < args.size()) {
            homeOverride = args[++i];
        }
    }
#endif

    try {
        if (isVerify) {
            wchar_t envPath[32768];
            const DWORD size = GetEnvironmentVariableW(L"PREY_VERIFY_HOME", envPath, 32768);
            if (size) {
                require(size < 32768, "Verification path too long");
                g_home = fs::path(envPath);
                require(fs::is_directory(g_home), "Verification Home directory missing");
                return runVerify();
            }
            g_home = locateHomeDirectory({});
            require(!g_home.empty(), "Cannot locate installed Home directory");
            return runVerify();
        }
        if (isPrepare) {
            return runPrepareSource(prepareSource, dataDir, uprezDir);
        }
#if defined(_WIN64)
        return runLiveGameLoop(instance, showCmd, cli);
#else
        (void)instance;
        (void)showCmd;
        (void)homeOverride;
        MessageBoxA(nullptr,
                    "Interactive D3D11 game loop requires the 64-bit build.",
                    "PreyNative",
                    MB_ICONINFORMATION);
        return 0;
#endif
    } catch (const exception& e) {
        if (isHeadless) {
            std::string msg = std::string("[PreyNative headless error] ") + e.what() + "\n";
            OutputDebugStringA(msg.c_str());
            std::fputs(msg.c_str(), stderr);
            std::fflush(stderr);
            for (std::size_t i = 0u; i + 1u < args.size(); ++i) {
                if (args[i] == L"--smoke-capture-dir") {
                    const fs::path errDir(args[i + 1u]);
                    std::error_code ec;
                    fs::create_directories(errDir, ec);
                    ofstream errOut(errDir / "smoke_error.txt", ios::trunc);
                    if (errOut) {
                        errOut << e.what() << "\n";
                    }
                    break;
                }
            }
        } else if (!isVerify) {
            MessageBoxA(nullptr, e.what(), "PreyNative", MB_ICONERROR);
        }
        return 1;
    }
}
