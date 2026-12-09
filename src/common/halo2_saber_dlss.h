#pragma once
#include "halo2_render_logic.h"
#include "dlss_logic.h"

// E-H2-7, E-H2-12 and E-H2-27. The Anniversary world camera and its
// reversed-Z projection are both in Saber metres. Preserve that convention,
// including the camera bridge's world offset, for current and previous views.
inline bool Halo2SaberEyeGeometryValid(
    const Halo2CameraBasis& eye, const Halo2SaberCameraConstants& constants,
    const float* camera, const float* projection, const float* rotationProjection) noexcept
{
    Halo2SaberViewMatrix expected{};
    if (!camera || !projection || !rotationProjection ||
        !Halo2BuildSaberViewMatrix(eye,constants,expected)) return false;
    // Absolute tolerance matters for translation. A relative check on a large
    // world coordinate can admit the other eye, even with a normal IPD.
    for (int i=0;i<16;++i)
        if (!(std::fabs(camera[i]-expected.m[i])<=.002f)) return false;
    const auto terms=dlss::DecodeRowVectorProjection(projection,0,0);
    if (!terms.valid || !terms.depthInverted || !(terms.depthB>0)) return false;
    float view[16]{}, product[16]{};
    Halo2SaberViewWithoutTranslation(camera,view);
    Halo2MultiplyMatrix4x4(view,projection,product);
    return Halo2MatricesClose(product,rotationProjection,.002f);
}
