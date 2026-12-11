// Included in the spectator window implementation. Only the consumer owns
// the second immediate context and presents its swapchain. The game thread
// never waits for a capture slot, a GPU fence or a presentation deadline.
struct SpectatorPacer {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Slot {
        Ptr<ID3D11Texture2D> source, shared;
        Ptr<IDXGIKeyedMutex> write, read;
        std::atomic<int64_t> ready{0};
    } slots[3];
    Ptr<ID3D11Device> device;
    Ptr<ID3D11DeviceContext> context;
    Ptr<ID3D11Texture2D> history[2];
    Ptr<ID3D11ShaderResourceView> views[2];
    Ptr<ID3D11VertexShader> vs;
    Ptr<ID3D11PixelShader> ps;
    Ptr<ID3D11Buffer> constants;
    HANDLE thread{}, stop{}, timer{};
    IDXGISwapChain1* chain{};
    UINT flags{};
    int fps{};
    bool blend{};
    std::atomic<bool> presentedOnce{false};
    std::atomic<bool> failed{false};
    std::atomic<unsigned> skipped{0};
    static int64_t Now() noexcept {
        LARGE_INTEGER q{}; QueryPerformanceCounter(&q); return q.QuadPart;
    }
    ~SpectatorPacer() {
        if(thread) {
            SetEvent(stop);
            WaitForSingleObject(thread,INFINITE);
            CloseHandle(thread);
        }
        if(stop) CloseHandle(stop);
        if(timer) CloseHandle(timer);
    }
    bool Init(UINT width,UINT height,int rate,bool interpolate) noexcept {
        fps=rate; blend=interpolate;
        Ptr<IDXGIDevice> dx;
        Ptr<IDXGIAdapter> adapter;
        if(FAILED(g_device->QueryInterface(IID_PPV_ARGS(dx.GetAddressOf()))) ||
           FAILED(dx->GetAdapter(adapter.GetAddressOf()))) return false;
        ScopedSpectatorSwapchainCreate isolated;
        if(FAILED(D3D11CreateDevice(adapter.Get(),D3D_DRIVER_TYPE_UNKNOWN,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,nullptr,0,
            D3D11_SDK_VERSION,device.GetAddressOf(),nullptr,context.GetAddressOf())) ||
            device.Get()==g_device) return false;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=width; d.Height=height; d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags=D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
        for(auto& slot:slots) {
            Ptr<IDXGIResource> resource;
            HANDLE handle{};
            if(FAILED(g_device->CreateTexture2D(&d,nullptr,slot.source.GetAddressOf())) ||
               FAILED(slot.source.As(&resource)) || FAILED(resource->GetSharedHandle(&handle)) ||
               FAILED(device->OpenSharedResource(handle,IID_PPV_ARGS(slot.shared.GetAddressOf()))) ||
               FAILED(slot.source.As(&slot.write)) || FAILED(slot.shared.As(&slot.read))) return false;
        }
        d.MiscFlags=0;
        for(int i=0;i<2;++i)
            if(FAILED(device->CreateTexture2D(&d,nullptr,history[i].GetAddressOf())) ||
               FAILED(device->CreateShaderResourceView(history[i].Get(),nullptr,views[i].GetAddressOf()))) return false;
        stop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
        timer=CreateWaitableTimerExW(nullptr,nullptr,0x2,TIMER_ALL_ACCESS);
        if(!timer) timer=CreateWaitableTimerW(nullptr,FALSE,nullptr);
        return stop && timer;
    }
    bool Shaders() noexcept {
        static constexpr char code[]=R"(
            Texture2D<float4> a:register(t0); Texture2D<float4> b:register(t1);
            cbuffer Params:register(b0){float amount;}
            float4 vertex(uint id:SV_VertexID):SV_Position {
                return float4(id==1?3:-1,id==2?3:-1,0,1);
            }
            float4 pixel(float4 p:SV_Position):SV_Target {
                int3 loc=int3(p.xy,0);return lerp(a.Load(loc),b.Load(loc),amount);
            })";
        Ptr<ID3DBlob> v,p;
        D3D11_BUFFER_DESC d{}; d.ByteWidth=16; d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        return SUCCEEDED(D3DCompile(code,sizeof(code)-1,nullptr,nullptr,nullptr,"vertex","vs_4_0",0,0,v.GetAddressOf(),nullptr)) &&
               SUCCEEDED(D3DCompile(code,sizeof(code)-1,nullptr,nullptr,nullptr,"pixel","ps_4_0",0,0,p.GetAddressOf(),nullptr)) &&
               SUCCEEDED(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,vs.GetAddressOf())) &&
               SUCCEEDED(device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,ps.GetAddressOf())) &&
               SUCCEEDED(device->CreateBuffer(&d,nullptr,constants.GetAddressOf()));
    }
    Slot* TryWrite() noexcept {
        for(auto& slot:slots) {
            if(slot.ready.load(std::memory_order_acquire)) continue;
            const auto hr=slot.write->AcquireSync(0,0);
            if(hr==S_OK) return &slot;
            if(hr!=WAIT_TIMEOUT) failed.store(true);
        }
        skipped.fetch_add(1,std::memory_order_relaxed);
        return nullptr;
    }
    void Publish(Slot& slot,bool drawn) noexcept {
        if(FAILED(slot.write->ReleaseSync(drawn?1:0))) failed.store(true);
        else if(drawn) slot.ready.store(Now(),std::memory_order_release);
    }
    static DWORD WINAPI Run(void* state) noexcept {
        auto& self=*static_cast<SpectatorPacer*>(state);
        if(!self.Loop()) self.failed.store(true);
        return 0;
    }
    bool Loop() noexcept {
        LARGE_INTEGER f{}; QueryPerformanceFrequency(&f);
        if(blend && !Shaders()) return false;
        Ptr<ID3D11Texture2D> back;
        Ptr<ID3D11RenderTargetView> target;
        if(FAILED(chain->GetBuffer(0,IID_PPV_ARGS(back.GetAddressOf()))) ||
           FAILED(device->CreateRenderTargetView(back.Get(),nullptr,target.GetAddressOf()))) return false;
        D3D11_TEXTURE2D_DESC d{}; back->GetDesc(&d);
        const D3D11_VIEWPORT vp{0,0,float(d.Width),float(d.Height),0,1};
        const int64_t start=Now();
        int64_t stamp[2]{};
        int newest=0;
        int64_t sourcePeriod=0;
        auto report=start;
        unsigned presented=0, busy=0;
        HANDLE waits[]{stop,timer};
        for(;;) {
            auto now=Now();
            const auto next=start+spectator_clock::Next(now-start,f.QuadPart,fps);
            LARGE_INTEGER due{}; due.QuadPart=-1-(next-now)*10000000/f.QuadPart;
            if(!SetWaitableTimer(timer,&due,0,nullptr,nullptr,FALSE)) return false;
            const auto wait=WaitForMultipleObjects(2,waits,FALSE,INFINITE);
            if(wait!=WAIT_OBJECT_0+1) return wait==WAIT_OBJECT_0;
            // Drain in timestamp order. Recycle an old frame even if a newer one won.
            for(int n=0;n<3;++n) {
                Slot* slot=nullptr;
                int64_t at=0;
                for(auto& s:slots) {
                    auto t=s.ready.load(std::memory_order_acquire);
                    if(t && (!at || t<at)) {slot=&s; at=t;}
                }
                if(!slot) break;
                auto hr=slot->read->AcquireSync(1,0);
                if(hr==WAIT_TIMEOUT) break;
                if(hr!=S_OK) return false;
                if(at>stamp[newest]) {
                    // Average normal input intervals so a late input cannot move the sample
                    // time backwards. A long gap starts a fresh interpolation history.
                    const int64_t interval = at - stamp[newest];
                    if (!stamp[newest] || interval > f.QuadPart / 20)
                        sourcePeriod = 0;
                    else if (interval >= f.QuadPart / 240)
                        sourcePeriod = sourcePeriod ? (7 * sourcePeriod + interval) / 8 : interval;
                    newest^=1;
                    context->CopyResource(history[newest].Get(),slot->shared.Get());
                    stamp[newest]=at;
                }
                if(FAILED(slot->read->ReleaseSync(0))) return false;
                slot->ready.store(0,std::memory_order_release);
            }
            if(!stamp[newest] || next-stamp[newest]>f.QuadPart/4) continue;
            const int prior=newest^1;
            // Delay the spectator sample by one source period, independent
            // of the output rate. Clamp the estimate across pauses.
            const auto period=std::clamp<int64_t>(sourcePeriod,f.QuadPart/240,f.QuadPart/30);
            const auto amount=blend ? spectator_clock::Weight(stamp[prior],stamp[newest],next-period,f.QuadPart) : 1.f;
            if(amount==1.f || amount==0.f) {
                context->CopyResource(back.Get(),history[amount==1.f ? newest : prior].Get());
            } else {
                const float params[4]{amount,0,0,0};
                context->UpdateSubresource(constants.Get(),0,nullptr,params,0,0);
                context->PSSetConstantBuffers(0,1,constants.GetAddressOf());
                ID3D11ShaderResourceView* inputs[]{views[prior].Get(),views[newest].Get()};
                context->PSSetShaderResources(0,2,inputs);
                context->VSSetShader(vs.Get(),nullptr,0);
                context->PSSetShader(ps.Get(),nullptr,0);
                context->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
                context->RSSetViewports(1,&vp);
                context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
                context->Draw(3,0);
                ID3D11ShaderResourceView* empty[2]{};
                context->PSSetShaderResources(0,2,empty);
                context->OMSetRenderTargets(0,nullptr,nullptr);
            }
            const auto hr=chain->Present(0,flags|DXGI_PRESENT_DO_NOT_WAIT);
            if(FAILED(hr) && hr!=DXGI_ERROR_WAS_STILL_DRAWING) return false;
            if(hr==S_OK) {
                ++presented;
                presentedOnce.store(true, std::memory_order_release);
            }
            else ++busy;
            if(next-report>=10*f.QuadPart) {
                LOG("Spectator clock: %.2f fps, target %d, skipped inputs %u, busy outputs %u",
                    double(presented)*double(f.QuadPart)/double(next-report),fps,
                    skipped.exchange(0,std::memory_order_relaxed),busy);
                presented=busy=0;
                report=next;
            }
        }
    }
};
SpectatorPacer* g_pacer=nullptr;
int g_requestedRate=0;
bool g_requestedBlend=false;
