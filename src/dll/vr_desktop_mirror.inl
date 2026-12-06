// Included by vr.cpp and the focused D3D11 WARP test fixture after vr_desktop_mirror_logic.h.
// Captures the selected finished eye slice from the OpenXR stereo array swapchain while
// acquired, then renders a perspective-exact, smoothed, horizon-optional desktop view onto
// the game's backbuffer without ever caching a backbuffer reference across frames.
namespace
{
ID3D11Texture2D* g_desktopMirrorEyeCopy{};
ID3D11ShaderResourceView* g_desktopMirrorEyeSrv{};
D3D11_TEXTURE2D_DESC g_desktopMirrorEyeCopyDesc{};
DXGI_FORMAT g_desktopMirrorEyeSrvFormat{DXGI_FORMAT_UNKNOWN};
ID3D11PixelShader* g_desktopViewerPs[3]{};
ID3D11Buffer* g_desktopViewerCb{};
vr_desktop_mirror::RotationSmootherState g_desktopMirrorSmoother{};
std::atomic<float> g_desktopMirrorLastEffectiveHfov{0.0f};
std::atomic<float> g_desktopMirrorLastMaxHfov{0.0f};

template<class Shader>
struct DesktopViewerShaderBinding
{
    Shader* shader{};
    ID3D11ClassInstance* classes[D3D11_SHADER_MAX_INTERFACES]{};
    UINT count{D3D11_SHADER_MAX_INTERFACES};
    ~DesktopViewerShaderBinding()
    {
        if (shader)
            shader->Release();
        for (auto* instance : classes)
            if (instance)
                instance->Release();
    }
};

void ResetDesktopViewerReadout() noexcept
{
    g_desktopMirrorLastEffectiveHfov.store(0.0f, std::memory_order_relaxed);
    g_desktopMirrorLastMaxHfov.store(0.0f, std::memory_order_relaxed);
}

void ReleaseDesktopViewerResources()
{
    if (g_desktopMirrorEyeSrv)
        g_desktopMirrorEyeSrv->Release();
    g_desktopMirrorEyeSrv = nullptr;
    if (g_desktopMirrorEyeCopy)
        g_desktopMirrorEyeCopy->Release();
    g_desktopMirrorEyeCopy = nullptr;
    g_desktopMirrorEyeCopyDesc = {};
    g_desktopMirrorEyeSrvFormat = DXGI_FORMAT_UNKNOWN;
    if (g_desktopViewerCb)
        g_desktopViewerCb->Release();
    g_desktopViewerCb = nullptr;
    for (auto*& shader : g_desktopViewerPs)
    {
        if (shader)
            shader->Release();
        shader = nullptr;
    }
    g_desktopMirrorSmoother.Reset();
    ResetDesktopViewerReadout();
}

DXGI_FORMAT ResolveDesktopMirrorSrvFormat(DXGI_FORMAT textureFormat, DXGI_FORMAT typedHint) noexcept
{
    switch (textureFormat)
    {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
        if (typedHint == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || typedHint == DXGI_FORMAT_R8G8B8A8_UNORM)
            return typedHint;
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
        if (typedHint == DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || typedHint == DXGI_FORMAT_B8G8R8A8_UNORM)
            return typedHint;
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8X8_TYPELESS:
        if (typedHint == DXGI_FORMAT_B8G8R8X8_UNORM_SRGB || typedHint == DXGI_FORMAT_B8G8R8X8_UNORM)
            return typedHint;
        return DXGI_FORMAT_B8G8R8X8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
        return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
        if (typedHint == DXGI_FORMAT_R16G16B16A16_FLOAT || typedHint == DXGI_FORMAT_R16G16B16A16_UNORM)
            return typedHint;
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default:
        return textureFormat;
    }
}

DXGI_FORMAT ResolveDesktopMirrorRtvFormat(DXGI_FORMAT backbufferFormat) noexcept
{
    switch (backbufferFormat)
    {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    case DXGI_FORMAT_B8G8R8X8_TYPELESS:
        return DXGI_FORMAT_B8G8R8X8_UNORM;
    case DXGI_FORMAT_R10G10B10A2_TYPELESS:
        return DXGI_FORMAT_R10G10B10A2_UNORM;
    case DXGI_FORMAT_R16G16B16A16_TYPELESS:
        return DXGI_FORMAT_R16G16B16A16_FLOAT;
    default:
        return DXGI_FORMAT_UNKNOWN;
    }
}

bool CaptureDesktopViewerEyeSlice(ID3D11Texture2D* stereoArray, uint32_t eyeSlice, DXGI_FORMAT typedHint)
{
    if (!g_device || !g_context || !stereoArray)
        return false;
    D3D11_TEXTURE2D_DESC srcDesc{};
    stereoArray->GetDesc(&srcDesc);
    const uint32_t arraySize = std::max(srcDesc.ArraySize, 1u);
    if (!srcDesc.Width || !srcDesc.Height || srcDesc.Width > 16384 || srcDesc.Height > 16384 ||
        srcDesc.SampleDesc.Count != 1 || srcDesc.SampleDesc.Quality != 0 || eyeSlice >= arraySize)
        return false;

    const DXGI_FORMAT srvFormat = ResolveDesktopMirrorSrvFormat(srcDesc.Format, typedHint);
    if (srvFormat == DXGI_FORMAT_UNKNOWN)
        return false;

    const bool reuse = g_desktopMirrorEyeCopy && g_desktopMirrorEyeSrv &&
        g_desktopMirrorEyeCopyDesc.Width == srcDesc.Width &&
        g_desktopMirrorEyeCopyDesc.Height == srcDesc.Height &&
        g_desktopMirrorEyeCopyDesc.Format == srcDesc.Format &&
        g_desktopMirrorEyeSrvFormat == srvFormat;
    if (!reuse)
    {
        if (g_desktopMirrorEyeSrv)
            g_desktopMirrorEyeSrv->Release();
        g_desktopMirrorEyeSrv = nullptr;
        if (g_desktopMirrorEyeCopy)
            g_desktopMirrorEyeCopy->Release();
        g_desktopMirrorEyeCopy = nullptr;
        g_desktopMirrorEyeCopyDesc = {};
        g_desktopMirrorEyeSrvFormat = DXGI_FORMAT_UNKNOWN;

        D3D11_TEXTURE2D_DESC copyDesc{};
        copyDesc.Width = srcDesc.Width;
        copyDesc.Height = srcDesc.Height;
        copyDesc.MipLevels = 1;
        copyDesc.ArraySize = 1;
        copyDesc.Format = srcDesc.Format;
        copyDesc.SampleDesc.Count = 1;
        copyDesc.Usage = D3D11_USAGE_DEFAULT;
        copyDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(g_device->CreateTexture2D(&copyDesc, nullptr, &g_desktopMirrorEyeCopy)) ||
            !g_desktopMirrorEyeCopy)
        {
            g_desktopMirrorEyeCopy = nullptr;
            return false;
        }

        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = srvFormat;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1;
        srvDesc.Texture2D.MostDetailedMip = 0;
        if (FAILED(g_device->CreateShaderResourceView(g_desktopMirrorEyeCopy, &srvDesc, &g_desktopMirrorEyeSrv)) ||
            !g_desktopMirrorEyeSrv)
        {
            g_desktopMirrorEyeCopy->Release();
            g_desktopMirrorEyeCopy = nullptr;
            g_desktopMirrorEyeSrv = nullptr;
            return false;
        }
        g_desktopMirrorEyeCopyDesc = copyDesc;
        g_desktopMirrorEyeSrvFormat = srvFormat;
    }

    const UINT srcMipCount = std::max(srcDesc.MipLevels, 1u);
    const UINT srcSubresource = D3D11CalcSubresource(0, eyeSlice, srcMipCount);
    const D3D11_BOX srcBox{0, 0, 0, srcDesc.Width, srcDesc.Height, 1};
    g_context->CopySubresourceRegion(g_desktopMirrorEyeCopy, 0, 0, 0, 0, stereoArray, srcSubresource, &srcBox);
    return true;
}

bool DrawDesktopViewer(ID3D11Texture2D* eyeTexture, ID3D11ShaderResourceView* eyeSrv, DXGI_FORMAT eyeSrvFormat,
                       ID3D11Texture2D* backbuffer, const D3D11_TEXTURE2D_DESC& backbufferDesc,
                       const vr_desktop_mirror::ShaderConstants& constants)
{
    if (!g_device || !g_context || !eyeTexture || !eyeSrv || !backbuffer || backbuffer == eyeTexture ||
        !backbufferDesc.Width || !backbufferDesc.Height ||
        backbufferDesc.Width > 16384 || backbufferDesc.Height > 16384 ||
        backbufferDesc.ArraySize != 1 || backbufferDesc.MipLevels != 1 ||
        backbufferDesc.SampleDesc.Count != 1 || backbufferDesc.SampleDesc.Quality != 0 ||
        !(backbufferDesc.BindFlags & D3D11_BIND_RENDER_TARGET) ||
        !std::isfinite(constants.frustum[0]) || !(constants.frustum[0] > 0.0f) ||
        !std::isfinite(constants.frustum[1]) || !(constants.frustum[1] > 0.0f) ||
        !std::isfinite(constants.frustum[2]) || !(constants.frustum[2] > 0.0f) ||
        !std::isfinite(constants.frustum[3]) || !(constants.frustum[3] > 0.0f) ||
        !EnsureBlitPipeline())
        return false;

    const DXGI_FORMAT rtvFormat = ResolveDesktopMirrorRtvFormat(backbufferDesc.Format);
    const DXGI_FORMAT effectiveTargetFormat =
        rtvFormat != DXGI_FORMAT_UNKNOWN ? rtvFormat : backbufferDesc.Format;
    const bool sourceSrgb = IsSrgb(eyeSrvFormat);
    const bool targetSrgb = IsSrgb(effectiveTargetFormat);
    const unsigned conversion = sourceSrgb == targetSrgb ? 0u : (targetSrgb ? 1u : 2u);

    if (!g_desktopViewerPs[conversion])
    {
        static constexpr char kShaderSource[] = R"(
Texture2D image : register(t0);
SamplerState imageSampler : register(s0);
cbuffer ViewerConstants : register(b0)
{
    float4 rotRow0;
    float4 rotRow1;
    float4 rotRow2;
    float4 frustum;
};
struct Varying { float4 position : SV_Position; float2 uv : TEXCOORD0; };
float DecodeSrgbComponent(float x)
{
    float s = max(x, 0.0);
    return s <= 0.04045 ? s / 12.92 : pow((s + 0.055) / 1.055, 2.4);
}
float EncodeSrgbComponent(float x)
{
    float s = max(x, 0.0);
    return s <= 0.0031308 ? 12.92 * s : 1.055 * pow(s, 1.0 / 2.4) - 0.055;
}
float2 ProjectUv(float2 uv)
{
    float3 d = float3((2.0 * uv.x - 1.0) * frustum.x, (1.0 - 2.0 * uv.y) * frustum.y, -1.0);
    float3 r = float3(dot(rotRow0.xyz, d), dot(rotRow1.xyz, d), dot(rotRow2.xyz, d));
    float invNegZ = 1.0 / max(-r.z, 1e-5);
    return float2(0.5 + (r.x * invNegZ) * frustum.z, 0.5 - (r.y * invNegZ) * frustum.w);
}
float4 copy(Varying i) : SV_Target { return image.Sample(imageSampler, ProjectUv(i.uv)); }
float4 decode(Varying i) : SV_Target
{
    float4 c = copy(i);
    return float4(DecodeSrgbComponent(c.r), DecodeSrgbComponent(c.g), DecodeSrgbComponent(c.b), c.a);
}
float4 encode(Varying i) : SV_Target
{
    float4 c = copy(i);
    return float4(EncodeSrgbComponent(c.r), EncodeSrgbComponent(c.g), EncodeSrgbComponent(c.b), c.a);
}
)";
        static constexpr const char* kEntries[] = {"copy", "decode", "encode"};
        ID3DBlob* blob = nullptr;
        const HRESULT compiled = D3DCompile(kShaderSource, sizeof(kShaderSource) - 1, nullptr,
                                            nullptr, nullptr, kEntries[conversion], "ps_5_0", 0, 0, &blob, nullptr);
        if (FAILED(compiled) || !blob)
        {
            if (blob)
                blob->Release();
            return false;
        }
        const HRESULT created = g_device->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(),
                                                            nullptr, &g_desktopViewerPs[conversion]);
        blob->Release();
        if (FAILED(created) || !g_desktopViewerPs[conversion])
        {
            g_desktopViewerPs[conversion] = nullptr;
            return false;
        }
    }

    if (!g_desktopViewerCb)
    {
        D3D11_BUFFER_DESC cbDesc{};
        cbDesc.ByteWidth = sizeof(vr_desktop_mirror::ShaderConstants);
        cbDesc.Usage = D3D11_USAGE_DEFAULT;
        cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
        if (FAILED(g_device->CreateBuffer(&cbDesc, nullptr, &g_desktopViewerCb)) || !g_desktopViewerCb)
        {
            g_desktopViewerCb = nullptr;
            return false;
        }
    }

    D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
    if (rtvFormat != DXGI_FORMAT_UNKNOWN)
    {
        rtvDesc.Format = rtvFormat;
        rtvDesc.ViewDimension = D3D11_RTV_DIMENSION_TEXTURE2D;
    }
    ID3D11RenderTargetView* targetRtv = nullptr;
    if (FAILED(g_device->CreateRenderTargetView(backbuffer, rtvFormat != DXGI_FORMAT_UNKNOWN ? &rtvDesc : nullptr,
                                              &targetRtv)) ||
        !targetRtv)
    {
        return false;
    }

    g_context->UpdateSubresource(g_desktopViewerCb, 0, nullptr, &constants, 0, 0);

    D3DStateBackup backup;
    backup.Capture(g_context);
    DesktopViewerShaderBinding<ID3D11VertexShader> vertex;
    DesktopViewerShaderBinding<ID3D11PixelShader> pixel;
    DesktopViewerShaderBinding<ID3D11GeometryShader> geometry;
    DesktopViewerShaderBinding<ID3D11HullShader> hull;
    DesktopViewerShaderBinding<ID3D11DomainShader> domain;
    g_context->VSGetShader(&vertex.shader, vertex.classes, &vertex.count);
    g_context->PSGetShader(&pixel.shader, pixel.classes, &pixel.count);
    g_context->GSGetShader(&geometry.shader, geometry.classes, &geometry.count);
    g_context->HSGetShader(&hull.shader, hull.classes, &hull.count);
    g_context->DSGetShader(&domain.shader, domain.classes, &domain.count);
    ID3D11Buffer* savedPsCb0 = nullptr;
    g_context->PSGetConstantBuffers(0, 1, &savedPsCb0);

    const D3D11_VIEWPORT viewport{
        0.0f, 0.0f,
        static_cast<float>(backbufferDesc.Width),
        static_cast<float>(backbufferDesc.Height),
        0.0f, 1.0f};
    g_context->OMSetRenderTargets(1, &targetRtv, nullptr);
    g_context->RSSetViewports(1, &viewport);
    g_context->RSSetState(g_blitRasterizer);
    g_context->OMSetBlendState(nullptr, nullptr, 0xFFFFFFFF);
    g_context->OMSetDepthStencilState(g_blitDepthOff, 0);
    g_context->IASetInputLayout(nullptr);
    g_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_context->VSSetShader(g_blitVs, nullptr, 0);
    g_context->HSSetShader(nullptr, nullptr, 0);
    g_context->DSSetShader(nullptr, nullptr, 0);
    g_context->GSSetShader(nullptr, nullptr, 0);
    g_context->PSSetShader(g_desktopViewerPs[conversion], nullptr, 0);
    g_context->PSSetConstantBuffers(0, 1, &g_desktopViewerCb);
    g_context->PSSetShaderResources(0, 1, &eyeSrv);
    g_context->PSSetSamplers(0, 1, &g_blitSampler);
    g_context->Draw(3, 0);

    const bool hadNoViewports = backup.numViewports == 0;
    if (backup.vs)
        backup.vs->Release();
    if (backup.ps)
        backup.ps->Release();
    if (backup.gs)
        backup.gs->Release();
    backup.vs = nullptr;
    backup.ps = nullptr;
    backup.gs = nullptr;
    backup.Restore(g_context);
    if (hadNoViewports)
        g_context->RSSetViewports(0, nullptr);
    g_context->PSSetConstantBuffers(0, 1, &savedPsCb0);
    if (savedPsCb0)
        savedPsCb0->Release();
    g_context->VSSetShader(vertex.shader, vertex.classes, vertex.count);
    g_context->PSSetShader(pixel.shader, pixel.classes, pixel.count);
    g_context->GSSetShader(geometry.shader, geometry.classes, geometry.count);
    g_context->HSSetShader(hull.shader, hull.classes, hull.count);
    g_context->DSSetShader(domain.shader, domain.classes, domain.count);
    targetRtv->Release();
    return true;
}
} // namespace
