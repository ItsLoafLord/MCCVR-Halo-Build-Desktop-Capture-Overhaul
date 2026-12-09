#include <initializer_list>
#include "../src/common/stereo_cadence.h"
#include <cstdio>
#define CHECK(x) do { if (!(x)) { std::printf("failed at %d\n",__LINE__); return 1; } } while(0)
int main() {
    for (double hz : {72., 90., 120.}) {
        const double p = 1000/hz;
        CHECK(StereoCadence::Adjacent(true,p,p,p));
        CHECK(!StereoCadence::Adjacent(false,p,p,p));
        CHECK(!StereoCadence::Adjacent(true,2*p,p,p));
        CHECK(!StereoCadence::Adjacent(true,p,2*p,p));
        CHECK(!StereoCadence::Adjacent(true,p,0,p));
        CHECK(!StereoCadence::Adjacent(true,p,-p,p));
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
