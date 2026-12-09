#include <initializer_list>
#include "../src/common/stereo_cadence.h"
#include <cstdio>
#define CHECK(x) do { if (!(x)) { std::printf("failed at %d\n",__LINE__); return 1; } } while(0)
int main() {
    StereoRateWindow window;
    CHECK(!window.Add(3,0,false));
    for (unsigned i=1;i<=45;++i)
        CHECK(window.Add(3,i*1000/45,true)==(i==45));
    CHECK(window.realFps==45 && window.generatedFps==45);
    CHECK(!window.Add(0,1100,false));
    for (unsigned i=1;i<=90;++i)
        CHECK(window.Add(0,1100+i*1000/90,false)==(i==90));
    CHECK(window.realFps==90 && window.generatedFps==0);
    window={};
    CHECK(!window.Add(0,26000,false));
    CHECK(!window.Add(1,27000,false));
    for (double hz : {72., 90., 120.}) {
        const double p = 1000/hz;
        CHECK(StereoCadence::Adjacent(true,p,p,p));
        CHECK(!StereoCadence::Adjacent(false,p,p,p));
        CHECK(!StereoCadence::Adjacent(true,2*p,p,p));
        CHECK(!StereoCadence::Adjacent(true,p,2*p,p));
        CHECK(!StereoCadence::Adjacent(true,p,0,p));
        CHECK(!StereoCadence::Adjacent(true,p,-p,p));
        StereoCadence forced;
        CHECK(stereo_fg::Mode(-1)==0 && stereo_fg::Mode(5)==0);
        CHECK(stereo_fg::Mode(4)==stereo_fg::Nvidia && stereo_fg::Generates(4));
        CHECK(StereoCadence{}.CaptureMode(stereo_fg::Nvidia,0,11.11));
        CHECK(stereo_fg::Mode(2)==2 && !stereo_fg::Generates(2));
        CHECK(stereo_fg::Generates(3) && stereo_fg::Generates(1));
        CHECK(!forced.CaptureMode(0,p,p) && forced.CaptureMode(2,p,p));
        for (int i=0;i<480;++i)
            CHECK(forced.CaptureMode(3,i%2 ? p : 2*p,p));
        CHECK(forced.samples==0 && forced.remaining==0);
        CHECK(!forced.CaptureMode(1,p,p));
        StereoCadence gate;
        for (int i=0; i<240; ++i) CHECK(!gate.Allow(p*(i%8 ? 1.2 : 3),p));
        for (int i=0; i<23; ++i) CHECK(!gate.Allow(2*p,p));
        CHECK(gate.Allow(2*p,p));
        for (int i=0; i<95; ++i) CHECK(gate.Allow(2*p,p));
        CHECK(!gate.Allow(2*p,p));
        for (int i=0; i<48; ++i) CHECK(!gate.Allow(p,p));
        for (int i=0; i<24; ++i) gate.Allow(2*p,p);
        for (int i=0; i<11; ++i) CHECK(gate.Allow(2.4*p,p));
        CHECK(!gate.Allow(2.4*p,p));
        CHECK(!gate.Allow(150,p));
        CHECK(!gate.Allow(10,0));
    }
}
