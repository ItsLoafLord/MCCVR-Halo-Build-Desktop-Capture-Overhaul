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
    Check(SelectMotion(false,2)==CameraMotion::Linked && SelectMotion(true,0)==CameraMotion::NativeXYZ &&
          SelectMotion(true,1)==CameraMotion::NativeZ && SelectMotion(true,2)==CameraMotion::Build102,
          "independent movement selection leaves the linked camera alone");
    for(float scale : {.33f,1.f,2.f}) {
        const V trim{.1f*scale,.03f*scale,.06f*scale};
        for(float z : {1.7f,1.45f,2.15f,1.77f}) {
            const V tracked{.13f*scale,-.04f*scale,z*scale};
            const V offset{.06f*scale,-.03f*scale,1.f};
            const auto native=EyePoint(tracked,EyeCorrection(CameraMotion::NativeXYZ,offset,.15f*scale),trim);
            const auto height=EyePoint(tracked,EyeCorrection(CameraMotion::NativeZ,offset,.15f*scale),trim);
            const auto legacy=EyePoint(tracked,EyeCorrection(CameraMotion::Build102,offset,.15f*scale),trim);
            Check(!Dist(native,EyePoint(tracked,{},trim)),"native movement applies trim exactly once");
            Check(height.z==native.z && height.x==legacy.x && height.y==legacy.y,
                  "native height keeps jump and crouch while matching Build 102 XY");
            Check(std::fabs(legacy.z-native.z-.15f*scale)<1e-5f,"Build 102 still applies elevation");
        }
    }
    const V walk{1.7f,-1.3f,-.31f}, filteredFloor{1,2,3};
    Check(Dist(CarryLean(walk,true),{0,0,-.31f})==0,"carry lock retains crouch beyond a metre");
    Check(Dist(CarryLean(walk,false),walk)==0,"unlocked carry retains room movement");
    Check(Dist(CarryOrigin(filteredFloor,{}),filteredFloor)==0,"missing carry rig uses simulation filter");
    Check(Dist(CarryOrigin(filteredFloor,{{4,5,6},1,0,true}),{4,5,3})==0,"carry XY follows rendered player");

    Check(NearEye({}, {-.3f,0,0}, {.3f,0,0}, .15f),"arm crosses eye between joints");
    Check(!NearEye({}, {.3f,0,0}, {.6f,0,0}, .15f),"distant arm remains visible");
    Check(NearEye({}, {.1f,0,0}, {.1f,0,0}, .15f),"zero length at the eye");
    for(int hz : {72,90,120}) {
        const float step=1.f/hz;
        for(float units : {.33f,1.f,2.f}) {
            Travel travel{};
            auto advance=[&](Elevation history,float floor,float base,float drop,float dt) {
                travel=mccvr_h3_travel(travel,{0,0,floor},units,dt);
                return mccvr_h3_elevation(history,floor,travel.position.z,base,drop,units,dt);
            };
            Elevation e=advance({},0,1.7f*units,0,0);
            Check(e.stance && !e.phase && std::fabs(e.correction)<1e-6f,"initial native height");
            for(float swing : {-.34134f,-.35537f,-.41f,.36f,.45f,0.f}) {
                const float base=(1.7f-swing)*units;
                e=advance(e,0,base,0,step);
                Check(e.stance && std::fabs(base+e.correction-1.7f*units)<1e-5f,
                      "arm swing across old 35 cm boundary keeps standing reference");
            }
            for(int i=0;i<hz;++i) {
                const float pitch=.12f*std::sin(12.f*i*step);
                const float drop=.3f*i*step*units;
                const float base=(1.7f+pitch)*units-drop;
                e=advance(e,0,base,drop,step);
                const auto eye=EyePoint({0,0,base+.07f*units},{0,0,e.correction},{0,0,.1f*units});
                Check(std::fabs(eye.z-(1.87f*units-drop))<.00001f,
                    "cancel native height drift while retaining tracked lift, crouch and trim");
            }
            e=advance(e,.15f*units,1.85f*units,0,step);
            Check(e.phase==1 && e.rendered>0 && e.rendered<.15f*units &&
                  std::fabs(e.correction+.15f*units-e.rendered)<.00001f,
                  "smooth the first simulation step without sampling pelvis animation");
            for(int i=0;i<hz/5;++i)
                e=advance(e,.15f*units+.04f*units*i,1.85f*units+.04f*units*i,0,step);
            Check(e.phase==2 && e.weight==1,"airborne removes walking bias");
            const float floor=e.floor;
            for(int i=0;i<hz/9;++i)
                e=advance(e,floor,floor+1.7f*units,0,step);
            Check(e.phase==3 && e.weight<1 && e.weight>0,"landing eases walking bias back in");
            for(int i=0;i<hz/4;++i)
                e=advance(e,floor,floor+1.7f*units,0,step);
            Check(e.phase==0 && e.weight==0,"settle after landing");
            e=advance(e,floor-3.f*units,floor-1.5f*units,0,step);
            Check(!e.phase && std::fabs(e.correction)<1e-5f,"teleport resets height");
            e=advance(e,0,1.4f*units,.3f*units,0);
            Check(e.stance && std::fabs(e.standing-1.7f)<.00001f,"crouched owner reset");
            Check(!advance(e,0,1.6f*units,0,0).correction,
                  "new epoch forgets height");
            Check(!advance(e,0,1.6f*units,-1,step).correction,
                  "missing stance never invents a height");
        }
        // A simulated diagonal jump sampled more than once per tick must
        // stay on the same line, with no abrupt step on a repeated sample.
        Travel motion=mccvr_h3_travel({},{},1,0);
        const V target{.12f,-.06f,.15f};
        float previousHeight=0;
        for(int i=0;i<hz/3;++i) {
            motion=mccvr_h3_travel(motion,target,1,step);
            const V v=motion.position;
            Check(motion.live && v.z>=previousHeight && v.z<=.150001f &&
                  std::fabs(v.x-.8f*v.z)<1e-6f && std::fabs(v.y+.4f*v.z)<1e-6f,
                  "all travel axes advance together through held ticks");
            if(i==1) Check(v.z>previousHeight && v.z<.15f,"no hard stop on the repeated frame");
            previousHeight=v.z;
        }
        Check(Dist(motion.position,target)<1e-5f,"settle at exact simulation position");
        const V warp{3,4,5};
        Check(!Dist(mccvr_h3_travel(motion,warp,1,step).position,warp),"teleport clears travel");
        Check(!Dist(mccvr_h3_travel(motion,{},1,0).position,{}),"recenter clears travel");
        Check(!mccvr_h3_travel(motion,{std::numeric_limits<float>::quiet_NaN(),0,0},1,step).live,"invalid biped rejected");
        Travel whole=mccvr_h3_travel({},{},1,0);
        Travel split=whole;
        whole=mccvr_h3_travel(whole,target,1,step);
        split=mccvr_h3_travel(split,target,1,step*.5f);
        split=mccvr_h3_travel(split,target,1,step*.5f);
        Check(Dist(whole.position,split.position)<1e-6f,"same travel across different frame subdivisions");
        EyeAnchor anchor{};
        const float dt=1.f/hz;
        for(int i=0;i<hz;++i) {
            const float travel=3.f*i/hz;
            const float yaw=6.2831853f*i/hz;
            const V base{travel+.16f*std::cos(yaw),.16f*std::sin(yaw),1.62f};
            const V tracked{base.x+.03f,base.y-.04f,base.z+.07f};
            const auto delta=anchor.Step({{travel,0,0},1,0,true},base,1,i?dt:0);
            Check(Dist(EyePoint(tracked,delta,{0,0,.05f}),{travel+.03f,-.04f,1.74f})<.00001f,
                "cancel changing native eye without filtering travel, height or lean");
        }
        // Build 97 could move the native camera nearly half a metre across
        // a pair while both offsets remained inside the 40 cm validity gate.
        for(float units : {.33f,1.f,2.f}) {
            EyeAnchor direct{};
            for(int i=0;i<12;++i) {
                const float interval=dt*(i%2 ? .85f : 1.15f);
                const V player{units*i*.014f,units*i*-.005f,0};
                const float drift=units*(i%2 ? -.25f : .25f);
                const V native{player.x+drift,player.y-.08f*units,1.65f*units};
                const V tracked{native.x+.03f*units,native.y-.02f*units,native.z};
                const V offset{.1f*units,.01f*units*i,0};
                const auto d=direct.Step({player,1,0,true},native,units,i?interval:0.f);
                const V expected{player.x+.03f*units+offset.x,player.y-.02f*units+offset.y,native.z};
                Check(!direct.recovering && Dist(EyePoint(tracked,d,offset),expected)<.00001f,
                      "cancel rapid native eye reversals in the current pair, preserving trim and lean");
            }
            direct.Step({}, {},units,dt);
            const auto first=direct.Step({{},1,0,true},{.24f*units,0,0},units,dt);
            const auto second=direct.Step({{},1,0,true},{-.24f*units,0,0},units,dt);
            const V before{first.x+.24f*units,first.y,0};
            const V after{second.x-.24f*units,second.y,0};
            Check(Dist(after,{})<Dist(before,{}) && Dist(before,after)<=1.801f*dt*units,
                  "recover only the residual after data loss even if native eye reverses");
            const auto reset=direct.Step({{},1,0,true},{.19f*units,0,0},units,0);
            Check(!direct.recovering && Dist(reset,{-.19f*units,0,0})<1e-6f,
                  "new owner never inherits recovery");
        }
        EyeAnchor coupled{};
        coupled.Step({{},1,0,true},{},1,0,EyeAnchor::Mode::CoupledFit);
        const auto fitStep=coupled.Step({{.3f,0,0},1,0,true},{},1,dt,EyeAnchor::Mode::CoupledFit);
        Check(coupled.recovering && fitStep.x>0 && fitStep.x<=1.801f*dt,
              "keep legacy easing on the coupled fit");
        const auto prior=anchor.correction;
        Check(!Dist(anchor.Step({}, {},1,dt),prior),"one missed bank retains eye correction");
        for(int i=0;i<hz;++i) anchor.Step({}, {},1,dt);
        Check(Dist(anchor.correction,{})<.00001f,"long bank loss releases offset");
        const V recovered{.38f,0,0};
        auto next=anchor.Step({recovered,1,0,true},{},1,dt);
        Check(next.x>0 && next.x<=1.81f*dt,"bounded recovery after a missing bank");
        for(int i=0;i<hz;++i) next=anchor.Step({recovered,1,0,true},{},1,dt);
        Check(Dist(next,recovered)<1e-5f,"recovery converges");
        anchor.Step({{.43f,0,0},1,0,true},{},1,dt);
        next=anchor.Step({{-.3f,0,0},1,0,true},{},1,dt);
        Check(Dist(next,recovered)<=1.81f*dt,"no single-frame snap across anchor gate");
        anchor.Step({{.1f,0,0},1,0,true},{},1,dt);
        Check(!Dist(anchor.Step({}, {},1,0),{}),"reset camera correction on a new owner");
    }
    for(float scale : {.33f,1.f,2.f}) for(float z : {.55f,1.f,1.5f}) {
        const V ground{10,20,3};
        const V root{10+.15f*scale,20-.06f*scale,3+z*scale};
        const V heading{0,-1,0};
        for(int i=-180;i<=180;i+=5) {
            const float yaw=i*.017453293f,pitch=.8f*std::sin(yaw*2);
            const float c=std::cos(yaw),s=std::sin(yaw);
            const V f{c*std::cos(pitch),s*std::cos(pitch),std::sin(pitch)},left{-s,c,0};
            const auto pelvis=mccvr_h3_pelvis(root,f,left,ground,heading,scale);
            const V planted{10,20,root.z};
            Check(pelvis.active && Dist(pelvis.Transform(root,true),planted)<.00001f &&
                  Dist(pelvis.Transform(f,false),heading)<.00001f,"remove aim yaw, pitch and lateral pelvis drift");
            const V stride{root.x+.2f*f.x,root.y+.2f*f.y,root.z+.2f*f.z};
            Check(Dist(pelvis.Transform(stride,true),{10,19.8f,root.z})<.00001f,
                "retain stride, crouch and airborne height");
        }
        Check(!mccvr_h3_pelvis(root,heading,heading,ground,heading,scale).active &&
              !mccvr_h3_pelvis(root,{1,0,0},{0,1,0},{50,50,50},heading,scale).active,
              "refuse degenerate or unrelated skeleton");
    }
    {
        const V axis{1,0,0};
        for(int hz : {72,90,120}) {
            ViewTrim view{};
            V last{};
            for(int frame=0;frame<2*hz;++frame) {
                const float tick=float(frame*60/hz)*.05f,render=3.f*frame/hz;
                const auto sample=InterpolateOrigin({tick,1,0},{tick+.1f,1,1},
                    {render+.1f,1,1},axis,axis,1);
                Check(sample.valid && Dist(sample.point,{render,1,0})<.00001f,"render pivot follows drawn locomotion");
                const auto correction=view.Base({},true,frame ? 1.f/hz : 0.f,
                    SuitPose::Sub(sample.point,{render,1,1.7f}),1);
                Check(Dist(correction,{})<.00001f,"no simulation step introduced into tracked camera");
                if(frame) Check(std::fabs(Dist(last,sample.point)-3.f/hz)<.00001f,"even leg steps across repeated ticks");
                last=sample.point;
            }
        }
        const auto rotated=InterpolateOrigin({0,0,0},{.1f,0,1},{.08f,.06f,1},axis,{.8f,.6f,0},1);
        Check(rotated.valid && Dist(rotated.point,{})<1e-6f && std::fabs(rotated.sine-.6f)<1e-6f,
            "rotation around an offset pelvis does not orbit the camera");
        Check(!InterpolateOrigin({}, {}, {1,0,0},axis,axis,1).valid &&
              !InterpolateOrigin({}, {}, {},{},axis,1).valid &&
              !InterpolateOrigin({}, {}, {std::numeric_limits<float>::quiet_NaN(),0,0},axis,axis,1).valid,
              "reject teleport, bad basis and invalid bank");
    }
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
    HeadFollow fit{};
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
    HeadFollow old{};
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
    Check(!Dist(facing.Step({.99f,.1f,0},north,.014f,{},{},false,false,75,10),heading),"small glance does not turn torso");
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
    // Crossing either rear hemisphere can never change the hips. Test the
    // actual correction on a world-space point, including the +/-pi seam.
    const auto direction=[](float degrees) {
        float radians=degrees*.01745329252f;
        return V{std::cos(radians),std::sin(radians),0};
    };
    for(float hz : {60.f,72.f,90.f,120.f}) for(float sign : {-1.f,1.f}) {
        const float dt=1.f/hz;
        SuitHeading gun{};
        gun.Step(north,north,0,north,heading,true,true,100,0,north,100,0,true);
        Check(!Dist(gun.hips,heading) && !Dist(gun.last,heading),"gun mode initializes from native yaw");
        gun.Step({0,0,-1},heading,dt,heading,north,true,true,100,0,heading,100,0,true);
        Check(Dist(gun.last,north)<1e-5f && Dist(gun.hips,north)<1e-5f &&
              gun.valid && std::fabs(gun.sine)<1e-5f,"native turn follows legs at vertical gaze");
        gun.Step(heading,heading,dt,heading,heading,true,true,0,0,{},100,0,true);
        Check(Dist(gun.hips,heading)<1e-5f && gun.last.y>.75f,"gun armor has separate catch-up speed");
        gun.Step(north,north,dt,north,direction(8),true,true,100,0,{},100,10,true);
        Check(Dist(gun.hips,heading)<1e-5f,"native leg zone holds small turns");
        SuitHeading moving{},stationary{};
        for(auto* state : {&moving,&stationary}) state->Step(heading,heading,0,{},heading,true,true);
        for(int frame=0;frame<int(hz);++frame) {
            moving.Step(heading,heading,dt,{},heading,true,true,75,2,{1.5f,sign,0});
            stationary.Step(direction(24*sign),heading,dt,{},heading,true,true);
        }
        Check(moving.hips.y*sign>.1f && !Dist(moving.last,heading),"walking steers hips independently");
        Check(!Dist(stationary.hips,heading),"standing glance under 25 degrees");
        for(V travel : {north,V{-2,0,0}}) {
            stationary.Step(heading,heading,dt,{},heading,true,true,75,2,travel);
            Check(!Dist(stationary.hips,heading),"strafe and reverse preserve heading");
        }
        SuitHeading fast{},slow{};
        const auto goal=direction(90.f*sign);
        for(auto* state : {&fast,&slow}) state->Step(heading,heading,0,{},heading,true,true);
        for(int frame=0;frame<int(hz/6);++frame) {
            // Turn and look down before the armor has caught up.
            const V gaze=frame==0 ? goal : V{0,0,-1};
            fast.Step(gaze,heading,dt,{},heading,true,true,75,0);
            slow.Step(gaze,heading,dt,{},heading,true,true,0,0);
        }
        Check(Dist(fast.last,direction(sign*90.f*(1.f-std::exp(-1.f/.30f))))<.0001f &&
              Dist(slow.last,goal)>.6f && !Dist(fast.hips,slow.hips),
              "armor speed follows elapsed time through a look-down without steering legs");
        fast.Step(goal,heading,dt,{},heading,true,true,100,0);
        Check(Dist(fast.last,goal)<.0001f,"maximum speed catches up immediately");
        fast.Step(direction(sign*179.f),heading,0);
        fast.Step(direction(-sign*179.f),heading,dt,{},{},false,true,75,0);
        Check(fast.last.x<-.999f && sign*fast.last.y>0 && sign*fast.last.y<.01745f,
              "armor uses the short arc across the yaw seam");
        fast.Step(heading,heading,0);
        fast.Step(direction(sign*2.f),heading,dt,{},{},false,true,100,3);
        Check(!Dist(fast.last,heading),"ignore small glances at maximum follow speed");
        fast.Step(direction(sign*12.f),heading,dt,{},{},false,true,100,3);
        Check(Dist(fast.last,direction(sign*9.f))<.0001f,"adjustable armor dead zone");
        SuitHeading face{};
        face.Step(heading,heading,0,heading,heading,true,false);
        for(int deg=1;deg<=200;++deg) {
            const V dir=direction(float(deg)*sign);
            face.Step(heading,heading,dt,dir,dir,true,false);
            Check(face.valid && !Dist(face.hips,heading),"hand sweep leaves hips facing forward");
            Body hips{};
            hips.pivot={10,20,0};hips.sine=face.sine;hips.cosine=face.cosine;
            float m[]{1,0,0,10+dir.x, 0,1,0,20+dir.y, 0,0,1,.15f};
            Check(RotatePalette(m,hips) && Dist({m[3],m[7],m[11]},{11,20,.15f})<.00001f,
                  "leg correction cancels native turn around character origin");
            if(deg>70) Check(face.rear==1,"rear gate stays latched past pi");
        }
        face.Step(heading,heading,dt,direction(60*sign),heading,true,false);
        Check(face.rear && std::fabs(face.twist)<.001f,"no re-engagement near cutoff");
        face.Step(heading,heading,dt,direction(45*sign),heading,true,false);
        Check(!face.rear && face.twist*sign>0,"re-engage inside forward cone");
        face.Step(heading,heading,dt,direction(45*sign),heading,true,true);
        Check(!face.twist && !Dist(face.last,heading),"decoupled torso ignores hand");
        face.Step(direction(19),heading,dt,{},heading,true,true);
        Check(!Dist(face.hips,heading),"brief glance inside dead zone");
        face.Step(north,heading,dt,{},heading,true,true);
        Check(face.hips.y>0 && face.hips.y<.11f,"bounded turn response");
        auto before=face.hips;
        face.Step({0,0,-1},heading,dt,{},north,true,true);
        Check(!Dist(before,face.hips),"vertical gaze does not take native heading");
        face.Step({0,0,-1},north,0,{},heading,true,true);
        Check(!Dist(north,face.hips),"fresh vertical gaze uses visor direction");
        face.Step(north,north,dt,{},V{},true,true);
        Check(!face.valid,"missing native direction cannot reuse a leg correction");
    }
    for(float scale : {.33f,1.f,2.f}) {
        ViewTrim tracked{};
        const V relative{0,.07f*scale,1.6f*scale};
        auto first=tracked.Base(heading,true,0,relative,scale);
        Check(Dist(first,{0,.07f*scale,0})<1e-6f,"anchor preserves height and ignores fit");
        Check(Dist(first,tracked.Base(north,true,.014f,relative,scale))<1e-6f,"native heading cannot steer anchor");
        Check(!Dist(tracked.Base(heading,true,0,{5,0,0},scale),{}),"reject distant anchor on reset");
        const V eye{.12f*scale,0,.23f*scale};
        const Body source{{0,.24f*scale,0},{0,-.24f*scale,0},heading,{},1,0,1};
        auto b=source;
        const V trim{.06f*scale,0,.05f*scale};
        const auto original=FitTorso(b,eye,{},scale,.035f,-1,false,true,true,trim,Armor{1,10,-14,7,1});
        Check(!original.hide && std::fabs(original.clearance-.16f-.05f*(7.f/27.f))<.0001f,
              "preserve previous ten cm fit including adaptive relief");
        for(int height : {11,15,20,25}) {
            b=source;
            const auto raised=FitTorso(b,eye,{},scale,.035f,-1,false,true,true,trim,Armor{1,height,-14,7,1});
            const float lift=(height>20 ? 10 : height-10)*.01f;
            float m[]{1,0,0,0, 0,1,0,source.left.y, 0,0,1,0};
            Check(!raised.hide && raised.clearance>=.05999f &&
                  std::fabs(raised.shift.z-original.shift.z-lift*scale)<.0001f &&
                  !Dist(raised.eyeDelta,original.eyeDelta) && raised.Apply(m) &&
                  Dist({m[3],m[7],m[11]},b.left)<1e-5f,
                  "extended armor lift preserves sockets and eye position at the playtest tilt");
        }
        b=source;
        const auto standing=FitTorso(b,eye,{},scale,.035f,0,false,true,true,trim,Armor{15,20,-13,15,1});
        b=source;
        const auto crouch=FitTorso(b,eye,{},scale,.035f,0,false,true,true,trim,Armor{15,20,-13,15,1},.515f*scale);
        const V belly{0,0,-.40f*scale};
        Check(!crouch.hide && !Dist(crouch.eyeDelta,standing.eyeDelta) &&
              crouch.Bend(belly).x>standing.Bend(belly).x+.025f*scale,
              "crouch brings lower armor forward even at the collar limit");
        b=source;
        const auto tight=FitTorso(b,eye,{},scale,.035f,0,false,true,true,trim,Armor{15,20,-14,7,1});
        Check(!tight.hide && tight.clearance>.12f,"retract extra lift near the eye plane");
        b=source;
        const auto low=FitTorso(b,{0,0,-.1f*scale},{},scale,.04f,0,false,true,true,{},Armor{1,20,-14,7,1});
        Check(low.hide,"maximum lift preserves emergency crouch cutoff");
        b=source;
        const auto fitArmor=FitTorso(b,eye,{},scale,.035f,0,false,true,true,{},Armor{4,2,0,5,1});
        Check(!fitArmor.hide && Dist(fitArmor.shift,{.04f*scale,0,.02f*scale})<1e-5f &&
              !Dist(fitArmor.eyeDelta,{}),"independent chest trim does not move the eye");
        for(int tilt : {-20,0,20}) for(int pitch=0;pitch<=90;++pitch) {
            b=source;
            const auto cal=FitTorso(b,eye,{},scale,.035f,-std::sin(.01745329252f*pitch),false,
                                    true,true,{},Armor{15,10,tilt,15,1});
            float m[]{1,0,0,0, 0,1,0,source.left.y, 0,0,1,0};
            Check(cal.active && !cal.hide && cal.clearance>.145f && cal.frontClearance>0 &&
                  cal.Apply(m) && Dist({m[3],m[7],m[11]},b.left)<1e-5f &&
                  std::fabs(Dist({m[0],m[4],m[8]},{} )-1.f)<1e-5f,
                  "bounded armor travel and shoulder alignment through downward pitch");
        }
    }
    History h{4,5,6,7,8,10000000,{},{},{}};
    Check(h.Interval(4,5,6,8,8,24000000)>0,"consecutive frame");
    Check(!h.Interval(9,5,6,8,8,24000000) && !h.Interval(4,7,6,8,8,24000000) &&
          !h.Interval(4,5,3,8,8,24000000) && !h.Interval(4,5,6,9,8,24000000) &&
          !h.Interval(4,5,6,8,9,24000000) && !h.Interval(4,5,6,8,8,94000000),"history reset");
    std::printf("Rust H3 upper body: %d failures\n",failures);
    return failures ? 1 : 0;
}
