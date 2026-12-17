#include "game_tls.h"
#include "halo3_chest.h"
#include "../common/halo3_upper_body.h"
// Optional H3 full-world avatar. Native cached palettes are never modified.
// The only skinning replacement is the exact mesh upload's private Map buffer.
#include "../common/halo3_carried_pose.h"
namespace halo3_avatar_native {
using ExcludeFn=uint64_t(__fastcall*)(int32_t,uint32_t);
using ProducerFn=uint8_t(__fastcall*)(uint32_t,float,uint32_t,uint32_t,void*);
using RegionsFn=void(__fastcall*)(void*,void*);
using UploadFn=void(__fastcall*)(void*,uint8_t);
using MapFn=void*(__fastcall*)(int32_t,uint32_t,uint32_t*);
using CommitFn=void(__fastcall*)(int32_t,uint32_t);
using WorldFn=void(__fastcall*)(uint32_t,uint8_t,uint32_t*,const void**,uint32_t*);
using SubmitAFn=void(__fastcall*)(uintptr_t,void*,uint64_t,uint8_t,uint8_t,uint8_t);
using SubmitBFn=void(__fastcall*)(uintptr_t,void*,uint8_t,uint8_t);
struct Runtime {
    std::atomic<uint64_t> carryLocked{0},carryRendered{0},nativeLegs{0};
    std::atomic<bool> enabled{false},faulted{false};
    std::atomic<uint32_t> callbacks{0},generation{0};
    std::atomic<uint64_t> posed{0},uploads{0},refusals{0},ordering{0},faults{0};
    std::atomic<uint64_t> fpLocal{0}, fpHeld{0}, fpRejected{0}, worldLegs{0};
    std::atomic<uint32_t> lastFpModel{0}, lastFpRegions{0};
    std::atomic<uint64_t> admitted[2]{},original[2]{},keptRows{0},keptUploads{0},unclassified{0};
    std::atomic<uint64_t> drawOrigins{0},originFallbacks{0},motionSamples{0},eyeLegWrites[2]{};
    std::atomic<unsigned> pivotPeak{0},skinPeak{0};
    std::atomic<uint64_t> legMatches{0}, legMeshes{0}, shadowRows{0}, shadowUploads{0};
    std::atomic<uint64_t> legPairs{0}, legRows{0}, legWrites{0}, legRefused{0}, rearPairs{0};
    std::atomic<int> visorYaw{0}, handYaw{0}, nativeYaw{0}, hipsYaw{0}, viewYaw{0};
    std::atomic<int> armorYaw{0}, armorShiftMm{0};
    std::atomic<uint64_t> chestUploads{0}, chestWrites{0}, chestMeshes{0};
    std::atomic<uint64_t> chestAllowed{0}, chestExact{0}, chestDirect{0}, chestRejected{0};
    std::atomic<uintptr_t> chestRejectedCaller{0}, lastMapCaller{0}, lastCommitCaller{0};
    std::atomic<uint64_t> chestMaps{0}, chestDirectMaps{0}, chestDirectCommits{0};
    std::atomic<uint64_t> secondaryChest{0},secondaryWrites{0};
    std::atomic<uint64_t> chestColor{0}, chestDepth{0}, chestUnclassified{0};
    std::atomic<uint64_t> chestLeft{0}, chestRight{0};
    std::atomic<uint32_t> chestIds[halo3_avatar::RegionCapacity]{};
    std::atomic<uint32_t> chestRegionCount{0};
    std::atomic<uint32_t> chestVisible{0}, chestSelected{0}, chestModel{0};
    std::atomic<uint64_t> linkedRequested{0}, linkedPoses{0}, linkedArms{0}, linkedFallbacks{0};
    std::atomic<uint64_t> linkedTimeUs{0}, linkedRaw{0}, linkedWrites{0};
    std::atomic<uint32_t> linkedReason{0};
    std::atomic<uint64_t> linkedHidden{0},linkedMarkers{0},linkedSupport{0};
    std::atomic<int> headForwardMm{0},headUpMm{0},eyeForwardMm{0},eyeUpMm{0},clearanceMm{0};
    std::atomic<uint32_t> shoulderMaxMm{0};
    std::atomic<int> frontMm{0};
    std::atomic<uint64_t> frontHidden{0},suitPairs{0};
    std::atomic<uint64_t> chestPairs{0}, chestDraws{0}, missingChest{0};
    std::atomic<uint64_t> anchorRejected{0},anchorEasing{0},airRecovered{0},airRejected{0};
    std::atomic<uint64_t> carryReject[9]{},carryOccluded{0};
    std::atomic<uint64_t> viewChanges[6][6]{};
    std::atomic<uint64_t> carriedStable{0},carriedMarker{0};
    std::atomic<uint64_t> carriedGunSamples{0},carriedBodySamples{0};
    std::atomic<uint64_t> seatDrawn{0},seatRefused{0},seatLegs{0}; // a seat's body (SeatBodyRegions)
    // A camera's "hideRegions" (VehicleHideRegions): rows of the seat's vehicle drawn without them, and rows of it that
    // did not match the model the cold worker read (another render model or region count), left as they were.
    std::atomic<uint64_t> partsHidden{0},partsMismatched{0};
    // The last model a seat's body was refused for, and why (SeatBodyRefusal): what the log says, so a player's log
    // names a model to add.
    std::atomic<uint32_t> seatRefusedChecksum{0},seatRefusedNodes{0},seatRefusedRegions{0},seatRefusedWhy{0};
    // Dev builds (dev_seat_body_probe): the one region of an unknown model's seated body to hide, or -1.
    std::atomic<int32_t> seatProbe{-1};
    std::atomic<uint64_t> seatProbed{0};
    uintptr_t base{};size_t size{};void* targets[8]{};
    ExcludeFn exclude{};ProducerFn producer{};RegionsFn regions{};
    UploadFn upload{};MapFn map{};CommitFn commit{};WorldFn world{};
    SubmitAFn submitA{};SubmitBFn submitB{};
} runtime;
struct Candidate {
    void* info{};uint32_t unit=UINT32_MAX,tag=UINT32_MAX,designator=UINT32_MAX;
    halo3_avatar::Profile profile{};
    halo3_avatar::Pose source{},inverse{};
    halo3_avatar::GpuPose gpu{};
    bool occupied=false,ready=false;
};
// Fixed, best-effort census of local native submissions. No game pointers
// survive the callback. The map worker owns name resolution and logging.
struct ModelTrace {
    uint32_t generation{},unit{},owner{},id{},flags{},regions{},modelRegions{},checksum{},nodes{},hierarchy{};
    uint32_t names[16]{},root{},last{},extra{},arguments{},producerFlags{};
    uint64_t submitFlags{};
    unsigned path{},target{},samples{},eyes{},visible{},uploaded{};
    bool held{},resolved{},produced{};
};
struct TraceSlot { std::atomic_flag busy=ATOMIC_FLAG_INIT; ModelTrace data{}; };
inline TraceSlot traceSlots[128]{};
inline std::atomic<unsigned> traceDropped{0};
// The two Spartan submissions share a model and can reuse the skin cache.
// Learn which one required our visibility exception. Never infer this from
// their order, producer flags, or the render target at list construction.
struct VisibilityPair {
    uint64_t nonce{};
    uint32_t unit{},generation{},tag{};
    unsigned admitted[2]{},original[2]{};
    bool ambiguous=false;
    unsigned NativeSlot() const noexcept {
        if(ambiguous) return 0;
        for(unsigned i=0;i<2;++i)
            if(original[i]==3 && admitted[1-i]==3 && !admitted[i] && !original[1-i])
                return i+2;
        return 0;
    }
};
thread_local VisibilityPair lastVisibility{};
// Only the report thread formats diagnostics. Each slot is claimed once,
// with no retry or waiting on either the render or the report thread.
// Root, paired upper legs, lower legs and feet on the verified 51-node rig.
inline constexpr unsigned legNodes[]{0,1,2,4,5,7,8};
inline constexpr unsigned jointCount=7;
struct JointProbe {
    halo3_avatar::Matrix skin{};
    h3_upper::V bind{};
};
struct PoseSample {
    h3_upper::CameraMotion cameraMotion{};
    float candidateZ{};
    bool cameraApplied{};
    unsigned chestSteps{},chestStereo{};
    float chestPeak{},chestMismatch{};
    bool nativeAnimation{},nativePelvis{},nativeFallback{};
    int legMode=2,legStrength=100;
    bool nativeBypass{},nativeMoving{};
    unsigned toPelvis{},toMoving{},legBridges{},legRejects{},legRemaps{};
    h3_upper::V shoulder[2]{},plate{},rawJoint[jointCount]{};
    unsigned phase{},stance{};
    float floorZ{},renderZ{},dropZ{},pitch{};
    bool submittedRoot{},learnedRoot{},twoHand{},airPlan{},gunBody{},decoupled{};
    h3_upper::V raw{};
    unsigned rebased[2]{};
    h3_upper::V tracked{},trim{},origin{},base{};
    float dt{};
    uint64_t viewUs{},firstWriteUs[2]{};
    unsigned available{},seen[2]{},ambiguous{};
    h3_upper::V joints[2][jointCount]{};
    uint64_t nonce{};
    uint32_t unit{},generation{},writes{};
    float scale{};
    h3_upper::V eye{},anchor{},hand{},hips{},source{},target{},skin{};
    bool pelvis{},sampled{},drawn{},matched{};
    uint32_t tag{},mesh{},bytes{};
    uint64_t epoch{};
};
struct PoseSlot { std::atomic<unsigned> state{0}; PoseSample value{}; };
inline PoseSlot poseLog[1024]{};
inline std::atomic<unsigned> poseIndex{},poseLost{};
inline void PublishPose(const PoseSample& sample) noexcept {
    auto& slot=poseLog[poseIndex.fetch_add(1,std::memory_order_relaxed)%1024];
    unsigned empty=0;
    if(!slot.state.compare_exchange_strong(empty,1,std::memory_order_acquire)) {
        poseLost.fetch_add(1,std::memory_order_relaxed);
        return;
    }
    slot.value=sample;
    slot.state.store(2,std::memory_order_release);
}
struct Pair {
    bool nativeAnimation=false;
    uint64_t animationEpoch{};
    float animationScale{};
    halo3_chest::BodyMode bodyMode=halo3_chest::BodyMode::Separate;
    VisibilityPair visibility{};
    int overrideEye=-1,producerEye=-1;
    bool addedBody=false,keepNative=false,legSampled=false;
    void (*describe)(ModelTrace&,const uint8_t*)=nullptr;
    unsigned (*legRegion)(uint32_t,unsigned)=nullptr;
    uint32_t producerFlags{};
    uint32_t producedDesignator=UINT32_MAX;
    uint32_t producedTag=UINT32_MAX,producedOwner=UINT32_MAX;
    unsigned legMask=0xffff;
    bool fpOnly=false;
    bool leased=false,active=false,rejected=false,ready=false,fpAdmitted=false;
    uint32_t generation=0,unit=UINT32_MAX;
    uint64_t serial=0,epoch=0,nonce=0;
    halo3_avatar::Request request{};
    uint32_t fpChecksum{};unsigned fpCount{};
    bool wristsValid=false,hideLower=false;
    unsigned nestedDepth=0;
    Candidate rows[4]{};
    // A SEAT'S BODY (a vehicle camera's "showHeadlessBody"): in a seat, where the avatar is never active. The unit whose
    // own rows are drawn without the head, and the hook generation that decided it.
    bool seatBody=false;
    uint32_t carriedWeapon=UINT32_MAX;
    uint64_t timeUs=0;
    float eyeOrigin[3]{}, carriedOffset[3]{};
    int chestRegion=-1;
    uint32_t chestTag{};
    uint16_t chestMask{};
    bool linkRequested=false;
    h3_upper::Body upperBody{},legs{};
    h3_upper::SuitPose pelvis{};
    PoseSample sample{};
    h3_upper::Elevation elevation{};
    bool rootChosen=false,floorReady=false,checkedAir=false;
    h3_upper::SuitPose bankPelvis{};
    JointProbe probes[jointCount]{};
    uint64_t (*poseClock)()=nullptr;
    h3_upper::ViewTrim view{};
    h3_upper::V simulation{};
    h3_upper::DrawOrigin motion{};
    h3_upper::BodyInput bank{};
    h3_upper::V root{},rootForward{},rootLeft{};
    halo3_avatar::Matrix rootSkin{};
    bool prepared=false,independent=false,bankReady=false,rootReady=false,bindReady=false;
    bool (*isLegMesh)(uint32_t,unsigned,bool)=nullptr;
    uint32_t fpOwners[2]{UINT32_MAX,UINT32_MAX};
    uint32_t legTag=UINT32_MAX;
    unsigned legRegions{};
    bool legConflict=false;
    h3_upper::Alignment alignment{};
    h3_upper::SuitPose suit{};
    bool armorOnly=false;
    uint32_t linkedTag=UINT32_MAX;
    float upperScale{},upperDt{};
    h3_upper::V previousBend[2]{};
    bool chestModelValid=false;
    bool chestOnly=false, hideCarriedChest=false, carriedClearance=false;
    bool clipArms=false,clipChest=false,stableCarry=false,linkedView=false;
    bool headCamera=false; // carried weapon or the local player's fallen body
    uint32_t seatUnit=UINT32_MAX,seatGeneration=0;
    // A CAMERA'S "hideRegions" (halo3_vehicle_parts.inl): the seat's vehicle, its render model's tag index and region
    // count, and the regions its rows leave out; mask 0 = none.
    uint32_t hideObject=UINT32_MAX,hideModel=UINT32_MAX,hideRegions=0,hideMask=0,hideGeneration=0;
};
// Whether the seated body was drawn without its head on the pair before, and for which unit: its first-person legs
// are left out only then, so a body whose head cannot be hidden keeps the legs the game gives the seat.
struct SeatBodyMemory {uint32_t unit=UINT32_MAX,generation=0;bool drawn=false;};
thread_local SeatBodyMemory seatMemory;
thread_local Pair pair;
struct ShoulderRig {
    uint32_t unit{},generation{},tag{};
    uint64_t nonce{};
    int left=-1,right=-1,root=-1;
};
thread_local ShoulderRig shoulderRig;
thread_local h3_upper::History upperHistory;
thread_local uint64_t pairSequence=0;
struct FpReceipt {
    uint32_t unit=UINT32_MAX,generation{},checksum{};unsigned count{};
    uint64_t serial{},epoch{},nonce{};int64_t timeNs{};
    halo3_avatar::Matrix wrists[2]{};bool valid=false;
};
void AdoptReceipt(const FpReceipt& receipt) {
    if(!pair.active||!pair.leased||pair.nestedDepth||pair.ready||!pair.nonce||receipt.nonce!=pair.nonce||
       receipt.unit!=pair.unit||receipt.generation!=pair.generation||
       receipt.serial!=pair.serial||receipt.epoch!=pair.epoch||!receipt.valid)return;
    pair.fpChecksum=receipt.checksum;pair.fpCount=receipt.count;
    std::memcpy(pair.request.fpWristWorld,receipt.wrists,sizeof(receipt.wrists));pair.wristsValid=true;
}
struct UploadScope {Candidate* candidate{};unsigned first{},count{};void* mapped{};uint32_t bytes{};
    uint32_t object=UINT32_MAX, model{}, meshRegion{};
    uint64_t nonce{};
    bool ambiguous=false,legs=false,secondary=false;
};
thread_local UploadScope uploadScope;
bool BeginPairState() noexcept {
    if(pair.leased){++pair.nestedDepth;return false;}
    pair={};runtime.callbacks.fetch_add(1,std::memory_order_acq_rel);pair.leased=true;
    if(++pairSequence==0)++pairSequence;
    pair.nonce=pairSequence;return true;
}
void EndPairState() noexcept {
    if(pair.nestedDepth){--pair.nestedDepth;return;}
    if(pair.leased) {
        // Final selected view, once per pair, including all early returns.
        static thread_local unsigned lastView{};
        const unsigned view=pair.carriedWeapon!=UINT32_MAX ? (pair.stableCarry ? 4u : 3u) :
            pair.independent ? 2u : pair.linkedView ? 1u :
            pair.headCamera && !pair.chestOnly ? 5u : 0u;
        if(view!=lastView) runtime.viewChanges[lastView][view].fetch_add(1,std::memory_order_relaxed);
        lastView=view;
        if(pair.sample.nonce) PublishPose(pair.sample);
    }
    lastVisibility=pair.visibility;
    halo3_chest::target=halo3_chest::Target::Idle;
    const bool leased=pair.leased;pair={};uploadScope={};if(leased)runtime.callbacks.fetch_sub(1,std::memory_order_acq_rel);
}
struct RegionScope {
    unsigned path{},arguments{};
    uint64_t submitFlags{};
    void* info{};uint32_t tag{},unit{},designator{},beforeCount{},afterCount{};
    std::array<int16_t,halo3_avatar::RegionCapacity> before{},after{};
    unsigned meshCount{};bool changed=false;
};
thread_local RegionScope regionScope;
bool Current() noexcept;
// The hooks are live for this world and the player looks through his own eyes in a VR gameplay frame. Unlike
// Current() it does not ask for the full-body avatar: a seat's body needs only the exclusion and the regions.
bool SeatBodyGate() noexcept;
bool HeadCameraGate() noexcept;
uint16_t ChestRegionMask(const uint8_t* model,uint32_t checksum,uint32_t nodes,uint32_t regions);
#if HALOMCCVR_RUST_IK
void RememberShoulderRig(const uint8_t* model,uint32_t tag);
#endif
bool Capture(uint32_t unit,void* info,Candidate& out);
bool IsOwnFpRow(void* model,void* info);
bool SelectUpload(void* mesh,UploadScope& scope);
bool Prepare(Candidate& candidate);
void Fault() noexcept {runtime.faulted.store(true,std::memory_order_release);runtime.faults.fetch_add(1,std::memory_order_relaxed);pair.rejected=true;}
bool PairCurrent() noexcept {
    return pair.active&&!pair.rejected&&!pair.nestedDepth&&Current()&&pair.generation==runtime.generation.load(std::memory_order_acquire);
}
bool SeatBodyCurrent() noexcept {
    return pair.seatBody&&!pair.rejected&&!pair.nestedDepth&&
        (pair.headCamera ? HeadCameraGate() : SeatBodyGate())&&
        pair.seatGeneration==runtime.generation.load(std::memory_order_acquire);
}
// A zero guest return is ambiguous. Only the owning thread of a live stereo
// eye may use it, after the normal local object and camera checks.
bool LocalHeadEye() noexcept {
    const int eye=g_stereoEye.load(std::memory_order_relaxed);
    return (eye==0 || eye==1) && pair.leased && pair.nonce && pair.headCamera &&
        pair.seatUnit!=UINT32_MAX && (pair.seatUnit>>16) && pair.seatGeneration &&
        runtime.enabled.load(std::memory_order_acquire) && !runtime.faulted.load(std::memory_order_acquire);
}
// Each entry belongs to an exact native mesh and equipped item. The first
// eye advances the filter. Subsequent passes use the same output for the pair.
struct CarriedMeshPose {
    uint64_t layoutKey{};
    uint64_t lastVerified{},bridgeStart{};
    int legMode{};
    bool rejected{};
    uint64_t epoch{};
    float scale{};
    bool legs{};
    uint32_t generation{}, unit{}, weapon{}, object{}, model{}, meshRegion{}, bytes{};
    uint64_t nonce{}, timeUs{};
    float origin[3]{};
    struct Sample {
        uint64_t us{};
        halo3_avatar::PelvisFrame pelvis{};
        float eye[3]{};
        halo3_avatar::GpuPose raw{};
    } samples[6]{};
    unsigned cursor{},used{};
    halo3_avatar::GpuPose pose{};
};
thread_local std::array<CarriedMeshPose,32> carriedMeshes{};
bool LocalLegOwner(uint32_t owner,bool fp) noexcept {
    return owner!=UINT32_MAX && (owner==pair.seatUnit ||
        (fp && (owner==pair.fpOwners[0] || owner==pair.fpOwners[1])));
}
// path 1/2 = native submissions A/B before filtering, 3 = mesh upload,
// 4 = successful visibility producer. Do not infer shadow identity from order.
void TraceLocalModel(const uint8_t* row,const uint8_t* definition,unsigned path,
                     unsigned meshRegion=UINT32_MAX) noexcept {
    if(!pair.describe || !pair.chestOnly || !row || !LocalHeadEye() || pair.nestedDepth) return;
    __try {
        ModelTrace key{};
        std::memcpy(&key.owner,row+0x48,4);
        std::memcpy(&key.flags,row+0x58,4);
        if(!LocalLegOwner(key.owner,(key.flags&0x10)!=0)) return;
        key.unit=pair.seatUnit; key.held=key.unit!=key.owner;
        key.generation=pair.seatGeneration;
        std::memcpy(&key.id,row+4,4);std::memcpy(&key.regions,row,4);
        key.path=path;key.target=unsigned(halo3_chest::target);
        if(path==1 || path==2) {
            key.arguments=regionScope.arguments;key.submitFlags=regionScope.submitFlags;
        }
        uint32_t designator{};
        std::memcpy(&designator,row+8,4);
        key.produced=designator!=UINT32_MAX && pair.producedDesignator==designator &&
            key.id==pair.producedTag && key.owner==pair.producedOwner;
        if(key.produced) key.producerFlags=pair.producerFlags;
        if(path<=2 && key.regions<=16) for(unsigned i=0;i<key.regions;++i) {
            int16_t selected=-1;std::memcpy(&selected,row+0xE + 2*i,2);
            if(selected>=0) key.visible|=1u<<i;
        }
        const unsigned hash=key.id*31u+path*17u+key.owner+key.flags*7u+key.target;
        for(unsigned i=0;i<128;++i) {
            auto& slot=traceSlots[(hash+i)%128];
            if(slot.busy.test_and_set(std::memory_order_acquire)) continue;
            auto& v=slot.data;
            if(!v.samples) {
                v=key;
                // describe catches bad metadata locally; never fault the avatar.
                pair.describe(v,definition);
            }
            const bool match=v.id==key.id && v.owner==key.owner && v.unit==key.unit &&
                v.flags==key.flags && v.path==path && v.target==key.target &&
                v.generation==key.generation && v.regions==key.regions &&
                v.arguments==key.arguments && v.submitFlags==key.submitFlags &&
                v.produced==key.produced && v.producerFlags==key.producerFlags;
            if(match) {
                ++v.samples;v.visible|=key.visible;
                v.eyes|=g_stereoEye.load(std::memory_order_relaxed)==0?1u:2u;
                if(meshRegion<16) v.uploaded|=1u<<meshRegion;
            }
            slot.busy.clear(std::memory_order_release);
            if(match) return;
        }
        traceDropped.fetch_add(1,std::memory_order_relaxed);
    } __except(EXCEPTION_EXECUTE_HANDLER) {traceDropped.fetch_add(1,std::memory_order_relaxed);}
}
bool SameWorldProducer(const uint8_t* row) noexcept {
    const int eye=g_stereoEye.load(std::memory_order_relaxed);
    if(pair.producerEye!=eye || !LocalHeadEye() || pair.producedDesignator==UINT32_MAX ||
       pair.producedOwner!=pair.seatUnit || pair.producedTag==UINT32_MAX) return false;
    uint32_t id{},designator{},owner{};
    std::memcpy(&id,row+4,4);std::memcpy(&designator,row+8,4);std::memcpy(&owner,row+0x48,4);
    return id==pair.producedTag && designator==pair.producedDesignator && owner==pair.seatUnit;
}
// Called under the region guard after stock customization. Only the two
// observed non-FP variants qualify. Require both eyes of the previous pair
// to agree, and independently check this producer before preserving a row.
bool KeepWorldRow(const uint8_t* row) noexcept {
    using halo3_chest::BodyMode;
    const auto slot=regionScope.submitFlags;
    const bool shape=regionScope.path==1 && regionScope.info==row &&
        ((slot==2 && regionScope.arguments==0) ||
         (slot==3 && (regionScope.arguments==1 || regionScope.arguments==0x101)));
    if(!shape || !SameWorldProducer(row)) {
        runtime.unclassified.fetch_add(1,std::memory_order_relaxed);
        return false;
    }
    auto& v=pair.visibility;
    if(!v.nonce) v={pair.nonce,pair.seatUnit,pair.seatGeneration,pair.producedTag};
    if(v.tag!=pair.producedTag) v.ambiguous=true;
    const unsigned i=unsigned(slot)-2;
    const unsigned bit=1u<<unsigned(pair.producerEye);
    auto& seen=pair.addedBody ? v.admitted[i] : v.original[i];
    if(seen & bit) v.ambiguous=true;
    seen|=bit;
    (pair.addedBody ? runtime.admitted[i] : runtime.original[i]).fetch_add(1,std::memory_order_relaxed);
    const auto& prior=lastVisibility;
    return pair.bodyMode==BodyMode::Separate && !pair.addedBody && !v.ambiguous &&
        !v.admitted[i] && !v.original[1-i] && prior.nonce+1==pair.nonce &&
        prior.generation==pair.seatGeneration && prior.unit==pair.seatUnit &&
        prior.tag==v.tag && prior.NativeSlot()==slot;
}
bool TrackLegUpload() noexcept { return pair.legs.valid || pair.nativeAnimation; }
bool CarriedUpload() noexcept {
    return (pair.chestOnly || pair.carriedWeapon != UINT32_MAX) && SeatBodyCurrent();
}
void SelectCarriedMesh(void* mesh) noexcept {
    __try {
        if (!mesh) return;
        const auto* m=static_cast<const uint8_t*>(mesh);
        const uint8_t* row=nullptr;
        std::memcpy(&row,m+8,sizeof(row));
        if (!row) return;
        uint32_t owner{}, flags{};
        std::memcpy(&owner,row+0x48,4);
        std::memcpy(&flags,row+0x58,4);
        const bool fp=(flags&0x10)!=0;
        const bool local=LocalLegOwner(owner,fp);
        if(pair.chestOnly && local && pair.describe) {
            uint16_t index{};std::memcpy(&index,m+0x1C,2);
            TraceLocalModel(row,nullptr,3,index);
        }
        if((pair.carriedWeapon!=UINT32_MAX || (pair.chestOnly && local)) && halo3_chest::NativePass()) {
            runtime.shadowUploads.fetch_add(1,std::memory_order_relaxed);
            return;
        }
        if(pair.chestOnly && !fp && owner==pair.seatUnit &&
           (pair.bodyMode==halo3_chest::BodyMode::Native || (pair.keepNative && SameWorldProducer(row)))) {
            // Preserve the native submission, including material parameters.
            // Only its visible armor color upload may follow the linked suit.
            // Never move depth, shadow, helmet or full-body geometry here.
            uint16_t region{};
            std::memcpy(&region,m+0x1C,2);
            const bool plate=region==2 || region==3;
            if(pair.bodyMode!=halo3_chest::BodyMode::Separate ||
               halo3_chest::target!=halo3_chest::Target::Color || flags!=9 ||
               !pair.linkRequested || !pair.suit.active || !pair.upperBody.valid ||
               !pair.alignment.active || pair.alignment.hide || !plate ||
               !pair.chestModelValid || pair.chestTag!=pair.linkedTag ||
               pair.chestTag!=pair.producedTag || !(pair.chestMask&(1u<<region))) {
                runtime.keptUploads.fetch_add(1,std::memory_order_relaxed);
                return;
            }
            uploadScope.secondary=true;
            runtime.secondaryChest.fetch_add(1,std::memory_order_relaxed);
        }
        // A cached FP mesh may bypass RegionsHook. Resolve its live render
        // model here, still requiring the salted local owner and this eye.
        uint32_t modelId{},regionCount{};
        std::memcpy(&modelId,row+4,4);
        std::memcpy(&regionCount,row,4);
        if(pair.chestOnly && TrackLegUpload() && fp && local) {
            auto& counter=owner==pair.seatUnit ? runtime.fpLocal : runtime.fpHeld;
            counter.fetch_add(1,std::memory_order_relaxed);
        }
        unsigned selectedLeg=0xffff;
        if(pair.chestOnly && TrackLegUpload() && LocalHeadEye() && local &&
           pair.isLegMesh && !pair.legConflict && pair.legTag==UINT32_MAX &&
           modelId!=UINT32_MAX && regionCount && regionCount<=halo3_avatar::RegionCapacity &&
           (pair.isLegMesh(modelId,regionCount,fp) ||
            (fp && owner==pair.seatUnit && pair.legRegion &&
             (selectedLeg=pair.legRegion(modelId,regionCount))!=0))) {
            pair.legMask=selectedLeg;
            pair.fpOnly=selectedLeg!=0xffff;
            pair.legTag=modelId;
            pair.legRegions=regionCount;
            runtime.legMatches.fetch_add(1,std::memory_order_relaxed);
        }
        if(pair.chestOnly && TrackLegUpload() && fp && local && modelId!=pair.legTag) {
            runtime.fpRejected.fetch_add(1,std::memory_order_relaxed);
            runtime.lastFpModel.store(modelId,std::memory_order_relaxed);
            runtime.lastFpRegions.store(regionCount,std::memory_order_relaxed);
        }
        if (fp || (pair.legTag!=UINT32_MAX && modelId==pair.legTag)) {
            if(!pair.chestOnly || !TrackLegUpload() || !LocalHeadEye() || !local ||
               pair.legConflict || pair.legTag==UINT32_MAX) return;
            uint32_t tag{},regions{},meshRegion{};
            std::memcpy(&tag,row+4,4);
            std::memcpy(&regions,row,4);
            std::memcpy(&meshRegion,m+0x1A,4);
            const unsigned region=meshRegion>>16;
            if(tag!=pair.legTag || regions!=pair.legRegions || region>=regions ||
               (pair.fpOnly && (!fp || owner!=pair.seatUnit || !(pair.legMask&(1u<<region)))) ||
               uint16_t(meshRegion)==UINT16_MAX) return;
            int16_t permutation=-1;
            std::memcpy(&permutation,row+0xE + 2*region,2);
            if(permutation<0) return;
            uploadScope.model=tag;
            uploadScope.meshRegion=meshRegion;
            uploadScope.object=owner;
            runtime.legMeshes.fetch_add(1,std::memory_order_relaxed);
            uploadScope.legs=true;
            return;
        }
        if (owner == UINT32_MAX || (owner!=pair.seatUnit && owner!=pair.carriedWeapon)) return;
        if (pair.chestOnly && (owner != pair.seatUnit || !pair.chestModelValid ||
            std::memcmp(row + 4, &pair.chestTag, sizeof(pair.chestTag)) != 0)) return;
        std::memcpy(&uploadScope.model,row+4,4);
        std::memcpy(&uploadScope.meshRegion,m+0x1A,4);
        if(pair.chestOnly) {
            // Apply the same region gate to exact MCC and direct Reclaimer uploads.
            // A full native body can share the chest tag in another pass.
            const unsigned region=uploadScope.meshRegion>>16;
            if(region==6 && regionCount==8) runtime.worldLegs.fetch_add(1,std::memory_order_relaxed);
            if(region>=halo3_avatar::RegionCapacity || !(pair.chestMask & (1u<<region)) ||
               uint16_t(uploadScope.meshRegion)==UINT16_MAX) return;
        }
        uploadScope.object=owner;
    } __except(EXCEPTION_EXECUTE_HANDLER) { uploadScope.object=UINT32_MAX; }
}
void RecordLegMotion(const halo3_avatar::GpuMatrix& m) noexcept {
    const int eye=g_stereoEye.load(std::memory_order_relaxed);
    if(eye!=0 && eye!=1) return;
    runtime.eyeLegWrites[eye].fetch_add(1,std::memory_order_relaxed);
    // Compare one identical mesh's first skin matrix per left eye. The
    // translation includes animation and inverse bind, not a foot marker.
    if(eye || pair.legSampled || !(pair.upperScale>=.01f && pair.upperScale<=10.f)) return;
    pair.legSampled=true;
    struct Sample {
        uint64_t nonce;
        uint32_t unit,generation,tag,mesh,bytes;
        float scale,px,py,x,y;
    };
    static thread_local Sample prev{};
    const Sample now{pair.nonce,pair.seatUnit,pair.seatGeneration,pair.legTag,
        uploadScope.meshRegion,uploadScope.bytes,pair.upperScale,pair.legs.pivot.x,pair.legs.pivot.y,m[3],m[7]};
    if(pair.upperDt>0.f && prev.nonce+1==now.nonce && prev.unit==now.unit && prev.generation==now.generation &&
       prev.tag==now.tag && prev.mesh==now.mesh && prev.bytes==now.bytes && prev.scale==now.scale) {
        const auto peak=[](std::atomic<unsigned>& dst,float d) {
            if(!(d>=0.f && d<10000.f)) return;
            const unsigned mm=unsigned(d+.5f);
            unsigned old=dst.load(std::memory_order_relaxed);
            while(old<mm && !dst.compare_exchange_weak(old,mm,std::memory_order_relaxed)) {}
        };
        const float mm=1000.f/now.scale;
        peak(runtime.pivotPeak,std::hypot(now.px-prev.px,now.py-prev.py)*mm);
        peak(runtime.skinPeak,std::hypot(now.x-prev.x,now.y-prev.y)*mm);
        runtime.motionSamples.fetch_add(1,std::memory_order_relaxed);
    }
    prev=now;
}
// Mesh palettes are compact. Confirm a root by its complete bind-adjusted
// matrix, never by assuming the first uploaded bone is the pelvis.
inline bool MatchesPelvis(const halo3_avatar::GpuMatrix& m,const halo3_avatar::Matrix& root,float scale) noexcept {
    for(unsigned r=0;r<3;++r) {
        if(!(std::fabs(m[4*r+3]-root.translation[r])<.005f*scale)) return false;
        for(unsigned c=0;c<3;++c)
            if(!(std::fabs(m[4*r+c]-root.rotation[3*c+r]*root.scale)<.005f)) return false;
    }
    return true;
}
inline h3_upper::V SkinPoint(const halo3_avatar::GpuMatrix& m,h3_upper::V b) noexcept {
    return {m[0]*b.x+m[1]*b.y+m[2]*b.z+m[3],
            m[4]*b.x+m[5]*b.y+m[6]*b.z+m[7],
            m[8]*b.x+m[9]*b.y+m[10]*b.z+m[11]};
}
// Match against the unmodified palette. Recover the joint in world space
// from the outgoing matrix and its bind point, independent of mesh order.
inline void ObserveLegMatrix(const halo3_avatar::GpuMatrix& before,
                             const halo3_avatar::GpuMatrix& after,unsigned eye) noexcept {
    auto& f=pair.sample;
    if(eye>1) return;
    unsigned hits=0,index=0;
    for(unsigned j=0;j<jointCount;++j) {
        if(!(f.available&(1u<<j))) continue;
        if(MatchesPelvis(before,pair.probes[j].skin,pair.upperScale)) {
            hits|=1u<<j;
            index=j;
        }
    }
    if(!hits) return;
    if(hits&(hits-1)) {f.ambiguous|=hits;return;}
    if(hits&f.seen[eye]) return;
    const auto b=pair.probes[index].bind;
    const auto row=[&](unsigned k) {
        return after[k]*b.x+after[k+1]*b.y+after[k+2]*b.z+after[k+3];
    };
    const h3_upper::V point{row(0),row(4),row(8)};
    if(!std::isfinite(point.x+point.y+point.z)) return;
    if(!eye && f.nativeAnimation)
        f.rawJoint[index]=SkinPoint(before,b);
    f.seen[eye]|=hits;
    f.joints[eye][index]=point;
}
// Learn the compact palette index only on consecutive, unambiguous
// exact observations. Never infer the pelvis from the first bone or from
// proximity while airborne. Freeze one transform for all meshes and eyes.
struct LegRootSlot {
    uint64_t nonce{},epoch{};
    uint32_t generation{},unit{},model{},mesh{},bytes{},index{},hits{};
    float scale{};
};
inline void ResolveSubmittedRoot(const halo3_avatar::GpuMatrix* matrices,unsigned count,
                                 const UploadScope& u,LegRootSlot& slot) noexcept {
    if(pair.rootChosen || !pair.pelvis.active ||
       !(pair.sample.available&1) || !pair.sample.nonce || !count ||
       u.object!=pair.seatUnit || !pair.fpOnly || !pair.elevation.live) return;
    pair.rootChosen=true;
    pair.bankPelvis=pair.pelvis;
    const auto scale=pair.upperScale;
    const bool continuous=slot.nonce+1==pair.nonce && slot.epoch==pair.sample.epoch &&
        slot.unit==pair.seatUnit && slot.generation==pair.seatGeneration &&
        slot.model==u.model && slot.mesh==u.meshRegion && slot.bytes==u.bytes &&
        slot.scale==scale && pair.sample.dt>0;
    if(!continuous) slot={};
    slot.nonce=pair.nonce;
    slot.epoch=pair.sample.epoch;
    slot.generation=pair.seatGeneration;
    slot.unit=pair.seatUnit;
    slot.model=u.model;
    slot.mesh=u.meshRegion;
    slot.bytes=u.bytes;
    slot.scale=scale;
    unsigned found=count;
    for(unsigned i=0;i<count;++i) {
        if(!MatchesPelvis(matrices[i],pair.rootSkin,scale)) continue;
        if(found!=count) {slot.hits=0;return;}
        found=i;
    }
    if(found!=count) {
        if(slot.index!=found) slot.hits=0;
        slot.index=found;
        if(slot.hits<3) ++slot.hits;
        pair.sample.learnedRoot=slot.hits>=3;
        return;
    }
    if(!pair.elevation.phase) {slot.hits=0;return;}
    if(slot.hits<3 || slot.index>=count) return;
    pair.sample.learnedRoot=true;
    const auto& m=matrices[slot.index];
    const auto b=pair.probes[0].bind;
    float axes[9]{},basis[9]{};
    h3_upper::V point{};
    float pos[3]{};
    for(unsigned r=0;r<3;++r) {
        const auto k=4*r;
        pos[r]=m[k]*b.x+m[k+1]*b.y+m[k+2]*b.z+m[k+3];
        for(unsigned c=0;c<3;++c) axes[3*c+r]=m[k+c];
    }
    point=h3_upper::Read3(pos);
    using Pose=h3_upper::SuitPose;
    const auto diff=Pose::Sub(point,pair.root);
    if(!(Pose::Dot(diff,diff)<.45f*.45f*scale*scale) ||
       !Halo4NormalizeFloatingBasis(axes,basis)) return;
    for(unsigned c=0;c<3;++c) {
        const auto axis=h3_upper::Read3(axes+3*c);
        const auto expected=pair.rootSkin.scale;
        if(!(std::fabs(Pose::Dot(axis,axis)-expected*expected)<.04f*expected*expected)) return;
    }
    const auto f=h3_upper::Read3(basis),l=h3_upper::Read3(basis+3),up=h3_upper::Read3(basis+6);
    if(!(up.z>.35f && Pose::Dot(up,pair.pelvis.up)>.5f)) return;
    // The target is already in the stereo pair's origin frame. Replace
    // only the source so child gait and knee bend travel with the new root.
    pair.pelvis.origin=point;
    pair.pelvis.forward=f;
    pair.pelvis.left=l;
    pair.pelvis.up=up;
    pair.sample.submittedRoot=true;
}

// The FP mesh can carry a different pose from the world bank in flight.
// Learn compact indices from full matrix matches, per mesh and owner.
// Reuse only verified indices. Never train on our own corrected palette.
struct LegLayout {
    uint64_t nonce{},epoch{};
    uint32_t generation{},unit{},model{},mesh{},bytes{};
    float scale{};
    unsigned index[jointCount]{},hits[jointCount]{};
};
inline constexpr unsigned allLegJoints=(1u<<jointCount)-1;
inline thread_local LegLayout legLayouts[16]{},nativeLayouts[16]{};
inline unsigned VerifiedJoints(const LegLayout& l) noexcept {
    unsigned mask=0;
    for(unsigned j=0;j<jointCount;++j)
        if(l.hits[j]>=3 && l.index[j]<l.bytes/sizeof(halo3_avatar::GpuMatrix)) mask|=1u<<j;
    return mask;
}

// A compact mesh may contain only a shin or foot. Decide on the union
// across the preceding pair before writing the first mesh of either eye.
// Retry after two consecutive complete observations. A single bad
// takeoff frame must not disable the remaining flight.
struct AirPlan {
    uint64_t nonce{},epoch{};
    uint32_t generation{},unit{},model{};
    float scale{};
    bool enabled{},pending{};
    void BeginFlight(const UploadScope& u) noexcept {
        if(pair.checkedAir) return;
        pair.checkedAir=true;
        if(!pair.elevation.live || !pair.elevation.phase) { *this={}; pair.sample.airPlan=false; return; }
        const bool continuing=nonce && nonce+1==pair.nonce && epoch==pair.sample.epoch &&
            generation==pair.seatGeneration && unit==u.object && model==u.model &&
            scale==pair.upperScale && pair.sample.dt>0;
        unsigned coverage=0;
        for(const auto& l:legLayouts) {
            if(l.nonce && l.nonce+1==pair.nonce && l.epoch==pair.sample.epoch &&
               l.generation==pair.seatGeneration && l.unit==u.object &&
               l.model==u.model && l.scale==pair.upperScale) coverage|=VerifiedJoints(l);
        }
        bool ready=pair.sample.dt>0 && pair.sample.available==allLegJoints &&
                   coverage==allLegJoints && pair.bankPelvis.active;
        for(const auto& probe:pair.probes)
            ready=ready && Halo4FloatingTransformValid(probe.skin);
        const bool resume=continuing && !enabled && pending && ready;
        enabled=ready && (!continuing || enabled || resume);
        pending=ready && !enabled;
        if(resume) runtime.airRecovered.fetch_add(1,std::memory_order_relaxed);
        if(!enabled) runtime.airRejected.fetch_add(1,std::memory_order_relaxed);
        nonce=pair.nonce;epoch=pair.sample.epoch;generation=pair.seatGeneration;
        unit=u.object;model=u.model;scale=pair.upperScale;
        pair.sample.airPlan=enabled;
    }
};
inline thread_local AirPlan airPlan{};
inline LegLayout& LearnLegLayout(const halo3_avatar::GpuMatrix* original,unsigned count,
                                 const UploadScope& u) noexcept {
    auto& layouts=pair.nativeAnimation ? nativeLayouts : legLayouts;
    auto* slot=layouts;
    for(auto& entry:layouts) {
        if(entry.model==u.model && entry.mesh==u.meshRegion && entry.bytes==u.bytes &&
           entry.unit==u.object && entry.generation==pair.seatGeneration &&
           entry.scale==pair.upperScale && entry.epoch==pair.sample.epoch) {
            slot=&entry;
            if(entry.nonce==pair.nonce) return entry;
            break;
        }
        if(entry.nonce<slot->nonce) slot=&entry;
    }
    auto& l=*slot;
    if(l.nonce+1!=pair.nonce || !(pair.sample.dt>0) || l.model!=u.model ||
       l.mesh!=u.meshRegion || l.bytes!=u.bytes || l.unit!=u.object ||
       l.generation!=pair.seatGeneration || l.scale!=pair.upperScale ||
       l.epoch!=pair.sample.epoch) l={};
    // The layout belongs to the mesh, not to the animation. A pose
    // crossing the bank for a single frame must not retrain a flying leg.
    const bool frozen=pair.sample.airPlan && l.nonce!=0;
    l.nonce=pair.nonce;l.epoch=pair.sample.epoch;l.scale=pair.upperScale;
    l.unit=u.object;l.generation=pair.seatGeneration;
    l.model=u.model;l.mesh=u.meshRegion;l.bytes=u.bytes;
    if(frozen) return l;
    for(unsigned j=0;j<jointCount;++j) {
        if(!(pair.sample.available&(1u<<j))) {l.hits[j]=0;continue;}
        unsigned found=count;
        for(unsigned i=0;i<count;++i) {
            if(!MatchesPelvis(original[i],pair.probes[j].skin,pair.upperScale)) continue;
            if(found!=count) {found=count+1;break;}
            found=i;
        }
        if(found<count) {
            if(l.index[j]!=found) l.hits[j]=0;
            l.index[j]=found;
            if(l.hits[j]<3) ++l.hits[j];
        } else if(found>count || !pair.elevation.phase || l.hits[j]<3) l.hits[j]=0;
    }
    for(unsigned j=0;j<jointCount;++j) for(unsigned k=0;k<j;++k)
        if(l.hits[j] && l.hits[k] && l.index[j]==l.index[k]) {
            l.hits[j]=l.hits[k]=0;
            pair.sample.ambiguous|=(1u<<j)|(1u<<k);
        }
    return l;
}
// Restore the articulated bank in the independent hip frame. Comparing
// bind points after the ordinary correction bounds a stale slot or LOD
// switch. Reject the whole mesh on disagreement, never half a chain.
inline unsigned RebaseAirJoints(const LegLayout& l,const halo3_avatar::GpuPose& original,
                                 halo3_avatar::GpuPose& out,unsigned count) noexcept {
    if(!pair.bankPelvis.active || !pair.elevation.phase || !pair.elevation.live ||
       !pair.sample.airPlan || pair.sample.available!=allLegJoints) return 0;
    using Pose=h3_upper::SuitPose;
    unsigned mask=0;
    halo3_avatar::GpuMatrix next[jointCount]{};
    for(unsigned j=0;j<jointCount;++j) {
        if(l.hits[j]<3 || l.index[j]>=count || !(pair.sample.available&(1u<<j))) continue;
        const unsigned i=l.index[j];
        const auto& probe=pair.probes[j];
        const auto& skin=probe.skin;
        if(!Halo4FloatingTransformValid(skin)) return 0;
        float axes[9]{},basis[9]{};
        for(unsigned r=0;r<3;++r) {
            for(unsigned c=0;c<3;++c) {
                axes[c*3+r]=original[i][4*r+c];
                next[j][4*r+c]=skin.rotation[c*3+r]*skin.scale;
            }
            next[j][4*r+3]=skin.translation[r];
        }
        if(!Halo4NormalizeFloatingBasis(axes,basis) || !pair.bankPelvis.Apply(next[j].data())) return 0;
        for(unsigned c=0;c<3;++c) {
            const auto v=h3_upper::Read3(axes+3*c);
            if(!(std::fabs(Pose::Dot(v,v)-skin.scale*skin.scale)<.04f*skin.scale*skin.scale)) return 0;
        }
        const auto d=Pose::Sub(SkinPoint(next[j],probe.bind),SkinPoint(out[i],probe.bind));
        // An aim-driven foot can travel much farther than the pelvis
        // during a turn. Check limb reach as well as the slot displacement.
        const float limit=j<3 ? .45f : (j<5 ? .9f : 1.45f);
        const auto limb=Pose::Sub(SkinPoint(next[j],probe.bind),pair.bankPelvis.center);
        const float scale2=pair.upperScale*pair.upperScale;
        if(!(Pose::Dot(d,d)<limit*limit*scale2 && Pose::Dot(limb,limb)<2.56f*scale2)) return 0;
        mask|=1u<<j;
    }
    for(unsigned j=0;j<jointCount;++j) if(mask&(1u<<j)) out[l.index[j]]=next[j];
    return mask;
}

// Verified indices survive airborne divergence from the world bank. Never
// substitute bank transforms for the submitted first-person animation.
inline uint64_t NativeLayoutKey(const LegLayout& l,const halo3_avatar::GpuPose& raw,
                                halo3_avatar::PelvisFrame& pelvis,bool& rejected) noexcept {
    rejected=pair.sample.ambiguous!=0;
    if(rejected) return 0;
    if(pair.sample.available!=allLegJoints || VerifiedJoints(l)!=allLegJoints ||
       !(pair.upperScale>0) || !std::isfinite(pair.upperScale)) return 0;
    rejected=true;
    using Pose=h3_upper::SuitPose;
    uint64_t key=0;
    h3_upper::V hip{};
    for(unsigned j=0;j<jointCount;++j) {
        const auto& probe=pair.probes[j];
        const auto& bone=raw[l.index[j]];
        halo3_avatar::PelvisFrame frame{};
        if(!frame.Read(bone,probe.skin.scale)) return 0;
        const auto p=SkinPoint(bone,probe.bind);
        if(!j) {
            hip=p;
            pelvis=frame;
            const auto& m=probe.skin;
            const auto b=probe.bind;
            float d[3]{};
            for(unsigned r=0;r<3;++r)
                d[r]=m.translation[r]+m.scale*(m.rotation[r]*b.x+m.rotation[r+3]*b.y+m.rotation[r+6]*b.z);
            const auto drift=Pose::Sub(hip,h3_upper::Read3(d));
            if(!(Pose::Dot(drift,drift)<.45f*.45f*pair.upperScale*pair.upperScale)) return 0;
        }
        const auto limb=Pose::Sub(p,hip);
        if(!(Pose::Dot(limb,limb)<2.56f*pair.upperScale*pair.upperScale)) return 0;
        key=(key<<6)|(l.index[j]+1u);
    }
    rejected=false;
    return key;
}

// Only the private, mapped FP skin for this eye. Never write the source
// skeleton, shared skin cache, controller pose, or simulation orientation.
// One history per verified mesh. Integrate in the moving biped frame
// before the current armor fit, so headset trim and aim are never delayed.
CarriedMeshPose& AnimationPose(const halo3_avatar::GpuPose& original,
                                const LegLayout* layout=nullptr) noexcept {
    const auto& u=uploadScope;
    CarriedMeshPose* slot=nullptr;
    for (auto& c : carriedMeshes) {
        if (c.generation==pair.seatGeneration && c.unit==pair.seatUnit && c.epoch==pair.animationEpoch && c.scale==pair.animationScale &&
            c.legs==u.legs && c.weapon==pair.carriedWeapon && c.object==u.object && c.model==u.model &&
            c.meshRegion==u.meshRegion && c.bytes==u.bytes) { slot=&c; break; }
        if (!slot || c.nonce<slot->nonce) slot=&c;
    }
    auto& c=*slot;
    const bool same=c.generation==pair.seatGeneration && c.unit==pair.seatUnit && c.epoch==pair.animationEpoch && c.scale==pair.animationScale &&
        c.legs==u.legs && c.weapon==pair.carriedWeapon && c.object==u.object && c.model==u.model &&
        c.meshRegion==u.meshRegion && c.bytes==u.bytes;
    if (!same || c.nonce!=pair.nonce) {
        halo3_avatar::PelvisFrame pelvis{};
        auto& f=pair.sample;
        bool rejected=false;
        const auto key=layout && f.legMode==2 ? NativeLayoutKey(*layout,original,pelvis,rejected) : 0;
        if(layout) {
            f.nativePelvis|=key!=0;
            f.nativeFallback|=f.legMode==2 && !key;
            f.nativeMoving|=f.legMode==1;
            f.legRejects+=rejected;
        }
        const bool adjacent=same && c.nonce && pair.nonce>c.nonce && pair.nonce-c.nonce<=(pair.nativeAnimation ? 1u : 2u) &&
            (!pair.animationScale || (std::hypot(pair.eyeOrigin[0]-c.origin[0],pair.eyeOrigin[1]-c.origin[1])<.5f*pair.animationScale &&
             std::fabs(pair.eyeOrigin[2]-c.origin[2])<.5f*pair.animationScale)) &&
            pair.timeUs>c.timeUs && pair.timeUs-c.timeUs<50000;
        // Never reinterpret a moving-frame sample as a pelvis frame. Only
        // the last displayed output can bridge a temporary verification gap.
        // A different verified mapping, invalid pose or tuning mode starts clean.
        const bool related=adjacent && (!layout || c.legMode==f.legMode);
        const bool remap=related && key && c.lastVerified && key!=c.lastVerified;
        const bool switched=related && layout && c.layoutKey!=key;
        const bool safe=related && !rejected && !c.rejected && !remap;
        if(switched) {
            f.toPelvis+=key!=0;
            f.toMoving+=!key;
            f.legRemaps+=remap;
            c.bridgeStart=safe ? c.timeUs : 0;
        }
        if(!safe || pair.timeUs-c.bridgeStart>=33333) c.bridgeStart=0;
        const bool bridge=c.bridgeStart!=0;
        if(bridge && switched) ++f.legBridges;
        const float fade=bridge ? float(pair.timeUs-c.bridgeStart)/33333.f : 1.f;
        const float movement[]{pair.eyeOrigin[0]-c.origin[0],pair.eyeOrigin[1]-c.origin[1],
                               pair.eyeOrigin[2]-c.origin[2]};
        const bool continuous=safe && !switched;
        if(!safe || key) c.lastVerified=key;
        c.rejected=rejected;
        c.legMode=layout ? f.legMode : 0;
        if (!continuous) c.used=0;
        c.cursor=(c.cursor+1)%6;
        if(c.used<6) ++c.used;
        auto& latest=c.samples[c.cursor];
        c.layoutKey=key;
        latest.pelvis=pelvis;
        latest.us=pair.timeUs;
        std::memcpy(latest.eye,pair.eyeOrigin,sizeof(latest.eye));
        std::memcpy(latest.raw.data(),original.data(),u.bytes);
        // Integrate 1/30 s in the verified pelvis frame or the original
        // moving view frame. Midpoints between samples divide the interval. A held
        // animation step advances every render even if the next key repeats.
        unsigned frames=0;
        float weights[6]{}, shifts[6][3]{};
        uint64_t end=pair.timeUs;
        const uint64_t begin=end>33333 ? end-33333 : 0;
        for(unsigned i=0;i<c.used && end>begin;++i) {
            const auto& sample=c.samples[(c.cursor+6-i)%6];
            const auto mid=i+1<c.used ? (sample.us+c.samples[(c.cursor+5-i)%6].us)/2 : begin;
            const auto start=mid>begin ? mid : begin;
            weights[i]=float(end-start);
            for(int j=0;j<3;++j) shifts[i][j]=pair.eyeOrigin[j]-sample.eye[j];
            end=start;
            ++frames;
        }
        for(size_t bone=0;bone<u.bytes/sizeof(halo3_avatar::GpuMatrix);++bone) {
            if(key && bone==layout->index[0] && !bridge) {
                c.pose[bone]=original[bone];
                continue;
            }
            auto result=original[bone];
            float total=0;
            const float zero[3]{};
            for(unsigned i=(key && bone==layout->index[0]) ? 0u : frames;i>0;--i) {
                const unsigned k=i-1;
                const auto& sample=c.samples[(c.cursor+6-k)%6];
                auto value=sample.raw[bone];
                if(key) {
                    if(k) value=pelvis.Carry(sample.pelvis,value);
                } else for(int j=0;j<3;++j) value[j*4+3]+=shifts[k][j];
                total+=weights[k];
                result=i==frames ? value : halo3_avatar::SmoothCarriedBone(result,value,zero,weights[k]/total);
            }
            if(bridge) {
                // After reacquisition both consecutive roots are trusted.
                // Carry the previous display with the new root during the fade.
                if(key && !switched) {
                    const auto& prior=c.samples[(c.cursor+5)%6];
                    const auto carried=pelvis.Carry(prior.pelvis,c.pose[bone]);
                    result=halo3_avatar::SmoothCarriedBone(carried,result,zero,fade);
                } else result=halo3_avatar::SmoothCarriedBone(c.pose[bone],result,movement,fade);
            }
            if(layout && f.legStrength<100 && (continuous || bridge))
                result=halo3_avatar::SmoothCarriedBone(result,original[bone],zero,1.f-.01f*f.legStrength);
            c.pose[bone]=result;
        }
        if((continuous || bridge) && pair.nativeAnimation) {
            runtime.nativeLegs.fetch_add(1,std::memory_order_relaxed);
        } else if (continuous) {
            auto& samples=u.object==pair.seatUnit ? runtime.carriedBodySamples : runtime.carriedGunSamples;
            samples.fetch_add(1,std::memory_order_relaxed);
        }
        c.legs=u.legs;c.scale=pair.animationScale;c.epoch=pair.animationEpoch;
        c.unit=pair.seatUnit; c.weapon=pair.carriedWeapon; c.generation=pair.seatGeneration;
        c.object=u.object; c.model=u.model; c.meshRegion=u.meshRegion; c.bytes=u.bytes;
        c.nonce=pair.nonce; c.timeUs=pair.timeUs;
        std::memcpy(c.origin,pair.eyeOrigin,sizeof(c.origin));
    }
    return c;
}
void ObserveNativeLegs() noexcept {
    const auto& u=uploadScope;
    if(!LocalHeadEye() || pair.legConflict || u.model!=pair.legTag || !u.mapped ||
       !LocalLegOwner(u.object,true) || !u.bytes || u.bytes%sizeof(halo3_avatar::GpuMatrix) ||
       u.bytes>51*sizeof(halo3_avatar::GpuMatrix)) return;
    const unsigned eye=unsigned(g_stereoEye.load(std::memory_order_relaxed));
    if(eye>1) return;
    halo3_avatar::GpuPose original;
    __try {
        std::memcpy(original.data(),u.mapped,u.bytes);
        const bool filter=halo3_chest::target==halo3_chest::Target::Color &&
            u.object==pair.seatUnit && pair.fpOnly && pair.legRegions==3 && pair.legMask==3;
        const unsigned count=unsigned(u.bytes/sizeof(halo3_avatar::GpuMatrix));
        const bool bypass=pair.sample.cameraMotion!=h3_upper::CameraMotion::Build102 ||
                          !pair.sample.legMode || !pair.sample.legStrength;
        if(filter && bypass) pair.sample.nativeBypass=true;
        // The unfiltered baseline needs the same airborne probes. Validate
        // directly against this upload without advancing any pose filter.
        const auto* layout=filter ? &LearnLegLayout(original.data(),count,u) : nullptr;
        const auto* animation=layout && !bypass ? &AnimationPose(original,layout) : nullptr;
        const auto& result=animation ? animation->pose : original;
        if(animation) std::memcpy(u.mapped,result.data(),u.bytes);
        if(!filter && halo3_chest::target!=halo3_chest::Target::Color) return;
        halo3_avatar::PelvisFrame observed{};
        bool rejected=false;
        const bool identified=animation ? animation->layoutKey!=0 :
            layout && NativeLayoutKey(*layout,original,observed,rejected)!=0;
        if(identified) {
            auto& f=pair.sample;
            for(unsigned j=0;j<jointCount;++j) {
                const unsigned i=layout->index[j];
                const auto bind=pair.probes[j].bind;
                const auto raw=SkinPoint(original[i],bind);
                const auto point=SkinPoint(result[i],bind);
                if(!std::isfinite(raw.x+raw.y+raw.z+point.x+point.y+point.z)) continue;
                if(!eye) f.rawJoint[j]=raw;
                f.seen[eye]|=1u<<j;
                f.joints[eye][j]=point;
            }
        } else for(unsigned i=0;i<count;++i)
            ObserveLegMatrix(original[i],result[i],eye);
        if(pair.poseClock && !pair.sample.firstWriteUs[eye])
            pair.sample.firstWriteUs[eye]=pair.poseClock();
    } __except(EXCEPTION_EXECUTE_HANDLER) {runtime.legRefused.fetch_add(1,std::memory_order_relaxed);}
}
void RotateLegUpload() noexcept {
    const auto& u=uploadScope;
    if(!LocalHeadEye() || pair.legConflict || u.model!=pair.legTag || !pair.legs.valid ||
       !LocalLegOwner(u.object,true) || !u.mapped || !u.bytes || u.bytes%sizeof(halo3_avatar::GpuMatrix) ||
       u.bytes>51*sizeof(halo3_avatar::GpuMatrix)) return;
    halo3_avatar::GpuPose original,corrected;
    volatile bool writing=false;
    __try {
        std::memcpy(original.data(),u.mapped,u.bytes);
        static thread_local LegRootSlot slot{};
        ResolveSubmittedRoot(original.data(),unsigned(u.bytes/sizeof(halo3_avatar::GpuMatrix)),u,slot);
        std::memcpy(corrected.data(),original.data(),u.bytes);
        for(size_t i=0;i<u.bytes/sizeof(halo3_avatar::GpuMatrix);++i) {
            const bool ok=pair.pelvis.active ? pair.pelvis.Apply(corrected[i].data()) :
                h3_upper::RotatePalette(corrected[i].data(),pair.legs);
            if(!ok) {
                runtime.legRefused.fetch_add(1,std::memory_order_relaxed);
                return;
            }
        }
        const unsigned count=unsigned(u.bytes/sizeof(halo3_avatar::GpuMatrix));
        LegLayout* layout=nullptr;
        unsigned rebased=0;
        if(pair.fpOnly && u.object==pair.seatUnit && pair.pelvis.active &&
           pair.legRegions==3 && pair.legMask==3 && pair.sample.nonce && pair.sample.available) {
            airPlan.BeginFlight(u);
            layout=&LearnLegLayout(original.data(),count,u);
            rebased=RebaseAirJoints(*layout,original,corrected,count);
            // A layout or validation failure retires the plan for later
            // pairs. Do not switch modes between eyes of the current pair.
            if(pair.sample.airPlan && rebased!=VerifiedJoints(*layout)) {
                airPlan.enabled=airPlan.pending=false;
                runtime.airRejected.fetch_add(1,std::memory_order_relaxed);
            }
        }
        writing=true;
        std::memcpy(u.mapped,corrected.data(),u.bytes);
        runtime.legWrites.fetch_add(1,std::memory_order_relaxed);
        if(pair.sample.nonce) {
            ++pair.sample.writes;
            const unsigned eye=unsigned(g_stereoEye.load(std::memory_order_relaxed));
            if(eye<2 && rebased && layout) {
                pair.sample.rebased[eye]|=rebased;
                pair.sample.seen[eye]|=rebased;
                for(unsigned j=0;j<jointCount;++j) if(rebased&(1u<<j))
                    pair.sample.joints[eye][j]=SkinPoint(corrected[layout->index[j]],pair.probes[j].bind);
            }
            if(eye<2 && pair.poseClock && !pair.sample.firstWriteUs[eye])
                pair.sample.firstWriteUs[eye]=pair.poseClock();
            if(pair.pelvis.active && eye<2 && pair.sample.available)
                for(size_t i=0;i<u.bytes/sizeof(halo3_avatar::GpuMatrix) &&
                    pair.sample.seen[eye]!=pair.sample.available;++i)
                    ObserveLegMatrix(original[i],corrected[i],eye);
            if(pair.pelvis.active && !pair.sample.matched)
                for(size_t i=0;i<u.bytes/sizeof(halo3_avatar::GpuMatrix);++i)
                    if(MatchesPelvis(original[i],pair.rootSkin,pair.upperScale)) {
                        pair.sample.matched=true;
                        break;
                    }
            if(!pair.sample.sampled && g_stereoEye.load(std::memory_order_relaxed)==0) {
                pair.sample.tag=u.model;
                pair.sample.mesh=u.meshRegion;
                pair.sample.bytes=u.bytes;
                const auto& m=corrected[0];
                pair.sample.skin={m[3],m[7],m[11]};
                pair.sample.sampled=true;
            }
        }
        RecordLegMotion(corrected[0]);
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        if(writing) {
            __try {std::memcpy(u.mapped,original.data(),u.bytes);}
            __except(EXCEPTION_EXECUTE_HANDLER) {}
        }
        runtime.legRefused.fetch_add(1,std::memory_order_relaxed);
    }
}
// Observe final color palette translations relative to the center eye.
// Compare identical mesh slots only. These are skin transforms, not vertices.
void ObserveChestUpload(const halo3_avatar::GpuPose& pose) noexcept {
    const auto& u=uploadScope;
    auto& f=pair.sample;
    if(!pair.nativeAnimation || !LocalHeadEye() || halo3_chest::target!=halo3_chest::Target::Color ||
       !f.nonce || !(f.scale>0.f)) return;
    struct History {
        uint64_t nonce{},epoch{};
        uint32_t unit{},generation{},model{},mesh{},bytes{};
        bool secondary{};
        float scale{};
        unsigned eyes{};
        h3_upper::V points[halo3_avatar::Capacity]{};
    };
    static thread_local History cache[16]{};
    auto* slot=cache;
    bool same=false;
    for(auto& h:cache) {
        if(h.unit==f.unit && h.generation==f.generation && h.model==u.model &&
           h.mesh==u.meshRegion && h.bytes==u.bytes && h.secondary==u.secondary &&
           h.epoch==f.epoch && h.scale==f.scale) {slot=&h;same=true;break;}
        if(h.nonce<slot->nonce) slot=&h;
    }
    auto& h=*slot;
    const unsigned bit=1u<<unsigned(g_stereoEye.load(std::memory_order_relaxed));
    const bool stereo=same && h.nonce==f.nonce;
    if(stereo && (h.eyes&bit)) return;
    const bool step=same && h.nonce+1==f.nonce && f.dt>0.f;
    float peak=0;
    for(unsigned i=0;i<u.bytes/sizeof(halo3_avatar::GpuMatrix);++i) {
        const auto& m=pose[i];
        const h3_upper::V v{m[3]-f.eye.x,m[7]-f.eye.y,m[11]-f.eye.z};
        if(step || stereo) {
            const auto d=h3_upper::SuitPose::Sub(v,h.points[i]);
            peak=(std::max)(peak,h3_upper::SuitPose::Dot(d,d));
        }
        if(!stereo) h.points[i]=v;
    }
    const float mm=std::sqrt(peak)*1000.f/f.scale;
    if(stereo) {
        ++f.chestStereo;
        f.chestMismatch=(std::max)(f.chestMismatch,mm);
        h.eyes|=bit;
        return;
    }
    if(step) {
        ++f.chestSteps;
        f.chestPeak=(std::max)(f.chestPeak,mm);
    }
    h.nonce=f.nonce;h.epoch=f.epoch;h.unit=f.unit;h.generation=f.generation;
    h.model=u.model;h.mesh=u.meshRegion;h.bytes=u.bytes;h.secondary=u.secondary;
    h.scale=f.scale;h.eyes=bit;
}
// Chest-only draws need a translation of the current pose, with no carried-item history.
void OffsetChestUpload() noexcept {
    const auto& u = uploadScope;
    if (!u.mapped || !u.bytes || u.bytes % sizeof(halo3_avatar::GpuMatrix) ||
        u.bytes > sizeof(halo3_avatar::GpuPose)) return;
    if(u.secondary && (halo3_chest::target!=halo3_chest::Target::Color ||
       !LocalHeadEye() || !pair.keepNative || pair.alignment.hide)) return;
    runtime.chestUploads.fetch_add(1, std::memory_order_relaxed);
    using halo3_chest::Target;
    auto& targetCount = halo3_chest::target==Target::Color ? runtime.chestColor :
        halo3_chest::target==Target::DepthOnly ? runtime.chestDepth : runtime.chestUnclassified;
    targetCount.fetch_add(1, std::memory_order_relaxed);
    // Do not read mapped write-combined memory for an unshifted chest.
    const bool rotate=pair.upperBody.valid && pair.linkedTag==u.model &&
        u.object==pair.seatUnit && (pair.alignment.active || std::fabs(pair.upperBody.sine)>0.0001f);
    if (!rotate && pair.carriedOffset[0]==0.f && pair.carriedOffset[1]==0.f) return;
    halo3_avatar::GpuPose original;
    volatile bool saved = false;
    __try {
        std::memcpy(original.data(), u.mapped, u.bytes);
        saved = true;
        if (rotate) {
            halo3_avatar::GpuPose corrected;
            // The suit basis and fit were solved against this frame's skeleton.
            // Filtering its input separately introduces a relative phase error.
            std::memcpy(corrected.data(),original.data(),u.bytes);
            for (size_t bone=0;bone<u.bytes/sizeof(halo3_avatar::GpuMatrix);++bone)
                if(!(pair.suit.active ? pair.suit.Apply(corrected[bone].data()) :
                     h3_upper::RotatePalette(corrected[bone].data(),pair.upperBody)) ||
                   !pair.alignment.Apply(corrected[bone].data())) return;
            std::memcpy(u.mapped,corrected.data(),u.bytes);
            ObserveChestUpload(corrected);
            if(u.secondary) runtime.secondaryWrites.fetch_add(1,std::memory_order_relaxed);
            runtime.linkedWrites.fetch_add(1,std::memory_order_relaxed);
            return;
        }
        auto* output = static_cast<uint8_t*>(u.mapped);
        for (size_t bone = 0; bone < u.bytes / sizeof(halo3_avatar::GpuMatrix); ++bone) {
            for (unsigned axis = 0; axis < 2; ++axis) {
                const size_t element = axis * 4 + 3;
                const float value = original[bone][element] + pair.carriedOffset[axis];
                std::memcpy(output + bone * sizeof(halo3_avatar::GpuMatrix) + element * sizeof(float),
                            &value, sizeof(value));
            }
        }
        runtime.chestWrites.fetch_add(1, std::memory_order_relaxed);
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        if (saved) {
            __try { std::memcpy(u.mapped, original.data(), u.bytes); }
            __except(EXCEPTION_EXECUTE_HANDLER) {}
        }
        Fault();
    }
}
void FilterCarriedUpload() noexcept {
    const auto& u=uploadScope;
    if (!u.mapped || !u.bytes || u.bytes%sizeof(halo3_avatar::GpuMatrix) ||
        u.bytes>sizeof(halo3_avatar::GpuPose)) return;
    halo3_avatar::GpuPose original;
    volatile bool backedUp=false;
    __try {
        std::memcpy(original.data(),u.mapped,u.bytes);
        backedUp=true;
        auto& c=AnimationPose(original);
        std::memcpy(u.mapped,c.pose.data(),u.bytes);
        if (pair.carriedOffset[0] || pair.carriedOffset[1] || pair.carriedOffset[2]) {
            auto* bytes=static_cast<uint8_t*>(u.mapped);
            for (size_t bone=0; bone<u.bytes/sizeof(halo3_avatar::GpuMatrix); ++bone) {
                for (int axis=0; axis<3; ++axis) {
                    const size_t element=axis*4+3;
                    const float shifted=c.pose[bone][element]+pair.carriedOffset[axis];
                    std::memcpy(bytes+bone*sizeof(halo3_avatar::GpuMatrix)+element*sizeof(float), &shifted, sizeof(shifted));
                }
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        if (backedUp) {
            __try { std::memcpy(u.mapped,original.data(),u.bytes); }
            __except(EXCEPTION_EXECUTE_HANDLER) {}
        }
    }
}
__declspec(noinline) bool SafeCapture(uint32_t unit,void* info,Candidate& out) {
    volatile bool fault=false;bool result=false;
    __try{result=Capture(unit,info,out);}__except(EXCEPTION_EXECUTE_HANDLER){fault=true;}
    if(fault)Fault();return result;
}
__declspec(noinline) bool SafePrepare(Candidate& candidate) {
    volatile bool fault=false;bool result=false;
    __try{result=Prepare(candidate);}__except(EXCEPTION_EXECUTE_HANDLER){fault=true;}
    if(fault)Fault();return result;
}
__declspec(noinline) bool SafeFp(void* model,void* info) {
    volatile bool fault=false;bool result=false;
    __try{result=IsOwnFpRow(model,info);}__except(EXCEPTION_EXECUTE_HANDLER){fault=true;}
    if(fault)Fault();return result;
}
__declspec(noinline) bool SafeSelect(void* mesh,UploadScope& scope) {
    volatile bool fault=false;bool result=false;
    __try{result=SelectUpload(mesh,scope);}__except(EXCEPTION_EXECUTE_HANDLER){fault=true;}
    if(fault)Fault();return result;
}
bool StageRegionChange(void* info,unsigned meshCount) {
    if(regionScope.info!=info||regionScope.changed||meshCount>halo3_avatar::RegionCapacity)return false;
    const auto* bytes=static_cast<const uint8_t*>(info);
    std::memcpy(&regionScope.tag,bytes+4,4);std::memcpy(&regionScope.unit,bytes+0x48,4);
    std::memcpy(&regionScope.designator,bytes+8,4);std::memcpy(&regionScope.beforeCount,bytes,4);
    regionScope.afterCount=regionScope.beforeCount;regionScope.meshCount=meshCount;
    std::memcpy(regionScope.before.data(),bytes+0xE,meshCount*2);
    regionScope.after=regionScope.before;regionScope.changed=true;return true;
}
__declspec(noinline) void RestoreRegions(bool interrupted=false);
__declspec(noinline) bool Hide(void* info) {
    volatile bool fault=false;bool result=false;
    __try{if(StageRegionChange(info,0)){regionScope.afterCount=0;*static_cast<volatile uint32_t*>(info)=0;result=true;}}
    __except(EXCEPTION_EXECUTE_HANDLER){fault=true;}
    if(fault){RestoreRegions(true);Fault();}return result;
}
// The row's head (and, asked, lower body) regions left out, staged in the submit that asked.
__declspec(noinline) bool MaskInfo(void* info,const halo3_avatar::Profile& profile,bool hideLower) {
    volatile bool fault=false;bool result=false;
    __try {
        const auto* bytes=static_cast<const uint8_t*>(info);
        std::array<int16_t,halo3_avatar::RegionCapacity> meshes{};
        const auto count=*reinterpret_cast<const volatile uint32_t*>(bytes);
        if(count==profile.regions&&count<=meshes.size()) {
            std::memcpy(meshes.data(),bytes+0xE,count*2);
            if(halo3_avatar::MaskRegions(profile,hideLower,count,meshes)&&StageRegionChange(info,count)) {
                regionScope.after=meshes;
                std::memcpy(static_cast<uint8_t*>(info)+0xE,meshes.data(),count*2);result=true;
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER){fault=true;}
    if(fault){RestoreRegions(true);Fault();}return result;
}
bool Mask(Candidate& c) {return MaskInfo(c.info,c.profile,pair.hideLower);}
// A seat's body: exactly `mask`'s regions of a row of `regions` regions left out, staged in the submit that asked.
__declspec(noinline) bool MaskInfoRegions(void* info,unsigned regions,uint16_t mask) {
    volatile bool fault=false;bool result=false;
    __try {
        const auto* bytes=static_cast<const uint8_t*>(info);
        std::array<int16_t,halo3_avatar::RegionCapacity> meshes{};
        const auto count=*reinterpret_cast<const volatile uint32_t*>(bytes);
        if(count==regions&&count<=meshes.size()&&StageRegionChange(info,count)) {
            std::memcpy(meshes.data(),bytes+0xE,count*2);
            for(unsigned i=0;i<count;++i)if(mask&(1u<<i))meshes[i]=-1;
            regionScope.after=meshes;
            std::memcpy(static_cast<uint8_t*>(info)+0xE,meshes.data(),count*2);result=true;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER){fault=true;}
    if(fault){RestoreRegions(true);Fault();}return result;
}
__declspec(noinline) void RestoreRegions(bool interrupted) {
    volatile bool fault=false;
    __try {
        const auto& s=regionScope;
        if(s.changed&&s.info) {
            auto* bytes=static_cast<uint8_t*>(s.info);
            uint32_t tag{},unit{},designator{},count{};
            std::memcpy(&tag,bytes+4,4);std::memcpy(&unit,bytes+0x48,4);
            std::memcpy(&designator,bytes+8,4);std::memcpy(&count,bytes,4);
            if(tag==s.tag&&unit==s.unit&&designator==s.designator&&
               ((count==s.afterCount&&std::memcmp(bytes+0xE,s.after.data(),s.meshCount*2)==0)||
                (interrupted&&(count==s.beforeCount||count==s.afterCount)))) {
                // The interrupted-write path runs immediately in the same
                // callback, before any native consumer/reuse. Restore changed
                // words only: an unchanged read-only page needs no write.
                auto* meshes=reinterpret_cast<volatile int16_t*>(bytes+0xE);
                for(unsigned i=0;i<s.meshCount;++i)if(meshes[i]!=s.before[i])meshes[i]=s.before[i];
                if(count!=s.beforeCount)*reinterpret_cast<volatile uint32_t*>(bytes)=s.beforeCount;
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER){fault=true;}
    if(fault)Fault();
}
void __fastcall SubmitAHook(uintptr_t view,void* info,uint64_t flags,uint8_t a,uint8_t b,uint8_t c) {
    runtime.callbacks.fetch_add(1,std::memory_order_acq_rel);
    const RegionScope previous=regionScope;regionScope={};regionScope.info=info;
    regionScope.path=1;regionScope.submitFlags=flags;
    regionScope.arguments=unsigned(a)|(unsigned(b)<<8)|(unsigned(c)<<16);
    __try {runtime.submitA(view,info,flags,a,b,c);}
    __finally {RestoreRegions();regionScope=previous;runtime.callbacks.fetch_sub(1,std::memory_order_acq_rel);}
}
void __fastcall SubmitBHook(uintptr_t view,void* info,uint8_t a,uint8_t b) {
    runtime.callbacks.fetch_add(1,std::memory_order_acq_rel);
    const RegionScope previous=regionScope;regionScope={};regionScope.info=info;
    regionScope.path=2;regionScope.arguments=unsigned(a)|(unsigned(b)<<8);
    __try {runtime.submitB(view,info,a,b);}
    __finally {RestoreRegions();regionScope=previous;runtime.callbacks.fetch_sub(1,std::memory_order_acq_rel);}
}
uint64_t __fastcall ExcludeHook(int32_t user,uint32_t object) {
    runtime.callbacks.fetch_add(1,std::memory_order_acq_rel);
    uint64_t result=0;
    __try {
        result=runtime.exclude(user,object);
        // Keep the original call site requirement for seated, fallen and IK
        // bodies. Only the on-foot chest has a direct-call exception.
        if(user==0 && object!=UINT32_MAX &&
           ((object==pair.unit&&PairCurrent())||(object==pair.seatUnit&&SeatBodyCurrent()))) {
            const uintptr_t caller=HALOMCCVR_GAME_RETURN_ADDRESS();
            const bool exact=caller==runtime.base+0x252C7A;
            const bool chest=pair.chestOnly && object==pair.seatUnit;
            const bool direct=chest && HALOMCCVR_GAME_CALLER_UNKNOWN(caller) && LocalHeadEye();
            if(chest) {
                auto& counter=!result ? runtime.chestAllowed : exact ? runtime.chestExact :
                    direct ? runtime.chestDirect : runtime.chestRejected;
                counter.fetch_add(1,std::memory_order_relaxed);
                if(result && !exact && !direct)
                    runtime.chestRejectedCaller.store(caller,std::memory_order_relaxed);
            }
            if(result && (exact || direct) &&
               !(chest && (halo3_chest::NativePass() || pair.bodyMode==halo3_chest::BodyMode::Native)) &&
               !(pair.carriedWeapon!=UINT32_MAX && halo3_chest::NativePass())) {
                if(chest && pair.describe && LocalHeadEye())
                    pair.overrideEye=g_stereoEye.load(std::memory_order_relaxed);
                result=0;
            }
        }
    } __finally {runtime.callbacks.fetch_sub(1,std::memory_order_acq_rel);}
    return result;
}
uint8_t __fastcall ProducerHook(uint32_t object,float distance,uint32_t flags,uint32_t user,void* info) {
    runtime.callbacks.fetch_add(1,std::memory_order_acq_rel);uint8_t result=0;
    __try {
        const bool track=pair.chestOnly && !pair.nestedDepth && user==0 &&
            object==pair.seatUnit && pair.describe && LocalHeadEye();
        const int eye=g_stereoEye.load(std::memory_order_relaxed);
        const bool admitted=track && pair.overrideEye==eye;
        if(track) {
            pair.overrideEye=pair.producerEye=-1;
            pair.keepNative=false;
            pair.producedDesignator=UINT32_MAX;
        }
        result=runtime.producer(object,distance,flags,user,info);
        if(result && info && track) {
            __try {
                std::memcpy(&pair.producedDesignator,static_cast<const uint8_t*>(info)+8,4);
                pair.producerFlags=flags;pair.producedOwner=object;
                pair.producerEye=eye;pair.addedBody=admitted;
                std::memcpy(&pair.producedTag,static_cast<const uint8_t*>(info)+4,4);
                TraceLocalModel(static_cast<const uint8_t*>(info),nullptr,4);
            } __except(EXCEPTION_EXECUTE_HANDLER) {pair.producedDesignator=UINT32_MAX;}
        }
        if(!result&&pair.active&&!pair.nestedDepth&&object==pair.unit&&user==0)
            runtime.refusals.fetch_add(1,std::memory_order_relaxed);
        if(result&&pair.active&&!pair.nestedDepth&&object==pair.unit&&user==0) {
            if(!PairCurrent()){result=0;}
            else {
                Candidate* destination=nullptr;
                for(auto& c:pair.rows)if(c.occupied&&c.info==info){destination=&c;break;}
                if(!destination)for(auto& c:pair.rows)if(!c.occupied){destination=&c;break;}
                if(!destination||!SafeCapture(object,info,*destination)) {
                    runtime.refusals.fetch_add(1,std::memory_order_relaxed);result=0;pair.rejected=true;
                }
            }
        }
    } __finally {runtime.callbacks.fetch_sub(1,std::memory_order_acq_rel);}
    return result;
}
// A SEAT'S BODY: the occupant's own world row drawn with its head regions left out -- or, for a model whose head
// the mod does not know, not drawn at all, as the game has it -- and its first-person legs left out once that body
// is drawn, so the legs are not drawn twice. Both are staged in the submit that asked (StageRegionChange) and undone
// when it returns (RestoreRegions); the region routine has no other caller.
__declspec(noinline) void SeatBodyRegions(void* model,void* info) {
    volatile bool fault=false;
    __try {
        if(!model||!info||!SeatBodyCurrent())return;
        const auto* bytes=static_cast<const uint8_t*>(info);
        const auto* tag=static_cast<const uint8_t*>(model);
        uint32_t object{},flags{},checksum{},count{},extra{};
        std::memcpy(&object,bytes+0x48,4);std::memcpy(&flags,bytes+0x58,4);
        if(object!=pair.seatUnit && !(pair.chestOnly && (flags&0x10) && LocalLegOwner(object,true)))return;
        if(pair.chestOnly) TraceLocalModel(bytes,tag,regionScope.path);
        if((pair.chestOnly || pair.carriedWeapon!=UINT32_MAX) && halo3_chest::NativePass()) {
            runtime.shadowRows.fetch_add(1,std::memory_order_relaxed);
            return;
        }
        std::memcpy(&checksum,tag+8,4);std::memcpy(&count,tag+0x30,4);std::memcpy(&extra,tag+0xB0,4);
        if(flags&0x10) {
            if(pair.chestOnly) {
                // H3EK Chief fp_body carries only the lower body. Never infer
                // identity from node count or from the world model alone.
                if(TrackLegUpload() && !extra && checksum==353376263u && count==51 && LocalHeadEye()) {
                    uint32_t id{},regions{};
                    std::memcpy(&id,bytes+4,4);
                    std::memcpy(&regions,bytes,4);
                    if(id==UINT32_MAX || !regions || regions>halo3_avatar::RegionCapacity) return;
                    if(pair.legTag!=UINT32_MAX && (id!=pair.legTag || regions!=pair.legRegions))
                        pair.legConflict=true;
                    pair.legTag=id;
                    pair.legRegions=regions;
                    runtime.legRows.fetch_add(1,std::memory_order_relaxed);
                }
                return;
            }
            if(seatMemory.drawn&&seatMemory.unit==pair.seatUnit&&seatMemory.generation==pair.seatGeneration&&
               halo3_avatar::IsFpBodyPalette(checksum,count)&&Hide(info))
                runtime.seatLegs.fetch_add(1,std::memory_order_relaxed);
            return;
        }
        uint32_t regions{};std::memcpy(&regions,bytes,4);
        if(pair.chestOnly && object==pair.seatUnit) {
            pair.keepNative=false;
            const bool spartan=checksum==0x1708080Eu && regions==8 && count==51 && !extra;
            if(pair.bodyMode==halo3_chest::BodyMode::Native ||
               (spartan && flags==9 && pair.describe && KeepWorldRow(bytes))) {
                pair.keepNative=true;
                runtime.keptRows.fetch_add(1,std::memory_order_relaxed);
#if HALOMCCVR_RUST_IK
                if(spartan && pair.linkRequested && shoulderRig.nonce!=pair.nonce) {
                    uint32_t id{};std::memcpy(&id,bytes+4,4);
                    RememberShoulderRig(tag,id);
                }
#endif
                return;
            }
        }
        // SeatBodyRefusal: 1 a skeleton the mod does not know, 2 an instanced model, 3 another region count, 4 the
        // write was not staged.
        const halo3_avatar::SeatBodyModel* known=halo3_avatar::FindSeatBodyModel(checksum,count);
        uint32_t why=0;
        if(!known)why=1;
        else if(extra!=0)why=2;
        else if(regions!=known->regions)why=3;
        else {
            uint16_t hidden=known->head, retained=0;
            // Only the identified MP Spartan has separate pauldron rows.
            // Suppress only intersecting upper regions for both eyes. The
            // staged change is undone at the end of this local submit.
            if(pair.carriedClearance && pair.carriedWeapon!=UINT32_MAX && !pair.chestOnly &&
               checksum==0x1708080Eu && regions==8 && !halo3_chest::NativePass()) {
                hidden|=uint16_t((1u<<5)|(1u<<7));
                if(pair.clipArms) hidden|=1u;
                if(pair.hideCarriedChest || pair.clipChest) hidden|=0x0E;
#if HALOMCCVR_RUST_IK
                if(shoulderRig.nonce!=pair.nonce) {
                    uint32_t liveTag{};
                    std::memcpy(&liveTag,bytes+4,sizeof(liveTag));
                    RememberShoulderRig(tag,liveTag);
                }
#endif
            }
            if (pair.chestOnly || pair.hideCarriedChest) {
                const uint16_t chest=ChestRegionMask(tag,checksum,count,regions) & ~known->head;
                if (pair.chestOnly && !chest) runtime.missingChest.fetch_add(1,std::memory_order_relaxed);
                if (pair.chestOnly) {
                    // On the verified MP rig, regions 1/2/3 are body/chest/chest_shared.
                    // Never substitute untracked limbs for a missing torso or a stale selection.
                    const bool spartan=checksum==0x1708080Eu && regions==8;
                    uint16_t selected=chest;
                    if (pair.chestRegion==-2) selected=0;
                    const uint16_t selectable=spartan ? uint16_t(0x000E) :
                        uint16_t(((1u<<regions)-1u) & ~known->head);
                    if(spartan && pair.chestRegion!=-2) selected=selectable;
                    halo3_chest::selectable.store(selectable,std::memory_order_relaxed);
                    if (pair.chestRegion>=0 && unsigned(pair.chestRegion)<regions &&
                        (selectable & (1u<<pair.chestRegion))) selected=uint16_t(1u<<pair.chestRegion);
                    uint16_t visible=0;
                    for(unsigned i=0;i<regions;++i) {
                        int16_t index=-1;
                        std::memcpy(&index,bytes+0xE + 2*i,2);
                        if(index>=0) visible|=uint16_t(1u<<i);
                    }
                    if (pair.chestRegion!=-2) {
                        if (!(selected & visible)) selected=spartan ? selectable : chest;
                        hidden |= uint16_t(~selected);
                    }
                    if(spartan && pair.linkRequested) {
                        // StageRegionChange has not populated regionScope.tag yet.
                        uint32_t liveTag{};
                        std::memcpy(&liveTag,bytes+4,sizeof(liveTag));
                        // Exclude the shared body mesh in armor-only mode. Never
                        // fall back to the undersuit if no armor is equipped.
                        if(pair.armorOnly) selected &= uint16_t(0x000C);
                        if(!pair.upperBody.valid || pair.linkedTag!=liveTag ||
                           pair.alignment.hide) selected=0;
                        hidden |= uint16_t(~selected);
                    }
                    runtime.chestSelected.store(selected, std::memory_order_relaxed);
                    retained=uint16_t(visible & ~hidden);
                    runtime.chestVisible.store(retained, std::memory_order_relaxed);
                    runtime.chestModel.store(checksum, std::memory_order_relaxed);
                } else hidden |= chest;
            }
            if (!MaskInfoRegions(info,regions,hidden)) why=4;
            else if (pair.chestOnly) {
#if HALOMCCVR_RUST_IK
                // Keep identifying the rig even while the collar is suppressed.
                if(pair.linkRequested && checksum==0x1708080Eu && regions==8 && shoulderRig.nonce!=pair.nonce)
                    RememberShoulderRig(tag,regionScope.tag);
#endif
                if(retained) {
                    const int eye=g_stereoEye.load(std::memory_order_relaxed);
                    if(eye==0) runtime.chestLeft.fetch_add(1,std::memory_order_relaxed);
                    if(eye==1) runtime.chestRight.fetch_add(1,std::memory_order_relaxed);
                    pair.chestMask = retained;
                    pair.chestTag = regionScope.tag;
                    pair.chestModelValid = true;
                    runtime.chestDraws.fetch_add(1,std::memory_order_relaxed);
                }
            }
        }
        const bool drawn=why==0;
#if HALOMCCVR_DEV_DIAGNOSTICS
        // Dev builds' probe (dev_seat_body_probe): an unknown model is drawn with one region left out instead.
        const int32_t probe=runtime.seatProbe.load(std::memory_order_relaxed);
        if((why==1||why==3)&&probe>=0&&uint32_t(probe)<regions&&regions<=halo3_avatar::RegionCapacity&&
           StageRegionChange(info,regions)) {
            std::memcpy(regionScope.after.data(),bytes+0xE,regions*2);
            regionScope.after[size_t(probe)]=-1;
            std::memcpy(static_cast<uint8_t*>(info)+0xE,regionScope.after.data(),regions*2);
            runtime.seatProbed.fetch_add(1,std::memory_order_relaxed);
        }
        else
#endif
        if(!drawn)(void)Hide(info);
        if(!drawn) {
            runtime.seatRefusedChecksum.store(checksum,std::memory_order_relaxed);
            runtime.seatRefusedNodes.store(count,std::memory_order_relaxed);
            runtime.seatRefusedRegions.store(regions,std::memory_order_relaxed);
            runtime.seatRefusedWhy.store(why,std::memory_order_relaxed);
        }
        if (!pair.chestOnly) seatMemory={pair.seatUnit,pair.seatGeneration,drawn};
        (drawn?runtime.seatDrawn:runtime.seatRefused).fetch_add(1,std::memory_order_relaxed);
    } __except(EXCEPTION_EXECUTE_HANDLER){fault=true;}
    if(fault){RestoreRegions(true);Fault();}
}
// A CAMERA'S "hideRegions": the seat's vehicle's own rows drawn without the regions its camera names, staged in the
// submit that asked and undone when it returns, as the seated body's are. A row of another render model or region
// count than the one the cold worker read is left as it is (a model swapped since, or another object's row).
__declspec(noinline) void VehicleHideRegions(void* info) {
    volatile bool fault=false;
    __try {
        if(!info||!pair.hideMask||pair.hideGeneration!=runtime.generation.load(std::memory_order_acquire)||
           !SeatBodyGate())return;
        const auto* bytes=static_cast<const uint8_t*>(info);
        uint32_t object{},flags{},tag{},count{};
        std::memcpy(&object,bytes+0x48,4);
        if(object!=pair.hideObject)return;
        std::memcpy(&flags,bytes+0x58,4);std::memcpy(&tag,bytes+4,4);std::memcpy(&count,bytes,4);
        if(flags&0x10)return;
        if((tag&0xFFFFu)!=pair.hideModel||count!=pair.hideRegions||count>halo3_avatar::RegionCapacity) {
            runtime.partsMismatched.fetch_add(1,std::memory_order_relaxed);return;}
        if(MaskInfoRegions(info,count,uint16_t(pair.hideMask)))runtime.partsHidden.fetch_add(1,std::memory_order_relaxed);
    } __except(EXCEPTION_EXECUTE_HANDLER){fault=true;}
    if(fault){RestoreRegions(true);Fault();}
}
void __fastcall RegionsHook(void* model,void* info) {
    runtime.callbacks.fetch_add(1,std::memory_order_acq_rel);
    __try {
        runtime.regions(model,info); // customization is native's last region writer
        if(pair.active&&!pair.nestedDepth) {
            Candidate* candidate=nullptr;
            for(auto& c:pair.rows)if(c.occupied&&c.info==info){candidate=&c;break;}
            if(candidate) {
                if(!PairCurrent()||pair.fpAdmitted||
                   (!candidate->ready&&!SafePrepare(*candidate))||!Mask(*candidate)) {
                    Hide(info);pair.rejected=true;
                    runtime.refusals.fetch_add(1,std::memory_order_relaxed);
                    if(!pair.wristsValid)runtime.ordering.fetch_add(1,std::memory_order_relaxed);
                } else {candidate->ready=true;pair.ready=true;}
            } else if(SafeFp(model,info)) {
                if(PairCurrent()&&pair.ready)Hide(info);
                else {pair.fpAdmitted=true;pair.rejected=true;}
            }
        } else if(pair.seatBody&&!pair.nestedDepth) {
            SeatBodyRegions(model,info);
        }
        if(pair.hideMask&&!pair.nestedDepth)VehicleHideRegions(info);
    } __finally {runtime.callbacks.fetch_sub(1,std::memory_order_acq_rel);}
}
void __fastcall UploadHook(void* mesh,uint8_t flags) {
    runtime.callbacks.fetch_add(1,std::memory_order_acq_rel);
    const UploadScope previous=uploadScope;uploadScope={};
    __try {
        if(CarriedUpload()) SelectCarriedMesh(mesh);
        else if(PairCurrent())(void)SafeSelect(mesh,uploadScope);
        if (uploadScope.object!=UINT32_MAX || uploadScope.candidate) {
            uploadScope.nonce=pair.nonce;
            if (pair.chestOnly && !uploadScope.legs) runtime.chestMeshes.fetch_add(1,std::memory_order_relaxed);
        }
        runtime.upload(mesh,flags);
    } __finally {uploadScope=previous;runtime.callbacks.fetch_sub(1,std::memory_order_acq_rel);}
}
// Invoked only within the selected native upload, with the same thread-local
// lease and a live owner. A caller we can name must always match exactly.
bool DirectPalette() noexcept {
    const auto& u=uploadScope;
    if (!u.nonce || u.nonce!=pair.nonce || !pair.leased) return false;
    if (u.candidate) {
        const int eye=g_stereoEye.load(std::memory_order_relaxed);
        return (eye==0 || eye==1) && u.candidate->ready && u.candidate->unit==pair.unit;
    }
    if (!LocalHeadEye() || u.model==UINT32_MAX || uint16_t(u.meshRegion)==UINT16_MAX) return false;
    if (!pair.chestOnly)
        return pair.carriedWeapon!=UINT32_MAX && (u.object==pair.seatUnit || u.object==pair.carriedWeapon);
    if(u.legs) return TrackLegUpload() && !pair.legConflict && LocalLegOwner(u.object,true) &&
        u.model==pair.legTag && (u.meshRegion>>16)<pair.legRegions;
    const unsigned region=u.meshRegion>>16;
    return u.object==pair.seatUnit && pair.chestModelValid && u.model==pair.chestTag &&
        region<halo3_avatar::RegionCapacity && (pair.chestMask & (1u<<region));
}
void* __fastcall MapHook(int32_t slot,uint32_t bytes,uint32_t* output) {
    runtime.callbacks.fetch_add(1,std::memory_order_acq_rel);void* result=nullptr;
    __try {
        result=runtime.map(slot,bytes,output);
        auto& u=uploadScope;
        if(slot==0 && (u.candidate || u.object!=UINT32_MAX)) {
            const uintptr_t caller=HALOMCCVR_GAME_RETURN_ADDRESS();
            const bool direct=HALOMCCVR_GAME_CALLER_UNKNOWN(caller) && DirectPalette();
            if(pair.chestOnly && !u.legs) runtime.lastMapCaller.store(caller,std::memory_order_relaxed);
            // A second map before a commit makes ownership ambiguous.
            if(u.mapped) u.ambiguous=true;
            u.mapped=nullptr;
            if(!u.ambiguous && result && bytes && bytes<=sizeof(halo3_avatar::GpuPose) &&
               bytes%sizeof(halo3_avatar::GpuMatrix)==0 && (caller==runtime.base+0x2B5512 || direct) &&
               (u.candidate ? PairCurrent() && bytes==u.count*0x30 : CarriedUpload())) {
                u.mapped=result;u.bytes=bytes;
                if(pair.chestOnly && !u.legs) {
                    runtime.chestMaps.fetch_add(1,std::memory_order_relaxed);
                    if(direct) runtime.chestDirectMaps.fetch_add(1,std::memory_order_relaxed);
                }
            }
        }
    } __finally {runtime.callbacks.fetch_sub(1,std::memory_order_acq_rel);}
    return result;
}
__declspec(noinline) bool CopyPrivate() {
    volatile bool fault=false,backedUp=false;bool result=false;
    std::array<uint8_t,halo3_avatar::Capacity*0x30> original{};
    __try {
        const auto& u=uploadScope;
        if(u.candidate&&u.mapped&&u.bytes&&u.bytes<=original.size()&&
           u.count<=halo3_avatar::Capacity&&u.first<=halo3_avatar::Capacity-u.count&&
           u.first<=u.candidate->profile.count&&
           u.count<=u.candidate->profile.count-u.first&&u.bytes==u.count*0x30) {
            std::memcpy(original.data(),u.mapped,u.bytes);backedUp=true;
            std::memcpy(u.mapped,u.candidate->gpu.data()+u.first,u.bytes);result=true;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER){fault=true;}
    if(fault) {
        if(backedUp) {__try {std::memcpy(uploadScope.mapped,original.data(),uploadScope.bytes);}
            __except(EXCEPTION_EXECUTE_HANDLER) {}}
        Fault();
    }
    return result;
}
void __fastcall CommitHook(int32_t slot,uint32_t baseRegister) {
    runtime.callbacks.fetch_add(1,std::memory_order_acq_rel);
    __try {
        auto& u=uploadScope;
        if(slot==0 && u.mapped) {
            const uintptr_t caller=HALOMCCVR_GAME_RETURN_ADDRESS();
            const bool direct=HALOMCCVR_GAME_CALLER_UNKNOWN(caller) && DirectPalette();
            if(pair.chestOnly && !u.legs) runtime.lastCommitCaller.store(caller,std::memory_order_relaxed);
            if(baseRegister==12 && u.nonce==pair.nonce && (caller==runtime.base+0x2B5538 || direct)) {
                if(u.object!=UINT32_MAX && CarriedUpload()) {
                    if(halo3_chest::NativePass())
                        runtime.shadowUploads.fetch_add(1,std::memory_order_relaxed);
                    else if(u.legs && pair.nativeAnimation) ObserveNativeLegs();
                    else if(u.legs) RotateLegUpload();
                    else if(pair.chestOnly) {
                        if(direct) runtime.chestDirectCommits.fetch_add(1,std::memory_order_relaxed);
                        OffsetChestUpload();
                    } else FilterCarriedUpload();
                } else if(u.candidate && PairCurrent() && CopyPrivate()) {
                    runtime.uploads.fetch_add(1,std::memory_order_relaxed);
                }
            }
            u.mapped=nullptr; // even an unrelated commit consumes this mapping
        }
        runtime.commit(slot,baseRegister); // preserve stock exceptions/effects
    } __finally {runtime.callbacks.fetch_sub(1,std::memory_order_acq_rel);}
}
}
