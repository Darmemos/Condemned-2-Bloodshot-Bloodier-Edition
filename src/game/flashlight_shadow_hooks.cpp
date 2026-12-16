#include "xdk/hle.h"
#include "common/flashlight_cutout.h"
#include "common/graphics_settings.h"
#include <atomic>
#include <array>
#include <algorithm>
#include <bit>
#include <cmath>
#include "gpu/spot_shadow.h"

PPC_EXTERN_FUNC(__imp__sub_823DF4A0);
PPC_EXTERN_FUNC(__imp__sub_8237BC60);
PPC_EXTERN_FUNC(__imp__sub_82149B60);
PPC_EXTERN_FUNC(__imp__sub_8213E6C8);
namespace {
bool Range(uint32_t address,uint32_t size) {
    if(!kernel::g_base||!address||address>UINT32_MAX-size)return false;
    for(uint64_t at=address;at<uint64_t(address)+size;at=(at&~uint64_t(4095))+4096)
        if(!mem::IsCommitted(uint32_t(at)))return false;
    return mem::IsCommitted(address+size-1);
}
bool Local(uint32_t owner) {
    if((owner&3)||!Range(owner,832)||!Range(0x829343AC,4))return false;
    const uint32_t player=kernel::R32(owner+4),manager=kernel::R32(0x829343AC);
    if(!player||(manager&3)||!Range(manager,620))return false;
    for(uint32_t offset=604;offset<620;offset+=4)
        if(const uint32_t entry=kernel::R32(manager+offset))return entry==player;
    return false;
}
thread_local bool applied=false;
std::atomic<uint32_t> local_flashlight{0};
thread_local uint32_t pending_light=0;
thread_local uint32_t pending_map_light=0;
using Models=std::array<uint32_t,3>;
thread_local Models excluded_models{};
thread_local Models map_excluded_models{};
Models FlashlightModels(uint32_t handle) {
    if(!handle||!condemned2::FlashlightShadowsEnabled())return {};
    const uint32_t owner=local_flashlight.load(std::memory_order_relaxed);
    if(!Local(owner))return {};
    const uint32_t record=kernel::R32(owner+816),count=kernel::R32(owner+576);
    if(!record||kernel::R32(owner+272)!=record||!count||count>2)return {};
    bool match=false;
    for(uint32_t i=0;i<count;++i)match|=kernel::R32(owner+352+i*112)==handle;
    if(!match)return {};
    const uint32_t player=kernel::R32(owner+4);
    if(!Range(player,220))return {};
    const uint32_t body=kernel::R32(player+216);
    if(!Range(body,324)||kernel::R32(body+4)!=player)return {};
    Models models{kernel::R32(body+320),0,0};
    const uint32_t inventory=kernel::R32(player+200);
    if(Range(inventory,476)&&kernel::R32(inventory+464)!=UINT32_MAX) {
        const uint32_t weapon=kernel::R32(inventory+472);
        if(Range(weapon,300)&&kernel::R32(weapon+20)==player&&kernel::R32(weapon+24)==inventory) {
            models[1]=kernel::R32(weapon+56);models[2]=kernel::R32(weapon+296);
        }
    }
    for(auto& model:models)if(!Range(model,17)||kernel::R8(model+16)!=1)model=0;
    return models;
}

// TU 0x201. The light query keeps three lists at renderer+192/208/224.
// 821496E0 omits entries not marked by the camera at 82141A90. Reuse the
// other native collector (82149548) for just those entries. It resolves
// sections, transforms, LOD and bones the same way without the camera test.
bool LoadedAsset(uint32_t asset) {
    if(!Range(asset,28))return false;
    const uint32_t resource=kernel::R32(asset+24);
    return Range(resource,8)&&Range(kernel::R32(resource+4),4);
}
bool OffCameraCaster(unsigned list,uint32_t entry) {
    if(list==0) {
        if(!Range(entry,40)||kernel::R8(entry+39)||(kernel::R8(entry+38)&1))return false;
        const uint32_t source=kernel::R32(entry+32);
        if(!Range(source,8))return false;
        const uint32_t section=kernel::R32(source);
        return Range(section,12)&&(Range(kernel::R32(section+8),36)||LoadedAsset(kernel::R32(section)));
    }
    if(list==1)
        return Range(entry,48)&&!(kernel::R8(entry+5)&1)&&(kernel::R8(entry+4)&4)&&LoadedAsset(kernel::R32(entry));
    if(!Range(entry,48)||(kernel::R8(entry+35)&0x30))return false;
    const uint32_t object=kernel::R32(entry+44);
    const unsigned type=kernel::R8(entry+36)&7;
    if(type==2) {
        // World models store a 16-bit index into the level's current table.
        if(!Range(object,316)||kernel::R8(object+16)!=2||!Range(0x82971224,8))return false;
        const uint32_t handle=kernel::R32(object+216),table=kernel::R32(0x82971224);
        if(!Range(handle,2)||!table)return false;
        const uint32_t index=kernel::R16(handle);
        return index<kernel::R32(0x82971228)&&Range(table,16*(index+1));
    }
    // Animated models must have a live instance and mesh. Do not run
    // custom render callbacks (type 6) for objects outside the camera.
    if(type!=1||!Range(object,376)||kernel::R8(object+16)!=1||
       std::find(map_excluded_models.begin(),map_excluded_models.end(),object)!=map_excluded_models.end())return false;
    const uint32_t instance=kernel::R32(object+236);
    if(!Range(kernel::R32(object+284),20)||!Range(instance,144)||!Range(kernel::R32(instance+140),26))return false;
    // The native LOD builder asks for bones on demand. The pose buffers are
    // absent while a model is being loaded or released.
    const uint32_t bones=kernel::R32(instance+32);
    if(!bones)return true;
    if(bones>UINT32_MAX/64||!Range(kernel::R32(instance+28),64*bones)||
       !Range(kernel::R32(object+368),48*bones)||!Range(kernel::R32(object+372),2*bones))return false;
    const bool alternate=kernel::R16(object+342)!=0;
    const uint32_t pose=object+(alternate?320:292);
    return Range(kernel::R32(pose),(alternate?3:2)*bones)&&Range(kernel::R32(pose+4),28*bones);
}

// 8213E974 writes the resolved effect family to each sorted record, including
// extra off-camera sections. 82136840 stores the owned FXO path at family+196.
int8_t CutoutFetch(uint32_t record) {
    if(!Range(record,40))return -1;
    const uint32_t family=kernel::R32(record);
    if(!Range(family,200))return -1;
    const uint32_t name=kernel::R32(family+196);
    constexpr uint32_t limit=64;
    if(!name||name>UINT32_MAX-limit)return -1;
    const auto* path=reinterpret_cast<const char*>(kernel::g_base+name);
    for(uint32_t i=0;i<limit;++i){
        if((i==0||!((name+i)&4095))&&!mem::IsCommitted(name+i))return -1;
        if(!path[i])return condemned2::FlashlightCutoutFetch({path,i});
    }
    return -1;
}

void DrawFlashlightDepth(PPCContext& ctx,uint8_t* base,uint32_t light) {
    const uint32_t queue=uint32_t(ctx.r[3]),sp=uint32_t(ctx.r[1]);
    if(!Range(queue,112)||sp<0x2000||!Range(sp-0x2000,0x2000)) {
        __imp__sub_8213E6C8(ctx,base);return;
    }
    const uint32_t first=kernel::R32(queue+4),end=kernel::R32(queue+8);
    if(end<=first||end>kernel::R32(queue+12)||(end-first)%40||!Range(first,end-first)) {
        __imp__sub_8213E6C8(ctx,base);return;
    }
    // Appending can reallocate the 40-byte records. Keep the new allocation
    // and restore only the count before the original lighting pass.
    struct RestoreQueue {
        uint32_t queue,bytes;
        ~RestoreQueue(){kernel::W32(queue+8,kernel::R32(queue+4)+bytes);}
    } restore{queue,end-first};
    PPCContext call=ctx;
    const uint32_t scratch=(sp-0x300)&~15u,lists=scratch+0x50,items=scratch+0x80;
    call.r[1]=scratch;
    kernel::W32(scratch,sp);
    // With light+249 set, the game uses 82150610, which discards
    // off-screen sections before building the three vectors. Re-query
    // through the native portal walk using the caller's light volume.
    // Append to the scratch vectors and consume only the new entries.
    struct RestoreLists {
        uint32_t vectors,bytes[3]{};
        bool active=false;
        ~RestoreLists(){
            if(active)for(unsigned i=0;i<3;++i){
                const uint32_t v=vectors+i*16;
                kernel::W32(v+8,kernel::R32(v+4)+bytes[i]);
            }
        }
    } query{queue+64};
    const uint32_t scene=uint32_t(ctx.r[4]),caller=uint32_t(ctx.lr);
    const bool cone=caller==0x8214B528||caller==0x8214DFB4;
    const uint32_t bounds=sp+(cone?432:caller==0x8214AAF0?240:272);
    if(kernel::R8(light+249)&&!kernel::R8(scene+312)&&Range(sp,496)&&
       kernel::R32(bounds+16)==2&&kernel::R32(bounds+48)==kernel::R32(light+300)&&
       kernel::R32(bounds+24)==kernel::R32(light+20)&&kernel::R32(bounds+28)==kernel::R32(light+24)&&
       kernel::R32(bounds+32)==kernel::R32(light+28)){
        for(unsigned i=0;i<3;++i){
            const uint32_t v=query.vectors+16*i;
            const uint32_t start=kernel::R32(v+4),finish=kernel::R32(v+8),cap=kernel::R32(v+12);
            if(finish<start||cap<finish||(cap-start)%4||(finish-start)%4||
               (cap>start&&!Range(start,cap-start))){
                __imp__sub_8213E6C8(ctx,base);return;
            }
            query.bytes[i]=finish-start;
        }
        query.active=true;
        kernel::CallGuest(call,0x821501D0,{bounds,cone?4u:0u,cone?sp+176:0,0,
                          queue+64,queue+80,queue+96,UINT32_MAX,1,0,scratch+0x40});
    }
    for(unsigned i=0;i<3;++i) {
        kernel::W32(lists+16*i+4,items);
        kernel::W32(lists+16*i+8,items);
    }
    for(unsigned i=0;i<3;++i) {
        const uint32_t vector=queue+64+16*i;
        const uint32_t begin=kernel::R32(vector+4)+query.bytes[i],limit=kernel::R32(vector+8);
        if(limit<=begin||limit>kernel::R32(vector+12)||(limit-begin)%4||!Range(begin,limit-begin))continue;
        uint32_t count=0;
        auto submit=[&] {
            kernel::W32(lists+16*i+8,items+4*count);
            kernel::CallGuest(call,0x82149548,{uint32_t(ctx.r[4]),lists,lists+16,lists+32,queue});
            kernel::W32(lists+16*i+8,items);
            count=0;
        };
        for(uint32_t at=begin;at<limit;at+=4) {
            const uint32_t entry=kernel::R32(at);
            if(!OffCameraCaster(i,entry))continue;
            kernel::W32(items+4*count++,entry);
            if(count==128)submit();
        }
        if(count)submit();
    }
    const uint32_t total=kernel::R32(queue+8)-kernel::R32(queue+4);
    static thread_local unsigned reports[2]={};
    if(reports[total>restore.bytes]++<4)
        LOGR("flashlight depth: visible=%u off-camera=%u portal=%u",restore.bytes/40,(total-restore.bytes)/40,unsigned(query.active));
    __imp__sub_8213E6C8(ctx,base);
}
}
// Sample r30 after the optional stencil collector, before it is reused for
// geometry. The collector can be skipped even when the light is rendered.
void SelectFlashlightMapLight(PPCContext& ctx,uint8_t*) {
    pending_map_light=uint32_t(ctx.r[30]);
}
PPC_FUNC(sub_8213E6C8) {
    const uint32_t caller=uint32_t(ctx.lr),scene=uint32_t(ctx.r[4]),light=pending_map_light;
    pending_map_light=0;
    const bool route=caller==0x8214AAF0||caller==0x8214B528||caller==0x8214BC34||caller==0x8214DFB4;
    const Models models=FlashlightModels(light);
    if(!route||!models[0]||!Range(scene,684)||!Range(light,304)||kernel::R8(scene+320)) {
        __imp__sub_8213E6C8(ctx,base);return;
    }
    auto f=[](uint32_t at){return std::bit_cast<float>(kernel::R32(at));};
    gpu::SpotShadow snapshot;
    for(unsigned i=0;i<4;++i)snapshot.projection[i]=f(scene+352+i*4);
    const uint32_t axes[]={660,648,672};
    bool valid=true;
    for(unsigned i=0;i<3;++i) {
        float length=0;
        for(unsigned j=0;j<3;++j){const float axis=f(scene+axes[i]+j*4);length+=axis*axis;
            snapshot.light[i]+=axis*(f(light+20+j*4)-f(scene+324+j*4));}
        valid&=std::isfinite(length)&&std::abs(length-1)<.01f&&std::isfinite(snapshot.light[i]);
    }
    // The beam's half-angle tangent is ~0.625. Leave room for the light's
    // small offset in direction from the camera.
    // The origin can sit behind the eye. Clip at the eye to keep geometry
    // behind the player out of the beam and preserve depth precision.
    snapshot.light[3]=std::max(1.f,-snapshot.light[2]);
    snapshot.range[0]=f(light+300);snapshot.range[1]=.75f;snapshot.range[2]=.2f;
    for(float value:snapshot.projection)valid&=std::isfinite(value);
    valid&=snapshot.projection[0]>0&&snapshot.projection[1]>0&&std::isfinite(snapshot.range[0])&&snapshot.range[0]>snapshot.light[3]+1&&snapshot.range[0]<100000;
    static unsigned map_reports=0;
    if(map_reports++<4)LOGR("flashlight map: valid=%d caller=%08X scene=%08X light=%08X projection=%g,%g,%g,%g position=%g,%g,%g far=%g",valid,caller,scene,light,snapshot.projection[0],snapshot.projection[1],snapshot.projection[2],snapshot.projection[3],snapshot.light[0],snapshot.light[1],snapshot.light[2],snapshot.range[0]);
    if(!valid){__imp__sub_8213E6C8(ctx,base);return;}
    static std::atomic<uint64_t> serial{0};snapshot.id=++serial;
    const auto previous=gpu::current_spot_shadow;const auto previous_models=map_excluded_models;
    struct Restore {gpu::SpotShadow state;Models models;~Restore(){gpu::current_spot_shadow=state;map_excluded_models=models;}} restore{previous,previous_models};
    gpu::current_spot_shadow=snapshot;map_excluded_models=models;
    gpu::current_spot_shadow.phase=1;PPCContext depth=ctx;
    DrawFlashlightDepth(depth,base,light);
    gpu::current_spot_shadow=snapshot;
    gpu::current_spot_shadow.phase=2;
    __imp__sub_8213E6C8(ctx,base);
}
void SelectFlashlightMapModel(PPCContext& ctx,uint8_t*) {
    // First-person models also receive light in a different camera projection.
    if(!gpu::current_spot_shadow.phase)return;
    const uint32_t record=uint32_t(ctx.r[28]);
    const uint32_t model=Range(record,12)?kernel::R32(record+8):0;
    auto& shadow=gpu::current_spot_shadow;
    shadow.exclude=model&&std::find(map_excluded_models.begin(),map_excluded_models.end(),model)!=map_excluded_models.end();
    shadow.cutout_fetch=shadow.phase==1&&!shadow.exclude?CutoutFetch(record):-1;
}
// All four native light paths pass r30 to the same shadow-caster collector.
void SelectFlashlightShadowLight(PPCContext& ctx,uint8_t*) {
    pending_light=uint32_t(ctx.r[30]);
}
PPC_FUNC(sub_82149B60) {
    const Models previous=excluded_models;
    excluded_models=FlashlightModels(pending_light);
    pending_light=0;
    struct Restore { Models value; ~Restore(){excluded_models=value;} } restore{previous};
    __imp__sub_82149B60(ctx,base);
}
bool SkipFlashlightSelfShadow(PPCContext& ctx,uint8_t*) {
    const uint32_t model=uint32_t(ctx.r[4]);
    const bool skip=model&&std::find(excluded_models.begin(),excluded_models.end(),model)!=excluded_models.end();
    static thread_local unsigned reports=0;
    if(skip&&reports++<8)LOGR("flashlight shadows: excluded local caster=%08X body=%08X weapon=%08X attachment=%08X",model,excluded_models[0],excluded_models[1],excluded_models[2]);
    return skip;
}
// TU 0x201 PlayerFlashlight update. Its embedded light is +256; +816 is
// the player's ordinary flashlight record saved by 823E07E8. Forensic modes
// temporarily replace +272, so require the two records to match.
PPC_FUNC(sub_823DF4A0) {
    const uint32_t owner=uint32_t(ctx.r[3]);
    __imp__sub_823DF4A0(ctx,base);
    const bool enabled=condemned2::FlashlightShadowsEnabled();
    if(!enabled&&!applied)return;
    if(!Local(owner))return;
    local_flashlight.store(owner,std::memory_order_relaxed);
    const uint32_t record=kernel::R32(owner+816),light=owner+256;
    if(!record||kernel::R32(light+16)!=record){applied=false;return;}
    const uint32_t count=kernel::R32(light+320);
    if(!count||count>2)return;
    const uint32_t sp=uint32_t(ctx.r[1]);
    if(sp<0x2000||!Range(sp-0x2000,0x2000))return;
    PPCContext call=ctx;
    if(!enabled) {
        // Reapply the authored light parameters, including its original LOD.
        call.r[3]=light;
        __imp__sub_8237BC60(call,base);
        applied=false;
    } else {
        if(!Range(0x82932814,4))return;
        const uint32_t client=kernel::R32(0x82932814);
        if(!Range(client,4))return;
        const uint32_t table=kernel::R32(client);
        if(!Range(table,284))return;
        const uint32_t setter=kernel::R32(table+280);
        if((setter&3)||!Range(setter,4))return;
        // Exact native call at8237BD88: light, flags=0, world/object LOD=High.
        // Reapply after the native update so recreation and mode changes cannot
        // leave stale state. No additional lights, passes or network state.
        for(uint32_t i=0;i<count;++i)
            if(const uint32_t handle=kernel::R32(light+96+i*112))
                kernel::CallGuest(call,setter,{client,handle,0,2,2});
        applied=true;
    }
    static thread_local int previous=-1;
    if(previous!=int(enabled)) {
        previous=int(enabled);
        LOGR("flashlight shadows: enabled=%u owner=%08X record=%08X lights=%u",unsigned(enabled),owner,record,count);
    }
}
