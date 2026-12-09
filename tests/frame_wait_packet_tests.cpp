#include "../src/common/frame_pacing_logic.h"
#include <cstdio>

#define CHECK(x) do { if (!(x)) { std::printf("failed at %d\n",__LINE__); return 1; } } while (0)

int main()
{
    uint64_t ms = 0;
    auto clockMs = [&] { return ms; };
    unsigned calls = 0;
    // A ready packet can be claimed before waiting. Its auto-reset wake is
    // still pending when we need the next packet, once per stereo pair.
    for (unsigned i = 0; i < 450; ++i) {
        bool ready = true, pending = true;
        auto wait = [&](uint32_t) {
            ++calls;
            if (pending) {
                pending = false;
                return true;
            }
            ms += 11;
            ready = true;
            return true;
        };
        auto done = [&] { return ready; };
        CHECK(WaitForFramePacketSignal(done,wait,clockMs,1000)==0);
        CHECK(pending && ready);
        ready = false;
        CHECK(WaitForFramePacketSignal(done,wait,clockMs,1000)==1);
        CHECK(ready && !pending && calls==2*(i+1));
    }
    // A second wake, even at the deadline, never renews the timeout.
    calls=0;
    uint32_t budgets[2]{};
    auto unavailable = [] { return false; };
    auto stale = [&](uint32_t left) {
        if (calls>=2) return false;
        budgets[calls++]=left;
        ms += calls==1 ? 7 : 3;
        return true;
    };
    CHECK(WaitForFramePacketSignal(unavailable,stale,clockMs,10)==2);
    CHECK(calls==2 && budgets[0]==10 && budgets[1]==3);
    // A timeout or failed OS wait must return immediately. A failure packet,
    // shutdown or pipeline fault also ends observation without another wait.
    calls=0;
    auto timeout = [&](uint32_t) { ++calls; return false; };
    CHECK(WaitForFramePacketSignal(unavailable,timeout,clockMs,0)==0 && !calls);
    CHECK(WaitForFramePacketSignal(unavailable,timeout,clockMs,1000)==0 && calls==1);
    bool stopped = false;
    auto stop = [&](uint32_t) { ++calls; stopped=true; return true; };
    auto terminal = [&] { return stopped; };
    CHECK(WaitForFramePacketSignal(terminal,stop,clockMs,1000)==0 && calls==2);
    CHECK(WaitForFramePacketSignal(terminal,stop,clockMs,1000)==0 && calls==2);
    std::puts("Frame packet handoff tests passed");
}
