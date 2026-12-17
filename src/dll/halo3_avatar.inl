#include "halo3_avatar_backend.inl"
namespace halo3_avatar_native {
template<class T>T Read(const void* p,size_t offset=0) {T result{};std::memcpy(&result,static_cast<const uint8_t*>(p)+offset,sizeof(result));return result;}
const uint8_t* Block(const void* p,size_t offset) {
    const uint32_t encoded=Read<uint32_t>(p,offset);
    const auto* base=g_halo3TagDataBase?static_cast<const uint8_t*>(*g_halo3TagDataBase):nullptr;
    return base&&encoded?base+size_t(encoded)*4:nullptr;
}
#include "halo3_linked_arms.inl"
// Called only for the local first-person biped. Mixed rigs retain their
// named legs mask. The three-region lower rig submits its body permutation.
unsigned NamedLegRegion(uint32_t id,unsigned regions) {
    const auto* model=Halo3LoadedTagDefinition(id);
    if(!model || !regions || regions>16 || Read<uint32_t>(model,0x0C)!=regions ||
       Read<uint32_t>(model,0x30)!=51 || Read<uint32_t>(model,0xB0)) return 0;
    const auto legs=g_halo3LegsSid.load();
    const auto* entries=Block(model,0x10);
    if(!entries || !legs || legs==UINT32_MAX) return 0;
    unsigned mask=0;
    for(unsigned i=0;i<regions;++i) if(Read<uint32_t>(entries,i*16)==legs) {
        if(mask) return 0;
        mask=1u<<i;
    }
    if(!mask) return 0;
    if(Read<uint32_t>(model,8)==0x1708080Eu && regions==8)
        return mask==(1u<<6)?mask:0;
    const auto* nodes=Block(model,0x34);
    if(!nodes) return 0;
    for(unsigned i=0;i<51;++i)
        if(Read<int16_t>(nodes,i*0x60+4)!=halo3_avatar::ChiefParents[i]) return 0;
    if(regions==3)
        return halo3_chest::LowerMask(Read<uint32_t>(model,8),mask,
            Read<uint32_t>(entries),Read<uint32_t>(entries,32),
            g_halo3BodySid.load(),g_halo3SharedLegsSid.load());
    return mask;
}
void DescribeLocalModel(ModelTrace& v,const uint8_t* model) noexcept {
    __try {
        if(!model && v.id!=UINT32_MAX) model=Halo3LoadedTagDefinition(v.id);
        if(!model) return;
        v.checksum=Read<uint32_t>(model,8);
        v.nodes=Read<uint32_t>(model,0x30);
        v.extra=Read<uint32_t>(model,0xB0);
        v.modelRegions=Read<uint32_t>(model,0x0C);
        const auto* entries=Block(model,0x10);
        if(entries && v.modelRegions<=16)
            for(unsigned i=0;i<v.modelRegions;++i) v.names[i]=Read<uint32_t>(entries,i*16);
        const auto* nodes=Block(model,0x34);
        if(!nodes || !v.nodes || v.nodes>128) return;
        v.hierarchy=2166136261u;
        for(unsigned i=0;i<v.nodes;++i) {
            const auto name=Read<uint32_t>(nodes,i*0x60);
            const auto parent=Read<int16_t>(nodes,i*0x60+4);
            v.hierarchy=((v.hierarchy^name)*16777619u^uint16_t(parent))*16777619u;
            if(parent==-1) v.root=name;
            v.last=name;
        }
        v.resolved=true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {v.resolved=false;}
}
// Drain outside render. Compare consecutive samples only. Emit short,
// synchronized windows around peaks instead of logging every frame.
void ReportIndependentPose() {
    static PoseSample frames[1024]{};
    unsigned n=0,drawn=0,reconstructed=0,matched=0,uploads=0;
    for(auto& slot:poseLog) {
        if(slot.state.load(std::memory_order_acquire)!=2) continue;
        frames[n++]=slot.value;
        slot.state.store(0,std::memory_order_release);
    }
    if(!n) return;
    std::sort(frames,frames+n,[](const PoseSample& a,const PoseSample& b){return a.nonce<b.nonce;});
    struct Step {float eye,anchor,hand,source,target,skin;
        float vertical=-1,tracked=-1,trim=-1,travel=-1,relative=-1,residual=-1,stereo=-1,rootError=-1;
        float joint[jointCount]{-1,-1,-1,-1,-1,-1,-1};};
    static Step steps[1024]{};
    unsigned phases[4]{},stance=0,learned=0,submitted=0;
    float peakZ=0.f,peakView=-1.f,peakKnee=-1.f,peakFoot=-1.f;
    // Derive movement diagnostics from the existing pair buffer, off the render thread.
    unsigned comparisons=0,heldXY=0,largeNative=0,over2mm=0;
    // Split mixed reporting windows by the camera actually used. All distances
    // are step magnitudes, including intended motion, not jitter estimates.
    struct CameraStats {
        unsigned pairs{},skipped{},steps{},air{},pelvis{},bypassed{},vertical{};
        float eyeXY{},eyeZ{},correctionXY{},correctionZ{},candidateZ{},hipStep{},airHipStep{};
        unsigned hipReversals{};
    } cameras[4]{};
    static h3_upper::V priorHipStep{};
    static bool priorHipValid=false;
    constexpr const char* cameraNames[]{"linked","native-xyz","native-z","build102"};
    float peakNative=0,peakResidual=0,peakTrim=0,peakDraw=0,peakDt=0,peakFloor=0;
    unsigned fullAir=0,airSeen=0,airPartial=0;
    struct GripStats {unsigned air{},plan{},full{},partial{},root{};float peakEye{},peakRaw{},peakTravel{};};
    GripStats grip[2]{};
    unsigned peaks[6]{},both[jointCount]{},oneEye=0,ambiguous=0,ready=0;
    unsigned nativeSteps=0,chestSteps=0,chestStereo=0;
    float chestPeak=0,chestMismatch=0;
    float rawPeak=0,filteredPeak=0,shoulderPeak=0,platePeak=0;
    float maxStereo=-1,maxError=-1;
    auto length=[](h3_upper::V a,h3_upper::V b) {
        auto d=h3_upper::SuitPose::Sub(a,b);
        return std::sqrt(h3_upper::SuitPose::Dot(d,d));
    };
    // Per-joint counts, in millimetres relative to the submitted pelvis.
    // A hold is only a possible stall. Count the following jump separately.
    struct MotionStats {
        unsigned steps{},held{},catchups{},reversals{};
        float peak{};
        void Add(h3_upper::V delta,h3_upper::V prior,bool havePrior) noexcept {
            using Pose=h3_upper::SuitPose;
            const float d=std::sqrt(Pose::Dot(delta,delta));
            if(!std::isfinite(d)) return;
            ++steps;
            peak=(std::max)(peak,d);
            held+=d<.5f;
            if(!havePrior) return;
            const float p=std::sqrt(Pose::Dot(prior,prior));
            catchups+=p<.5f && d>20.f;
            reversals+=p>5.f && d>5.f && Pose::Dot(delta,prior)<-.5f*p*d;
        }
    };
    MotionStats motion[2]{};
    unsigned anchored=0,fallback=0,bypass=0,moving=0;
    unsigned acquired=0,lost=0,bridged=0,rejected=0,remapped=0,measured=0;
    float switchRaw=0,switchFinal=0;
    h3_upper::V previous[2][jointCount]{};
    unsigned previousMask=0;
    static PoseSample last{};
    for(unsigned i=0;i<n;++i) {
        const auto& f=frames[i];
        auto& camera=cameras[unsigned(f.cameraMotion)];
        const bool compareHip=priorHipValid;
        priorHipValid=false;
        ++camera.pairs;
        camera.skipped+=!f.cameraApplied;
        camera.bypassed+=f.nativeBypass;
        const unsigned priorMask=previousMask;
        previousMask=0;
        anchored+=f.nativePelvis;
        fallback+=f.nativeFallback;
        bypass+=f.nativeBypass;
        moving+=f.nativeMoving;
        acquired+=f.toPelvis;
        lost+=f.toMoving;
        bridged+=f.legBridges;
        rejected+=f.legRejects;
        remapped+=f.legRemaps;
        const bool tuning=f.nativeAnimation && last.nativeAnimation &&
            (f.legMode!=last.legMode || f.legStrength!=last.legStrength);
        const bool transition=f.toPelvis || f.toMoving;
        unsigned sampledJoints=0;
        float beforeSwitch=0,afterSwitch=0;
        if(f.nativeAnimation && (!last.nativeAnimation || tuning || f.nonce!=last.nonce+1))
            LOG("Halo 3 leg settings: pair=%llu mode=%d strength=%d",f.nonce,f.legMode,f.legStrength);
        auto& s=steps[i];
        s={-1,-1,-1,-1,-1,-1};
        if(f.drawn && f.phase<4) ++phases[f.phase];
        stance+=f.stance;
        learned+=f.learnedRoot;
        submitted+=f.submittedRoot;
        chestSteps+=f.chestSteps;
        chestStereo+=f.chestStereo;
        chestPeak=(std::max)(chestPeak,f.chestPeak);
        chestMismatch=(std::max)(chestMismatch,f.chestMismatch);
        drawn+=f.drawn;
        reconstructed+=f.pelvis;
        matched+=f.matched;
        uploads+=f.writes!=0;
        const unsigned shared=f.seen[0]&f.seen[1];
        if(f.phase==1 || f.phase==2) {
            const unsigned restored=f.rebased[0]&f.rebased[1];
            auto& stats=grip[unsigned(f.twoHand)];
            ++stats.air;
            stats.plan+=f.airPlan;
            stats.full+=restored==allLegJoints;
            stats.partial+=restored && restored!=allLegJoints;
            stats.root+=f.submittedRoot;
            fullAir+=restored==0x7f;
            airPartial+=restored && restored!=0x7f;
            airSeen+=shared==0x7f;
        }
        ready+=f.available==((1u<<jointCount)-1);
        oneEye+=f.seen[0]!=f.seen[1];
        ambiguous+=f.ambiguous!=0;
        for(unsigned j=0;j<jointCount;++j) if(shared&(1u<<j)) {
            ++both[j];
            s.stereo=(std::max)(s.stereo,length(f.joints[0][j],f.joints[1][j])*1000.f/f.scale);
        }
        if(f.pelvis && (shared&1))
            s.rootError=1000.f/f.scale*(std::max)(length(f.joints[0][0],f.target),length(f.joints[1][0],f.target));
        maxStereo=(std::max)(maxStereo,s.stereo);
        maxError=(std::max)(maxError,s.rootError);
        if(f.cameraApplied && last.cameraApplied && f.cameraMotion==last.cameraMotion &&
           f.dt>0 && f.nonce==last.nonce+1 && f.unit==last.unit && f.generation==last.generation &&
           f.epoch==last.epoch && f.scale==last.scale && f.scale>0) {
            const float mm=1000.f/f.scale;
            const auto sub=h3_upper::SuitPose::Sub;
            const auto eyeStep=sub(f.eye,last.eye);
            const auto correction=sub(f.anchor,last.anchor);
            ++camera.steps;
            camera.eyeXY=(std::max)(camera.eyeXY,std::hypot(eyeStep.x,eyeStep.y)*mm);
            camera.eyeZ=(std::max)(camera.eyeZ,std::fabs(eyeStep.z)*mm);
            camera.correctionXY=(std::max)(camera.correctionXY,std::hypot(correction.x,correction.y)*mm);
            camera.correctionZ=(std::max)(camera.correctionZ,std::fabs(correction.z)*mm);
            if(f.stance && last.stance) {
                ++camera.vertical;
                camera.candidateZ=(std::max)(camera.candidateZ,std::fabs(f.candidateZ-last.candidateZ)*mm);
            }
            if((shared&last.seen[0]&last.seen[1]&1u) && !tuning) {
                const auto d=sub(sub(f.joints[0][0],f.eye),sub(last.joints[0][0],last.eye));
                const h3_upper::V hipDelta{d.x*mm,d.y*mm,d.z*mm};
                const float hipStep=length(hipDelta,{});
                if(compareHip && hipStep>5.f) {
                    const float prior=length(priorHipStep,{});
                    camera.hipReversals+=prior>5.f &&
                        h3_upper::SuitPose::Dot(hipDelta,priorHipStep)<-.5f*hipStep*prior;
                }
                priorHipStep=hipDelta;
                priorHipValid=true;
                ++camera.pelvis;
                camera.hipStep=(std::max)(camera.hipStep,hipStep);
                if((f.phase==1 || f.phase==2) && (last.phase==1 || last.phase==2)) {
                    ++camera.air;
                    camera.airHipStep=(std::max)(camera.airHipStep,hipStep);
                }
            }
            if(f.nativeAnimation && last.nativeAnimation) {
                const auto relativeStep=[&](h3_upper::V a,h3_upper::V b) {
                    return length(sub(a,f.origin),sub(b,last.origin))*mm;
                };
                for(unsigned side=0;side<2;++side)
                    shoulderPeak=(std::max)(shoulderPeak,relativeStep(f.shoulder[side],last.shoulder[side]));
                platePeak=(std::max)(platePeak,relativeStep(f.plate,last.plate));
                const unsigned valid=shared&last.seen[0]&last.seen[1];
                if(valid) ++nativeSteps;
                if((valid&1) && !tuning && f.dt<.05f) {
                    for(unsigned j=3;j<jointCount;++j) if(valid&(1u<<j)) {
                        ++sampledJoints;
                        for(unsigned stage=0;stage<2;++stage) {
                            const auto* now=stage ? f.joints[0] : f.rawJoint;
                            const auto* prior=stage ? last.joints[0] : last.rawJoint;
                            const auto d=sub(sub(now[j],now[0]),sub(prior[j],prior[0]));
                            const h3_upper::V delta{d.x*mm,d.y*mm,d.z*mm};
                            if(transition) {
                                auto& peak=stage ? afterSwitch : beforeSwitch;
                                peak=(std::max)(peak,length(delta,{}));
                            }
                            motion[stage].Add(delta,previous[stage][j],(priorMask&(1u<<j))!=0);
                            previous[stage][j]=delta;
                        }
                        previousMask|=1u<<j;
                    }
                }
                for(unsigned k=0;k<jointCount;++k) if(valid&(1u<<k)) {
                    rawPeak=(std::max)(rawPeak,relativeStep(f.rawJoint[k],last.rawJoint[k]));
                    filteredPeak=(std::max)(filteredPeak,relativeStep(f.joints[0][k],last.joints[0][k]));
                }
            }
            s.trim=length(f.trim,last.trim)*mm;
            if(f.drawn && last.drawn) {
                const auto head=sub(f.tracked,f.base),prevHead=sub(last.tracked,last.base);
                const auto view=sub(f.eye,f.origin),prevView=sub(last.eye,last.origin);
                s.travel=length(f.origin,last.origin)*mm;
                s.tracked=length(head,prevHead)*mm;
                s.relative=length(view,prevView)*mm;
                peakView=(std::max)(peakView,s.relative);
                // Measure outgoing joints relative to the actual uploaded
                // root. Keep eye jumps visible even when stance is invalid.
                if((f.phase==1 || f.phase==2) && last.phase && shared==0x7f &&
                   (last.seen[0]&last.seen[1])==0x7f) {
                    for(unsigned eye=0;eye<2;++eye) for(unsigned j=3;j<jointCount;++j) {
                        const auto now=sub(f.joints[eye][j],f.joints[eye][0]);
                        const auto prev=sub(last.joints[eye][j],last.joints[eye][0]);
                        auto& peak=j<5 ? peakKnee : peakFoot;
                        peak=(std::max)(peak,length(now,prev)*mm);
                    }
                }
                // Compare the corrected camera against render elevation and
                // stance after removing the tracked displacement and trim.
                if(f.stance && last.stance) {
                    const float z=f.eye.z-head.z-f.trim.z-f.renderZ+f.dropZ;
                    const float prev=last.eye.z-prevHead.z-last.trim.z-last.renderZ+last.dropZ;
                    s.vertical=std::fabs(z-prev)*mm;
                    peakZ=(std::max)(peakZ,s.vertical);
                }
                const auto drift=sub(sub(view,head),f.trim);
                const auto prior=sub(sub(prevView,prevHead),last.trim);
                s.residual=std::hypot(drift.x-prior.x,drift.y-prior.y)*mm;
                if(f.decoupled && last.decoupled) {
                    // Compare the incoming native eye with the outgoing residual
                    // in the same moving frame. Keep trim and travel separate.
                    const auto raw=sub(f.raw,last.raw);
                    const auto move=sub(f.origin,last.origin);
                    const auto base=sub(f.base,last.base);
                    const float nativeXY=std::hypot(base.x-move.x,base.y-move.y)*mm;
                    ++comparisons;
                    heldXY+=(raw.x==0.f && raw.y==0.f);
                    largeNative+=nativeXY>120.f;
                    over2mm+=s.residual>2.f;
                    peakNative=(std::max)(peakNative,nativeXY);
                    peakResidual=(std::max)(peakResidual,s.residual);
                    peakTrim=(std::max)(peakTrim,s.trim);
                    peakDraw=(std::max)(peakDraw,std::hypot(move.x,move.y)*mm);
                    peakFloor=(std::max)(peakFloor,std::fabs(move.z)*mm);
                    peakDt=(std::max)(peakDt,1000.f*f.dt);
                }
            }
            for(unsigned j=0;j<jointCount;++j)
                if((shared&last.seen[0]&last.seen[1])&(1u<<j))
                    s.joint[j]=length(sub(f.joints[0][j],f.eye),sub(last.joints[0][j],last.eye))*mm;
            s.eye=length(f.eye,last.eye)*mm;
            if(f.drawn && last.drawn && (f.phase==1 || f.phase==2)) {
                auto& stats=grip[unsigned(f.twoHand)];
                stats.peakEye=(std::max)(stats.peakEye,s.eye);
                stats.peakRaw=(std::max)(stats.peakRaw,length(f.raw,last.raw)*mm);
                stats.peakTravel=(std::max)(stats.peakTravel,s.travel);
            }
            s.anchor=length(f.anchor,last.anchor)*mm;
            if(length(f.hand,{})>.5f && length(last.hand,{})>.5f)
                s.hand=114.59156f*std::asin((std::min)(1.f,.5f*length(f.hand,last.hand)));
            if(f.pelvis && last.pelvis) {
                s.source=length(f.source,last.source)*mm;
                s.target=length(f.target,last.target)*mm;
            }
            if(f.sampled && last.sampled && f.mesh==last.mesh && f.tag==last.tag && f.bytes==last.bytes)
                s.skin=length(f.skin,last.skin)*mm;
        }
        if(transition) {
            measured+=sampledJoints!=0;
            switchRaw=(std::max)(switchRaw,beforeSwitch);
            switchFinal=(std::max)(switchFinal,afterSwitch);
            LOG("Halo 3 leg switch: pair=%llu phase=%u to pelvis/moving=%u/%u blended=%u rejected/remap=%u/%u "
                "joints=%u peak pelvis-relative mm before/after=%.2f/%.2f",
                f.nonce,f.phase,f.toPelvis,f.toMoving,f.legBridges,f.legRejects,f.legRemaps,
                sampledJoints,sampledJoints ? beforeSwitch : -1.f,sampledJoints ? afterSwitch : -1.f);
        }
        if(s.hand>steps[peaks[0]].hand) peaks[0]=i;
        if(s.eye>steps[peaks[1]].eye) peaks[1]=i;
        if(s.skin>steps[peaks[2]].skin) peaks[2]=i;
        if(s.joint[0]>steps[peaks[3]].joint[0]) peaks[3]=i;
        if(s.residual>steps[peaks[4]].residual) peaks[4]=i;
        if(std::fabs(f.anchor.z)>std::fabs(frames[peaks[5]].anchor.z)) peaks[5]=i;
        last=f;
    }
    LOG("Halo 3 on-foot view: pairs=%u drawn=%u pelvis=%u FP writes (pairs)=%u root matches=%u dropped=%u",
        n,drawn,reconstructed,uploads,matched,poseLost.exchange(0));
    for(unsigned i=0;i<4;++i) {
        const auto& c=cameras[i];
        if(c.pairs) LOG("Halo 3 camera comparison: mode=%s pairs/skipped/steps=%u/%u/%u native leg bypass=%u "
            "peak mm eye XY/Z=%.2f/%.2f applied correction XY/Z=%.2f/%.2f "
            "Build 102 Z correction steps/peak mm=%u/%.2f hip-to-eye steps all/air=%u/%u peak mm=%.2f/%.2f reversals=%u",
            cameraNames[i],c.pairs,c.skipped,c.steps,c.bypassed,c.eyeXY,c.eyeZ,c.correctionXY,c.correctionZ,
            c.vertical,c.vertical ? c.candidateZ : -1.f,c.pelvis,c.air,
            c.pelvis ? c.hipStep : -1.f,c.air ? c.airHipStep : -1.f,c.hipReversals);
    }
    if(comparisons)
        LOG("Halo 3 decoupled motion: steps=%u held simulation XY=%u native over 120mm=%u residual over 2mm=%u "
            "peak mm nativeXY/residualXY/trim/drawnXY/floorZ=%.2f/%.2f/%.2f/%.2f/%.2f max pair ms=%.2f",
            comparisons,heldXY,largeNative,over2mm,peakNative,peakResidual,peakTrim,peakDraw,peakFloor,peakDt);
    LOG("Halo 3 elevation: planted/takeoff/air/landing=%u/%u/%u/%u verified stance=%u "
        "learned root=%u submitted root pairs=%u peak compensated Z step mm=%.2f",
        phases[0],phases[1],phases[2],phases[3],stance,learned,submitted,peakZ);
    LOG("Halo 3 air joints: both eyes observed/full rebase/partial=%u/%u/%u "
        "peak mm knee/foot relative to hips=%.2f/%.2f all-phase view-local=%.2f",
        airSeen,fullAir,airPartial,peakKnee,peakFoot,peakView);
    for(unsigned i=0;i<2;++i) {
        const auto& g=grip[i];
        if(g.air) LOG("Halo 3 flight: twoHand=%u air/plan/full/partial/submitted=%u/%u/%u/%u/%u "
            "peak mm raw/travel/eye=%.2f/%.2f/%.2f",i,g.air,g.plan,g.full,g.partial,g.root,
            g.peakRaw,g.peakTravel,g.peakEye);
    }
    if(chestSteps || chestStereo) LOG("Halo 3 final chest palette: step/stereo comparisons=%u/%u "
        "peak mm eye-relative/stereo=%.2f/%.2f",chestSteps,chestStereo,chestPeak,chestMismatch);
    const auto legs=runtime.nativeLegs.exchange(0);
    if(legs || nativeSteps) LOG("Halo 3 native animation: filtered leg meshes=%llu chest=current "
        "stereo steps=%u peak relative mm joints before/after=%.2f/%.2f shoulders/torso pivot=%.2f/%.2f",
        legs,nativeSteps,rawPeak,filteredPeak,shoulderPeak,platePeak);
    if(anchored || fallback || bypass || moving)
        LOG("Halo 3 leg modes: bypass/build100/pelvis/fallback pairs=%u/%u/%u/%u "
            "mesh switches to pelvis/moving=%u/%u blended=%u rejected/remap=%u/%u "
            "measured switch pairs=%u peak mm before/after=%.2f/%.2f",
            bypass,moving,anchored,fallback,acquired,lost,bridged,rejected,remapped,
            measured,measured ? switchRaw : -1.f,measured ? switchFinal : -1.f);
    if(anchored || fallback || bypass || moving) LOG("Halo 3 leg smoothing: pelvis/fallback pairs=%u/%u "
        "knee+foot steps=%u before/after held(<0.5mm)=%u/%u catchup(>20mm)=%u/%u "
        "reversals=%u/%u peak mm relative to pelvis=%.2f/%.2f",
        anchored,fallback,motion[0].steps,motion[0].held,motion[1].held,
        motion[0].catchups,motion[1].catchups,motion[0].reversals,motion[1].reversals,
        motion[0].peak,motion[1].peak);
    LOG("Halo 3 joint coverage: ready=%u both eyes nodes 0/1/2/4/5/7/8=%u/%u/%u/%u/%u/%u/%u "
        "unequal masks=%u ambiguous pairs=%u max mm stereo/root error=%.2f/%.2f",
        ready,both[0],both[1],both[2],both[3],both[4],both[5],both[6],oneEye,ambiguous,maxStereo,maxError);
    for(unsigned i=0;i<n;++i) {
        bool nearPeak=false;
        for(auto p:peaks) if(i+2>=p && i<=p+2) nearPeak=true;
        if(!nearPeak) continue;
        const auto& f=frames[i];
        const auto& s=steps[i];
        LOG("Halo 3 pose step: pair=%llu unit=%08X drawn/pelvis/match=%d/%d/%d writes=%u "
            "controller deg=%.2f hip yaw=%.1f mm eye/anchor/root/corrected/skin=%.2f/%.2f/%.2f/%.2f/%.2f "
            "twoHand=%u plan=%u rebased=%02X/%02X gunBody=%u decoupled=%u",
            f.nonce,f.unit,int(f.drawn),int(f.pelvis),int(f.matched),f.writes,s.hand,
            57.29578f*std::atan2(f.hips.y,f.hips.x),s.eye,s.anchor,s.source,s.target,s.skin,
            unsigned(f.twoHand),unsigned(f.airPlan),f.rebased[0],f.rebased[1],unsigned(f.gunBody),unsigned(f.decoupled));
        const auto delay=[&](unsigned eye) {
            return f.viewUs && f.firstWriteUs[eye]>=f.viewUs ?
                .001*double(f.firstWriteUs[eye]-f.viewUs) : -1.;
        };
        if(f.drawn && f.scale>0) {
            const float mm=1000.f/f.scale;
            LOG("Halo 3 vertical: pair=%llu phase=%u stance=%u submitted=%u aim Z=%.3f "
                "mm base-floor/render-floor/head/drop/correction/residual=%.2f/%.2f/%.2f/%.2f/%.2f/%.2f mode=%s",
                f.nonce,f.phase,f.stance,unsigned(f.submittedRoot),f.pitch,
                (f.base.z-f.floorZ)*mm,(f.renderZ-f.floorZ)*mm,(f.tracked.z-f.base.z)*mm,
                f.dropZ<0 ? -1.f : f.dropZ*mm,f.anchor.z*mm,s.vertical,cameraNames[unsigned(f.cameraMotion)]);
        }
        LOG("Halo 3 view balance: pair=%llu dt ms=%.2f view to upload ms L/R=%.3f/%.3f mm head-local/trim/travel/view-local/XY residual="
            "%.2f/%.2f/%.2f/%.2f/%.2f masks L/R=%02X/%02X stereo/root error=%.2f/%.2f "
            "eye-relative mm nodes 0/1/2/4/5/7/8=%.2f/%.2f/%.2f/%.2f/%.2f/%.2f/%.2f",
            f.nonce,1000.f*f.dt,delay(0),delay(1),s.tracked,s.trim,s.travel,s.relative,s.residual,
            f.seen[0],f.seen[1],s.stereo,s.rootError,
            s.joint[0],s.joint[1],s.joint[2],s.joint[3],s.joint[4],s.joint[5],s.joint[6]);
    }
}
void ReportLocalModels() {
    struct Seen {uint32_t generation{},id{},checksum{},hierarchy{};uint64_t map{};};
    static Seen seen[128]{};
    static unsigned cursor=0;
    for(auto& slot:traceSlots) {
        if(slot.busy.test_and_set(std::memory_order_acquire)) continue;
        const auto v=slot.data;
        slot.data.samples=0;
        slot.busy.clear(std::memory_order_release);
        if(!v.samples) continue;
        const char* path=v.path==1?"A":v.path==2?"B":v.path==3?"upload":v.path==4?"producer":"other";
        LOG("Halo 3 body trace: %s tag=%08X owner=%s/%08X unit=%08X flags=%08X regions=%u/%u "
            "before=%04X uploaded=%04X eyeMask=%u target=%u linkedProducer=%d producerFlags=%08X "
            "submit=%llX args=%06X count=%u",path,v.id,v.held?"held":"local",v.owner,v.unit,
            v.flags,v.regions,v.modelRegions,v.visible,v.uploaded,v.eyes,v.target,int(v.produced),
            v.producerFlags,static_cast<unsigned long long>(v.submitFlags),v.arguments,v.samples);
        const uint64_t stamp=g_halo3StringIds.loaded?uint64_t(g_halo3StringIds.stamp):0;
        bool known=false;
        for(const auto& k:seen) if(k.generation==v.generation && k.id==v.id && k.checksum==v.checksum &&
            k.hierarchy==v.hierarchy && k.map==stamp) {known=true;break;}
        if(known) continue;
        seen[cursor++%128]={v.generation,v.id,v.checksum,v.hierarchy,stamp};
        LOG("Halo 3 model identity: tag=%08X checksum=%08X nodes=%u layout=%08X root=%08X last=%08X extra=%u resolved=%d",
            v.id,v.checksum,v.nodes,v.hierarchy,v.root,v.last,v.extra,int(v.resolved));
        for(unsigned i=0;i<v.modelRegions && i<16;++i) {
            if(!g_halo3StringIds.loaded) {
                LOG("Halo 3 model %08X region %u id=%08X",v.id,i,v.names[i]);
                continue;
            }
            const auto name=Halo3StringIdText(v.names[i]);
            LOG("Halo 3 model %08X region %u id=%08X name=%.*s",v.id,i,v.names[i],
                name.empty()?7:int(name.size()),name.empty()?"unknown":name.data());
        }
    }
    const auto missed=traceDropped.exchange(0);
    if(missed) LOG("Halo 3 body trace: %u observations dropped",missed);
}
// Ownership is optional. A transient invalid held slot must not drop the camera.
static void RememberLocalFpOwners(uint32_t unit) noexcept {
    __try {
        uint32_t held[2]{UINT32_MAX,UINT32_MAX};
        if(Halo3ReadOwnedWeapons(unit,held,false)) {
            pair.fpOwners[0]=held[0];
            pair.fpOwners[1]=held[1];
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        runtime.legRefused.fetch_add(1,std::memory_order_relaxed);
    }
}
// Called under SelectCarriedMesh's exception guard. Accept the audited
// fp_body or a first-person Spartan variant with only body and legs.
bool IsLocalLegModel(uint32_t id,unsigned regions,bool firstPerson) {
    const auto* model=Halo3LoadedTagDefinition(id);
    if(!model || Read<uint32_t>(model,0x30)!=51 || Read<uint32_t>(model,0x0C)!=regions ||
       Read<uint32_t>(model,0xB0)!=0) return false;
    if(Read<uint32_t>(model,8)==353376263u) return true;
    if(!firstPerson || regions!=2) return false;
    const auto* entries=Block(model,0x10);
    const auto body=g_halo3BodySid.load(), legs=g_halo3LegsSid.load();
    if(!entries || !body || !legs || body==legs || body==UINT32_MAX || legs==UINT32_MAX) return false;
    const auto a=Read<uint32_t>(entries), b=Read<uint32_t>(entries,16);
    return (a==body && b==legs) || (a==legs && b==body);
}
uint16_t ChestRegionMask(const uint8_t* model,uint32_t checksum,uint32_t nodes,uint32_t regions) {
    // Campaign Chief has a separately authored body region at index 1.
    const bool chief=checksum==0x17121B0Du && nodes==51 && regions==6;
    if (chief && !pair.chestOnly) return 1u<<1;
    const auto* entries=Block(model,0x10);
    if (!entries || Read<uint32_t>(model,0x0C)!=regions || regions>halo3_avatar::RegionCapacity) {
        if (pair.chestOnly) runtime.chestRegionCount.store(0,std::memory_order_release);
        return chief ? 2u : 0u;
    }
    const auto chest=g_halo3ChestSid.load(), torso=g_halo3TorsoSid.load();
    const auto arms=g_halo3ArmsSid.load(), legs=g_halo3LegsSid.load(), body=g_halo3BodySid.load();
    uint16_t mask=0, bodyMask=0;
    bool hasArms=false, hasLegs=false;
    for (unsigned i=0;i<regions;++i) {
        const uint32_t id=Read<uint32_t>(entries,16*i);
        if (pair.chestOnly) runtime.chestIds[i].store(id,std::memory_order_relaxed);
        if (id==UINT32_MAX) continue;
        hasArms |= id==arms;
        hasLegs |= id==legs;
        if (id==body) bodyMask|=uint16_t(1u<<i);
        if (id==chest || id==torso) mask|=uint16_t(1u<<i);
    }
    if (pair.chestOnly) runtime.chestRegionCount.store(regions,std::memory_order_release);
    if (chief) return 1u<<1;
    // Some multiplayer rigs split the under-suit from the chest armour.
    if (hasArms && hasLegs) mask|=bodyMask;
    return mask;
}
bool Current() noexcept {
    return runtime.enabled.load(std::memory_order_acquire)&&!runtime.faulted.load(std::memory_order_acquire)&&
        runtime.generation.load(std::memory_order_acquire)==g_halo3RuntimeGeneration.load(std::memory_order_acquire)&&
        g_config.experimental_body_ik&&g_enabled.load()&&g_vrAim.load()&&VR_IsStereoEnabled()&&
        !g_scopeRenderActive.load()&&!VR_IsCutsceneTheaterActive()&&!exclusive_input::Active()&&
        TitleAdapter_GetActiveTitle()==GameTitle::Halo3&&TitleAdapter_GetRuntimeMode()==RuntimeMode::Gameplay;
}
// A seat is the runtime's Vehicle mode (Turret for a gun the player walks up to), never Gameplay.
bool SeatBodyGate() noexcept {
    const RuntimeMode mode=TitleAdapter_GetRuntimeMode();
    return runtime.enabled.load(std::memory_order_acquire)&&!runtime.faulted.load(std::memory_order_acquire)&&
        runtime.generation.load(std::memory_order_acquire)==g_halo3RuntimeGeneration.load(std::memory_order_acquire)&&
        g_enabled.load()&&VR_IsStereoEnabled()&&!g_scopeRenderActive.load()&&!VR_IsCutsceneTheaterActive()&&
        !exclusive_input::Active()&&TitleAdapter_GetActiveTitle()==GameTitle::Halo3&&
        (mode==RuntimeMode::Vehicle||mode==RuntimeMode::Turret);
}
bool HeadCameraGate() noexcept
{
    const auto mode = TitleAdapter_GetRuntimeMode();
    return g_enabled.load(std::memory_order_relaxed) && VR_IsStereoEnabled() &&
        !g_scopeRenderActive.load(std::memory_order_acquire) && !VR_IsCutsceneTheaterActive() &&
        !VR_IsPausePresentation() && !VR_IsPausePresentationTarget() && !exclusive_input::Active() &&
        TitleAdapter_GetActiveTitle() == GameTitle::Halo3 &&
        (mode == RuntimeMode::Gameplay || mode == RuntimeMode::Dead);
}

static uint32_t RejectCarry(unsigned reason) noexcept {
    runtime.carryReject[reason].fetch_add(1,std::memory_order_relaxed);
    return UINT32_MAX;
}
uint32_t CarriedHeavyCamera(uint32_t generation, float origin[3],const void* camera) noexcept
{
    if(!g_config.halo3_pickup_first_person) return UINT32_MAX;
    if(!origin || TitleAdapter_GetRuntimeMode()!=RuntimeMode::Gameplay || !g_halo3PlayerUnitGetter)
        return RejectCarry(0);
    __try {
        int32_t directorMode = -1, perspective = -1, scene = -1, shot = -1;
        if(!ReadHalo3DirectorCamera(generation,directorMode,perspective)) return RejectCarry(1);
        if(perspective!=1) return UINT32_MAX; // normal first-person play
        if((directorMode!=0 && directorMode!=1) ||
           ReadCinematicControl(scene,shot)!=CinematicControlState::PlayerControlled) return RejectCarry(2);
        const uint32_t unit = static_cast<uint32_t>(g_halo3PlayerUnitGetter(0));
        const auto* body = Halo3MeleeSelectionObject(unit, 0);
        uint32_t held[2]{};
        if (!body || *reinterpret_cast<const int16_t*>(body + kHalo3UnitSeatWordOffset) != -1 ||
            !Halo3ReadOwnedWeapons(unit, held, false)) return RejectCarry(3);
        const auto* weapon = Halo3MeleeSelectionObject(held[0], 2);
        if (!weapon) return RejectCarry(4);
        const uint32_t definition = Read<uint32_t>(weapon);
        const auto* tag = Halo3LoadedTagDefinition(definition);
        const bool supportWeapon = tag && halo3_avatar::IsThirdPersonSupportWeapon(
            Read<uint32_t>(tag, halo3_avatar::kWeaponFlagsOffset));
        // Live support weapons are still identifiable on maps with no
        // validated names. Retain the known paths for custom heavy variants.
        if (supportWeapon || Halo3IsCarriedHeavyTag(uint16_t(definition), generation)) {
            float marker[3]{};
            const bool measured=Halo3HeadlessMarker(unit,generation,marker);
            if(!measured) RejectCarry(5);
            // Use the biped heading so a head turn alone cannot move the turret across the body.
            float heading[2]{};
            std::memcpy(heading, body+kHalo3ObjectForwardOffset, sizeof(heading));
            const float length=std::hypot(heading[0],heading[1]);
            if (std::isfinite(length) && length>.001f) {
                const float x=heading[0]/length, y=heading[1]/length;
                const float unitsPerCm=.01f*g_worldScale.load(std::memory_order_relaxed);
                pair.carriedOffset[0]=(x*g_config.halo3_carried_forward_cm+y*g_config.halo3_carried_right_cm)*unitsPerCm;
                pair.carriedOffset[1]=(y*g_config.halo3_carried_forward_cm-x*g_config.halo3_carried_right_cm)*unitsPerCm;
                pair.carriedOffset[2]=g_config.halo3_carried_up_cm*unitsPerCm;
            }
            pair.hideCarriedChest = !g_config.halo3_carried_chest;
            pair.timeUs = Sight_NowUs();
            float point[3]{};
            if(measured) std::memcpy(point,marker,sizeof(point));
#if HALOMCCVR_RUST_IK
            pair.carriedClearance=g_config.halo3_linked_arms;
            if(pair.carriedClearance) {
                pair.stableCarry=CarriedIndependentEye(body,unit,generation,held[0],camera,point,measured);
                if(!pair.stableCarry) RejectCarry(6);
            }
#endif
            if(!pair.stableCarry && !measured) return RejectCarry(7);
            if(pair.stableCarry) runtime.carriedStable.fetch_add(1,std::memory_order_relaxed);
            else {
                std::memcpy(pair.eyeOrigin,marker,sizeof(marker));
                runtime.carriedMarker.fetch_add(1,std::memory_order_relaxed);
            }
            std::memcpy(origin,point,sizeof(point));
            pair.carriedWeapon=held[0];
            halo3_chest::target=halo3_chest::Target::Unknown;
#if HALOMCCVR_RUST_IK
            if(pair.carriedClearance) CheckCarriedClearance(unit,generation,origin);
#endif
            return unit;
        }
        return RejectCarry(4);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return RejectCarry(8); }
}

bool Capture(uint32_t unit,void* info,Candidate& out) {
    if(!info||unit!=pair.unit||Read<uint32_t>(info,0x48)!=unit||
       (Read<uint32_t>(info,0x58)&0x10)||!runtime.world)return false;
    Candidate candidate{};candidate.info=info;candidate.unit=unit;
    candidate.tag=Read<uint32_t>(info,4);candidate.designator=Read<uint32_t>(info,8);
    if(candidate.tag==UINT32_MAX||int32_t(candidate.designator)<0)return false;
    const auto* model=Halo3LoadedTagDefinition(candidate.tag);if(!model)return false;
    if(!halo3_avatar::SelectProfile(Read<uint32_t>(model,8),Read<uint32_t>(model,0x30),candidate.profile)||
       Read<uint32_t>(model,0xB0)!=0||Read<uint32_t>(info)!=candidate.profile.regions)return false;
    const uint8_t* nodes=Block(model,0x34);if(!nodes)return false;
    uint32_t observedTag=UINT32_MAX,count=0;const void* source=nullptr;
    runtime.world(unit,Read<uint8_t>(info,0x2E),&observedTag,&source,&count);
    if(observedTag!=candidate.tag||count!=candidate.profile.count||!source)return false;
    std::memcpy(candidate.source.data(),source,count*sizeof(halo3_avatar::Matrix));
    for(unsigned i=0;i<count;++i) {
        candidate.inverse[i]=Read<halo3_avatar::Matrix>(nodes,size_t(i)*0x60+0x28);
        if(!Halo4FloatingTransformValid(candidate.source[i])||!Halo4FloatingTransformValid(candidate.inverse[i]))return false;
    }
    candidate.occupied=true;out=candidate;return true;
}
bool IsOwnFpRow(void* model,void* info) {
    if(!model||!info||(Read<uint32_t>(info,0x58)&0x10)==0)return false;
    const uint32_t object=Read<uint32_t>(info,0x48);
    if(object!=pair.unit) {
        uint32_t weapons[2]{};
        if(!Halo3ReadOwnedWeapons(pair.unit,weapons,false)||
           (object!=weapons[0]&&object!=weapons[1])||object==UINT32_MAX)return false;
    }
    const uint32_t checksum=Read<uint32_t>(model,8),count=Read<uint32_t>(model,0x30);
    AnatomicalPalmMarkers markers{};
    if(Halo3AnatomicalPalmMarkers(checksum,int(count),markers))return true;
    return halo3_avatar::IsFpBodyPalette(checksum,count);
}
bool Prepare(Candidate& candidate) {
    if(!PairCurrent()||!pair.wristsValid||pair.fpChecksum!=candidate.profile.fpChecksum||
       pair.fpCount!=candidate.profile.fpCount||Read<uint32_t>(candidate.info,0x48)!=pair.unit||
       Read<uint32_t>(candidate.info,4)!=candidate.tag||Read<uint32_t>(candidate.info,8)!=candidate.designator)return false;
    halo3_avatar::Pose result{};
    auto request=pair.request;request.fingerInverseBind=&candidate.inverse;
    if(!halo3_avatar::Solve(candidate.profile,candidate.source,request,result)||
       !halo3_avatar::BuildGpuPose(candidate.profile,result,candidate.inverse,candidate.gpu))return false;
    candidate.ready=true;runtime.posed.fetch_add(1,std::memory_order_relaxed);return true;
}
bool SelectUpload(void* mesh,UploadScope& scope) {
    if(!mesh)return false;
    const auto* info=Read<const uint8_t*>(mesh,8);if(!info)return false;
    Candidate* candidate=nullptr;
    for(auto& c:pair.rows)if(c.ready&&c.info==info){candidate=&c;break;}
    if(!candidate||Read<uint32_t>(info,0x48)!=pair.unit||Read<uint32_t>(info,4)!=candidate->tag||
       Read<uint32_t>(info,8)!=candidate->designator)return false;
    const unsigned region=Read<uint16_t>(mesh,0x1C),meshIndex=Read<uint16_t>(mesh,0x1A);
    if(region>=candidate->profile.regions||Read<int16_t>(info,0xE+region*2)<0)return false;
    const auto* model=Halo3LoadedTagDefinition(candidate->tag);if(!model)return false;
    const uint32_t meshCount=Read<uint32_t>(model,0x68);
    const auto* meshes=Block(model,0x6C);
    if(!meshes||meshIndex>=meshCount||meshCount>4096)return false;
    const size_t offset=size_t(candidate->designator&0x0FFFFFFF)+0x4680DC4;
    const size_t bytes=0x44+candidate->profile.count*0x30;
    if(offset>runtime.size||bytes>runtime.size-offset)return false;
    const auto* skin=reinterpret_cast<const uint8_t*>(runtime.base+offset);
    if(Read<uint16_t>(skin)!=candidate->profile.count||Read<uint16_t>(skin,2)!=candidate->profile.regions)return false;
    const unsigned first=Read<uint16_t>(skin,4+region*4);
    const unsigned count=Read<uint8_t>(meshes,size_t(meshIndex)*0x4C+0x2E)==2?Read<uint16_t>(skin,6+region*4):1;
    if(!count||first>=candidate->profile.count||count>candidate->profile.count-first)return false;
    scope={candidate,first,count,nullptr,0};return true;
}
__declspec(noinline) void Observe(uint16_t tag,const BoneMatrix* destination) {
    runtime.callbacks.fetch_add(1,std::memory_order_acq_rel);
    volatile bool fault=false;
    __try {
        if(PairCurrent()&&pair.leased&&destination&&g_halo3PlayerUnitGetter&&g_fpStereoSolveScope.armed) {
            VrContactTrackingSnapshot tracking{};
            tracking=g_fpStereoSolveScope.anatomicalTracking;
            const uint8_t* model=Halo3LoadedTagDefinition(tag);
            AnatomicalPalmMarkers markers{};
            if(tracking.headValid&&tracking.hands[0].valid&&tracking.hands[1].valid&&
               tracking.serial&&tracking.referenceEpoch&&tracking.timeNs&&model&&
               Halo3AnatomicalPalmMarkers(Read<uint32_t>(model,8),int(Read<uint32_t>(model,0x30)),markers)) {
                FpReceipt next{};next.unit=uint32_t(g_halo3PlayerUnitGetter(0));
                next.generation=runtime.generation.load();next.checksum=Read<uint32_t>(model,8);
                next.count=Read<uint32_t>(model,0x30);next.serial=tracking.serial;
                next.epoch=tracking.referenceEpoch;next.timeNs=tracking.timeNs;
                next.nonce=pair.nonce;
                std::memcpy(&next.wrists[0],destination+markers.leftNode,sizeof(next.wrists[0]));
                std::memcpy(&next.wrists[1],destination+markers.rightNode,sizeof(next.wrists[1]));
                next.valid=next.unit!=UINT32_MAX&&Halo4FloatingTransformValid(next.wrists[0])&&Halo4FloatingTransformValid(next.wrists[1]);
                if(next.valid)AdoptReceipt(next);
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER){fault=true;}
    if(fault)Fault();
    runtime.callbacks.fetch_sub(1,std::memory_order_acq_rel);
}
__declspec(noinline) bool Begin(const void* centerCamera, float* carriedOrigin) {
    if(!BeginPairState())return false;
    const uint32_t generation = g_halo3RuntimeGeneration.load(std::memory_order_acquire);
    const bool ready=HeadCameraGate() && Halo3HeadlessCameraReady(generation);
    if(!ready && g_config.halo3_pickup_first_person) RejectCarry(0);
    if (ready) {
        const uint64_t corpse = g_halo3DeathBodyKey.load(std::memory_order_acquire);
        const bool followBody = g_config.halo3_death_camera == halo3_death_camera::kBody &&
            uint32_t(corpse >> 32) == generation && uint32_t(corpse) != UINT32_MAX;
        const uint32_t unit = followBody ? uint32_t(corpse) : CarriedHeavyCamera(generation, carriedOrigin,centerCamera);
        if (unit != UINT32_MAX) {
            pair.seatBody = pair.headCamera = true;
            pair.seatUnit = unit;
            pair.seatGeneration = generation;
            if (!followBody) return true;
            if (!carriedOrigin) return false;
            static thread_local halo3_death_camera::HeadFilter filter;
            Halo3Matrix4x3 marker{};
            if (Halo3HeadlessMarker(unit,generation,carriedOrigin,&marker,true)) {
                const float scale=g_worldScale.load(std::memory_order_relaxed);
                const auto target=halo3_death_camera::VisorPoint(
                    {carriedOrigin[0],carriedOrigin[1],carriedOrigin[2]},
                    {marker.forward[0],marker.forward[1],marker.forward[2]},
                    scale,g_config.halo3_ragdoll_forward_cm);
                filter.Step(corpse,Sight_NowUs(),target,scale);
            } else if (filter.owner!=corpse) return false;
            // Hold the same filtered point for a missing marker instead of
            // alternating between the render pose and the simulation pose.
            carriedOrigin[0]=filter.position.x;
            carriedOrigin[1]=filter.position.y;
            carriedOrigin[2]=filter.position.z;
            return true;
        }
    }
    volatile bool fault=false;
    __try {
        if (g_config.halo3_onfoot_chest && !g_config.experimental_body_ik && !g_bodyApplied.load() &&
            carriedOrigin && HeadCameraGate() && Halo3HeadlessCameraReady(generation) &&
            g_halo3PlayerUnitGetter && TitleAdapter_GetRuntimeMode()==RuntimeMode::Gameplay) {
            const uint32_t unit=uint32_t(g_halo3PlayerUnitGetter(0));
            const auto* biped=Halo3MeleeSelectionObject(unit,0);
            int32_t scene=-1, shot=-1;
            shot_lag::FirstPersonEyeInput eye{};
            eye.onFootControlled=biped && (unit>>16) &&
                Read<int16_t>(biped,kHalo3UnitSeatWordOffset)==-1 &&
                ReadCinematicControl(scene,shot)==CinematicControlState::PlayerControlled;
            eye.directorRead=ReadHalo3DirectorCamera(generation,eye.mode,eye.perspective);
            // On the render thread the director TLS may be unavailable.
            // A positive camera read is sufficient. Never override a known third-person view.
            if (eye.onFootControlled && unit!=UINT32_MAX &&
                (eye.directorRead ? shot_lag::ClassifyFirstPersonEye(eye)==shot_lag::FirstPersonEye::Yes
                                  : Halo3TickEyeProofEligible())) {
                // Linked mode ignores old manual selections and translations without
                // overwriting them. The menu can return to the original solver.
                const bool linked=g_config.halo3_linked_arms;
                pair.chestRegion=linked ? -1 : g_config.halo3_chest_region;
                const float x = Read<float>(biped, kHalo3ObjectForwardOffset);
                const float y = Read<float>(biped, kHalo3ObjectForwardOffset + sizeof(float));
                const float length = std::hypot(x, y);
                const float scale = g_worldScale.load(std::memory_order_relaxed);
                if (!linked && std::isfinite(length) && length > .001f && std::isfinite(scale) && scale > 0.f) {
                    const float offset = .01f * g_config.halo3_chest_forward_cm * scale / length;
                    pair.carriedOffset[0] = x * offset;
                    pair.carriedOffset[1] = y * offset;
                }
                halo3_chest::target=halo3_chest::Target::Unknown;
                runtime.chestPairs.fetch_add(1,std::memory_order_relaxed);
                pair.chestOnly=pair.seatBody=pair.headCamera=true;
                pair.isLegMesh=IsLocalLegModel;
                pair.legRegion=NamedLegRegion;
                if(linked) {
                    pair.describe=DescribeLocalModel;
                    pair.bodyMode=halo3_chest::bodyMode.load(std::memory_order_relaxed);
                }
                pair.seatUnit=unit;
                pair.seatGeneration=generation;
#if HALOMCCVR_RUST_IK
                if(linked && (g_config.halo3_decoupled_hmd || g_config.halo3_vr_legs ||
                   (g_config.arm_ik && !g_config.floating_hands && g_config.halo3_upright_torso)))
                    PrepareOnFoot(biped,centerCamera,scale,carriedOrigin,g_config.halo3_decoupled_hmd);
                const bool independent=pair.independent;
                if(linked && g_config.arm_ik && !g_config.floating_hands) {
                    const auto start=Sight_NowUs();
                    pair.linkRequested=true;
                    pair.armorOnly=g_config.halo3_linked_armor_only;
                    const unsigned why=BeginUpperBody(biped,centerCamera,x,y,scale);
                    runtime.linkedTimeUs.fetch_add(Sight_NowUs()-start,std::memory_order_relaxed);
                    runtime.linkedRequested.fetch_add(1,std::memory_order_relaxed);
                    if(!why && TrackLegUpload()) RememberLocalFpOwners(unit);
                    if(!why) {
                        runtime.linkedPoses.fetch_add(1,std::memory_order_relaxed);
                        pair.linkedView=true;
                        if(independent) return true;
                        float delta[3]{};
                        h3_upper::Write3(delta,pair.alignment.eyeDelta);
                        std::memcpy(carriedOrigin,centerCamera,3*sizeof(float));
                        for(int i=0;i<3;++i) carriedOrigin[i]+=delta[i];
                        return true;
                    }
                    else runtime.linkedReason.store(why,std::memory_order_relaxed);
                }
                if(independent) return true;
#endif
                return false; // add the chest to the pair; keep the game camera
            }
        }
        const auto& tracking=g_fpStereoSolveScope.anatomicalTracking;
        if(Current()&&centerCamera&&g_fpStereoSolveScope.armed&&tracking.serial&&tracking.referenceEpoch&&tracking.timeNs&&
           tracking.headValid&&tracking.hands[0].valid&&tracking.hands[1].valid&&!tracking.locomotionBlocked&&
           g_halo3PlayerUnitGetter&&g_camValid.load()&&g_halo3UnitInVehicle) {
            int32_t scene=-1,shot=-1;
            const uint32_t unit=uint32_t(g_halo3PlayerUnitGetter(0));
            const auto* object=Halo3MeleeSelectionObject(unit,0);
            if(object&&unit!=UINT32_MAX&&(unit>>16)&&!g_halo3UnitInVehicle(int32_t(unit))&&
               ReadCinematicControl(scene,shot)==CinematicControlState::PlayerControlled) {
                pair.generation=runtime.generation.load();pair.unit=unit;pair.serial=tracking.serial;
                pair.epoch=tracking.referenceEpoch;pair.hideLower=g_config.body_ik_hide_lower;
                pair.request.headWorld.scale=1;
                // This exact compact camera was produced after ApplyHeadLook,
                // physical-crouch compensation and roomscale/lean. It is saved
                // before either eye's IPD/cant, unlike a native object origin.
                std::memcpy(pair.request.headWorld.translation,centerCamera,12);
                std::memcpy(pair.request.headWorld.rotation,static_cast<const uint8_t*>(centerCamera)+0xC,12);
                std::memcpy(pair.request.headWorld.rotation+6,static_cast<const uint8_t*>(centerCamera)+0x18,12);
                halo3_avatar::math::Cross(pair.request.headWorld.rotation+6,pair.request.headWorld.rotation,pair.request.headWorld.rotation+3);
                if(halo3_avatar::math::Normalize(pair.request.headWorld.rotation)&&
                   halo3_avatar::math::Normalize(pair.request.headWorld.rotation+3)&&
                   halo3_avatar::math::Normalize(pair.request.headWorld.rotation+6)) {
                    pair.active=Halo4FloatingTransformValid(pair.request.headWorld);
                    uint32_t weapons[2]{};
                    SupportGripRelationshipSnapshot support{};
                    const bool supported=VR_GetSupportGripRelationship(support)&&support.engaged&&
                        support.title==GameTitle::Halo3&&support.generation==pair.generation&&support.unit==unit;
                    if(Halo3ReadOwnedWeapons(unit,weapons,false)&&weapons[1]==UINT32_MAX&&!supported&&!tracking.twoHandAimActive) {
                        const unsigned anatomicalSupport=FingerAnatomicalSupportSide(tracking.handAlignment);
                        pair.request.fingerPoseAllowed[anatomicalSupport]=true;
                        pair.request.fingerInput[anatomicalSupport]=tracking.controllerFingers[0];
                    }
                }
            }
        }
        // A SEAT'S BODY: the player's unit in exactly the seat whose firstperson camera asks for "showHeadlessBody", under
        // his own control. One atomic load while no camera in the file asks for it. A read that races its writer
        // (the seat or the camera mid-publish) keeps the answer of the pair before for that unit for a moment, so
        // the body never blinks out for a frame.
        static thread_local struct {uint32_t unit=UINT32_MAX,generation=0;ULONGLONG atMs=0;} seatKept;
        if(!pair.active&&Halo3VehicleCameraHeadlessBodyWanted()&&g_halo3PlayerUnitGetter&&g_halo3UnitInVehicle&&
           SeatBodyGate()) {
            const uint32_t unit=uint32_t(g_halo3PlayerUnitGetter(0));
            const uint32_t generation=runtime.generation.load(std::memory_order_acquire);
            int32_t scene=-1,shot=-1;
            if(unit!=UINT32_MAX&&(unit>>16)&&g_halo3UnitInVehicle(int32_t(unit))&&
               ReadCinematicControl(scene,shot)==CinematicControlState::PlayerControlled) {
                const ULONGLONG now=GetTickCount64();
                Halo3SeatSnapshot seat;
                bool known=false,show=false;
                if(Halo3ReadSeatSnapshot(seat))
                    show=Halo3VehicleCameraShowsHeadlessBody(g_halo3RuntimeGeneration.load(std::memory_order_acquire),
                        seat.parentHandle,seat.seatIndex,seat.identity,seat.mounted,known);
                if(known)seatKept={show?unit:UINT32_MAX,generation,now};
                else show=seatKept.unit==unit&&seatKept.generation==generation&&now-seatKept.atMs<=250;
                if(show){pair.seatBody=true;pair.seatUnit=unit;pair.seatGeneration=generation;}
            }
        }
        // A CAMERA'S "hideRegions": the regions of the seat's own vehicle its camera leaves out, for this pair. One
        // atomic load while no camera in use hides any.
        if(Halo3VehicleCameraHideRegionsWanted()&&g_halo3PlayerUnitGetter&&g_halo3UnitInVehicle&&SeatBodyGate()) {
            const uint32_t unit=uint32_t(g_halo3PlayerUnitGetter(0));
            Halo3SeatSnapshot seat;
            uint32_t model=UINT32_MAX,regions=0,mask=0;
            if(unit!=UINT32_MAX&&(unit>>16)&&g_halo3UnitInVehicle(int32_t(unit))&&Halo3ReadSeatSnapshot(seat)&&
               Halo3VehicleHideRegions(g_halo3RuntimeGeneration.load(std::memory_order_acquire),
                                       uint32_t(seat.parentHandle),model,regions,mask)) {
                pair.hideObject=uint32_t(seat.parentHandle);pair.hideModel=model;pair.hideRegions=regions;
                pair.hideMask=mask;pair.hideGeneration=runtime.generation.load(std::memory_order_acquire);
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER){fault=true;}
    if(fault)Fault();
    return false;
}
void End() noexcept {EndPairState();}
}
bool Halo3LinkedOrigin(float* delta,bool support) noexcept {
    using namespace halo3_avatar_native;
    if(!pair.upperBody.valid || !pair.chestOnly || !SeatBodyCurrent() || !LocalHeadEye() ||
       (pair.chestModelValid && pair.linkedTag!=pair.chestTag)) return false;
    h3_upper::Write3(delta,pair.alignment.eyeDelta);
    if(support) runtime.linkedSupport.fetch_add(1,std::memory_order_relaxed);
    return true;
}
bool SolveHalo3LinkedArm(float side,const float* target,float upper,float lower,
                         float* shoulder,float* elbow) noexcept {
#if HALOMCCVR_RUST_IK
    using namespace halo3_avatar_native;
    if(!pair.upperBody.valid || !pair.chestOnly || !SeatBodyCurrent() || !LocalHeadEye() ||
       (pair.chestModelValid && pair.linkedTag!=pair.chestTag)) return false;
    const unsigned index=side>0.f ? 0 : 1;
    const auto& body=pair.upperBody;
    const h3_upper::ArmInput input{index==0 ? body.left : body.right,h3_upper::Read3(target),
        body.forward,pair.previousBend[index],side,upper,lower,pair.upperScale,pair.upperDt};
    const auto start=Sight_NowUs();
    const auto result=h3_upper::mccvr_h3_arm(input);
    runtime.linkedTimeUs.fetch_add(Sight_NowUs()-start,std::memory_order_relaxed);
    if(result.valid) {
        const auto& s=result.shoulder;
        const auto& a=input.anchor;
        const auto gap=uint32_t(std::round(std::hypot(s.x-a.x,s.y-a.y,s.z-a.z)*1000.f/pair.upperScale));
        auto peak=runtime.shoulderMaxMm.load(std::memory_order_relaxed);
        if(gap>peak) runtime.shoulderMaxMm.store(gap,std::memory_order_relaxed);
        h3_upper::Write3(shoulder,result.shoulder);
        h3_upper::Write3(elbow,result.elbow);
        // Both eyes read the same previousBend. Only the next pair sees this result.
        upperHistory.bend[index]=result.bend;
        upperHistory.solved[index]=true;
        runtime.linkedArms.fetch_add(1,std::memory_order_relaxed);
        return true;
    }
    runtime.linkedFallbacks.fetch_add(1,std::memory_order_relaxed);
#endif
    return false;
}
bool Halo3HeadlessCameraReady(uint32_t generation) noexcept
{
    const auto& hooks = halo3_avatar_native::runtime;
    return generation && hooks.enabled.load(std::memory_order_acquire) &&
        !hooks.faulted.load(std::memory_order_acquire) &&
        hooks.generation.load(std::memory_order_acquire) == generation;
}
bool BeginHalo3AvatarPair(const void* centerCamera, float* carriedOrigin)
{
    return halo3_avatar_native::Begin(centerCamera, carriedOrigin);
}
void EndHalo3AvatarPair(){halo3_avatar_native::End();}
void ObserveHalo3AvatarFp(uint16_t tag,const BoneMatrix* destination){halo3_avatar_native::Observe(tag,destination);}

namespace halo3_avatar_native {
// What is installed: nothing; the four hooks a seat's body needs (the exclusion, the regions and both submits that
// call them); or all eight, for the full-body avatar.
enum class Level : uint8_t {Off,SeatBody,Carried,Full};
struct DesiredBinding {uintptr_t base{};size_t size{};uint32_t generation{};Level lastRequested=Level::Off;} desired;
Level RequestedLevel() noexcept {
    if(g_config.experimental_body_ik)return Level::Full;
    if(g_config.halo3_pickup_first_person || g_config.halo3_onfoot_chest)return Level::Carried;
    // A seat's body, or a camera hiding regions of its vehicle: the same four hooks.
    const bool body=g_config.vehicle_first_person&&g_config.vehicle_hide_body&&Halo3VehicleCameraHeadlessBodyWanted();
    const bool headCamera = g_config.halo3_death_camera == halo3_death_camera::kBody;
    return body||headCamera||Halo3VehicleCameraHideRegionsWanted()?Level::SeatBody:Level::Off;
}
// The hooks (in the order of the bindings below) each level installs.
bool LevelHooks(Level level,unsigned index) noexcept {
    return level==Level::Full||(level==Level::Carried && index!=1)||(level==Level::SeatBody&&(index==0||index==2||index==6||index==7));
}
}
bool RemoveHalo3Avatar() {
    using namespace halo3_avatar_native;auto& r=runtime;
    g_halo3DeathBodyKey.store(UINT64_MAX, std::memory_order_release);
    r.enabled.store(false,std::memory_order_release);desired={};
    for(auto target:r.targets)if(target) {
        const auto status=MCCVR_DisableHookForRetirement(target);
        if(status!=MH_OK&&status!=MH_ERROR_DISABLED&&status!=MH_ERROR_NOT_CREATED) {
            LOG("Halo 3 avatar CleanupRequired: hook disable failed; camera/arms unaffected");return false;}
    }
    const void* allHooks[]{reinterpret_cast<const void*>(ExcludeHook),reinterpret_cast<const void*>(ProducerHook),
        reinterpret_cast<const void*>(RegionsHook),reinterpret_cast<const void*>(UploadHook),
        reinterpret_cast<const void*>(MapHook),reinterpret_cast<const void*>(CommitHook),
        reinterpret_cast<const void*>(SubmitAHook),reinterpret_cast<const void*>(SubmitBHook)};
    const void* allOriginals[]{reinterpret_cast<const void*>(r.exclude),reinterpret_cast<const void*>(r.producer),
        reinterpret_cast<const void*>(r.regions),reinterpret_cast<const void*>(r.upload),
        reinterpret_cast<const void*>(r.map),reinterpret_cast<const void*>(r.commit),
        reinterpret_cast<const void*>(r.submitA),reinterpret_cast<const void*>(r.submitB)};
    // Only the hooks this level installed (a seat's body has four).
    const void* hooks[8]{};const void* originals[8]{};size_t live=0;
    for(unsigned i=0;i<8;++i)if(r.targets[i]){hooks[live]=allHooks[i];originals[live]=allOriginals[i];++live;}
    if(live&&!WaitForNativeDetourQuiescence(hooks,originals,live,r.callbacks)) {
        LOG("Halo 3 avatar CleanupRequired: stereo pair or detour ingress still active");return false;}
    for(auto& target:r.targets)if(target) {
        const auto status=MH_RemoveHook(target);
        if(status!=MH_OK&&status!=MH_ERROR_NOT_CREATED){LOG("Halo 3 avatar CleanupRequired: hook removal failed");return false;}
        target=nullptr;
    }
    halo3_chest::selectable.store(0,std::memory_order_relaxed);
    r.chestRegionCount.store(0,std::memory_order_release);
    r.exclude=nullptr;r.producer=nullptr;r.regions=nullptr;r.upload=nullptr;r.map=nullptr;r.commit=nullptr;
    r.submitA=nullptr;r.submitB=nullptr;r.world=nullptr;r.base=0;r.size=0;r.generation.store(0);
    return true;
}
bool InstallHalo3Avatar(uintptr_t base,size_t size,uint32_t generation) {
    using namespace halo3_avatar_native;auto& r=runtime;
    const Level level=RequestedLevel();
    desired={base,size,generation,level};
    if(level==Level::Off)return true;
    for(auto target:r.targets)if(target)return false;
    struct Binding{uintptr_t rva;const char* pattern;};
    constexpr Binding bindings[]{
        {0x28CDC0,"48 83 EC 28 44 8B CA 45 33 D2 48 63 D1 41 83 F9 FF 0F 84 83 00 00 00 83 FA FF 74 7E 44 8B 05 B9 D1 7A 00 48 8D 0C 52 65"},
        {0x20B3BC,"48 8B C4 48 89 58 08 44 89 48 20 55 56 57 41 54 41 55 41 56 41 57 48 81 EC 90 02 00 00 48 8B 9C 24 F0 02 00 00 41 83 CB"},
        {0x2B32C0,"48 89 5C 24 10 48 89 4C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 60 45 33 C0 4C 8B FA 44 38 05 57 3F 7B 00 4C 8B"},
        {0x2B5450,"48 8B C4 48 89 58 08 48 89 68 18 48 89 70 20 88 50 10 57 48 83 EC 20 48 8B 41 08 48 8B E9 0F B7 50 04 48 8B 05 9F 3B 79"},
        {0x2AFB88,"40 53 48 83 EC 40 45 33 C9 4C 8D 1D 68 04 D5 FF 49 8B D8 4C 63 C1 41 8D 41 40 43 8B 8C 83 50 2B 80 00 3B C8 76 0D 3B C2"},
        {0x2AFC14,"48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 41 56 48 83 EC 20 48 63 F9 4C 8D 35 CD 03 D5 FF 48 8B 0D EE BB 40 04 8B F2"},
        {0x2B37CC,"48 89 5C 24 18 44 88 4C 24 20 48 89 4C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 81 EC B0 00 00 00 0F B7 42 04 45 33 FF"},
        {0x2B3CB0,"48 89 5C 24 20 44 88 44 24 18 48 89 4C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 81 EC A0 00 00 00 0F B7 42 04 48 8B DA"},
        {0x28B0C8,"48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 41 54 41 55 41 56 41 57 48 83 EC 30 44 8B 15 B1 EE 7A 00 4D 8B F0 65 48"},
    };
    for(unsigned i=0;i<9;++i) {
        // The ninth, the world pose source, only the avatar reads.
        if(i<8?!LevelHooks(level,i):level!=Level::Full)continue;
        const auto& b=bindings[i];
        const auto hit=sig::Find(base,size,b.pattern);
        if(hit!=base+b.rva||sig::Find(hit+1,base+size-hit-1,b.pattern)) {
            LOG("Halo 3 avatar StockFallback: own binding +0x%llX missing/ambiguous",static_cast<unsigned long long>(b.rva));return false;}
    }
    const auto call=[base,size](uintptr_t site,uintptr_t target) {
        return site+5<size&&*reinterpret_cast<const uint8_t*>(base+site)==0xE8&&
            site+5+*reinterpret_cast<const int32_t*>(base+site+1)==target;};
    const bool full=level==Level::Full;
    if(!call(0x252C75,0x28CDC0)||!call(0x2B38D2,0x2B32C0)||!call(0x2B3D9C,0x2B32C0)||
       (full&&(!call(0x252E1E,0x20B3BC)||!call(0x20B586,0x28B0C8)))||
       ((full||level==Level::Carried)&&(!call(0x2B550D,0x2AFB88)||!call(0x2B5533,0x2AFC14)))) {
        LOG("Halo 3 avatar StockFallback: own native call-site identity mismatch");return false;}
    r.base=base;r.size=size;r.generation.store(generation);r.faulted.store(false);
    r.world=lifted::Callable(reinterpret_cast<WorldFn>(base+0x28B0C8));
    void* hooks[]{reinterpret_cast<void*>(ExcludeHook),reinterpret_cast<void*>(ProducerHook),
        reinterpret_cast<void*>(RegionsHook),reinterpret_cast<void*>(UploadHook),
        reinterpret_cast<void*>(MapHook),reinterpret_cast<void*>(CommitHook),
        reinterpret_cast<void*>(SubmitAHook),reinterpret_cast<void*>(SubmitBHook)};
    void** originals[]{reinterpret_cast<void**>(&r.exclude),reinterpret_cast<void**>(&r.producer),
        reinterpret_cast<void**>(&r.regions),reinterpret_cast<void**>(&r.upload),
        reinterpret_cast<void**>(&r.map),reinterpret_cast<void**>(&r.commit),
        reinterpret_cast<void**>(&r.submitA),reinterpret_cast<void**>(&r.submitB)};
    for(unsigned i=0;i<8;++i) {
        if(!LevelHooks(level,i))continue;
        auto* target=reinterpret_cast<void*>(base+bindings[i].rva);
        const MH_STATUS created=MH_CreateHook(target,hooks[i],originals[i]);
        if(created!=MH_OK) {
            LOG("Halo 3 avatar StockFallback: hook +0x%llX not created (MinHook status %d)",
                static_cast<unsigned long long>(bindings[i].rva),static_cast<int>(created));
            const auto binding=desired;(void)RemoveHalo3Avatar();desired=binding;return false;}
        r.targets[i]=target;
    }
    // Only the hooks this level created: an empty slot is null, and MH_EnableHook(NULL) is MinHook's "every hook",
    // which would switch on hooks the rest of the mod holds off (a retired title's among them).
    for(unsigned i=0;i<8;++i) {
        if(!r.targets[i])continue;
        const MH_STATUS enabled=MCCVR_EnableHook(r.targets[i]);
        if(enabled!=MH_OK) {
            LOG("Halo 3 avatar StockFallback: hook +0x%llX not enabled (MinHook status %d)",
                static_cast<unsigned long long>(bindings[i].rva),static_cast<int>(enabled));
            const auto binding=desired;(void)RemoveHalo3Avatar();desired=binding;return false;}
    }
    // Reuse the verified visibility producer as an optional read-only probe.
    // Its absence cannot prevent chest, arms or camera setup.
    if(level==Level::Carried && g_config.halo3_onfoot_chest) {
        const auto& b=bindings[1];
        const auto hit=sig::Find(base,size,b.pattern);
        if(hit==base+b.rva && !sig::Find(hit+1,base+size-hit-1,b.pattern) && call(0x252E1E,b.rva)) {
            auto* target=reinterpret_cast<void*>(base+b.rva);
            if(MH_CreateHook(target,hooks[1],originals[1])==MH_OK) {
                r.targets[1]=target;
                if(MCCVR_EnableHook(target)!=MH_OK)
                    LOG("Halo 3 producer trace unavailable: enable failed");
                else LOG("Halo 3 producer trace enabled (read only)");
            } else LOG("Halo 3 producer trace unavailable: create failed");
        } else LOG("Halo 3 producer trace unavailable: unverified binding");
    }
    r.enabled.store(true,std::memory_order_release);
    if(full)LOG("Halo 3 avatar Installed: exact local full-world body, private GPU output; headset validation pending");
    else {
        if(g_config.vehicle_first_person&&g_config.vehicle_hide_body&&Halo3VehicleCameraHeadlessBodyWanted())
            LOG("Halo 3 seat body: ready (first-person cameras show it in drivers' and gunners' seats unless the vehicle "
                "camera file says showHeadlessBody false): your body is drawn as the game seats it, without its head");
        if(Halo3VehicleCameraHideRegionsWanted())
            LOG("Halo 3 vehicle parts: ready (a camera's hideRegions leaves those regions of your own vehicle out of "
                "your view)");
    }
    return true;
}
void ReportHalo3Avatar() {
    using namespace halo3_avatar_native;auto& r=runtime;
    const Level requested=RequestedLevel();
    bool any=false;for(auto target:r.targets)any|=target!=nullptr;
    if(any&&(r.faulted.load()||!r.enabled.load())) {
        const auto binding=desired;(void)RemoveHalo3Avatar();desired=binding;
        any=false;for(auto target:r.targets)any|=target!=nullptr;
    }
    if(!any&&desired.base&&requested!=desired.lastRequested) {
        auto binding=desired;binding.lastRequested=requested;
        r.faulted.store(false);
        if(requested==Level::Off)desired=binding;
        else (void)InstallHalo3Avatar(binding.base,binding.size,binding.generation);
    } else if(any&&r.enabled.load()&&desired.base&&requested!=desired.lastRequested) {
        // Another level, or none: these hooks come out, and the next report installs what is asked for.
        auto binding=desired;binding.lastRequested=Level::Off;
        if(RemoveHalo3Avatar())desired=binding;
        else {binding.lastRequested=desired.lastRequested;desired=binding;}
    }
    static uint64_t previous[5]{};
    static ULONGLONG lastLog=0;
    const uint64_t now[]{r.posed.load(),r.uploads.load(),r.refusals.load(),r.ordering.load(),r.faults.load()};
    const ULONGLONG clock=GetTickCount64();
    if(std::memcmp(previous,now,sizeof(now))!=0&&(now[4]!=previous[4]||clock-lastLog>=5000)) {
        lastLog=clock;
        std::memcpy(previous,now,sizeof(now));
        LOG("Halo 3 avatar: posed=%llu uploads=%llu refusals=%llu same-pair-order-refusals=%llu optional-faults=%llu; native camera/arms retained on refusal",
            now[0],now[1],now[2],now[3],now[4]);
    }
#if HALOMCCVR_DEV_DIAGNOSTICS
    // dev_seat_body_probe: every third report (about 6 s) the next region of the last refused model is the one hidden.
    {
        static unsigned reports=0;
        const uint32_t regions=r.seatRefusedRegions.load(std::memory_order_relaxed);
        if(!g_config.dev_seat_body_probe||!regions||regions>halo3_avatar::RegionCapacity)
            r.seatProbe.store(-1,std::memory_order_relaxed);
        else if(++reports%3==0) {
            const int32_t next=(r.seatProbe.load(std::memory_order_relaxed)+1)%int32_t(regions);
            r.seatProbe.store(next,std::memory_order_relaxed);
            LOG("DEV seat body probe: region %d of %u hidden now (skeleton %08X, %u nodes; drawn so %llu times)",
                next,regions,r.seatRefusedChecksum.load(std::memory_order_relaxed),
                r.seatRefusedNodes.load(std::memory_order_relaxed),
                static_cast<unsigned long long>(r.seatProbed.load(std::memory_order_relaxed)));
        }
    }
#endif
    // A camera's "hideRegions", at most every 5 s while it is applied.
    {
        static uint64_t partsShown[2]{};
        static ULONGLONG partsLog=0;
        const uint64_t partsNow[]{r.partsHidden.load(),r.partsMismatched.load()};
        if(std::memcmp(partsShown,partsNow,sizeof(partsNow))!=0&&clock-partsLog>=5000) {
            partsLog=clock;
            LOG("Halo 3 vehicle parts: the seat's vehicle drawn without its camera's hideRegions %llu times, left whole "
                "%llu (a row of another model or region count) since the last line",
                partsNow[0]-partsShown[0],partsNow[1]-partsShown[1]);
            std::memcpy(partsShown,partsNow,sizeof(partsNow));
        }
    }
    static ULONGLONG carriedLog=0;
    if (clock-carriedLog>=5000) {
        carriedLog=clock;
        ReportLocalModels();
        ReportIndependentPose();
        constexpr const char* views[]{"native","linked","decoupled","carry-marker","carry-stable","death"};
        for(unsigned from=0;from<6;++from) for(unsigned to=0;to<6;++to) {
            const auto changes=r.viewChanges[from][to].exchange(0);
            if(changes) LOG("Halo 3 view transitions: %s -> %s count=%llu",views[from],views[to],changes);
        }
        constexpr const char* reasons[]{"gate","director","perspective/control","unit/seat","item",
                                         "marker","stable eye","no eye","read fault"};
        for(unsigned i=0;i<9;++i) {
            const auto count=r.carryReject[i].exchange(0);
            if(count) LOG("Halo 3 carry check: %s unavailable=%llu",reasons[i],count);
        }
        const auto occluded=r.carryOccluded.exchange(0);
        if(occluded) LOG("Halo 3 carried eye clearance: protected pairs=%llu",occluded);
        const auto chestPairs=r.chestPairs.exchange(0,std::memory_order_relaxed);
        const auto chestDraws=r.chestDraws.exchange(0,std::memory_order_relaxed);
        const auto missing=r.missingChest.exchange(0,std::memory_order_relaxed);
        if (g_config.halo3_onfoot_chest || chestPairs) {
            const auto model=r.chestModel.load();
            LOG("Halo 3 chest: on-foot pairs=%llu masked submissions=%llu (left=%llu right=%llu) missing region=%llu "
                "legacy applied=%d tracked IK=%d palette uploads=%llu translated=%llu model=%08X selected=%04X "
                "visible=%04X forward=%d cm region=%d",
                chestPairs,chestDraws,r.chestLeft.exchange(0),r.chestRight.exchange(0),missing,
                int(g_bodyApplied.load()),int(g_config.experimental_body_ik),r.chestUploads.exchange(0),
                r.chestWrites.exchange(0),model,r.chestSelected.load(),r.chestVisible.load(),
                g_config.halo3_linked_arms ? 0 : g_config.halo3_chest_forward_cm,
                g_config.halo3_linked_arms ? -1 : g_config.halo3_chest_region);
#if HALOMCCVR_RUST_IK
            const auto requests=r.linkedRequested.exchange(0);
            if(requests) {
                const auto reason=r.linkedReason.exchange(0);
                LOG("Halo 3 linked arms: Rust pairs=%llu/%llu simulated=%llu arm solves=%llu C++ fallbacks=%llu "
                    "rotated palettes=%llu pose and arm us/pair=%.2f last body fallback=%s",
                    r.linkedPoses.exchange(0),requests,r.linkedRaw.exchange(0),r.linkedArms.exchange(0),
                    r.linkedFallbacks.exchange(0),r.linkedWrites.exchange(0),
                    double(r.linkedTimeUs.exchange(0))/double(requests),upperReasons[reason]);
                LOG("Halo 3 leg discovery: local/held FP=%llu/%llu unmatched=%llu last tag=%08X regions=%u world region 6=%llu",
                    r.fpLocal.exchange(0),r.fpHeld.exchange(0),r.fpRejected.exchange(0),r.lastFpModel.exchange(0),
                    r.lastFpRegions.exchange(0),r.worldLegs.exchange(0));
                const bool gunBody=g_config.halo3_vr_legs && g_config.halo3_gun_body;
                LOG("Halo 3 continuity: heading=%s anchor rejected/easing=%llu/%llu air retries/recovered=%llu/%llu",
                    !g_config.halo3_vr_legs ? "stock" : gunBody ? "gun" : "headset",
                    r.anchorRejected.exchange(0),r.anchorEasing.exchange(0),
                    r.airRejected.exchange(0),r.airRecovered.exchange(0));
                LOG("Halo 3 local rendering: upload leg matches=%llu selected leg meshes=%llu "
                    "leg speed=%d zone=%d shadow candidate rows/uploads=%llu/%llu",
                    r.legMatches.exchange(0),r.legMeshes.exchange(0),gunBody ? g_config.halo3_gun_leg_speed : g_config.halo3_leg_speed,
                    gunBody ? g_config.halo3_gun_leg_deadzone_deg :
                        g_config.halo3_leg_deadzone_deg,r.shadowRows.exchange(0),r.shadowUploads.exchange(0));
                LOG("Halo 3 body separation: mode=%u admitted A2/A3=%llu/%llu native A2/A3=%llu/%llu "
                    "preserved rows/uploads=%llu/%llu unclassified=%llu",
                    unsigned(halo3_chest::bodyMode.load()),r.admitted[0].exchange(0),r.admitted[1].exchange(0),
                    r.original[0].exchange(0),r.original[1].exchange(0),r.keptRows.exchange(0),
                    r.keptUploads.exchange(0),r.unclassified.exchange(0));
                LOG("Halo 3 leg motion: interpolated/fallback=%llu/%llu samples=%llu peak horizontal step mm "
                    "pivot/skin=%u/%u writes left/right=%llu/%llu",
                    r.drawOrigins.exchange(0),r.originFallbacks.exchange(0),r.motionSamples.exchange(0),
                    r.pivotPeak.exchange(0),r.skinPeak.exchange(0),r.eyeLegWrites[0].exchange(0),r.eyeLegWrites[1].exchange(0));
                LOG("Halo 3 VR body: legs=%d pairs=%llu FP rows=%llu leg palettes=%llu refused=%llu rear pairs=%llu "
                    "yaw visor/view/hand/native/hips=%d/%d/%d/%d/%d armor=%d forward/up/tilt/down=%d/%d/%d/%d "
                    "armor yaw=%d speed=%d dead zone=%d vertical shift=%d mm",
                    int(g_config.halo3_vr_legs),r.legPairs.exchange(0),r.legRows.exchange(0),r.legWrites.exchange(0),
                    r.legRefused.exchange(0),r.rearPairs.exchange(0),r.visorYaw.load(),r.viewYaw.load(),
                    r.handYaw.load(),r.nativeYaw.load(),r.hipsYaw.load(),int(g_config.halo3_armor_calibration),
                    g_config.halo3_armor_forward_cm,g_config.halo3_armor_up_cm,g_config.halo3_armor_tilt_deg,g_config.halo3_armor_down_cm,
                    r.armorYaw.load(),gunBody ? g_config.halo3_gun_armor_speed : g_config.halo3_armor_speed,
                    gunBody ? g_config.halo3_gun_armor_deadzone_deg : g_config.halo3_armor_deadzone_deg,r.armorShiftMm.load());
                LOG("Halo 3 linked fit: markers=%llu head forward/up=%d/%d mm eye shift=%d/%d mm "
                    "collar clearance=%d mm suppressed pairs=%llu shoulder peak=%u mm support calls=%llu armor only=%d front gap=%d mm front blocked=%llu adaptive=%d follow=%d smoothing=%d bob=%d trim=%d/%d cm upright=%d upright pairs=%llu "
                    "decoupled=%d look-down=%d cm ragdoll=%d cm",
                    r.linkedMarkers.exchange(0),r.headForwardMm.load(),r.headUpMm.load(),
                    r.eyeForwardMm.load(),r.eyeUpMm.load(),r.clearanceMm.load(),r.linkedHidden.exchange(0),
                    r.shoulderMaxMm.exchange(0),r.linkedSupport.exchange(0),int(g_config.halo3_linked_armor_only),
                    r.frontMm.load(),r.frontHidden.exchange(0),int(g_config.halo3_adaptive_chest),
                    int(g_config.halo3_follow_head && !g_config.halo3_decoupled_hmd),g_config.halo3_head_smoothing,g_config.halo3_head_bob,
                    g_config.halo3_head_forward_cm,g_config.halo3_head_up_cm,
                    int(g_config.halo3_upright_torso || g_config.halo3_vr_legs),r.suitPairs.exchange(0),
                    int(g_config.halo3_decoupled_hmd),g_config.halo3_look_down_cm,g_config.halo3_ragdoll_forward_cm);
            }
#else
            if(chestPairs && g_config.halo3_linked_arms) LOG("Halo 3 linked arms: Rust unavailable, using C++ arms");
#endif
            if (chestPairs || chestDraws) {
                LOG("Halo 3 chest exclusion: already allowed=%llu exact overrides=%llu zero-caller overrides=%llu "
                    "rejected=%llu last rejected=0x%llX",
                    r.chestAllowed.exchange(0),r.chestExact.exchange(0),r.chestDirect.exchange(0),
                    r.chestRejected.exchange(0),static_cast<unsigned long long>(r.chestRejectedCaller.exchange(0)));
                LOG("Halo 3 secondary armor color: candidates/aligned=%llu/%llu",
                    r.secondaryChest.exchange(0),r.secondaryWrites.exchange(0));
                LOG("Halo 3 chest palette: local meshes=%llu accepted maps=%llu zero-caller maps/commits=%llu/%llu "
                    "last map/commit callers=0x%llX/0x%llX last bound targets at upload color/depth-only/unknown=%llu/%llu/%llu",
                    r.chestMeshes.exchange(0),r.chestMaps.exchange(0),r.chestDirectMaps.exchange(0),
                    r.chestDirectCommits.exchange(0),static_cast<unsigned long long>(r.lastMapCaller.exchange(0)),
                    static_cast<unsigned long long>(r.lastCommitCaller.exchange(0)),
                    r.chestColor.exchange(0),r.chestDepth.exchange(0),r.chestUnclassified.exchange(0));
            }
            // Resolve string IDs only on the worker that owns the map's string table.
            static uint64_t shownMap=0;
            static uint32_t shownModel=0;
            const unsigned count=r.chestRegionCount.load(std::memory_order_acquire);
            if (chestDraws && count && count<=halo3_avatar::RegionCapacity && g_halo3StringIds.loaded &&
                (shownModel!=model || shownMap!=g_halo3StringIds.stamp)) {
                for (unsigned i=0;i<count;++i) {
                    const auto id=r.chestIds[i].load(std::memory_order_relaxed);
                    const auto name=Halo3StringIdText(id);
                    LOG("Halo 3 chest model %08X region %u id=%08X name=%.*s",model,i,id,
                        name.empty()?7:int(name.size()),name.empty()?"unknown":name.data());
                }
                shownModel=model;
                shownMap=g_halo3StringIds.stamp;
            }
        }
        const auto body=r.carriedBodySamples.exchange(0,std::memory_order_relaxed);
        const auto gun=r.carriedGunSamples.exchange(0,std::memory_order_relaxed);
        const auto stable=r.carriedStable.exchange(0,std::memory_order_relaxed);
        const auto marker=r.carriedMarker.exchange(0,std::memory_order_relaxed);
        if (body||gun||stable||marker) LOG("Halo 3 carried pose: filtered local body meshes=%llu, weapon meshes=%llu "
            "independent/marker pairs=%llu/%llu locked/rendered=%llu/%llu",body,gun,stable,marker,
            r.carryLocked.exchange(0),r.carryRendered.exchange(0));
    }
    // A seat's body, at most every 5 s while it is drawn.
    static uint64_t seatShown[3]{};
    static ULONGLONG seatLog=0;
    const uint64_t seatNow[]{r.seatDrawn.load(),r.seatRefused.load(),r.seatLegs.load()};
    if(std::memcmp(seatShown,seatNow,sizeof(seatNow))!=0&&clock-seatLog>=5000) {
        seatLog=clock;
        static const char* const kWhy[]{"", "a skeleton the mod does not know", "an instanced model",
            "another region count than the model the mod knows by that skeleton", "the region write was not staged"};
        const uint32_t why=r.seatRefusedWhy.load(std::memory_order_relaxed);
        const uint64_t refused=seatNow[1]-seatShown[1];
        char model[200]{};
        if(refused&&why)
            std::snprintf(model,sizeof(model),"; not drawn for %s: skeleton checksum %08X, %u nodes, %u regions",
                why<5?kWhy[why]:"?",r.seatRefusedChecksum.load(std::memory_order_relaxed),
                r.seatRefusedNodes.load(std::memory_order_relaxed),r.seatRefusedRegions.load(std::memory_order_relaxed));
        LOG("Halo 3 seat body: drawn without its head %llu times, not drawn %llu, first-person legs left out %llu "
            "(since the last line)%s",
            seatNow[0]-seatShown[0],refused,seatNow[2]-seatShown[2],model);
        std::memcpy(seatShown,seatNow,sizeof(seatNow));
    }
}
