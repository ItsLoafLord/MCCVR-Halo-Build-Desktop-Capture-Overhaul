#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace h3_upper {
struct V { float x,y,z; };
inline V Read3(const float* p) noexcept { return {p[0],p[1],p[2]}; }
inline void Write3(float* dst,V v) noexcept { std::memcpy(dst,&v,sizeof(v)); }

// Move the biped's ground origin from simulation time into the rendered
// root frame. Subtracting the simultaneous raw root avoids inheriting its
// static pelvis offset. No headset translation, camera height or pitch here.
struct DrawOrigin {
    V point{};
    float cosine=1.f,sine=0.f;
    bool valid=false;
};
inline DrawOrigin InterpolateOrigin(V origin,V raw,V drawn,V rawAxis,V drawnAxis,float scale) noexcept {
    DrawOrigin out{origin};
    if(!(scale>=.01f && scale<=10.f) || !std::isfinite(origin.z)) return out;
    const float dx=origin.x-raw.x,dy=origin.y-raw.y;
    const float n=std::hypot(rawAxis.x,rawAxis.y)*std::hypot(drawnAxis.x,drawnAxis.y);
    if(!(n>.25f && n<2.f && std::hypot(dx,dy)<.8f*scale &&
         std::fabs(origin.z-raw.z)<2.5f*scale && std::fabs(drawn.z-raw.z)<.4f*scale)) return out;
    const float c=(rawAxis.x*drawnAxis.x+rawAxis.y*drawnAxis.y)/n;
    const float s=(rawAxis.x*drawnAxis.y-rawAxis.y*drawnAxis.x)/n;
    // Reject divergent banks or a warp. History must not cross a teleport.
    const V point{drawn.x+c*dx-s*dy,drawn.y+s*dx+c*dy,origin.z};
    if(!(c>.707f && std::hypot(point.x-origin.x,point.y-origin.y)<.35f*scale)) return out;
    return {point,c,s,true};
}

// The render camera already contains room-scale movement. Cancel the stock
// horizontal eye offset at this instant, without delaying tracking or travel.
// Keep only the last correction over short bank gaps, never an absolute eye.
struct EyeAnchor {
    V correction{};
    float missing{};
    bool recovering{};
    // Remaining eye displacement relative to the rendered origin after a gap.
    V residual{};
    bool gap{};
    enum class Mode { CancelNative, CoupledFit };
    V Step(DrawOrigin drawn,V base,float scale,float dt,Mode mode=Mode::CancelNative) noexcept {
        const bool continuous=dt>0.f && dt<=.075f;
        if(!continuous) { *this={}; dt=0.f; }
        const float x=drawn.point.x-base.x,y=drawn.point.y-base.y;
        if(drawn.valid && scale>=.01f && scale<=10.f && std::hypot(x,y)<.4f*scale) {
            const bool fit=mode==Mode::CoupledFit;
            // Coupled mode moves toward an authored fit. Its old slew limit
            // still applies. Decoupled mode must cancel even a large native
            // eye step in this pair. Only a lost bank can leave a residual.
            if(fit || gap) {
                residual={correction.x-x,correction.y-y,0};
            }
            const float distance=std::hypot(residual.x,residual.y);
            const float limit=1.8f*scale*dt;
            recovering=continuous && (recovering || (fit && distance>.12f*scale)) && distance>limit;
            if(recovering) {
                const float remaining=1.f-limit/distance;
                residual.x*=remaining;
                residual.y*=remaining;
            } else residual={};
            gap=false;
            correction={x+residual.x,y+residual.y,0};
            missing=0;
        } else {
            gap=true;
            missing+=dt;
            recovering=true;
            if(missing>.075f) {
                const float gain=.045f/(.045f+dt);
                correction={correction.x*gain,correction.y*gain,0};
            }
        }
        return correction;
    }
};
// Test the complete segment between two animated joints against the
// center-eye clearance radius. The radius includes stereo separation.
inline bool NearEye(V eye,V a,V b,float radius) noexcept {
    const V ab{b.x-a.x,b.y-a.y,b.z-a.z},ae{eye.x-a.x,eye.y-a.y,eye.z-a.z};
    const float d=ab.x*ab.x+ab.y*ab.y+ab.z*ab.z;
    const float t=d>0.f ? std::clamp((ab.x*ae.x+ab.y*ae.y+ab.z*ae.z)/d,0.f,1.f) : 0.f;
    const float x=ae.x-t*ab.x,y=ae.y-t*ab.y,z=ae.z-t*ab.z;
    return x*x+y*y+z*z<radius*radius;
}
inline V EyePoint(V tracked,V delta,V trim) noexcept {
    return {tracked.x+delta.x+trim.x,tracked.y+delta.y+trim.y,tracked.z+delta.z+trim.z};
}

// ApplyHeadLook already supplied the headset basis and the locked/leaning
// center eye. Only select which positional corrections precede user trim.
enum class CameraMotion : unsigned { Linked, NativeXYZ, NativeZ, Build102 };
inline CameraMotion SelectMotion(bool independent,int setting) noexcept {
    if(!independent) return CameraMotion::Linked;
    return setting==2 ? CameraMotion::Build102 :
           setting==1 ? CameraMotion::NativeZ : CameraMotion::NativeXYZ;
}
inline V EyeCorrection(CameraMotion mode,V horizontal,float elevation) noexcept {
    if(mode==CameraMotion::Build102) return {horizontal.x,horizontal.y,elevation};
    if(mode==CameraMotion::NativeZ) return {horizontal.x,horizontal.y,0.f};
    return {};
}

// Carry uses a third-person director, which can bypass on-foot recentering.
// Game Z is vertical. Remove room travel before validating the lean radius.
inline V CarryLean(V delta,bool locked) noexcept {
    return locked ? V{0,0,delta.z} : delta;
}
inline V CarryOrigin(V filtered,DrawOrigin rendered) noexcept {
    return rendered.valid ? V{rendered.point.x,rendered.point.y,filtered.z} : filtered;
}

// Simulated player translation only. One sample per stereo pair. Head
// displacement and native crouch are applied after this step.
struct Travel {
    V raw{},stage{},position{};
    uint32_t live{};
};
static_assert(sizeof(Travel)==40);
struct Elevation {
    float floor{},standing{},quiet{},age{},weight{},correction{},rendered{};
    uint32_t phase{},live{},stance{};
};
static_assert(sizeof(Elevation)==40);
#if HALOMCCVR_RUST_IK
extern "C" Travel mccvr_h3_travel(Travel,V,float,float) noexcept;
extern "C" Elevation mccvr_h3_elevation(Elevation,float,float,float,float,float,float) noexcept;
#endif

struct BodyInput {
    V left,right,eye,forward,lastForward;
    float scale,dt;
};
struct Body {
    V left,right,forward,pivot;
    float cosine,sine;
    uint32_t valid;
};
struct ArmInput {
    V anchor,wrist,forward,lastBend;
    float side,upper,lower,scale,dt;
};
struct Arm { V shoulder,elbow,bend; uint32_t valid; };
static_assert(sizeof(V)==12 && sizeof(BodyInput)==68 && sizeof(Body)==60);
static_assert(sizeof(ArmInput)==68 && sizeof(Arm)==40);
#if HALOMCCVR_RUST_IK
extern "C" Body mccvr_h3_body(BodyInput input) noexcept;
extern "C" Arm mccvr_h3_arm(ArmInput input) noexcept;
#endif

// Row-major 3x4 palette. Correct both basis and position around the
// live shoulder midpoint, without rotating the entire map around its origin.
inline bool RotatePalette(float* matrix,const Body& b) noexcept {
    const float c=b.cosine,s=b.sine;
    for(unsigned col=0;col<4;++col) {
        const float px=col==3 ? b.pivot.x : 0.f, py=col==3 ? b.pivot.y : 0.f;
        const float x=matrix[col]-px, y=matrix[4+col]-py;
        matrix[col]=px+c*x-s*y;
        matrix[4+col]=py+s*x+c*y;
        if(!std::isfinite(matrix[col]) || !std::isfinite(matrix[4+col]) ||
           !std::isfinite(matrix[8+col])) return false;
    }
    return true;
}

// Flat by-value records shared with halo3_vr_pose.rs. The host owns history.
// Never hand Rust a pointer to a live game object or tracked frame.
struct FollowOptions { bool enabled{}; int smoothing=75,bob=15; };
struct HeadFollow {
    float fit{},height{},elapsed{},forward{},side{},up{};
    uint32_t live{};
    V offset{};
    V Step(V base,V marker,bool measured,V heading,float scale,float dt,FollowOptions opt={}) noexcept;
};
struct ViewTrim {
    V heading{},offset{},correction{};
    float weight{};
    V anchor{};
    V Base(V fit,bool decoupled,float dt,V relative={},float scale=1.f) noexcept;
    V Step(V gaze,V up,float scale,float dt,int forward,int height,int down) noexcept;
};
struct SuitHeading {
    V last{},hips{};
    float twist{};
    uint32_t rear{};
    float cosine{},sine{};
    uint32_t valid{};
    V armor{},goal{};
    V Step(V gaze,V visor,float dt,V hand={},V native={},bool legs=false,bool independent=false,
           int speed=75,int deadzone=2,V velocity={},int legSpeed=60,int legZone=25,bool gun=false) noexcept;
};
struct Armor {int32_t forward{},height{},tilt{},down{}; uint32_t enabled{};};
static_assert(sizeof(HeadFollow)==40 && sizeof(ViewTrim)==52 && sizeof(SuitHeading)==68 && sizeof(Armor)==20);

// Rigid change of basis from the live rig to the local upright suit.
// The skin and both arm sockets use exactly the same transformation.
struct SuitPose {
    V origin{},center{},forward{},left{},up{},heading{};
    uint32_t active{};
    static float Dot(V a,V b) noexcept {return a.x*b.x+a.y*b.y+a.z*b.z;}
    static V Sub(V a,V b) noexcept {return {a.x-b.x,a.y-b.y,a.z-b.z};}
    V Transform(V v,bool point) const noexcept {
        if(point) v=Sub(v,origin);
        const float f=Dot(v,forward),l=Dot(v,left);
        V r{f*heading.x-l*heading.y,f*heading.y+l*heading.x,Dot(v,up)};
        if(point) r={center.x+r.x,center.y+r.y,center.z+r.z};
        return r;
    }
    bool Apply(float* matrix) const noexcept {
        for(unsigned c=0;c<4;++c) {
            const auto v=Transform({matrix[c],matrix[4+c],matrix[8+c]},c==3);
            if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z)) return false;
            matrix[c]=v.x;matrix[4+c]=v.y;matrix[8+c]=v.z;
        }
        return true;
    }
    bool Build(Body& b,const BodyInput& i,V delta,V facing,const V* root) noexcept;
};

// One affine bend shared by the armor vertices and both arm anchors. The
// waist plane stays fixed. Never move the camera to handle a physical lean.
struct Alignment {
    V eyeDelta{},shift{};
    float waist{},invHeight{},clearance{};
    float frontClearance{};
    uint32_t active{},hide{},frontBlocked{},rigid{};
    V pivot{},axis{};
    float cosine{},sine{};
    V Bend(V v,bool position=true) const noexcept {
        if(sine!=0.f) {
            // Rotate positions around the shoulder center, basis vectors around zero.
            const V d=position ? SuitPose::Sub(v,pivot) : v;
            const float along=SuitPose::Dot(d,axis);
            const float travel=(cosine-1.f)*along+sine*d.z;
            v={v.x+axis.x*travel,v.y+axis.y*travel,v.z+(cosine-1.f)*d.z-sine*along};
        }
        const float w=rigid ? (position ? 1.f : 0.f) : (v.z-(position ? waist : 0.f))*invHeight;
        return {v.x+w*shift.x,v.y+w*shift.y,v.z+w*shift.z};
    }
    bool Apply(float* m) const noexcept {
        if(!active) return true;
        for(unsigned c=0;c<4;++c) {
            const V v=Bend({m[c],m[4+c],m[8+c]},c==3);
            if(!std::isfinite(v.x)||!std::isfinite(v.y)||!std::isfinite(v.z)) return false;
            m[c]=v.x; m[4+c]=v.y; m[8+c]=v.z;
        }
        return true;
    }
};
static_assert(sizeof(SuitPose)==76 && sizeof(Alignment)==88);
#if HALOMCCVR_RUST_IK
extern "C" HeadFollow mccvr_h3_follow(HeadFollow,V,V,uint32_t,V,float,float,uint32_t,int,int) noexcept;
extern "C" ViewTrim mccvr_h3_view(ViewTrim,V,V,float,float,int,int,int) noexcept;
extern "C" ViewTrim mccvr_h3_anchor(ViewTrim,V,uint32_t,float,V,float) noexcept;
extern "C" SuitHeading mccvr_h3_facing(SuitHeading,V,V,V,V,float,uint32_t,uint32_t,int,int,V,int,int,uint32_t) noexcept;
extern "C" SuitPose mccvr_h3_pelvis(V,V,V,V,V,float) noexcept;
extern "C" SuitPose mccvr_h3_suit(V,V,V,V,V,float) noexcept;
extern "C" Alignment mccvr_h3_fit(V,V,V,V,float,float,float,uint32_t,uint32_t,uint32_t,V,Armor,float) noexcept;
inline V HeadFollow::Step(V base,V marker,bool measured,V heading,float scale,float dt,FollowOptions opt) noexcept {
    *this=mccvr_h3_follow(*this,base,marker,measured,heading,scale,dt,opt.enabled,opt.smoothing,opt.bob);
    return offset;
}
inline V ViewTrim::Base(V fit,bool decoupled,float dt,V relative,float scale) noexcept {
    *this=mccvr_h3_anchor(*this,fit,decoupled,dt,relative,scale);
    return correction;
}
inline V ViewTrim::Step(V gaze,V up,float scale,float dt,int forward,int height,int down) noexcept {
    *this=mccvr_h3_view(*this,gaze,up,scale,dt,forward,height,down);
    return offset;
}
inline V SuitHeading::Step(V gaze,V visor,float dt,V hand,V native,bool legs,bool independent,int speed,int deadzone,V velocity,int legSpeed,int legZone,bool gun) noexcept {
    *this=mccvr_h3_facing(*this,gaze,visor,hand,native,dt,legs,independent,speed,deadzone,velocity,legSpeed,legZone,gun);
    return last;
}
inline bool SuitPose::Build(Body& b,const BodyInput& i,V delta,V facing,const V* root) noexcept {
    active=0;
    if(!b.valid) return false;
    V eye{i.eye.x+delta.x,i.eye.y+delta.y,i.eye.z+delta.z};
    *this=mccvr_h3_suit(b.pivot,Sub(i.left,i.right),eye,facing,root ? *root : b.pivot,i.scale);
    if(!active) return false;
    b.left=Transform(i.left,true);
    b.right=Transform(i.right,true);
    b.forward=heading;b.pivot=center;
    b.cosine=1.f;b.sine=0.f;
    return true;
}
inline Alignment FitTorso(Body& b,V eye,V delta,float scale,float eyeRadius,
        float viewZ,bool wasBlocked,bool adaptive=false,bool rigid=false,V trim={},Armor armor={},float stanceDrop=0.f) noexcept {
    if(!b.valid) return {};
    auto a=mccvr_h3_fit(b.pivot,b.forward,eye,delta,scale,eyeRadius,viewZ,wasBlocked,adaptive,rigid,trim,armor,stanceDrop);
    if(a.active) {
        b.left=a.Bend(b.left);
        b.right=a.Bend(b.right);
    }
    return a;
}
#endif

struct History {
    uint32_t unit,generation,tag;
    uint64_t nonce,epoch;
    int64_t timeNs;
    V forward,bend[2];
    bool solved[2];
    float Interval(uint32_t owner,uint32_t gen,uint32_t model,uint64_t pair,
                   uint64_t reference,int64_t now) const noexcept {
        if(!nonce || pair!=nonce+1 || owner!=unit || gen!=generation ||
           model!=tag || epoch!=reference || timeNs<=0 || now<=timeNs ||
           now-timeNs>75000000) return 0.f;
        return float(now-timeNs)*1e-9f;
    }
};
}
