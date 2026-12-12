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
                      h3_upper::V* root,bool& haveRoot) {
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
            *root=h3_upper::Read3(bank[rig.root].position);
            haveRoot=true;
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
    const bool upright=g_config.halo3_upright_torso;
    h3_upper::V root{},gaze{},cameraUp{};
    bool haveRoot=false;
    float viewZ=0.f;
    __try {
        const auto* model=Halo3LoadedTagDefinition(rig.tag);
        if(!model || Read<uint32_t>(model,8)!=0x1708080Eu ||
           Read<uint32_t>(model,0x30)!=51 || Read<uint32_t>(model,0x0C)!=8) return 4;
        if(!ReadShoulderPair(rig,biped,input,upright ? &root : nullptr,haveRoot)) return 5;
        std::memcpy(&input.eye,camera,sizeof(input.eye));
        // Same center forward vector as the stereo render loop, before IPD.
        std::memcpy(&gaze,static_cast<const uint8_t*>(camera)+0x0C,sizeof(gaze));
        std::memcpy(&cameraUp,static_cast<const uint8_t*>(camera)+0x18,sizeof(cameraUp));
        viewZ=gaze.z;
        if(!std::isfinite(viewZ)) return 6;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return 7; }
    input.forward={x,y,0.f};
    input.scale=scale;
    input.dt=upperHistory.Interval(rig.unit,rig.generation,rig.tag,pair.nonce,t.referenceEpoch,t.timeNs);
    if(input.dt>0.f) {
        input.lastForward=upperHistory.forward;
        for(unsigned side=0;side<2;++side)
            if(upperHistory.solved[side]) pair.previousBend[side]=upperHistory.bend[side];
    }
    auto pose=h3_upper::mccvr_h3_body(input);
    if(!pose.valid) return 6;
    static thread_local h3_upper::HeadFollow fit{};
    const h3_upper::V base{g_baseCamX.load(),g_baseCamY.load(),g_baseCamZ.load()};
    float marker[3]{};
    const bool measured=g_baseCamValid.load(std::memory_order_acquire) &&
        Halo3HeadlessMarker(rig.unit,rig.generation,marker);
    const bool decoupled=g_config.halo3_decoupled_hmd;
    const auto fitted=fit.Step(base,h3_upper::Read3(marker),measured,pose.forward,scale,input.dt,
        {g_config.halo3_follow_head && !decoupled,g_config.halo3_head_smoothing,g_config.halo3_head_bob});
    static thread_local h3_upper::ViewTrim viewTrim{};
    const auto delta=viewTrim.Base(fitted,decoupled,input.dt);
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
    static thread_local bool wasUpright=false;
    const bool continuous=input.dt>0.f && upright==wasUpright;
    if(!continuous) {
        suitHeading={};
        pair.previousBend[0]=pair.previousBend[1]={};
    }
    wasUpright=upright;
    if(upright && pair.suit.Build(pose,input,delta,suitHeading.Step(gaze,nativeHeading,input.dt),
                                  haveRoot ? &root : nullptr))
        runtime.suitPairs.fetch_add(1,std::memory_order_relaxed);
    static thread_local bool blocked=false;
    pair.alignment=h3_upper::FitTorso(pose,input.eye,delta,scale,radius,viewZ,continuous && blocked,
                                      g_config.halo3_adaptive_chest,pair.suit.active,trim);
    blocked=pair.alignment.frontBlocked;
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
