// Execute the production Tier 1 desktop viewer D3D11 pass on a real WARP device.
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>
#include "../src/dll/d3d_state.h"
#include "../src/common/vr_desktop_mirror_logic.h"

using Microsoft::WRL::ComPtr;
namespace
{
unsigned g_failures = 0;
ID3D11Device* g_device = nullptr;
ID3D11DeviceContext* g_context = nullptr;
ID3D11VertexShader* g_blitVs = nullptr;
ID3D11SamplerState* g_blitSampler = nullptr;
ID3D11RasterizerState* g_blitRasterizer = nullptr;
ID3D11DepthStencilState* g_blitDepthOff = nullptr;

void Check(bool value, const char* why)
{
    if (!value)
    {
        ++g_failures;
        std::fprintf(stderr, "vr_desktop_mirror_d3d11_tests FAIL: %s\n", why);
    }
}

ComPtr<ID3DBlob> Compile(const char* source, const char* entry, const char* target)
{
    ComPtr<ID3DBlob> code, error;
    const HRESULT hr = D3DCompile(source, std::strlen(source), nullptr, nullptr, nullptr,
                                  entry, target, 0, 0, &code, &error);
    if (FAILED(hr))
    {
        std::fprintf(stderr, "fixture shader %s: %s\n", entry,
                     error ? static_cast<const char*>(error->GetBufferPointer()) : "compile failed");
    }
    return code;
}

bool IsSrgb(DXGI_FORMAT format)
{
    return format == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
           format == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
}

bool EnsureBlitPipeline()
{
    if (g_blitVs && g_blitSampler && g_blitRasterizer && g_blitDepthOff)
        return true;
    static constexpr char kVs[] = R"(
struct Varying { float4 position : SV_Position; float2 uv : TEXCOORD0; };
Varying main(uint id : SV_VertexID) {
    Varying o;
    float2 uv = float2((id << 1) & 2, id & 2);
    o.position = float4(uv * float2(2, -2) + float2(-1, 1), 0, 1);
    o.uv = uv;
    return o;
})";
    const auto code = Compile(kVs, "main", "vs_5_0");
    if (!code || FAILED(g_device->CreateVertexShader(code->GetBufferPointer(),
                                                     code->GetBufferSize(), nullptr, &g_blitVs)))
        return false;
    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sampler.AddressU = sampler.AddressV = sampler.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    if (FAILED(g_device->CreateSamplerState(&sampler, &g_blitSampler)))
        return false;
    D3D11_RASTERIZER_DESC raster{};
    raster.FillMode = D3D11_FILL_SOLID;
    raster.CullMode = D3D11_CULL_NONE;
    raster.DepthClipEnable = TRUE;
    if (FAILED(g_device->CreateRasterizerState(&raster, &g_blitRasterizer)))
        return false;
    D3D11_DEPTH_STENCIL_DESC depth{};
    depth.DepthEnable = FALSE;
    return SUCCEEDED(g_device->CreateDepthStencilState(&depth, &g_blitDepthOff));
}
} // namespace

#include "../src/dll/vr_desktop_mirror.inl"

namespace
{
D3D11_TEXTURE2D_DESC Descriptor(UINT width, UINT height,
                                DXGI_FORMAT format = DXGI_FORMAT_R8G8B8A8_UNORM,
                                UINT arraySize = 1)
{
    D3D11_TEXTURE2D_DESC d{};
    d.Width = width;
    d.Height = height;
    d.ArraySize = arraySize;
    d.MipLevels = 1;
    d.Format = format;
    d.SampleDesc.Count = 1;
    d.Usage = D3D11_USAGE_DEFAULT;
    d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    return d;
}

ComPtr<ID3D11Texture2D> Texture(const D3D11_TEXTURE2D_DESC& d)
{
    ComPtr<ID3D11Texture2D> texture;
    Check(SUCCEEDED(g_device->CreateTexture2D(&d, nullptr, &texture)), "fixture texture creation");
    return texture;
}

void PaintSlice(ID3D11Texture2D* texture, UINT width, UINT height, UINT slice, uint32_t color)
{
    const std::vector<uint32_t> pixels(static_cast<size_t>(width) * height, color);
    const UINT subresource = D3D11CalcSubresource(0, slice, 1);
    g_context->UpdateSubresource(texture, subresource, nullptr, pixels.data(), width * 4, 0);
}

std::vector<uint32_t> Pixels(ID3D11Texture2D* texture, UINT slice = 0)
{
    D3D11_TEXTURE2D_DESC d{};
    texture->GetDesc(&d);
    d.BindFlags = 0;
    d.Usage = D3D11_USAGE_STAGING;
    d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    d.ArraySize = 1;
    ComPtr<ID3D11Texture2D> staging;
    if (FAILED(g_device->CreateTexture2D(&d, nullptr, &staging)))
        return {};
    const UINT srcSubresource = D3D11CalcSubresource(0, slice, std::max(d.MipLevels, 1u));
    g_context->CopySubresourceRegion(staging.Get(), 0, 0, 0, 0, texture, srcSubresource, nullptr);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(g_context->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped)))
        return {};
    std::vector<uint32_t> result(static_cast<size_t>(d.Width) * d.Height);
    for (UINT y = 0; y < d.Height; ++y)
    {
        std::memcpy(result.data() + static_cast<size_t>(y) * d.Width,
                    static_cast<const uint8_t*>(mapped.pData) + static_cast<size_t>(y) * mapped.RowPitch,
                    d.Width * 4);
    }
    g_context->Unmap(staging.Get(), 0);
    return result;
}

bool Solid(ID3D11Texture2D* texture, uint32_t color, int tolerance = 1)
{
    const auto pixels = Pixels(texture);
    if (pixels.empty())
        return false;
    for (uint32_t pixel : pixels)
    {
        for (unsigned shift = 0; shift < 32; shift += 8)
        {
            if (std::abs(static_cast<int>((pixel >> shift) & 255) -
                         static_cast<int>((color >> shift) & 255)) > tolerance)
                return false;
        }
    }
    return true;
}

void TestLeftRightSliceCaptureAndSrgbPaths()
{
    // 2-slice TYPELESS stereo array (mirrors SteamVR/OpenXR swapchains).
    const auto stereoDesc = Descriptor(32, 32, DXGI_FORMAT_R8G8B8A8_TYPELESS, 2);
    auto stereo = Texture(stereoDesc);
    constexpr uint32_t leftColor = 0xff224488u;
    constexpr uint32_t rightColor = 0xff99cc33u;
    PaintSlice(stereo.Get(), 32, 32, 0, leftColor);
    PaintSlice(stereo.Get(), 32, 32, 1, rightColor);
    const auto leftOrig = Pixels(stereo.Get(), 0);
    const auto rightOrig = Pixels(stereo.Get(), 1);

    const float coverHalf = std::atan(1.0f);
    vr_desktop_mirror::RotationSmootherState smoother{};
    vr_desktop_mirror::ShaderConstants constants{};
    vr_desktop_mirror::FrustumResult frustum{};

    const DXGI_FORMAT typedHints[] = {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB};
    const DXGI_FORMAT targetFormats[] = {DXGI_FORMAT_R8G8B8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB};

    for (DXGI_FORMAT hint : typedHints)
    {
        for (DXGI_FORMAT targetFmt : targetFormats)
        {
            auto target = Texture(Descriptor(32, 18, targetFmt));
            D3D11_TEXTURE2D_DESC targetDesc{};
            target->GetDesc(&targetDesc);

            // Left slice (eye 0)
            Check(CaptureDesktopViewerEyeSlice(stereo.Get(), 0, hint), "capture left slice from typeless array");
            Check(vr_desktop_mirror::StepDesktopViewer(smoother, 1'000'000'000, 1, {}, coverHalf, coverHalf,
                                                       1920, 1080, {0, 90.0f, 0.0f, false}, constants, frustum),
                  "step viewer for left eye");
            Check(DrawDesktopViewer(g_desktopMirrorEyeCopy, g_desktopMirrorEyeSrv, g_desktopMirrorEyeSrvFormat,
                                    target.Get(), targetDesc, constants) &&
                      Solid(target.Get(), leftColor, 1),
                  "left eye slice draws with exact sRGB/UNORM conversion");

            // Right slice (eye 1)
            Check(CaptureDesktopViewerEyeSlice(stereo.Get(), 1, hint), "capture right slice from typeless array");
            Check(vr_desktop_mirror::StepDesktopViewer(smoother, 1'016'666'666, 1, {}, coverHalf, coverHalf,
                                                       1920, 1080, {1, 90.0f, 0.0f, false}, constants, frustum),
                  "step viewer for right eye");
            Check(DrawDesktopViewer(g_desktopMirrorEyeCopy, g_desktopMirrorEyeSrv, g_desktopMirrorEyeSrvFormat,
                                    target.Get(), targetDesc, constants) &&
                      Solid(target.Get(), rightColor, 1),
                  "right eye slice draws with exact sRGB/UNORM conversion");
        }
    }

    Check(Pixels(stereo.Get(), 0) == leftOrig && Pixels(stereo.Get(), 1) == rightOrig,
          "stereo swapchain array slices remain unmodified");
}

void TestFovZoomAndRotatedProjection()
{
    const auto stereoDesc = Descriptor(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, 2);
    auto stereo = Texture(stereoDesc);
    std::vector<uint32_t> gradient(64 * 64);
    for (UINT y = 0; y < 64; ++y)
    {
        for (UINT x = 0; x < 64; ++x)
        {
            const uint32_t r = static_cast<uint32_t>(std::lround(255.0 * (x + 0.5) / 64.0));
            const uint32_t g = static_cast<uint32_t>(std::lround(255.0 * (y + 0.5) / 64.0));
            gradient[static_cast<size_t>(y) * 64 + x] = 0xff000000u | (g << 8) | r;
        }
    }
    g_context->UpdateSubresource(stereo.Get(), 0, nullptr, gradient.data(), 64 * 4, 0);
    PaintSlice(stereo.Get(), 64, 64, 1, 0xffffffffu);

    auto target = Texture(Descriptor(64, 36, DXGI_FORMAT_R8G8B8A8_UNORM));
    D3D11_TEXTURE2D_DESC targetDesc{};
    target->GetDesc(&targetDesc);

    const float coverHalf = std::atan(1.376f); // ~54 deg half-angle
    vr_desktop_mirror::RotationSmootherState smoother{};
    vr_desktop_mirror::ShaderConstants constants{};
    vr_desktop_mirror::FrustumResult frustum{};

    // Zoomed-in 60 deg HFOV + 5 deg yaw offset between smoothed and actual camera.
    const vr_desktop_mirror::Quat q0 = vr_desktop_mirror::FromYawPitchRoll(0.0f, 0.0f, 0.0f);
    const vr_desktop_mirror::Quat q1 = vr_desktop_mirror::FromYawPitchRoll(5.0f * vr_desktop_mirror::kDegToRad, 0.0f, 0.0f);
    vr_desktop_mirror::StepDesktopViewer(smoother, 1'000'000'000, 1, q0, coverHalf, coverHalf,
                                         64, 36, {0, 60.0f, 0.8f, false}, constants, frustum);
    vr_desktop_mirror::ViewerParams params{0, 60.0f, 0.8f, false};
    params.verticalFramingPercent = 12.0f;
    vr_desktop_mirror::StepDesktopViewer(smoother, 1'011'111'111, 1, q1, coverHalf, coverHalf,
                                         64, 36, params, constants, frustum);
    Check(constants.rotRow0[3] > 0.1f, "vertical framing provides a real offset to the shader");

    Check(CaptureDesktopViewerEyeSlice(stereo.Get(), 0, DXGI_FORMAT_R8G8B8A8_UNORM) &&
              DrawDesktopViewer(g_desktopMirrorEyeCopy, g_desktopMirrorEyeSrv, g_desktopMirrorEyeSrvFormat,
                                target.Get(), targetDesc, constants),
          "zoomed, rotated, and shifted reprojection renders");

    const auto output = Pixels(target.Get());
    bool matchesCpuProjection = output.size() == 64u * 36u;
    for (UINT y = 0; matchesCpuProjection && y < 36; ++y)
    {
        for (UINT x = 0; x < 64; ++x)
        {
            const float u = (static_cast<float>(x) + 0.5f) / 64.0f;
            const float v = (static_cast<float>(y) + 0.5f) / 36.0f;
            float eu = 0.0f, ev = 0.0f;
            if (!vr_desktop_mirror::ProjectDesktopUv(constants, u, v, eu, ev))
            {
                matchesCpuProjection = false;
                break;
            }
            const uint32_t pixel = output[static_cast<size_t>(y) * 64 + x];
            const int gotR = static_cast<int>(pixel & 255);
            const int gotG = static_cast<int>((pixel >> 8) & 255);
            const int expR = static_cast<int>(std::lround(eu * 255.0f));
            const int expG = static_cast<int>(std::lround(ev * 255.0f));
            if (std::abs(gotR - expR) > 3 || std::abs(gotG - expG) > 3)
            {
                matchesCpuProjection = false;
                break;
            }
        }
    }
    Check(matchesCpuProjection, "GPU shader output matches ProjectDesktopUv math across full 64x36 frame");
}

bool SameState(const D3DStateBackup& a, const D3DStateBackup& b)
{
    return !std::memcmp(a.rtvs, b.rtvs, sizeof(a.rtvs)) && a.dsv == b.dsv &&
           a.numViewports == b.numViewports &&
           !std::memcmp(a.viewports, b.viewports, a.numViewports * sizeof(D3D11_VIEWPORT)) &&
           a.rasterizer == b.rasterizer && a.blend == b.blend &&
           !std::memcmp(a.blendFactor, b.blendFactor, sizeof(a.blendFactor)) &&
           a.sampleMask == b.sampleMask && a.depthStencil == b.depthStencil && a.stencilRef == b.stencilRef &&
           a.inputLayout == b.inputLayout && a.topology == b.topology &&
           a.vs == b.vs && a.ps == b.ps && a.gs == b.gs &&
           a.psSrv0 == b.psSrv0 && a.psSampler0 == b.psSampler0;
}

class LifetimeMarker final : public IUnknown
{
    ULONG refs_{1};
    std::shared_ptr<bool> released_;
public:
    explicit LifetimeMarker(std::shared_ptr<bool> released) : released_(std::move(released)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override
    {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (iid != __uuidof(IUnknown)) return E_NOINTERFACE;
        *out = this;
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }
    ULONG STDMETHODCALLTYPE Release() override
    {
        const ULONG rem = --refs_;
        if (!rem)
        {
            *released_ = true;
            delete this;
        }
        return rem;
    }
};

void TestStateAndLifetime()
{
    const auto d = Descriptor(16, 16);
    auto stereo = Texture(Descriptor(16, 16, DXGI_FORMAT_R8G8B8A8_UNORM, 2));
    PaintSlice(stereo.Get(), 16, 16, 0, 0xff224466u);
    PaintSlice(stereo.Get(), 16, 16, 1, 0xff88aaccu);
    Check(CaptureDesktopViewerEyeSlice(stereo.Get(), 0, DXGI_FORMAT_R8G8B8A8_UNORM), "capture eye for state test");

    auto nativeTarget = Texture(d);
    auto target = Texture(d);
    ComPtr<ID3D11RenderTargetView> rtv;
    Check(SUCCEEDED(g_device->CreateRenderTargetView(nativeTarget.Get(), nullptr, &rtv)), "native RTV");

    D3D11_BUFFER_DESC cbDesc{};
    cbDesc.ByteWidth = 16;
    cbDesc.Usage = D3D11_USAGE_DEFAULT;
    cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
    ComPtr<ID3D11Buffer> nativeCb;
    Check(SUCCEEDED(g_device->CreateBuffer(&cbDesc, nullptr, &nativeCb)), "native PS CB0");

    static constexpr char kLinkedPs[] = R"(
interface IColor { float4 Evaluate(); };
class ColorChoice : IColor { float4 value; float4 Evaluate() { return value; } };
ColorChoice nativeColor;
IColor chosenColor;
float4 main() : SV_Target { return chosenColor.Evaluate(); }
)";
    const auto code = Compile(kLinkedPs, "main", "ps_5_0");
    ComPtr<ID3D11ClassLinkage> linkage;
    ComPtr<ID3D11ClassInstance> instance;
    ComPtr<ID3D11PixelShader> linkedPs;
    const bool ready = code &&
        SUCCEEDED(g_device->CreateClassLinkage(&linkage)) &&
        SUCCEEDED(g_device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(),
                                              linkage.Get(), &linkedPs)) &&
        SUCCEEDED(linkage->CreateClassInstance("ColorChoice", 0, 0, 0, 0, &instance));
    Check(ready, "dynamic shader linkage fixture created");
    if (!ready)
        return;

    auto* rtvPtr = rtv.Get();
    auto* cbPtr = nativeCb.Get();
    auto* clsPtr = instance.Get();
    const D3D11_VIEWPORT vps[] = {{1, 1, 8, 8, 0, 1}};
    g_context->OMSetRenderTargets(1, &rtvPtr, nullptr);
    g_context->RSSetViewports(1, vps);
    g_context->PSSetShader(linkedPs.Get(), &clsPtr, 1);
    g_context->PSSetConstantBuffers(0, 1, &cbPtr);

    D3DStateBackup before, after;
    before.Capture(g_context);

    vr_desktop_mirror::RotationSmootherState smoother{};
    vr_desktop_mirror::ShaderConstants constants{};
    vr_desktop_mirror::FrustumResult frustum{};
    vr_desktop_mirror::StepDesktopViewer(smoother, 1'000'000'000, 1, {}, std::atan(1.0f), std::atan(1.0f),
                                         16, 16, {0, 90.0f, 0.0f, false}, constants, frustum);
    Check(DrawDesktopViewer(g_desktopMirrorEyeCopy, g_desktopMirrorEyeSrv, g_desktopMirrorEyeSrvFormat,
                            target.Get(), d, constants) &&
              Solid(target.Get(), 0xff224466u, 1),
          "DrawDesktopViewer executes cleanly over dynamically linked native shader");

    after.Capture(g_context);
    Check(SameState(before, after), "D3D11 pipeline state restored identically");
    before.Release();
    after.Release();

    ComPtr<ID3D11Buffer> actualCb;
    g_context->PSGetConstantBuffers(0, 1, &actualCb);
    Check(actualCb.Get() == nativeCb.Get(), "PS constant buffer slot 0 restored identically");

    ComPtr<ID3D11PixelShader> actualPs;
    ID3D11ClassInstance* actualCls = nullptr;
    UINT count = 1;
    g_context->PSGetShader(&actualPs, &actualCls, &count);
    Check(actualPs.Get() == linkedPs.Get() && count == 1 && actualCls == instance.Get(),
          "Dynamic shader class linkage instance restored");
    if (actualCls)
        actualCls->Release();

    g_context->ClearState();
    Check(DrawDesktopViewer(g_desktopMirrorEyeCopy, g_desktopMirrorEyeSrv, g_desktopMirrorEyeSrvFormat,
                            target.Get(), d, constants),
          "DrawDesktopViewer runs with zero preexisting viewports");
    UINT vpCount = 0;
    g_context->RSGetViewports(&vpCount, nullptr);
    Check(vpCount == 0, "Zero preexisting viewports remain zero");

    // Verify DrawDesktopViewer never retains a backbuffer reference across frames.
    const GUID lifetimeGuid = {0x9d6d0e1a, 0x3b6c, 0x45f2, {0x8e, 0x11, 0x42, 0x77, 0x99, 0x12, 0xab, 0xcd}};
    auto destroyed = std::make_shared<bool>(false);
    auto* marker = new LifetimeMarker(destroyed);
    Check(SUCCEEDED(target->SetPrivateDataInterface(lifetimeGuid, marker)), "backbuffer lifetime marker attached");
    marker->Release();
    target.Reset();
    g_context->Flush();
    Check(*destroyed, "DrawDesktopViewer drops temporary backbuffer RTV immediately before returning");
}

void TestMotionBlurShaderPath()
{
    auto stereo = Texture(Descriptor(128, 64, DXGI_FORMAT_R8G8B8A8_UNORM, 2));
    std::vector<uint32_t> split(128u * 64u);
    for (UINT y = 0; y < 64; ++y)
        for (UINT x = 0; x < 128; ++x)
            split[static_cast<size_t>(y) * 128u + x] = (x < 64) ? 0xff000000u : 0xffffffffu;
    g_context->UpdateSubresource(stereo.Get(), 0, nullptr, split.data(), 128 * 4, 0);
    PaintSlice(stereo.Get(), 128, 64, 1, 0xffffffffu);
    Check(CaptureDesktopViewerEyeSlice(stereo.Get(), 0, DXGI_FORMAT_R8G8B8A8_UNORM), "capture split texture for blur");

    auto renderWithBlur = [&](bool enabled, float strength) {
        auto target = Texture(Descriptor(128, 72, DXGI_FORMAT_R8G8B8A8_UNORM));
        D3D11_TEXTURE2D_DESC targetDesc{};
        target->GetDesc(&targetDesc);
        vr_desktop_mirror::RotationSmootherState smoother{};
        vr_desktop_mirror::ShaderConstants constants{};
        vr_desktop_mirror::FrustumResult frustum{};
        const float coverHalfX = std::atan(1.376f);
        const float coverHalfY = std::atan(1.428f);
        int64_t t = 1'000'000'000;
        const vr_desktop_mirror::ViewerParams params{0, 55.0f, 0.0f, false, enabled, strength};
        for (int i = 0; i < 20; ++i)
        {
            const float yaw = static_cast<float>(i) * 2.0f * vr_desktop_mirror::kDegToRad;
            vr_desktop_mirror::StepDesktopViewer(
                smoother, t, 1, vr_desktop_mirror::FromYawPitchRoll(yaw, 0.0f, 0.0f),
                coverHalfX, coverHalfY, 128, 72, params, constants, frustum);
            t += 11'111'111;
        }
        Check(DrawDesktopViewer(g_desktopMirrorEyeCopy, g_desktopMirrorEyeSrv, g_desktopMirrorEyeSrvFormat,
                                target.Get(), targetDesc, constants),
              "DrawDesktopViewer renders motion blur pass");
        return Pixels(target.Get());
    };

    const auto pxOff = renderWithBlur(false, 1.0f);
    const auto pxLow = renderWithBlur(true, 0.25f);
    const auto pxHigh = renderWithBlur(true, 1.0f);

    auto redAt = [](const std::vector<uint32_t>& px, UINT x, UINT y) -> int {
        return static_cast<int>(px[static_cast<size_t>(y) * 128u + x] & 255u);
    };
    auto countTransitionCols = [&](const std::vector<uint32_t>& px) {
        int count = 0;
        for (UINT x = 0; x < 128; ++x)
        {
            const int r = redAt(px, x, 36);
            if (r >= 8 && r <= 247)
                ++count;
        }
        return count;
    };

    const int colsOff = countTransitionCols(pxOff);
    const int colsLow = countTransitionCols(pxLow);
    const int colsHigh = countTransitionCols(pxHigh);
    Check(redAt(pxOff, 60, 36) <= 2 && redAt(pxOff, 67, 36) >= 253,
          "Blur off keeps crisp vertical edge without smearing");
    Check(colsLow > colsOff && colsHigh > colsLow,
          "Motion blur widens seam smoothly and scales with blur strength slider");
    Check(redAt(pxHigh, 59, 36) >= redAt(pxOff, 59, 36) &&
              redAt(pxHigh, 68, 36) <= redAt(pxOff, 68, 36),
          "High blur blends symmetrically across vertical step edge");
    Check(redAt(pxHigh, 0, 36) <= 2 && redAt(pxHigh, 127, 36) >= 253,
          "Side image boundaries keep valid clamped image color without black borders");
}

void TestTravelAndObjectBlur()
{
    using namespace vr_desktop_mirror;
    constexpr UINT w=160, h=128;
    constexpr auto format=DXGI_FORMAT_R8G8B8A8_UNORM;
    auto stereo=Texture(Descriptor(w,h,format,2));
    auto target=Texture(Descriptor(w,h,format));
    auto depth=Texture(Descriptor(w,h,DXGI_FORMAT_R32_FLOAT));
    ComPtr<ID3D11ShaderResourceView> depthSrv;
    Check(SUCCEEDED(g_device->CreateShaderResourceView(depth.Get(),nullptr,&depthSrv)), "viewer depth SRV");
    std::vector<float> depths(w*h);
    for (UINT y=0;y<h;++y)
        std::fill_n(depths.data()+y*w,w,y<h/2?1.f:.01f);
    g_context->UpdateSubresource(depth.Get(),0,nullptr,depths.data(),w*sizeof(float),0);
    auto paint=[&](UINT edge,int64_t time) {
        std::vector<uint32_t> colors(w*h);
        for (UINT y=0;y<h;++y)
            for (UINT x=0;x<w;++x)
                colors[y*w+x]=((x>=edge&&x<edge+16)||x>=130)?0xffffffff:0xff000000;
        g_context->UpdateSubresource(stereo.Get(),0,nullptr,colors.data(),w*4,0);
        return CaptureDesktopViewerEyeSlice(stereo.Get(),0,format,time);
    };
    Check(paint(92,1000000000) && paint(80,1011111111), "two real eye samples");
    auto render=[&](const ShaderConstants& c,ID3D11ShaderResourceView* d) {
        Check(DrawDesktopViewer(g_desktopMirrorEyeCopy,g_desktopMirrorEyeSrv,format,target.Get(),
            Descriptor(w,h,format),c,nullptr,false,g_desktopMirrorHistorySrv,nullptr,nullptr,d), "viewer motion draw");
        return Pixels(target.Get());
    };
    ShaderConstants c{};
    const auto sharp=render(c,nullptr);
    c.motionDepth[0]=0; c.motionDepth[1]=1; c.motionDepth[3]=1;
    c.translation[0]=.15f; c.translation[3]=1;
    c.historyRow0[0]=c.historyRow1[1]=c.historyRow2[2]=1;
    c.historyRow0[3]=c.historyRow1[3]=.5f;
    c.motionProjection[0]=c.motionProjection[1]=1.f;
    const auto moving=render(c,depthSrv.Get());
    Check(!sharp.empty() && !moving.empty(),"read moving frame");
    if(sharp.empty() || moving.empty()) return;
    const auto nearPixel=40*w+79, farPixel=90*w+79;
    Check((moving[nearPixel]&255)>(sharp[nearPixel]&255)+8 && moving[farPixel]==sharp[farPixel], "near objects streak more than distant ones on translation");
    c.priorBasis[1][3]=1.f;
    Check(render(c,depthSrv.Get())[nearPixel]==sharp[nearPixel],"near field stays clear without the first-person packet");
    c.priorBasis[1][3]=.4f;
    Check(render(c,depthSrv.Get())[nearPixel]==moving[nearPixel],"farther scenery keeps motion blur without the first-person packet");
    c.priorBasis[1][3]=0.f;
    // Same moving scene edge, first on the local arm, then outside its silhouette.
    c.foreground.uvToTangent[0]=2;c.foreground.uvToTangent[1]=-2;
    c.foreground.uvToTangent[2]=-1;c.foreground.uvToTangent[3]=1;
    auto& local=c.foreground.segments[0];
    local.a[0]=-.05f;local.b[0]=.05f;local.a[1]=local.b[1]=.37f;
    local.a[2]=local.b[2]=1.f;local.a[3]=local.b[3]=.06f;
    c.foreground.bounds[0]=-.12f;c.foreground.bounds[1]=.30f;
    c.foreground.bounds[2]=.12f;c.foreground.bounds[3]=.44f;
    auto protectedArm=render(c,depthSrv.Get());
    Check(protectedArm[nearPixel]==sharp[nearPixel], "walking leaves the tracked arm sharp");
    // A weapon lies in the periphery, outside the arm capsule. Give its
    // oriented model box a face on the same high-contrast test edge.
    auto& box=c.foreground.weaponBox[0];
    box[0][0]=10;box[1][1]=10;box[1][3]=-7;
    box[2][2]=10;box[2][3]=-10;
    const auto weaponPixel=19*w+79;
    Check(moving[weaponPixel]!=sharp[weaponPixel] && protectedArm[weaponPixel]!=sharp[weaponPixel] &&
          render(c,depthSrv.Get())[weaponPixel]==sharp[weaponPixel],
          "full-strength strafe preserves the held weapon at the edge");
    // Move the box edge across one scene sample. The rim must retain
    // some blur instead of revealing the outline of a sharp rectangle.
    box[2][2]=1000;box[2][3]=-1000;
    const float rayY=1.f-2.f*19.5f/h;
    box[1][3]=.96f-10.f*rayY;
    const auto featherPixel=render(c,depthSrv.Get())[weaponPixel]&255;
    Check(featherPixel>(sharp[weaponPixel]&255) && featherPixel<(moving[weaponPixel]&255),
          "the weapon box feathers between sharp geometry and moving background");
    box[1][3]=-7;
    box[2][2]=10;box[2][3]=-10;
    c.blurParams[0]=1;c.blurRow0[2]=.08f;
    auto turning=render(c,depthSrv.Get());
    Check(turning[nearPixel]!=sharp[nearPixel], "turning can still blur the arm");
    Check(turning[weaponPixel]!=sharp[weaponPixel],"camera turns may blur the weapon in the periphery");
    c.blurParams[0] = 0;
    c.motionDepth[2] = 1;
    Check(render(c,depthSrv.Get())[nearPixel] == sharp[nearPixel],
          "tracked arms exclude both scene exposures at once");

    // An object travels alongside the camera: the eye sees a stationary edge.
    // Its +12px residual cancels the -12px parallax at equal shutter strengths.
    Check(paint(80,1022222222), "third real sample retains the stationary object edge");
    std::memset(c.foreground.weaponBox,0,sizeof(c.foreground.weaponBox));
    const auto vehicleEdge = 18*w+80; // away from the local arm, still at near depth
    c.translation[0] = -.15f;
    c.translation[3] = 1;
    c.motionDepth[2] = 0;
    const auto travelOnly = render(c,depthSrv.Get())[vehicleEdge];
    c.translation[3] = 0;
    c.motionDepth[2] = 1;
    const auto objectOnly = render(c,depthSrv.Get())[vehicleEdge];
    c.translation[3] = 1;
    const auto equal = render(c,depthSrv.Get())[vehicleEdge];
    c.motionDepth[2] = .5f;
    const auto unequal = render(c,depthSrv.Get())[vehicleEdge];
    c.translation[3] = .5f;
    c.motionDepth[2] = 0;
    const auto halfTravel = render(c,depthSrv.Get())[vehicleEdge];
    Check(travelOnly != sharp[vehicleEdge] && objectOnly != sharp[vehicleEdge],
          "either slider can expose a vehicle that keeps pace with the player");
    Check(equal == sharp[vehicleEdge] && unequal == halfTravel && unequal != equal && unequal != travelOnly,
          "independently weighted velocities cancel in one exposure");
    Check(paint(92,1033333333) && paint(80,1044444444), "restore independently moving edge");
    c.foreground={};c.blurParams[0]=0;
    Check(render(c,nullptr)==sharp,"missing depth preserves image");
    c={};
    c.historyRow0[0]=c.historyRow1[1]=c.historyRow2[2]=1;
    c.historyRow0[3]=c.historyRow1[3]=.5f;c.motionDepth[2]=1;
    auto objects=render(c,nullptr);
    Check(!objects.empty() && (objects[18*w+80]&255)<(sharp[18*w+80]&255) && objects[64*w+80]==sharp[64*w+80] &&
          objects[64*w+129]==sharp[64*w+129],"a moving object blurs in the periphery and stays sharp at the reticle");
    // The same world turn contributes once when both boxes see it. The
    // narrow protected centre still receives the original camera effect.
    c.motionDepth[2]=0; c.blurParams[0]=1; c.blurRow0[2]=.15f;
    const auto cameraOnly=render(c,nullptr);
    c.historyRow0[2]=.08f; c.motionDepth[2]=1;
    Check(render(c,nullptr)[64*w+80]==cameraOnly[64*w+80],
          "Halo-style centre contributes zero over camera turn blur");
    c.historyRow0[2]=0;c.blurParams[0]=0;
    c.historyRow2[3] = .4f;
    Check(render(c,nullptr) == objects, "camera history cannot double-expose the object blur");
}

void TestComposedFrameMotionBlurShaderPath()
{
    using namespace vr_desktop_mirror;
    constexpr UINT width = 128, height = 64;
    constexpr auto format = DXGI_FORMAT_R8G8B8A8_UNORM;
    auto stereo = Texture(Descriptor(width, height, format, 2));
    auto target = Texture(Descriptor(width, height, format));
    D3D11_TEXTURE2D_DESC targetDesc{};
    target->GetDesc(&targetDesc);

    // A bright foreground shape moves across a static background while the
    // camera stays still. Only the current foreground shape should be visible.
    const auto paintFrame = [&](UINT armLeft) {
        std::vector<uint32_t> pixels(width * height, 0xff000000u);
        for (UINT y = 0; y < height; ++y)
            for (UINT x = 0; x < width; ++x)
                if ((x >= armLeft && x < armLeft + 16) || (x >= 60 && x < 68))
                    pixels[y * width + x] = 0xffffffffu;
        g_context->UpdateSubresource(stereo.Get(), 0, nullptr, pixels.data(), width * 4, 0);
    };
    RotationSmootherState smoother{};
    ShaderConstants constants{};
    FrustumResult frustum{};
    const ViewerParams params{0, 90.0f, 0.0f, false, true, 1.0f};
    constexpr int64_t first = 1'000'000'000;
    constexpr int64_t second = first + 11'111'111;
    const auto captureAndStep = [&](UINT armLeft, int64_t time) {
        paintFrame(armLeft);
        return CaptureDesktopViewerEyeSlice(stereo.Get(), 0, format, time) &&
            StepDesktopViewer(smoother, time, 1, {}, kPi / 4.0f, std::atan(0.5f), width, height,
                              params, constants, frustum, g_desktopMirrorHistoryTimeNs);
    };
    Check(captureAndStep(32, first) && captureAndStep(80, second) && constants.historyRow2[3] == 0.0f,
          "Capture two complete composed frames for motion blur");

    // The additional shader texture slot must be restored to the game.
    ID3D11ShaderResourceView* const nativeSrv = g_desktopMirrorEyeSrv;
    g_context->PSSetShaderResources(1, 1, &nativeSrv);
    Check(DrawDesktopViewer(g_desktopMirrorEyeCopy, g_desktopMirrorEyeSrv, g_desktopMirrorEyeSrvFormat,
                            target.Get(), targetDesc, constants, nullptr, false, g_desktopMirrorHistorySrv),
          "Render the current eye with camera-turn blur enabled");
    ComPtr<ID3D11ShaderResourceView> restored;
    g_context->PSGetShaderResources(1, 1, &restored);
    Check(restored.Get() == nativeSrv, "Composed history restores pixel shader slot one");
    ID3D11ShaderResourceView* nullSrv = nullptr;
    g_context->PSSetShaderResources(1, 1, &nullSrv);

    const auto px = Pixels(target.Get());
    const auto redAt = [&](UINT x) { return px[(height / 2) * width + x] & 255u; };
    Check(redAt(88)==255 && redAt(40)==0 && redAt(64)==255,
          "current glove and stationary landmark are visible while the old glove is gone");
    auto sharpConstants = constants;
    sharpConstants.blurParams[0] = 0.0f;
    Check(DrawDesktopViewer(g_desktopMirrorEyeCopy, g_desktopMirrorEyeSrv, g_desktopMirrorEyeSrvFormat,
                            target.Get(), targetDesc, sharpConstants, nullptr, false, nullptr),
          "Render the same current eye as a sharp reference");
    Check(px == Pixels(target.Get()),
          "camera-turn blur cannot smear the arms or leave an old silhouette during a pure strafe");
}

void TestIndependentOverlays()
{
    constexpr UINT size=32;
    const auto desc=Descriptor(size,size,DXGI_FORMAT_R8G8B8A8_UNORM);
    auto scene=Texture(desc), art=Texture(desc), hud=Texture(desc), target=Texture(desc);
    PaintSlice(scene.Get(),size,size,0,0xff000000);
    PaintSlice(art.Get(),size,size,0,0xff0000ff);
    PaintSlice(hud.Get(),size,size,0,0xff00ff00);
    ComPtr<ID3D11ShaderResourceView> artView,hudView;
    Check(SUCCEEDED(g_device->CreateShaderResourceView(art.Get(),nullptr,&artView)) &&
          SUCCEEDED(g_device->CreateShaderResourceView(hud.Get(),nullptr,&hudView)), "overlay texture views");
    Check(CaptureDesktopViewerEyeSlice(scene.Get(),0,desc.Format),"overlay fixture captures scene");
    vr_desktop_mirror::ShaderConstants c{};
    auto& p=c.reticles[0];
    p.right[0]=p.up[1]=p.normal[2]=1;
    p.right[3]=p.up[3]=2;
    p.origin[0]=0.5f; p.origin[2]=-1;
    for (int flags=0;flags<4;++flags) {
        Check(DrawDesktopViewer(g_desktopMirrorEyeCopy,g_desktopMirrorEyeSrv,desc.Format,
            target.Get(),desc,c,nullptr,false,nullptr,flags&1 ? artView.Get():nullptr,
            flags&2 ? hudView.Get():nullptr),"draw independent overlay combination");
        const auto pixels=Pixels(target.Get());
        const uint32_t background=flags&2 ? 0xff00ff00u : 0xff000000u;
        Check(pixels.size()==size*size && pixels[16*size+16]==background &&
              pixels[16*size+24]==(flags&1 ? 0xff0000ffu : background),
              "reticle stays on off-centre aim with HUD on or off");
    }

    // Place the second reticle on the opposite side of the first using
    // different artwork and opacity. Missing primary art must leave it visible.
    auto secondary=Texture(desc);
    PaintSlice(secondary.Get(),size,size,0,0xffff0000);
    ComPtr<ID3D11ShaderResourceView> secondaryView;
    Check(SUCCEEDED(g_device->CreateShaderResourceView(secondary.Get(),nullptr,&secondaryView)),
          "secondary reticle texture view");
    c.reticles[1]=p;
    c.reticles[1].origin[0]=-.5f;
    c.reticles[1].normal[3]=.5f;
    auto* previousSlotFive=hudView.Get();
    g_context->PSSetShaderResources(5,1,&previousSlotFive);
    for (bool primary : {true,false}) {
        Check(DrawDesktopViewer(g_desktopMirrorEyeCopy,g_desktopMirrorEyeSrv,desc.Format,
            target.Get(),desc,c,nullptr,false,nullptr,primary ? artView.Get() : nullptr,
            nullptr,nullptr,0.f,secondaryView.Get()),"draw independently tinted reticles");
        const auto pixels=Pixels(target.Get());
        Check(pixels.size()==size*size &&
              pixels[16*size+8]==0xff800000u &&
              pixels[16*size+24]==(primary ? 0xff0000ffu : 0xff000000u),
              "each eye-view reticle uses its own art and tint");
    }
    ComPtr<ID3D11ShaderResourceView> restored;
    g_context->PSGetShaderResources(5,1,&restored);
    Check(restored.Get()==previousSlotFive,"secondary reticle slot is restored");
    ID3D11ShaderResourceView* empty=nullptr;
    g_context->PSSetShaderResources(5,1,&empty);

    // The radar and visor can occupy the picture bars around a square eye.
    // Backbuffer pixels may be stretched a second time by the game client.
    const D3D11_VIEWPORT cropped{8,0,16,32,0,1};
    for (float clientAspect : {1.f, 16.f/9.f}) {
        Check(DrawDesktopViewer(g_desktopMirrorEyeCopy,g_desktopMirrorEyeSrv,desc.Format,
            target.Get(),desc,c,&cropped,true,nullptr,nullptr,hudView.Get(),nullptr,clientAspect),
            "camera crop with independent visor");
        auto pixels=Pixels(target.Get());
        Check(pixels.size()==size*size && pixels[16*size+1]==0xff00ff00 &&
              pixels[size+1]==(clientAspect==1.f ? 0xff000000 : 0xff00ff00),
              "the visor fits the displayed 16:9 frame across eye and window shapes");
    }
}
void TestSixteenByNineViewportAndLetterbox()
{
    const uint32_t fillColor = 0xff336699u;
    auto stereo = Texture(Descriptor(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM, 2));
    PaintSlice(stereo.Get(), 64, 64, 0, fillColor);
    PaintSlice(stereo.Get(), 64, 64, 1, fillColor);
    Check(CaptureDesktopViewerEyeSlice(stereo.Get(), 0, DXGI_FORMAT_R8G8B8A8_UNORM), "capture eye for 16:9 viewport");

    const float coverHalf = std::atan(1.0f);
    vr_desktop_mirror::RotationSmootherState smoother{};
    vr_desktop_mirror::ShaderConstants constants{};
    vr_desktop_mirror::FrustumResult frustum{};

    // Square window -> vertical letterbox bars in 64x64 target.
    {
        auto squareTarget = Texture(Descriptor(64, 64, DXGI_FORMAT_R8G8B8A8_UNORM));
        D3D11_TEXTURE2D_DESC td{};
        squareTarget->GetDesc(&td);
        vr_desktop_mirror::TargetViewport vp{};
        Check(vr_desktop_mirror::ComputeTargetViewport(64, 64, 64, 64, true, vp) && vp.letterboxed,
              "64x64 computes letterboxed 16:9 viewport");
        Check(vr_desktop_mirror::StepDesktopViewer(
                  smoother, 1'000'000'000, 1, {}, coverHalf, coverHalf,
                  vp.frustumWidth, vp.frustumHeight, {0, 90.0f, 0.0f, false}, constants, frustum),
              "step viewer for 16:9 letterbox");
        const D3D11_VIEWPORT d3dVp{vp.left, vp.top, vp.width, vp.height, 0.0f, 1.0f};
        Check(DrawDesktopViewer(g_desktopMirrorEyeCopy, g_desktopMirrorEyeSrv, g_desktopMirrorEyeSrvFormat,
                                squareTarget.Get(), td, constants, &d3dVp, vp.letterboxed),
              "draw 16:9 letterbox pass");
        const auto px = Pixels(squareTarget.Get());
        Check(px[2u * 64u + 32u] == 0xff000000u && px[61u * 64u + 32u] == 0xff000000u &&
                  px[32u * 64u + 32u] == fillColor,
              "Square target has clean black letterbox bars and solid 16:9 center");
    }

    // Ultrawide window -> horizontal pillarbox bars in 128x36 target.
    {
        auto wideTarget = Texture(Descriptor(128, 36, DXGI_FORMAT_R8G8B8A8_UNORM));
        D3D11_TEXTURE2D_DESC td{};
        wideTarget->GetDesc(&td);
        vr_desktop_mirror::TargetViewport vp{};
        Check(vr_desktop_mirror::ComputeTargetViewport(128, 36, 128, 36, true, vp) && vp.letterboxed,
              "128x36 computes pillarboxed 16:9 viewport");
        Check(vr_desktop_mirror::StepDesktopViewer(
                  smoother, 1'016'666'666, 1, {}, coverHalf, coverHalf,
                  vp.frustumWidth, vp.frustumHeight, {0, 90.0f, 0.0f, false}, constants, frustum),
              "step viewer for 16:9 pillarbox");
        const D3D11_VIEWPORT d3dVp{vp.left, vp.top, vp.width, vp.height, 0.0f, 1.0f};
        Check(DrawDesktopViewer(g_desktopMirrorEyeCopy, g_desktopMirrorEyeSrv, g_desktopMirrorEyeSrvFormat,
                                wideTarget.Get(), td, constants, &d3dVp, vp.letterboxed),
              "draw 16:9 pillarbox pass");
        const auto px = Pixels(wideTarget.Get());
        Check(px[18u * 128u + 2u] == 0xff000000u && px[18u * 128u + 125u] == 0xff000000u &&
                  px[18u * 128u + 64u] == fillColor,
              "Ultrawide target has clean black pillarbox bars and solid 16:9 center");
    }
}
} // namespace

int main()
{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    const D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, &level, 1,
                                 D3D11_SDK_VERSION, &device, nullptr, &context)))
        return 2;
    g_device = device.Get();
    g_context = context.Get();

    TestLeftRightSliceCaptureAndSrgbPaths();
    TestFovZoomAndRotatedProjection();
    TestStateAndLifetime();
    TestMotionBlurShaderPath();
    TestTravelAndObjectBlur();
    TestComposedFrameMotionBlurShaderPath();
    TestSixteenByNineViewportAndLetterbox();
    TestIndependentOverlays();

    context->ClearState();
    ReleaseDesktopViewerResources();
    if (g_blitVs) g_blitVs->Release();
    if (g_blitSampler) g_blitSampler->Release();
    if (g_blitRasterizer) g_blitRasterizer->Release();
    if (g_blitDepthOff) g_blitDepthOff->Release();
    g_device = nullptr;
    g_context = nullptr;
    if (!g_failures)
        std::puts("vr_desktop_mirror_d3d11_tests passed");
    return g_failures ? 1 : 0;
}
