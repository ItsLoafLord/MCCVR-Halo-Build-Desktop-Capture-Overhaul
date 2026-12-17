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

// Joint reads have their own fault boundary. A missing probe cannot
// invalidate the eye, the arm solve or the normal leg correction.
static void CaptureLegProbes(const uint8_t* nodes,const Halo3Matrix4x3* bank) noexcept {
    __try {
        for(unsigned i=0;i<51;++i)
            if(Read<int16_t>(nodes,i*0x60+4)!=halo3_avatar::ChiefParents[i]) return;
        for(unsigned j=0;j<jointCount;++j) {
            const unsigned node=legNodes[j];
            const auto inv=Read<halo3_avatar::Matrix>(nodes,node*0x60+kHalo3RenderModelNodeInverseOffset);
            halo3_avatar::Matrix world{},bind{};
            std::memcpy(&world,&bank[node],sizeof(world));
            auto& probe=pair.probes[j];
            if(!Halo4InvertFloatingTransform(inv,bind) ||
               !Halo4ComposeFloatingTransforms(world,inv,probe.skin)) continue;
            probe.bind=h3_upper::Read3(bind.translation);
            pair.sample.available|=1u<<j;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { pair.sample.available=0; }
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
            // The bind inverse maps model axes into root space. Composing it
            // with the rendered root removes the skeleton's local bone axes.
            if(pair.chestOnly && rig.root==0) {
                const auto* definition=Halo3LoadedTagDefinition(rig.tag);
                const auto* nodes=definition ? Block(definition,0x34) : nullptr;
                if(nodes && Read<int16_t>(nodes,4)==-1) {
                    const auto inv=Read<halo3_avatar::Matrix>(nodes,kHalo3RenderModelNodeInverseOffset);
                    halo3_avatar::Matrix world{},skin{};
                    static_assert(sizeof(world)==sizeof(drawn));
                    std::memcpy(&world,&drawn,sizeof(world));
                    if(Halo4ComposeFloatingTransforms(world,inv,skin)) {
                        pair.rootForward=h3_upper::Read3(skin.rotation);
                        pair.rootLeft=h3_upper::Read3(skin.rotation+3);
                        pair.rootSkin=skin;
                        pair.bindReady=true;
                        CaptureLegProbes(nodes,bank);
                    }
                }
            }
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

// Take one snapshot before asking for arms. A failed shoulder read still
// leaves any measured locomotion available to the independent eye.
void PrepareDrawBank(const uint8_t* biped,float scale) noexcept {
    __try {
        pair.simulation=Read<h3_upper::V>(biped,kHalo3ObjectPositionOffset);
        pair.floorReady=std::isfinite(pair.simulation.x+pair.simulation.y+pair.simulation.z);
    } __except(EXCEPTION_EXECUTE_HANDLER) { return; }
    const auto& rig=shoulderRig;
    if(!rig.nonce || rig.nonce+1!=pair.nonce || rig.unit!=pair.seatUnit ||
       rig.generation!=pair.seatGeneration || rig.left<0 || rig.right<0 ||
       rig.left>=51 || rig.right>=51 || rig.left==rig.right) return;
    __try {
        const auto* model=Halo3LoadedTagDefinition(rig.tag);
        if(!model || Read<uint32_t>(model,8)!=0x1708080Eu ||
           Read<uint32_t>(model,0x30)!=51 || Read<uint32_t>(model,0x0C)!=8) return;
        pair.motion.point=pair.simulation;
        pair.bank.scale=scale;
        pair.bankReady=ReadShoulderPair(rig,biped,pair.bank,&pair.root,pair.rootReady,pair.motion);
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        pair.motion={}; pair.bankReady=pair.rootReady=pair.bindReady=false;
    }
}

// Same validated read-only stance source used by physical crouch. A
// negative result requests native vertical motion for this pair.
static float LocalStanceDrop(const uint8_t* biped) noexcept {
    const auto generation=g_halo3RuntimeGeneration.load(std::memory_order_acquire);
    if(!biped || !generation || g_halo3CrouchCameraGeneration.load()!=generation) return -1.f;
    __try {
        float drop=0;
        const auto* def=Halo3LoadedTagDefinition(Read<uint32_t>(biped));
        if(Halo3PhysicalCrouchReduction(biped,def,drop)) return drop;
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
    return -1.f;
}

// A carried support item uses a third-person director. Retain only the
// verified on-foot standing height, never the director's chase distance.
struct LocalHeight {
    uint32_t unit{},generation{};
    float scale{},metres{};
};
static thread_local LocalHeight onFootHeight{};

// Keep the vertical filter warm across a pickup/drop for the same biped.
// This cache contains locomotion only, never the director or headset pose.
static h3_upper::Travel BodyTravel(h3_upper::V raw,float scale,uint64_t epoch,int64_t now) noexcept {
    static thread_local h3_upper::Travel travel{};
    static thread_local h3_upper::History previous{};
    static thread_local float units{};
    const float dt=units==scale ? previous.Interval(pair.seatUnit,pair.seatGeneration,0,pair.nonce,epoch,now) : 0.f;
    previous={pair.seatUnit,pair.seatGeneration,0,pair.nonce,epoch,now,{},{},{}};
    units=scale;
    travel=h3_upper::mccvr_h3_travel(travel,raw,scale,dt);
    return travel;
}

bool CarriedIndependentEye(const uint8_t* body,uint32_t unit,uint32_t generation,
                           uint32_t item,const void* camera,float* output,bool measured) noexcept {
    if(!camera || !g_baseCamValid.load(std::memory_order_acquire)) return false;
    const float scale=g_worldScale.load(std::memory_order_relaxed);
    if(!(scale>=.01f && scale<=10.f)) return false;
    const auto raw=Read<h3_upper::V>(body,kHalo3ObjectPositionOffset);
    const auto marker=measured ? h3_upper::Read3(output) : h3_upper::V{};
    const auto eye=Read<h3_upper::V>(camera);
    const auto gaze=Read<h3_upper::V>(camera,0x0C);
    const auto up=Read<h3_upper::V>(camera,0x18);
    const h3_upper::V base{g_baseCamX.load(),g_baseCamY.load(),g_baseCamZ.load()};
    const bool locked=g_config.horizontal_body_lock;
    const auto lean=h3_upper::CarryLean(h3_upper::SuitPose::Sub(eye,base),locked);
    const float drop=LocalStanceDrop(body);
    if(!std::isfinite(raw.x+raw.y+raw.z+gaze.x+gaze.y+gaze.z+up.x+up.y+up.z) ||
       !(h3_upper::SuitPose::Dot(gaze,gaze)>.5f) ||
       !(h3_upper::SuitPose::Dot(lean,lean)<scale*scale) || !(drop>=0 && drop<=1.2f*scale)) return false;
    static thread_local h3_upper::History history{};
    static thread_local h3_upper::ViewTrim trim{};
    static thread_local float units{},standing{};
    const auto epoch=g_fpStereoSolveScope.anatomicalTracking.referenceEpoch;
    const int64_t now=int64_t(pair.timeUs)*1000;
    const float dt=units==scale ? history.Interval(unit,generation,item,pair.nonce,epoch,now) : 0.f;
    if(!dt) {
        const auto& h=onFootHeight;
        // Standing height belongs to the local biped, not the recentered
        // tracking space. Never carry a world position across the reset.
        const bool same=h.unit==unit && h.generation==generation && h.scale==scale;
        if(!same && !measured) return false;
        standing=same ? h.metres : (marker.z-raw.z+drop)/scale;
        if(!(standing>.5f && standing<3.5f)) return false;
        trim={};
    }
    pair.seatUnit=unit;
    pair.seatGeneration=generation;
    PrepareDrawBank(body,scale);
    const auto travel=BodyTravel(raw,scale,epoch,now);
    if(!travel.live) return false;
    trim.Step(gaze,up,scale,dt,g_config.halo3_head_forward_cm,
              g_config.halo3_head_up_cm,g_config.halo3_look_down_cm);
    auto anchor=h3_upper::CarryOrigin(travel.position,pair.motion);
    pair.animationEpoch=epoch;
    pair.animationScale=scale;
    anchor.z+=standing*scale-drop;
    const auto point=h3_upper::EyePoint(anchor,lean,trim.offset);
    if(!std::isfinite(point.x+point.y+point.z)) return false;
    // Mesh history follows locomotion only. Looking or leaning must not
    // drag the gun and hands through the eye.
    units=scale;
    history={unit,generation,item,pair.nonce,epoch,now,{},{},{}};
    h3_upper::Write3(pair.eyeOrigin,anchor);
    if(locked) runtime.carryLocked.fetch_add(1,std::memory_order_relaxed);
    if(pair.motion.valid) runtime.carryRendered.fetch_add(1,std::memory_order_relaxed);
    h3_upper::Write3(output,point);
    return true;
}

// Only consume the verified local MP skeleton from the preceding pair.
// The carried pose filter spans 33 ms. Hold a clearance decision over
// that window to keep the native animation from flickering through an eye.
static void CheckCarriedClearance(uint32_t unit,uint32_t generation,const float* origin) noexcept {
    const auto& rig=shoulderRig;
    if(!rig.nonce || rig.nonce+1!=pair.nonce || rig.unit!=unit || rig.generation!=generation ||
       !g_halo3InterpolatedNodes || g_halo3NodeBinding.load(std::memory_order_acquire)!=
            static_cast<uint8_t>(Halo3NodeBindingState::Installed)) return;
    __try {
        const auto* def=Halo3LoadedTagDefinition(rig.tag);
        if(!def || Read<uint32_t>(def,8)!=0x1708080Eu || Read<uint32_t>(def,0x30)!=51 ||
           Read<uint32_t>(def,0x0C)!=8) return;
        const auto* nodes=Block(def,0x34);
        if(!nodes) return;
        for(unsigned i=0;i<51;++i)
            if(Read<int16_t>(nodes,i*0x60+4)!=halo3_avatar::ChiefParents[i]) return;
        Halo3Matrix4x3* bank=nullptr;
        int count=0;
        if(!g_halo3InterpolatedNodes(int32_t(unit),&bank,&count) || !bank || count!=51) return;
        const float scale=g_worldScale.load(std::memory_order_relaxed);
        if(!(scale>=.01f && scale<=10.f)) return;
        const auto eye=h3_upper::SuitPose::Sub(h3_upper::Read3(origin),h3_upper::Read3(pair.carriedOffset));
        h3_upper::V chain[2][3]{};
        for(unsigned side=0;side<2;++side) for(unsigned j=0;j<3;++j) {
            const auto& node=bank[j==0 ? 14+2*side : j==1 ? 17+side : 19+side];
            if(!Halo3MatrixValid(node)) return;
            chain[side][j]=h3_upper::Read3(node.position);
        }
        static thread_local uint64_t last{},armUntil{},chestUntil{};
        static thread_local uint32_t owner{},item{},gen{};
        if(last+1!=pair.nonce || owner!=unit || gen!=generation || item!=pair.carriedWeapon)
            armUntil=chestUntil=0;
        last=pair.nonce;owner=unit;gen=generation;item=pair.carriedWeapon;
        for(const auto& arm:chain)
            if(h3_upper::NearEye(eye,arm[0],arm[1],.18f*scale) ||
               h3_upper::NearEye(eye,arm[1],arm[2],.15f*scale)) armUntil=pair.timeUs+50000;
        if(h3_upper::NearEye(eye,chain[0][0],chain[1][0],.20f*scale)) chestUntil=pair.timeUs+50000;
        pair.clipArms=pair.timeUs<armUntil;
        pair.clipChest=pair.timeUs<chestUntil;
        if(pair.clipArms || pair.clipChest) runtime.carryOccluded.fetch_add(1,std::memory_order_relaxed);
    } __except(EXCEPTION_EXECUTE_HANDLER) { runtime.carryReject[8].fetch_add(1,std::memory_order_relaxed); }
}

// Use a separate clock from arm IK. The headset and calibration stay live
// through a missing model, invalid wrist or failed chest fit.
bool PrepareOnFoot(const uint8_t* biped,const void* camera,float scale,float* output,bool decoupled) noexcept {
    if(!camera || !output || !(scale>=.01f && scale<=10.f)) return false;
    const auto eye=Read<h3_upper::V>(camera);
    const auto gaze=Read<h3_upper::V>(camera,0x0C);
    const auto up=Read<h3_upper::V>(camera,0x18);
    if(!std::isfinite(eye.x+eye.y+eye.z+gaze.x+gaze.y+gaze.z+up.x+up.y+up.z) ||
       !(h3_upper::SuitPose::Dot(gaze,gaze)>.5f)) return false;
    static thread_local h3_upper::History history{};
    static thread_local h3_upper::ViewTrim trim{};
    static thread_local h3_upper::EyeAnchor anchor{};
    const auto mode=h3_upper::SelectMotion(decoupled,g_config.halo3_camera_motion);
    const bool observeOnly=!decoupled && !g_config.halo3_vr_legs;
    const unsigned historyTag=unsigned(mode) | (g_config.halo3_vr_legs ? 4u : 0u);
    static thread_local float units{};
    const auto epoch=g_fpStereoSolveScope.anatomicalTracking.referenceEpoch;
    const int64_t now=int64_t(Sight_NowUs())*1000;
    const float dt=units==scale ?
        history.Interval(pair.seatUnit,pair.seatGeneration,historyTag,pair.nonce,epoch,now) : 0.f;
    if(!dt) trim={};
    units=scale;
    history={pair.seatUnit,pair.seatGeneration,historyTag,pair.nonce,epoch,now,{},{},{}};
    PrepareDrawBank(biped,scale);
    const h3_upper::V base{g_baseCamX.load(),g_baseCamY.load(),g_baseCamZ.load()};
    const bool ready=pair.floorReady && g_baseCamValid.load(std::memory_order_acquire);
    // Coupled comparison data must not seed the turret's travel or height.
    static thread_local h3_upper::Travel observed{};
    if(observeOnly) observed=ready ? h3_upper::mccvr_h3_travel(observed,pair.simulation,scale,dt)
                                  : h3_upper::Travel{};
    const auto travel=observeOnly ? observed :
        ready ? BodyTravel(pair.simulation,scale,epoch,now) : h3_upper::Travel{};
    // InterpolateOrigin already subtracts the raw pelvis offset. Keep its
    // native XY timing and axes. Filter only floor height for elevation.
    auto& motion=pair.motion;
    const bool native=motion.valid && ready;
    if(!native) motion=h3_upper::DrawOrigin{pair.simulation};
    motion.valid=native;
    if(travel.live) motion.point.z=travel.position.z;
    trim.Step(gaze,up,scale,dt,g_config.halo3_head_forward_cm,
              g_config.halo3_head_up_cm,g_config.halo3_look_down_cm);
    if(mode==h3_upper::CameraMotion::NativeZ || mode==h3_upper::CameraMotion::Build102) {
        trim.correction=anchor.Step(motion,base,scale,dt);
        if(!native || anchor.missing>0.f) runtime.anchorRejected.fetch_add(1,std::memory_order_relaxed);
        if(anchor.recovering && native && !anchor.missing)
            runtime.anchorEasing.fetch_add(1,std::memory_order_relaxed);
    } else trim.correction={};
    static thread_local h3_upper::Elevation elevation{};
    const float drop=(travel.live || observeOnly) ? LocalStanceDrop(biped) : -1.f;
    elevation=travel.live ? h3_upper::mccvr_h3_elevation(elevation,travel.raw.z,
        travel.position.z,base.z,drop,scale,dt) : h3_upper::Elevation{};
    pair.elevation=elevation;
    if(!observeOnly && elevation.stance && drop>=0.f)
        onFootHeight={pair.seatUnit,pair.seatGeneration,scale,elevation.standing};
    // Elevation still supplies phase diagnostics and the optional VR hip
    // rig. Native movement and native height never feed it into the eye.
    trim.correction=h3_upper::EyeCorrection(mode,trim.correction,elevation.correction);
    pair.sample.cameraMotion=mode;
    pair.sample.cameraApplied=decoupled;
    pair.sample.candidateZ=elevation.correction;
    pair.sample.phase=elevation.phase;
    pair.sample.stance=elevation.stance && drop>=0.f;
    pair.sample.floorZ=travel.raw.z;
    pair.sample.raw=travel.raw;
    pair.sample.twoHand=g_fpStereoSolveScope.twoHandAimActive;
    pair.sample.renderZ=elevation.rendered;
    pair.sample.dropZ=drop;
    const auto point=h3_upper::EyePoint(eye,trim.correction,trim.offset);
    if(!std::isfinite(point.x+point.y+point.z)) return false;
    pair.view=trim;
    pair.prepared=true;
    pair.independent=decoupled;
    pair.sample.decoupled=decoupled;
    pair.sample.gunBody=g_config.halo3_vr_legs && g_config.halo3_gun_body;
    pair.sample.nonce=pair.nonce;
    pair.sample.unit=pair.seatUnit;
    pair.sample.generation=pair.seatGeneration;
    pair.sample.scale=scale;
    pair.sample.epoch=epoch;
    pair.sample.eye=decoupled ? point : eye;
    pair.poseClock=[]() -> uint64_t {return Sight_NowUs();};
    pair.sample.viewUs=pair.poseClock();
    pair.sample.dt=dt;
    pair.sample.tracked=eye;
    pair.sample.base=base;
    pair.sample.origin=motion.point;
    pair.sample.trim=decoupled ? trim.offset : h3_upper::V{};
    pair.sample.anchor=trim.correction;
    pair.sample.drawn=motion.valid;
    if(decoupled) h3_upper::Write3(output,point);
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
        if(pair.prepared) {
            if(!pair.bankReady) return 5;
            motion=pair.motion;
            input=pair.bank;
            root=pair.root;
            haveRoot=pair.rootReady;
        } else {
            std::memcpy(&motion.point,biped+kHalo3ObjectPositionOffset,sizeof(motion.point));
            if(!ReadShoulderPair(rig,biped,input,upright ? &root : nullptr,haveRoot,motion)) return 5;
        }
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
    static thread_local h3_upper::ViewTrim followTrim{};
    const bool usePrepared=pair.prepared && (pair.independent || lower);
    auto& viewTrim=usePrepared ? pair.view : followTrim;
    const auto relative=h3_upper::SuitPose::Sub(origin,base);
    // Validate the local body separately from the tighter eye correction.
    // A momentary 40 cm camera mismatch must not remove the leg transform.
    const bool anchorValid=baseValid && std::isfinite(relative.z) &&
        std::hypot(relative.x,relative.y)<.8f*scale;
    auto delta=pair.independent ? viewTrim.correction :
        viewTrim.Base(fitted,false,input.dt,{},scale);
    if(usePrepared && !pair.independent) {
        // Bound jumps in the original camera fit too. Its target remains
        // the native fit, never the independent player origin.
        static thread_local h3_upper::EyeAnchor coupledFit{};
        const auto smooth=coupledFit.Step({delta,1,0,true},{},scale,pair.sample.dt,
                                          h3_upper::EyeAnchor::Mode::CoupledFit);
        delta.x=smooth.x;delta.y=smooth.y;
        if(coupledFit.recovering) runtime.anchorEasing.fetch_add(1,std::memory_order_relaxed);
    }
    if(lower || decoupled)
        (motion.valid && anchorValid ? runtime.drawOrigins : runtime.originFallbacks)
            .fetch_add(1,std::memory_order_relaxed);
    const auto trim=usePrepared ? pair.view.offset :
        viewTrim.Step(gaze,cameraUp,scale,input.dt,g_config.halo3_head_forward_cm,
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
    const bool gun=lower && g_config.halo3_gun_body;
    static thread_local bool wasUpright=false,wasLower=false,wasIndependent=false,wasGun=false;
    const bool continuous=input.dt>0.f && upright==wasUpright && lower==wasLower && wasIndependent==decoupled && wasGun==gun;
    wasGun=gun;
    wasIndependent=decoupled;
    if(!continuous) {
        suitHeading={};
        pair.previousBend[0]=pair.previousBend[1]={};
    }
    wasUpright=upright;
    wasLower=lower;
    h3_upper::V hand{};
    if((lower || pair.prepared) && t.primaryAimValid) {
        const auto* q=t.primaryAimOrientation;
        const float dir[]{-2.f*(q[3]*q[1]+q[0]*q[2]), 2.f*(q[3]*q[0]-q[1]*q[2]),
                          2.f*(q[0]*q[0]+q[1]*q[1])-1.f};
        float world[3]{};
        if(shot_impact::TrackingDirToWorld(dir,g_gameYawRef,g_headYawRef,g_yawSign.load(),g_pitchSign.load(),world))
            hand=h3_upper::Read3(world);
    }
    pair.sample.pitch=hand.z;
    pair.sample.hand=hand;
    // The hand sample is diagnostic only. Camera selection never steers the suit.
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
    // Keep the last hip heading on takeoff. Head rotation still advances
    // through the normal dead zone. Ease movement bias back on landing.
    auto bias=velocity;
    if(pair.prepared) {
        const float grounded=1.f-pair.elevation.weight;
        bias.x*=grounded;
        bias.y*=grounded;
    }
    const auto facing=suitHeading.Step(gaze,viewTrim.heading,input.dt,{},legForward,lower,true,
        gun ? g_config.halo3_gun_armor_speed : g_config.halo3_armor_speed,
        gun ? g_config.halo3_gun_armor_deadzone_deg : g_config.halo3_armor_deadzone_deg,
        bias,gun ? g_config.halo3_gun_leg_speed : g_config.halo3_leg_speed,
        gun ? g_config.halo3_gun_leg_deadzone_deg : g_config.halo3_leg_deadzone_deg,gun);
    pair.sample.hips=suitHeading.hips;
    if(upright && pair.suit.Build(pose,input,delta,facing,haveRoot ? &root : nullptr)) {
        runtime.suitPairs.fetch_add(1,std::memory_order_relaxed);
        if(lower && suitHeading.valid && anchorValid) {
            pair.legs.pivot=origin;
            pair.legs.cosine=suitHeading.cosine;
            pair.legs.sine=suitHeading.sine;
            pair.legs.valid=1;
            if(pair.prepared && pair.bindReady && haveRoot && (drawn || pair.floorReady)) {
                pair.pelvis=h3_upper::mccvr_h3_pelvis(root,pair.rootForward,pair.rootLeft,
                                                    origin,suitHeading.hips,scale);
                // Carry the takeoff height in the same tick frame as the
                // eye. Preserve deliberate crouch and blend back to gait.
                static thread_local uint64_t lastLegPair{};
                static thread_local float standingHip{};
                if(pair.pelvis.active && pair.elevation.live) {
                    const float floorZ=pair.elevation.rendered;
                    const float drop=pair.sample.stance ? pair.sample.dropZ : 0.f;
                    const float height=root.z-floorZ+drop;
                    if(!continuous || !(pair.sample.dt>0) || lastLegPair+1!=pair.nonce ||
                       !pair.elevation.phase) standingHip=height;
                    const float target=floorZ+standingHip-drop;
                    pair.pelvis.center.z=root.z+(target-root.z)*pair.elevation.weight;
                    lastLegPair=pair.nonce;
                }
                pair.sample.pelvis=pair.pelvis.active!=0;
                pair.sample.source=root;
                pair.sample.target=pair.pelvis.center;
            }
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
    const float stanceDrop=pair.prepared ? pair.sample.dropZ : LocalStanceDrop(biped);
    pair.alignment=h3_upper::FitTorso(pose,input.eye,delta,scale,radius,viewZ,continuous && blocked,
                                      g_config.halo3_adaptive_chest,pair.suit.active!=0,trim,armor,stanceDrop);
    if(!pair.alignment.active) {pair.legs={};pair.pelvis={};pair.sample.pelvis=false;return 6;}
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
    if(pair.prepared && !pair.independent) {
        pair.sample.cameraApplied=true;
        pair.sample.eye=h3_upper::EyePoint(input.eye,applied,{});
        pair.sample.anchor=delta;
        pair.sample.trim=trim;
    }
    const auto flat=viewTrim.heading;
    runtime.eyeForwardMm.store(int((applied.x*flat.x+applied.y*flat.y)*1000.f/scale),std::memory_order_relaxed);
    runtime.eyeUpMm.store(int(applied.z*1000.f/scale),std::memory_order_relaxed);
    runtime.clearanceMm.store(int(pair.alignment.clearance*1000.f),std::memory_order_relaxed);
    if(!lower && pair.prepared && drawn && pair.bindReady && pair.sample.available &&
       pair.suit.active && pair.armorOnly) {
        pair.nativeAnimation=true;
        pair.timeUs=pair.sample.viewUs;
        pair.animationEpoch=pair.sample.epoch;
        pair.animationScale=scale;
        h3_upper::Write3(pair.eyeOrigin,origin);
        pair.sample.shoulder[0]=input.left;
        pair.sample.shoulder[1]=input.right;
        pair.sample.plate=pair.alignment.Bend(pair.suit.Transform(
            {(input.left.x+input.right.x)*.5f,(input.left.y+input.right.y)*.5f,
             (input.left.z+input.right.z)*.5f},true));
        pair.sample.nativeAnimation=true;
        const bool legacy=pair.sample.cameraMotion==h3_upper::CameraMotion::Build102;
        pair.sample.legMode=legacy ? g_config.halo3_leg_smoothing_mode : 0;
        pair.sample.legStrength=legacy ? g_config.halo3_leg_smoothing_strength : 0;
    }
    pair.upperBody=pose;
    pair.upperDt=input.dt;
    pair.upperScale=scale;
    pair.linkedTag=rig.tag;
    upperHistory={rig.unit,rig.generation,rig.tag,pair.nonce,t.referenceEpoch,t.timeNs,nativeHeading,{},{}};
    return 0;
}
#endif
