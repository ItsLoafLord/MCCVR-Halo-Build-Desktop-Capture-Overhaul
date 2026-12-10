#include "../src/common/hidden_area_mesh.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../src/common/halo3_live_hud_layout.h"
#include "../src/common/halo3_presentation.h"
#include "../src/common/hud_visibility.h"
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
    using halo3_presentation::ZoomTime;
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
        const float w = float(dims.first), h = float(dims.second);
        for (auto safe : {std::pair<float,float>{.87f,.87f}, {.97f,.97f}, {.43f,.30f}}) {
            for (float zoom : {.5f, 1.f, 1.4f, 3.f}) {
                const auto layout = [&](int group) {
                    return halo3_presentation::RecordingLayout(group,53,91,w,h,safe.first,safe.second,zoom);
                };
                const auto visor = layout(-1);
                for (float edge : {-1.f, 1.f}) {
                    const float x = 53 + w * .5f * (1 + edge * safe.first);
                    const float y = 91 + h * .5f * (1 + edge * safe.second);
                    assert(std::fabs(x*visor.sx+visor.dx - 960*(1+edge*.87f*zoom))<.004f);
                    assert(std::fabs(y*visor.sy+visor.dy - 540*(1+edge*.87f*zoom))<.004f);
                }
                const auto radar = layout(3);
                const float cx = 53 + w * (.5f + (55.f/1280-.5f)*safe.first);
                const float cy = 91 + h * (.5f + (661.f/720-.5f)*safe.second);
                assert(std::fabs((cx*radar.sx+radar.dx)/1920 - .10238f)<.0001f);
                assert(std::fabs((cy*radar.sy+radar.dy)/1080 - .86371f)<.0001f);
                // A circular 58-unit tracker must still have equal pixel radii after reprojection.
                assert(std::fabs(58*w*safe.first/1280*radar.sx - 58*h*safe.second/720*radar.sy)<.002f);
                if (zoom == 1.f) {
                    for (int group=0;group<5;++group) {
                        const auto region = layout(group);
                        assert(region.sx==visor.sx && region.sy==visor.sy && region.dx==visor.dx && region.dy==visor.dy);
                    }
                }
            }
        }
        for (int group=0;group<5;++group) {
            const auto a=halo3_presentation::headsetPivots[group];
            const auto visor=halo3_presentation::HeadsetLayout(group,w,h,1.5f,.1f,0);
            assert(std::fabs(a.x*w*visor.sx+visor.dx-(a.x+.1f)*w)<.001f);
        }
    }
    using halo3_presentation::SupportsRecordingHud;
    static_assert(SupportsRecordingHud(GameTitle::Halo3));
    static_assert(SupportsRecordingHud(GameTitle::Halo3ODST));
    static_assert(!SupportsRecordingHud(GameTitle::HaloReach));
    static_assert(!SupportsRecordingHud(GameTitle::HaloCE));
    static_assert(!SupportsRecordingHud(GameTitle::Halo2));
    static_assert(!SupportsRecordingHud(GameTitle::Halo4));

    // ODST uses its own widescreen HUD canvas. The moved eye HUD should
    // record at the original authored location with unequal safe frames.
    for (const float offset : {-200.f, 0.f, 100.f}) {
        constexpr float w=2912.f, h=2100.f, safeX=.51f, safeY=.29f;
        constexpr float x=1130.f, y=94.f;
        const auto layout=halo3_presentation::RecordingLayout(-1,16,9,w,h,safeX,safeY,1.f,offset);
        const float eyeX=16+w*(.5f+(x/1280-.5f)*safeX);
        const float eyeY=9+h*(.5f+((y+offset)/720-.5f)*safeY);
        assert(std::fabs((eyeX*layout.sx+layout.dx)/1920 - (.5f+(x/1280-.5f)*.87f))<.0001f);
        assert(std::fabs((eyeY*layout.sy+layout.dy)/1080 - (.5f+(y/720-.5f)*.87f))<.0001f);
    }

    // The entire zoom mask, including artwork in an inset native viewport,
    // must line up with the same part of the scene as it does on the headset quad.
    for (auto eye : {std::pair<float,float>{3816,2752}, {2560,1440}, {2048,2048}}) {
        const auto z=halo3_presentation::RecordingZoomFrame(eye.first,eye.second);
        for (float uv : {0.f,.15f,.5f,.85f,1.f}) {
            assert(std::fabs((uv*eye.first*z.sx+z.dx)/1920-uv)<1.e-6f);
            assert(std::fabs((uv*eye.second*z.sy+z.dy)/1080-uv)<1.e-6f);
        }
    }
    // Reclaimer reported a 3816x2752 eye, .5002/.2850 safe frame and
    // a 200-unit downward shift of both the tracker and its contacts.
    for (const unsigned canvasHeight : {720u,580u}) {
        const auto frame = hud_visibility::CaptureFrame::FromRecord(7,canvasHeight,.5002f,.2850f);
        assert(frame.serial==7 && frame.canvasHeight==canvasHeight);
        for (const float zoom : {.5f,1.f,2.f,3.f}) {
            for (const float shift : {200.f,-100.f,0.f}) {
                for (const int group : {-1,1,3}) {
                    const auto layout = [&](float applied) {
                        return halo3_presentation::RecordingLayout(group,0,0,3816,2752,
                            frame.safeX,frame.safeY,zoom,applied,frame.canvasHeight);
                    };
                    const float y = group==3 ? .864f : group==1 ? .10f : .50f;
                    const float eyeY = 2752*(.5f+(y-.5f)*frame.safeY/.87f);
                    const float shiftedEyeY = eyeY+2752*frame.safeY*shift/frame.canvasHeight;
                    const auto base=layout(0), fixed=layout(shift);
                    assert(std::fabs(shiftedEyeY*fixed.sy+fixed.dy-(eyeY*base.sy+base.dy))<.003f);
                    if (zoom==1.f) assert(std::fabs(shiftedEyeY*fixed.sy+fixed.dy-1080*y)<.003f);
                }
            }
        }
    }
    assert(hud_visibility::CaptureFrame::FromRecord(7,720,0,0).safeY==1.f);
    assert(!hud_visibility::CaptureFrame::FromRecord(7,0,1,1).serial);
    assert(!hud_visibility::CaptureFrame::FromRecord(7,720,1,0).serial);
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
