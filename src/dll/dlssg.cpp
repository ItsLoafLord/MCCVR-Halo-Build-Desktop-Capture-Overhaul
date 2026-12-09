#include <windows.h>
#include <d3d11_4.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <nvsdk_ngx.h>
#include <nvsdk_ngx_helpers_dlssg.h>
#include <cstdio>
#include <new>
#include "../common/log.h"
#include "dlssg.h"

#ifndef HALOMCCVR_BUILD_COMMIT
#define HALOMCCVR_BUILD_COMMIT "unknown"
#endif

namespace dlssg {
namespace {
using Microsoft::WRL::ComPtr;
constexpr unsigned kRing = 4;
constexpr char kProject[]="6f1a3d0c-9b2e-4c7a-8d5f-2e4b7c9a1d63";
char failure[160]{};
bool Fail(const char* step, unsigned code=0) {
    sprintf_s(failure,"%s (0x%08X)",step,code);
    LOG("NVIDIA DLSS-G: %s. Native stereo fallback.",failure);
    return false;
}
struct Texture {
    ComPtr<ID3D12Resource> native;
    ComPtr<ID3D11Texture2D> shared;
    ComPtr<ID3D11RenderTargetView> rtv;
};
struct Eye {
    Texture color, depth, motion, output;
    NVSDK_NGX_Handle* feature{};
    NVSDK_NGX_Parameter* params{};
};
struct Fence {
    ComPtr<ID3D12Fence> gpu;
    ComPtr<ID3D11Fence> game;
};
struct Slot {
    ComPtr<ID3D12CommandAllocator> alloc;
    UINT64 retirement{};
};
struct Backend {
    ComPtr<ID3D11Device5> game;
    ComPtr<ID3D11DeviceContext4> context;
    ComPtr<ID3D12Device> device;
    ComPtr<ID3D12CommandQueue> queue;
    ComPtr<ID3D12GraphicsCommandList> list;
    Fence inputs, outputs;
    Slot slots[kRing];
    Eye eyes[2];
    UINT64 submitted{};
    unsigned width{}, height{}, rw{}, rh{};
    bool ngx{}, untracked{};
    wchar_t folder[MAX_PATH]{};
    const wchar_t* paths[1]{};
    NVSDK_NGX_FeatureCommonInfo common{};

    bool Share(ID3D12DeviceChild* resource, bool isFence, void** out) {
        HANDLE handle{};
        HRESULT hr=device->CreateSharedHandle(resource,nullptr,GENERIC_ALL,nullptr,&handle);
        if (FAILED(hr)) return Fail("create shared handle",hr);
        hr=isFence ? game->OpenSharedFence(handle,__uuidof(ID3D11Fence),out)
                   : game->OpenSharedResource1(handle,__uuidof(ID3D11Texture2D),out);
        CloseHandle(handle);
        return SUCCEEDED(hr) || Fail("open shared resource",hr);
    }
    bool MakeFence(Fence& fence) {
        HRESULT hr=device->CreateFence(0,D3D12_FENCE_FLAG_SHARED,IID_PPV_ARGS(&fence.gpu));
        if (FAILED(hr)) return Fail("create interop fence",hr);
        return Share(fence.gpu.Get(),true,reinterpret_cast<void**>(fence.game.GetAddressOf()));
    }
    bool MakeTexture(Texture& t, DXGI_FORMAT fmt, bool render) {
        D3D12_HEAP_PROPERTIES heap{}; heap.Type=D3D12_HEAP_TYPE_DEFAULT;
        D3D12_RESOURCE_DESC d{};
        d.Dimension=D3D12_RESOURCE_DIMENSION_TEXTURE2D;
        d.Width=render?rw:width; d.Height=render?rh:height;
        d.MipLevels=d.DepthOrArraySize=1; d.SampleDesc.Count=1; d.Format=fmt;
        d.Flags=D3D12_RESOURCE_FLAG_ALLOW_SIMULTANEOUS_ACCESS |
            D3D12_RESOURCE_FLAG_ALLOW_RENDER_TARGET | D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
        HRESULT hr=device->CreateCommittedResource(&heap,D3D12_HEAP_FLAG_SHARED,&d,
            D3D12_RESOURCE_STATE_COMMON,nullptr,IID_PPV_ARGS(&t.native));
        if (FAILED(hr)) return Fail("allocate shared texture",hr);
        if (!Share(t.native.Get(),false,reinterpret_cast<void**>(t.shared.GetAddressOf()))) return false;
        if (render && FAILED(hr=game->CreateRenderTargetView(t.shared.Get(),nullptr,&t.rtv)))
            return Fail("create depth/motion target",hr);
        return true;
    }
    bool Submit() {
        HRESULT hr=list->Close();
        if (FAILED(hr)) return Fail("close command list",hr);
        ID3D12CommandList* lists[]={list.Get()};
        queue->ExecuteCommandLists(1,lists);
        hr=queue->Signal(outputs.gpu.Get(),submitted+1);
        if (FAILED(hr)) { untracked=true; return Fail("signal output fence",hr); }
        slots[submitted%kRing].retirement=submitted+1;
        ++submitted;
        return true;
    }
    bool Initialize(ID3D11Device* source, ID3D11DeviceContext* ctx) {
        const auto* dir=LogDirectory();
        if (!dir || !*dir || wcslen(dir)+21>=MAX_PATH) return Fail("mod directory unavailable");
        wcscpy_s(folder,dir);
        size_t len=wcslen(folder);
        while (len>1 && (folder[len-1]==L'\\' || folder[len-1]==L'/')) folder[--len]=0;
        wchar_t runtime[MAX_PATH]{};
        swprintf_s(runtime,L"%s\\nvngx_dlssg.dll",folder);
        const DWORD attr=GetFileAttributesW(runtime);
        if (attr==INVALID_FILE_ATTRIBUTES || (attr&FILE_ATTRIBUTE_DIRECTORY))
            return Fail("nvngx_dlssg.dll missing from mod folder");
        ComPtr<IDXGIDevice> dxgi; ComPtr<IDXGIAdapter> adapter;
        HRESULT hr;
        if (FAILED(hr=source->QueryInterface(IID_PPV_ARGS(&game))) ||
            FAILED(hr=ctx->QueryInterface(IID_PPV_ARGS(&context))) ||
            FAILED(hr=source->QueryInterface(IID_PPV_ARGS(&dxgi))) ||
            FAILED(hr=dxgi->GetAdapter(&adapter)) ||
            FAILED(hr=D3D12CreateDevice(adapter.Get(),D3D_FEATURE_LEVEL_12_0,IID_PPV_ARGS(&device))))
            return Fail("D3D11/D3D12 interop unavailable",hr);
        paths[0]=folder;
        common.PathListInfo.Path=paths; common.PathListInfo.Length=1;
        auto r=NVSDK_NGX_D3D12_Init_with_ProjectID(kProject,NVSDK_NGX_ENGINE_TYPE_CUSTOM,
            HALOMCCVR_BUILD_COMMIT,folder,device.Get(),&common,NVSDK_NGX_Version_API);
        if (NVSDK_NGX_FAILED(r)) return Fail("NGX D3D12 initialization",r);
        ngx=true;
        NVSDK_NGX_Parameter* caps=nullptr;
        r=NVSDK_NGX_D3D12_GetCapabilityParameters(&caps);
        if (NVSDK_NGX_FAILED(r) || !caps) return Fail("NGX capability query",r);
        int available=0,reason=0,needsDriver=0;
        r=NVSDK_NGX_Parameter_GetI(caps,NVSDK_NGX_Parameter_FrameGeneration_Available,&available);
        NVSDK_NGX_Parameter_GetI(caps,NVSDK_NGX_Parameter_FrameGeneration_FeatureInitResult,&reason);
        NVSDK_NGX_Parameter_GetI(caps,NVSDK_NGX_Parameter_FrameGeneration_NeedsUpdatedDriver,&needsDriver);
        NVSDK_NGX_D3D12_DestroyParameters(caps);
        if (NVSDK_NGX_FAILED(r) || !available || needsDriver)
            return Fail(needsDriver?"NVIDIA driver update required":"NGX Frame Generation unavailable",
                        reason?static_cast<unsigned>(reason):static_cast<unsigned>(r));
        D3D12_COMMAND_QUEUE_DESC desc{}; desc.Type=D3D12_COMMAND_LIST_TYPE_DIRECT;
        if (FAILED(hr=device->CreateCommandQueue(&desc,IID_PPV_ARGS(&queue)))) return Fail("create queue",hr);
        if (!MakeFence(inputs) || !MakeFence(outputs)) return false;
        for (auto& slot:slots)
            if (FAILED(hr=device->CreateCommandAllocator(desc.Type,IID_PPV_ARGS(&slot.alloc))))
                return Fail("create allocator",hr);
        if (FAILED(hr=device->CreateCommandList(0,desc.Type,slots[0].alloc.Get(),nullptr,IID_PPV_ARGS(&list))))
            return Fail("create command list",hr);
        for (auto& eye:eyes) {
            if (!MakeTexture(eye.color,DXGI_FORMAT_R8G8B8A8_UNORM,false) ||
                !MakeTexture(eye.output,DXGI_FORMAT_R8G8B8A8_UNORM,false) ||
                !MakeTexture(eye.depth,DXGI_FORMAT_R32_FLOAT,true) ||
                !MakeTexture(eye.motion,DXGI_FORMAT_R16G16_FLOAT,true)) return false;
            r=NVSDK_NGX_D3D12_AllocateParameters(&eye.params);
            if (NVSDK_NGX_FAILED(r) || !eye.params) return Fail("allocate feature parameters",r);
            NVSDK_NGX_DLSSG_Create_Params create{width,height,DXGI_FORMAT_R8G8B8A8_UNORM,rw,rh,false};
            r=NGX_D3D12_CREATE_DLSSG(list.Get(),1,1,&eye.feature,eye.params,&create);
            if (NVSDK_NGX_FAILED(r) || !eye.feature) return Fail("create per-eye Frame Generation",r);
        }
        if (!Submit()) return false;
        LOG("NVIDIA DLSS-G: NGX D3D12 stereo features created, %ux%u per eye, depth + camera motion %ux%u, runtime %ls",width,height,rw,rh,runtime);
        return true;
    }
    void Transition(Texture& t, D3D12_RESOURCE_STATES state, bool returning) {
        D3D12_RESOURCE_BARRIER b{}; b.Type=D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
        b.Transition={t.native.Get(),D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES,
            returning?state:D3D12_RESOURCE_STATE_COMMON,returning?D3D12_RESOURCE_STATE_COMMON:state};
        list->ResourceBarrier(1,&b);
    }
    void Barriers(Eye& e,bool returning) {
        Transition(e.color,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,returning);
        Transition(e.depth,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,returning);
        Transition(e.motion,D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE,returning);
        Transition(e.output,D3D12_RESOURCE_STATE_UNORDERED_ACCESS,returning);
    }
    bool Record(int i, const dlss::CameraSample& c, const dlss::CameraSample& previous, bool reset) {
        auto& e=eyes[i];
        NVSDK_NGX_D3D12_DLSSG_Eval_Params in{};
        in.pBackbuffer=e.color.native.Get();
        in.pDepth=e.depth.native.Get();
        in.pMVecs=e.motion.native.Get();
        in.pOutputInterpFrame=e.output.native.Get();
        NVSDK_NGX_DLSSG_Opt_Eval_Params o{};
        if (!Planes(c.projection,o.cameraNear,o.cameraFar)) return Fail("invalid projection");
        const Matrix proj=Projection(c.projection), inv=Unproject(c.projection);
        const Matrix toPrev=Reproject(c,previous), toNow=Reproject(previous,c);
        memcpy(o.cameraViewToClip,proj.m,sizeof(proj.m));
        memcpy(o.clipToCameraView,inv.m,sizeof(inv.m));
        memcpy(o.clipToPrevClip,toPrev.m,sizeof(toPrev.m));
        memcpy(o.prevClipToClip,toNow.m,sizeof(toNow.m));
        for (int j=0;j<4;++j) o.clipToLensClip[j][j]=1;
        memcpy(o.cameraPos,c.position,sizeof(c.position));
        memcpy(o.cameraUp,c.up,sizeof(c.up));
        memcpy(o.cameraFwd,c.forward,sizeof(c.forward));
        memcpy(o.cameraRight,c.right,sizeof(c.right));
        o.cameraFOV=2.f*std::atan(c.projection.tanY);
        o.cameraAspectRatio=c.projection.tanX/c.projection.tanY;
        o.jitterOffset[0]=c.jitterNdcX*rw*.5f;
        o.jitterOffset[1]=-c.jitterNdcY*rh*.5f;
        o.reset=reset; o.depthInverted=c.projection.depthInverted;
        o.cameraMotionIncluded=true;
        o.mvecScale[0]=o.mvecScale[1]=1.f;
        o.motionVectorsInvalidValue=-65504.f;
        o.mvecsSubrectSize=o.depthSubrectSize={rw,rh};
        o.backbufferSubrectSize=o.outputInterpSubrectSize={width,height};
        o.multiFrameCount=1; o.multiFrameIndex=1;
        Barriers(e,false);
        auto r=NGX_D3D12_EVALUATE_DLSSG(list.Get(),e.feature,e.params,&in,&o);
        if (NVSDK_NGX_FAILED(r)) return Fail(i?"evaluate right eye":"evaluate left eye",r);
        Barriers(e,true);
        return true;
    }
    Result Run(ID3D11Texture2D* stereo, const dlss::CameraSample now[2],
               const dlss::CameraSample prev[2], bool reset) {
        auto& slot=slots[submitted%kRing];
        const UINT64 done=outputs.gpu->GetCompletedValue();
        if (done==UINT64_MAX) { Fail("D3D12 device removed"); return Result::Failed; }
        if (slot.retirement>done) return Result::Busy;
        HRESULT hr;
        if (FAILED(hr=slot.alloc->Reset()) || FAILED(hr=list->Reset(slot.alloc.Get(),nullptr))) {
            Fail("reset command allocator",hr); return Result::Failed;
        }
        for (unsigned i=0;i<2;++i) {
            context->CopySubresourceRegion(eyes[i].color.shared.Get(),0,0,0,0,stereo,i,nullptr);
            if (!Record(i,now[i],reset?now[i]:prev[i],reset)) {
                list->Close();
                return Result::Failed;
            }
        }
        // D3D11 writes -> D3D12 inference -> D3D11 XR slice copies. The
        // previous slice copies precede the next input signal on the same
        // immediate context, so no resource is reused while still in flight.
        if (FAILED(hr=context->Signal(inputs.game.Get(),submitted+1))) {
            Fail("signal D3D11 inputs",hr); return Result::Failed;
        }
        context->Flush();
        if (FAILED(hr=queue->Wait(inputs.gpu.Get(),submitted+1))) {
            Fail("wait for D3D11 inputs",hr); return Result::Failed;
        }
        if (!Submit()) return Result::Failed;
        if (FAILED(hr=context->Wait(outputs.game.Get(),submitted))) {
            Fail("wait for DLSS-G outputs",hr); return Result::Failed;
        }
        return Result::Ready;
    }
    bool Drain() {
        if (untracked) return false;
        if (!submitted || outputs.gpu->GetCompletedValue()>=submitted) return true;
        HANDLE event=CreateEventW(nullptr,FALSE,FALSE,nullptr);
        if (!event) return false;
        const bool done=SUCCEEDED(outputs.gpu->SetEventOnCompletion(submitted,event)) &&
                        WaitForSingleObject(event,3000)==WAIT_OBJECT_0;
        CloseHandle(event);
        return done;
    }
    ~Backend() {
        for (auto& e:eyes) {
            if (e.feature) NVSDK_NGX_D3D12_ReleaseFeature(e.feature);
            if (e.params) NVSDK_NGX_D3D12_DestroyParameters(e.params);
        }
        if (ngx) NVSDK_NGX_D3D12_Shutdown1(device.Get());
    }
};
Backend* active=nullptr;
bool abandoned=false;
}
const char* Error() { return failure; }
void Stop() {
    if (!active) return;
    if (active->Drain()) delete active;
    else {
        // Never free NGX resources under outstanding command lists.
        abandoned=true;
        Fail("GPU drain timed out, keeping resources until process exit");
    }
    active=nullptr;
}
bool Start(ID3D11Device* device, ID3D11DeviceContext* context, unsigned w, unsigned h,
           unsigned renderW, unsigned renderH) {
    Stop();
    if (abandoned || !device || !context || !w || !h || !renderW || !renderH) return false;
    failure[0]=0;
    active=new (std::nothrow) Backend{};
    if (!active) return Fail("allocate backend");
    active->width=w; active->height=h; active->rw=renderW; active->rh=renderH;
    if (!active->Initialize(device,context)) { Stop(); return false; }
    return true;
}
ID3D11RenderTargetView* Motion(int eye) { return active->eyes[eye].motion.rtv.Get(); }
ID3D11RenderTargetView* Depth(int eye) { return active->eyes[eye].depth.rtv.Get(); }
ID3D11Texture2D* Output(int eye) { return active->eyes[eye].output.shared.Get(); }
Result Evaluate(ID3D11Texture2D* stereo,const dlss::CameraSample now[2],
                const dlss::CameraSample prev[2],bool reset) {
    return active?active->Run(stereo,now,prev,reset):Result::Failed;
}
}
