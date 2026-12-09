#include <initializer_list>
#include "../src/common/stereo_sources.h"
#include "../src/common/stereo_cadence.h"
#include <cstdio>
#define CHECK(x) do { if (!(x)) { std::printf("failed at %d\n",__LINE__); return 1; } } while(0)
int main() {
    using namespace stereo_fg;
    for (int selection : {Off,Adaptive,Validate,Fixed,Nvidia}) {
        CHECK(AllowsView(RuntimeMode::Gameplay,selection));
        CHECK(AllowsView(RuntimeMode::Vehicle,selection)==(selection==Off||selection==Nvidia));
        for (auto view : {RuntimeMode::Paused,RuntimeMode::Cutscene,RuntimeMode::Shell,
                          RuntimeMode::Loading,RuntimeMode::Dead,RuntimeMode::Turret,RuntimeMode::Unsupported})
            CHECK(!AllowsView(view,selection));
    }
    ViewHistory views;
    CHECK(!views.changed(RuntimeMode::Gameplay));
    CHECK(views.changed(RuntimeMode::Vehicle));
    CHECK(!views.changed(RuntimeMode::Vehicle));
    CHECK(!views.changed(RuntimeMode::Paused));
    CHECK(!views.changed(RuntimeMode::Vehicle));
    CHECK(!views.changed(RuntimeMode::Loading));
    CHECK(views.changed(RuntimeMode::Gameplay));
    CHECK(!views.changed(RuntimeMode::Gameplay));
    CHECK(Selection(false,false,Nvidia)==Off);
    CHECK(Selection(false,true,Adaptive)==Nvidia);
    CHECK(Selection(true,true,Off)==Off);
    CHECK(Selection(true,false,Nvidia)==Nvidia);
    CHECK(Selection(true,false,Fixed)==Fixed);
    CHECK(Selection(true,true,100)==Off);
    CHECK(MatchingColor(false,0,false) && MatchingColor(true,2,false));
    CHECK(!MatchingColor(true,1,false) && !MatchingColor(false,1,false));
    CHECK(!MatchingColor(true,0,false) && !MatchingColor(true,2,true));
    Sources sources{12,12,12,12,true,true,true};
    CHECK(!CurrentPair(GameTitle::Unknown,sources) && !CurrentPair(GameTitle::None,sources));
    for (GameTitle title:{GameTitle::HaloCE,GameTitle::Halo2,GameTitle::Halo3,GameTitle::Halo3ODST,
                          GameTitle::HaloReach,GameTitle::Halo4}) {
        CHECK(CurrentPair(title,sources));
        auto stale=sources;
        switch (title) {
        case GameTitle::HaloCE: --stale.ceSerial; break;
        case GameTitle::Halo2: stale.halo2Exact=false; break;
        case GameTitle::HaloReach: stale.reachExact=false; break;
        case GameTitle::Halo4: stale.halo4Exact=false; break;
        default: --stale.rightRaster; break;
        }
        CHECK(!CurrentPair(title,stale));
        stale=sources; stale.serial=0;
        CHECK(!CurrentPair(title,stale));
        const bool ce=title==GameTitle::HaloCE;
        CHECK(CurrentGeometry(title,12,12,true,true,false,!ce,ce));
        CHECK(!CurrentGeometry(title,12,11,true,true,false,!ce,ce));
        CHECK(!CurrentGeometry(title,12,12,false,true,false,!ce,ce));
        CHECK(!CurrentGeometry(title,12,12,true,false,false,!ce,ce));
        CHECK(!CurrentGeometry(title,12,12,true,true,false,ce,!ce));
        CHECK(!CurrentGeometry(title,12,12,true,true,true,true,false));
    }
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
