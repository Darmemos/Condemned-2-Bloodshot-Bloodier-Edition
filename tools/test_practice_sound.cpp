// Offline, with the player's archive (or an optional ISO argument). No mixer or save access.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include "audio/xma_decoder.h"
#include "../src/game/practice_sound_hooks.cpp"
#include "cpu/ppc_ops.h"

namespace fixture {
constexpr uint32_t first=0x10008, request=0x12000, active=0x13000, donor=mem::kSystemBase, stack=0x40000;
constexpr uint32_t manager=0x20000, handle=0x24000, record=0x24100;
unsigned checks=0, allocations=0, lookups=0, variant=0, slot=0;
const char* path="assets/Layer01.Arch02";
bool fail=false;
void (*duringLookup)(uint32_t)=nullptr;
void Check(bool ok,const char* why) {
    ++checks;
    if(!ok){std::fprintf(stderr,"FAIL %u: %s\n",checks,why);std::exit(1);}
}
}
// Unused startup dependencies of game_files.cpp, linked for the real SHA-1 check.
extern const char kImageSha1[]="";
namespace app {
const GameInfo kGame{};
std::filesystem::path ExeDir() {return {};}
}
namespace logx {void Write(Level,const char*,...) {}}
namespace mem {
bool IsCommitted(uint32_t at) {
    return (at>=0x10000 && at<0x50000) || (at>=fixture::donor && at<fixture::donor+0x10000);
}
uint32_t AllocSystem(uint32_t size,uint32_t align) {
    fixture::Check(++fixture::allocations==1 && size<=0xD000 && align==2048,"one aligned allocation");
    return fixture::donor;
}
}
[[noreturn]] void ppc_trap(PPCContext&,uint32_t at,const char* what) {
    std::fprintf(stderr,"Unexpected trap %08X %s\n",at,what);std::exit(2);
}
#undef PPC_FUNC
#define PPC_FUNC(name) extern "C" void name(PPCContext& __restrict ctx, uint8_t* base)
PPC_FUNC(sub_8255D908) {ctx.r[3]=fixture::variant;}
#include "practice_lookup.inc"

namespace kernel {
uint8_t* g_base=nullptr;
std::string ResolvePath(const std::string& name,uint32_t root) {
    fixture::Check(name=="game:\\Layer01.Arch02" && !root,"game archive path");
    return fixture::path;
}
uint64_t CallGuest(PPCContext& ctx,uint32_t fn,const uint32_t* args,size_t count) {
    using namespace fixture;
    if(fn==0x821E34A0) {
        Check(count==1 && args[0]==handle && R32(handle+16)>1,"release only the extra path reference");
        W32(handle+16,R32(handle+16)-1);
        ctx.r[4]=0;
        return 0;
    }
    Check(fn==0x8268E790 && count==3 && args[0]==donor && args[1]==request+12,"lookup arguments");
    ++lookups;
    ctx.r[1]-=0x50;
    for(size_t i=0;i<count;++i)ctx.r[3+i]=args[i];
    __imp__sub_8268E790(ctx,g_base);
    if(duringLookup)duringLookup(first+slot*0x60);
    return fail?0:ctx.r[3];
}
}

namespace fixture {
using namespace kernel;
void Text(uint32_t at,const char* text) {std::strcpy(reinterpret_cast<char*>(g_base+at),text);}
void Registration() {
    constexpr uint32_t last=manager+10072+11*96;
    PPCContext ctx{};
    ctx.r[1]=stack;ctx.r[3]=manager;ctx.r[4]=request;ctx.r[5]=handle;
    for(uint32_t i=0;i<12;++i)W32(manager+10072+i*96+92,3);
    W32(last,handle);W32(last+8,active);W32(handle+24,record);
    W32(record,1);W32(record+4,active);
    auto name=[](const char* value){Text(request,value);Text(last+12,value);Text(active+20,value);};
    auto check=[&](bool reuse,uint32_t refs=3) {
        W32(handle+16,refs);
        const auto before=ctx;
        Check(ReuseCampaignSoundBank(ctx,g_base)==reuse,"registration decision");
        Check(!std::memcmp(&ctx,&before,sizeof(ctx)),"preserve loader registers");
        Check(R32(handle+16)==refs-unsigned(reuse),"balance duplicate references");
    };
    for(auto value:{"m01_sr00","m07_sr04a","M08_SR08","m11_sr01"}) {
        name(value);
        for(int retry=0;retry<5;++retry)check(true);
        Check(R32(record)==1 && R32(last+8)==active && R32(last+92)==3,"resident bank retained");
    }
    for(auto value:{"mp","global","m07_global","fc_practice","m00_sr01","m12_sr02","m07_sr01aa","m07_sr0"}) {
        name(value);check(false);
    }
    name("m07_sr05");
    for(auto state:{0u,1u,2u,4u}){W32(last+92,state);check(false);}
    W32(last+92,3);
    check(false,0);check(false,1);
    W32(last,handle+32);check(false);W32(last,handle);
    W32(handle+24,0);check(false);W32(handle+24,record);
    W32(record,0);check(false);W32(record,1);
    W32(record+4,active+64);check(false);W32(record+4,active);
    Text(last+12,"m07_sr06");check(false);
    name("m07_sr05");Text(active+20,"m07_sr06");check(false);
    name("m07_sr05");ctx.r[4]=UINT32_MAX-4;check(false);
    ctx.r[4]=request;ctx.r[1]=0;check(false);
}
PPCContext Setup(const char* cue="weap_44_pl_fire",unsigned index=4,const char* level="fc_practice") {
    std::memset(g_base+first,0,0x4000);
    std::memset(g_base+stack-4096,0xA5,8192);
    slot=index;
    const uint32_t p=first+slot*0x60;
    W32(p,active);W32(p+0x54,3);
    Text(p+4,level);Text(active+0x14,level);Text(request+12,cue);
    W32(request+0x118,UINT32_MAX);
    PPCContext c{};c.r[1]=stack;c.r[29]=first+12*0x60;c.r[30]=12;c.r[31]=request;
    return c;
}
void Run(PPCContext ctx,bool spatial,bool accept) {
    PPCContext expected=ctx;
    const uint32_t out=stack+(spatial?0x70:0x50);
    auto owner=R32(request+0x118);
    if(accept){owner=slot;expected.r[28]=1;}
    (spatial?ResolvePracticeSound3D:ResolvePracticeSound2D)(ctx,g_base);
    Check(!std::memcmp(&ctx,&expected,sizeof(ctx)),"only successful r28 changes");
    Check(R32(request+0x118)==owner,"preserve original or use live level index");
    for(uint32_t at=stack-4096;at<stack+4096;++at)
        if(!(accept && at>=out && at<out+32) && R8(at)!=0xA5)Check(false,"stack guard changed");
    if(!accept)return;
    Check(R32(out)==44100 && R32(out+16)==1 && R32(out+24)==0x3038,"native mono stream");
    const uint32_t p=R32(out+20),samples=p+R32(p);
    Check(samples>=donor && samples+0x2800<=donor+0xCA00 && samples%2048==0,"aligned guest packets");
    Check(R32(p+4)==0x2800 && R32(p+8)==0x3018 && R32(p+12)==32,"preserved block offsets");
    constexpr uint64_t hashes[]={0x07933D5FF94A4C23ull,0x565DD3EA97250F0Aull,0x0F43865A97AC6631ull,0x64195B59690FBF53ull};
    constexpr size_t frames[]={48453,43874,50103,47517};
    const unsigned n=(R8(request+17)=='4'?0:2)+variant;
    uint64_t hash=14695981039346656037ull;
    for(unsigned i=0;i<64;++i)hash=(hash^R8(samples+i))*1099511628211ull;
    Check(hash==hashes[n],"Mission 3 sample fingerprint");
    audio::XmaDecoder decoder(44100,1);std::vector<int16_t> pcm;
    for(unsigned i=0;i<R32(p+4);i+=2048)decoder.Packet(g_base+samples+i,pcm);
    decoder.Flush(pcm);
    std::printf("%s %s %s variant %u packet=%08X frames=%zu\n",g_base+active+0x14,spatial?"3D":"2D",g_base+request+12,variant+1,samples,pcm.size());
    Check(pcm.size()==frames[n] && std::any_of(pcm.begin(),pcm.end(),[](int16_t s){return s!=0;}),"decoded non-silent frames");
}
}

int main(int argc,char** argv) {
    using namespace fixture;
    g_base=static_cast<uint8_t*>(VirtualAlloc(nullptr,0x100000000ull,MEM_RESERVE,PAGE_NOACCESS));
    Check(g_base && VirtualAlloc(g_base+0x10000,0x40000,MEM_COMMIT,PAGE_READWRITE),"isolated guest space");
    Check(donor>=mem::kPhysicalSize && VirtualAlloc(g_base+donor,0x10000,MEM_COMMIT,PAGE_READWRITE),"guest system allocation outside physical aliases");
    Check(VirtualAlloc(g_base+0x82090000,0x10000,MEM_COMMIT,PAGE_READWRITE)!=nullptr,"case table");
    std::ifstream image("evidence/updated-image.bin",std::ios::binary);
    Check(bool(image.seekg(0x91838).read(reinterpret_cast<char*>(g_base+0x82091830),256)),"TU case table");
    Registration();
    auto ctx=Setup();ctx.r[28]=1;Run(ctx,false,false);
    ctx=Setup();ctx.r[30]=11;Run(ctx,true,false);
    ctx=Setup();W32(request+0x118,5);Run(ctx,false,false);
    ctx=Setup();Text(active+0x14,"m03_global");Run(ctx,true,false);
    ctx=Setup("weap_38_pl_fire",11,"m03_global");ctx.r[28]=1;W32(request+0x118,11);Run(ctx,true,false);
    ctx=Setup("weap_44_pl_fire",0,"m01_global");Text(active+0x14,"m02_global");Run(ctx,false,false);
    ctx=Setup("weap_44_pl_fire",0,"mp");ctx.r[28]=1;W32(request+0x118,0);Run(ctx,false,false);
    ctx=Setup("weap_38_pl_fire",11,"mp");Text(active+0x14,"m03_global");Run(ctx,true,false);
    for(auto level:{"global","mp_extra","mp.snd","fc_smoke","fc_riot","m00_global","m12_global","m1_global",
                    "m03_globalX","m01_sr02a","m03_global.snd",""})
        Run(Setup("weap_44_pl_fire",4,level),true,false);
    ctx=Setup();W32(first+slot*0x60,0);Run(ctx,true,false);
    ctx=Setup();Text(first+slot*0x60+4,"fc_practiceX");Run(ctx,false,false);
    ctx=Setup();W32(first+slot*0x60+0x54,4);Run(ctx,true,false);
    ctx=Setup();ctx.r[29]=1;Run(ctx,false,false);
    ctx=Setup();ctx.r[31]=UINT32_MAX-20;Run(ctx,true,false);
    Run(Setup("weap_38_pl_fire_extra"),false,false);
    Run(Setup("impact"),true,false);
    Check(!allocations && !lookups,"unrelated requests skip fallback");
    path="assets/absent-practice-archive";Check(!TryLoadBank() && !allocations,"missing archive");
    path="assets/default.xex";Check(!TryLoadBank() && !allocations,"short archive");
    path="assets/Layer02.Arch02";Check(!TryLoadBank() && !allocations,"wrong archive fingerprint");
    path="assets/Layer01.Arch02";
    if(argc>1) {
        auto disc=std::make_unique<Disc>();std::string error;
        Check(disc->Open(argv[1],error),"player ISO");MountDisc(std::move(disc));
    }
    unsigned index=0;
    for(auto level:{"FC_Practice","m01_global","m02_global","m03_global","m04_global","m05_global",
                    "m06_global","m07_global","m08_global","m09_global","m10_global","M11_GlObAl"}) {
        for(auto name:{"weap_44_pl_fire","WEAP_38_PL_FIRE"}) {
            variant=0;ctx=Setup(name,index,level);
            if(index==0)Text(active+0x14,"fc_practice");
            if(index==11)Text(active+0x14,"m11_global");
            Run(ctx,false,true);
            variant=1;Run(Setup(name,11-index,level),true,true);
        }
        ++index;
    }
    Check(lookups==48 && allocations==1,"both cues and lookup paths in Practice and all eleven missions");
    for(auto name:{"weap_44_pl_fire","WEAP_38_PL_FIRE"})
        for(bool spatial:{false,true})
            for(unsigned v:{0u,1u}) {
                variant=v;
                ctx=Setup(name,spatial?11:0,"MP");
                Text(active+0x14,"mp");
                Run(ctx,spatial,true);
            }
    Check(lookups==56 && allocations==1,"both multiplayer cues, variants and lookup paths");
    // A completed lookup is stale if the owner changed while the guest ran.
    auto transition=[](void (*change)(uint32_t),const char* level="m01_global") {
        duringLookup=change;
        Run(Setup("weap_44_pl_fire",4,level),true,false);
        duringLookup=nullptr;
    };
    transition([](uint32_t p){W32(p+0x54,4);});
    transition([](uint32_t p){Text(p+4,"m02_global");Text(active+0x14,"m02_global");});
    transition([](uint32_t p){Text(active+0x100+0x14,"m01_global");W32(p,active+0x100);});
    transition([](uint32_t p){std::memcpy(g_base+p+0x60,g_base+p,0x60);W32(p+0x54,0);});
    transition([](uint32_t p){Text(p+4,"m01_global");Text(active+0x14,"m01_global");},"mp");
    Check(lookups==61,"stale level state rejected after native lookup");
    fail=true;Run(Setup(),true,false);
    ctx=Setup();W32(first+slot*0x60+0x54,4);Run(ctx,true,false);
    Check(lookups==62 && allocations==1,"cache survives slot changes without leaking to other levels");
    VirtualFree(g_base,0,MEM_RELEASE);
    std::printf("PASS %u Practice, campaign and multiplayer checks (%s)\n",checks,argc>1?"ISO":"folder");
}
