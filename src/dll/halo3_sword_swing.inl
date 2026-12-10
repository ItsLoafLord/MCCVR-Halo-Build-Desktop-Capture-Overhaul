// A display-only pose for the primary sword. All native input and contact consumers
// have already read the tracked palette when this runs. The stereo cache stays unmodified.
struct SwordTriggerSample { uint32_t generation{}; uint64_t at{}; };
halo_ce::Snapshot<SwordTriggerSample> g_swordTrigger;
struct SwordRestPose {
    uint32_t generation{}, unit=UINT32_MAX, weapon=UINT32_MAX;
    int wrist=-1, count{};
    uint64_t space{}, frame{}, last{}, acquired{};
    bool ready{};
    weapon_animation::Pose idle{}, previousIdle{};
};
thread_local SwordRestPose g_swordRest;
std::atomic<unsigned> g_swordDraws{};

bool SwordBonePose(const BoneMatrix& matrix, weapon_animation::Pose& pose)
{
    if (!std::isfinite(matrix.scale) || matrix.scale <= 0.f || !NormalizedBasis(matrix,pose.rotation)) return false;
    std::copy_n(matrix.translation,3,pose.translation);
    return weapon_animation::Valid(pose);
}

void ApplyHalo3SwordSwing(const FpInterpolationContext& context, const BoneMatrix* authored)
{
    if (!g_config.native_sword_swing || context.player!=0 || context.slot!=0 || !context.valid ||
        context.standIn || !authored || context.count<=0 || context.count>64 ||
        context.wrist<0 || context.wrist>=context.count || context.cameraControl<0 ||
        context.cameraControl>=context.count || context.gripUnit==UINT32_MAX || context.gripWeapon==UINT32_MAX ||
        !g_fpStereoSolveScope.armed || g_fpStereoSolveScope.anatomicalTracking.handAlignment ||
        g_scopeRenderActive.load(std::memory_order_relaxed)) return;
    const uint64_t now=GetTickCount64();
    auto& rest=g_swordRest;
    if (!VR_PrimaryMeleeModel(GameTitle::Halo3,now).sword) {rest.ready=false;rest.acquired=0;return;}
    const auto& tracking=g_fpStereoSolveScope.anatomicalTracking;
    if (!tracking.serial || !tracking.referenceEpoch) return;
    if (rest.generation!=context.generation || rest.unit!=context.gripUnit || rest.weapon!=context.gripWeapon ||
        rest.wrist!=context.wrist || rest.count!=context.count || rest.space!=tracking.referenceEpoch ||
        now<rest.last || now-rest.last>150 || !rest.acquired) {
        rest={};
        rest.generation=context.generation;rest.unit=context.gripUnit;rest.weapon=context.gripWeapon;
        rest.wrist=context.wrist;rest.count=context.count;rest.space=tracking.referenceEpoch;rest.acquired=now;
    }
    rest.last=now;
    weapon_animation::Pose camera{}, wrist{};
    if (!SwordBonePose(authored[context.cameraControl],camera) || !SwordBonePose(authored[context.wrist],wrist)) return;
    const auto localWrist=weapon_animation::Relative(camera,wrist);
    SwordTriggerSample trigger{};
    const bool attack=g_swordTrigger.Read(trigger) && trigger.generation==context.generation &&
        trigger.at>=rest.acquired && trigger.at<=now && now-trigger.at<1000;
    if (!attack) {
        if (rest.frame!=tracking.serial) {
            // Keep the preceding real frame too, in case input arrives between the two eyes.
            rest.previousIdle=rest.idle;rest.idle=localWrist;
            rest.ready=rest.frame && now-rest.acquired>=150;
            rest.frame=tracking.serial;
        }
        return;
    }
    if (!rest.ready) return;
    const float weight=sword_swing::Weight(rest.previousIdle,localWrist,g_worldScale.load(),now-trigger.at);
    if (!(weight>.001f)) return;
    weapon_animation::Pose trackedWrist{};
    if (!SwordBonePose(g_fpPaletteScratch[context.wrist],trackedWrist)) return;
    // Express all animated arm and blade bones in the resting grip's frame, then place
    // that entire native swing at the tracked grip. Both eyes use the same idle pose.
    const auto restInPalette=weapon_animation::Compose(camera,rest.previousIdle);
    thread_local BoneMatrix draw[64];
    std::copy_n(g_fpPaletteScratch,context.count,draw);
    for (int i=0;i<context.count;++i) {
        if (i!=context.wrist && i!=context.elbow && i!=context.shoulder &&
            !(context.wristDescendants & (uint64_t{1}<<i)) &&
            !FpSourceIndexIsHeldObject(i,context.count,context.heldObjectStart,context.heldSources)) continue;
        weapon_animation::Pose native{}, tracked{}, result{};
        if (!SwordBonePose(authored[i],native) || !SwordBonePose(draw[i],tracked)) return;
        auto offset=weapon_animation::Relative(restInPalette,native);
        const float scale=g_fpPaletteScratch[context.wrist].scale / authored[context.wrist].scale;
        for (float& x:offset.translation) x*=scale;
        const auto target=weapon_animation::Compose(trackedWrist,offset);
        if (!sword_swing::Mix(tracked,target,weight,result)) return;
        std::copy_n(result.rotation,9,draw[i].rotation);
        std::copy_n(result.translation,3,draw[i].translation);
    }
    std::copy_n(draw,context.count,g_fpPaletteScratch);
    g_swordDraws.fetch_add(1,std::memory_order_relaxed);
}
