#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "xdk/hle.h"

namespace kernel { uint8_t* g_base=nullptr; }
namespace mem { bool IsCommitted(uint32_t at){return at>=0x10000&&at<0x30000;} }
namespace {
unsigned checks=0,original_calls=0,remove_calls=0;
constexpr uint32_t character=0x11000,manager=0x12000,entries=0x13000;
constexpr uint32_t head=0x14000,hand=0x14100,duplicate=0x14200,attachment=0x15000,stack=0x2F000;
void Check(bool value,const char* why){++checks;if(!value){std::fprintf(stderr,"FAIL: %s\n",why);std::exit(1);}}
void Result(PPCContext& ctx){ctx.r[3]=0x12345678;ctx.r[11]=0x23456789;ctx.f[7]=12.25;ctx.lr=0x8244E658;}
}
PPC_FUNC(__imp__sub_8244E420){++original_calls;Result(ctx);}
PPC_FUNC(__imp__sub_82539490){
    ++remove_calls;
    Check(original_calls==1,"original visibility finishes before attachment removal");
    Check(ctx.r[3]==manager,"native attachment manager is retained");
    Check(!std::strcmp(reinterpret_cast<char*>(base+ctx.r[4]),"Thug3_bandage"),"native removal receives existing attachment name");
    Check(!_stricmp(reinterpret_cast<char*>(base+ctx.r[5]),"head"),"native removal receives existing head socket");
    Check(ctx.r[1]<=stack-0x400&&kernel::R32(uint32_t(ctx.r[1]))==stack,"native removal has separate guest stack/backchain");
    std::memset(base+ctx.r[1]-0x100,0xA5,0x100);
    std::memset(base+ctx.r[1]+0x40,0x5A,0x100);
    kernel::W32(head+56,0);
    ctx.r[3]=0xDEADBEEF;ctx.r[8]=0;ctx.f[7]=-1;ctx.lr=0;
}
#include "../src/game/bandage_visibility.cpp"

void PutString(uint32_t at,const char* value,bool heap=false){
    const uint32_t size=uint32_t(std::strlen(value)),address=heap?at+0x8000:at+4;
    kernel::W32(at+20,size);kernel::W32(at+24,heap?64:15);
    if(heap)kernel::W32(at+4,address);
    std::memcpy(kernel::g_base+address,value,size+1);
}
void Fixture(bool heap=false){
    std::memset(kernel::g_base+0x10000,0,0x20000);
    kernel::W32(character+4,0x16000);kernel::W32(character+632,manager);
    kernel::W32(manager+12,0x16000);kernel::W32(manager+36,entries);kernel::W32(manager+40,entries+8);
    kernel::W32(entries,head);kernel::W32(entries+4,hand);
    PutString(head,"Head",heap);PutString(head+28,"Thug3_bandage",heap);
    PutString(hand,"RightHand");PutString(hand+28,"Weapon");
    kernel::W32(head+56,attachment);kernel::W32(attachment+36,0x17000);
}
void Run(uint64_t hide,bool remove,uint32_t owner=character,uint32_t sp=stack){
    original_calls=remove_calls=0;
    PPCContext ctx{};
    for(size_t i=0;i<32;++i){ctx.r[i]=0xABCDEF0000000000ull+i;ctx.f[i]=i+0.5;}
    ctx.r[1]=sp;ctx.r[3]=owner;ctx.r[4]=hide;
    auto expected=ctx;Result(expected);
    std::array<uint8_t,0x10000> before{};
    std::memcpy(before.data(),kernel::g_base+0x10000,before.size());
    std::array<uint8_t,0x1000> caller_frame{};
    std::memcpy(caller_frame.data(),kernel::g_base+stack,caller_frame.size());
    sub_8244E420(ctx,kernel::g_base);
    Check(original_calls==1,"native visibility always executes exactly once");
    Check(remove_calls==unsigned(remove),"only eligible bandage is removed");
    Check(!std::memcmp(&ctx,&expected,sizeof(ctx)),"native result and all CPU registers are preserved");
    Check(!std::memcmp(caller_frame.data(),kernel::g_base+stack,caller_frame.size()),"live caller frame survives native callee stack writes");
    if(remove)std::memset(before.data()+head+56-0x10000,0,4);
    Check(!std::memcmp(before.data(),kernel::g_base+0x10000,before.size()),"only native helper changes attachment state");
}
int main(){
    kernel::g_base=static_cast<uint8_t*>(VirtualAlloc(nullptr,0x100000000ull,MEM_RESERVE,PAGE_NOACCESS));
    Check(kernel::g_base,"reserve guest space");
    Check(VirtualAlloc(kernel::g_base+0x10000,0x20000,MEM_COMMIT,PAGE_READWRITE)!=nullptr,"commit fixture");
    for(bool heap:{false,true}){Fixture(heap);Run(1,true);Run(1,false);Fixture(heap);Run(0,false);Run(2,false);}
    Fixture();PutString(head+28,"Other_bandage");Run(1,false);
    Fixture();PutString(head+28,"Thug3_bandages");Run(1,false);
    Fixture();PutString(head,"Neck");Run(1,false);
    Fixture();kernel::W32(manager+12,0x16004);Run(1,false);
    Fixture();kernel::W32(character+632,0);Run(1,false);
    Fixture();kernel::W32(head+56,0);Run(1,false);
    Fixture();kernel::W32(head+56,0x50000);Run(1,false);
    Fixture();kernel::W32(attachment+36,0);Run(1,false);
    Fixture();PutString(duplicate,"head");PutString(duplicate+28,"Other");
    kernel::W32(entries+8,duplicate);kernel::W32(manager+40,entries+12);Run(1,false);
    Fixture();kernel::W32(manager+40,entries-4);Run(1,false);
    Fixture();kernel::W32(manager+40,entries+513);Run(1,false);
    Fixture();kernel::W32(manager+36,0x2FFFC);kernel::W32(manager+40,0x30004);Run(1,false);
    Fixture();kernel::W32(entries+4,0x2FFF0);Run(1,false);
    Fixture();kernel::W32(head+24,16);kernel::W32(head+4,0x2FFFE);Run(1,false);
    Fixture();kernel::W32(head+20,1025);Run(1,false);
    Fixture();kernel::W32(head+20,16);Run(1,false);
    Fixture();Run(1,false,0);Run(1,false,0xFFFFFFF0);Run(1,false,character,0x4000);Run(1,false,character,0x11000);
    VirtualFree(kernel::g_base,0,MEM_RELEASE);
    std::printf("PASS: %u bandage ownership, native lifetime, malformed state and CPU preservation checks\n",checks);
}
