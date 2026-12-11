#ifdef NDEBUG
#undef NDEBUG
#endif
#include "../src/common/sword_swing.h"
#include "../src/common/haloce_snapshot.h"
#include "../src/common/fp_source_ownership.h"
#include <atomic>
#include <cassert>

namespace {
enum class GameTitle { Halo3 };
enum class NativeSwingAction : uint8_t { None, Sword, Heavy, Melee };
struct BoneMatrix { float scale=1, rotation[9]{1,0,0,0,1,0,0,0,1}, translation[3]{}; };
struct FpInterpolationContext {
    bool valid=true, standIn=false;
    int slot=0,player=0,count=8,wrist=2,elbow=1,shoulder=0,cameraControl=7;
    int lWrist=5,lShoulder=-1,lElbow=-1,heldObjectStart=-1;
    uint32_t generation=1,gripUnit=23,gripWeapon=44;
    uint64_t wristDescendants=12,lWristDescendants=32;
    FpHeldSources heldSources{};
};
struct {int sword_swing_ms=350; bool native_sword_swing=true,native_heavy_swing=true,native_melee_swing=true,heavy_auto_support_hand=true;} g_config;
struct VrContactTrackingSnapshot { bool handAlignment=false; uint64_t serial=1,referenceEpoch=9; };
struct {bool armed=true; VrContactTrackingSnapshot anatomicalTracking;} g_fpStereoSolveScope;
bool VR_GetContactTrackingSnapshot(VrContactTrackingSnapshot& out){out=g_fpStereoSolveScope.anatomicalTracking;return true;}
std::atomic<bool> g_scopeRenderActive{false};
std::atomic<float> g_worldScale{1.f};
uint64_t ticks=100;
uint64_t GetTickCount64(){return ticks;}
struct Weapon {bool sword=false,melee=false;} weapon;
Weapon VR_PrimaryMeleeModel(GameTitle,uint64_t){return weapon;}
bool NormalizedBasis(const BoneMatrix& a,float r[9]){std::copy_n(a.rotation,9,r);return true;}
#include "../src/dll/halo3_sword_swing.inl"

void Check(NativeSwingAction action)
{
    FpInterpolationContext ctx;
    ctx.heldSources.explicitMap=true;ctx.heldSources.bits[0]=1u<<4;
    weapon={action==NativeSwingAction::Sword,action!=NativeSwingAction::Melee};
    g_swordRest={};g_swordTrigger.Publish({});
    BoneMatrix authored[8]{},visible[8]{},markers[8]{};
    authored[2].translation[1]=.2f;
    authored[4].translation[1]=.3f; // held blade
    authored[5].translation[1]=.5f; // authored support-hand grip
    authored[6].translation[1]=.3f; // effect node outside the mesh bone map
    for (int i=0;i<20;++i) {
        ++g_fpStereoSolveScope.anatomicalTracking.serial;ticks+=12;
        ApplyHalo3NativeSwing(ctx,authored,visible,false);
    }
    const bool heavy=action==NativeSwingAction::Heavy;
    assert(std::fabs(visible[5].translation[1]-(heavy?.3f:0.f))<1e-5f);
    g_swordTrigger.Publish({1,ticks,action,false});
    for (int i : {2,4,5,6}) authored[i].translation[1]+=.2f;
    ApplyHalo3NativeSwing(ctx,authored,visible,false);
    assert(std::fabs(visible[2].translation[1]-.2f)<1e-5f);
    assert(std::fabs(visible[4].translation[1]-.3f)<1e-5f);
    assert(std::fabs(visible[5].translation[1]-(weapon.sword?0.f:.5f))<1e-5f);
    g_fpStereoSolveScope.armed=false;
    ApplyHalo3NativeSwing(ctx,authored,markers,true);
    g_fpStereoSolveScope.armed=true;
    if (weapon.sword) assert(std::fabs(markers[6].translation[1]-visible[4].translation[1])<1e-5f);
    else assert(markers[6].translation[1]==0.f);
    if (weapon.sword) {
        for (int frame = 0; frame < 20; ++frame) {
            ticks += 15;
            ++g_fpStereoSolveScope.anatomicalTracking.serial;
            BoneMatrix sample[8]{};
            ApplyHalo3NativeSwing(ctx,authored,sample,false);
        }
        BoneMatrix fading[8]{}, recovered[8]{};
        ApplyHalo3NativeSwing(ctx,authored,fading,false);
        assert(fading[2].translation[1] > 0 && fading[2].translation[1] < .2f);
        ticks += 50;
        ApplyHalo3NativeSwing(ctx,authored,recovered,false);
        assert(recovered[2].translation[1] == 0 && recovered[4].translation[1] == 0);
    }
    ++ctx.gripWeapon;
    BoneMatrix swapped[8]{};
    ApplyHalo3NativeSwing(ctx,authored,swapped,false);
    assert(swapped[2].translation[1]==0.f);
}
}
int main() {
    Check(NativeSwingAction::Sword);
    Check(NativeSwingAction::Heavy);
    Check(NativeSwingAction::Melee);
}
