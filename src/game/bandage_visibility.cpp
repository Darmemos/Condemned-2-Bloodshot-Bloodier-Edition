#include "xdk/hle.h"
#include <string_view>

PPC_EXTERN_FUNC(__imp__sub_8244E420);
PPC_EXTERN_FUNC(__imp__sub_82539490);

namespace {
bool Range(uint32_t address,uint32_t size) {
    if(!kernel::g_base||!address||!size||address>UINT32_MAX-size)return false;
    for(uint64_t at=address;at<uint64_t(address)+size;at=(at&~uint64_t(4095))+4096)
        if(!mem::IsCommitted(uint32_t(at)))return false;
    return mem::IsCommitted(address+size-1);
}
// TU0x201 socket entries use the native 28-byte small-string layout.
uint32_t String(uint32_t object) {
    if(!Range(object,28))return 0;
    const uint32_t size=kernel::R32(object+20),capacity=kernel::R32(object+24);
    if(size>1024||size>capacity)return 0;
    const uint32_t address=capacity<16?object+4:kernel::R32(object+4);
    return Range(address,size+1)&&kernel::R8(address+size)==0?address:0;
}
bool Equals(uint32_t address,std::string_view expected,bool fold=false) {
    if(!Range(address,uint32_t(expected.size()+1)))return false;
    for(size_t i=0;i<=expected.size();++i) {
        uint8_t value=kernel::R8(address+uint32_t(i));
        if(fold&&value>='A'&&value<='Z')value+=uint8_t('a'-'A');
        if(value!=(i==expected.size()?0:uint8_t(expected[i])))return false;
    }
    return true;
}
void RemoveHeadBandage(const PPCContext& context,uint8_t* base,uint32_t character) {
    if(!Range(character,636))return;
    const uint32_t parent=kernel::R32(character+4),manager=kernel::R32(character+632);
    if(!parent||!Range(manager,44)||kernel::R32(manager+12)!=parent)return;
    const uint32_t begin=kernel::R32(manager+36),end=kernel::R32(manager+40);
    if(end<=begin||(begin&3)||(end&3)||end-begin>128*4||!Range(begin,end-begin))return;
    uint32_t selected=0,socket=0,name=0;
    for(uint32_t at=begin;at<end;at+=4) {
        const uint32_t entry=kernel::R32(at);
        if(!Range(entry,60))return;
        const uint32_t entry_socket=String(entry);
        if(!entry_socket)return;
        if(!Equals(entry_socket,"head",true))continue;
        // The native remover selects by socket, so reject ambiguous head slots.
        if(selected)return;
        selected=entry;socket=entry_socket;name=String(entry+28);
    }
    if(!selected||!name||!Equals(name,"Thug3_bandage"))return;
    const uint32_t attachment=kernel::R32(selected+56);
    if(!Range(attachment,40)||!kernel::R32(attachment+36))return;
    // The original helper has returned: bytes below its caller's SP are no
    // longer live. Keep removal's frame below SP and preserve the caller frame.
    const uint32_t sp=uint32_t(context.r[1]);
    if(sp<0x4050||!Range(sp-0x4050,0x4050))return;
    PPCContext call=context;
    const uint32_t frame=(sp-0x400)&~15u;
    kernel::W32(frame,sp);call.r[1]=frame;
    call.r[3]=manager;call.r[4]=name;call.r[5]=socket;
    __imp__sub_82539490(call,base);
}
}

// HeadPieces are hidden on the character model; this separately socketed prop
// otherwise survives because its authored DeleteOnDeath/DetachOnDeath are false.
PPC_FUNC(sub_8244E420) {
    const uint32_t character=uint32_t(ctx.r[3]);
    const bool hide=ctx.r[4]==1;
    __imp__sub_8244E420(ctx,base);
    if(hide)RemoveHeadBandage(ctx,base,character);
}
