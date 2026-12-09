#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include "../src/dll/stereo_midpoint_shader.h"

using Microsoft::WRL::ComPtr;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr,"Failed at %d: %s\n",__LINE__,#x); return 1; } } while (0)

int RunFixture(bool disocclusion, bool betweenSteps=false)
{
    constexpr unsigned w=99,h=65;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    CHECK(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,
                                     D3D11_SDK_VERSION,&device,nullptr,&context)));
    ComPtr<ID3D11Texture2D> frames[3];
    ComPtr<ID3D11ShaderResourceView> srv[3];
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=w; desc.Height=h; desc.ArraySize=2; desc.MipLevels=1;
    desc.SampleDesc.Count=1; desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    // Left and right textures travel in opposite directions, independently.
    std::array<std::array<UINT,w*h>,2> truth{};
    for(int f=0;f<3;++f) {
        D3D11_SUBRESOURCE_DATA initial[2]{};
        for(unsigned eye=0;eye<2;++eye) {
            for(unsigned y=0;y<h;++y) for(unsigned x=0;x<w;++x) {
                int t=f==0 ? 0 : f==1 ? 2 : 1;
                uint32_t key=(x+(eye ? 4 : -4)*t)*0x85ebca6bu+y*0x9e3779b9u+eye;
                key=(key^(key>>16))*0x27d4eb2du;
                UINT colour=key&0xffffffu;
                if (betweenSteps) {
                    // The coarse grid has no one-pixel displacement. A curved
                    // signal distinguishes the midpoint from a simple average.
                    int z=int(x)+(eye ? t : -t);
                    unsigned ramp=unsigned(2*z+25);
                    unsigned curve=unsigned(115+40*std::sin(z*.27));
                    colour=ramp | (curve<<8) | (ramp<<16);
                }
                if (disocclusion) {
                    // A strip becomes visible for the first time. Blending endpoints
                    // here would create a grey ghost; the other eye has reversed contrast.
                    const bool visible=(f!=0 && x>=17 && x<79);
                    colour=(visible != (eye!=0)) ? 0xffffffu : 0;
                }
                truth[eye][y*w+x]=0xff000000u|colour;
            }
            initial[eye].pSysMem=truth[eye].data(); initial[eye].SysMemPitch=w*4;
        }
        CHECK(SUCCEEDED(device->CreateTexture2D(&desc,initial,&frames[f])));
        CHECK(SUCCEEDED(device->CreateShaderResourceView(frames[f].Get(),nullptr,&srv[f])));
    }
    for(int validation=0;validation<=1;++validation) {
        const D3D_SHADER_MACRO macros[]={{"VALIDATE","1"},{nullptr,nullptr}};
        ComPtr<ID3DBlob> dxbc,errors;
        HRESULT result=D3DCompile(kStereoOpticalFlowCs,sizeof(kStereoOpticalFlowCs)-1,"midpoint",
            validation ? macros : nullptr,nullptr,"main","cs_5_0",0,0,&dxbc,&errors);
        if(errors) std::fprintf(stderr,"%s",(char*)errors->GetBufferPointer());
        CHECK(SUCCEEDED(result));
        ComPtr<ID3D11ComputeShader> cs;
        CHECK(SUCCEEDED(device->CreateComputeShader(dxbc->GetBufferPointer(),dxbc->GetBufferSize(),nullptr,&cs)));
        auto d=desc; d.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        if(validation) {d.Width=(w+15)/16; d.Height=(h+15)/16; d.Format=DXGI_FORMAT_R32G32_FLOAT;}
        ComPtr<ID3D11Texture2D> output,staging;
        ComPtr<ID3D11UnorderedAccessView> uav;
        CHECK(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&output)));
        CHECK(SUCCEEDED(device->CreateUnorderedAccessView(output.Get(),nullptr,&uav)));
        ID3D11ShaderResourceView* inputs[]={srv[0].Get(),srv[1].Get(),srv[2].Get()};
        context->CSSetShaderResources(0,3,inputs);
        context->CSSetShader(cs.Get(),nullptr,0);
        auto* target=uav.Get();
        context->CSSetUnorderedAccessViews(0,1,&target,nullptr);
        context->Dispatch((w+15)/16,(h+15)/16,2);
        context->ClearState();
        d.Usage=D3D11_USAGE_STAGING; d.BindFlags=0; d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        CHECK(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&staging)));
        context->CopyResource(staging.Get(),output.Get());
        for(unsigned eye=0;eye<2;++eye) {
            D3D11_MAPPED_SUBRESOURCE m{};
            CHECK(SUCCEEDED(context->Map(staging.Get(),eye,D3D11_MAP_READ,0,&m)));
            // Interior tiles have full correspondences in both endpoints.
            if(validation) {
                auto* row=(const float*)((char*)m.pData+m.RowPitch);
                CHECK(row[2]<.0001f && row[3]>.0001f);
            } else {
                for(unsigned y=16;y<48;++y) for(unsigned x=disocclusion ? 24u : 16u;x<(disocclusion ? 72u : 80u);++x)
                    CHECK(((const UINT*)((char*)m.pData+y*m.RowPitch))[x]==truth[eye][y*w+x]);
            }
            context->Unmap(staging.Get(),eye);
        }
    }
    return 0;
}

int main()
{
    if (RunFixture(false)) return 1;
    if (RunFixture(true)) return 1;
    return RunFixture(false,true);
}
