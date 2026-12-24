#include "practice_sound_hooks.h"
#include "app/app.h"
#include "common/arch02_block.h"
#include "kernel/disc.h"
#include <array>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string_view>

namespace {
constexpr uint32_t kSlots=12, kStride=0x60, kBankBytes=0xCA00;
constexpr uint32_t kLookup=0x8268E790;

bool Range(uint32_t at,uint32_t size) {
    if(!kernel::g_base || !at || at>UINT32_MAX-size)return false;
    for(uint64_t p=at;p<uint64_t(at)+size;p=(p&~uint64_t(4095))+4096)
        if(!mem::IsCommitted(uint32_t(p)))return false;
    return true;
}

// Names in these fixed-size, already checked fields are case insensitive.
bool Named(uint32_t at,std::string_view lower) {
    for(char c:lower) {
        uint8_t b=kernel::R8(at++);
        if(b>='A' && b<='Z')b+='a'-'A';
        if(b!=c)return false;
    }
    return kernel::R8(at)==0;
}

struct LevelBank {
    uint32_t slot=kSlots, object=0;
    std::string_view name;
    bool operator==(const LevelBank&) const = default;
};

LevelBank FindLevelBank(uint32_t end) {
    // All multiplayer maps use snd/mp.snd. Keep ownership on the loaded level bank.
    static constexpr std::string_view levels[]={
        "fc_practice","mp","m01_global","m02_global","m03_global","m04_global",
        "m05_global","m06_global","m07_global","m08_global","m09_global",
        "m10_global","m11_global"
    };
    // r29 points one stride past the last slot's bank pointer (slot + 8).
    const uint32_t first=end-kSlots*kStride;
    if(end<=kSlots*kStride || !Range(first,kSlots*kStride-8))return {};
    for(uint32_t i=0;i<kSlots;i++) {
        const uint32_t p=first+i*kStride;
        if(kernel::R32(p+0x54)!=3)continue;
        const uint32_t bank=kernel::R32(p);
        if(!Range(bank,0x44))continue;
        for(auto name:levels)
            if(Named(p+4,name) && Named(bank+0x14,name))return {i,bank,name};
    }
    return {};
}

// Four XMem blocks from snd/m03_global.snd in the supported retail archive.
// Verify each compressed range before using any offsets into its decoded data.
uint32_t LoadBank() {
    const auto* disc=kernel::MountedDisc();
    const auto* entry=disc?disc->Find("Layer01.Arch02"):nullptr;
    std::ifstream file;
    if(!disc)file.open(kernel::ResolvePath("game:\\Layer01.Arch02",0),std::ios::binary);
    auto read=[&](uint32_t at,uint32_t size,const char* sha1) {
        std::vector<uint8_t> bytes(size);
        const bool ok=disc ? entry && !entry->dir && disc->Read(*entry,at,bytes.data(),size)==size
                           : bool(file.seekg(at).read(reinterpret_cast<char*>(bytes.data()),size));
        if(!ok || app::Sha1(bytes)!=sha1)throw std::runtime_error("missing or unrecognized Layer01.Arch02 block");
        return arch02::XMem(bytes,65536);
    };
    const auto info=read(0x237227A0,23467,"403858746cd6a151d44a5e0a0f6efb1ad569d017");
    auto a=read(0x23891114,46043,"f67430336e6b96c6418bdbc3bc3b0af081fd2f6f");
    const auto tail=read(0x2389C4F4,45047,"61dfbe2cf9544aa709558feb4351ede661445dd8");
    a.insert(a.end(),tail.begin(),tail.end());
    const auto b=read(0x23A82AC0,49425,"84ca677e7a787629c4397ed04f88633a22dceb1d");

    // Private lookup object, never registered with the native bank destructor.
    // Preserve complete stream headers and packet alignment for both variants.
    const uint32_t bank=mem::AllocSystem(kBankBytes,2048);
    if(!bank)throw std::runtime_error("no guest memory for fallback sounds");
    const uint32_t data=bank+0x80, table=data+0x14;
    kernel::W32(bank+0x0C,data);kernel::W32(bank+0x10,kBankBytes-0x80);
    kernel::W32(bank+0x3C,data);kernel::W32(bank+0x40,table);
    kernel::W32(data,1);kernel::W32(data+4,2);kernel::W32(data+8,0x14);
    auto cue=[&](uint32_t index,uint32_t id,uint32_t meta,const uint8_t* samples,uint32_t dest) {
        constexpr uint32_t block=0x3040;
        const uint32_t record=bank+0x100+index*0x48;
        kernel::W32(table+8*index,id);kernel::W32(table+8*index+4,record-data);
        std::memcpy(kernel::g_base+record,info.data()+meta,0x48);
        std::memcpy(kernel::g_base+bank+dest,samples,2*block);
        kernel::W32(record+36,bank+dest-data);
        kernel::W32(record+64,bank+dest+block-data);
    };
    cue(0,0x1E1E41B3,0x51E5,a.data()+0xD21D,0x0520);
    cue(1,0x61A20360,0x7A41,b.data()+0x7E5D,0x6960);
    return bank;
}

uint32_t TryLoadBank() {
    try {return LoadBank();}
    catch(const std::exception& e) {LOGR("Sound fallback unavailable: %s",e.what());return 0;}
}

void Resolve(PPCContext& ctx,uint32_t output) {
    if(uint32_t(ctx.r[28]) || uint32_t(ctx.r[30])!=kSlots)return;
    const uint32_t request=uint32_t(ctx.r[31]),sp=uint32_t(ctx.r[1]);
    if(!Range(request,0x11C) || kernel::R32(request+0x118)!=UINT32_MAX)return;
    const uint32_t name=request+12;
    if(!Named(name,"weap_44_pl_fire") && !Named(name,"weap_38_pl_fire"))return;
    const uint32_t end=uint32_t(ctx.r[29]);
    const auto level=FindLevelBank(end);
    if(level.slot==kSlots || sp<=0x1000 || !Range(sp-0x1000,0x1000+output+32))return;

    // The mixer retains guest pointers after this call. Keep one allocation for
    // the guest lifetime, and serialize updates to the native last-variant field.
    static const uint32_t bank=TryLoadBank();
    if(!bank)return;
    static std::mutex lock;
    std::lock_guard guard(lock);
    if(FindLevelBank(end)!=level)return;
    PPCContext call=ctx;
    std::array<uint8_t,0x1000> saved;
    auto* low=kernel::g_base+sp-saved.size();
    std::memcpy(saved.data(),low,saved.size());
    const uint32_t scratch=bank+0x200;
    const bool found=uint8_t(kernel::CallGuest(call,kLookup,{bank,name,scratch}))!=0;
    std::memcpy(low,saved.data(),saved.size());
    if(!found || FindLevelBank(end)!=level)return;
    std::memcpy(kernel::g_base+sp+output,kernel::g_base+scratch,32);
    // Native unload stops voices by their owning slot, even on a map reload.
    kernel::W32(request+0x118,level.slot);
    ctx.r[28]=1;
    LOGR("sound fallback: level=%s slot=%u cue=%s stream=%08X",level.name.data(),level.slot,
         reinterpret_cast<const char*>(kernel::g_base+name),kernel::R32(scratch+20));
}
}

bool ReuseCampaignSoundBank(PPCContext& ctx,uint8_t*) {
    using kernel::R32;
    const uint32_t manager=uint32_t(ctx.r[3]),name=uint32_t(ctx.r[4]),handle=uint32_t(ctx.r[5]);
    constexpr uint32_t slots=10072;
    if(!Range(manager,slots+kSlots*kStride)||!Range(name,10)||!Range(handle,28))return false;

    // Campaign streaming banks use m01_sr00 through m11_srXX, sometimes
    // with a letter suffix. Leave global, Practice and multiplayer alone.
    char text[10];
    for(unsigned i=0;i<sizeof(text);++i) {
        const auto c=kernel::R8(name+i);
        text[i]=char(c>='A' && c<='Z'?c+'a'-'A':c);
    }
    const auto digit=[](char c){return c>='0' && c<='9';};
    if(text[0]!='m'||!digit(text[1])||!digit(text[2])||std::memcmp(text+3,"_sr",3)||
       !digit(text[6])||!digit(text[7])||(text[8] && (text[8]<'a'||text[8]>'z'||text[9])))return false;
    const unsigned mission=(text[1]-'0')*10+text[2]-'0';
    if(!mission||mission>11)return false;
    const std::string_view key(text);

    // On a checkpoint retry the loader can create a temporary object for a
    // handle whose original, retained bank is still in the mixer.
    const uint32_t record=R32(handle+24);
    if(R32(handle+16)<2||!Range(record,8)||!R32(record))return false;
    const uint32_t bank=R32(record+4);
    if(!Range(bank,0x44)||!Named(bank+0x14,key))return false;
    for(uint32_t i=0;i<kSlots;++i) {
        const uint32_t slot=manager+slots+i*kStride;
        if(R32(slot+92)!=3||R32(slot)!=handle||R32(slot+8)!=bank||!Named(slot+12,key))continue;
        // Balance only the path reference acquired at 821E3984. The ready
        // slot keeps both its resource and its data reference.
        const uint32_t sp=uint32_t(ctx.r[1]);
        if(sp<=0x50||!Range(sp-0x50,0x50))return false;
        PPCContext call=ctx;
        kernel::CallGuest(call,0x821E34A0,{handle});
        return true;
    }
    return false;
}

void ResolvePracticeSound2D(PPCContext& ctx,uint8_t*) {Resolve(ctx,0x50);}
void ResolvePracticeSound3D(PPCContext& ctx,uint8_t*) {Resolve(ctx,0x70);}
