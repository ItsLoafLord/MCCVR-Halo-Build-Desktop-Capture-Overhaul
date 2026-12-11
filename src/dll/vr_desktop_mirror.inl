// Included by vr.cpp and the focused D3D11 WARP test fixture after vr_desktop_mirror_logic.h.
// Captures the selected finished eye slice from the OpenXR stereo array swapchain while
// acquired, then renders a perspective-exact, smoothed, horizon-optional desktop view onto
// the game's backbuffer without ever caching a backbuffer reference across frames.
namespace
{
ID3D11Texture2D* g_desktopMirrorEyeCopy{};
ID3D11ShaderResourceView* g_desktopMirrorEyeSrv{};
ID3D11Texture2D* g_desktopMirrorHistoryCopy{};
ID3D11ShaderResourceView* g_desktopMirrorHistorySrv{};
int64_t g_desktopMirrorEyeTimeNs{};
int64_t g_desktopMirrorHistoryTimeNs{};
D3D11_TEXTURE2D_DESC g_desktopMirrorEyeCopyDesc{};
DXGI_FORMAT g_desktopMirrorEyeSrvFormat{DXGI_FORMAT_UNKNOWN};
ID3D11PixelShader* g_desktopViewerPs[3]{};
ID3D11Buffer* g_desktopViewerCb{};
vr_desktop_mirror::RotationSmootherState g_desktopMirrorSmoother{};
std::atomic<float> g_desktopMirrorLastEffectiveHfov{0.0f};
std::atomic<float> g_desktopMirrorLastMaxHfov{0.0f};
std::atomic<uint32_t> g_desktopMirrorSpectatorW{0};
std::atomic<uint32_t> g_desktopMirrorSpectatorH{0};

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

void ReleaseDesktopViewerHistoryCopy()
{
    if (g_desktopMirrorHistorySrv)
        g_desktopMirrorHistorySrv->Release();
    g_desktopMirrorHistorySrv = nullptr;
    if (g_desktopMirrorHistoryCopy)
        g_desktopMirrorHistoryCopy->Release();
    g_desktopMirrorHistoryCopy = nullptr;
    g_desktopMirrorHistoryTimeNs = 0;
}

void ReleaseDesktopViewerEyeCopies()
{
    if (g_desktopMirrorEyeSrv)
        g_desktopMirrorEyeSrv->Release();
    g_desktopMirrorEyeSrv = nullptr;
    if (g_desktopMirrorEyeCopy)
        g_desktopMirrorEyeCopy->Release();
    g_desktopMirrorEyeCopy = nullptr;
    ReleaseDesktopViewerHistoryCopy();
    g_desktopMirrorEyeTimeNs = 0;
    g_desktopMirrorEyeCopyDesc = {};
    g_desktopMirrorEyeSrvFormat = DXGI_FORMAT_UNKNOWN;
}

void ReleaseDesktopViewerResources()
{
    ReleaseDesktopViewerEyeCopies();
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

bool CreateDesktopViewerEyeCopy(const D3D11_TEXTURE2D_DESC& desc, DXGI_FORMAT srvFormat,
                                ID3D11Texture2D*& copy, ID3D11ShaderResourceView*& srv)
{
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    if (FAILED(g_device->CreateTexture2D(&desc, nullptr, &texture)))
        return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
    srvDesc.Format = srvFormat;
    srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
    srvDesc.Texture2D.MipLevels = 1;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
    if (FAILED(g_device->CreateShaderResourceView(texture.Get(), &srvDesc, &view)))
        return false;
    copy = texture.Detach();
    srv = view.Detach();
    return true;
}

bool CaptureDesktopViewerEyeSlice(ID3D11Texture2D* stereoArray, uint32_t eyeSlice, DXGI_FORMAT typedHint,
                                  int64_t sampleTimeNs = 0)
{
    g_desktopMirrorHistoryTimeNs = 0;
    const int64_t lastEyeTimeNs = g_desktopMirrorEyeTimeNs;
    g_desktopMirrorEyeTimeNs = 0;
    if (sampleTimeNs <= 0)
        ReleaseDesktopViewerHistoryCopy();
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
        ReleaseDesktopViewerEyeCopies();

        D3D11_TEXTURE2D_DESC copyDesc{};
        copyDesc.Width = srcDesc.Width;
        copyDesc.Height = srcDesc.Height;
        copyDesc.MipLevels = 1;
        copyDesc.ArraySize = 1;
        copyDesc.Format = srcDesc.Format;
        copyDesc.SampleDesc.Count = 1;
        copyDesc.Usage = D3D11_USAGE_DEFAULT;
        copyDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (!CreateDesktopViewerEyeCopy(copyDesc, srvFormat, g_desktopMirrorEyeCopy, g_desktopMirrorEyeSrv))
            return false;
        g_desktopMirrorEyeCopyDesc = copyDesc;
        g_desktopMirrorEyeSrvFormat = srvFormat;
    }
    else if (sampleTimeNs > lastEyeTimeNs && lastEyeTimeNs > 0 &&
             (g_desktopMirrorHistoryCopy ||
              CreateDesktopViewerEyeCopy(g_desktopMirrorEyeCopyDesc, srvFormat,
                                         g_desktopMirrorHistoryCopy, g_desktopMirrorHistorySrv)))
    {
        // Reuse the two textures in turn. The current desktop copy becomes
        // history without another GPU copy or retaining an OpenXR image.
        std::swap(g_desktopMirrorEyeCopy, g_desktopMirrorHistoryCopy);
        std::swap(g_desktopMirrorEyeSrv, g_desktopMirrorHistorySrv);
        g_desktopMirrorHistoryTimeNs = lastEyeTimeNs;
    }

    const UINT srcMipCount = std::max(srcDesc.MipLevels, 1u);
    const UINT srcSubresource = D3D11CalcSubresource(0, eyeSlice, srcMipCount);
    const D3D11_BOX srcBox{0, 0, 0, srcDesc.Width, srcDesc.Height, 1};
    g_context->CopySubresourceRegion(g_desktopMirrorEyeCopy, 0, 0, 0, 0, stereoArray, srcSubresource, &srcBox);
    g_desktopMirrorEyeTimeNs = sampleTimeNs;
    return true;
}

bool DrawDesktopViewer(ID3D11Texture2D* eyeTexture, ID3D11ShaderResourceView* eyeSrv, DXGI_FORMAT eyeSrvFormat,
                       ID3D11Texture2D* backbuffer, const D3D11_TEXTURE2D_DESC& backbufferDesc,
                       const vr_desktop_mirror::ShaderConstants& constants,
                       const D3D11_VIEWPORT* customViewport = nullptr,
                       bool clearBlackOutsideViewport = false,
                       ID3D11ShaderResourceView* historySrv = nullptr,
                       ID3D11ShaderResourceView* reticleSrv = nullptr,
                       ID3D11ShaderResourceView* hudSrv = nullptr,
                       ID3D11ShaderResourceView* depthSrv = nullptr,
                       float displayAspect = 0.f,
                       ID3D11ShaderResourceView* secondaryReticleSrv = nullptr)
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
    if (customViewport &&
        (!std::isfinite(customViewport->TopLeftX) || !std::isfinite(customViewport->TopLeftY) ||
         !std::isfinite(customViewport->Width) || !std::isfinite(customViewport->Height) ||
         !(customViewport->Width > 0.0f) || !(customViewport->Height > 0.0f) ||
         customViewport->Width > 32767.0f || customViewport->Height > 32767.0f ||
         customViewport->TopLeftX < -32768.0f || customViewport->TopLeftY < -32768.0f))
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
Texture2D historyImage : register(t1);
Texture2D reticleImage : register(t2);
Texture2D hudImage : register(t3);
Texture2D<float> sceneDepth : register(t4);
Texture2D secondaryReticleImage : register(t5);
struct ArmSegment { float4 a,b; };
struct Plane { float4 right, up, normal, origin; };
SamplerState imageSampler : register(s0);
cbuffer ViewerConstants : register(b0)
{
    float4 rotRow0;
    float4 rotRow1;
    float4 rotRow2;
    float4 frustum;
    float4 blurRow0;
    float4 blurRow1;
    float4 blurRow2;
    float4 blurParams;
    float4 historyRow0;
    float4 historyRow1;
    float4 sourceUv;
    float4 historyRow2;
    Plane planes[2];
    float4 overlays;
    float4 translation;
    float4 motionProjection;
    float4 motionDepth;
    float4 sceneViewport;
    float4 armUvToTangent;
    float4 armBounds;
    ArmSegment arms[6];
    float4 weaponBox[6];
    float4 priorBasis[3];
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
float2 ProjectUvMat(float3 r0, float3 r1, float3 r2, float2 uv)
{
    float3 d = float3((2.0 * uv.x - 1.0) * frustum.x, (1.0 - 2.0 * uv.y) * frustum.y, -1.0);
    float3 r = float3(dot(r0, d), dot(r1, d), dot(r2, d));
    float invNegZ = 1.0 / max(-r.z, 1e-5);
    return float2(0.5 + (r.x * invNegZ) * frustum.z, 0.5 - (r.y * invNegZ) * frustum.w);
}
// Translation alone: project the surface point from its current depth with
// the previous camera origin. Rotation already has its own exposure.
float2 Travel(float2 uv, float raw)
{
    float denominator = raw - motionDepth.x;
    if (abs(denominator) < 1e-7) return 0;
    float z = motionDepth.y / denominator;
    float priorZ = z + translation.z;
    if (z <= 0.0 || priorZ <= 0.0) return 0;
    float2 ray = ((uv * float2(2,-2) + float2(-1,1)) - motionProjection.zw) * motionProjection.xy;
    return (translation.xy - ray * translation.z) / priorZ * float2(.5,-.5) / motionProjection.xy;
}

float Luma(float2 uv, bool previous)
{
    float3 c = previous ? historyImage.SampleLevel(imageSampler, uv, 0).rgb :
                          image.SampleLevel(imageSampler, uv, 0).rgb;
    return dot(c, float3(.25,.5,.25));
}

float3 Patch(float2 uv, float2 pixel, bool previous)
{
    return float3(Luma(uv,previous), Luma(uv + pixel * float2(2,-1),previous),
                  Luma(uv + pixel * float2(-1,2),previous));
}

float PatchError(float3 a, float3 b) { return dot(abs(a-b),float3(.5,.25,.25)); }

float2 ObjectTravel(float2 uv, float2 prior, float2 pixel)
{
    if (any(prior < pixel*2) || any(prior > 1-pixel*2)) return 0;
    float3 target = Patch(uv,pixel,false);
    float baseError = PatchError(target,Patch(prior,pixel,true));
    if (baseError < .025) return 0;
    float2 offset = 0;
    float best = baseError;
    // A bounded colour match around the predicted background displacement.
    // A flash or newly visible surface must find a matching patch to contribute.
    [unroll] for (int level=0; level<3; ++level)
    {
        float stride = level==0 ? 12 : (level==1 ? 4 : 1);
        float2 seed = offset;
        [unroll] for (int dir=0; dir<4; ++dir)
        {
            float2 step = dir==0 ? float2(1,0) : dir==1 ? float2(-1,0) :
                          dir==2 ? float2(0,1) : float2(0,-1);
            float2 candidate = seed + step*stride*pixel;
            float2 probe=prior+candidate;
            if (any(probe<pixel*2) || any(probe>1-pixel*2)) continue;
            float error = PatchError(target,Patch(probe,pixel,true));
            if (error < best) { best=error; offset=candidate; }
        }
    }
    return best < .045 && best < baseError*.55 ? offset : 0;
}

// Coverage goes to zero at the proxy's silhouette. A hard Boolean
// cutoff made motion blur reveal the entire weapon box against the scenery.
float FirstPersonCoverage(float2 uv)
{
    if (armUvToTangent.x <= 0) return 0;
    float2 p = uv*armUvToTangent.xy+armUvToTangent.zw;
    float3 ray = float3(p,1);
    float coverage = 0;
    [unroll] for (int slot=0;slot<2;++slot) {
        if (!any(weaponBox[slot*3].xyz)) continue;
        float entry=0, exitT=1e8;
        float3 direction, origin;
        [unroll] for (int a=0;a<3;++a) {
            float4 row=weaponBox[slot*3+a];
            float d=dot(ray,row.xyz);
            direction[a]=d;
            origin[a]=row.w;
            if (abs(d)<1e-7) { if(abs(row.w)>1) exitT=-1; }
            else {
                float2 t=(float2(-1,1)-row.w)/d;
                entry=max(entry,min(t.x,t.y));exitT=min(exitT,max(t.x,t.y));
            }
        }
        if (entry<=exitT) {
            float3 local=abs(direction*(.5*(entry+exitT))+origin);
            float inset=1-max(local.x,max(local.y,local.z));
            coverage=max(coverage,smoothstep(0,.12,inset));
        }
    }
    if (coverage>=1 || any(p<armBounds.xy) || any(p>armBounds.zw)) return coverage;
    [loop] for (int i=0;i<6;++i) {
        ArmSegment seg=arms[i];
        if (seg.a.w<=0 || seg.b.w<=0) continue;
        float2 edge=seg.b.xy-seg.a.xy;
        float t=saturate(dot(p-seg.a.xy,edge)/max(dot(edge,edge),1e-8));
        float2 delta=p-(seg.a.xy+t*edge);
        float radius=lerp(seg.a.w,seg.b.w,t);
        float relativeDistance=dot(delta,delta)/(radius*radius);
        coverage=max(coverage,1-smoothstep(.78,1,relativeDistance));
    }
    return coverage;
}

float HaloPeripheralWeight(float2 sceneUv)
{
    float2 aim=.5;
    if (planes[0].right.w>0 || planes[1].right.w>0) {
        Plane p=planes[0];
        if (p.right.w<=0) p=planes[1];
        float3 eye=p.right.xyz*p.origin.x+p.up.xyz*p.origin.y+p.normal.xyz*p.origin.z;
        float3 view=eye.x*rotRow0.xyz+eye.y*rotRow1.xyz+eye.z*rotRow2.xyz;
        if (view.z < -1e-5) {
            float2 projected=.5+view.xy/(-view.z)*float2(.5,-.5)/frustum.xy;
            projected.y+=rotRow0.w;
            aim=(projected-sourceUv.zw)/sourceUv.xy;
        }
    }
    float aspect=frustum.x*sourceUv.x/(frustum.y*sourceUv.y);
    return smoothstep(.075,.42,length((sceneUv-aim)*float2(aspect,1)));
}

float4 SampleCurrentViewer(float2 uv, float2 uv0, float2 sceneUv)
{
    bool movement = motionDepth.w > .5 && (translation.w > 0 || motionDepth.z > 0);
    if (blurParams.x <= .5 && !movement && motionDepth.z <= 0)
        return image.SampleLevel(imageSampler, uv0, 0.0);
    float2 halfDelta = 0;
    if (blurParams.x > .5)
        halfDelta = ProjectUvMat(blurRow0.xyz, blurRow1.xyz, blurRow2.xyz, uv) - uv0;
    float raw = 0, z = 0;
    float2 travel = 0;
    if (movement) {
        uint w,h; sceneDepth.GetDimensions(w,h);
        raw = sceneDepth.Load(int3(min(uint2(saturate(uv0)*float2(w,h)),uint2(w-1,h-1)),0));
        if (abs(raw-motionDepth.x)>1e-7) z=motionDepth.y/(raw-motionDepth.x);
        travel = Travel(uv0,raw);
    }
    float radial = 0;
    if (movement || motionDepth.z>0)
        radial = (1-FirstPersonCoverage(uv0))*HaloPeripheralWeight(sceneUv);
    // Only when no reliable arm packet exists. The near cut is measured
    // along the eye axis, so the same distance holds across the image.
    if (movement && priorBasis[1].w>0 && z>0)
        radial *= smoothstep(1.15,1.55,z/priorBasis[1].w);
    bool sceneMotion = false;
    if (radial>0 && historyRow0.w>0 && historyRow1.w>0) {
        float3 ray=float3((uv.x*2-1)*frustum.x,(1-uv.y*2)*frustum.y,-1);
        float3 r=float3(dot(historyRow0.xyz,ray),dot(historyRow1.xyz,ray),dot(historyRow2.xyz,ray));
        if(r.z < -1e-5) {
            float2 prior=.5+r.xy/-r.z*float2(historyRow0.w,-historyRow1.w);
            uint w,h; image.GetDimensions(w,h);
            float2 pixel=1.0/float2(w,h);
            if (priorBasis[0].w>0 && movement) {
                float2 rayXY=((uv0*float2(2,-2)+float2(-1,1))-motionProjection.zw)*motionProjection.xy;
                float3 rayNow=float3(rayXY,1);
                float3 old=float3(dot(priorBasis[0].xyz,rayNow),dot(priorBasis[1].xyz,rayNow),dot(priorBasis[2].xyz,rayNow));
                float3 oldPoint=old*z+float3(dot(priorBasis[0].xyz,translation.xyz),
                    dot(priorBasis[1].xyz,translation.xyz),dot(priorBasis[2].xyz,translation.xyz));
                if (old.z>1e-4) {
                    prior=.5+(old.xy/old.z/motionProjection.xy+motionProjection.zw)*float2(.5,-.5);
                    if (z>0 && oldPoint.z>1e-4)
                        travel=.5+(oldPoint.xy/oldPoint.z/motionProjection.xy+motionProjection.zw)*float2(.5,-.5)-prior;
                }
            }
            float2 worldPrior=prior+travel;
            // Without a tracked arm pose, spare detail which stays fixed to the eye
            // even though its depth predicts parallax. A tracked pose is authoritative:
            // an airborne prop can also keep pace with the player.
            bool carried=false;
            if (armUvToTangent.x<=0 && length(travel/pixel)>.5 &&
                all(prior>2*pixel) && all(prior<1-2*pixel) &&
                all(worldPrior>2*pixel) && all(worldPrior<1-2*pixel)) {
                float3 current=Patch(uv0,pixel,false);
                float stillError=PatchError(current,Patch(prior,pixel,true));
                if (stillError<.025)
                    carried=stillError+.009<PatchError(current,Patch(worldPrior,pixel,true));
            }
            if (!carried) {
                float2 displacement=translation.w*travel;
                if (motionDepth.z>0)
                    displacement+=motionDepth.z*ObjectTravel(uv0,worldPrior,pixel);
                // Both estimates point from the current pixel to the previous image.
                // Opposing velocities cancel before the shared shutter is capped.
                float2 haloTurn=.5*(prior-uv0)*motionDepth.z*radial;
                // Both turn estimates describe the same rotation. The other
                // motion is residual to that rotation and is accumulated once.
                if (length(haloTurn/pixel)>length(halfDelta/pixel)) halfDelta=haloTurn;
                halfDelta+=.5*displacement*radial;
                sceneMotion=any(abs(displacement)>0) || any(abs(haloTurn)>0);
            }
        }
    }
    uint sourceW,sourceH; image.GetDimensions(sourceW,sourceH);
    float len = length(halfDelta*float2(float(sourceW)/sourceH,1));
    if (len <= 0.00025)
        return image.SampleLevel(imageSampler, uv0, 0.0);
    float maxHalf = max(blurParams.y, 1e-4);
    if (len > maxHalf)
        halfDelta *= (maxHalf / len);

    float4 sum = float4(0.0, 0.0, 0.0, 0.0);
    float wSum = 0.0;
    [unroll]
    for (int k = -6; k <= 6; ++k)
    {
        float t = (float)k / 6.0;
        float2 suv = uv0 + halfDelta * t;
        bool inBounds = (k == 0) || (suv.x >= 0.001 && suv.x <= 0.999 && suv.y >= 0.001 && suv.y <= 0.999);
        float w = inBounds ? (1.0 - 0.35 * abs(t)) : 0.0;
        if (sceneMotion && k != 0 && w > 0)
        {
            if (movement) {
                uint width,height; sceneDepth.GetDimensions(width,height);
                float other=sceneDepth.Load(int3(min(uint2(saturate(suv)*float2(width,height)),uint2(width-1,height-1)),0));
                if (abs(other-raw)>.25*max(abs(raw-motionDepth.x),1e-5)) w=0;
            }
            if (w>0) w *= 1-FirstPersonCoverage(suv);
        }
        sum += image.SampleLevel(imageSampler, suv, 0.0) * w;
        wSum += w;
    }
    return sum / max(wSum, 1e-5);
}
float4 SampleScene(float2 uv)
{
    float2 sceneUv=uv;
    uv = uv * sourceUv.xy + sourceUv.zw;
    uv.y -= rotRow0.w;
    float2 currentUv = ProjectUvMat(rotRow0.xyz, rotRow1.xyz, rotRow2.xyz, uv);
    return SampleCurrentViewer(uv,currentUv,sceneUv);
}
float4 SampleViewer(float2 uv)
{
    float2 outputUv = uv;
    uv = outputUv * sceneViewport.xy + sceneViewport.zw;
    bool insideScene = all(uv >= 0) && all(uv <= 1);
    float4 scene = float4(0,0,0,1);
    [branch] if (insideScene) scene = SampleScene(uv);
    if (overlays.z > 0) {
        float2 p = (outputUv - 0.5) * float2(overlays.z, max(1.0,overlays.w)) + 0.5;
        if (all(p >= 0) && all(p <= 1)) {
            float4 hud = hudImage.SampleLevel(imageSampler, p, 0);
            scene.rgb = scene.rgb * (1 - hud.a) + hud.rgb;
        }
    }
    if (!insideScene || (planes[0].right.w <= 0 && planes[1].right.w <= 0)) return scene;
    uv = uv * sourceUv.xy + sourceUv.zw;
    uv.y -= rotRow0.w;
    float3 view = float3((2*uv.x-1)*frustum.x, (1-2*uv.y)*frustum.y, -1);
    float3 ray = float3(dot(rotRow0.xyz,view), dot(rotRow1.xyz,view), dot(rotRow2.xyz,view));
    [unroll] for (int j=0; j<2; ++j) {
        Plane p = planes[j];
        float denominator = dot(ray, p.normal.xyz);
        if (p.right.w <= 0 || abs(denominator) < 1e-6) continue;
        float depth = p.origin.z / denominator;
        float2 art = 0.5 + (depth * float2(dot(ray,p.right.xyz),dot(ray,p.up.xyz)) - p.origin.xy)
                               * float2(p.right.w, -p.up.w);
        if (depth > 0 && all(art >= 0) && all(art <= 1)) {
            float4 ink = j == 0 ? reticleImage.SampleLevel(imageSampler, art, 0)
                                : secondaryReticleImage.SampleLevel(imageSampler, art, 0);
            scene.rgb = lerp(scene.rgb, ink.rgb * p.origin.w, saturate(ink.a * p.normal.w));
        }
    }
    return scene;
}
float4 copy(Varying i) : SV_Target { return SampleViewer(i.uv); }
float4 decode(Varying i) : SV_Target
{
    float4 c = SampleViewer(i.uv);
    return float4(DecodeSrgbComponent(c.r), DecodeSrgbComponent(c.g), DecodeSrgbComponent(c.b), c.a);
}
float4 encode(Varying i) : SV_Target
{
    float4 c = SampleViewer(i.uv);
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

    auto drawConstants = constants;
    if (!historySrv)
    {
        drawConstants.historyRow2[3] = 0.0f;
        drawConstants.motionDepth[2] = 0.0f;
        drawConstants.translation[3] = 0.0f;
    }
    if (!depthSrv) drawConstants.motionDepth[3] = 0.f;
    if (!reticleSrv) drawConstants.reticles[0].right[3] = 0;
    if (!secondaryReticleSrv) drawConstants.reticles[1].right[3] = 0;
    drawConstants.overlays[2] = 0;
    if (hudSrv)
    {
        // DXGI can stretch a square-ish game backbuffer to a widescreen client.
        const float aspect = displayAspect > 0.f ? displayAspect : float(backbufferDesc.Width) / backbufferDesc.Height;
        const float ratio = aspect / (16.f / 9.f);
        drawConstants.overlays[2] = std::max(1.f, ratio);
        drawConstants.overlays[3] = std::max(1.f, 1.f / ratio);
        if (customViewport)
        {
            drawConstants.sceneViewport[0] = float(backbufferDesc.Width) / customViewport->Width;
            drawConstants.sceneViewport[1] = float(backbufferDesc.Height) / customViewport->Height;
            drawConstants.sceneViewport[2] = -customViewport->TopLeftX / customViewport->Width;
            drawConstants.sceneViewport[3] = -customViewport->TopLeftY / customViewport->Height;
        }
    }
    g_context->UpdateSubresource(g_desktopViewerCb, 0, nullptr, &drawConstants, 0, 0);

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
    ID3D11ShaderResourceView* savedHistorySrv = nullptr;
    ID3D11ShaderResourceView* savedOverlays[2]{};
    ID3D11ShaderResourceView* overlays[2]{reticleSrv, hudSrv};
    if (reticleSrv || hudSrv) g_context->PSGetShaderResources(2, 2, savedOverlays);
    ID3D11ShaderResourceView* savedSecondaryReticle = nullptr;
    if (secondaryReticleSrv) g_context->PSGetShaderResources(5, 1, &savedSecondaryReticle);
    const bool useDepth = drawConstants.motionDepth[3] > 0.f;
    ID3D11ShaderResourceView* previousDepth = nullptr;
    if (useDepth) g_context->PSGetShaderResources(4, 1, &previousDepth);
    const bool useHistory = drawConstants.motionDepth[2] > 0.f ||
        (useDepth && drawConstants.translation[3] > 0.f);
    if (useHistory)
        g_context->PSGetShaderResources(1, 1, &savedHistorySrv);

    const D3D11_VIEWPORT viewport = customViewport && !hudSrv
        ? D3D11_VIEWPORT{customViewport->TopLeftX, customViewport->TopLeftY,
                         customViewport->Width, customViewport->Height, 0.0f, 1.0f}
        : D3D11_VIEWPORT{0.0f, 0.0f,
                         static_cast<float>(backbufferDesc.Width),
                         static_cast<float>(backbufferDesc.Height), 0.0f, 1.0f};
    g_context->OMSetRenderTargets(1, &targetRtv, nullptr);
    if (clearBlackOutsideViewport && !hudSrv)
    {
        const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        g_context->ClearRenderTargetView(targetRtv, black);
    }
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
    if (useDepth) g_context->PSSetShaderResources(4, 1, &depthSrv);
    g_context->PSSetShaderResources(0, 1, &eyeSrv);
    if (useHistory)
        g_context->PSSetShaderResources(1, 1, &historySrv);
    if (reticleSrv || hudSrv) g_context->PSSetShaderResources(2, 2, overlays);
    if (secondaryReticleSrv) g_context->PSSetShaderResources(5, 1, &secondaryReticleSrv);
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
    if (useDepth)
    {
        g_context->PSSetShaderResources(4, 1, &previousDepth);
        if (previousDepth) previousDepth->Release();
    }
    backup.Restore(g_context);
    if (useHistory)
    {
        g_context->PSSetShaderResources(1, 1, &savedHistorySrv);
        if (savedHistorySrv)
            savedHistorySrv->Release();
    }
    if (reticleSrv || hudSrv) {
        g_context->PSSetShaderResources(2, 2, savedOverlays);
        for (auto* view : savedOverlays) if (view) view->Release();
    }
    if (secondaryReticleSrv)
    {
        g_context->PSSetShaderResources(5, 1, &savedSecondaryReticle);
        if (savedSecondaryReticle) savedSecondaryReticle->Release();
    }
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
