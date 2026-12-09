#pragma once
#include <d3d11.h>
#include "../common/dlssg_camera.h"

// One render-thread owner for the pair. All four resources per eye are
// shared with D3D11. No Present interception and no CPU image transfers.
namespace dlssg {
enum class Result { Ready, Busy, Failed };
bool Start(ID3D11Device* device, ID3D11DeviceContext* context, unsigned w, unsigned h,
           unsigned renderW, unsigned renderH);
void Stop();
ID3D11RenderTargetView* Motion(int eye);
ID3D11RenderTargetView* Depth(int eye);
ID3D11Texture2D* Output(int eye);
Result Evaluate(ID3D11Texture2D* stereo, const dlss::CameraSample now[2],
                const dlss::CameraSample prev[2], bool reset);
const char* Error();
}
