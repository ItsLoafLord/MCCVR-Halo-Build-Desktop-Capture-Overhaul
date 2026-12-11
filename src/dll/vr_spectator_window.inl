// Dedicated, non-blocking 1080p / 2K / 4K 16:9 spectator output window.
// Included only by vr.cpp after vr_desktop_mirror.inl so D3D11 unit fixtures keep zero DXGI/Win32 deps.
namespace
{
constexpr UINT kSpectatorResizeMsg = WM_APP + 101;
constexpr UINT kSpectatorDestroyMsg = WM_APP + 102;
constexpr DWORD kSpectatorStyle = WS_OVERLAPPEDWINDOW;
constexpr DWORD kSpectatorExStyle = WS_EX_APPWINDOW;

struct SpectatorStartState
{
    HANDLE readyEvent = nullptr;
    uint32_t width = 0;
    uint32_t height = 0;
    std::atomic<HWND> hwnd{nullptr};
    std::atomic<int> refs{2};

    ~SpectatorStartState() noexcept
    {
        if (readyEvent)
            CloseHandle(readyEvent);
    }

    void Release() noexcept
    {
        if (refs.fetch_sub(1, std::memory_order_acq_rel) == 1)
            delete this;
    }
};

HANDLE g_spectatorThread = nullptr;
HWND g_spectatorHwnd = nullptr;
IDXGISwapChain1* g_spectatorSwapchain = nullptr;
ID3D11Device* g_spectatorDeviceOwner = nullptr;
uint32_t g_spectatorWidth = 0;
uint32_t g_spectatorHeight = 0;
UINT g_spectatorSwapFlags = 0;
bool g_spectatorAllowTearing = false;
bool g_spectatorPresentedEye = false;
std::atomic<bool> g_spectatorUserClosed{false};
vr_desktop_mirror::RotationSmootherState g_spectatorWindowSmoother{};

ID3D11Device* g_spectatorLastFailDevice = nullptr;
uint32_t g_spectatorLastFailW = 0;
uint32_t g_spectatorLastFailH = 0;
uint64_t g_spectatorLastFailMs = 0;

ID3D11Texture2D* g_spectatorFlatCopy = nullptr;
ID3D11ShaderResourceView* g_spectatorFlatSrv = nullptr;
D3D11_TEXTURE2D_DESC g_spectatorFlatDesc{};
DXGI_FORMAT g_spectatorFlatSrvFormat = DXGI_FORMAT_UNKNOWN;

struct ScopedSpectatorSwapchainCreate
{
    ScopedSpectatorSwapchainCreate() noexcept { D3D_SetCreatingSpectatorSwapchain(true); }
    ~ScopedSpectatorSwapchainCreate() noexcept { D3D_SetCreatingSpectatorSwapchain(false); }
};

#include "spectator_pacer.inl"

// The game retains its original swapchain and Present cadence. The compositor
// can independently update the same HWND from the capture device.
struct MainCaptureLayer {
    Microsoft::WRL::ComPtr<IDCompositionDevice> composition;
    Microsoft::WRL::ComPtr<IDCompositionTarget> target;
    Microsoft::WRL::ComPtr<IDCompositionVisual> visual;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> output;
    SpectatorPacer clock;
    HWND window{};
    ID3D11Device* source{};
    UINT width{}, height{};
    bool visible = false;

    bool Start(HWND hwnd, UINT w, UINT h, int fps, bool blend) noexcept {
        window = hwnd;
        width = w;
        height = h;
        source = g_device;
        if (!clock.Init(w, h, fps, blend)) return false;
        Microsoft::WRL::ComPtr<IDXGIDevice> dx;
        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        Microsoft::WRL::ComPtr<IDXGIFactory2> factory;
        if (FAILED(clock.device.As(&dx)) || FAILED(dx->GetAdapter(&adapter)) ||
            FAILED(adapter->GetParent(IID_PPV_ARGS(factory.GetAddressOf()))) ||
            FAILED(DCompositionCreateDevice(dx.Get(), IID_PPV_ARGS(composition.GetAddressOf()))) ||
            FAILED(composition->CreateTargetForHwnd(hwnd, TRUE, &target)) ||
            FAILED(composition->CreateVisual(&visual))) return false;
        DXGI_SWAP_CHAIN_DESC1 desc{};
        desc.Width = w;
        desc.Height = h;
        desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 3;
        desc.Scaling = DXGI_SCALING_STRETCH;
        desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;
        ScopedSpectatorSwapchainCreate isolated;
        if (FAILED(factory->CreateSwapChainForComposition(clock.device.Get(), &desc, nullptr, &output)) ||
            FAILED(visual->SetContent(output.Get()))) return false;
        clock.chain = output.Get();
        D3D_SetSpectatorSwapchain(clock.chain);
        clock.thread = CreateThread(nullptr, 0, SpectatorPacer::Run, &clock, 0, nullptr);
        return clock.thread != nullptr;
    }

    void Show(bool enabled) noexcept {
        if (enabled == visible) return;
        if (FAILED(target->SetRoot(enabled ? visual.Get() : nullptr)) || FAILED(composition->Commit()))
            clock.failed.store(true);
        else visible = enabled;
    }
};
MainCaptureLayer* g_mainLayer = nullptr;
ULONGLONG g_layerRetryMs = 0;

void ReleaseMainLayer() noexcept {
    if (!g_mainLayer) return;
    g_mainLayer->Show(false);
    delete g_mainLayer; // join the consumer before unregistering its swapchain
    g_mainLayer = nullptr;
    D3D_SetSpectatorSwapchain(nullptr);
}

// Called after xrEndFrame. Keep the device alive across menus but detach the
// visual immediately so the last gameplay frame cannot cover native UI.
void UpdateMainLayer(bool active, long width, long height) noexcept {
    const HWND window = D3D_GameWindow();
    const int rate = g_config.spectator_fps;
    const bool blend = g_config.spectator_blend;
    const bool wanted = rate && g_config.desktop_mirror && !g_config.desktop_mirror_resolution;
    if (g_mainLayer && g_mainLayer->clock.failed.load()) {
        LOG("Main capture clock failed, returning to headset cadence");
        ReleaseMainLayer();
        g_layerRetryMs = GetTickCount64() + 30000;
    }
    if (g_mainLayer && (!wanted || g_mainLayer->source != g_device || g_mainLayer->window != window ||
        g_mainLayer->clock.fps != rate || g_mainLayer->clock.blend != blend ||
        (active && (g_mainLayer->width != UINT(width) || g_mainLayer->height != UINT(height)))))
        ReleaseMainLayer();
    if (!wanted || !window || !active || width <= 0 || height <= 0 || IsIconic(window)) {
        if (g_mainLayer) g_mainLayer->Show(false);
        return;
    }
    if (!g_mainLayer && g_device && GetTickCount64() >= g_layerRetryMs) {
        g_mainLayer = new(std::nothrow) MainCaptureLayer{};
        if (!g_mainLayer || !g_mainLayer->Start(window, UINT(width), UINT(height), rate, blend)) {
            ReleaseMainLayer();
            g_layerRetryMs = GetTickCount64() + 30000;
            LOG("Main capture clock unavailable, returning to headset cadence");
            return;
        }
        LOG("Main capture clock: %d fps, %ldx%ld, independent composition, blend=%d", rate, width, height, int(blend));
    }
    if (g_mainLayer && g_mainLayer->clock.presentedOnce.load(std::memory_order_acquire))
        g_mainLayer->Show(true);
}

LRESULT CALLBACK SpectatorWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
    case WM_GETMINMAXINFO:
    {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        if (mmi)
        {
            if (mmi->ptMaxTrackSize.x < 4200)
                mmi->ptMaxTrackSize.x = 4200;
            if (mmi->ptMaxTrackSize.y < 2400)
                mmi->ptMaxTrackSize.y = 2400;
            if (mmi->ptMaxSize.x < 4200)
                mmi->ptMaxSize.x = 4200;
            if (mmi->ptMaxSize.y < 2400)
                mmi->ptMaxSize.y = 2400;
        }
        return 0;
    }
    case kSpectatorResizeMsg:
    {
        const int targetW = static_cast<int>(wParam);
        const int targetH = static_cast<int>(lParam);
        if (targetW > 0 && targetH > 0)
        {
            RECT rc{0, 0, targetW, targetH};
            if (AdjustWindowRectEx(&rc, kSpectatorStyle, FALSE, kSpectatorExStyle))
            {
                SetWindowPos(hwnd, nullptr, 0, 0, rc.right - rc.left, rc.bottom - rc.top,
                             SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
        }
        return 0;
    }
    case kSpectatorDestroyMsg:
        DestroyWindow(hwnd);
        return 0;
    case WM_CLOSE:
        g_spectatorUserClosed.store(true, std::memory_order_release);
        ShowWindow(hwnd, SW_HIDE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

DWORD WINAPI SpectatorWindowThreadProc(LPVOID param)
{
    auto* start = static_cast<SpectatorStartState*>(param);
    if (!start)
        return 0;

    static constexpr wchar_t kClassName[] = L"HaloMCCVR_SpectatorWindow";
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = &SpectatorWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
    wc.lpszClassName = kClassName;
    RegisterClassExW(&wc);

    RECT rect{0, 0, static_cast<LONG>(start->width), static_cast<LONG>(start->height)};
    AdjustWindowRectEx(&rect, kSpectatorStyle, FALSE, kSpectatorExStyle);
    const int outerW = std::max<int>(64, rect.right - rect.left);
    const int outerH = std::max<int>(64, rect.bottom - rect.top);

    HWND hwnd = CreateWindowExW(
        kSpectatorExStyle, kClassName, L"Halo MCC VR - Spectator View", kSpectatorStyle,
        CW_USEDEFAULT, CW_USEDEFAULT, outerW, outerH,
        nullptr, nullptr, hInst, nullptr);
    if (hwnd)
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);

    start->hwnd.store(hwnd, std::memory_order_release);
    if (start->readyEvent)
        SetEvent(start->readyEvent);
    start->Release();

    if (!hwnd)
        return 0;

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0)
    {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return 0;
}

void ReleaseSpectatorFlatCopy() noexcept
{
    if (g_spectatorFlatSrv)
        g_spectatorFlatSrv->Release();
    g_spectatorFlatSrv = nullptr;
    if (g_spectatorFlatCopy)
        g_spectatorFlatCopy->Release();
    g_spectatorFlatCopy = nullptr;
    g_spectatorFlatDesc = {};
    g_spectatorFlatSrvFormat = DXGI_FORMAT_UNKNOWN;
}

void ReleaseSpectatorWindow() noexcept
{
    delete g_pacer;
    g_pacer=nullptr;
    D3D_SetSpectatorSwapchain(nullptr);
    if (g_spectatorSwapchain)
        g_spectatorSwapchain->Release();
    g_spectatorSwapchain = nullptr;
    g_spectatorDeviceOwner = nullptr;
    g_spectatorWidth = 0;
    g_spectatorHeight = 0;
    g_spectatorSwapFlags = 0;
    g_spectatorAllowTearing = false;
    g_spectatorPresentedEye = false;

    if (g_spectatorHwnd)
        PostMessageW(g_spectatorHwnd, kSpectatorDestroyMsg, 0, 0);
    g_spectatorHwnd = nullptr;

    if (g_spectatorThread)
    {
        WaitForSingleObject(g_spectatorThread, 1500);
        CloseHandle(g_spectatorThread);
        g_spectatorThread = nullptr;
    }

    g_desktopMirrorSpectatorW.store(0, std::memory_order_relaxed);
    g_desktopMirrorSpectatorH.store(0, std::memory_order_relaxed);
    g_spectatorWindowSmoother.Reset();
    ReleaseSpectatorFlatCopy();
}

bool CheckSpectatorAllowTearing(IDXGIFactory2* factory2) noexcept
{
    if (!factory2)
        return false;
    IDXGIFactory5* factory5 = nullptr;
    if (FAILED(factory2->QueryInterface(__uuidof(IDXGIFactory5), reinterpret_cast<void**>(&factory5))) || !factory5)
        return false;
    BOOL allowTearing = FALSE;
    const HRESULT hr = factory5->CheckFeatureSupport(DXGI_FEATURE_PRESENT_ALLOW_TEARING,
                                                     &allowTearing, sizeof(allowTearing));
    factory5->Release();
    return SUCCEEDED(hr) && allowTearing != FALSE;
}

IDXGIFactory2* AcquireDeviceDxgiFactory2(ID3D11Device* device) noexcept
{
    if (!device)
        return nullptr;
    IDXGIDevice* dxgiDevice = nullptr;
    if (FAILED(device->QueryInterface(__uuidof(IDXGIDevice), reinterpret_cast<void**>(&dxgiDevice))) || !dxgiDevice)
        return nullptr;
    IDXGIAdapter* adapter = nullptr;
    const HRESULT adapterHr = dxgiDevice->GetAdapter(&adapter);
    dxgiDevice->Release();
    if (FAILED(adapterHr) || !adapter)
        return nullptr;
    IDXGIFactory2* factory2 = nullptr;
    const HRESULT factoryHr = adapter->GetParent(__uuidof(IDXGIFactory2), reinterpret_cast<void**>(&factory2));
    adapter->Release();
    if (FAILED(factoryHr) || !factory2)
        return nullptr;
    return factory2;
}

bool EnsureSpectatorWindow(uint32_t targetW, uint32_t targetH) noexcept
{
    if (!g_device || !targetW || !targetH)
        return false;

    const int rate=g_config.spectator_fps;
    const bool interpolate=rate && g_config.spectator_blend;
    const bool workerFailed=g_pacer && g_pacer->failed.load();
    if (g_spectatorSwapchain && (workerFailed || g_requestedRate!=rate ||
        g_requestedBlend!=interpolate || (g_pacer && (targetW!=g_spectatorWidth || targetH!=g_spectatorHeight))))
        ReleaseSpectatorWindow();
    if (g_spectatorSwapchain && g_spectatorDeviceOwner != g_device)
        ReleaseSpectatorWindow();

    if (g_spectatorSwapchain && g_spectatorHwnd && !IsWindow(g_spectatorHwnd))
        ReleaseSpectatorWindow();

    if (g_spectatorSwapchain && g_spectatorHwnd)
    {
        if (g_spectatorWidth == targetW && g_spectatorHeight == targetH)
            return true;

        const HRESULT resizeHr = g_spectatorSwapchain->ResizeBuffers(
            0, targetW, targetH, DXGI_FORMAT_UNKNOWN, g_spectatorSwapFlags);
        if (SUCCEEDED(resizeHr))
        {
            g_spectatorWidth = targetW;
            g_spectatorHeight = targetH;
            g_desktopMirrorSpectatorW.store(targetW, std::memory_order_relaxed);
            g_desktopMirrorSpectatorH.store(targetH, std::memory_order_relaxed);
            g_spectatorWindowSmoother.Reset();
            PostMessageW(g_spectatorHwnd, kSpectatorResizeMsg, targetW, targetH);
            LOG("spectator window: resized to %ux%u (16:9, independent of HMD)", targetW, targetH);
            return true;
        }
        LOG("spectator window: ResizeBuffers(%ux%u) failed (hr=0x%08X); recreating swapchain",
            targetW, targetH, static_cast<unsigned>(resizeHr));
        ReleaseSpectatorWindow();
    }

    const uint64_t nowMs = GetTickCount64();
    if (g_spectatorLastFailDevice == g_device &&
        g_spectatorLastFailW == targetW && g_spectatorLastFailH == targetH &&
        nowMs - g_spectatorLastFailMs < 5000)
    {
        return false;
    }

    auto* start = new SpectatorStartState{};
    start->width = targetW;
    start->height = targetH;
    start->readyEvent = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    HANDLE thread = CreateThread(nullptr, 0, &SpectatorWindowThreadProc, start, 0, nullptr);
    if (!thread)
    {
        start->Release();
        start->Release();
        g_spectatorLastFailDevice = g_device;
        g_spectatorLastFailW = targetW;
        g_spectatorLastFailH = targetH;
        g_spectatorLastFailMs = nowMs;
        return false;
    }

    if (start->readyEvent)
        WaitForSingleObject(start->readyEvent, 3000);
    HWND hwnd = start->hwnd.load(std::memory_order_acquire);
    start->Release();

    if (!hwnd)
    {
        WaitForSingleObject(thread, 1500);
        CloseHandle(thread);
        g_spectatorLastFailDevice = g_device;
        g_spectatorLastFailW = targetW;
        g_spectatorLastFailH = targetH;
        g_spectatorLastFailMs = nowMs;
        LOG("spectator window: failed creating %ux%u window; retaining HMD and MCC window unchanged",
            targetW, targetH);
        return false;
    }

    IDXGIFactory2* factory2 = AcquireDeviceDxgiFactory2(g_device);
    if (!factory2)
    {
        PostMessageW(hwnd, kSpectatorDestroyMsg, 0, 0);
        WaitForSingleObject(thread, 1500);
        CloseHandle(thread);
        g_spectatorLastFailDevice = g_device;
        g_spectatorLastFailW = targetW;
        g_spectatorLastFailH = targetH;
        g_spectatorLastFailMs = nowMs;
        return false;
    }

    g_requestedRate=rate;
    g_requestedBlend=interpolate;
    if(rate && !workerFailed) {
        g_pacer=new(std::nothrow) SpectatorPacer{};
        if(g_pacer && !g_pacer->Init(targetW,targetH,rate,interpolate)) {
            delete g_pacer;
            g_pacer=nullptr;
        }
    }
    const bool canTear = CheckSpectatorAllowTearing(factory2);
    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width = targetW;
    desc.Height = targetH;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount = 2;
    desc.Scaling = DXGI_SCALING_STRETCH;
    desc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.AlphaMode = DXGI_ALPHA_MODE_IGNORE;

    struct Attempt { DXGI_SWAP_EFFECT effect; UINT flags; bool tearing; };
    const Attempt attempts[] = {
        {DXGI_SWAP_EFFECT_FLIP_DISCARD, canTear ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : 0u, canTear},
        {DXGI_SWAP_EFFECT_FLIP_DISCARD, 0u, false},
        {DXGI_SWAP_EFFECT_DISCARD, 0u, false},
    };

    IDXGISwapChain1* sc = nullptr;
    UINT chosenFlags = 0;
    bool chosenTearing = false;
    HRESULT lastHr = E_FAIL;
    {
        ScopedSpectatorSwapchainCreate creatingGuard;
        for (const Attempt& attempt : attempts)
        {
            desc.SwapEffect = attempt.effect;
            desc.Flags = attempt.flags;
            lastHr = factory2->CreateSwapChainForHwnd(g_pacer ? g_pacer->device.Get() : g_device, hwnd, &desc, nullptr, nullptr, &sc);
            if (SUCCEEDED(lastHr) && sc)
            {
                chosenFlags = attempt.flags;
                chosenTearing = attempt.tearing;
                break;
            }
            sc = nullptr;
        }
    }
    if (sc)
        factory2->MakeWindowAssociation(hwnd, DXGI_MWA_NO_WINDOW_CHANGES | DXGI_MWA_NO_ALT_ENTER);
    factory2->Release();

    if (!sc)
    {
        delete g_pacer;
        g_pacer=nullptr;
        PostMessageW(hwnd, kSpectatorDestroyMsg, 0, 0);
        WaitForSingleObject(thread, 1500);
        CloseHandle(thread);
        g_spectatorLastFailDevice = g_device;
        g_spectatorLastFailW = targetW;
        g_spectatorLastFailH = targetH;
        g_spectatorLastFailMs = nowMs;
        LOG("spectator window: CreateSwapChainForHwnd(%ux%u) failed (hr=0x%08X); staying on main window",
            targetW, targetH, static_cast<unsigned>(lastHr));
        return false;
    }

    g_spectatorThread = thread;
    g_spectatorHwnd = hwnd;
    g_spectatorSwapchain = sc;
    g_spectatorDeviceOwner = g_device;
    g_spectatorWidth = targetW;
    g_spectatorHeight = targetH;
    g_spectatorSwapFlags = chosenFlags;
    g_spectatorAllowTearing = chosenTearing;
    g_spectatorLastFailDevice = nullptr;
    g_spectatorUserClosed.store(false, std::memory_order_release);
    D3D_SetSpectatorSwapchain(static_cast<IDXGISwapChain*>(sc));
    if(g_pacer) {
        g_pacer->chain=sc;
        g_pacer->flags=chosenTearing ? DXGI_PRESENT_ALLOW_TEARING : 0u;
        g_pacer->thread=CreateThread(nullptr,0,SpectatorPacer::Run,g_pacer,0,nullptr);
        if(!g_pacer->thread) g_pacer->failed.store(true);
        LOG("Spectator clock: %d fps, independent device, blend=%d",rate,int(interpolate));
    } else if(rate) LOG("Spectator clock unavailable, matching headset");
    g_desktopMirrorSpectatorW.store(targetW, std::memory_order_relaxed);
    g_desktopMirrorSpectatorH.store(targetH, std::memory_order_relaxed);
    g_spectatorWindowSmoother.Reset();
    LOG("spectator window: opened %ux%u (16:9, %s, independent of HMD)",
        targetW, targetH, chosenTearing ? "flip+tearing" : "sync0");
    return true;
}

void PollSpectatorWindowLifecycle() noexcept
{
    if (g_mainLayer && (!g_config.desktop_mirror || g_config.desktop_mirror_resolution || !g_config.spectator_fps))
        ReleaseMainLayer();
    if (g_spectatorUserClosed.exchange(false, std::memory_order_acq_rel))
    {
        ReleaseSpectatorWindow();
        g_config.desktop_mirror_resolution = vr_desktop_mirror::kResolutionDefault;
        LOG("spectator window: closed by user; viewer resolution returned to Match MCC window");
        return;
    }
    const auto want = vr_desktop_mirror::ResolveOutputResolution(g_config.desktop_mirror_resolution);
    if (!g_config.desktop_mirror || !want.dedicatedWindow)
    {
        if (g_spectatorSwapchain || g_spectatorHwnd || g_spectatorThread)
            ReleaseSpectatorWindow();
    }
}

bool CaptureMainBackbufferForSpectator(IDXGISwapChain* mainSc, long mainWinW, long mainWinH,
                                       uint32_t& outAspectW, uint32_t& outAspectH) noexcept
{
    outAspectW = outAspectH = 0;
    if (!mainSc || !g_device || !g_context)
        return false;
    ID3D11Texture2D* mainBackbuffer = nullptr;
    if (FAILED(mainSc->GetBuffer(0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&mainBackbuffer))) ||
        !mainBackbuffer)
        return false;

    D3D11_TEXTURE2D_DESC md{};
    mainBackbuffer->GetDesc(&md);
    if (!md.Width || !md.Height || md.Width > 16384 || md.Height > 16384 ||
        md.SampleDesc.Count != 1 || md.SampleDesc.Quality != 0)
    {
        mainBackbuffer->Release();
        return false;
    }

    const DXGI_FORMAT srvFmt = ResolveDesktopMirrorSrvFormat(md.Format, DXGI_FORMAT_UNKNOWN);
    if (srvFmt == DXGI_FORMAT_UNKNOWN)
    {
        mainBackbuffer->Release();
        return false;
    }

    const bool reuse = g_spectatorFlatCopy && g_spectatorFlatSrv &&
        g_spectatorFlatDesc.Width == md.Width &&
        g_spectatorFlatDesc.Height == md.Height &&
        g_spectatorFlatDesc.Format == md.Format &&
        g_spectatorFlatSrvFormat == srvFmt;
    if (!reuse)
    {
        ReleaseSpectatorFlatCopy();
        D3D11_TEXTURE2D_DESC copyDesc{};
        copyDesc.Width = md.Width;
        copyDesc.Height = md.Height;
        copyDesc.MipLevels = 1;
        copyDesc.ArraySize = 1;
        copyDesc.Format = md.Format;
        copyDesc.SampleDesc.Count = 1;
        copyDesc.Usage = D3D11_USAGE_DEFAULT;
        copyDesc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(g_device->CreateTexture2D(&copyDesc, nullptr, &g_spectatorFlatCopy)) || !g_spectatorFlatCopy)
        {
            g_spectatorFlatCopy = nullptr;
            mainBackbuffer->Release();
            return false;
        }
        D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
        srvDesc.Format = srvFmt;
        srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
        srvDesc.Texture2D.MipLevels = 1;
        if (FAILED(g_device->CreateShaderResourceView(g_spectatorFlatCopy, &srvDesc, &g_spectatorFlatSrv)) ||
            !g_spectatorFlatSrv)
        {
            ReleaseSpectatorFlatCopy();
            mainBackbuffer->Release();
            return false;
        }
        g_spectatorFlatDesc = copyDesc;
        g_spectatorFlatSrvFormat = srvFmt;
    }

    g_context->CopyResource(g_spectatorFlatCopy, mainBackbuffer);
    mainBackbuffer->Release();

    if (mainWinW <= 0 || mainWinH <= 0)
    {
        RECT client{};
        if (GetClientRect(D3D_GameWindow(), &client) &&
            client.right > client.left && client.bottom > client.top)
        {
            mainWinW = client.right - client.left;
            mainWinH = client.bottom - client.top;
        }
    }
    outAspectW = (mainWinW > 0 && mainWinH > 0) ? static_cast<uint32_t>(mainWinW) : md.Width;
    outAspectH = (mainWinW > 0 && mainWinH > 0) ? static_cast<uint32_t>(mainWinH) : md.Height;
    return true;
}

bool SpectatorCanReplaceMainMirror(uint32_t width, uint32_t height) noexcept
{
    return g_spectatorPresentedEye && g_spectatorDeviceOwner == g_device &&
        g_spectatorWidth == width && g_spectatorHeight == height &&
        !g_spectatorUserClosed.load(std::memory_order_acquire) &&
        g_spectatorHwnd && IsWindowVisible(g_spectatorHwnd) && !IsIconic(g_spectatorHwnd);
}

void PresentSpectatorWindowFrame(IDXGISwapChain* mainSc, bool tier1Ready,
                                 const vr_desktop_mirror::ShaderConstants& tier1Constants,
                                 long mainWinW, long mainWinH, float contentAspect = 0.0f,
                                 ID3D11ShaderResourceView* reticle = nullptr, ID3D11ShaderResourceView* hud = nullptr,
                                 ID3D11ShaderResourceView* depth = nullptr,
                                 ID3D11ShaderResourceView* secondaryReticle = nullptr) noexcept
{
    g_spectatorPresentedEye = false;
    PollSpectatorWindowLifecycle();
    const auto want = vr_desktop_mirror::ResolveOutputResolution(g_config.desktop_mirror_resolution);
    if (!want.dedicatedWindow) {
        UpdateMainLayer(tier1Ready, mainWinW, mainWinH);
        return;
    }
    if (!g_config.desktop_mirror) return;
    if (!EnsureSpectatorWindow(want.width, want.height))
        return;
    if (!g_spectatorHwnd || !g_spectatorSwapchain || IsIconic(g_spectatorHwnd))
        return;

    ID3D11Texture2D* specBackbuffer = nullptr;
    SpectatorPacer::Slot* slot=nullptr;
    if(g_pacer) {
        slot=g_pacer->TryWrite();
        if(!slot) {
            g_spectatorPresentedEye=tier1Ready;
            return;
        }
        specBackbuffer=slot->source.Get();
        specBackbuffer->AddRef();
    } else if (FAILED(g_spectatorSwapchain->GetBuffer(
            0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(&specBackbuffer))) ||
        !specBackbuffer)
    {
        return;
    }

    D3D11_TEXTURE2D_DESC specDesc{};
    specBackbuffer->GetDesc(&specDesc);
    bool drew = false;
    if (tier1Ready && g_desktopMirrorEyeCopy && g_desktopMirrorEyeSrv)
    {
        vr_desktop_mirror::TargetViewport fit{};
        if (vr_desktop_mirror::ComputeTargetViewport(specDesc.Width, specDesc.Height,
                specDesc.Width, specDesc.Height, false, fit))
        {
            vr_desktop_mirror::ContainViewerContent(contentAspect, fit);
            const D3D11_VIEWPORT vp{fit.left, fit.top, fit.width, fit.height, 0.0f, 1.0f};
            drew = DrawDesktopViewer(
                g_desktopMirrorEyeCopy, g_desktopMirrorEyeSrv, g_desktopMirrorEyeSrvFormat,
                specBackbuffer, specDesc, tier1Constants, &vp, fit.letterboxed, g_desktopMirrorHistorySrv, reticle, hud, depth, 0.f, secondaryReticle);
        }
    }
    else
    {
        uint32_t aspectW = 0, aspectH = 0;
        if (CaptureMainBackbufferForSpectator(mainSc, mainWinW, mainWinH, aspectW, aspectH))
        {
            vr_desktop_mirror::TargetViewport containVp{};
            if (vr_desktop_mirror::ComputeContainViewport(aspectW, aspectH, specDesc.Width, specDesc.Height, containVp))
            {
                const D3D11_VIEWPORT vp{containVp.left, containVp.top, containVp.width, containVp.height, 0.0f, 1.0f};
                const vr_desktop_mirror::ShaderConstants flatConstants{};
                drew = DrawDesktopViewer(
                    g_spectatorFlatCopy, g_spectatorFlatSrv, g_spectatorFlatSrvFormat,
                    specBackbuffer, specDesc, flatConstants, &vp, containVp.letterboxed);
            }
        }
    }
    specBackbuffer->Release();
    if(slot) {
        g_pacer->Publish(*slot,drew);
        g_spectatorPresentedEye=tier1Ready && drew;
        return;
    }

    if (!drew)
        return;

    const UINT presentFlags = g_spectatorAllowTearing ? DXGI_PRESENT_ALLOW_TEARING : 0u;
    const HRESULT hr = g_spectatorSwapchain->Present(0, presentFlags);
    g_spectatorPresentedEye = tier1Ready && hr == S_OK;
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET)
    {
        D3D_NoteDeviceLoss("Present of the spectator window swapchain", hr, g_device);
        ReleaseSpectatorWindow();
    }
}
} // namespace
