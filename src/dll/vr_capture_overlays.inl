// Included by vr.cpp in its renderer namespace.
struct CaptureReticleImage
{
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
};
CaptureReticleImage g_captureReticles[2];

void SaveDesktopReticle(int slot, ID3D11Texture2D* source)
{
    if (!source || !g_device || !g_context) return;
    auto& image = g_captureReticles[slot];
    Microsoft::WRL::ComPtr<ID3D11Device> owner;
    if (image.texture) image.texture->GetDevice(owner.GetAddressOf());
    if (owner.Get()!=g_device) image={};
    if (!image.srv) {
        D3D11_TEXTURE2D_DESC desc{};
        source->GetDesc(&desc);
        desc.Format = static_cast<DXGI_FORMAT>(g_xrFormat);
        desc.Usage = D3D11_USAGE_DEFAULT;
        desc.MiscFlags = desc.CPUAccessFlags = 0;
        desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        CaptureReticleImage next;
        if (FAILED(g_device->CreateTexture2D(&desc, nullptr, next.texture.GetAddressOf())) ||
            FAILED(g_device->CreateShaderResourceView(next.texture.Get(), nullptr, next.srv.GetAddressOf()))) return;
        image = std::move(next);
    }
    g_context->CopyResource(image.texture.Get(), source);
}

void SetDesktopReticlePlane(vr_desktop_mirror::ShaderConstants::ReticlePlane& p,
                            const XrPosef& eye, const XrCompositionLayerQuad& quad)
{
    if (!(quad.size.width > 0 && quad.size.height > 0)) return;
    const XrQuaternionf inv{-eye.orientation.x,-eye.orientation.y,-eye.orientation.z,eye.orientation.w};
    const auto basis = [&](XrVector3f axis, float out[4]) {
        auto v = Rotate(inv, Rotate(quad.pose.orientation, axis));
        out[0]=v.x; out[1]=v.y; out[2]=v.z;
    };
    basis({1,0,0},p.right); basis({0,1,0},p.up); basis({0,0,1},p.normal);
    p.right[3]=1/quad.size.width; p.up[3]=1/quad.size.height;
    const auto v=Rotate(inv,{quad.pose.position.x-eye.position.x,quad.pose.position.y-eye.position.y,
                             quad.pose.position.z-eye.position.z});
    auto dot=[&](const float a[4]) { return v.x*a[0]+v.y*a[1]+v.z*a[2]; };
    p.origin[0]=dot(p.right); p.origin[1]=dot(p.up); p.origin[2]=dot(p.normal);
}

struct CaptureHudSurface
{
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
    UINT width{}, height{};
    uint64_t serial{};
};
CaptureHudSurface g_captureHudEyes[2];
float g_captureHudAspect = 1;
Microsoft::WRL::ComPtr<ID3D11BlendState> g_hudCollectBlend, g_hudOverBlend;
Microsoft::WRL::ComPtr<ID3D11PixelShader> g_visorLayoutPs;
Microsoft::WRL::ComPtr<ID3D11Buffer> g_visorLayoutCb;

bool EnsureCaptureHudPipeline()
{
    if (g_visorLayoutCb) return true;
    if (!EnsureBlitPipeline()) return false;
    // Offset lookup uses source regions, so pixels stay together when a group moves.
    static const char shader[] = R"(
Texture2D artwork : register(t0);
SamplerState linearClamp : register(s0);
cbuffer Layout : register(b0) { float4 groups[4]; };
int region(float2 uv) {
    if (uv.y < 0.5) return uv.x < 0.36 ? 0 : (uv.x > 0.64 ? 2 : 1);
    return uv.x < 0.5 ? 3 : -1;
}
float4 main(float4 pos:SV_Position,float2 uv:TEXCOORD0):SV_Target {
    float4 color = region(uv)<0 ? artwork.SampleLevel(linearClamp,uv,0) : 0;
    [unroll] for (int i=0;i<4;++i) {
        float2 p=uv-groups[i].xy;
        if (groups[i].z>0 && all(p>=0) && all(p<=1) && region(p)==i) {
            float4 sampleColor=artwork.SampleLevel(linearClamp,p,0);
            color = sampleColor + color*(1-sampleColor.a);
        }
    }
    return color;
})";
    Microsoft::WRL::ComPtr<ID3DBlob> code;
    if (FAILED(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,
                          code.GetAddressOf(),nullptr)) ||
        FAILED(g_device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,
                                            g_visorLayoutPs.ReleaseAndGetAddressOf()))) return false;
    D3D11_BLEND_DESC blend{};
    auto& t=blend.RenderTarget[0];
    t.BlendEnable=TRUE;
    t.SrcBlend=D3D11_BLEND_SRC_ALPHA; t.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
    t.SrcBlendAlpha=D3D11_BLEND_ONE; t.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
    t.BlendOp=t.BlendOpAlpha=D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    if (FAILED(g_device->CreateBlendState(&blend,g_hudCollectBlend.ReleaseAndGetAddressOf()))) return false;
    t.SrcBlend=D3D11_BLEND_ONE;
    if (FAILED(g_device->CreateBlendState(&blend,g_hudOverBlend.ReleaseAndGetAddressOf()))) return false;
    D3D11_BUFFER_DESC cb{};
    cb.ByteWidth=64; cb.Usage=D3D11_USAGE_DEFAULT; cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    return SUCCEEDED(g_device->CreateBuffer(&cb,nullptr,g_visorLayoutCb.GetAddressOf()));
}

bool EnsureCaptureHudEye(int eye, UINT w, UINT h)
{
    auto& layer=g_captureHudEyes[eye];
    if (layer.rtv && layer.width==w && layer.height==h) return true;
    if (!w || !h || !EnsureCaptureHudPipeline()) return false;
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=w; desc.Height=h; desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
    CaptureHudSurface next;
    if (FAILED(g_device->CreateTexture2D(&desc,nullptr,texture.GetAddressOf())) ||
        FAILED(g_device->CreateShaderResourceView(texture.Get(),nullptr,next.srv.GetAddressOf())) ||
        FAILED(g_device->CreateRenderTargetView(texture.Get(),nullptr,next.rtv.GetAddressOf()))) return false;
    next.width=w; next.height=h;
    layer=std::move(next);
    LOG("Desktop HUD: isolated Halo 3 eye %d at %ux%u",eye,w,h);
    return true;
}

void CompositeVisorHud(ID3D11RenderTargetView* target, const CaptureHudSurface& hud)
{
    if (!target || !hud.srv || hud.serial!=g_preparedFrame.serial) return;
    float layout[4][4]{};
    for (int i=0;i<4;++i) {
        layout[i][0]=g_config.visor_hud_x[i]*.01f;
        layout[i][1]=g_config.visor_hud_y[i]*.01f;
        layout[i][2]=g_config.visor_hud_visible[i]?1.f:0.f;
    }
    if (!g_config.visor_hud_customize) {
        for (auto& group : layout) { group[0]=group[1]=0; group[2]=1; }
    }
    D3DStateBackup backup;
    backup.Capture(g_context);
    Microsoft::WRL::ComPtr<ID3D11Buffer> oldCb;
    g_context->PSGetConstantBuffers(0,1,oldCb.GetAddressOf());
    g_context->UpdateSubresource(g_visorLayoutCb.Get(),0,nullptr,layout,0,0);
    D3D11_VIEWPORT vp{0,0,float(g_stereoW),float(g_stereoH),0,1};
    g_context->OMSetRenderTargets(1,&target,nullptr);
    g_context->RSSetViewports(1,&vp);
    g_context->RSSetState(g_blitRasterizer);
    g_context->OMSetBlendState(g_hudOverBlend.Get(),nullptr,0xffffffff);
    g_context->OMSetDepthStencilState(g_blitDepthOff,0);
    g_context->IASetInputLayout(nullptr);
    g_context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    g_context->VSSetShader(g_blitVs,nullptr,0);
    g_context->GSSetShader(nullptr,nullptr,0);
    g_context->PSSetShader(g_visorLayoutPs.Get(),nullptr,0);
    g_context->PSSetConstantBuffers(0,1,g_visorLayoutCb.GetAddressOf());
    g_context->PSSetShaderResources(0,1,hud.srv.GetAddressOf());
    g_context->PSSetSamplers(0,1,&g_blitSampler);
    g_context->Draw(3,0);
    g_context->PSSetConstantBuffers(0,1,oldCb.GetAddressOf());
    backup.Restore(g_context);
}

void ResetDesktopHudLayers()
{
    for (auto& layer:g_captureHudEyes) layer={};
    g_visorLayoutCb.Reset(); g_visorLayoutPs.Reset();
    g_hudCollectBlend.Reset(); g_hudOverBlend.Reset();
}
