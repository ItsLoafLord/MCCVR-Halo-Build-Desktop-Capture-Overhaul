// Included in halo3_avatar_native after Block/Read. Keep all game reads here.
// Rust receives only copied positions and the previous pair's filter state.
#if HALOMCCVR_RUST_IK
void RememberShoulderRig(const uint8_t* model,uint32_t tag) {
    if(shoulderRig.unit==pair.seatUnit && shoulderRig.generation==pair.seatGeneration &&
       shoulderRig.tag==tag && shoulderRig.nonce+1==pair.nonce &&
       shoulderRig.left>=0 && shoulderRig.right>=0) {
        shoulderRig.nonce=pair.nonce;
        return;
    }
    // Store identity and indices only. Never retain a game pointer or a pose.
    ShoulderRig next{pair.seatUnit,pair.seatGeneration,tag,pair.nonce};
    __try {
        const auto* nodes=Block(model,0x34);
        if (nodes && Read<uint32_t>(model,0x30)==51 && tag!=UINT32_MAX) {
            int matched[std::size(g_halo3UpperNames)][2]{};
            int hands[2]{-1,-1};
            for (int i=0;i<51;++i) {
                const auto id=Read<uint32_t>(nodes,size_t(i)*0x60);
                if(id==UINT32_MAX) continue;
                for(size_t n=0;n<std::size(g_halo3UpperNames);++n)
                    for(int side=0;side<2;++side)
                        if(id==g_halo3UpperNames[n][side].id.load()) matched[n][side]=i+1;
                // Global hand names already identified by the H3 arm reader.
                if(id==0xA2) hands[0]=i;
                if(id==0xA6) hands[1]=i;
            }
            for(const auto& named:matched) if(named[0] && named[1]) {
                next.left=named[0]-1;
                next.right=named[1]-1;
                break;
            }
            // One root in the live parent table. An ambiguous root
            // still permits leveling the measured shoulder line.
            for(int i=0;i<51;++i) if(Read<int16_t>(nodes,size_t(i)*0x60+4)==-1) {
                if(next.root>=0) {next.root=-1;break;}
                next.root=i;
            }
            // Accept the hand-chain fallback only when the *whole* live
            // parent table matches the measured rig, including the fingers.
            if(next.left<0 || next.right<0) {
                bool match=hands[0]==19 && hands[1]==20;
                for(int i=0;match && i<51;++i)
                    match=Read<int16_t>(nodes,size_t(i)*0x60+4)==halo3_avatar::ChiefParents[i];
                if(match) { next.left=14; next.right=16; }
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { next.left=next.right=-1; }
    shoulderRig=next;
}

bool ReadShoulderPair(const ShoulderRig& rig,const uint8_t* biped,h3_upper::BodyInput& input,
                      h3_upper::V* root,bool& haveRoot,h3_upper::DrawOrigin& motion) {
    Halo3Matrix4x3 left{},right{};
    Halo3Matrix4x3* bank=nullptr;
    int count=0;
    if (g_halo3NodeBinding.load(std::memory_order_acquire)==
            static_cast<uint8_t>(Halo3NodeBindingState::Installed) &&
        g_halo3InterpolatedNodes && g_halo3InterpolatedNodes(int32_t(rig.unit),&bank,&count)) {
        if(!bank || count!=51) return false;
        left=bank[rig.left];
        right=bank[rig.right];
        if(root && rig.root>=0 && rig.root<count && Halo3MatrixValid(bank[rig.root])) {
            const auto drawn=bank[rig.root];
            *root=h3_upper::Read3(drawn.position);
            haveRoot=true;
            Halo3Matrix4x3 raw{};
            if(Halo3ReadRawNodeMatrix(const_cast<uint8_t*>(biped),rig.root,raw)) {
                // Use the same well-conditioned axis from both matrices.
                const bool useLeft=std::fabs(raw.left[2])<std::fabs(raw.forward[2]);
                motion=h3_upper::InterpolateOrigin(motion.point,h3_upper::Read3(raw.position),*root,
                    h3_upper::Read3(useLeft ? raw.left : raw.forward),
                    h3_upper::Read3(useLeft ? drawn.left : drawn.forward),input.scale);
            }
        }
    } else {
        auto* object=const_cast<uint8_t*>(biped);
        if(!Halo3ReadRawNodeMatrix(object,rig.left,left) ||
           !Halo3ReadRawNodeMatrix(object,rig.right,right)) return false;
        Halo3Matrix4x3 base{};
        if(root && rig.root>=0 && Halo3ReadRawNodeMatrix(object,rig.root,base) && Halo3MatrixValid(base)) {
            *root=h3_upper::Read3(base.position);
            haveRoot=true;
        }
        runtime.linkedRaw.fetch_add(1,std::memory_order_relaxed);
    }
    if(!Halo3MatrixValid(left) || !Halo3MatrixValid(right)) return false;
    input.left=h3_upper::Read3(left.position);
    input.right=h3_upper::Read3(right.position);
    return true;
}

const char* const upperReasons[]{"ready","waiting for local model","missing shoulder names",
    "tracking unavailable","model changed","missing live joints","invalid pose","joint read fault"};

unsigned BeginUpperBody(const uint8_t* biped,const void* camera,float x,float y,float scale) noexcept {
    const auto& rig=shoulderRig;
    if(!rig.nonce || rig.nonce+1!=pair.nonce || rig.unit!=pair.seatUnit ||
       rig.generation!=pair.seatGeneration) return 1;
    if(rig.left<0 || rig.right<0 || rig.left==rig.right) return 2;
    const auto& t=g_fpStereoSolveScope.anatomicalTracking;
    if(!camera || !g_fpStereoSolveScope.armed || !t.headValid || !t.serial ||
       !t.referenceEpoch || t.timeNs<=0 || t.locomotionBlocked) return 3;
    h3_upper::BodyInput input{};
    input.scale=scale;
    const bool lower=g_config.halo3_vr_legs;
    const bool upright=g_config.halo3_upright_torso || lower;
    h3_upper::DrawOrigin motion{};
    h3_upper::V root{},gaze{},cameraUp{};
    bool haveRoot=false;
    float viewZ=0.f;
    __try {
        const auto* model=Halo3LoadedTagDefinition(rig.tag);
        if(!model || Read<uint32_t>(model,8)!=0x1708080Eu ||
           Read<uint32_t>(model,0x30)!=51 || Read<uint32_t>(model,0x0C)!=8) return 4;
        std::memcpy(&motion.point,biped+kHalo3ObjectPositionOffset,sizeof(motion.point));
        if(!ReadShoulderPair(rig,biped,input,(upright || g_config.halo3_decoupled_hmd) ? &root : nullptr,haveRoot,motion)) return 5;
        std::memcpy(&input.eye,camera,sizeof(input.eye));
        // Same center forward vector as the stereo render loop, before IPD.
        std::memcpy(&gaze,static_cast<const uint8_t*>(camera)+0x0C,sizeof(gaze));
        std::memcpy(&cameraUp,static_cast<const uint8_t*>(camera)+0x18,sizeof(cameraUp));
        viewZ=gaze.z;
        if(!std::isfinite(viewZ)) return 6;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return 7; }
    input.forward={x,y,0.f};
    const auto origin=motion.point;
    input.dt=upperHistory.Interval(rig.unit,rig.generation,rig.tag,pair.nonce,t.referenceEpoch,t.timeNs);
    if(input.dt>0.f) {
        input.lastForward=upperHistory.forward;
        for(unsigned side=0;side<2;++side)
            if(upperHistory.solved[side]) pair.previousBend[side]=upperHistory.bend[side];
    }
    auto pose=h3_upper::mccvr_h3_body(input);
    if(!pose.valid) return 6;
    static thread_local h3_upper::HeadFollow fit{};
    const bool baseValid=g_baseCamValid.load(std::memory_order_acquire);
    const h3_upper::V base{g_baseCamX.load(),g_baseCamY.load(),g_baseCamZ.load()};
    float marker[3]{};
    const bool measured=baseValid &&
        Halo3HeadlessMarker(rig.unit,rig.generation,marker);
    const bool decoupled=g_config.halo3_decoupled_hmd;
    const auto fitted=fit.Step(base,h3_upper::Read3(marker),measured,pose.forward,scale,input.dt,
        {g_config.halo3_follow_head && !decoupled,g_config.halo3_head_smoothing,g_config.halo3_head_bob});
    static thread_local h3_upper::ViewTrim viewTrim{};
    const auto relative=h3_upper::SuitPose::Sub(origin,base);
    const bool anchorValid=baseValid && std::isfinite(relative.z) && std::hypot(relative.x,relative.y)<.40f*scale;
    // A missing bank fades the residual to zero instead of mixing raw
    // simulation steps into the decoupled eye. Preserve tracked lean and trim.
    const auto delta=viewTrim.Base(fitted,decoupled,input.dt,
        motion.valid && anchorValid ? relative : h3_upper::V{},scale);
    if(lower || decoupled)
        (motion.valid && anchorValid ? runtime.drawOrigins : runtime.originFallbacks)
            .fetch_add(1,std::memory_order_relaxed);
    const auto trim=viewTrim.Step(gaze,cameraUp,scale,input.dt,g_config.halo3_head_forward_cm,
                                  g_config.halo3_head_up_cm,g_config.halo3_look_down_cm);
    float radius=.035f;
    for(int eye=0;eye<2;++eye) {
        float offset[3]{},orientation[4]{};
        if(VR_GetEyeViewOffset(eye,offset,orientation))
            radius=(std::max)(radius,std::hypot(offset[0],offset[1],offset[2]));
    }
    // Keep camera calibration and heading history on the original lane.
    // Only the local render palette and arm anchors consume suit heading.
    const auto nativeHeading=pose.forward;
    static thread_local h3_upper::SuitHeading suitHeading{};
    static thread_local bool wasUpright=false,wasLower=false;
    const bool continuous=input.dt>0.f && upright==wasUpright && lower==wasLower;
    if(!continuous) {
        suitHeading={};
        pair.previousBend[0]=pair.previousBend[1]={};
    }
    wasUpright=upright;
    wasLower=lower;
    h3_upper::V hand{};
    if(lower && t.primaryAimValid) {
        const auto* q=t.primaryAimOrientation;
        const float dir[]{-2.f*(q[3]*q[1]+q[0]*q[2]), 2.f*(q[3]*q[0]-q[1]*q[2]),
                          2.f*(q[0]*q[0]+q[1]*q[1])-1.f};
        float world[3]{};
        if(shot_impact::TrackingDirToWorld(dir,g_gameYawRef,g_headYawRef,g_yawSign.load(),g_pitchSign.load(),world))
            hand=h3_upper::Read3(world);
    }
    static thread_local h3_upper::V lastOrigin{},velocity{};
    static thread_local bool hadDrawOrigin=false;
    const bool drawn=motion.valid && anchorValid;
    if(continuous && lower && drawn && hadDrawOrigin && scale>0.f) {
        const float inv=1.f/(input.dt*scale);
        const float vx=(origin.x-lastOrigin.x)*inv, vy=(origin.y-lastOrigin.y)*inv;
        // Filter only the movement bias. Never smooth tracked head motion.
        const float gain=input.dt/(.09f+input.dt);
        if(std::hypot(vx,vy)<60.f) {
            velocity.x+=gain*(vx-velocity.x);
            velocity.y+=gain*(vy-velocity.y);
        } else velocity={};
    } else velocity={};
    lastOrigin=origin;
    hadDrawOrigin=drawn;
    const h3_upper::V legForward{motion.cosine*x-motion.sine*y,motion.sine*x+motion.cosine*y,0.f};
    const auto facing=suitHeading.Step(gaze,viewTrim.heading,input.dt,hand,legForward,lower,decoupled,
        g_config.halo3_armor_speed,g_config.halo3_armor_deadzone_deg,
        velocity,g_config.halo3_leg_speed,g_config.halo3_leg_deadzone_deg);
    if(upright && pair.suit.Build(pose,input,delta,facing,haveRoot ? &root : nullptr)) {
        runtime.suitPairs.fetch_add(1,std::memory_order_relaxed);
        if(lower && suitHeading.valid && anchorValid) {
            pair.legs.pivot=origin;
            pair.legs.cosine=suitHeading.cosine;
            pair.legs.sine=suitHeading.sine;
            pair.legs.valid=1;
            runtime.legPairs.fetch_add(1,std::memory_order_relaxed);
        } else if(lower) runtime.legRefused.fetch_add(1,std::memory_order_relaxed);
    } else if(lower) runtime.legRefused.fetch_add(1,std::memory_order_relaxed);
    if(suitHeading.rear) runtime.rearPairs.fetch_add(1,std::memory_order_relaxed);
    const auto yaw=[](h3_upper::V dir) {
        return std::hypot(dir.x,dir.y)>.2f ? int(std::atan2(dir.y,dir.x)*57.29578f) : 999;
    };
    runtime.visorYaw.store(yaw(viewTrim.heading),std::memory_order_relaxed);
    runtime.viewYaw.store(yaw(gaze),std::memory_order_relaxed);
    runtime.handYaw.store(yaw(hand),std::memory_order_relaxed);
    runtime.nativeYaw.store(yaw(input.forward),std::memory_order_relaxed);
    runtime.hipsYaw.store(yaw(suitHeading.hips),std::memory_order_relaxed);
    runtime.armorYaw.store(yaw(facing),std::memory_order_relaxed);
    static thread_local bool blocked=false;
    const h3_upper::Armor armor{g_config.halo3_armor_forward_cm,g_config.halo3_armor_up_cm,
        g_config.halo3_armor_tilt_deg,g_config.halo3_armor_down_cm,uint32_t(g_config.halo3_armor_calibration)};
    pair.alignment=h3_upper::FitTorso(pose,input.eye,delta,scale,radius,viewZ,continuous && blocked,
                                      g_config.halo3_adaptive_chest,pair.suit.active!=0,trim,armor);
    if(!pair.alignment.active) {pair.legs={};return 6;}
    runtime.armorShiftMm.store(int(pair.alignment.shift.z*1000.f/scale),std::memory_order_relaxed);
    blocked=pair.alignment.frontBlocked!=0;
    if(blocked) runtime.frontHidden.fetch_add(1,std::memory_order_relaxed);
    runtime.frontMm.store(int(pair.alignment.frontClearance*1000.f),std::memory_order_relaxed);
    if(pair.alignment.hide) runtime.linkedHidden.fetch_add(1,std::memory_order_relaxed);
    if(measured) {
        const float along=((marker[0]-base.x)*nativeHeading.x+(marker[1]-base.y)*nativeHeading.y)/scale;
        const float height=(marker[2]-base.z)/scale;
        if(std::fabs(along)<1.f && std::fabs(height)<1.f) {
            runtime.headForwardMm.store(int(along*1000.f),std::memory_order_relaxed);
            runtime.headUpMm.store(int(height*1000.f),std::memory_order_relaxed);
            runtime.linkedMarkers.fetch_add(1,std::memory_order_relaxed);
        }
    }
    const auto applied=pair.alignment.eyeDelta;
    const auto flat=viewTrim.heading;
    runtime.eyeForwardMm.store(int((applied.x*flat.x+applied.y*flat.y)*1000.f/scale),std::memory_order_relaxed);
    runtime.eyeUpMm.store(int(applied.z*1000.f/scale),std::memory_order_relaxed);
    runtime.clearanceMm.store(int(pair.alignment.clearance*1000.f),std::memory_order_relaxed);
    pair.upperBody=pose;
    pair.upperDt=input.dt;
    pair.upperScale=scale;
    pair.linkedTag=rig.tag;
    upperHistory={rig.unit,rig.generation,rig.tag,pair.nonce,t.referenceEpoch,t.timeNs,nativeHeading,{},{}};
    return 0;
}
#endif
