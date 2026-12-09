#pragma once
#include "dlss_logic.h"
#include <cmath>
#include <cstring>

// NGX uses row vectors and unjittered clip matrices. Work in a positive
// forward eye basis, exactly like ps_motion, independent of engine handedness.
namespace dlssg {
// ps_motion writes previous minus current in motion-texture pixels. DLSS-G
// expects a multiplier into UV units, including when depth is lower resolution
// than the submitted colour. DLSS Super Resolution keeps its pixel convention.
inline constexpr void SetMotionScale(float (&scale)[2], unsigned width, unsigned height) noexcept {
    scale[0] = width ? 1.f / width : 0.f;
    scale[1] = height ? 1.f / height : 0.f;
}

struct Matrix { float m[4][4]{}; };
inline Matrix Multiply(const Matrix& a, const Matrix& b) noexcept {
    Matrix result{};
    for (int i=0;i<4;++i) for (int j=0;j<4;++j)
        for (int k=0;k<4;++k) result.m[i][j]+=a.m[i][k]*b.m[k][j];
    return result;
}
inline Matrix Projection(const dlss::ProjectionTerms& p) noexcept {
    return {{{1/p.tanX,0,0,0},{0,1/p.tanY,0,0},
             {p.centerX,p.centerY,p.depthA,1},{0,0,p.depthB,0}}};
}
inline Matrix Unproject(const dlss::ProjectionTerms& p) noexcept {
    return {{{p.tanX,0,0,0},{0,p.tanY,0,0},{0,0,0,1/p.depthB},
             {-p.centerX*p.tanX,-p.centerY*p.tanY,1,-p.depthA/p.depthB}}};
}
inline Matrix Reproject(const dlss::CameraSample& from, const dlss::CameraSample& to) noexcept {
    const float delta[]={from.position[0]-to.position[0],from.position[1]-to.position[1],
                         from.position[2]-to.position[2]};
    const float* a[]={from.right,from.up,from.forward,delta};
    const float* b[]={to.right,to.up,to.forward};
    Matrix view{};
    for (int i=0;i<4;++i) for (int j=0;j<3;++j) view.m[i][j]=dlss::Dot(a[i],b[j]);
    view.m[3][3]=1;
    return Multiply(Multiply(Unproject(from.projection),view),Projection(to.projection));
}
inline bool Planes(const dlss::ProjectionTerms& p, float& nearZ, float& farZ) noexcept {
    if (!p.valid || !(p.tanX>0 && p.tanY>0) || !std::isfinite(p.depthA) ||
        !std::isfinite(p.depthB) || std::fabs(p.depthB)<1.e-9f) return false;
    nearZ=dlss::ViewDistance(p,p.depthInverted?1.f:0.f);
    farZ=dlss::ViewDistance(p,p.depthInverted?0.f:1.f);
    if (std::fabs(p.depthA-(p.depthInverted?0.f:1.f))<1.e-9f) farZ=1.e7f;
    return nearZ>0 && farZ>nearZ && std::isfinite(farZ);
}
inline bool ResetPair(const dlss::CameraSample now[2], const dlss::CameraSample last[2]) noexcept {
    for (int i=0;i<2;++i)
        if (dlss::ShouldReset(now[i],last[i]) || dlss::Dot(now[i].forward,last[i].forward)<.85f)
            return true;
    return false;
}
}
