// Drive the actual Present sampler and worker report with deterministic clocks.
// No game, headset, driver, Windows timing granularity or sleeping required.
#include "../src/dll/reclaimer_stereo_timing.h"
#include "../src/common/reclaimer_draw.h"
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

using DWORD = uint32_t;
using ULONG64 = uint64_t;
struct LARGE_INTEGER { int64_t QuadPart; };
struct FILETIME { uint32_t dwLowDateTime, dwHighDateTime; };
static uint64_t ticks = 0, cycles = 0, cpu = 100000;
static bool clockOK = true, timeOK = true, menu = false, paused = false;
static bool g_hostIsProjectReclaimer = true;
static DWORD thread = 14;
static uint32_t generation = 1;
static std::atomic<uint32_t> g_frameDraws{};
static GameTitle title = GameTitle::Halo3;
static RuntimeMode mode = RuntimeMode::Gameplay;
static struct
{
    int hook_cost_frames{}, reclaimer_dlss_upscaler{}, reclaimer_dlss_mode{}, reclaimer_frame_generation{};
    bool right_eye_first{};
} g_config;
namespace hook_cost { inline std::atomic<bool> g_timing{false}; }
static bool QueryPerformanceFrequency(LARGE_INTEGER* t) { t->QuadPart = 1000000; return true; }
static int GetCurrentThread() { return 0; }
static DWORD GetCurrentThreadId() { return thread; }
static unsigned clockReads{};
static bool QueryPerformanceCounter(LARGE_INTEGER* t) { ++clockReads; t->QuadPart = ticks; return true; }
static bool QueryThreadCycleTime(int, ULONG64* c) { *c = cycles; return clockOK; }
static bool GetThreadTimes(int, FILETIME*, FILETIME*, FILETIME* k, FILETIME* u)
{
    *k = {};
    *u = {uint32_t(cpu), uint32_t(cpu >> 32)};
    return timeOK;
}
static GameTitle TitleAdapter_GetActiveTitle() { return title; }
static uint32_t TitleAdapter_GetGeneration(GameTitle) { return generation; }
static RuntimeMode TitleAdapter_GetRuntimeMode() { return mode; }
static float VR_HeadsetRefreshHz() { return 80.f; }
static bool VR_IsStereoEnabled() { return true; }
static bool Menu_IsOpen() { return menu; }
static bool VR_IsPausePresentation() { return paused; }
static bool VR_IsPausePresentationTarget() { return false; }
static unsigned logs{}, eyeRows{};
static void Note(const char* line, ...)
{
    ++logs;
    if (std::strstr(line, "[%s/%s]")) ++eyeRows;
}
#define LOG(...) Note(__VA_ARGS__)
#include "../src/dll/reclaimer_stereo_timing.inl"
#undef LOG

namespace
{
using namespace stereo_profile;
void check(bool ok, const char* label)
{
    if (!ok) { std::fprintf(stderr, "FAILED %s\n",label); std::exit(1); }
}
bool near(double x, double y) { return std::fabs(x-y) < .000001; }
void advance(unsigned us, unsigned calls)
{
    ticks += us;
    cycles += us * 2000ull;
    g_frameDraws += calls;
}
void boundary() { Boundary(g_frameDraws.exchange(0)); }
void eye(unsigned index, uint64_t id, bool captured = true)
{
    current.startEye(index, id, ReadStamp());
    advance(100, 0);
    current.stage(Phase::Prepare, ReadStamp());
    advance(400, 10);
    const auto a = Enter(Phase::Hud);
    advance(60, 3);
    const auto b = Enter(Phase::Markers);
    advance(20, 1);
    Leave(b);
    advance(40, 2);
    Leave(a);
    advance(100, 1);
    current.stage(Phase::World, ReadStamp());
    advance(index ? 3000 : 2000, index ? 200 : 100);
    current.stage(Phase::Finish, ReadStamp());
    advance(280, 2);
    current.endEye(captured, ReadStamp());
}

void runGood(bool rightFirst)
{
    menu = true;
    g_config.right_eye_first = rightFirst;
    state = State::Requested;
    boundary();
    check(state == State::Running && !progress && current.phase == Phase::Inactive,"wait for F1 close");
    menu = false;
    boundary();
    std::thread other([] {
        check(Enter(Phase::Markers)==Phase::Inactive,"other threads stay inactive");
    });
    other.join();
    for (unsigned i=0; i<kSamples; ++i)
    {
        const auto outer = Enter(Phase::Markers);
        advance(500, 2);
        Leave(outer);
        advance(2500, 12);
        eye(rightFirst ? 1 : 0, i+1);
        eye(rightFirst ? 0 : 1, i+1);
        advance(2500, 4);
        cpu += 90000;
        boundary();
    }
    check(state==State::Pending && progress == kSamples,"publish complete run only");
    check(current.phase==Phase::Inactive,"stop immediately");
    const auto logCount = logs;
    eyeRows=0;
    PublishReport();
    PublishReport();
    check(state==State::Complete && logs==logCount+21 && eyeRows==19,"report once");
    check(near(results.eyes[0].meanMs,3) && near(results.eyes[1].meanMs,4),"eye identity");
    check(near(results.outside.meanMs,5.5) && near(results.total.meanMs,12.5),"outside and pair accounting");
    check(near(results.total.millionCycles,25) && near(results.eyes[1].p95Ms,4),"cycles and tail");
    check(near(results.total.draws,119 + 219 + 18) && near(results.outside.draws,18),"counter reset at Present");
    check(near(run.lanes[Lane(0,Phase::Prepare)].sum.ticks,500*kSamples),"exclude nested calls");
    check(run.lanes[Lane(1,Phase::Hud)].sum.draws == 5*kSamples,"nested marker excluded from widget");
    check(run.lanes[Lane(0,Phase::Markers)].sum.calls==kSamples,"one marker per eye");
    check(run.lanes[kOutside+2].sum.ticks==500*kSamples,"out-of-eye marker separate");
    check(results.cpuAvailable==timeOK,"coarse CPU clock optional");
    if (timeOK)
        check(near(results.cpuMs,9) && near(results.offCpuMs,3.5),"thread running and off CPU");
}
}

int main()
{
    using namespace stereo_profile;
    boundary();
    Leave(Enter(Phase::Hud));
    check(!clockReads && !Busy(state.load()),"inactive is clock-free");
    runGood(false);
    timeOK=false;
    runGood(true);
    timeOK=true;
    Series tail{};
    for (unsigned i=0; i<kSamples; ++i) tail.add(i,{kSamples-i,0,0,1});
    check(near(tail.summarize(1).p95Ms,342),"nearest-rank p95");
    state=State::Requested; boundary();
    eye(0,1); boundary();
    eye(0,2); eye(1,2,false); boundary();
    eye(1,3); eye(0,4); boundary();
    eye(1,4); eye(1,4); boundary();
    eye(0,0); eye(1,0); boundary();
    eye(0,5); eye(1,5); eye(0,5); boundary();
    current.startEye(2,6,ReadStamp()); boundary();
    current.startEye(0,6,ReadStamp()); current.stage(Phase::World,ReadStamp()); boundary();
    clockOK=false; eye(0,7); eye(1,7); boundary();
    clockOK=true; boundary();
    eye(0,8); eye(1,8); paused=true; boundary();
    paused=false; boundary();
    check(!progress,"partial, failed, stale, repeated, invalid and paused pairs discarded");
    eye(0,9); eye(1,9); boundary();
    eye(0,9); eye(1,9); boundary();
    check(progress==1,"same prepared serial counted once");
    mode=RuntimeMode::Vehicle; boundary();
    check(current.phase==Phase::Inactive,"vehicle excluded");
    mode=RuntimeMode::Gameplay;
    state=State::Cancel; boundary();
    check(state==State::Idle && current.phase==Phase::Inactive,"cancel");
    state=State::Requested; boundary(); ++generation; boundary();
    check(state==State::Unavailable,"map generation cannot mix");
    state=State::Requested; boundary(); ++thread; boundary();
    check(state==State::Unavailable,"thread migration");
    state=State::Requested; boundary(); ++g_config.reclaimer_dlss_mode; boundary();
    check(state==State::Unavailable,"mode change");
    reclaimer_draw::state = reclaimer_draw::State::Running;
    state=State::Requested; boundary();
    check(state==State::Unavailable,"comparison excluded");
    reclaimer_draw::state = reclaimer_draw::State::Idle;
    g_config.hook_cost_frames=8; state=State::Requested; boundary();
    check(state==State::Unavailable,"continuous profiling excluded");
    g_config.hook_cost_frames=0; g_hostIsProjectReclaimer=false; state=State::Requested; boundary();
    check(state==State::Unavailable,"MCC excluded");
    g_hostIsProjectReclaimer=true; title=GameTitle::Halo3ODST; state=State::Requested; boundary();
    check(state==State::Unavailable,"other title excluded");
    std::puts("Reclaimer stereo CPU profile tests passed");
}
