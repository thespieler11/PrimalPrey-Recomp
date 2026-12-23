#if !defined(_WIN32) || !defined(_WIN64)
#error "PreyShaderCompileTests requires 64-bit Windows"
#endif

#include "assets.hpp"
#include "core/scene.hpp"
#include "renderer/scene_shaders.hpp"
#include <d3dcompiler.h>
#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {
using pp::require;
using pp::d3d11::BatchConstants;

template <class T>
class ComPtr {
public:
    ComPtr() noexcept = default;
    ~ComPtr() noexcept { reset(); }

    ComPtr(const ComPtr&) = delete;
    ComPtr& operator=(const ComPtr&) = delete;

    ComPtr(ComPtr&& other) noexcept : ptr_(other.ptr_) { other.ptr_ = nullptr; }
    ComPtr& operator=(ComPtr&& other) noexcept {
        if (this != &other) {
            reset();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }

    void reset() noexcept {
        if (ptr_) {
            ptr_->Release();
            ptr_ = nullptr;
        }
    }

    T* get() const noexcept { return ptr_; }
    T* operator->() const noexcept { return ptr_; }
    T** put() noexcept {
        reset();
        return &ptr_;
    }
    void** putVoid() noexcept {
        reset();
        return reinterpret_cast<void**>(&ptr_);
    }
    explicit operator bool() const noexcept { return ptr_ != nullptr; }

private:
    T* ptr_ = nullptr;
};

bool equalsIgnoreCase(const char* a, const char* b) noexcept {
    if (!a || !b) {
        return false;
    }
    while (*a != '\0' && *b != '\0') {
        const auto ca = static_cast<unsigned char>(*a);
        const auto cb = static_cast<unsigned char>(*b);
        if (std::tolower(ca) != std::tolower(cb)) {
            return false;
        }
        ++a;
        ++b;
    }
    return *a == '\0' && *b == '\0';
}

unsigned countMaskBits(BYTE mask) noexcept {
    unsigned count = 0u;
    for (unsigned bit = 0u; bit < 4u; ++bit) {
        if ((static_cast<unsigned>(mask) & (1u << bit)) != 0u) {
            ++count;
        }
    }
    return count;
}

BYTE inputConsumedMask(const D3D11_SIGNATURE_PARAMETER_DESC& desc) noexcept {
    return static_cast<BYTE>(desc.Mask & desc.ReadWriteMask);
}

BYTE outputWrittenMask(const D3D11_SIGNATURE_PARAMETER_DESC& desc) noexcept {
    return static_cast<BYTE>(desc.Mask & static_cast<BYTE>(~desc.ReadWriteMask));
}

struct StageReflection {
    ComPtr<ID3DBlob> bytecode;
    ComPtr<ID3D11ShaderReflection> reflector;
    D3D11_SHADER_DESC desc{};

    void release() noexcept {
        reflector.reset();
        bytecode.reset();
    }
};

StageReflection compileAndReflect(const char* entryPoint, const char* profile,
                                  UINT expectedStageType) {
    StageReflection stage{};
    ComPtr<ID3DBlob> errors;
    const HRESULT compileHr = D3DCompile(
        pp::d3d11::kSceneShaderSource,
        pp::d3d11::kSceneShaderSourceLength,
        pp::d3d11::kSceneShaderSourceName,
        nullptr,
        nullptr,
        entryPoint,
        profile,
        pp::d3d11::kSceneShaderCompileFlags,
        pp::d3d11::kSceneShaderEffectFlags,
        stage.bytecode.put(),
        errors.put());
    errors.reset();
    require(SUCCEEDED(compileHr), "D3DCompile failed for production scene shader");
    require(stage.bytecode &&
                stage.bytecode->GetBufferPointer() != nullptr &&
                stage.bytecode->GetBufferSize() > 0u,
            "D3DCompile returned empty shader bytecode");

    const HRESULT reflectHr = D3DReflect(
        stage.bytecode->GetBufferPointer(),
        stage.bytecode->GetBufferSize(),
        __uuidof(ID3D11ShaderReflection),
        stage.reflector.putVoid());
    require(SUCCEEDED(reflectHr) && stage.reflector, "D3DReflect failed");

    const HRESULT descHr = stage.reflector->GetDesc(&stage.desc);
    require(SUCCEEDED(descHr), "shader reflection GetDesc failed");
    require(D3D11_SHVER_GET_TYPE(stage.desc.Version) == expectedStageType,
            "reflected shader type mismatch");
    require(D3D11_SHVER_GET_MAJOR(stage.desc.Version) == 5u &&
                D3D11_SHVER_GET_MINOR(stage.desc.Version) == 0u,
            "expected Shader Model 5.0 bytecode");
    return stage;
}

void verifyVertexInputs(const StageReflection& vs) {
    require(sizeof(pp::SceneVertex) == 24u, "SceneVertex stride mismatch");
    require(offsetof(pp::SceneVertex, position) == 0u &&
                offsetof(pp::SceneVertex, u) == 12u &&
                offsetof(pp::SceneVertex, color) == 20u &&
                offsetof(pp::SceneVertex, alpha) == 23u,
            "SceneVertex field layout mismatch");

    struct ExpectedVsInput {
        const char* semantic;
        UINT semanticIndex;
        BYTE mask;
        D3D_REGISTER_COMPONENT_TYPE componentType;
    };
    constexpr std::array<ExpectedVsInput, 3> kExpected{{
        {"POSITION", 0u, 0x7u, D3D_REGISTER_COMPONENT_FLOAT32},
        {"TEXCOORD", 0u, 0x3u, D3D_REGISTER_COMPONENT_FLOAT32},
        {"COLOR", 0u, 0xFu, D3D_REGISTER_COMPONENT_FLOAT32},
    }};

    require(vs.desc.InputParameters == kExpected.size(), "expected 3 VS input parameters");
    std::array<bool, 3> seen{};
    for (UINT i = 0u; i < vs.desc.InputParameters; ++i) {
        D3D11_SIGNATURE_PARAMETER_DESC param{};
        require(SUCCEEDED(vs.reflector->GetInputParameterDesc(i, &param)),
                "VS GetInputParameterDesc failed");
        require((static_cast<unsigned>(param.Mask) & ~0xFu) == 0u, "invalid VS input mask bits");

        bool matched = false;
        for (std::size_t k = 0u; k < kExpected.size(); ++k) {
            if (equalsIgnoreCase(param.SemanticName, kExpected[k].semantic) &&
                param.SemanticIndex == kExpected[k].semanticIndex) {
                require(!seen[k], "duplicate VS input semantic");
                seen[k] = true;
                matched = true;
                require(param.Mask == kExpected[k].mask, "VS input component mask mismatch");
                require(inputConsumedMask(param) == kExpected[k].mask,
                        "VS input must consume all declared components");
                require(param.ComponentType == kExpected[k].componentType,
                        "VS input component type mismatch");
                require(param.SystemValueType == D3D_NAME_UNDEFINED,
                        "VS input must not be a system value");
                break;
            }
        }
        require(matched, "unexpected VS input semantic");
    }
    for (bool present : seen) {
        require(present, "missing expected VS input semantic");
    }
}

UINT verifyInterStageVaryingsAndPsTarget(const StageReflection& vs, const StageReflection& ps) {
    struct ExpectedVsOutput {
        const char* semantic;
        UINT semanticIndex;
        unsigned components;
        D3D_NAME systemValue;
    };
    // TEXCOORD3 (modernWorld) carries the world position used by the modern
    // graphics options (dynamic shadows and water/weapon reflections).
    constexpr std::array<ExpectedVsOutput, 5> kExpectedVsOutputs{{
        {"SV_POSITION", 0u, 4u, D3D_NAME_POSITION},
        {"TEXCOORD", 0u, 2u, D3D_NAME_UNDEFINED},
        {"COLOR", 0u, 4u, D3D_NAME_UNDEFINED},
        {"TEXCOORD", 1u, 1u, D3D_NAME_UNDEFINED},
        {"TEXCOORD", 3u, 3u, D3D_NAME_UNDEFINED},
    }};

    require(vs.desc.OutputParameters == kExpectedVsOutputs.size(), "expected 5 VS output parameters");
    std::vector<D3D11_SIGNATURE_PARAMETER_DESC> vsOutputs(vs.desc.OutputParameters);
    std::array<bool, 5> seenVsOut{};
    for (UINT i = 0u; i < vs.desc.OutputParameters; ++i) {
        require(SUCCEEDED(vs.reflector->GetOutputParameterDesc(i, &vsOutputs[i])),
                "VS GetOutputParameterDesc failed");
        const auto& out = vsOutputs[i];
        require((static_cast<unsigned>(out.Mask) & ~0xFu) == 0u, "invalid VS output mask bits");

        bool matched = false;
        for (std::size_t k = 0u; k < kExpectedVsOutputs.size(); ++k) {
            if (equalsIgnoreCase(out.SemanticName, kExpectedVsOutputs[k].semantic) &&
                out.SemanticIndex == kExpectedVsOutputs[k].semanticIndex) {
                require(!seenVsOut[k], "duplicate VS output semantic");
                seenVsOut[k] = true;
                matched = true;
                require(countMaskBits(out.Mask) == kExpectedVsOutputs[k].components,
                        "VS output component count mismatch");
                require(outputWrittenMask(out) == out.Mask,
                        "VS output must write all declared components");
                require(out.ComponentType == D3D_REGISTER_COMPONENT_FLOAT32,
                        "VS output component type must be float32");
                require(out.SystemValueType == kExpectedVsOutputs[k].systemValue,
                        "VS output system value mismatch");
                break;
            }
        }
        require(matched, "unexpected VS output semantic");
    }
    for (bool present : seenVsOut) {
        require(present, "missing expected VS output semantic");
    }

    struct ExpectedConsumedVarying {
        const char* semantic;
        UINT semanticIndex;
        unsigned components;
    };
    constexpr std::array<ExpectedConsumedVarying, 4> kExpectedConsumed{{
        {"TEXCOORD", 0u, 2u},
        {"COLOR", 0u, 4u},
        {"TEXCOORD", 1u, 1u},
        {"TEXCOORD", 3u, 3u},
    }};

    std::array<bool, 4> seenConsumed{};
    UINT consumedCount = 0u;
    for (UINT i = 0u; i < ps.desc.InputParameters; ++i) {
        D3D11_SIGNATURE_PARAMETER_DESC psIn{};
        require(SUCCEEDED(ps.reflector->GetInputParameterDesc(i, &psIn)),
                "PS GetInputParameterDesc failed");
        require((static_cast<unsigned>(psIn.Mask) & ~0xFu) == 0u, "invalid PS input mask bits");

        const D3D11_SIGNATURE_PARAMETER_DESC* matchingVsOut = nullptr;
        for (const auto& vsOut : vsOutputs) {
            if (equalsIgnoreCase(psIn.SemanticName, vsOut.SemanticName) &&
                psIn.SemanticIndex == vsOut.SemanticIndex) {
                matchingVsOut = &vsOut;
                break;
            }
        }
        require(matchingVsOut != nullptr, "PS input semantic missing from VS outputs");
        require(psIn.Register == matchingVsOut->Register,
                "VS output and PS input register mismatch");
        require(psIn.ComponentType == matchingVsOut->ComponentType,
                "VS output and PS input component type mismatch");
        require(psIn.SystemValueType == matchingVsOut->SystemValueType,
                "VS output and PS input system value mismatch");

        const BYTE consumed = inputConsumedMask(psIn);
        const BYTE written = outputWrittenMask(*matchingVsOut);
        require((consumed & static_cast<BYTE>(~written)) == 0u,
                "PS consumes varying components not written by VS");

        if (consumed != 0u) {
            ++consumedCount;
            require(psIn.Mask == matchingVsOut->Mask, "consumed varying mask mismatch between stages");
            require(consumed == written, "consumed varying components do not match VS written mask");
            bool matched = false;
            for (std::size_t k = 0u; k < kExpectedConsumed.size(); ++k) {
                if (equalsIgnoreCase(psIn.SemanticName, kExpectedConsumed[k].semantic) &&
                    psIn.SemanticIndex == kExpectedConsumed[k].semanticIndex) {
                    require(!seenConsumed[k], "duplicate consumed PS varying");
                    seenConsumed[k] = true;
                    matched = true;
                    require(countMaskBits(consumed) == kExpectedConsumed[k].components,
                            "consumed PS varying component count mismatch");
                    break;
                }
            }
            require(matched, "unexpected consumed PS varying");
        }
    }
    require(consumedCount == kExpectedConsumed.size(), "unexpected consumed PS varying count");
    for (bool present : seenConsumed) {
        require(present, "missing expected consumed PS varying");
    }

    require(ps.desc.OutputParameters == 1u, "expected 1 PS output target");
    D3D11_SIGNATURE_PARAMETER_DESC psOut{};
    require(SUCCEEDED(ps.reflector->GetOutputParameterDesc(0u, &psOut)),
            "PS GetOutputParameterDesc failed");
    require(equalsIgnoreCase(psOut.SemanticName, "SV_TARGET"), "PS output semantic must be SV_TARGET");
    require(psOut.SemanticIndex == 0u, "PS output target index must be 0");
    require(psOut.Register == 0u, "PS output target register must be 0");
    require(psOut.SystemValueType == D3D_NAME_TARGET, "PS output must have D3D_NAME_TARGET");
    require(psOut.Mask == 0xFu && outputWrittenMask(psOut) == 0xFu,
            "PS output must write all 4 RGBA channels");
    require(psOut.ComponentType == D3D_REGISTER_COMPONENT_FLOAT32,
            "PS output component type must be float32");

    return consumedCount;
}

void verifyBoundResources(const StageReflection& vs, const StageReflection& ps) {
    require(vs.desc.BoundResources == 1u, "expected 1 bound VS resource (b0)");
    {
        D3D11_SHADER_INPUT_BIND_DESC bind{};
        require(SUCCEEDED(vs.reflector->GetResourceBindingDesc(0u, &bind)),
                "VS GetResourceBindingDesc failed");
        require(bind.Name != nullptr && std::strcmp(bind.Name, "BatchConstants") == 0,
                "VS bound resource name mismatch");
        require(bind.Type == D3D_SIT_CBUFFER && bind.BindPoint == 0u && bind.BindCount == 1u,
                "VS BatchConstants must bind at b0");
    }

    require(ps.desc.BoundResources == 6u,
            "expected 6 bound PS resources (b0, s0, t0 + modern b5, s1, t3)");
    bool seenB0 = false;
    bool seenS0 = false;
    bool seenT0 = false;
    bool seenB5 = false;
    bool seenS1 = false;
    bool seenT3 = false;
    for (UINT i = 0u; i < ps.desc.BoundResources; ++i) {
        D3D11_SHADER_INPUT_BIND_DESC bind{};
        require(SUCCEEDED(ps.reflector->GetResourceBindingDesc(i, &bind)),
                "PS GetResourceBindingDesc failed");
        require(bind.Name != nullptr, "PS bound resource missing name");
        if (bind.Type == D3D_SIT_CBUFFER && bind.BindPoint == 0u) {
            require(!seenB0 && std::strcmp(bind.Name, "BatchConstants") == 0 &&
                        bind.BindPoint == 0u && bind.BindCount == 1u,
                    "PS BatchConstants must bind at b0");
            seenB0 = true;
        } else if (bind.Type == D3D_SIT_CBUFFER && bind.BindPoint == 5u) {
            require(!seenB5 && std::strcmp(bind.Name, "ModernGraphicsConstants") == 0 && bind.BindCount == 1u,
                    "PS ModernGraphicsConstants must bind at b5");
            seenB5 = true;
        } else if (bind.Type == D3D_SIT_SAMPLER && bind.BindPoint == 1u) {
            require(!seenS1 && std::strcmp(bind.Name, "gShadowSampler") == 0 && bind.BindCount == 1u,
                    "PS gShadowSampler must bind at s1");
            seenS1 = true;
        } else if (bind.Type == D3D_SIT_TEXTURE && bind.BindPoint == 3u) {
            require(!seenT3 && std::strcmp(bind.Name, "gShadowMap") == 0 && bind.BindCount == 1u,
                    "PS gShadowMap must bind at t3");
            seenT3 = true;
        } else if (bind.Type == D3D_SIT_SAMPLER) {
            require(!seenS0 && std::strcmp(bind.Name, "gSampler") == 0 &&
                        bind.BindPoint == 0u && bind.BindCount == 1u,
                    "PS gSampler must bind at s0");
            seenS0 = true;
        } else if (bind.Type == D3D_SIT_TEXTURE) {
            require(!seenT0 && std::strcmp(bind.Name, "gTexture") == 0 &&
                        bind.BindPoint == 0u && bind.BindCount == 1u &&
                        bind.Dimension == D3D_SRV_DIMENSION_TEXTURE2D,
                    "PS gTexture must bind as Texture2D at t0");
            seenT0 = true;
        } else {
            require(false, "unexpected PS bound resource type");
        }
    }
    require(seenB0 && seenS0 && seenT0, "missing required PS resource slot (b0, s0, or t0)");
    require(seenB5 && seenS1 && seenT3, "missing modern PS resource slot (b5, s1, or t3)");
}

struct ExpectedConstantMember {
    const char* name;
    UINT offset;
    UINT size;
    D3D_SHADER_VARIABLE_CLASS varClass;
    D3D_SHADER_VARIABLE_TYPE varType;
    UINT rows;
    UINT columns;
    bool usedInVs;
    bool usedInPs;
};

constexpr std::array<ExpectedConstantMember, 5> kExpectedConstantMembers{{
    {"gWorld", static_cast<UINT>(offsetof(BatchConstants, world)),
     static_cast<UINT>(sizeof(BatchConstants::world)),
     D3D_SVC_MATRIX_ROWS, D3D_SVT_FLOAT, 4u, 4u, true, false},
    {"gViewProjection", static_cast<UINT>(offsetof(BatchConstants, viewProjection)),
     static_cast<UINT>(sizeof(BatchConstants::viewProjection)),
     D3D_SVC_MATRIX_ROWS, D3D_SVT_FLOAT, 4u, 4u, true, false},
    {"gFogParams", static_cast<UINT>(offsetof(BatchConstants, fogParams)),
     static_cast<UINT>(sizeof(BatchConstants::fogParams)),
     D3D_SVC_VECTOR, D3D_SVT_FLOAT, 1u, 4u, false, true},
    {"gFogColor", static_cast<UINT>(offsetof(BatchConstants, fogColor)),
     static_cast<UINT>(sizeof(BatchConstants::fogColor)),
     D3D_SVC_VECTOR, D3D_SVT_FLOAT, 1u, 4u, false, true},
    {"gFlags", static_cast<UINT>(offsetof(BatchConstants, flags)),
     static_cast<UINT>(sizeof(BatchConstants::flags)),
     D3D_SVC_VECTOR, D3D_SVT_UINT, 1u, 4u, false, true},
}};

struct ConstantBufferSummary {
    UINT size = 0u;
    UINT usedCount = 0u;
    std::array<bool, 5> used{};
};

ConstantBufferSummary verifyStageConstantBuffer(const StageReflection& stage, bool isVertexStage) {
    require(stage.desc.ConstantBuffers == (isVertexStage ? 1u : 2u),
            "expected 1 VS constant buffer and 2 PS constant buffers (BatchConstants + ModernGraphicsConstants)");
    ID3D11ShaderReflectionConstantBuffer* cb = stage.reflector->GetConstantBufferByIndex(0u);
    if (!isVertexStage) {
        for (UINT ci = 0u; ci < stage.desc.ConstantBuffers; ++ci) {
            ID3D11ShaderReflectionConstantBuffer* cand = stage.reflector->GetConstantBufferByIndex(ci);
            D3D11_SHADER_BUFFER_DESC candDesc{};
            if (cand != nullptr && SUCCEEDED(cand->GetDesc(&candDesc)) && candDesc.Name != nullptr &&
                std::strcmp(candDesc.Name, "BatchConstants") == 0) {
                cb = cand;
            }
        }
    }
    D3D11_SHADER_BUFFER_DESC cbDesc{};
    require(cb != nullptr && SUCCEEDED(cb->GetDesc(&cbDesc)), "constant buffer GetDesc failed");
    require(cbDesc.Name != nullptr && std::strcmp(cbDesc.Name, "BatchConstants") == 0,
            "unexpected constant buffer name");
    require(cbDesc.Type == D3D_CT_CBUFFER, "expected D3D_CT_CBUFFER");
    require(cbDesc.Size > 0u && (cbDesc.Size % 16u) == 0u && cbDesc.Size <= sizeof(BatchConstants),
            "reflected constant buffer size out of bounds");

    ConstantBufferSummary summary{};
    summary.size = cbDesc.Size;

    std::array<bool, 5> seen{};
    for (UINT i = 0u; i < cbDesc.Variables; ++i) {
        ID3D11ShaderReflectionVariable* var = cb->GetVariableByIndex(i);
        D3D11_SHADER_VARIABLE_DESC varDesc{};
        require(var != nullptr && SUCCEEDED(var->GetDesc(&varDesc)),
                "constant buffer variable GetDesc failed");
        ID3D11ShaderReflectionType* type = var->GetType();
        D3D11_SHADER_TYPE_DESC typeDesc{};
        require(type != nullptr && SUCCEEDED(type->GetDesc(&typeDesc)),
                "constant buffer type GetDesc failed");
        require(varDesc.Name != nullptr, "constant buffer variable missing name");

        bool matched = false;
        for (std::size_t k = 0u; k < kExpectedConstantMembers.size(); ++k) {
            const auto& exp = kExpectedConstantMembers[k];
            if (std::strcmp(varDesc.Name, exp.name) == 0) {
                require(!seen[k], "duplicate constant buffer variable");
                seen[k] = true;
                matched = true;
                require(varDesc.StartOffset == exp.offset, "constant buffer member offset mismatch");
                require(varDesc.Size == exp.size, "constant buffer member size mismatch");
                require(varDesc.StartOffset + varDesc.Size <= cbDesc.Size,
                        "constant buffer member exceeds reflected buffer size");
                require(typeDesc.Class == exp.varClass, "constant buffer member class mismatch");
                require(typeDesc.Type == exp.varType, "constant buffer member scalar type mismatch");
                require(typeDesc.Rows == exp.rows && typeDesc.Columns == exp.columns,
                        "constant buffer member matrix/vector dimensions mismatch");
                if ((varDesc.uFlags & D3D_SVF_USED) != 0u) {
                    summary.used[k] = true;
                    ++summary.usedCount;
                }
                break;
            }
        }
        require(matched, "unexpected constant buffer variable");
    }

    for (std::size_t k = 0u; k < kExpectedConstantMembers.size(); ++k) {
        const auto& exp = kExpectedConstantMembers[k];
        const bool expectedUsed = isVertexStage ? exp.usedInVs : exp.usedInPs;
        require(summary.used[k] == expectedUsed, "unexpected constant buffer usage for stage");
        if (expectedUsed) {
            require(seen[k], "used constant buffer variable missing from reflection");
            require(exp.offset + exp.size <= cbDesc.Size,
                    "used constant buffer member extends past reflected size");
        }
    }

    if (isVertexStage) {
        require(cbDesc.Size >= 128u, "VS constant buffer must cover both 4x4 matrices");
    } else {
        require(cbDesc.Size == sizeof(BatchConstants),
                "PS constant buffer must cover full 176-byte layout including flags");
    }
    return summary;
}

} // namespace

int main() {
    try {
        StageReflection vs = compileAndReflect(
            pp::d3d11::kSceneVsEntry, pp::d3d11::kSceneVsProfile, D3D11_SHVER_VERTEX_SHADER);
        StageReflection ps = compileAndReflect(
            pp::d3d11::kScenePsEntry, pp::d3d11::kScenePsProfile, D3D11_SHVER_PIXEL_SHADER);

        verifyVertexInputs(vs);
        const UINT consumedPsInputs = verifyInterStageVaryingsAndPsTarget(vs, ps);
        verifyBoundResources(vs, ps);

        const ConstantBufferSummary vsCb = verifyStageConstantBuffer(vs, true);
        const ConstantBufferSummary psCb = verifyStageConstantBuffer(ps, false);

        const UINT unionSize = std::max(vsCb.size, psCb.size);
        require(unionSize == sizeof(BatchConstants) && unionSize == 176u,
                "union constant buffer size must equal 176 bytes");

        UINT unionUsedCount = 0u;
        UINT unionCoveredBytes = 0u;
        for (std::size_t k = 0u; k < kExpectedConstantMembers.size(); ++k) {
            require(vsCb.used[k] || psCb.used[k], "BatchConstants member unused in all stages");
            ++unionUsedCount;
            unionCoveredBytes += kExpectedConstantMembers[k].size;
        }
        require(unionUsedCount == kExpectedConstantMembers.size(),
                "union must cover all 5 BatchConstants members");
        require(unionCoveredBytes == sizeof(BatchConstants),
                "union member byte sizes must sum to 176 bytes");

        std::cout << "vs_5_0 inputs " << vs.desc.InputParameters
                  << " outputs " << vs.desc.OutputParameters
                  << " resources " << vs.desc.BoundResources
                  << " cbuffers " << vs.desc.ConstantBuffers
                  << " cbuffer_bytes " << vsCb.size
                  << " used_vars " << vsCb.usedCount
                  << " instructions " << vs.desc.InstructionCount << '\n';
        std::cout << "ps_5_0 inputs " << ps.desc.InputParameters
                  << " consumed_inputs " << consumedPsInputs
                  << " outputs " << ps.desc.OutputParameters
                  << " resources " << ps.desc.BoundResources
                  << " cbuffers " << ps.desc.ConstantBuffers
                  << " cbuffer_bytes " << psCb.size
                  << " used_vars " << psCb.usedCount
                  << " instructions " << ps.desc.InstructionCount << '\n';
        std::cout << "union cbuffer_bytes " << unionSize
                  << " used_vars " << unionUsedCount << '\n';

        ps.release();
        vs.release();
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
