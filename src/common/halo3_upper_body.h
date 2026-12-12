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
    int smoothing=75, bob=15;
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

// Manual trim is relative to the tracked view, outside animation filtering
// and torso placement. The camera is already tracked, so add no HMD pose here.
struct ViewTrim {
    V heading{};
    float coupledWeight{};
    // Ease only the animated correction on a mode switch, never HMD tracking.
    V Base(V fit,bool decoupled,float dt) noexcept {
        const float goal=decoupled ? 0.f : 1.f;
        if(!(dt>0.f && dt<=.075f)) coupledWeight=goal;
        else coupledWeight+=std::clamp(goal-coupledWeight,-dt*3.f,dt*3.f);
        return {fit.x*coupledWeight,fit.y*coupledWeight,fit.z*coupledWeight};
    }
    V Step(V gaze,V cameraUp,float scale,float dt,int forwardCm,int upCm,int downCm) noexcept {
        if(!(dt>0.f && dt<=.075f)) heading={};
        if(!(scale>=.01f && scale<=10.f) || !std::isfinite(gaze.z)) return {};
        const float n=std::hypot(gaze.x,gaze.y);
        // Do not amplify horizontal tracking noise near vertical. On entry
        // looking straight down, camera up points toward the front of the visor.
        if(std::isfinite(n) && n>.20f) {
            const V target{gaze.x/n,gaze.y/n,0};
            // Bound re-acquisition after the player crosses vertical.
            if(heading.x!=0.f || heading.y!=0.f) {
                const float angle=std::atan2(heading.x*target.y-heading.y*target.x,
                                            heading.x*target.x+heading.y*target.y);
                if(std::fabs(angle)>dt*8.f) {
                    const float turn=std::copysign(dt*8.f,angle);
                    const float c=std::cos(turn),s=std::sin(turn);
                    heading={heading.x*c-heading.y*s,heading.x*s+heading.y*c,0};
                } else heading=target;
            } else heading=target;
        }
        else if(heading.x==0.f && heading.y==0.f) {
            const float length=std::hypot(cameraUp.x,cameraUp.y);
            if(length>.01f && std::isfinite(length)) {
                const float sign=gaze.z>0.f ? -1.f : 1.f;
                heading={sign*cameraUp.x/length,sign*cameraUp.y/length,0};
            }
        }
        // Smoothstep from about 20 to 75 degrees, with zero slope at both ends.
        const float t=std::clamp((-gaze.z-.342f)/.624f,0.f,1.f);
        const float extra=t*t*(3.f-2.f*t)*std::clamp(downCm,0,12);
        const float along=scale*.01f*(std::clamp(forwardCm,-8,10)+extra);
        return {heading.x*along,heading.y*along,scale*.01f*std::clamp(upCm,-8,10)};
    }
};

// Visual heading only. A small glance leaves the suit still. A nearly
// vertical gaze has no useful yaw, so hold the last horizontal direction.
struct SuitHeading {
    V last{};
    V Step(V gaze,V fallback,float dt) noexcept {
        const float n=std::hypot(gaze.x,gaze.y);
        const bool usable=std::isfinite(n) && n>.30f;
        if(!(dt>0.f && dt<=.075f) || (last.x==0.f && last.y==0.f))
            return last=usable ? V{gaze.x/n,gaze.y/n,0} : fallback;
        if(!usable) return last;
        const float angle=std::atan2(last.x*gaze.y-last.y*gaze.x,last.x*gaze.x+last.y*gaze.y);
        const float dead=.174533f; // 10 degrees
        const float turn=std::clamp((angle-std::clamp(angle,-dead,dead))*dt/(.075f+dt),
                                    -6.f*dt,6.f*dt);
        const float c=std::cos(turn),s=std::sin(turn);
        const float x=last.x*c-last.y*s,y=last.x*s+last.y*c;
        const float length=std::hypot(x,y);
        return last={x/length,y/length,0};
    }
};

// Rigid change of basis from the live rig to the local upright suit.
// The skin and both arm sockets use exactly the same transformation.
struct SuitPose {
    V origin{},center{},forward{},left{},up{},heading{};
    bool active{};
    static float Dot(V a,V b) noexcept {return a.x*b.x+a.y*b.y+a.z*b.z;}
    static V Cross(V a,V b) noexcept {
        return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};
    }
    static V Sub(V a,V b) noexcept {return {a.x-b.x,a.y-b.y,a.z-b.z};}
    static bool Normalize(V& a) noexcept {
        const float n=std::sqrt(Dot(a,a));
        if(!(n>.00001f && std::isfinite(n))) return false;
        a={a.x/n,a.y/n,a.z/n};
        return true;
    }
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
    bool Build(Body& b,const BodyInput& i,V delta,V facing,const V* root) noexcept {
        active=false;
        if(!b.valid || !(i.scale>=.01f && i.scale<=10.f)) return false;
        heading={facing.x,facing.y,0};
        left=Sub(i.left,i.right);
        if(!Normalize(heading) || !Normalize(left) || std::fabs(left.z)>.8f) return false;
        origin=b.pivot;
        up={0,0,1};
        if(root) {
            V axis=Sub(origin,*root);
            const float length=std::sqrt(Dot(axis,axis))/i.scale;
            if(length>.18f && length<.95f && Normalize(axis) && axis.z>.65f) up=axis;
        }
        forward=Cross(left,up);
        if(!Normalize(forward)) return false;
        up=Cross(forward,left);
        if(up.z<.5f) return false;
        // Center the suit below the rendered eyes. Limit travel relative
        // to the character during deep leans or a physical crouch.
        const V target{i.eye.x+delta.x-.12f*i.scale*heading.x,
                       i.eye.y+delta.y-.12f*i.scale*heading.y,i.eye.z+delta.z-.23f*i.scale};
        const V diff=Sub(target,origin);
        const float length=std::hypot(diff.x,diff.y);
        const float k=length>.22f*i.scale ? .22f*i.scale/length : 1.f;
        center={origin.x+diff.x*k,origin.y+diff.y*k,
                origin.z+std::clamp(diff.z,-.14f*i.scale,.14f*i.scale)};
        if(!std::isfinite(center.x)||!std::isfinite(center.y)||!std::isfinite(center.z)) return false;
        b.left=Transform(i.left,true);
        b.right=Transform(i.right,true);
        b.forward=heading;b.pivot=center;
        b.cosine=1.f;b.sine=0.f;
        active=true;
        return true;
    }
};

// One affine bend shared by the armor vertices and both arm anchors. The
// waist plane stays fixed. Never move the camera to handle a physical lean.
struct Alignment {
    V eyeDelta{},shift{};
    float waist{},invHeight{},clearance{};
    float frontClearance{};
    bool active{},hide{},frontBlocked{},rigid{};
    V Bend(V v,bool position=true) const noexcept {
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
inline Alignment FitTorso(Body& b,V eye,V delta,float scale,float eyeRadius,
                          float viewZ,bool wasBlocked,bool adaptive=false,bool rigid=false,V trim={}) noexcept {
    Alignment a{};
    if(!b.valid || !(scale>=.01f && scale<=10.f)) return a;
    a.rigid=rigid;
    a.eyeDelta={delta.x+trim.x,delta.y+trim.y,delta.z+trim.z};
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
    const float target=.12f+down*((rigid ? .085f : .12f)+radius);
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
    // Only the clearance check sees the extra camera motion. Fitting the
    // suit to the trimmed eye would pull the chest along with the sliders.
    a.clearance=z+(trim.z-a.shift.z)/scale-radius;
    // Check the plate slightly below the sockets too. The waist-anchored
    // bend moves that point only 84% as far as the shoulder plane.
    const float lower=rigid ? 1.f : .84f;
    const float eyeAlong=along+(trim.x*b.forward.x+trim.y*b.forward.y)/scale;
    a.frontClearance=eyeAlong-(std::max)(longitudinal,lower*longitudinal)-radius;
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
        a.frontClearance=eyeAlong-(std::max)(longitudinal-extra,lower*(longitudinal-extra))-radius;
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
