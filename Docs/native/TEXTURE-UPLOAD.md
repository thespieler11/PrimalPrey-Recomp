# CPU-validated texture upload handoff and D3D11 adapter

`Native/core/texture_upload.hpp` and `Native/core/texture_upload.cpp` add a portable C++17 upload plan builder and validator in `PreyCore`, and `Native/renderer/texture_upload.hpp` and `Native/renderer/texture_upload.cpp` add a small compile-only 64-bit Windows adapter in `PreyRendererD3D11` (committed in `6a79e08`). No device creation, GPU execution, live rendering, or file output takes place here. Both `texture_upload_synthetic` and `texture_upload_corpus` passed on Release x64 and Win32 in runs 80 and 82 (full suites exited 8 only from unrelated uncommitted draft tests recorded in [STATUS.md](STATUS.md) and [PARITY.md](PARITY.md)), and the x64 D3D11 adapter built compile-only in run 79.

## Portable upload plan contract

`buildTextureUploadPlan` and `tryBuildTextureUploadPlan` convert a `StexTexture` into a `TextureUploadPlan` by calling the existing `decodeLevel` path for every requested mip level.

- `TextureMipPolicy` chooses explicitly between `BaseOnly` (level 0 only) and `DeclaredLevels` (every declared mip level from level 0 through `declaredLevels - 1`).
- Each `TextureUploadLevel` holds its level index, width, height, tight `rowPitch` equal to `width * 4`, tight `slicePitch` equal to `rowPitch * height`, and an owned byte vector of straight RGBA8 pixels.
- Plans retain no raw pointers across moves, no `alphaMask` or `packedColor` side buffers, and no opaque STEX header, region, descriptor, or mip entry bytes.
- Conversion performs no gamma adjustment, alpha thresholding, premultiplication, recompression, format guessing, or mip level generation.
- Invalid chains are rejected explicitly with a `TextureUploadError` code and never handled by silently dropping lower mip levels.

## Validation rules

Validation runs both during STEX conversion (`inspectStexTextureUpload` followed by `inspectTextureUploadPlan`) and again before consuming any public `TextureUploadPlan`.

- Policy, source format, and alpha semantics enums must be valid and mutually consistent (`Rgb888` and `Rgb555` with `Opaque`, `Rgba8888` with `MaskByte8888`, `Rgba5551` with `MaskByte5551`).
- Base width and height must lie in the inclusive range `1` through `4096`.
- The level list must be non-empty, `BaseOnly` requires exactly `1` level, and `DeclaredLevels` allows partial or full chains up to `maxTextureMipLevels(width, height)` with a hard ceiling of `13` levels.
- Every level index must equal its position in the vector, level 0 must match the plan base size, each subsequent level must equal the clamped half `max(1, prev / 2)` on both axes for square, non-square, and odd dimensions, and no level may follow a terminal `1x1` level.
- STEX conversion checks source envelope consistency, cached mip flags, post-table non-header color and alpha spans, row strides, and non-overlap across all requested spans before decoding.
- Every level must have exact tight RGBA8 `rowPitch`, `slicePitch`, and `rgba` byte length without integer overflow, and total RGBA storage across all levels is bounded by `96 MiB`.

## D3D11 adapter contract

`createTexture2DSrv` in `PreyRendererD3D11` takes a caller-supplied `ID3D11Device`, a const `TextureUploadPlan`, and a caller-owned `ComRef` destination for `ID3D11ShaderResourceView`.

- Rejects null devices with `E_INVALIDARG`, devices below feature level 11.0 with `DXGI_ERROR_UNSUPPORTED`, and invalid plans with `E_INVALIDARG`.
- Re-validates the plan with `inspectTextureUploadPlan` before touching D3D11 and checks level dimensions and counts against D3D11 feature level 11.0 limits.
- Creates an immutable `ID3D11Texture2D` using `DXGI_FORMAT_R8G8B8A8_UNORM`, `ArraySize` 1, sample count 1, `MipLevels` equal to the supplied level count, and `D3D11_BIND_SHADER_RESOURCE` only.
- Creates an explicit matching `D3D11_SRV_DIMENSION_TEXTURE2D` shader resource view with `MostDetailedMip` 0 and `MipLevels` equal to the texture level count.
- Preserves the caller's `outSrv` unchanged on every failure path and returns `HRESULT` without leaking COM references or throwing exceptions.
- Performs no device creation, context usage, swapchain setup, window creation, or GPU testing.

## Test targets

`Native/CMakeLists.txt` appends one self-contained block at the end of the file that adds `core/texture_upload.cpp` to `PreyCore`, adds `renderer/texture_upload.cpp` to `PreyRendererD3D11` when that target exists, and builds `PreyTextureUploadTests` linked only against `PreyCore`.

- `texture_upload_synthetic` runs without Windows, D3D, or COM headers and stays active in Release builds. It exercises mip dimension math, valid square, non-square, odd, partial, full, and `1x1` typed plans, rejected invalid enums, dimensions, truncated or oversized pitches and buffers, extra terminal levels, missing or header-backed or overlapping STEX spans, mutated source textures, move ownership after destroying `StexTexture`, and caller output preservation on failure.
- `texture_upload_corpus` is registered only when `PREY_TEXTURE_ROOT` is set. It inspects a flat, non-symlink directory of 307 regular `.stx` files without recursing, verifies every accepted `BaseOnly` and `DeclaredLevels` plan byte-for-byte against `decodeLevel` pitches and RGBA bytes, counts successes, levels, pixels, and bytes, distinguishes established lower-mip dimensional rejections with grouped anonymous numeric counts only, and fails on any unexpected rejection.

## Measured corpus evidence

Release x64 and Win32 runs 80 and 82 reported identical CPU comparisons against `StexTexture::decodeLevel` across all 307 staged `.stx` files with no extra mip generation and no live GPU upload.

- Base-only plans measured `files=307`, `base_ok=307`, `base_levels=307`, `base_pixels=3366032` and `base_bytes=13464128`.
- Full supplied-level plans (`DeclaredLevels`, where full means all supplied levels) measured `full_ok=307`, `full_rejected_dim=0`, `full_levels=765`, `full_pixels=4486272`, `full_bytes=17945088`, `full_single_level=213`, `full_multi_level=94`, `full_partial_chain=307` and `full_complete_chain=0`.
- Every supplied mip chain passed dimension validation and no chain reached `1x1`.

## Known unknowns and scope limits

- All 307 staged `.stx` files passed `DeclaredLevels` dimension checks with partial chains only (`full_partial_chain=307`, `full_complete_chain=0`), while the D3D11 adapter remained compile-only on x64 and linked by no test or executable.
- This handoff defines a CPU-validated RGBA8 data contract only and does not prove live D3D11 texture uploads, GPU execution, live draws, original 1.0.0.1 Direct3D 7 texture upload format parity, mip LOD selection, or visual rendering parity.
