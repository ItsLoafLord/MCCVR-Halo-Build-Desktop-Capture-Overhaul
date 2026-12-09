// Render-thread owned. Endpoints and shader output have the same two-slice
// layout as the headset. The spectator and the real world chain stay independent.
struct StereoFrameGenerator
{
    template<class T> using Ptr = Microsoft::WRL::ComPtr<T>;
    struct Sample {
        uint64_t serial{}, epoch{}, depthEpoch{};
        GameTitle title{GameTitle::None};
        bool reconstructed{};
        uint32_t generation{};
        XrTime time{};
        double periodMs{};
        XrCompositionLayerProjectionView eye[2]{};
    };
    struct Frame {
        Ptr<ID3D11Texture2D> image;
        Ptr<ID3D11ShaderResourceView> srv;
        Sample sample{};
    };
    Frame frames[3];
    Ptr<ID3D11Texture2D> output, readback;
    Ptr<ID3D11UnorderedAccessView> target;
    Ptr<ID3D11ComputeShader> shader;
    Ptr<ID3D11DeviceContext> deferred;
    Ptr<ID3D11Query> finished, clock, gpuStart, gpuEnd;
    XrSwapchain chain{XR_NULL_HANDLE};
    std::vector<XrSwapchainImageD3D11KHR> images;
    std::vector<std::array<Ptr<ID3D11RenderTargetView>,2>> visorTargets;
    XrCompositionLayerProjectionView midpoint[2]{};
    unsigned width{}, height{}, next{}, count{};
    int mode{};
    bool failed{}, reading{}, timing{};
    uint64_t nextQualityMs{};
    DWORD64 reportStart{};
    unsigned rendered{}, acceptedReal{}, acceptedGenerated{}, gpuSamples{};
    double latencySum{}, predictionDelaySum{}, gpuSum{};
    struct {
        double midpointMs{}, prepareMs{}, endpointMs{}, worstPrepareMs{};
        unsigned count{};
    } submitTimes;
    LONGLONG captureQpc{};
    // CPU wall time through geometry preparation and NGX submission only.
    // GPU work, XR waits and initialization are reported separately.
    double submitCpuMs{};
    unsigned submitSamples{};

    unsigned renderW{}, renderH{};
    dlss::CameraSample previousCamera[2]{};
    Sample previousSample{};
    bool ngxReady{};
    unsigned ngxPairs{};
    StereoCadence cadence{};
    XrTime lastRealTime{}, currentTime{};
    unsigned unavailable{}, uneven{};
    bool EndpointReady(const Sample& s) {
        // Once valid, this packet is immutable until the single render
        // consumer acknowledges it. Peek only. PrepareNextFrame owns the
        // sequence handshake and is still the sole Begin for the endpoint.
        const auto epoch=g_framePacingSessionEpoch.load(std::memory_order_acquire);
        if (!g_waitThread || g_waitThreadStop.load() || g_waitPipelineFaulted.load() ||
            !g_waitedStateValid.load(std::memory_order_acquire) ||
            g_waitedSessionEpochStart.load()!=epoch || g_waitedSessionEpochEnd.load()!=epoch ||
            g_waitedPacketSequence.load()!=g_waitConsumedSequence.load()+1) {
            ++unavailable;
            return false;
        }
        if (!lastRealTime || !StereoCadence::Adjacent(g_waitedFrameState.shouldRender!=0,
                (s.time-lastRealTime)/1e6, (g_waitedFrameState.predictedDisplayTime-s.time)/1e6, s.periodMs)) {
            ++uneven;
            return false;
        }
        return true;
    }
    void BreakHistory() {
        count=0;
        cadence={};
        captureQpc=0;
        lastRealTime=0;
        // Menu, loading and scope time must not dilute the next gameplay rate.
        reportStart=0;
        rendered=acceptedReal=acceptedGenerated=gpuSamples=unavailable=uneven=0;
        latencySum=predictionDelaySum=gpuSum=0;
        submitTimes={};
        submitCpuMs=0; submitSamples=0;
    }
    void Reset() {
        if (mode==stereo_fg::Nvidia) dlssg::Stop();
        g_dlssgFailed=false;
        visorTargets.clear();
        if (chain) xrDestroySwapchain(chain);
        *this = {};
    }
    void Waiting(const char* reason) {
        char text[192]{};
        sprintf_s(text,"DLSS-G using real frames only: %.148s",reason);
        if (strcmp(text,g_status.dlssgStatus)) {
            strcpy_s(g_status.dlssgStatus,text);
            LOG("%s",text);
        }
    }
    void Fail(const char* stage) {
        const bool nvidia=mode==stereo_fg::Nvidia;
        if (nvidia) Waiting(stage);
        Reset();
        g_dlssgFailed=nvidia;
        failed=true;
        LOG("Stereo FG: %s failed; native stereo active. Switch Off to retry.",stage);
    }
    bool Allocate(int requested, unsigned w, unsigned h) {
        mode=requested; width=w; height=h;
        const bool validate=mode==stereo_fg::Validate;
        const D3D_SHADER_MACRO validation[]={{"VALIDATE","1"},{nullptr,nullptr}};
        Ptr<ID3DBlob> code, message;
        if (FAILED(D3DCompile(kStereoOpticalFlowCs,sizeof(kStereoOpticalFlowCs)-1,"stereo midpoint",
                validate ? validation : nullptr,nullptr,"main","cs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,
                0,&code,&message))) {
            if (message) LOG("Stereo FG shader: %s",(const char*)message->GetBufferPointer());
            return false;
        }
        if (FAILED(g_device->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&shader)) ||
            FAILED(g_device->CreateDeferredContext(0,&deferred))) return false;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=w; desc.Height=h; desc.ArraySize=2; desc.MipLevels=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM; desc.SampleDesc.Count=1;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        for (int i=0;i<(validate ? 3 : 2);++i)
            if (FAILED(g_device->CreateTexture2D(&desc,nullptr,&frames[i].image)) ||
                FAILED(g_device->CreateShaderResourceView(frames[i].image.Get(),nullptr,&frames[i].srv))) return false;
        if (validate) {
            desc.Width=(w+15)/16; desc.Height=(h+15)/16; desc.Format=DXGI_FORMAT_R32G32_FLOAT;
        }
        desc.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        if (FAILED(g_device->CreateTexture2D(&desc,nullptr,&output)) ||
            FAILED(g_device->CreateUnorderedAccessView(output.Get(),nullptr,&target))) return false;
        if (validate) {
            desc.Usage=D3D11_USAGE_STAGING; desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ; desc.BindFlags=0;
            D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
            return SUCCEEDED(g_device->CreateTexture2D(&desc,nullptr,&readback)) &&
                   SUCCEEDED(g_device->CreateQuery(&q,&finished));
        }
        return AllocatePresentation(w,h);
    }
    bool AllocatePresentation(unsigned w,unsigned h) {
        D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
        if (FAILED(g_device->CreateQuery(&q,&clock))) return false;
        q.Query=D3D11_QUERY_TIMESTAMP;
        if (FAILED(g_device->CreateQuery(&q,&gpuStart)) || FAILED(g_device->CreateQuery(&q,&gpuEnd))) return false;
        XrSwapchainCreateInfo ci{XR_TYPE_SWAPCHAIN_CREATE_INFO};
        ci.usageFlags=XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT | XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT;
        ci.format=g_xrFormat; ci.width=w; ci.height=h; ci.arraySize=2;
        ci.sampleCount=ci.mipCount=ci.faceCount=1;
        if (xrCreateSwapchain(g_session,&ci,&chain)!=XR_SUCCESS) return false;
        uint32_t n=0;
        if (xrEnumerateSwapchainImages(chain,0,&n,nullptr)!=XR_SUCCESS || !n) return false;
        images.assign(n,{XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR});
        if (xrEnumerateSwapchainImages(chain,n,&n,reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data()))!=XR_SUCCESS ||
            !n || n!=images.size()) return false;
        if (mode==stereo_fg::Nvidia) {
            visorTargets.resize(n);
            D3D11_RENDER_TARGET_VIEW_DESC d{};
            d.Format=static_cast<DXGI_FORMAT>(g_xrFormat);
            d.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2DARRAY;
            d.Texture2DArray.ArraySize=1;
            for (unsigned i=0;i<n;++i) for (unsigned eye=0;eye<2;++eye) {
                d.Texture2DArray.FirstArraySlice=eye;
                if (FAILED(g_device->CreateRenderTargetView(images[i].texture,&d,
                        visorTargets[i][eye].GetAddressOf()))) return false;
            }
        }
        return true;
    }
    void Poll() {
        if (timing) {
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT disjoint{};
            UINT64 a{}, b{};
            constexpr UINT flags=D3D11_ASYNC_GETDATA_DONOTFLUSH;
            if (g_context->GetData(clock.Get(),&disjoint,sizeof(disjoint),flags)==S_OK &&
                g_context->GetData(gpuStart.Get(),&a,sizeof(a),flags)==S_OK &&
                g_context->GetData(gpuEnd.Get(),&b,sizeof(b),flags)==S_OK) {
                if (!disjoint.Disjoint && disjoint.Frequency && b>=a) {
                    gpuSum+=1000.*(b-a)/disjoint.Frequency; ++gpuSamples;
                }
                timing=false;
            }
        }
        if (!reading || g_context->GetData(finished.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH)!=S_OK) return;
        reading=false;
        for (unsigned eye=0;eye<2;++eye) {
            D3D11_MAPPED_SUBRESOURCE map{};
            if (FAILED(g_context->Map(readback.Get(),eye,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&map))) continue;
            unsigned n=0; double error=0,hold=0;
            for (unsigned y=0;y<(height+15)/16;++y) {
                const float* row=reinterpret_cast<const float*>(static_cast<const char*>(map.pData)+y*map.RowPitch);
                for (unsigned x=0;x<(width+15)/16;++x) {error+=row[2*x];hold+=row[2*x+1];++n;}
            }
            g_context->Unmap(readback.Get(),eye);
            LOG("Stereo FG quality eye %u: held-out luma MAE %.2f/255, repeated-frame MAE %.2f/255 (%u samples)",
                eye,255.*error/n,255.*hold/n,n);
        }
    }
    static bool Compatible(const Sample& a,const Sample& b) {
        if (!a.serial || a.serial+1!=b.serial || a.epoch!=b.epoch ||
            a.title!=b.title || a.depthEpoch!=b.depthEpoch || a.reconstructed!=b.reconstructed ||
            a.generation!=b.generation || b.time<=a.time || b.time-a.time>55000000) return false;
        for (int i=0;i<2;++i) {
            const auto& x=a.eye[i]; const auto& y=b.eye[i];
            const auto& p=x.pose.position; const auto& q=y.pose.position;
            const auto& u=x.pose.orientation; const auto& v=y.pose.orientation;
            float dp=(p.x-q.x)*(p.x-q.x)+(p.y-q.y)*(p.y-q.y)+(p.z-q.z)*(p.z-q.z);
            float dot=u.x*v.x+u.y*v.y+u.z*v.z+u.w*v.w;
            if (!(dp<.01f && std::abs(dot)>.996f) ||
                memcmp(&x.fov,&y.fov,sizeof(x.fov)) ||
                memcmp(&x.subImage.imageRect,&y.subImage.imageRect,sizeof(x.subImage.imageRect))) return false;
        }
        return true;
    }
    void SetPose(const Sample& a,const Sample& b) {
        for (int i=0;i<2;++i) {
            midpoint[i]=b.eye[i];
            midpoint[i].subImage.swapchain=chain;
            const auto& p=a.eye[i].pose; const auto& q=b.eye[i].pose;
            midpoint[i].pose.position={(p.position.x+q.position.x)*.5f,(p.position.y+q.position.y)*.5f,
                                        (p.position.z+q.position.z)*.5f};
            auto u=p.orientation; auto v=q.orientation;
            float sign=(u.x*v.x+u.y*v.y+u.z*v.z+u.w*v.w)<0 ? -1.f : 1.f;
            XrQuaternionf m{u.x+sign*v.x,u.y+sign*v.y,u.z+sign*v.z,u.w+sign*v.w};
            float inv=1.f/std::sqrt(m.x*m.x+m.y*m.y+m.z*m.z+m.w*m.w);
            midpoint[i].pose.orientation={m.x*inv,m.y*inv,m.z*inv,m.w*inv};
        }
    }
    bool Capture(ID3D11Texture2D* image,const Sample& s,int requested) {
        if (failed || stereo_fg::Mode(requested)==stereo_fg::Off) return false;
        if (mode!=requested || width!=g_stereoW || height!=g_stereoH) {
            Reset();
            mode=requested; width=g_stereoW; height=g_stereoH;
            LOG("Stereo FG: %s at %ux%u per eye",stereo_fg::Name(mode),width,height);
        }
        Poll();
        LARGE_INTEGER now{}; QueryPerformanceCounter(&now);
        const double elapsed=captureQpc ? QpcMs(now.QuadPart-captureQpc) : 0;
        captureQpc=now.QuadPart;
        ++rendered;
        currentTime=s.time;
        if (!cadence.CaptureMode(mode,elapsed,s.periodMs)) {
            count=0;
            return false; // no history copies, compute, or extra XR wait
        }
        if (requested==stereo_fg::Nvidia) return CaptureNvidia(image,s);
        // A fast native session should not even allocate the extra stereo
        // swapchain, history textures or shader until it needs a midpoint.
        if (!shader) {
            if ((g_xrFormat!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB && g_xrFormat!=DXGI_FORMAT_R8G8B8A8_UNORM) ||
                !Allocate(requested,g_stereoW,g_stereoH)) { Fail("RGBA8 resources"); return false; }
            QueryPerformanceCounter(&now);
            captureQpc=now.QuadPart;
        }
        unsigned slots=mode==stereo_fg::Validate ? 3 : 2;
        Frame& curr=frames[next];
        Frame& prev=frames[(next+slots-1)%slots];
        Frame& first=frames[(next+1)%slots];
        if (count && !Compatible(prev.sample,s)) count=0;
        g_context->CopyResource(curr.image.Get(),image);
        curr.sample=s;
        next=(next+1)%slots; count=std::min(count+1,slots);

        if (count<slots) return false;
        // The regular OpenXR wait worker still owns the endpoint. Fixed
        // waits for its next slot instead of requiring an early handoff.
        if (mode==stereo_fg::Adaptive && !EndpointReady(s)) return false;
        if (mode==stereo_fg::Fixed && (!g_waitThread || g_waitThreadStop.load() ||
            g_waitPipelineFaulted.load() || g_waitedStateFailed.load() ||
            (g_waitedStateValid.load(std::memory_order_acquire) && !g_waitedFrameState.shouldRender))) {
            ++unavailable;
            return false;
        }
        if (mode==stereo_fg::Validate) {
            const auto d1=prev.sample.time-first.sample.time, d2=s.time-prev.sample.time;
            if (reading || GetTickCount64()<nextQualityMs || std::abs(d1-d2)>std::min(d1,d2)/5) return false;
            nextQualityMs=GetTickCount64()+1000;
        }
        ID3D11ShaderResourceView* srvs[]={first.srv.Get(),curr.srv.Get(),mode==stereo_fg::Validate ? prev.srv.Get() : nullptr};
        ID3D11UnorderedAccessView* uav=target.Get();
        deferred->CSSetShader(shader.Get(),nullptr,0);
        deferred->CSSetShaderResources(0,3,srvs);
        deferred->CSSetUnorderedAccessViews(0,1,&uav,nullptr);
        deferred->Dispatch((width+15)/16,(height+15)/16,2);
        Ptr<ID3D11CommandList> commands;
        if (FAILED(deferred->FinishCommandList(FALSE,&commands))) { Fail("compute recording"); return false; }
        const bool measure=stereo_fg::Generates(mode) && !timing;
        if (measure) { g_context->Begin(clock.Get()); g_context->End(gpuStart.Get()); }
        g_context->ExecuteCommandList(commands.Get(),TRUE);
        if (measure) { g_context->End(gpuEnd.Get()); g_context->End(clock.Get()); timing=true; }
        if (mode==stereo_fg::Validate) {
            g_context->CopyResource(readback.Get(),output.Get()); g_context->End(finished.Get()); reading=true;
            return false;
        }
        return Publish(first.sample,s);
    }
    bool Publish(const Sample& older,const Sample& s) {
        XrSwapchainImageAcquireInfo ai{XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO};
        XrSwapchainImageWaitInfo wi{XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO}; wi.timeout=XR_INFINITE_DURATION;
        XrSwapchainImageReleaseInfo ri{XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO};
        uint32_t idx=0;
        if (xrAcquireSwapchainImage(chain,&ai,&idx)!=XR_SUCCESS ||
            xrWaitSwapchainImage(chain,&wi)!=XR_SUCCESS || idx>=images.size()) { Fail("midpoint acquire/wait"); return false; }
        if (mode==stereo_fg::Nvidia) {
            for (unsigned eye=0;eye<2;++eye)
                g_context->CopySubresourceRegion(images[idx].texture,eye,0,0,0,dlssg::Output(eye),0,nullptr);
            if (s.title==GameTitle::Halo3) {
                for (unsigned eye=0;eye<2;++eye) {
                    const auto& hud=g_captureHudEyes[eye];
                    if (hud.srv && hud.serial==s.serial)
                        CompositeVisorHud(visorTargets[idx][eye].Get(),hud);
                }
            }
        } else g_context->CopyResource(images[idx].texture,output.Get());
        if (xrReleaseSwapchainImage(chain,&ri)!=XR_SUCCESS) { Fail("midpoint release"); return false; }
        SetPose(older,s);
        return true;
    }
    bool CaptureNvidia(ID3D11Texture2D* image,const Sample& s) {
        if (!g_waitThread || g_waitThreadStop.load() || g_waitPipelineFaulted.load() ||
            g_waitedStateFailed.load() || (g_waitedStateValid.load(std::memory_order_acquire) &&
               !g_waitedFrameState.shouldRender)) {
            ++unavailable; count=0;
            Waiting("OpenXR frame wait unavailable"); return false;
        }
        dlss::CameraSample cameras[2]{};
        for (int i=0;i<2;++i) {
            const auto& e=g_dlssEye[i];
            if (!stereo_fg::CurrentGeometry(s.title,s.serial,e.depthSerial,e.published && e.current.valid,
                    e.depthValid,e.depthDirect,e.depthCopySrv!=nullptr,e.borrowedCeDepth!=nullptr) ||
                !e.depthCopyDesc.Width || !e.depthCopyDesc.Height) {
                count=0;
                Waiting("waiting for matching scene depth and camera for both eyes"); return false;
            }
            cameras[i]=e.current;
        }
        if (s.title==GameTitle::Halo2 && g_dlssEye[0].halo2Anniversary!=g_dlssEye[1].halo2Anniversary) {
            count=0; Waiting("Halo 2 graphics switch in progress"); return false;
        }
        const auto& left=g_dlssEye[0].depthCopyDesc;
        const auto& right=g_dlssEye[1].depthCopyDesc;
        if (left.Width!=right.Width || left.Height!=right.Height) {
            count=0; Waiting("eye depth dimensions differ"); return false;
        }
        // The XR slice holds the full rendered cover. The runtime crops with
        // imageRect after interpolation. Map raw depth to the same full UVs.
        const unsigned rw=std::min(width,left.Width), rh=std::min(height,left.Height);
        if (ngxReady && (rw!=renderW || rh!=renderH)) {
            Reset(); return false;
        }
        if (!ngxReady) {
            if ((g_xrFormat!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB && g_xrFormat!=DXGI_FORMAT_R8G8B8A8_UNORM) ||
                !EnsureDlssMotionPipeline() || !AllocatePresentation(width,height)) {
                Fail("XR format, motion pipeline or swapchain"); return false;
            }
            renderW=rw; renderH=rh;
            if (!dlssg::Start(g_device,g_context,width,height,rw,rh)) {
                Fail(dlssg::Error()); return false;
            }
            ngxReady=true;
        }
        const bool reset=!count || !Compatible(previousSample,s) ||
                         dlssg::ResetPair(cameras,previousCamera);
        LARGE_INTEGER cpuStart{};
        QueryPerformanceCounter(&cpuStart);
        const bool measure=!timing;
        if (measure) { g_context->Begin(clock.Get()); g_context->End(gpuStart.Get()); }
        for (int i=0;i<2;++i)
            RunDlssMotionPass(g_dlssEye[i],reset?cameras[i]:previousCamera[i],rw,rh,
                              dlssg::Motion(i),dlssg::Depth(i));
        const auto result=dlssg::Evaluate(image,cameras,previousCamera,reset);
        if (measure) { g_context->End(gpuEnd.Get()); g_context->End(clock.Get()); timing=true; }
        if (result==dlssg::Result::Failed) { Fail(dlssg::Error()); return false; }
        if (result==dlssg::Result::Busy) {
            ++unavailable; count=0; Waiting("GPU queue busy"); return false;
        }
        if (!reset) {
            LARGE_INTEGER cpuEnd{};
            QueryPerformanceCounter(&cpuEnd);
            submitCpuMs+=QpcMs(cpuEnd.QuadPart-cpuStart.QuadPart);
            ++submitSamples;
        }
        const Sample older=previousSample;
        previousSample=s;
        previousCamera[0]=cameras[0]; previousCamera[1]=cameras[1];
        count=1;
        // NGX returns a copy on reset. It seeds the histories but is never
        // submitted as a generated frame or counted towards the XR rate.
        if (reset) {
            strcpy_s(g_status.dlssgStatus,"DLSS-G priming both eyes on a real frame");
            return false;
        }
        if (!Publish(older,s)) return false;
        if (!ngxPairs++) LOG("NVIDIA DLSS-G: both eyes evaluated and copied to the OpenXR midpoint chain");
        return true;
    }
    void NotePairSubmit(LONGLONG start, LONGLONG midpointEnd, LONGLONG prepared, LONGLONG end) {
        const double prepare=QpcMs(prepared-midpointEnd);
        submitTimes.midpointMs+=QpcMs(midpointEnd-start);
        submitTimes.prepareMs+=prepare;
        submitTimes.endpointMs+=QpcMs(end-prepared);
        submitTimes.worstPrepareMs=std::max(submitTimes.worstPrepareMs,prepare);
        ++submitTimes.count;
    }
    void Report(bool real, bool generated, XrDuration delay) {
        if (!mode || !captureQpc) return;
        if (real) {
            lastRealTime=currentTime+delay;
            ++acceptedReal; LARGE_INTEGER t{}; QueryPerformanceCounter(&t);
            latencySum+=QpcMs(t.QuadPart-captureQpc); predictionDelaySum+=delay/1e6;
        }
        if (generated) ++acceptedGenerated;
        if (mode==stereo_fg::Nvidia && generated && real)
            strcpy_s(g_status.dlssgStatus,"NVIDIA DLSS-G active in last gameplay. Both eyes submitted to OpenXR.");
        const auto now=GetTickCount64();
        if (!reportStart) reportStart=now;
        if (now-reportStart<3000) return;
        double seconds=(now-reportStart)/1000.;
        LOG("Stereo FG: %.1f real renders/s, XR accepted %u real + %u generated in %.2fs; "
            "real capture to xrEndFrame return %.2f ms, extra predicted display delay %.2f ms; "
            "stereo midpoint GPU %.2f ms (%u samples); %s; bypassed %u unready, %u uneven",rendered/seconds,acceptedReal,acceptedGenerated,seconds,
            latencySum/std::max(1u,acceptedReal),predictionDelaySum/std::max(1u,acceptedReal),gpuSum/std::max(1u,gpuSamples),gpuSamples,
            mode==stereo_fg::Validate ? "validation" : acceptedGenerated ? stereo_fg::Name(mode) : "native cadence",unavailable,uneven);
        if (submitSamples)
            LOG("Stereo FG CPU: motion and NGX submission %.3f ms per stereo pair (%u samples, excludes setup and XR)",
                submitCpuMs/submitSamples, submitSamples);
        if (const unsigned n=submitTimes.count)
            LOG("Stereo FG XR: %u pairs, generated End %.2f ms, real Wait+Begin %.2f ms "
                "(max %.2f), real End %.2f ms",n,submitTimes.midpointMs/n,
                submitTimes.prepareMs/n,submitTimes.worstPrepareMs,submitTimes.endpointMs/n);
        submitTimes={};
        submitCpuMs=0; submitSamples=0;
        unavailable=uneven=0;
        rendered=acceptedReal=acceptedGenerated=gpuSamples=0;
        latencySum=predictionDelaySum=gpuSum=0; reportStart=now;
    }
};
StereoFrameGenerator g_stereoFg;
std::atomic<uint64_t> g_fgEyeSerial[2]{};
