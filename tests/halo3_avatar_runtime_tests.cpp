#include <windows.h>
#include <atomic>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "../src/dll/game_tls.h"
static uintptr_t testReturnAddress=0;
static bool testLifted=false;
static std::atomic<int> g_stereoEye{0};
#undef HALOMCCVR_GAME_CALLER_UNKNOWN
#define HALOMCCVR_GAME_CALLER_UNKNOWN(caller) (testLifted && !(caller))
#define _ReturnAddress() reinterpret_cast<void*>(testReturnAddress)
#include "../src/dll/halo3_avatar_backend.inl"
#undef _ReturnAddress
#undef HALOMCCVR_GAME_CALLER_UNKNOWN
namespace {
unsigned checks=0,failures=0;
void Check(bool value,const char* name){++checks;if(!value){++failures;std::printf("FAIL: %s\n",name);}}
using namespace halo3_avatar_native;
std::array<uint8_t,0x60> body{},fp{},other{};
std::array<uint8_t,halo3_avatar::Capacity*0x30> mapped{},submitted{};
bool live=true,prepare=true,sourceFault=false,sourceResult=true,stockThrow=false,identityReplace=false;
unsigned stockRegions=0,stockProducer=0,stockSubmit=0,stockUpload=0,stockMap=0,stockCommit=0;
uint32_t drawRegionCount=0;int16_t drawHead=0;
constexpr DWORD NativeException=0xE042A713;
template<class T>void Put(std::array<uint8_t,0x60>& data,size_t at,T value){std::memcpy(data.data()+at,&value,sizeof(value));}
template<class T>T Get(const void* data,size_t at=0){T v{};std::memcpy(&v,static_cast<const uint8_t*>(data)+at,sizeof(v));return v;}
uint64_t __fastcall NativeExclude(int32_t,uint32_t){return 1;}
uint8_t __fastcall NativeProducer(uint32_t,float,uint32_t,uint32_t,void*){++stockProducer;return 1;}
void __fastcall NativeRegions(void*,void*){++stockRegions;}
void* __fastcall NativeMap(int32_t,uint32_t,uint32_t*){++stockMap;return mapped.data();}
void __fastcall NativeCommit(int32_t,uint32_t){++stockCommit;submitted=mapped;}
bool carriedFixture=false;
float carriedX=0.f;
enum class UploadCase { Exact, Direct, WrongMap, WrongCommit, WrongRegister, WrongSize, DoubleMap, Stale };
UploadCase uploadCase=UploadCase::Exact;
void __fastcall NativeUpload(void*,uint8_t) {
    ++stockUpload;uint32_t output=0;
    const auto before=testReturnAddress;
    testReturnAddress=uploadCase==UploadCase::Exact ? runtime.base+0x2B5512 :
        uploadCase==UploadCase::WrongMap ? runtime.base+1 : 0;
    if (uploadCase==UploadCase::DoubleMap) (void)MapHook(0,96,&output);
    auto* dst=MapHook(0,uploadCase==UploadCase::WrongSize ? 95u : 96u,&output);
    std::memset(dst,0x17,2*0x30);
    if (carriedFixture) {
        const halo3_avatar::GpuMatrix bone{1,0,0,carriedX, 0,1,0,0, 0,0,1,0};
        std::memcpy(dst,bone.data(),sizeof(bone));
        std::memcpy(static_cast<uint8_t*>(dst)+sizeof(bone),bone.data(),sizeof(bone));
    }
    testReturnAddress=uploadCase==UploadCase::Exact ? runtime.base+0x2B5538 :
        uploadCase==UploadCase::WrongCommit ? runtime.base+1 : 0;
    if(uploadCase==UploadCase::Stale) ++pair.nonce;
    if(uploadCase==UploadCase::WrongRegister) CommitHook(0,11);
    CommitHook(0,12);
    testReturnAddress=before;
}
void* submitModel=nullptr; // the render model the region routine is handed (a seat's body reads it)
bool seatGate=true;
void SubmitBody(void* info) {
    ++stockSubmit;RegionsHook(submitModel,info);
    drawRegionCount=Get<uint32_t>(info);drawHead=Get<int16_t>(info,0x12);
    if(drawRegionCount && CarriedUpload()) {
        std::array<uint8_t,0x60> mesh{};
        Put(mesh,8,info);
        UploadHook(mesh.data(),0);
    } else if(drawRegionCount) UploadHook(info,0);
    if(identityReplace) *reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(info)+0x48)=0xDEAD0004;
    if(stockThrow)RaiseException(NativeException,0,0,nullptr);
}
void __fastcall NativeA(uintptr_t,void* info,uint64_t,uint8_t,uint8_t,uint8_t){SubmitBody(info);}
void __fastcall NativeB(uintptr_t,void* info,uint8_t,uint8_t){SubmitBody(info);}
void Reset() {
    pair={};uploadScope={};regionScope={};runtime.base=0x180000000;runtime.generation.store(7);
    runtime.enabled.store(true);runtime.faulted.store(false);runtime.callbacks.store(0);
    runtime.exclude=NativeExclude;runtime.producer=NativeProducer;runtime.regions=NativeRegions;
    runtime.upload=NativeUpload;runtime.map=NativeMap;runtime.commit=NativeCommit;
    runtime.submitA=NativeA;runtime.submitB=NativeB;
    live=prepare=sourceResult=true;sourceFault=stockThrow=identityReplace=false;
    stockRegions=stockProducer=stockSubmit=stockUpload=stockMap=stockCommit=0;
    body={};fp={};other={};mapped={};submitted={};
    for(auto* data:{&body,&fp,&other}) {
        Put(*data,0,uint32_t(6));Put(*data,4,uint32_t(0xA5000009));Put(*data,8,uint32_t(0x700));
        Put(*data,0x48,uint32_t(0xAA000005));
        for(unsigned i=0;i<6;++i)Put(*data,0xE + 2*i,int16_t(i));
    }
    Put(fp,0x58,uint32_t(0x10));Put(other,0x48,uint32_t(0xBB000005));
    pair.active=true;pair.unit=0xAA000005;pair.generation=7;pair.serial=100;pair.epoch=3;pair.wristsValid=true;
    testReturnAddress=runtime.base+0x252C7A;
    testLifted=false;uploadCase=UploadCase::Exact;g_stereoEye.store(0);
}
bool NativeSubmitThrows() {
    volatile bool observed=false;
    __try{SubmitAHook(0,body.data(),0,0,0,0);}
    __except(GetExceptionCode()==NativeException?EXCEPTION_EXECUTE_HANDLER:EXCEPTION_CONTINUE_SEARCH){observed=true;}
    return observed;
}
}
namespace halo3_avatar_native {
uint16_t ChestRegionMask(const uint8_t*,uint32_t checksum,uint32_t nodes,uint32_t regions) {
    return (checksum==0x17121B0D && nodes==51 && regions==6) ? 2u : 0u;
}
bool Current() noexcept{return live&&runtime.enabled.load()&&!runtime.faulted.load();}
bool SeatBodyGate() noexcept{return seatGate&&runtime.enabled.load()&&!runtime.faulted.load();}
bool HeadCameraGate() noexcept{return live&&runtime.enabled.load()&&!runtime.faulted.load();}
bool Capture(uint32_t unit,void* info,Candidate& out) {
    if(sourceFault){volatile auto ignored=*reinterpret_cast<volatile uint32_t*>(uintptr_t(1));(void)ignored;}
    if(!sourceResult)return false;
    Candidate c{};c.info=info;c.unit=unit;c.tag=Get<uint32_t>(info,4);c.designator=Get<uint32_t>(info,8);
    if(!halo3_avatar::SelectProfile(0x17121B0D,51,c.profile))return false;
    c.occupied=true;out=c;return true;
}
bool Prepare(Candidate& c) {
    if(!prepare||!pair.wristsValid)return false;
    for(auto& m:c.gpu)for(auto& x:m)x=4.25f;
    c.ready=true;return true;
}
bool IsOwnFpRow(void*,void* info){return (Get<uint32_t>(info,0x58)&0x10)!=0&&Get<uint32_t>(info,0x48)==pair.unit;}
bool SelectUpload(void* mesh,UploadScope& scope) {
    for(auto& c:pair.rows)if(c.info==mesh&&c.ready){scope={&c,1,2,nullptr,0};return true;}
    return false;
}
}
int main() {
    using namespace halo3_avatar_native;
    Reset();Check(BeginPairState(),"first render pair lease acquired");
    pair.active=true;pair.unit=0xAA000005;pair.generation=7;pair.serial=100;pair.epoch=3;
    FpReceipt receipt{};receipt.unit=pair.unit;receipt.generation=7;receipt.serial=100;receipt.epoch=3;
    receipt.nonce=pair.nonce;receipt.valid=true;receipt.checksum=504041493;receipt.count=37;
    AdoptReceipt(receipt);Check(pair.wristsValid,"current leased observer receipt admitted");
    EndPairState();Check(runtime.callbacks.load()==0,"pair lease drained");
    Check(BeginPairState(),"second render pair lease acquired");
    pair.active=true;pair.unit=0xAA000005;pair.generation=7;pair.serial=100;pair.epoch=3;
    AdoptReceipt(receipt);Check(!pair.wristsValid,"same tracking serial cannot revive earlier render pair wrists");
    receipt.nonce=pair.nonce;AdoptReceipt(receipt);Check(pair.wristsValid,"new pair own observer resumes avatar");
    Check(!BeginPairState()&&!PairCurrent(),"nested render cannot use outer avatar ownership");
    EndPairState();Check(PairCurrent(),"nested exit restores outer pair");
    EndPairState();Check(runtime.callbacks.load()==0&&!pair.leased,"all pair leases released");
    Reset();Check(ExcludeHook(0,pair.unit)==0,"exact own full local handle admitted");
    Check(ExcludeHook(0,0xBB000005)==1&&ExcludeHook(1,pair.unit)==1,"same low index remote salt and other user preserved");
    testReturnAddress=runtime.base+0x252C79;Check(ExcludeHook(0,pair.unit)==1,"unrelated predicate call site retained");
    Reset();const auto nativeBody=body;
    Check(ProducerHook(pair.unit,1,0,0,body.data())==1,"successful local world row captured after native producer");
    SubmitAHook(0,body.data(),0,0,0,0);
    Check(stockProducer==1&&stockRegions==1&&stockSubmit==1&&stockUpload==1&&stockMap==1&&stockCommit==1,"every original called once");
    Check(drawRegionCount==6&&drawHead==-1,"head removed only inside native region submission");
    Check(body==nativeBody,"all avatar region writes restored after submission");
    float uploaded{};std::memcpy(&uploaded,submitted.data(),4);
    Check(uploaded==4.25f,"native Map buffer replaced before native commit");
    Check(pair.ready&&runtime.callbacks.load()==0,"prepared avatar and drained callbacks");
    const auto nativeFp=fp;SubmitBHook(0,fp.data(),0,0);
    Check(drawRegionCount==0&&fp==nativeFp,"only same-pair FP geometry hidden then count restored");
    const auto beforeOther=other;SubmitAHook(0,other.data(),0,0,0,0);
    Check(drawRegionCount==6&&other==beforeOther,"remote draw remains stock");
    Check(submitted[0]==0x17,"unowned Map/commit retains native upload");
    Check(ProducerHook(pair.unit,1,0,0,body.data())==1,"second eye captures regenerated local row");
    SubmitBHook(0,body.data(),0,0);Check(body==nativeBody&&drawHead==-1,"second eye native state not contaminated");
    testLifted=true;pair.leased=true;pair.nonce=23;uploadCase=UploadCase::Direct;
    UploadHook(body.data(),0);
    Check(Get<float>(submitted.data())==4.25f,"direct IK upload requires an identified ready candidate");
    UploadHook(other.data(),0);
    Check(submitted[0]==0x17,"direct IK leaves other meshes untouched");
    Reset();pair.wristsValid=false;ProducerHook(pair.unit,1,0,0,body.data());SubmitAHook(0,body.data(),0,0,0,0);
    Check(pair.rejected&&drawRegionCount==0&&body==nativeBody,"missing current wrists drop only optional world body");
    SubmitBHook(0,fp.data(),0,0);Check(drawRegionCount==6,"refused avatar preserves working FP geometry");
    Reset();SubmitBHook(0,fp.data(),0,0);Check(pair.fpAdmitted&&pair.rejected,"FP-first ordering refuses whole-pair avatar");
    Check(ProducerHook(pair.unit,1,0,0,body.data())==0,"later world row cannot create doubled hands");
    Reset();sourceFault=true;
    Check(ProducerHook(pair.unit,1,0,0,body.data())==0&&runtime.faulted.load()&&stockProducer==1,"actual source AV publishes optional fault after stock producer");
    Check(runtime.callbacks.load()==0,"faulted producer releases callback");
    Reset();ProducerHook(pair.unit,1,0,0,body.data());stockThrow=true;
    Check(NativeSubmitThrows(),"native submit exception propagates unchanged");
    Check(body==nativeBody&&runtime.callbacks.load()==0&&!regionScope.info,"native exception restores region bytes and all scopes");
    Reset();ProducerHook(pair.unit,1,0,0,body.data());identityReplace=true;SubmitAHook(0,body.data(),0,0,0,0);
    Check(Get<uint32_t>(body.data(),0x48)==0xDEAD0004&&Get<int16_t>(body.data(),0x12)==-1,"reused native row is never overwritten during restoration");
    Reset();Check(!SafeFp(nullptr,reinterpret_cast<void*>(uintptr_t(1)))&&runtime.faulted.load(),"actual identity AV isolated");
    Reset();regionScope.info=reinterpret_cast<void*>(uintptr_t(1));
    Check(!Hide(regionScope.info)&&runtime.faulted.load(),"actual hide AV isolated");
    Reset();Candidate c{};c.info=reinterpret_cast<void*>(uintptr_t(1));halo3_avatar::SelectProfile(0x17121B0D,51,c.profile);
    Check(!Mask(c)&&runtime.faulted.load(),"actual mask AV isolated");
    Reset();ProducerHook(pair.unit,1,0,0,body.data());runtime.generation.store(8);
    SubmitAHook(0,body.data(),0,0,0,0);Check(drawRegionCount==0&&!pair.ready,"generation rollover cannot consume prior pose");
    Reset();ProducerHook(pair.unit,1,0,0,body.data());SafePrepare(pair.rows[0]);
    SYSTEM_INFO system{};GetSystemInfo(&system);const size_t page=system.dwPageSize;
    auto* memory=static_cast<uint8_t*>(VirtualAlloc(nullptr,page*2,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    Check(memory!=nullptr,"allocate actual mixed-protection GPU fixture");
    if(memory) {
        auto* destination=memory+page-48;std::memset(destination,0x65,96);DWORD old=0;
        Check(VirtualProtect(memory+page,page,PAGE_READONLY,&old)!=0,"protect second GPU page");
        uploadScope={&pair.rows[0],1,2,destination,96};
        Check(!CopyPrivate()&&runtime.faulted.load(),"partial private GPU AV isolates optional body");
        bool original=true;for(unsigned i=0;i<96;++i)original&=destination[i]==0x65;
        Check(original,"bounded GPU before-image restores writable partial copy");
        VirtualFree(memory,0,MEM_RELEASE);
    }
    Reset();memory=static_cast<uint8_t*>(VirtualAlloc(nullptr,page*2,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE));
    Check(memory!=nullptr,"allocate actual mixed-protection region fixture");
    if(memory) {
        auto* info=memory+page-22;std::memcpy(info,body.data(),body.size());DWORD old=0;
        Check(VirtualProtect(memory+page,page,PAGE_READONLY,&old)!=0,"protect region tail and identity page");
        Candidate interrupted{};interrupted.info=info;
        halo3_avatar::SelectProfile(0x17121B0D,51,interrupted.profile);
        regionScope={};regionScope.info=info;pair.hideLower=true;
        Check(!Mask(interrupted)&&runtime.faulted.load(),"partial region write AV isolated");
        Check(std::memcmp(info,body.data(),body.size())==0,"interrupted region write restores entire before-image and count");
        RestoreRegions();Check(std::memcmp(info,body.data(),body.size())==0,"later finally preserves already-restored row");
        VirtualFree(memory,0,MEM_RELEASE);
    }
    // A SEAT'S BODY (a vehicle camera's "showHeadlessBody"): the avatar is off in a seat; the occupant's own world row is
    // drawn as the game poses it, without its head, and its first-person legs are left out once that body is drawn.
    std::array<uint8_t,0xC0> chief{},legs{},unknown{};
    const auto PutAt=[](std::array<uint8_t,0xC0>& data,size_t at,uint32_t value){std::memcpy(data.data()+at,&value,4);};
    PutAt(chief,8,0x17121B0D);PutAt(chief,0x30,51);
    PutAt(legs,8,353376263u);PutAt(legs,0x30,51);
    PutAt(unknown,8,0x12345678);PutAt(unknown,0x30,51);
    const auto SeatReset=[] {
        Reset();pair.active=false;pair.unit=UINT32_MAX;
        pair.seatBody=true;pair.seatUnit=0xAA000005;pair.seatGeneration=7;seatGate=true;seatMemory={};
    };
    SeatReset();
    {
        carriedFixture=true;
        pair.headCamera=true;pair.carriedWeapon=0xF0000007;
        std::array<uint8_t,0x60> mesh{}, weapon=body;
        Put(weapon,0x48,pair.carriedWeapon);
        for (auto* row : {&body,&weapon}) {
            Put(mesh,8,row->data());
            pair.nonce=50;pair.timeUs=100000;carriedX=0.f;
            UploadHook(mesh.data(),0);
            pair.nonce++;pair.timeUs+=14000;carriedX=.4f;
            UploadHook(mesh.data(),0);
            const float first=Get<float>(submitted.data(),12);
            Check(first>0.f&&first<.4f,"frame between native aim steps for local body and gun");
            UploadHook(mesh.data(),0);
            Check(Get<float>(submitted.data(),12)==first,"both stereo eyes share the same carried pose");
            pair.carriedOffset[0]=.125f;
            UploadHook(mesh.data(),0);
            Check(Get<float>(submitted.data(),12)==first+.125f,"offset applies to the rendered pose");
            UploadHook(mesh.data(),0);
            Check(Get<float>(submitted.data(),12)==first+.125f,"offset never feeds back between draws");
            pair.carriedOffset[0]=0;
            pair.nonce++;pair.timeUs+=14000;
            UploadHook(mesh.data(),0);
            Check(Get<float>(submitted.data(),12)>first,"next rendered frame advances with unchanged native aim");
        }
        pair.leased=true;testLifted=true;uploadCase=UploadCase::Direct;
        const auto samples=runtime.carriedGunSamples.load();
        pair.nonce++;pair.timeUs+=14000;carriedX=.8f;UploadHook(mesh.data(),0);
        Check(runtime.carriedGunSamples.load()==samples+1 && Get<float>(submitted.data(),12)<.8f,
              "direct carried upload continues interpolation");
        Put(mesh,8,other.data());carriedX=.6f;UploadHook(mesh.data(),0);
        Check(Get<float>(submitted.data(),12)==.6f,"a remote player retains the native pose");
        carriedFixture=false;
    }
    SeatReset();
    Check(ExcludeHook(0,0xAA000005)==0,"a seat's body: the occupant's own world row is produced");
    Check(ExcludeHook(0,0xBB000005)==1&&ExcludeHook(1,0xAA000005)==1,"nobody else's, and for no other user");
    testReturnAddress=runtime.base+0x252C79;Check(ExcludeHook(0,0xAA000005)==1,"at no other caller of the predicate");
    testLifted=true;testReturnAddress=0;pair.leased=true;pair.nonce=9;
    Check(ExcludeHook(0,pair.seatUnit)==1,"no unknown caller exception for a vehicle");
    pair.headCamera=true;
    Check(ExcludeHook(0,pair.seatUnit)==1,"no unknown caller exception for a fallen body");
    pair.chestOnly=true;testLifted=false;
    Check(ExcludeHook(0,pair.seatUnit)==1,"MCC rejects a zero caller");
    testLifted=true;
    Check(ExcludeHook(0,pair.seatUnit)==0 && runtime.chestDirect.load()==1,"Reclaimer admits own on-foot chest");
    Check(ExcludeHook(0,0xBB000005)==1 && ExcludeHook(1,pair.seatUnit)==1,"wrong object salt or user retained");
    pair.nestedDepth=1;Check(ExcludeHook(0,pair.seatUnit)==1,"nested pass retained");pair.nestedDepth=0;
    g_stereoEye.store(-1);Check(ExcludeHook(0,pair.seatUnit)==1,"no eye retained");g_stereoEye.store(1);
    pair.leased=false;Check(ExcludeHook(0,pair.seatUnit)==1,"expired lease retained");pair.leased=true;
    testReturnAddress=runtime.base+1;
    Check(ExcludeHook(0,pair.seatUnit)==1 && runtime.chestRejectedCaller.load()==testReturnAddress,
          "known unrelated caller retained and reported");
    SeatReset();seatGate=false;Check(ExcludeHook(0,0xAA000005)==1,"never outside a VR gameplay frame");
    SeatReset();pair.seatGeneration=6;Check(ExcludeHook(0,0xAA000005)==1,"never for another hook generation");
    SeatReset();pair.seatBody=false;Check(ExcludeHook(0,0xAA000005)==1,"never without a camera asking for it");
    SeatReset();seatGate=false;pair.headCamera=true;
    Check(ExcludeHook(0,0xAA000005)==0,"a head camera can mask its own body without a seat");
    live=false;
    Check(ExcludeHook(0,0xAA000005)==1,"a retired head camera leaves the body alone");
    SeatReset();const auto seatRow=body;const uint64_t drawnBefore=runtime.seatDrawn.load();submitModel=chief.data();
    SubmitAHook(0,body.data(),0,0,0,0);
    Check(drawRegionCount==6&&drawHead==-1&&body==seatRow,"the seated body is drawn without its head, then restored");
    Check(runtime.seatDrawn.load()==drawnBefore+1&&submitted[0]==0x17,"counted, and posed by the game itself");
    submitModel=legs.data();const auto seatLegs=fp;SubmitBHook(0,fp.data(),0,0);
    Check(drawRegionCount==0&&fp==seatLegs,"its first-person legs are left out once the body is drawn, then restored");
    SeatReset();pair.chestOnly=pair.headCamera=true;submitModel=chief.data();
    regionScope.info=body.data();RegionsHook(submitModel,body.data());
    for(unsigned i=0;i<6;++i) Check(Get<int16_t>(body.data(),0xE + 2*i)==(i==1?1:-1),"only the chest drawn on foot");
    RestoreRegions();Check(body==seatRow,"on-foot chest draw restores the player's native selections");
    submitModel=legs.data();SubmitBHook(0,fp.data(),0,0);
    Check(drawRegionCount==6,"chest preview keeps native first-person legs");
    for(bool lifted : {false,true}) {
        SeatReset();
        pair.chestOnly=pair.headCamera=pair.leased=true;
        pair.nonce=900;pair.legs.valid=1;pair.legs.pivot={1,0,0};
        pair.legs.cosine=-1;pair.legs.sine=0;
        carriedFixture=true;carriedX=1.25f;
        testLifted=lifted;uploadCase=lifted ? UploadCase::Direct : UploadCase::Exact;
        submitModel=unknown.data();SubmitBHook(0,fp.data(),0,0);
        Check(Get<float>(submitted.data(),12)==1.25f,"unrecognized FP stays native");
        submitModel=legs.data();
        for(int eye : {0,1}) {
            g_stereoEye.store(eye);
            SubmitBHook(0,fp.data(),0,0);
            Check(Get<float>(submitted.data(),12)==.75f && Get<float>(submitted.data(),0)==-1.f,
                  "identified local leg mesh uses same rotation for each eye");
        }
        std::array<uint8_t,0x60> legMesh{};
        Put(legMesh,8,fp.data());
        pair.legTag=UINT32_MAX;
        pair.isLegMesh=[](uint32_t id,unsigned regions,bool firstPerson) {
            return firstPerson && id==0xA5000009u && regions==6;
        };
        UploadHook(legMesh.data(),0);
        Check(Get<float>(submitted.data(),12)==.75f,"resolve cached FP legs without a region callback");
        pair.fpOwners[0]=0xD0000001;
        Put(fp,0x48,pair.fpOwners[0]);UploadHook(legMesh.data(),0);
        Check(Get<float>(submitted.data(),12)==.75f,"verified FP body with locally equipped owner");
        Put(fp,0x58,uint32_t(0));UploadHook(legMesh.data(),0);
        Check(Get<float>(submitted.data(),12)==1.25f,"held world mesh stays native");
        Put(fp,0x58,uint32_t(0x10));Put(fp,0x48,pair.seatUnit);
        Check(halo3_chest::ShadowSurface(1024,1024,1,true,true,true,true) &&
              !halo3_chest::ShadowSurface(1024,1024,1,true,true,false,true) &&
              !halo3_chest::ShadowSurface(2048,2208,1,true,false,false,false) &&
              !halo3_chest::ShadowSurface(1024,1024,1,true,true,true,false),"shadow target filters");
        halo3_chest::target=halo3_chest::Target::Unknown;
        halo3_chest::NoteTargets(true,true,true);
        UploadHook(legMesh.data(),0);
        Check(Get<float>(submitted.data(),12)==1.25f,"shadow upload retains native pose");
        regionScope={};regionScope.info=body.data();
        const auto beforeShadow=body;
        RegionsHook(chief.data(),body.data());
        Check(body==beforeShadow && !regionScope.changed,"shadow keeps full native regions");
        halo3_chest::NoteTargets(true,true);
        UploadHook(legMesh.data(),0);
        Check(Get<float>(submitted.data(),12)==.75f,"color pass resumes correction");
        halo3_chest::target=halo3_chest::Target::Idle;
        Put(fp,0x48,uint32_t(0xBB000005));UploadHook(legMesh.data(),0);
        Check(Get<float>(submitted.data(),12)==1.25f,"different salted owner cannot rotate");
        Put(fp,0x48,pair.seatUnit);Put(fp,4,uint32_t(0xA500000A));UploadHook(legMesh.data(),0);
        Check(Get<float>(submitted.data(),12)==1.25f,"other first-person tag cannot rotate");
        Put(fp,4,pair.legTag);g_stereoEye.store(-1);UploadHook(legMesh.data(),0);
        Check(Get<float>(submitted.data(),12)==1.25f,"never adjust legs outside an eye");
        g_stereoEye.store(0);
        pair.legTag=UINT32_MAX;
        pair.isLegMesh=[](uint32_t,unsigned,bool){return false;};
        pair.legRegion=[](uint32_t,unsigned){return 1u<<4;};
        pair.describe=[](ModelTrace& v,const uint8_t*){v.checksum=1234;};
        Put(legMesh,0x1C,uint16_t(1));UploadHook(legMesh.data(),0);
        Check(Get<float>(submitted.data(),12)==1.25f,"mixed model arm stays native");
        Put(legMesh,0x1C,uint16_t(4));UploadHook(legMesh.data(),0);
        Check(Get<float>(submitted.data(),12)==.75f,"rotate only identified mixed FP legs");
        Put(fp,0x58,uint32_t(0));UploadHook(legMesh.data(),0);
        Check(Get<float>(submitted.data(),12)==1.25f,"mixed world row keeps original pose");
        bool found=false;
        for(const auto& slot:traceSlots) {
            const auto& v=slot.data;
            if(v.path==3 && v.owner==pair.seatUnit && v.flags==0x10 &&
               v.checksum==1234 && v.uploaded==0x12) found=true;
        }
        Check(found,"record distinct upload regions on same model");
        Put(fp,0x58,uint32_t(0x10));
        carriedFixture=false;
    }
    {
        SeatReset();
        pair.fpOnly=true; // Submitted root learning also works with coupled view.
        pair.upperScale=1;
        pair.elevation.live=1;
        pair.sample.dt=.014f;
        pair.sample.available=1;
        pair.root={0,0,1};
        pair.rootSkin.translation[2]=1;
        pair.pelvis={{0,0,1},{0,0,1},{1,0,0},{0,1,0},{0,0,1},{1,0,0},1};
        UploadScope u{};
        u.object=pair.seatUnit;u.model=45;u.bytes=96;
        LegRootSlot slot{};
        halo3_avatar::GpuMatrix m[2]{{1,0,0,0,0,1,0,0,0,0,1,.5f},{1,0,0,0,0,1,0,0,0,0,1,1}};
        auto advance=[&](unsigned frame) {
            pair.nonce=pair.sample.nonce=frame;
            pair.rootChosen=pair.sample.submittedRoot=false;
            ResolveSubmittedRoot(m,2,u,slot);
        };
        advance(1);advance(2);advance(3);
        Check(pair.sample.learnedRoot && slot.index==1,"learn stable nonzero pelvis index");
        pair.elevation.phase=2;
        m[1]={0,-1,0,.1f,1,0,0,0,0,0,1,1.15f};
        advance(4);
        auto out=m[1];
        Check(pair.sample.submittedRoot && pair.pelvis.Apply(out.data()) &&
              out[0]==1 && out[3]==0 && out[11]==1,"airborne render root cancels native yaw and drift");
        m[1][3]=.2f;
        ResolveSubmittedRoot(m,2,u,slot);
        Check(pair.pelvis.origin.x==.1f,"one transform for all meshes and both eyes");
        m[1][3]=5;advance(5);
        Check(!pair.sample.submittedRoot,"reject implausible palette travel");
        m[1][3]=.1f;u.meshRegion=1;advance(6);
        Check(!pair.sample.submittedRoot,"never borrow another mesh's index");
        pair.elevation.phase=0;
        m[0]=m[1]={1,0,0,0,0,1,0,0,0,0,1,1};
        advance(7);
        Check(!slot.hits,"ambiguous roots cannot train the mapping");
    }
    {
        SeatReset();
        pair.upperScale=1;
        pair.sample.dt=.014f;
        pair.sample.available=0x7f;
        pair.elevation.live=1;
        pair.bankPelvis={{},{},{1,0,0},{0,1,0},{0,0,1},{1,0,0},1};
        UploadScope u{};
        u.object=pair.seatUnit;u.model=89;u.bytes=7*48;
        halo3_avatar::GpuPose m{};
        for(unsigned j=0;j<jointCount;++j) {
            const float z=1.f-.1f*j;
            pair.probes[j].skin.translation[2]=z;
            m[6-j]={1,0,0,0,0,1,0,0,0,0,1,z};
        }
        for(unsigned frame=10;frame<=12;++frame) {
            pair.nonce=frame;
            LearnLegLayout(m.data(),7,u);
            const auto& l=LearnLegLayout(m.data(),7,u);
            Check(l.index[3]==3 && l.hits[3]==frame-9,"learn once per stereo pair");
        }
        pair.nonce=13;
        pair.elevation.phase=2;
        for(auto& bone:m) bone[3]=.12f;
        pair.probes[3].skin.translation[0]=.04f;
        AirPlan plan{};
        plan.BeginFlight(u);
        Check(pair.sample.airPlan,"verified chain selected before the first upload");
        const auto& layout=LearnLegLayout(m.data(),7,u);
        auto out=m;
        Check(RebaseAirJoints(layout,m,out,7)==0x7f && out[3][3]==.04f && !out[0][3] &&
              m[0][3]==.12f,"air pose removes FP drift and keeps independent knee bend");
        m[0][3]=.72f;out=m;
        Check(RebaseAirJoints(layout,m,out,7)==0x7f && !out[0][3],
              "a wide one-hand swing cannot discard an identified foot");
        m[0][3]=2.f;out=m;
        Check(!RebaseAirJoints(layout,m,out,7) && out==m,"reject implausible foot atomically");
        pair.sample.available=0x3f;
        out=m;
        Check(!RebaseAirJoints(layout,m,out,7) && out==m,"missing foot refuses whole chain");
        ++pair.nonce;pair.checkedAir=false;
        plan.BeginFlight(u);
        Check(!pair.sample.airPlan,"incomplete bank disables both eyes");
        pair.sample.available=0x7f;
        LearnLegLayout(m.data(),7,u);
        ++pair.nonce;pair.checkedAir=false;pair.sample.twoHand=true;
        plan.BeginFlight(u);
        Check(!pair.sample.airPlan,"grip changes cannot re-enable joints mid-flight");
        m[0][3]=.12f;
        LearnLegLayout(m.data(),7,u);
        ++pair.nonce;pair.checkedAir=false;
        plan.BeginFlight(u);
        Check(pair.sample.airPlan,"verified bank recovers without landing or another grip change");
        const auto& recovered=LearnLegLayout(m.data(),7,u);
        out=m;
        Check(RebaseAirJoints(recovered,m,out,7)==0x7f,"recovered chain is applied in flight");
        ++pair.sample.epoch;++pair.nonce;
        const auto& fresh=LearnLegLayout(m.data(),7,u);
        Check(!RebaseAirJoints(fresh,m,out,7),"no stale limb indices after recenter");
    }
    {
        SeatReset();
        pair.headCamera=pair.leased=pair.nativeAnimation=pair.fpOnly=true;
        pair.legRegions=pair.legMask=3;
        pair.upperScale=pair.animationScale=1;
        pair.legTag=uploadScope.model=401;
        uploadScope.legs=true;
        uploadScope.object=pair.seatUnit;
        uploadScope.bytes=jointCount*sizeof(halo3_avatar::GpuMatrix);
        halo3_chest::target=halo3_chest::Target::Color;
        halo3_avatar::GpuPose raw{},skin{};
        uploadScope.mapped=skin.data();
        for(unsigned j=0;j<jointCount;++j) {
            const float z=1.f-.1f*j;
            pair.probes[j].skin.translation[2]=z;
            raw[6-j]={1,0,0,0,0,1,0,0,0,0,1,z};
        }
        auto camera=h3_upper::CameraMotion::Build102;
        auto draw=[&](unsigned frame,int mode=2,int strength=100,unsigned available=allLegJoints) {
            pair.sample={};
            pair.sample.cameraMotion=camera;
            pair.sample.available=available;
            pair.sample.legMode=mode;
            pair.sample.legStrength=strength;
            pair.nonce=pair.sample.nonce=frame;
            pair.timeUs=14000ull*frame;
            pair.sample.dt=.014f;
            pair.sample.nativeAnimation=true;
            for(int eye : {1,0}) {
                skin=raw;
                g_stereoEye.store(eye);
                ObserveNativeLegs();
            }
        };
        draw(801);draw(802);
        Check(pair.sample.nativeFallback,"wait for three pairs to verify native layout");
        draw(803);
        Check(pair.sample.nativePelvis && !pair.sample.nativeFallback,"verified native layout selected");
        Check(pair.sample.toPelvis==1 && pair.sample.legBridges==1,"one acquisition per stereo pair");
        pair.elevation.phase=2;
        for(auto& m:raw) m[3]=.12f;
        raw[3][3]+=.08f;
        draw(804);
        Check(skin[6]==raw[6] && skin[3][3]>.12f && skin[3][3]<.20f &&
              std::fabs(skin[0][3]-.12f)<.00001f,"current root with smoothed relative knee and carried foot");
        Check(pair.sample.seen[0]==allLegJoints && pair.sample.seen[1]==allLegJoints &&
              pair.sample.joints[0][3].x==pair.sample.joints[1][3].x &&
              pair.sample.rawJoint[3].x==raw[3][3],"airborne probes survive bank divergence in both eyes");
        raw[6][3]=1.f;
        draw(805);
        Check(pair.sample.nativeFallback && skin==raw,"reject distant root and reset on fallback");
        Check(pair.sample.legRejects==1 && pair.sample.toMoving==1 && !pair.sample.legBridges,
              "implausible pelvis cannot borrow the last displayed pose");
        raw[6][3]=.12f;
        ++uploadScope.meshRegion;
        draw(806);
        Check(pair.sample.nativeFallback && skin==raw,"new mesh never inherits a verified pelvis");
        pair.elevation.phase=0;
        for(auto& m:raw) m[3]=0.f;
        draw(807);draw(808);draw(809);draw(810);draw(811);
        raw[3][3]=.09f;
        draw(812,2,100,allLegJoints & ~(1u<<3));
        Check(pair.sample.toMoving==1 && pair.sample.legBridges==1 &&
              skin[3][3]>0.f && skin[3][3]<.09f,"missing knee bridges to moving frame");
        raw[3][3]=0.f;
        draw(813);draw(814);draw(815);
        Check(pair.sample.toPelvis==1 && pair.sample.legBridges==1 && skin[3][3]>0.f,
              "reacquisition carries displayed output without reusing unverified indices");
        draw(816,1);
        Check(pair.sample.nativeMoving && !pair.sample.nativePelvis && skin==raw,
              "Build 100 starts fresh even with a verified pelvis");
        raw[3][3]=.1f;
        draw(817,1);
        const float full=skin[3][3];
        Check(full>0.f && full<.1f,"Build 100 moving filter active");
        raw[3][3]=0.f;
        draw(818,0);
        Check(pair.sample.nativeBypass && skin==raw,"native bypass leaves both eyes untouched");
        draw(819,1);
        Check(skin==raw,"bypass broke old history");
        raw[3][3]=.1f;
        draw(820,1,50);
        Check(std::fabs(skin[3][3]-(.1f+full)*.5f)<.00001f,"half smoothing mixes with native");
        raw[3][3]=0.f;
        draw(821,1,0);
        Check(pair.sample.nativeBypass && skin==raw,"zero strength is exact bypass");
        for(auto movement : {h3_upper::CameraMotion::NativeXYZ,h3_upper::CameraMotion::NativeZ,
                             h3_upper::CameraMotion::Linked}) {
            camera=movement;
            pair.elevation.phase=0;
            raw[3][3]=0.f;
            const auto start=unsigned(pair.nonce)+1;
            draw(start);draw(start+1);draw(start+2);
            pair.elevation.phase=2;
            raw[3][3]=.13f;
            draw(start+3);
            Check(pair.sample.nativeBypass && !pair.sample.nativePelvis && !pair.sample.nativeFallback &&
                  skin==raw,"camera comparisons bypass saved leg smoothing");
            Check(pair.sample.seen[0]==allLegJoints && pair.sample.seen[1]==allLegJoints &&
                  pair.sample.joints[0][3].x==.13f && pair.sample.joints[1][3].x==.13f,
                  "unmodified airborne pose measured for each camera in both eyes");
        }
        halo3_chest::target=halo3_chest::Target::Unknown;
    }
    for(const uint32_t shared : {0x1AACu,0x1FA5u}) {
        SeatReset();
        pair.chestOnly=pair.headCamera=pair.leased=true;pair.nonce=910;
        pair.legs.valid=1;pair.legs.pivot={1,0,0};pair.legs.cosine=-1;
        pair.isLegMesh=[](uint32_t,unsigned,bool){return false;};
        pair.legRegion=[](uint32_t,unsigned n) -> unsigned {
            return n==3 ? halo3_chest::LowerMask(0x10090C0Eu,2,0xB4,0x1AAC,0xB4,0x1AAC) : 0;
        };
        Check(halo3_chest::LowerMask(0x10090C0Eu,2,0xB4,shared,0xB4,shared)==3 &&
              halo3_chest::LowerMask(0x1708080Eu,2,0xB4,shared,0xB4,shared)==2 &&
              halo3_chest::LowerMask(0x10090C0Eu,2,0xB4,shared,0xB4,UINT32_MAX)==2 &&
              halo3_chest::LowerMask(0x10090C0Eu,2,0xB4,shared,0xB4,42)==2,
              "only the known three-region lower body may use region zero");
        Put(fp,0,uint32_t(3));Put(fp,0x58,uint32_t(0x11));
        Put(fp,0x10,int16_t(-1));Put(fp,0x12,int16_t(-1));
        testLifted=true;uploadCase=UploadCase::Direct;
        std::array<uint8_t,0x60> mesh{};
        Put(mesh,8,fp.data());carriedFixture=true;carriedX=1.25f;
        for(int eye : {1,0}) {
            g_stereoEye.store(eye);UploadHook(mesh.data(),0);
            Check(Get<float>(submitted.data(),12)==.75f,"Reclaimer body-only upload corrected in both eyes");
        }
        if(shared==0x1AACu) {
            pair.legs.valid=0;
            pair.nativeAnimation=pair.sample.nativeAnimation=true;
            pair.sample.cameraMotion=h3_upper::CameraMotion::Build102;
            pair.animationScale=pair.upperScale=1;
            pair.sample.available=1;
            pair.probes[0].skin.translation[0]=carriedX;
            pair.timeUs=100000;
            halo3_chest::target=halo3_chest::Target::Color;
            UploadHook(mesh.data(),0);
            ++pair.nonce;pair.timeUs+=14000;carriedX=1.35f;
            pair.probes[0].skin.translation[0]=carriedX;
            pair.sample.seen[0]=0;
            for(int eye : {1,0}) {
                g_stereoEye.store(eye);UploadHook(mesh.data(),0);
                const float x=Get<float>(submitted.data(),12);
                Check(x>1.25f && x<1.35f,"stock legs interpolate a local animation step");
            }
            Check(pair.sample.seen[0]==1 && pair.sample.seen[1]==1 &&
                  pair.sample.joints[0][0].x==pair.sample.joints[1][0].x &&
                  pair.sample.rawJoint[0].x==carriedX,"stereo native joint telemetry");
            ++pair.animationEpoch;++pair.nonce;pair.timeUs+=14000;
            carriedX=1.25f;UploadHook(mesh.data(),0);
            Check(Get<float>(submitted.data(),12)==carriedX,"recenter clears native animation history");
            pair.nativeAnimation=false;pair.sample={};pair.legs.valid=1;
            halo3_chest::target=halo3_chest::Target::Unknown;
        }
        pair.pelvis={{1,0,1},{2,0,1},{0,1,0},{-1,0,0},{0,0,1},{1,0,0},1};
        pair.rootSkin.translation[0]=1.25f;
        pair.upperScale=1;
        pair.sample.nonce=pair.nonce;
        pair.sample.available=3;
        pair.probes[0].skin=pair.rootSkin;
        pair.probes[0].bind={.25f,0,0};
        pair.probes[1].skin.translation[0]=3;
        halo3_avatar::GpuMatrix limb{1,0,0,3,0,1,0,0,0,0,1,0};
        ObserveLegMatrix(limb,limb,0);
        Check(pair.sample.seen[0]==2 && !pair.sample.seen[1],"leg before root, left eye only");
        pair.sample.available|=4;
        pair.probes[2]=pair.probes[1];
        ObserveLegMatrix(limb,limb,1);
        Check(pair.sample.ambiguous==6 && !pair.sample.seen[1],"ambiguous limb is never assigned");
        for(int eye : {1,0}) {
            g_stereoEye.store(eye);UploadHook(mesh.data(),0);
            Check(Get<float>(submitted.data(),12)==2.f && Get<float>(submitted.data(),28)==-.25f,
                  "pelvis transformation replaces rather than doubles yaw in both eyes");
        }
        Check(pair.sample.writes==2 && pair.sample.sampled && pair.sample.matched,
              "pose diagnostics match root and count only private writes");
        Check(pair.sample.seen[0]==3 && pair.sample.seen[1]==1 &&
              pair.sample.joints[0][0].x==2.f && pair.sample.joints[1][0].y==-.5f,
              "recover post-correction joint from bind position in both eyes");
        Put(fp,0x48,uint32_t(0xD0000001));pair.fpOwners[0]=0xD0000001;
        UploadHook(mesh.data(),0);
        Check(Get<float>(submitted.data(),12)==1.25f,"held item cannot reuse biped leg tag");
        carriedFixture=false;
    }
    SeatReset();pair.hideCarriedChest=pair.headCamera=true;regionScope.info=body.data();
    RegionsHook(chief.data(),body.data());
    Check(Get<int16_t>(body.data(),0x10)==-1 && Get<int16_t>(body.data(),0x12)==-1 &&
          Get<int16_t>(body.data(),0x0e)==0,"turret can hide chest while showing arms with helmet hidden");
    RestoreRegions();
    SeatReset();submitModel=legs.data();SubmitBHook(0,fp.data(),0,0);
    Check(drawRegionCount==6,"first-person legs before any seated body is drawn are left as they are");
    SeatReset();submitModel=unknown.data();const uint64_t refusedBefore=runtime.seatRefused.load();
    SubmitAHook(0,body.data(),0,0,0,0);
    Check(drawRegionCount==0&&body==seatRow&&runtime.seatRefused.load()==refusedBefore+1,
        "a model whose head the mod does not know is not drawn at all");
    submitModel=legs.data();SubmitBHook(0,fp.data(),0,0);
    Check(drawRegionCount==6,"and the seat keeps the game's first-person legs");
    SeatReset();submitModel=chief.data();const auto otherRow=other;SubmitAHook(0,other.data(),0,0,0,0);
    Check(drawRegionCount==6&&drawHead==2&&other==otherRow,"another unit's body is drawn as the game has it");
    SeatReset();pair.seatBody=false;submitModel=chief.data();SubmitAHook(0,body.data(),0,0,0,0);
    Check(drawRegionCount==6&&drawHead==2,"without the camera asking, the seat is stock");
    SeatReset();submitModel=chief.data();stockThrow=true;
    Check(NativeSubmitThrows()&&body==seatRow&&!regionScope.info,"a native exception still restores the seated row");
    // The multiplayer Spartan: eight regions, its helmet the fifth.
    std::array<uint8_t,0xC0> spartan{};PutAt(spartan,8,0x1708080E);PutAt(spartan,0x30,51);
    {
        VisibilityPair proof{};
        proof.original[0]=1;proof.admitted[1]=3;
        Check(!proof.NativeSlot(),"single eye cannot identify native path");
        proof.original[0]=3;proof.admitted[0]=2;
        Check(!proof.NativeSlot(),"conflicting visibility overrides remain filtered");
        proof.admitted[0]=0;proof.ambiguous=true;
        Check(!proof.NativeSlot(),"repeated producer cannot identify native path");
    }
    for(unsigned nativeSlot : {2u,3u}) {
        lastVisibility={};
        for(unsigned run=0;run<4;++run) {
            SeatReset();pair.nonce=1000+run;pair.leased=pair.chestOnly=pair.headCamera=true;
            pair.describe=[](ModelTrace&,const uint8_t*){};
            pair.bodyMode=run==2 ? halo3_chest::BodyMode::FilterBoth :
                run==3 ? halo3_chest::BodyMode::Native : halo3_chest::BodyMode::Separate;
            Put(body,0,uint32_t(8));Put(body,0x58,uint32_t(9));
            for(unsigned i=0;i<8;++i)Put(body,0xE + 2*i,int16_t(i));
            const auto source=body;
            for(int eye : {1,0}) {
                g_stereoEye.store(eye);
                for(unsigned slot : {3u,2u}) {
                    if(slot!=nativeSlot) {
                        const auto exclude=ExcludeHook(0,pair.seatUnit);
                        Check(exclude==unsigned(run==3),"native control restores original exclusion");
                        if(exclude) continue;
                    }
                    ProducerHook(pair.seatUnit,1.f,0,0,body.data());
                    regionScope={};regionScope.info=body.data();regionScope.path=1;
                    regionScope.submitFlags=slot;regionScope.arguments=slot==3 ? 1 : 0;
                    RegionsHook(spartan.data(),body.data());
                    const bool keep=slot==nativeSlot && (run==1 || run==3);
                    Check((body==source)==keep,"preserve only independently admitted body after stereo proof");
                    std::array<uint8_t,0x60> mesh{};
                    Put(mesh,8,body.data());Put(mesh,0x1C,uint16_t(2));
                    pair.chestModelValid=true;pair.chestTag=0xA5000009;pair.chestMask=4;
                    pair.carriedOffset[0]=.125f;carriedFixture=true;carriedX=.25f;
                    UploadHook(mesh.data(),0);
                    Check(Get<float>(submitted.data(),12)==(keep ? .25f : .375f),"native skin bypasses chest correction");
                    if(keep && run==1) {
                        pair.linkRequested=true;
                        pair.upperBody.valid=1;
                        pair.linkedTag=pair.chestTag;
                        pair.suit={{},{.5f,0,0},{1,0,0},{0,1,0},{0,0,1},{1,0,0},1};
                        pair.alignment.active=1;
                        for(auto target : {halo3_chest::Target::Color,halo3_chest::Target::DepthOnly,
                                           halo3_chest::Target::ShadowCandidate,halo3_chest::Target::Unknown}) {
                            halo3_chest::target=target;
                            UploadHook(mesh.data(),0);
                            Check(Get<float>(submitted.data(),12)==(target==halo3_chest::Target::Color ? .75f : .25f),
                                  "only linked secondary color follows chest");
                        }
                        halo3_chest::target=halo3_chest::Target::Color;
                        Put(mesh,0x1C,uint16_t(1));
                        UploadHook(mesh.data(),0);
                        Check(Get<float>(submitted.data(),12)==.25f,"secondary body remains native");
                        halo3_chest::target=halo3_chest::Target::Idle;
                        pair.linkRequested=false;pair.suit={};pair.upperBody={};pair.alignment={};
                    }
                    carriedFixture=false;RestoreRegions();Check(body==source,"restore after split");
                }
            }
            lastVisibility=pair.visibility;
        }
    }
    SeatReset();Put(body,0,uint32_t(8));for(unsigned i=0;i<8;++i)Put(body,0xE + 2*i,int16_t(i));
    const auto spartanRow=body;submitModel=spartan.data();SubmitAHook(0,body.data(),0,0,0,0);
    Check(drawRegionCount==8&&Get<int16_t>(body.data(),0xE + 2*4)==4&&body==spartanRow,
        "the multiplayer Spartan's seated row is restored after its submit");
    SeatReset();Put(body,0,uint32_t(8));for(unsigned i=0;i<8;++i)Put(body,0xE + 2*i,int16_t(i));
    pair.carriedClearance=pair.headCamera=true;
    pair.carriedWeapon=0xAA000007;
    regionScope.info=body.data();
    RegionsHook(spartan.data(),body.data());
    for(unsigned i=0;i<8;++i)
        Check(Get<int16_t>(body.data(),0xE + 2*i)==(i==4 || i==5 || i==7 ? -1 : int(i)),
              "carried camera clears shoulder plates and retains arms, chest and legs");
    RestoreRegions();
    Check(body==spartanRow,"carried clearance restores the source row");
    pair.clipArms=pair.clipChest=true;
    regionScope={};regionScope.info=body.data();
    RegionsHook(spartan.data(),body.data());
    for(unsigned i=0;i<8;++i)
        Check(Get<int16_t>(body.data(),0xE + 2*i)==(i==6 ? 6 : -1),
              "eye intersection hides local upper body while retaining legs");
    RestoreRegions();
    Check(body==spartanRow,"clearance mask restores the carried row");
    halo3_chest::target=halo3_chest::Target::ShadowCandidate;
    regionScope={};regionScope.info=body.data();
    RegionsHook(spartan.data(),body.data());
    Check(body==spartanRow,"native shadow includes the complete carried body");
    halo3_chest::target=halo3_chest::Target::Idle;
    pair.clipArms=pair.clipChest=false;
    pair.carriedWeapon=UINT32_MAX;pair.carriedClearance=false;
    pair.chestOnly=pair.headCamera=true;
    regionScope={};regionScope.info=body.data();
    RegionsHook(spartan.data(),body.data());
    for(unsigned i=0;i<8;++i)
        Check(Get<int16_t>(body.data(),0xE + 2*i)==(i>=1 && i<=3 ? int(i) : -1),
              "identified Spartan retains only its torso, even while names load");
    RestoreRegions();
    pair.chestRegion=3;
    regionScope={}; // A new native submit starts with a fresh region scope.
    regionScope.info=body.data();
    RegionsHook(spartan.data(),body.data());
    for(unsigned i=0;i<8;++i)
        Check(Get<int16_t>(body.data(),0xE + 2*i)==(i==3?3:-1),"manual torso region isolates one mesh");
    RestoreRegions();
    Check(body==spartanRow,"preview restores native row");
    Check(halo3_chest::selectable.load()==0x0E,"Spartan menu offers only torso regions");
    {
        std::array<uint8_t,0x60> mesh{};
        carriedFixture = true;
        carriedX = .25f;
        pair.carriedOffset[0] = .125f;
        Put(mesh,8,body.data());Put(mesh,0x1C,uint16_t(6));UploadHook(mesh.data(),0);
        Check(Get<float>(submitted.data(),12)==.25f,"exact caller leaves world legs native");
        Put(mesh,0x1C,uint16_t(3));
        for (auto* row : {&body, &fp, &other}) {
            Put(mesh,8,row->data());
            UploadHook(mesh.data(),0);
            Check(Get<float>(submitted.data(),12) == (row == &body ? .375f : .25f),
                  "only the local world chest moves forward");
        }
        Put(mesh,8,body.data());Put(mesh,0x1C,uint16_t(3));
        pair.leased=true;pair.nonce=120;
        uploadCase=UploadCase::Direct;
        UploadHook(mesh.data(),0);
        Check(Get<float>(submitted.data(),12)==.25f,"MCC ignores unidentifiable uploads");
        testLifted=true;
        halo3_chest::target=halo3_chest::Target::Unknown;
        halo3_chest::NoteTargets(true,true);
        const auto colorBefore=runtime.chestColor.load();
        UploadHook(mesh.data(),0);
        Check(Get<float>(submitted.data(),12)==.375f && runtime.chestColor.load()==colorBefore+1,
              "direct chest upload translates only the selected region and records a color bind");
        for(auto* row:{&fp,&other}) {
            Put(mesh,8,row->data());UploadHook(mesh.data(),0);
            Check(Get<float>(submitted.data(),12)==.25f,"direct caller cannot move FP or remote rows");
        }
        Put(mesh,8,body.data());Put(mesh,0x1C,uint16_t(4));UploadHook(mesh.data(),0);
        Check(Get<float>(submitted.data(),12)==.25f,"masked region ignored");
        Put(mesh,0x1C,uint16_t(3));
        pair.nativeAnimation=true;
        pair.upperBody.valid=1;pair.upperBody.cosine=1;
        pair.linkedTag=pair.chestTag;
        pair.alignment.active=pair.alignment.rigid=1;
        pair.alignment.shift.x=.125f;
        pair.sample.scale=1;pair.sample.dt=.014f;
        pair.sample.unit=pair.seatUnit;pair.sample.generation=pair.seatGeneration;
        for(unsigned frame=0;frame<2;++frame) {
            pair.sample.nonce=++pair.nonce;
            pair.timeUs+=14000;
            carriedX=.25f+.125f*frame;
            for(int eye : {1,0}) {
                g_stereoEye.store(eye);UploadHook(mesh.data(),0);
                Check(Get<float>(submitted.data(),12)==carriedX+.125f,
                      "current chest pose with leg smoothing active in both eyes");
            }
        }
        Check(pair.sample.chestSteps==1 && pair.sample.chestStereo==2 &&
              pair.sample.chestPeak==125.f && pair.sample.chestMismatch==0.f,
              "measure final chest translation separately from stereo error");
        pair.nativeAnimation=false;pair.sample={};pair.upperBody={};pair.alignment={};
        pair.linkedTag=UINT32_MAX;carriedX=.25f;
        const auto writes=runtime.chestWrites.load(),uploads=runtime.chestUploads.load();
        pair.carriedOffset[0]=0.f;
        halo3_chest::NoteTargets(false,true);
        UploadHook(mesh.data(),0);
        Check(runtime.chestUploads.load()==uploads+1 && runtime.chestWrites.load()==writes &&
              runtime.chestDepth.load()==1 && submitted==mapped,"zero offset counts a binding without rewriting it");
        pair.carriedOffset[0]=.125f;
        for (auto mode : {UploadCase::WrongMap,UploadCase::WrongCommit,UploadCase::WrongRegister,
                          UploadCase::WrongSize,UploadCase::DoubleMap,UploadCase::Stale}) {
            uploadCase=mode;UploadHook(mesh.data(),0);
            Check(Get<float>(submitted.data(),12)==.25f && !uploadScope.mapped,"untrusted or stale mapping retained");
        }
        uint32_t output=0;testReturnAddress=0;
        (void)MapHook(0,96,&output);CommitHook(0,12);
        Check(!uploadScope.mapped && runtime.chestWrites.load()==writes,"standalone map and commit ignored");
        carriedFixture = false;
    }
    pair.chestRegion=0;regionScope={};regionScope.info=body.data();
    RegionsHook(spartan.data(),body.data());
    Check(pair.chestMask==0x0E && Get<int16_t>(body.data(),0xE)==-1,"saved arms choice becomes torso only");
    RestoreRegions();
    pair.chestRegion=3;Put(body,0x14,int16_t(-1));
    regionScope={};regionScope.info=body.data();RegionsHook(spartan.data(),body.data());
    Check(pair.chestMask==6 && Get<int16_t>(body.data(),0x18)==-1,"missing shared mesh never shows shoulders");
    RestoreRegions();
    pair.linkRequested=pair.armorOnly=true;
    pair.chestRegion=-1;
    pair.upperBody.valid=1;
    Put(body,4,uint32_t(0x12340008));
    regionScope={};regionScope.info=body.data();pair.linkedTag=0x12340008;
    RegionsHook(spartan.data(),body.data());
    Check(pair.chestMask==4 && Get<int16_t>(body.data(),0x10)==-1 && Get<int16_t>(body.data(),0x12)==2,
          "linked armor removes shared body and keeps chest");
    RestoreRegions();
    pair.linkedTag++;
    regionScope={};regionScope.info=body.data();RegionsHook(spartan.data(),body.data());
    Check(Get<int16_t>(body.data(),0x12)==-1,"a different live model suppresses stale armor");
    RestoreRegions();
    pair.linkedTag--;
    pair.alignment.hide=true;
    regionScope={};regionScope.info=body.data();RegionsHook(spartan.data(),body.data());
    for(unsigned i=0;i<8;++i)
        Check(Get<int16_t>(body.data(),0xE + i*2)==-1,"collar guard suppresses all local world regions");
    RestoreRegions();
    Check(Get<int16_t>(body.data(),0x12)==2,"collar guard restores the native row");
    Put(body,4,Get<uint32_t>(spartanRow.data(),4));
    pair.linkRequested=pair.armorOnly=pair.alignment.hide=false;
    pair.upperBody={};
    Put(body,0x10,int16_t(-1));Put(body,0x12,int16_t(-1));
    regionScope={};regionScope.info=body.data();RegionsHook(spartan.data(),body.data());
    Check(Get<int16_t>(body.data(),0xE)==-1 && Get<int16_t>(body.data(),0x1C)==-1,
        "no torso mesh leaves the optional row invisible");
    RestoreRegions();
    SeatReset();Put(body,0,uint32_t(8));for(unsigned i=0;i<8;++i)Put(body,0xE + 2*i,int16_t(i));
    submitModel=spartan.data();runtime.regions=[](void*,void* info){
        ++stockRegions;Check(Get<int16_t>(info,0xE + 2*4)==4,"the native routine writes the row first");};
    RegionsHook(spartan.data(),body.data());
    Check(Get<int16_t>(body.data(),0xE + 2*4)==4,"outside a submit nothing is written");
    regionScope={};regionScope.info=body.data();RegionsHook(spartan.data(),body.data());
    Check(Get<int16_t>(body.data(),0xE + 2*4)==-1&&Get<int16_t>(body.data(),0xE + 2*3)==3&&Get<int16_t>(body.data(),0xE + 2*5)==5,
        "inside its submit only its helmet region is left out");
    RestoreRegions();Check(Get<int16_t>(body.data(),0xE + 2*4)==4,"and put back when the submit returns");
    regionScope={};runtime.regions=NativeRegions;
    submitModel=nullptr;
    std::printf("H3 avatar runtime: %u checks, %u failures\n",checks,failures);return failures?1:0;
}
