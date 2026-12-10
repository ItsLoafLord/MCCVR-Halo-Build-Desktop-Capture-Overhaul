// Included by d3d11_hook.cpp after the existing draw counters.
namespace stereo_profile
{
struct Settings
{
    DWORD thread{};
    uint32_t generation{};
    int hz{};
    int upscaler{}, quality{}, fg{};
    bool rightFirst{};
    bool operator==(const Settings&) const = default;
};
static Settings settings{};
static double ticksPerMs{};
static uint64_t cpuStart{};

Stamp ReadStamp() noexcept
{
    LARGE_INTEGER time{};
    ULONG64 cycles{};
    if (!QueryPerformanceCounter(&time) || !QueryThreadCycleTime(GetCurrentThread(), &cycles))
        current.bad = true;
    return {static_cast<uint64_t>(time.QuadPart), cycles, g_frameDraws.load(std::memory_order_relaxed)};
}

static uint64_t ThreadTime() noexcept
{
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) return 0;
    const auto value = [](FILETIME t) {
        return (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime;
    };
    return value(user) + value(kernel);
}

static void Boundary(uint32_t draws) noexcept
{
    const auto command = state.load(std::memory_order_acquire);
    if (command == State::Cancel)
    {
        current.phase = Phase::Inactive;
        state.store(State::Idle, std::memory_order_release);
        return;
    }
    if (command != State::Running && command != State::Requested) return;
    const auto compare = reclaimer_draw::state.load(std::memory_order_acquire);
    const auto unavailable = [] {
        current.phase = Phase::Inactive;
        state.store(State::Unavailable, std::memory_order_release);
    };
    if (!g_hostIsProjectReclaimer || TitleAdapter_GetActiveTitle() != GameTitle::Halo3 ||
        g_config.hook_cost_frames > 0 || hook_cost::g_timing.load(std::memory_order_relaxed) ||
        compare == reclaimer_draw::State::Requested || compare == reclaimer_draw::State::Running ||
        compare == reclaimer_draw::State::Cancel)
        return unavailable();

    const Settings now{GetCurrentThreadId(), TitleAdapter_GetGeneration(GameTitle::Halo3),
        static_cast<int>(VR_HeadsetRefreshHz() + 0.5f), g_config.reclaimer_dlss_upscaler, g_config.reclaimer_dlss_mode,
        g_config.reclaimer_frame_generation, g_config.right_eye_first};
    if (command == State::Requested)
    {
        LARGE_INTEGER frequency{};
        if (!QueryPerformanceFrequency(&frequency) || frequency.QuadPart <= 0) return unavailable();
        ticksPerMs = double(frequency.QuadPart) / 1000.0;
        settings = now;
        owner.store(&current, std::memory_order_relaxed);
        run.reset();
        current.phase = Phase::Inactive;
        progress.store(0, std::memory_order_relaxed);
        State expected = State::Requested;
        if (!state.compare_exchange_strong(expected, State::Running)) return;
    }
    if (!(now == settings) || !now.generation || !VR_IsStereoEnabled()) return unavailable();
    // Pause at F1. A map change or a different presentation configuration
    // cannot donate an eye or a sample to this capture.
    const bool eligible = !Menu_IsOpen() && TitleAdapter_GetRuntimeMode() == RuntimeMode::Gameplay &&
                          !VR_IsPausePresentation() && !VR_IsPausePresentationTarget();
    if (current.phase != Phase::Inactive)
    {
        Stamp stop = ReadStamp();
        stop.draws = draws; // exchange already reset the counter
        const auto cpuEnd = ThreadTime();
        if (current.end(stop) && eligible && run.append(current, cpuStart, cpuEnd))
        {
            progress.store(run.count, std::memory_order_relaxed);
            if (run.count == kSamples)
            {
                State expected = State::Running;
                state.compare_exchange_strong(expected, State::Pending);
                return;
            }
        }
        else if (++run.rejected >= kSamples * 2) return unavailable();
    }
    if (!eligible) return;
    cpuStart = ThreadTime();
    current.begin({});
    current.previous = ReadStamp();
    current.previous.draws = 0;
}

void PublishReport() noexcept
{
    // Only the worker formats, sorts or logs. No renderer waits for it.
    if (state.load(std::memory_order_acquire) != State::Pending) return;
    State expected = State::Pending;
    if (!state.compare_exchange_strong(expected, State::Reporting)) return;
    results = Summarize(run, ticksPerMs);
    LOG("Reclaimer stereo CPU: %u on-foot pairs, %u rejected, %d Hz, %s first, "
        "upscaler=%d quality=%d FG=%d. Exclusive phases, elapsed ms and presenting thread Mcycles",
        run.count, run.rejected, settings.hz, settings.rightFirst ? "right" : "left",
        settings.upscaler, settings.quality, settings.fg);
    const auto report = [](const char* where, const char* part, const Summary& row) {
        LOG("Reclaimer stereo CPU [%s/%s] mean %.4f ms p95 %.4f ms, %.4f Mcycles, "
            "%.1f Draw/DrawIndexed, %.1f entries per pair",
            where, part, row.meanMs, row.p95Ms, row.millionCycles, row.draws, row.calls);
    };
    constexpr const char* names[] = {"setup", "prepare", "world", "finish", "HUD", "markers"};
    for (unsigned eye=0; eye<2; ++eye)
    {
        const char* side = eye ? "right" : "left";
        for (unsigned i=0; i<kPerEye; ++i)
            report(side, names[i], run.lanes[eye*kPerEye + i].summarize(ticksPerMs));
        report(side, "total", results.eyes[eye]);
    }
    report("outside", "other", run.lanes[kOutside].summarize(ticksPerMs));
    report("outside", "HUD", run.lanes[kOutside+1].summarize(ticksPerMs));
    report("outside", "markers", run.lanes[kOutside+2].summarize(ticksPerMs));
    report("outside", "total", results.outside);
    report("frame", "total", results.total);
    if (results.cpuAvailable)
        LOG("Reclaimer stereo CPU: presenting thread mean %.3f ms running, %.3f ms off CPU "
            "(coarse estimate including waits and descheduling, excludes worker CPU)", results.cpuMs, results.offCpuMs);
    else
        LOG("Reclaimer stereo CPU: thread time estimate unavailable, use elapsed and cycle counts");
    state.store(State::Complete, std::memory_order_release);
}
} // namespace stereo_profile
