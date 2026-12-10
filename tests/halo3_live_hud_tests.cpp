#include "../src/common/hidden_area_mesh.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../src/common/halo3_live_hud_layout.h"
#include "../src/common/halo3_presentation.h"
#include <cassert>
#include <limits>
int main() {
    struct Point { float x, y; };
    const Point corner[]{{0.7f, 0.7f}, {1, 0.7f}, {1, 1}};
    const uint32_t triangle[]{0, 1, 2};
    const auto area = [&](const Point (&points)[3]) {
        return hidden_area_mesh::HiddenFractionBound({-1,1,-1,1}, std::span<const Point>(points), triangle);
    };
    assert(std::abs(area(corner)-.01125)<1e-6);
    const Point flat[]{{0,0},{0,0},{0,0}}, outside[]{{2,2},{3,2},{3,3}};
    const Point clipped[]{{0,0},{2,0},{0,2}};
    assert(area(flat)==0 && area(outside)==0 && area(clipped)==.25);
    const float safe = hidden_area_mesh::CenteredSafeHalfHeight(
        {-1, 1, -1, 1}, 1, std::span<const Point>(corner), triangle);
    assert(safe > 0.68f && safe < 0.7f);
    const uint32_t invalid[]{0, 1, 3};
    assert(!hidden_area_mesh::Valid(std::span<const Point>(corner), invalid));

    using halo3_presentation::CaptureScale;
    using halo3_presentation::Group;
    using halo3_presentation::Layout;
    using halo3_presentation::ZoomTime;
    using halo3_presentation::anchors;
    const float regionSizes[]{100, 125, 100, 100, 200};
    assert(std::fabs(CaptureScale(-1, false, 200, regionSizes, 100) - 2.0f) < .001f);
    assert(std::fabs(CaptureScale(-1, true, 300, regionSizes, 75) - .75f) < .001f);
    assert(std::fabs(CaptureScale(1, false, 200, regionSizes, 75) - 2.5f) < .001f);
    assert(CaptureScale(4, false, 200, regionSizes, 75) == 3.0f);
    assert(Group(10)==4 && Group(11)==4 && Group(29)==4 && Group(30)==4);
    for (int anchor : {22,39,40,15,17,18,19,20,21,25,26,27,28,37}) {
        assert(halo3_presentation::HeadsetGroup(anchor)>=5);
        assert(Group(anchor)==-1);
    }
    int assigned[3][4]{{101},{202},{303}};
    assert(halo3_presentation::HostRegion(42,720,92,assigned)==10);
    assert(halo3_presentation::HostRegion(42,944,968,assigned)==-1);
    assert(halo3_presentation::HostRegion(101,720,92,assigned)==5);
    assert(halo3_presentation::HostRegion(303,720,92,assigned)==11);
    assert(halo3_presentation::HeadsetGroup(22)==5);
    assert(Group(22)==-1 && Group(13)==-1 && Group(-1)==-1);
    assert(ZoomTime(1,25,100)==0 && ZoomTime(4,25,100)>ZoomTime(2,25,100));
    assert(std::fabs(ZoomTime(32,25,80)-.08f)<1e-6f);
    for (auto dims : {std::pair<int,int>{3816,2752}, {2544,1836}}) {
        const auto fit = halo3_presentation::RecordingVisor(53, 91, float(dims.first), float(dims.second), 1);
        assert(std::fabs(53 * fit.sx + fit.dx) < .001f && std::fabs(91 * fit.sy + fit.dy) < .001f);
        assert(std::fabs((53 + dims.first) * fit.sx + fit.dx - 1920) < .001f);
        assert(std::fabs((91 + dims.second) * fit.sy + fit.dy - 1080) < .001f);
        for (const float zoom : {.5f, 1.f, 2.f, 3.f}) {
            for (auto safe : {std::pair<float,float>{.87f,.87f}, {.43f,.30f}}) {
                const auto t = halo3_presentation::RecordingVisor(53, 91, float(dims.first),
                    float(dims.second), zoom, safe.first, safe.second);
                for (const float edge : {-1.f, 1.f}) {
                    const float x = 53 + dims.first * .5f * (1 + edge * safe.first);
                    const float y = 91 + dims.second * .5f * (1 + edge * safe.second);
                    assert(std::fabs(x*t.sx+t.dx - 960*(1+edge*zoom))<.004f);
                    assert(std::fabs(y*t.sy+t.dy - 540*(1+edge*zoom))<.004f);
                }
            }
        }
        for (int i=0;i<5;++i) {
            const auto anchor=anchors[i];
            auto canvas=Layout(i,float(dims.first),float(dims.second),true,1,0,0);
            assert(canvas.sx==canvas.sy);
            assert(std::fabs(anchor.x*dims.first*canvas.sx+canvas.dx-anchor.screenX*1920)<.001f);
            assert(std::fabs(anchor.y*dims.second*canvas.sy+canvas.dy-anchor.screenY*1080)<.001f);
            const auto larger = Layout(i, float(dims.first), float(dims.second), true, 1.4f, 0, 0);
            assert(std::fabs(larger.sx / canvas.sx - 1.4f) < .001f);
            assert(larger.sx == larger.sy);
            assert(std::fabs(anchor.x * dims.first * larger.sx + larger.dx - anchor.screenX * 1920) < .001f);
            assert(std::fabs(anchor.y * dims.second * larger.sy + larger.dy - anchor.screenY * 1080) < .001f);
            auto visor=Layout(i,float(dims.first),float(dims.second),false,1.5f,.1f,0);
            assert(std::fabs(anchor.x*dims.first*visor.sx+visor.dx-(anchor.x+.1f)*dims.first)<.001f);
        }
    }
    using namespace halo3_live_hud;
    Record r{};r.flags=1;r.fov=.034906585f;r.aspect=1.2f;r.depth=-.95f;r.width=1280;r.height=720;
    r.fields[0]=55;r.fields[1]=661;r.fields[2]=58;r.fields[3]=4;
    const Record authored=r;Record out{};
    assert(Transform(r,.6f,.7f,.8f,out));
    assert(out.fields[4]==.6f&&out.fields[5]==.7f&&std::fabs(out.depth+1.13f)<1e-5f);
    assert(std::memcmp(&r,&authored,sizeof(r))==0);
    Record twice{};assert(Transform(r,.6f,.7f,.8f,twice));assert(std::memcmp(&out,&twice,sizeof(out))==0);
    assert(Transform(r,.87f,.87f,.5f,out));assert(std::fabs(out.depth-r.depth)<1e-5f);
    // Every byte except the three intended fields is preserved.
    auto expected=r;expected.depth=out.depth;expected.fields[4]=.87f;expected.fields[5]=.87f;
    assert(std::memcmp(&expected,&out,sizeof(out))==0);
    r.fields[4]=r.fields[5]=.87f;assert(!Transform(r,.6f,.7f,.8f,out)); // accepted stock path
    r.width=1600;r.height=580;r.fields[1]=520;assert(Transform(r,.6f,.7f,.8f,out));
    r.width=960;assert(Transform(r,.6f,.7f,.8f,out));
    r.width=0;assert(!Transform(r,.6f,.7f,.8f,out));r.width=960;
    r.depth=std::numeric_limits<float>::quiet_NaN();assert(!Transform(r,.6f,.7f,.8f,out));r.depth=-.95f;
    assert(!Transform(r,.6f,.7f,2,out));r.fields[10]=std::numeric_limits<float>::infinity();
    assert(!Transform(r,.6f,.7f,.8f,out));
}
