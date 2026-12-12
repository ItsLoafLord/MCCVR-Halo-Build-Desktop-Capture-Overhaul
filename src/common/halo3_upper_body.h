#pragma once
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
