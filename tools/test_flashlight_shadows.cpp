#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "xdk/hle.h"
#include "gpu/spot_shadow.h"
void MockGeometry(PPCContext&,uint8_t*);
PPC_FUNC(__imp__sub_8213E6C8){MockGeometry(ctx,base);}
namespace kernel { uint8_t* g_base=nullptr; }
namespace {
constexpr uint32_t owner=0x10000,manager=0x20000,client=0x30000,table=0x40000,setter=0x50000;
constexpr uint32_t player=0x70000,body=0x80000,model=0x90000,npc=0xA0000;
constexpr uint32_t inventory=0xB0000,weapon=0xC0000,gun=0xD0000,attachment=0xE0000;
constexpr uint32_t scene=0xF0000,draw_record=0x100000;
constexpr uint32_t queue=draw_record+0x100,items=queue+128,extra=queue+160,visible=extra+64;
constexpr uint32_t records=queue+320,moved=records+80,world_page=0x82971000;
constexpr uint32_t frame=0x61E00,bounds=frame+432,portal_items=items+16;
constexpr uint32_t pages[]={owner,manager,client,table,setter,0x5F000,0x60000,0x61000,player,body,model,npc,inventory,weapon,gun,attachment,scene,draw_record,0x82934000,0x82932000,world_page};
bool enabled=false; unsigned checks=0,original=0,sets=0,restores=0;uint32_t denied=0;
bool expect_skip=false,throw_collect=false;
bool expect_weapon=false;
unsigned portal_calls=0;
bool interrupt_portal=false;
PPCContext output{};
void Check(bool b,const char* s){++checks;if(!b){std::fprintf(stderr,"FAIL: %s\n",s);std::exit(1);}}
}
namespace mem { bool IsCommitted(uint32_t a){if((a&~4095u)==denied)return false;for(auto p:pages)if((a&~4095u)==p)return true;return false;} }
namespace logx { void Write(Level,const char*,...){} }
namespace condemned2 { bool FlashlightShadowsEnabled(){return enabled;} }
PPC_FUNC(__imp__sub_823DF4A0){++original;ctx.r[3]=0xABC;ctx.f[1]=3.5;output=ctx;}
PPC_FUNC(__imp__sub_8237BC60){++restores;Check(ctx.r[3]==owner+256,"restore original light only");ctx.r[3]=99;}
namespace kernel { uint64_t CallGuest(PPCContext& ctx,uint32_t fn,const uint32_t* args,size_t n) {
    if(fn==0x821501D0){
        ++portal_calls;
        Check(gpu::current_spot_shadow.phase==1&&n==11,"portal query only runs during depth");
        Check(args[0]==bounds&&args[1]==4&&args[2]==frame+176&&!args[3],"use caller light volume and four planes");
        Check(args[4]==queue+64&&args[5]==queue+80&&args[6]==queue+96,"portal query reuses three source lists");
        Check(args[7]==UINT32_MAX&&args[8]==1&&!args[9]&&args[10]==ctx.r[1]+0x40,"unfiltered portal query ABI");
        // Force source-vector growth. An eligible entry in the old prefix must not be replayed twice.
        std::memcpy(g_base+portal_items,g_base+items,8);W32(portal_items+8,extra);
        W32(queue+68,portal_items);W32(queue+72,portal_items+12);W32(queue+76,portal_items+12);
        if(interrupt_portal)throw 1;
        W32(args[10],1);return 1;
    }
    if(fn==0x82149548){
        Check(gpu::current_spot_shadow.phase==1&&n==5&&args[0]==scene&&args[4]==queue,"only depth appends off-camera casters");
        Check(R32(args[1]+8)==R32(args[1]+4)+4&&R32(R32(args[1]+4))==extra,"skip already visible section");
        for(unsigned i:{2u,3u})Check(R32(args[i]+4)==R32(args[i]+8),"other source lists empty");
        // Simulate native vector growth and a second 40-byte draw.
        Check(R32(queue+4)==records&&R32(queue+8)==records+40,"append to original queue once");
        std::memcpy(g_base+moved,g_base+records,40);W32(moved+40,extra);
        W32(queue+4,moved);W32(queue+8,moved+80);W32(queue+12,moved+80);return 1;
    }
    ++sets;Check(fn==setter&&n==5,"native setter ABI");
    Check(args[0]==client&&args[1]==0x1234&&args[2]==0&&args[3]==2&&args[4]==2,"same light, High world/object shadows");
    ctx.r[3]=123;ctx.f[1]=99;return 0;
} }
void MockCollect(PPCContext&,uint8_t*);
PPC_FUNC(__imp__sub_82149B60){MockCollect(ctx,base);}
#include "../src/game/flashlight_shadow_hooks.cpp"
void TestOffCameraCasters(){
    using namespace kernel;
    constexpr uint32_t entry=scene+768,object=scene+832,instance=scene+1280,buffer=scene+1536;
    W32(entry+44,object);W8(entry+36,2);W8(object+16,2);W32(object+216,buffer);
    W32(0x82971224,buffer+16);W32(0x82971228,1);
    Check(OffCameraCaster(2,entry),"resident worldmodel eligible");
    W16(buffer,1);Check(!OffCameraCaster(2,entry),"worldmodel index past level table");
    W8(entry+36,1);W8(object+16,1);W32(object+236,instance);W32(object+284,buffer);
    W32(instance+140,buffer);W32(instance+32,1);W32(instance+28,buffer);
    for(auto offset:{292u,296u,368u,372u})W32(object+offset,buffer);
    Check(OffCameraCaster(2,entry),"live skinned caster eligible");
    W32(object+372,0);Check(!OffCameraCaster(2,entry),"missing bone flags rejected");
    W32(object+372,buffer);W16(object+342,1);
    Check(!OffCameraCaster(2,entry),"alternate pose needs its own buffers");
    W32(object+320,buffer);W32(object+324,buffer);
    Check(OffCameraCaster(2,entry),"alternate pose loaded");
    W8(entry+36,6);Check(!OffCameraCaster(2,entry),"skip custom render callback");
    W32(entry,object);W8(entry+4,4);W32(object+24,instance);W32(instance+4,buffer);
    Check(OffCameraCaster(1,entry),"managed geometry loaded");
    W32(instance+4,0);Check(!OffCameraCaster(1,entry),"unloaded managed geometry rejected");
    // Two ordinary world sections share a resident mesh. Only one is camera-visible.
    W32(extra+32,object);W32(visible+32,object);W32(object,instance);W32(instance+8,buffer);W8(visible+38,1);
    W32(items,visible);W32(items+4,extra);W32(records,visible);
}
unsigned geometry_calls=0,depth_calls=0,receiver_calls=0;bool throw_geometry=false;
void MockGeometry(PPCContext& ctx,uint8_t* base){
    ++geometry_calls;
    if(gpu::current_spot_shadow.phase==1){
        ++depth_calls;
        Check(kernel::R32(queue+8)==moved+80&&kernel::R32(moved+40)==extra,"depth includes additional section");
        Check(gpu::current_spot_shadow.id!=0,"map has submission ID");
        const auto& depth=gpu::current_spot_shadow;
        Check(!depth.Receives(depth.id,true,1),"depth replay cannot sample its own map");
        Check(depth.light[3]==100.f,"origin behind the camera clips at the eye");
        ctx.r[28]=draw_record;
        constexpr uint32_t family=draw_record+1024,path=family+256,end=draw_record+4096;
        kernel::W32(draw_record,family);kernel::W32(family+196,path);kernel::W32(draw_record+8,npc);
        auto material=[&](const char* name){
            std::memcpy(base+path,name,std::strlen(name)+1);
            SelectFlashlightMapModel(ctx,base);
            return depth.cutout_fetch;
        };
        Check(material(R"(shaders\solid\specular_alphatest.fxo)")==0,"standard cutout uses diffuse slot zero");
        Check(material(R"(shaders\solid\specular_alphatest_bump.fxo)")==1,"bump cutout skips the bump map");
        Check(material(R"(shaders\solid\specular.fxo)")==-1,"solid material clears previous cutout");
        Check(material(R"(shaders\solid\specular_env_alphatest.fxo)")==0,"environment cutout uses diffuse slot zero");
        kernel::W32(family+196,end-1);kernel::W8(end-1,'s');SelectFlashlightMapModel(ctx,base);
        Check(depth.cutout_fetch==-1,"unterminated path stops at uncommitted page");
        kernel::W32(family+196,path);kernel::W32(end-12,family);kernel::W32(end-4,npc);
        ctx.r[28]=end-12;SelectFlashlightMapModel(ctx,base);
        Check(depth.cutout_fetch==-1,"partial draw record cannot enable a cutout");
        ctx.r[28]=draw_record;SelectFlashlightMapModel(ctx,base);
        Check(depth.cutout_fetch==0,"valid material restored after bad records");
        for(auto caster:{model,gun,attachment,npc}){
            kernel::W32(draw_record+8,caster);SelectFlashlightMapModel(ctx,base);
            Check(gpu::current_spot_shadow.exclude==(caster!=npc),"depth replay excludes only local body and held weapon");
            Check(depth.cutout_fetch==(caster==npc?0:-1),"excluded casters clear the diffuse slot");
        }
        ctx.r[4]=0;ctx.r[3]=123;
        if(throw_geometry)throw 1;
    }else if(gpu::current_spot_shadow.phase==2){
        ++receiver_calls;
        Check(kernel::R32(queue+72)==kernel::R32(queue+68)+8,"source list restored before lighting");
        Check(kernel::R32(queue+8)==moved+40&&kernel::R32(moved)==visible,"receiver retains only original draw");
        Check(ctx.r[4]==scene,"receiver starts from untouched native context");
        Check(!gpu::current_spot_shadow.exclude,"receiver exclusion cleared");
        const auto& shadow=gpu::current_spot_shadow;
        Check(shadow.cutout_fetch==-1,"receiver starts without the final caster's cutout");
        Check(!shadow.Receives(shadow.id+1,true,1)&&!shadow.Receives(shadow.id,false,1)&&
              !shadow.Receives(shadow.id,true,0),"stale, incomplete and empty maps retain native lighting");
        ctx.r[28]=draw_record;
        for(auto object:{model,gun,attachment,npc}){
            kernel::W32(draw_record+8,object);SelectFlashlightMapModel(ctx,base);
            Check(gpu::current_spot_shadow.exclude==(object!=npc),"viewmodel receivers keep their own projection");
            Check(shadow.Receives(shadow.id,true,1)==(object==npc),"only world receivers sample a complete map");
            Check(shadow.cutout_fetch==-1,"receiver keeps native material handling");
        }
        ctx.r[3]=456;
    }
}
void MockCollect(PPCContext& ctx,uint8_t* base){
    ctx.r[4]=model;Check(SkipFlashlightSelfShadow(ctx,base)==expect_skip,"only own flashlight excludes body");
    ctx.r[4]=npc;Check(!SkipFlashlightSelfShadow(ctx,base),"NPC caster preserved");
    ctx.r[4]=gun;Check(SkipFlashlightSelfShadow(ctx,base)==expect_weapon,"equipped gun only excluded for own flashlight");
    ctx.r[4]=attachment;Check(SkipFlashlightSelfShadow(ctx,base)==expect_weapon,"equipped attachment excluded for own flashlight");
    Check(ctx.r[8]==2&&ctx.r[9]==2,"world and object shadow LOD unchanged");
    if(throw_collect)throw 1;
    ctx.r[3]=1;
}
void Collect(uint32_t light){
    PPCContext ctx{};ctx.r[30]=light;ctx.r[8]=ctx.r[9]=2;
    SelectFlashlightShadowLight(ctx,kernel::g_base);
    try{sub_82149B60(ctx,kernel::g_base);}catch(int){Check(throw_collect,"expected exception");}
    Check(excluded_models==Models{}&&!pending_light,"caster scope cleared after native collection");
    ctx.r[4]=model;Check(!SkipFlashlightSelfShadow(ctx,kernel::g_base),"other passes preserve body shadow");
}
void Run(){PPCContext ctx{};ctx.r[3]=owner;ctx.r[1]=frame;auto before=original;sub_823DF4A0(ctx,kernel::g_base);Check(original==before+1,"native update exactly once");Check(!std::memcmp(&ctx,&output,sizeof(ctx)),"native returned CPU context preserved");}
void CheckDepthOnlyCasters(){
    gpu::SpotShadow shadow{};
    gpu::ShaderInfo ps{};
    ps.textures.push_back({});
    Check(!shadow.DepthOnlyCaster(ps,0),"ordinary draws retain pixel shading");
    shadow.phase=1;
    Check(!shadow.DepthOnlyCaster(ps,0),"no map without a submission");
    shadow.id=1;
    for(unsigned cc=0;cc<16;++cc)
        Check(shadow.DepthOnlyCaster(ps,cc)==(cc<8||cc==15),"only disabled or always-pass alpha tests allow depth only");
    for(int slot:{0,1}){
        shadow.cutout_fetch=slot;
        Check(!shadow.DepthOnlyCaster(ps,0),"diffuse cutouts retain clipping");
    }
    shadow.cutout_fetch=-1;
    for(bool* flag:{&ps.kills,&ps.writes_depth,&ps.memexport,&shadow.exclude}){
        *flag=true;
        Check(!shadow.DepthOnlyCaster(ps,0),"side effects and excluded models preserve the original path");
        *flag=false;
    }
    ps.unknown=1;
    Check(!shadow.DepthOnlyCaster(ps,0),"unrecognized instructions retain pixel shading");
    ps.unknown=0;
    shadow.phase=2;
    Check(!shadow.DepthOnlyCaster(ps,0),"flashlight receivers retain pixel shading");
}
int main(){
    CheckDepthOnlyCasters();
    kernel::g_base=static_cast<uint8_t*>(VirtualAlloc(nullptr,0x100000000ull,MEM_RESERVE,PAGE_NOACCESS));Check(kernel::g_base,"reserve");
    for(auto p:pages)Check(VirtualAlloc(kernel::g_base+p,4096,MEM_COMMIT,PAGE_READWRITE)!=nullptr,"commit");
    kernel::W32(owner+4,0x7654);kernel::W32(0x829343AC,manager);kernel::W32(manager+604,0x7654);
    kernel::W32(owner+816,0x555);kernel::W32(owner+272,0x555);kernel::W32(owner+576,1);kernel::W32(owner+352,0x1234);
    kernel::W32(0x82932814,client);kernel::W32(client,table);kernel::W32(table+280,setter);
    Run();Check(!sets&&!restores,"Off default does not touch light");
    enabled=true;Run();Check(sets==1,"On dispatches native shadow setter");
    Run();Check(sets==2,"reapplies after native light recreation/update");
    enabled=false;Run();Check(restores==1,"Off restores authored properties");Run();Check(restores==1,"Off has no recurring work");
    enabled=true;kernel::W32(owner+272,0x556);Run();Check(sets==2,"forensic override excluded");kernel::W32(owner+272,0x555);
    kernel::W32(manager+604,0x888);Run();Check(sets==2,"remote player excluded");kernel::W32(manager+604,0x7654);
    kernel::W32(owner+576,3);Run();Check(sets==2,"invalid count rejected");kernel::W32(owner+576,1);
    for(auto p:pages){if((p>=player&&p<=draw_record)||p==world_page)continue;denied=p;Run();}Check(sets==2,"uncommitted structures and stack rejected");denied=0;
    kernel::W32(owner+4,player);kernel::W32(manager+604,player);kernel::W32(player+216,body);
    kernel::W32(body+4,player);kernel::W32(body+320,model);kernel::W8(model+16,1);
    enabled=true;Run();expect_skip=true;Collect(0x1234);
    throw_collect=true;Collect(0x1234);throw_collect=false;
    expect_skip=false;Collect(0x9999);
    enabled=false;Collect(0x1234);enabled=true;
    kernel::W32(owner+272,0x556);Collect(0x1234);kernel::W32(owner+272,0x555);
    kernel::W32(body+4,npc);Collect(0x1234);kernel::W32(body+4,player);
    kernel::W32(manager+604,npc);Collect(0x1234);kernel::W32(manager+604,player);
    kernel::W32(owner+576,3);Collect(0x1234);kernel::W32(owner+576,1);
    denied=body;Collect(0x1234);denied=0;
    kernel::W32(player+200,inventory);kernel::W32(inventory+472,weapon);
    kernel::W32(weapon+20,player);kernel::W32(weapon+24,inventory);
    kernel::W32(weapon+56,gun);kernel::W32(weapon+296,attachment);
    kernel::W8(gun+16,1);kernel::W8(attachment+16,1);
    expect_skip=expect_weapon=true;Collect(0x1234);
    expect_weapon=false;kernel::W32(inventory+464,UINT32_MAX);Collect(0x1234);
    kernel::W32(inventory+464,0);kernel::W32(weapon+20,npc);Collect(0x1234);
    kernel::W32(weapon+20,player);kernel::W32(owner+352,npc);
    auto wf=[](uint32_t at,float value){kernel::W32(at,std::bit_cast<uint32_t>(value));};
    wf(scene+352,1);wf(scene+356,1);wf(scene+660,1);wf(scene+652,1);wf(scene+680,1);wf(npc+300,500);
    // The regular setting must suffice without diagnostics or any launch flags.
    _putenv_s("C2_DIAGNOSTICS","");
    wf(npc+28,-100);
    TestOffCameraCasters();
    auto replay=[&](uint32_t caller){
        PPCContext ctx{};ctx.lr=caller;ctx.r[4]=scene;ctx.r[30]=npc;ctx.r[5]=4;
        ctx.r[1]=frame;ctx.r[3]=queue;
        kernel::W32(queue+68,items);kernel::W32(queue+72,items+8);kernel::W32(queue+76,items+8);
        kernel::W32(queue+4,records);kernel::W32(queue+8,records+40);kernel::W32(queue+12,records+40);
        SelectFlashlightMapLight(ctx,kernel::g_base);ctx.r[30]=0;
        try{sub_8213E6C8(ctx,kernel::g_base);}catch(int){Check(throw_geometry||interrupt_portal,"expected replay exception");}
        Check(kernel::R32(queue+8)==kernel::R32(queue+4)+40,"restore count after replay or exception");
        Check(!pending_map_light&&!gpu::current_spot_shadow.id&&map_excluded_models==Models{},"map state restored after submission");
        return ctx.r[3];
    };
    for(auto caller:{0x8214AAF0u,0x8214B528u,0x8214BC34u,0x8214DFB4u})Check(replay(caller)==456,"all native flashlight routes replay then return native result");
    Check(depth_calls==4&&receiver_calls==4,"each map has exactly one depth and receiver replay");
    auto calls=geometry_calls;enabled=false;replay(0x8214B528);enabled=true;
    Check(geometry_calls==calls+1&&depth_calls==4,"Off uses native queue once");
    wf(npc+300,0);calls=geometry_calls;replay(0x8214B528);wf(npc+300,500);
    Check(geometry_calls==calls+1&&depth_calls==4,"invalid map range retains native queue");
    wf(npc+300,90);calls=geometry_calls;replay(0x8214B528);wf(npc+300,500);
    Check(geometry_calls==calls+1&&depth_calls==4,"empty near-far interval retains native queue");
    kernel::W32(owner+272,0);calls=geometry_calls;replay(0x8214B528);kernel::W32(owner+272,kernel::R32(owner+816));
    Check(geometry_calls==calls+1&&depth_calls==4,"forensic light retains native queue");
    wf(scene+352,NAN);calls=geometry_calls;replay(0x8214B528);wf(scene+352,1);
    Check(geometry_calls==calls+1&&depth_calls==4,"invalid projection retains native queue");
    calls=geometry_calls;replay(0);
    Check(geometry_calls==calls+1&&depth_calls==4,"unrelated geometry retains native queue");
    throw_geometry=true;replay(0x8214B528);throw_geometry=false;
    Check(depth_calls==5&&receiver_calls==4,"failed replay restores scope");
    kernel::W8(npc+249,1);kernel::W32(bounds+16,2);wf(bounds+48,500);
    replay(0x8214B528); // Origin mismatch
    wf(bounds+32,-100);kernel::W8(scene+312,1);replay(0x8214B528);kernel::W8(scene+312,0);
    Check(!portal_calls,"stale bounds and alternate scene bypass portal walk");
    Check(replay(0x8214B528)==456&&portal_calls==1,"matching spotlight queries portal before receiver");
    calls=geometry_calls;interrupt_portal=true;replay(0x8214B528);interrupt_portal=false;
    Check(portal_calls==2&&geometry_calls==calls,"interrupted query stops before submission");
    Check(kernel::R32(queue+68)==portal_items&&kernel::R32(queue+72)==portal_items+8,"interrupted query restores relocated list");
    VirtualFree(kernel::g_base,0,MEM_RELEASE);std::printf("PASS: %u flashlight isolation, restore and ABI checks\n",checks);
}
