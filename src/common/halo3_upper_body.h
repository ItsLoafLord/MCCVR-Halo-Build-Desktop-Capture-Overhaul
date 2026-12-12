#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace h3_upper {
struct V { float x,y,z; };
inline V Read3(const float* p) noexcept { return {p[0],p[1],p[2]}; }
inline void Write3(float* dst,V v) noexcept { std::memcpy(dst,&v,sizeof(v)); }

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

// Calibrate in metres in the biped frame. Sample the original game camera,
// never the tracked eye. Freeze after a short fit so walking cannot drive bob.
struct EyeFit {
    float forward{},up{},elapsed{};
    V Step(V base,V marker,bool measured,V heading,float scale,float dt) noexcept {
        if(!(dt>0.f && dt<=.075f)) { *this={}; return {}; }
        const float x=(marker.x-base.x)/scale, y=(marker.y-base.y)/scale;
        const float z=(marker.z-base.z)/scale;
        if(measured && elapsed<1.f && x*x+y*y+z*z<.45f*.45f) {
            const float along=x*heading.x+y*heading.y;
            const float gain=dt/(.25f+dt), limit=.12f*dt;
            // Small visor allowance in front of the head marker.
            forward+=std::clamp((std::clamp(along+.04f,-.03f,.10f)-forward)*gain,-limit,limit);
            up+=std::clamp((std::clamp(z,-.02f,.06f)-up)*gain,-limit,limit);
            elapsed+=dt;
        }
        return {heading.x*forward*scale,heading.y*forward*scale,up*scale};
    }
};

// Filter only animation relative to the game eye. Tracking and locomotion
// already move the center camera. Do not filter either or add them twice.
struct FollowOptions {
    bool enabled{};
    int smoothing=75, bob=15, forwardCm=0, upCm=0;
};
struct HeadFollow {
    EyeFit calibration{};
    float forward{},side{},up{};
    bool live{};
    V Step(V base,V marker,bool measured,V heading,float scale,float dt,FollowOptions opt) noexcept {
        if(!(dt>0.f && dt<=.075f) || !(scale>=.01f && scale<=10.f)) {
            *this={};
            return {};
        }
        const V fixed=calibration.Step(base,marker,measured,heading,scale,dt);
        if(!opt.enabled && !live) {
            forward=calibration.forward; side=0; up=calibration.up;
            return fixed;
        }
        float f=calibration.forward,s=0.f,z=calibration.up;
        if(opt.enabled) {
            live=true;
            const float x=(marker.x-base.x)/scale,y=(marker.y-base.y)/scale;
            const float dz=(marker.z-base.z)/scale;
            if(!measured || !(x*x+y*y+dz*dz<.45f*.45f))
                return Offset(heading,scale);
            // Limit animated travel around the original fit. Preserve the
            // original vertical fit at zero bob, including during crouches.
            f+=std::clamp(x*heading.x+y*heading.y+.04f-f,-.06f,.06f);
            s=std::clamp(y*heading.x-x*heading.y,-.035f,.035f);
            z+=std::clamp(dz-z,-.08f,.08f)*(.01f*std::clamp(opt.bob,0,100));
            f=std::clamp(f+.01f*opt.forwardCm,-.05f,.16f);
            z=std::clamp(z+.01f*opt.upCm,-.10f,.10f);
        }
        const float tau=.003f*std::clamp(opt.smoothing,0,100);
        const float gain=dt/(tau+dt);
        auto advance=[&](float value,float target) {
            const float diff=target-value;
            if(std::fabs(diff)<.00001f) return target;
            return value+std::clamp(diff*gain,-.24f*dt,.24f*dt);
        };
        forward=advance(forward,f);
        side=advance(side,s);
        up=advance(up,z);
        if(!opt.enabled && forward==f && side==s && up==z) live=false;
        return Offset(heading,scale);
    }
    V Offset(V h,float scale) const noexcept {
        return {(h.x*forward-h.y*side)*scale,(h.y*forward+h.x*side)*scale,up*scale};
    }
};

// One affine bend shared by the armor vertices and both arm anchors. The
// waist plane stays fixed. Never move the camera to handle a physical lean.
struct Alignment {
    V eyeDelta{},shift{};
    float waist{},invHeight{},clearance{};
    float frontClearance{};
    bool active{},hide{},frontBlocked{};
    V Bend(V v,bool position=true) const noexcept {
        const float w=(v.z-(position ? waist : 0.f))*invHeight;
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
inline Alignment FitTorso(Body& b,V eye,V delta,float scale,float eyeRadius,
                          float viewZ,bool wasBlocked,bool adaptive=false) noexcept {
    Alignment a{};
    if(!b.valid || !(scale>=.01f && scale<=10.f)) return a;
    a.eyeDelta=delta;
    a.waist=b.pivot.z-.50f*scale;
    a.invHeight=1.f/(.50f*scale);
    const float x=(eye.x+delta.x-b.pivot.x)/scale;
    const float y=(eye.y+delta.y-b.pivot.y)/scale;
    const float z=(eye.z+delta.z-b.pivot.z)/scale;
    // A tall enough collar gap still lets a downward view see into an open
    // breastplate. Ease back from 20 to 60 degrees of downward pitch.
    const float radius=std::clamp(eyeRadius,.035f,.08f);
    const float pitch=std::clamp((-viewZ-.34f)/.53f,0.f,1.f);
    const float down=pitch*pitch*(3.f-2.f*pitch);
    const float along=x*b.forward.x+y*b.forward.y;
    const float side=y*b.forward.x-x*b.forward.y;
    const float target=.12f+down*(.12f+radius);
    // Give front clearance priority over sideways tracking. Keep the
    // ordinary fit unchanged at level pitch, including its radial limit.
    const float limit=.14f+.10f*down;
    const float reach=std::hypot(along-target,side);
    const float weight=reach>limit ? limit/reach : 1.f;
    const float back=std::clamp(along-target,-limit,.14f);
    const float longitudinal=(1.f-down)*(along-target)*weight+down*back;
    const float room=std::sqrt((std::max)(0.f,limit*limit-longitudinal*longitudinal));
    const float lateral=std::clamp(side*weight,-room,room);
    const float dx=longitudinal*b.forward.x-lateral*b.forward.y;
    const float dy=longitudinal*b.forward.y+lateral*b.forward.x;
    const float dz=std::clamp(z-.23f,-.14f,.06f);
    a.shift={dx*scale,dy*scale,dz*scale};
    // Conservative vertical envelope for either eye, including head roll.
    // Retract the upper section smoothly, then suppress it on deep crouches.
    const float t=std::clamp((.185f-(z-dz-radius))/.07f,0.f,1.f);
    a.shift.z-=.06f*scale*t*t*(3.f-2.f*t);
    a.clearance=z-a.shift.z/scale-radius;
    // Check the plate slightly below the sockets too. The waist-anchored
    // bend moves that point only 84% as far as the shoulder plane.
    a.frontClearance=along-(std::max)(longitudinal,.84f*longitudinal)-radius;
    // Lower the collar and draw it back progressively before hiding it.
    // Both sockets and the skin use this same bend. The eye never moves.
    float relief=0.f;
    if(adaptive) {
        const float need=std::clamp((.21f*down-a.frontClearance)/.12f,0.f,1.f);
        relief=down*need*need*(3.f-2.f*need);
        const float extra=.05f*relief;
        a.shift.x-=extra*b.forward.x*scale;
        a.shift.y-=extra*b.forward.y*scale;
        const float drop=(std::min)(.05f*relief,(std::max)(0.f,.20f+a.shift.z/scale));
        a.shift.z-=drop*scale;
        a.clearance+=drop;
        a.frontClearance=along-(std::max)(longitudinal-extra,.84f*(longitudinal-extra))-radius;
    }
    const float required=.16f*down-.06f*relief+(wasBlocked ? .02f : 0.f);
    a.frontBlocked=down>(wasBlocked ? .10f : .20f) && a.frontClearance<required;
    a.hide=!(a.clearance>.145f) || a.frontBlocked;
    a.active=true;
    b.left=a.Bend(b.left);
    b.right=a.Bend(b.right);
    return a;
}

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
