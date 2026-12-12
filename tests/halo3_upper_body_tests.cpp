#include "../src/common/halo3_upper_body.h"
#include <cstdio>
#include <limits>
#include <initializer_list>

using namespace h3_upper;
static int failures=0;
static void Check(bool ok,const char* what) {
    if(!ok) { std::printf("FAIL: %s\n",what); ++failures; }
}
static float Dist(V a,V b) {
    const float x=a.x-b.x,y=a.y-b.y,z=a.z-b.z;
    return std::sqrt(x*x+y*y+z*z);
}
int main() {
    BodyInput input{{10,20.25f,3},{10,19.75f,3},{10,20,3.25f},{1,0,0},{},1,0};
    auto level=mccvr_h3_body(input);
    Check(level.valid && level.cosine==1 && level.sine==0,"straight native torso");
    input.forward={0,1,0};
    const auto turn=mccvr_h3_body(input);
    Check(turn.valid && turn.sine>0.4f && turn.sine<0.43f,"bounded counter-twist");
    float bone[]{1,0,0,10, 0,1,0,20.25f, 0,0,1,3};
    Check(RotatePalette(bone,turn) && Dist({bone[3],bone[7],bone[11]},turn.left)<1e-5f &&
          bone[0]==turn.cosine && bone[4]==turn.sine,"chest and left shoulder rotate together");
    input.forward={-1,0,0};
    const auto reversed=mccvr_h3_body(input);
    Check(reversed.valid && reversed.sine==0,"extreme turn keeps live rig and eye fit");
    input.forward={1,.4f,0};input.lastForward={1,0,0};input.dt=.014f;
    const auto smooth=mccvr_h3_body(input);
    Check(smooth.valid && smooth.sine>0 && smooth.sine<.2f,"continuous heading smoothing");
    input.dt=.1f;
    Check(mccvr_h3_body(input).sine>.3f,"stale history ignored");
    input.eye.z=100;
    Check(!mccvr_h3_body(input).valid,"remote pose refused");
    input.eye.z=3.25f;input.right=input.left;
    Check(!mccvr_h3_body(input).valid,"degenerate joints refused");
    input.right={10,19.75f,3};input.forward.x=std::numeric_limits<float>::quiet_NaN();
    Check(!mccvr_h3_body(input).valid,"nonfinite heading refused");
    for(float side : {1.f,-1.f}) {
        ArmInput a{{0,.25f*side,0},{.5f,.25f*side,0},{1,0,0},{},side,.35f,.35f,1,0};
        const auto r=mccvr_h3_arm(a);
        Check(r.valid && r.elbow.y*side>.25f && r.elbow.z<0,"mirrored outward elbow");
        Check(std::fabs(Dist(r.elbow,r.shoulder)-.35f)<1e-5f &&
              std::fabs(Dist(r.elbow,a.wrist)-.35f)<1e-5f,"segment lengths");
        a.lastBend=r.bend;a.dt=.014f;
        a.wrist.x=.9f;
        const auto extended=mccvr_h3_arm(a);
        Check(extended.valid && extended.shoulder.x>.009f && extended.shoulder.x<.011f &&
              extended.elbow.x>extended.shoulder.x && extended.elbow.x<a.wrist.x,"bounded shoulder reach");
        // Cross the pole direction at headset cadence without changing the target.
        V prev=r.elbow;
        for(int n=0;n<=100;++n) {
            a.wrist={.5f-.0065f*n,.25f*side+.36f*side,-.4f};
            const auto one=mccvr_h3_arm(a),two=mccvr_h3_arm(a);
            Check(one.valid && two.valid && Dist(one.elbow,two.elbow)==0,"same sample in both eyes");
            if(n) Check(Dist(prev,one.elbow)<.08f,"continuous bend through pole");
            prev=one.elbow;a.lastBend=one.bend;
        }
        a.wrist=a.anchor;
        Check(!mccvr_h3_arm(a).valid,"coincident wrist returns to C++");
        a.wrist.x=std::numeric_limits<float>::infinity();
        Check(!mccvr_h3_arm(a).valid,"invalid wrist refused");
    }
    EyeFit fit{};
    const V base{0,0,0},marker{.06f,0,.05f},heading{1,0,0};
    V delta{};
    for(int n=0;n<90;++n) {
        const auto prev=delta;
        delta=fit.Step(base,marker,true,heading,1,.014f);
        Check(std::fabs(delta.x-prev.x)<=.00169f,"limited calibration speed");
    }
    Check(delta.x>.08f && delta.x<=.1f && delta.z>.04f && delta.y==0,"bounded head fit");
    Check(!Dist(delta,fit.Step(base,{-.1f,0,-.2f},true,heading,1,.014f)),"walking cannot drive camera");
    Check(!Dist(delta,fit.Step(base,{},false,heading,1,.014f)),"missing marker holds fit");
    Check(!Dist(base,fit.Step(base,marker,true,heading,1,0)),"discontinuity resets calibration");
    Check(!Dist(base,fit.Step(base,{4,2,7},true,heading,1,.014f)),"reject distant marker");
    HeadFollow follow{};
    FollowOptions opt{};
    EyeFit old{};
    for(int i=0;i<100;++i) {
        delta=follow.Step(base,marker,true,heading,1,.014f,opt);
        Check(Dist(delta,old.Step(base,marker,true,heading,1,.014f))==0,"off preserves fixed fit");
    }
    const auto fixed=delta;
    opt.enabled=true;
    const V moved{.15f,.03f,-.08f};
    for(int i=0;i<200;++i) {
        auto prev=delta;
        delta=follow.Step(base,moved,true,heading,1,.014f,opt);
        Check(std::fabs(delta.x-prev.x)<=.00337f && std::fabs(delta.z-prev.z)<=.00337f,
              "live adjustment rate bounded");
    }
    Check(delta.x>.15f && delta.y>.029f && std::fabs(delta.z-fixed.z+.012f)<.0001f,
          "live marker follows after calibration with reduced vertical travel");
    Check(!Dist(delta,follow.Step(base,{},false,heading,1,.014f,opt)) &&
          !Dist(delta,follow.Step(base,{0,0,9},true,heading,1,.014f,opt)),"invalid samples hold position");
    opt.bob=0;
    opt.smoothing=0;
    for(int i=0;i<50;++i) delta=follow.Step(base,moved,true,heading,1,.014f,opt);
    Check(std::fabs(delta.x-(fixed.x+.06f))<.0001f && std::fabs(delta.z-fixed.z)<.0001f,
          "zero bob keeps vertical calibration independent of manual trim");
    opt.enabled=false;
    for(int i=0;i<60;++i) delta=follow.Step(base,moved,true,heading,1,.014f,opt);
    Check(!follow.live && !Dist(delta,fixed),"switch off smoothly restores fixed calibration");
    opt.enabled=true;
    Check(!Dist(base,follow.Step(base,moved,true,heading,1,0,opt)) && !follow.live,
          "new owner clears all camera history");
    for(float scale : {.33f,1.f,2.f}) {
        ViewTrim trim{};
        Check(!Dist(trim.Base(marker,false,0),marker),"normal mode keeps marker correction");
        for(int frame=0;frame<30;++frame) trim.Base(marker,true,.014f);
        Check(!Dist(trim.Base({.15f,.12f,.02f},true,.014f),{}),"decoupled ignores animated motion");
        Check(!Dist(trim.Base(marker,true,0),{}),"tracking reset starts decoupled immediately");
        const V up{0,0,1};
        auto levelTrim=trim.Step(heading,up,scale,0,5,-3,6);
        Check(Dist(levelTrim,{.05f*scale,0,-.03f*scale})<1e-6f,"level manual trim in metres");
        float previous=0;
        for(int degree=0;degree<=90;++degree) {
            const float angle=degree*.0174532925f;
            const V view{std::cos(angle),0,-std::sin(angle)};
            const V travel=trim.Step(view,up,scale,.014f,0,0,6);
            Check(travel.x>=previous && travel.x-previous<.003f*scale && travel.z==0,
                  "downward ramp continuous and horizontal");
            previous=travel.x;
        }
        Check(std::fabs(previous/scale-.06f)<1e-6f,"look-down reaches configured limit");
        Check(Dist(trim.Step({-.001f,.003f,-1},heading,scale,.014f,0,0,6),
                   {.06f*scale,0,0})<1e-6f,"near vertical yaw noise cannot swing offset");
        Check(trim.Step({-1,0,0},up,scale,.014f,5,0,0).x>0.f,"no backward snap crossing vertical");
        Check(Dist(trim.Step({0,0,-1},{0,1,0},scale,0,0,0,6),{0,.06f*scale,0})<1e-6f,
              "fresh downward view uses visor up instead of stale heading");
        Check(!Dist(trim.Step({0,0,-1},heading,scale,.014f,0,0,0),{}),"zero disables pitch travel");
        Body b{{0,.25f*scale,0},{0,-.25f*scale,0},heading,{},1,0,1};
        const auto rest=b;
        for(bool rigid : {false,true}) {
            auto untrimmed=b,trimmed=b;
            V eye{.12f*scale,0,.23f*scale};
            const auto before=FitTorso(untrimmed,eye,{},scale,.035f,-1,false,false,rigid);
            const auto after=FitTorso(trimmed,eye,{},scale,.035f,-1,false,false,rigid,levelTrim);
            Check(!Dist(after.eyeDelta,levelTrim) && !Dist(trimmed.left,untrimmed.left) &&
                  std::fabs(after.frontClearance-before.frontClearance-.05f)<1e-6f &&
                  std::fabs(after.clearance-before.clearance+.03f)<1e-6f,
                  "torso does not cancel trim and safety uses the final eye");
            auto high=b;
            const auto beyond=FitTorso(high,eye,{.16f*scale,0,0},scale,.035f,0,false,false,rigid,levelTrim);
            Check(std::fabs(beyond.eyeDelta.x/scale-.21f)<1e-6f,"manual trim works past animation limit");
        }
        auto a=FitTorso(b,{.15f*scale,.08f*scale,.20f*scale},{},scale,.036f,0,false);
        Check(a.active && !a.hide && a.clearance>.16f,"normal lean leaves both eyes clear");
        const V waist{0,0,-.5f*scale};
        Check(Dist(waist,a.Bend(waist))<1e-6f,"waist fixed");
        float p[]{1,0,0,0,0,1,0,rest.left.y,0,0,1,0};
        Check(a.Apply(p) && Dist(b.left,{p[3],p[7],p[11]})<1e-6f,"socket and skin coincide");
        Check(Dist(b.left,b.right)>.49f*scale,"shoulder width preserved");
        auto looking=rest;
        auto downFit=[&](float along,bool previous,float radius=.035f) {
            looking=rest;
            return FitTorso(looking,{along*scale,0,.23f*scale},{},scale,radius,-1.f,previous);
        };
        const auto down=downFit(.12f,false);
        Check(!down.hide && down.frontClearance>.20f && down.shift.x<-.15f*scale &&
              Dist(down.eyeDelta,{})==0,"look down retracts armor without moving eyes");
        Check(Dist(down.Bend(rest.left),looking.left)<1e-6f,"shoulder stays on retracted armor");
        const auto inside=downFit(-.03f,false);
        Check(inside.clearance>.19f && inside.frontBlocked && inside.hide,"height alone misses inside view");
        Check(!downFit(0,false).hide && downFit(0,true).hide && !downFit(.03f,true).hide,
              "front guard has a stable recovery margin");
        Check(downFit(0,false,.05f).hide,"either eye can require more clearance");
        auto adapt=[&](float along,bool previous) {
            looking=rest;
            return FitTorso(looking,{along*scale,0,.23f*scale},{},scale,.035f,-1.f,previous,true);
        };
        const auto eased=adapt(-.03f,false);
        Check(!eased.hide && eased.shift.x<inside.shift.x && eased.shift.z<inside.shift.z &&
              !Dist(eased.eyeDelta,{}) && Dist(looking.left,eased.Bend(rest.left))<1e-6f,
              "adaptive collar clears the old cutoff without moving eyes or detaching arms");
        Check(adapt(-.15f,false).hide && !adapt(-.10f,false).hide && adapt(-.10f,true).hide &&
              !adapt(-.08f,true).hide,"retain emergency cutoff and recovery band");
        auto crouch=rest;
        const auto blocked=FitTorso(crouch,{0,0,-.1f*scale},{},scale,.04f,0,false);
        Check(blocked.hide && blocked.shift.z>=-.201f*scale,"deep crouch hides both eyes together");
        auto shallow=rest;
        const auto safe=FitTorso(shallow,{0,0,.06f*scale},{},scale,.04f,0,false);
        Check(!safe.hide && safe.shift.z<-.14f*scale,"collar retracts before cutoff");
    }
    SuitHeading facing{};
    const V north{0,1,0};
    Check(!Dist(facing.Step({0,0,-1},heading,0),heading),"vertical startup uses existing heading");
    Check(!Dist(facing.Step({.99f,.1f,0},north,.014f),heading),"small glance does not turn torso");
    for(int i=0;i<100;++i) facing.Step(north,heading,.014f);
    const V held=facing.last;
    Check(held.y>.98f && !Dist(facing.Step({-.01f,.02f,-1},heading,.014f),held),
          "looking down holds stable torso yaw despite game heading");
    Check(!Dist(facing.Step(heading,north,0),heading),"new owner resets yaw");
    for(float scale : {.33f,1.f,2.f}) for(bool adaptive : {false,true}) {
        const V pivot{3,5,7},root{3,5,7-.5f*scale};
        BodyInput i{{3-.24f*scale,5,7+.04f*scale},{3+.24f*scale,5,7-.04f*scale},
                    {3+.12f*scale,5,7+.23f*scale},north,{},scale,.014f};
        Body b{i.left,i.right,north,pivot,1,0,1};
        SuitPose suit{};
        const V shift{.02f*scale,0,-.01f*scale};
        Check(suit.Build(b,i,shift,heading,&root) && suit.active,"accept tilted rig");
        Check(std::fabs(b.left.z-b.right.z)<1e-5f && b.left.y>b.right.y &&
              std::fabs(Dist(b.left,b.right)-Dist(i.left,i.right))<1e-5f,"level sockets retain separation");
        const auto aligned=FitTorso(b,i.eye,shift,scale,.036f,-1.f,false,adaptive,suit.active);
        Check(!aligned.hide && !Dist(aligned.eyeDelta,shift) && !Dist(b.forward,heading),
              "upright works with either clearance mode without camera feedback");
        float skin[]{1,0,0,i.left.x,0,1,0,i.left.y,0,0,1,i.left.z};
        Check(suit.Apply(skin) && aligned.Apply(skin) &&
              Dist(b.left,{skin[3],skin[7],skin[11]})<1e-5f &&
              std::fabs(Dist({skin[0],skin[4],skin[8]},{} )-1.f)<1e-5f,
              "upright skin and socket stay together without shear");
        Check(suit.Build(b,i,{},north,nullptr),"missing root permits shoulder leveling");
        i.left=i.right;
        Check(!suit.Build(b,i,{},heading,nullptr) && !suit.active,"degenerate rig leaves upright mode");
    }
    History h{4,5,6,7,8,10000000,{},{},{}};
    Check(h.Interval(4,5,6,8,8,24000000)>0,"consecutive frame");
    Check(!h.Interval(9,5,6,8,8,24000000) && !h.Interval(4,7,6,8,8,24000000) &&
          !h.Interval(4,5,3,8,8,24000000) && !h.Interval(4,5,6,9,8,24000000) &&
          !h.Interval(4,5,6,8,9,24000000) && !h.Interval(4,5,6,8,8,94000000),"history reset");
    std::printf("Rust H3 upper body: %d failures\n",failures);
    return failures ? 1 : 0;
}
