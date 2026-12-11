struct SwordTriggerSample { uint32_t generation{}; uint64_t at{}; NativeSwingAction action{}; bool dual{}; };
halo_ce::Snapshot<SwordTriggerSample> g_swordTrigger;
struct SwordRestPose {
    uint32_t generation{}, unit=UINT32_MAX, weapon=UINT32_MAX;
    int wrist=-1, count{};
    uint64_t space{}, frame{}, last{}, acquired{};
    bool ready{};
    weapon_animation::Pose idle{}, previousIdle{}, leftIdle{}, previousLeftIdle{};
    bool leftValid{}, previousLeftValid{};
};
thread_local SwordRestPose g_swordRest;
std::atomic<unsigned> g_swordDraws{}, g_swordMarkerSwings{};

bool SwordBonePose(const BoneMatrix& matrix, weapon_animation::Pose& pose)
{
    if (!std::isfinite(matrix.scale) || matrix.scale <= 0.f || !NormalizedBasis(matrix,pose.rotation)) return false;
    std::copy_n(matrix.translation,3,pose.translation);
    return weapon_animation::Valid(pose);
}

void ApplyHalo3NativeSwing(const FpInterpolationContext& context, const BoneMatrix* authored, BoneMatrix* palette, bool markers)
{
    if ((!g_config.native_sword_swing && !g_config.native_heavy_swing && !g_config.native_melee_swing && !g_config.heavy_auto_support_hand) || context.player!=0 || context.slot!=0 || !context.valid ||
        context.standIn || !authored || context.count<=0 || context.count>64 ||
        context.wrist<0 || context.wrist>=context.count || context.cameraControl<0 ||
        context.cameraControl>=context.count || context.gripUnit==UINT32_MAX || context.gripWeapon==UINT32_MAX ||
        !palette ||
        g_scopeRenderActive.load(std::memory_order_relaxed)) return;
    const uint64_t now=GetTickCount64();
    auto& rest=g_swordRest;
    const auto held=VR_PrimaryMeleeModel(GameTitle::Halo3,now);
    if (markers && !held.sword) return;
    const bool heavy=held.melee && !held.sword;
    const bool seat=heavy && g_config.heavy_auto_support_hand && !markers;
    if (!seat && !g_config.native_melee_swing && !(held.sword && g_config.native_sword_swing) &&
        !(heavy && g_config.native_heavy_swing)) { rest={}; return; }
    VrContactTrackingSnapshot current{};
    if (!g_fpStereoSolveScope.armed && !VR_GetContactTrackingSnapshot(current)) return;
    const auto& tracking=g_fpStereoSolveScope.armed ? g_fpStereoSolveScope.anatomicalTracking : current;
    if (!tracking.serial || !tracking.referenceEpoch || tracking.handAlignment) return;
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
    weapon_animation::Pose left{};
    const bool haveLeft=context.lWrist>=0 && context.lWrist<context.count && SwordBonePose(authored[context.lWrist],left);
    if (haveLeft) left=weapon_animation::Relative(camera,left);
    const bool attack=g_swordTrigger.Read(trigger) && trigger.generation==context.generation &&
        trigger.at>=rest.acquired && trigger.at<=now && now-trigger.at<1000 &&
        ((trigger.action==NativeSwingAction::Melee && g_config.native_melee_swing) ||
         (trigger.action==NativeSwingAction::Sword && held.sword && g_config.native_sword_swing) ||
         (trigger.action==NativeSwingAction::Heavy && heavy && g_config.native_heavy_swing));
    if (!attack && rest.frame!=tracking.serial) {
        rest.previousIdle=rest.idle;rest.idle=localWrist;
        rest.previousLeftIdle=rest.leftIdle;rest.previousLeftValid=rest.leftValid;
        rest.leftIdle=left;rest.leftValid=haveLeft;
        rest.ready=rest.frame && now-rest.acquired>=150;
        rest.frame=tracking.serial;
    }
    float weight=0;
    if (attack && rest.ready) {
        const int duration = trigger.action == NativeSwingAction::Sword ? g_config.sword_swing_ms : 1000;
        weight = sword_swing::Weight(rest.previousIdle, localWrist, g_worldScale.load(), now-trigger.at, duration);
        if (trigger.action==NativeSwingAction::Melee && !trigger.dual && haveLeft && rest.previousLeftValid)
            weight=std::max(weight,sword_swing::Weight(rest.previousLeftIdle,left,g_worldScale.load(),now-trigger.at));
    }
    if (weight<=.001f && !seat) return;
    weapon_animation::Pose trackedWrist{};
    if (!SwordBonePose(palette[context.wrist],trackedWrist)) return;
    // Express all animated arm and blade bones in the resting grip's frame, then place
    // that entire native swing at the tracked grip. Both eyes use the same idle pose.
    const auto restInPalette=weight>.001f ? weapon_animation::Compose(camera,rest.previousIdle) : wrist;
    thread_local BoneMatrix draw[64];
    std::copy_n(palette,context.count,draw);
    for (int i=0;i<context.count;++i) {
        const bool support=haveLeft && (i==context.lWrist || i==context.lElbow || i==context.lShoulder ||
            (context.lWristDescendants & (uint64_t{1}<<i)));
        const bool carrier=i==context.wrist || i==context.elbow || i==context.shoulder ||
            (context.wristDescendants & (uint64_t{1}<<i)) ||
            FpSourceIndexIsHeldObject(i,context.count,context.heldObjectStart,context.heldSources);
        const bool animateSupport=support && (seat || (!trigger.dual && trigger.action!=NativeSwingAction::Sword));
        if (weight<=.001f && !support) continue;
        if (!markers && !carrier && !animateSupport) continue;
        weapon_animation::Pose native{}, tracked{}, result{};
        if (!SwordBonePose(authored[i],native) || !SwordBonePose(draw[i],tracked)) return;
        // With the support hand seated, keep its authored relation to the
        // current shaft during both halves of the blend.
        auto offset=weapon_animation::Relative(restInPalette,native);
        const float scale=palette[context.wrist].scale / authored[context.wrist].scale;
        for (float& x:offset.translation) x*=scale;
        const auto target=weapon_animation::Compose(trackedWrist,offset);
        if (seat && support && !carrier) {
            auto seated=weapon_animation::Relative(wrist,native);
            for (float& x:seated.translation) x*=scale;
            tracked=weapon_animation::Compose(trackedWrist,seated);
        }
        if (!sword_swing::Mix(tracked,target,weight,result)) return;
        std::copy_n(result.rotation,9,draw[i].rotation);
        std::copy_n(result.translation,3,draw[i].translation);
    }
    std::copy_n(draw,context.count,palette);
    if (weight>.001f) (markers ? g_swordMarkerSwings : g_swordDraws).fetch_add(1,std::memory_order_relaxed);
}
