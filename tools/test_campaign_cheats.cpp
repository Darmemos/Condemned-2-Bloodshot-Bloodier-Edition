// Isolated guest memory and native-call recorder. No game, saves or network.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <array>
#include <bit>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include <limits>
#include <vector>
#include "xdk/hle.h"

namespace kernel { uint8_t* g_base=nullptr; }
namespace mem {
bool IsCommitted(uint32_t at) {
    MEMORY_BASIC_INFORMATION info{};
    return VirtualQuery(kernel::g_base+at,&info,sizeof(info)) && info.State==MEM_COMMIT;
}
}
namespace logx { void Write(Level,const char*,...) {} }
#include "../src/common/native_options.cpp"
#include "../src/game/campaign_cheats.cpp"

namespace fixture {
using namespace condemned2;
using kernel::W8;
using kernel::W16;
using kernel::W32;
using kernel::R32;
using enum CampaignCheat;
constexpr uint32_t stack=0x30000,connection=0x31000,manager=0x32000,client=0x33000,local=0x34000;
constexpr uint32_t mission=0x35000,players=0x36000,player=0x37000,object=0x39000,server=0x40000;
constexpr uint32_t commands=0x50000,movie=0x51000,inventory=0x52000,database=0x53000;
constexpr uint32_t weapon=0x57000,record=0x58000,mod=0x59000,ai=0x5A000,stimulus=0x5B000;
const std::initializer_list<CampaignCheat> all{GodMode,InfiniteAmmo,Ghost,Health,Armor,Weapons,Mods,Gear,Ammo};
const std::vector<CampaignCheat> grants{Health,Armor,Weapons,Mods,Gear,Ammo};
std::vector<CampaignCheat> calls;
unsigned checks=0,join_after=0;
void Check(bool ok,const char* why) {
    ++checks;
    if(!ok){std::fprintf(stderr,"FAIL %u: %s\n",checks,why);std::exit(1);}
}
void Setup() {
    native_options::End(movie);
    ResetCampaignCheats();
    calls.clear();join_after=0;
    std::memset(kernel::g_base+0x10000,0,0x50000);
    std::memset(kernel::g_base+0x82920000,0,0x50000);
    std::memset(kernel::g_base+stack-0x11000,0x5A,0x11000);
    W32(0x82936328,2); W32(0x82938A58,connection); W32(connection,0x8201A5A0); W32(connection+0x298,4);
    W32(0x82940E00,0x3A000); W32(0x3A000,0x82006BC0); W32(0x829644F8,0x3A000); W32(0x8294C9F8,server);
    W32(0x8294F74C,commands); W32(0x8292BB70,manager); W32(0x829343AC,client); W32(client+604,local);
    W32(0x82935230,mission);
    std::strcpy(reinterpret_cast<char*>(kernel::g_base+mission+0x1C),"Worlds\\SP\\Mission_01\\M01.wld");
    W32(0x8294DD10,players); W32(0x8294DD14,players+4); W32(players,player);
    W32(player,0x82030FD4); W32(player+4,object); W32(player+484,0x820384B4);
    W8(player+544,6); W8(player+0xD4C,1);
    W32(player+3540,inventory); W32(inventory+32,object); W32(inventory+44,0x54000); W32(inventory+56,0x55000);
    W32(0x82966CA8,0x56000); W32(0x82967140,database); W16(database+324,2); W16(database+326,3);
    W8(player+0x274,1); W32(player+0x22C,std::bit_cast<uint32_t>(50.f));
    W32(player+0xDD0,player); W32(inventory+36,player); W32(0x54000,weapon);
    W32(weapon,0x82013D9C); W32(weapon+0x50,record);
    W32(database+0x188,0x5C000); W32(database+0x18C,0x5C008);
    W16(player+0xDC8,1); W32(player+0xDDC,0x5D000); W32(player+0xDE0,0x5D004);
    W8(database+0x148,18); W32(player+0xDEC,0x5E000); W32(player+0xDF0,0x5E012);
    W32(0x8296E6B4,ai); W32(ai,0x82075970); W32(player+0x164,5);
    W32(stimulus+4,1); W32(stimulus+8,5); W32(stimulus+0x1C,object);
}
uint64_t Open(bool main=false) {
    native_options::Begin(movie,main);
    const auto generation=GetNativeOptionsState().generation;
    native_options::Publish(generation,{},campaign::Player());
    return generation;
}
void Enable(std::initializer_list<CampaignCheat> requested=all) {
    Setup();
    const auto g=Open();
    for(auto c:requested)
        Check(ToggleCampaignCheat(g,c),"campaign accepts each cheat");
    native_options::End(movie);
}
void Damage(bool protect,uint32_t target=player,uint32_t handle=object) {
    for(bool armor:{false,true}){
        PPCContext ctx{};
        ctx.r[armor?29:26]=target+484; ctx.r[armor?30:29]=handle;
        ctx.r[11]=0x76;
        auto expected=ctx;
        if(protect)expected.r[11]&=~4ull;
        if(armor)CampaignArmorDamage(ctx,kernel::g_base);
        else CampaignHealthDamage(ctx,kernel::g_base);
        Check(!std::memcmp(&ctx,&expected,sizeof(ctx)),armor?"armor damage mask":"health damage mask");
    }
    Check(kernel::R8(player+544)==6 && !kernel::R8(player+3416),"no serialized God mode writes");
}
void AmmoFlags(bool enabled) {
    for(auto callback:{CampaignInfiniteAmmoServer,CampaignInfiniteAmmoClient}){
        for(auto flag:{0u,1u,5u}){
            PPCContext ctx{};
            ctx.r[3]=player;ctx.r[11]=flag;
            auto expected=ctx;
            if(enabled&&!flag)expected.r[11]=1;
            callback(ctx,kernel::g_base);
            Check(!std::memcmp(&ctx,&expected,sizeof(ctx)),"only the eligible ammo flag changes");
        }
    }
    PPCContext other{};other.r[3]=player+0x1000;
    CampaignInfiniteAmmoServer(other,kernel::g_base);
    Check(!other.r[11]&&!kernel::R8(player+0xD59)&&!kernel::R8(0x8293522C),"no other owner or saved ammo flags");
}
void Sight(bool hidden,uint32_t type=1,uint32_t owner=ai,uint32_t target=stimulus) {
    PPCContext ctx{};
    ctx.r[10]=type;ctx.r[27]=owner;ctx.r[31]=target;
    auto expected=ctx;
    if(hidden)expected.r[10]=0;
    const auto id=R32(player+0x164);
    CampaignGhost(ctx,kernel::g_base);
    Check(!std::memcmp(&ctx,&expected,sizeof(ctx))&&R32(player+0x164)==id,"only the local sight check changes");
}
void Absorb(double input,double remaining,float points,uint32_t target=player,uint32_t handle=object) {
    PPCContext ctx{};
    ctx.r[26]=target+484;ctx.r[29]=handle;ctx.f[0]=input;
    auto expected=ctx;expected.f[0]=remaining;
    CampaignAbsorbDamage(ctx,kernel::g_base);
    Check(!std::memcmp(&ctx,&expected,sizeof(ctx))&&GetCampaignCheats().armor_points==points,
          "campaign armor absorbs only finite positive damage to its owner");
}
void GrantMod(uint32_t item=mod,uint32_t gun=record,uint32_t index=0,uint32_t owner=inventory) {
    PPCContext ctx{};
    ctx.r[3]=owner;ctx.r[4]=gun;ctx.r[5]=item;ctx.r[23]=index;
    const auto previous=ctx;
    CampaignGrantMod(ctx,kernel::g_base);
    Check(!std::memcmp(&ctx,&previous,sizeof(ctx)),"preserve mod callback registers");
}
void Tick(uint32_t sp=stack,uint32_t receiver=commands) {
    PPCContext ctx{};
    ctx.r[1]=sp;ctx.r[31]=receiver;
    const auto original=ctx;
    std::array<uint8_t,0x11000> before;
    auto* data=kernel::g_base+stack-before.size();
    std::memcpy(before.data(),data,before.size());
    CampaignRefills(ctx,kernel::g_base);
    Check(!std::memcmp(&ctx,&original,sizeof(ctx)),"preserve caller CPU");
    Check(!std::memcmp(before.data(),data,before.size()),"restore borrowed stack");
}
void TestSight() {
    Enable({Ghost});Sight(true);
    Sight(false,2);Sight(false,1,ai+4);Sight(false,1,ai,0x5FFFC);
    for(auto address:{ai,stimulus+4,stimulus+8,stimulus+0x1C}){
        const auto saved=R32(address);
        W32(address,saved+1);Sight(false);W32(address,saved);
    }
    for(auto id:{0u,UINT32_MAX}){
        W32(player+0x164,id);W32(stimulus+8,id);Sight(false);
    }
}
void TestArmor() {
    Enable({Armor});Tick();Tick();
    Check(calls==std::vector{Armor}&&!GetCampaignCheats().armor_points,"native armor takes precedence");
    for(auto value:{50.f,-1.f,std::numeric_limits<float>::infinity()}){
        Enable({Armor});W32(player+0x230,std::bit_cast<uint32_t>(value));Tick();
        Check(calls.empty()&&!GetCampaignCheats().armor_points,"full or invalid armor is unchanged");
    }
    Enable({Armor});W8(player+0x274,0);Tick();
    Check(calls.empty()&&!GetCampaignCheats().armor_points,"native armor disabled");
    Enable({Armor});W32(player+0x22C,0);W8(server+0xACBC,1);Tick();
    Check(!GetCampaignCheats().armor_points,"fallback waits until resume");
    W8(server+0xACBC,0);Tick();
    Check(calls.empty()&&GetCampaignCheats().armor_points==100,"zero native capacity uses temporary armor");
    Absorb(15,15,100,player+4);Absorb(15,15,100,player,object+4);
    Absorb(-1,-1,100);Absorb(INFINITY,INFINITY,100);
    Absorb(87,0,13);Tick();Absorb(25,12,0);Absorb(10,10,0);
    Check(!R32(player+0x22C)&&!R32(player+0x230),"no serialized armor writes");
    Check(ToggleCampaignCheat(Open(),Armor),"queue another temporary refill");
    native_options::End(movie);Tick();
    Check(GetCampaignCheats().armor_points==100,"fallback can refill after depletion");
    PPCContext ctx{};CampaignReset(ctx,kernel::g_base);Absorb(10,10,0);
}
void TestInventory() {
    for(auto address:{player+0xDD0,inventory+36,weapon,0x82966CA8u}){
        Enable({Weapons,Mods});W32(address,0);Tick();
        Check(calls.empty(),"invalid inventory owner, weapon type or database");
    }
    Enable({Weapons,Mods});W32(0x54000,0x5FFFC);Tick();
    Check(calls.empty(),"unreadable weapon record");
    for(auto address:{player+0xDDC,player+0xDE0,database+0x188,database+0x18C}){
        Enable({Weapons,Gear});W32(address,0);Tick();
        Check(calls==std::vector{Gear},"bad weapon list skips only the weapon grant");
    }
    for(auto address:{player+0xDEC,player+0xDF0}){
        Enable({Weapons,Gear});W32(address,0);Tick();
        Check(calls==std::vector{Weapons},"bad gear span skips only the gear grant");
    }
    Enable({Mods});GrantMod();
    Check(!R32(weapon+0x5C),"unrelated mod call cannot install anything");
    {
        campaign::ModGrant pending(player);
        GrantMod(0);GrantMod(0x60000);GrantMod(mod,record+4);
        GrantMod(mod,record,2);GrantMod(mod,record,0,inventory+4);
        Check(!R32(weapon+0x5C),"mod requires a matching inventory, weapon and record");
        W32(weapon+0x5C,mod+4);W32(weapon+0x64,mod);
        GrantMod();
        Check(!R32(weapon+0x60),"skip an existing mod beyond a free slot");
        GrantMod(mod+8);GrantMod(mod+12);GrantMod(mod+16);
        Check(R32(weapon+0x5C)==mod+4&&R32(weapon+0x60)==mod+8&&R32(weapon+0x64)==mod&&
              R32(weapon+0x68)==mod+12&&!R32(weapon+0x6C),"fill only free slots without replacing existing mods");
    }
    Enable({Health,Armor,Weapons,Mods,Gear,Ammo});
    W32(player+0x22C,0);join_after=1;Tick();
    Check(calls==std::vector{Health}&&!GetCampaignCheats().armor_points,"multiplayer blocks pending fallback armor too");
}
}
namespace kernel {
uint64_t CallGuest(PPCContext& ctx,uint32_t fn,const uint32_t* args,size_t count) {
    using namespace fixture;
    Check(count==1&&args[0]==player,"only the campaign player receives a grant");
    Check(ctx.r[1]<stack&&ctx.r[1]>stack-0x10000,"separate guest frame");
    Check(R32(uint32_t(ctx.r[1]))==stack,"native stack backchain");
    Check(R32(0x829644F8)==R32(0x82940E00)&&!R8(server+0xACBC)&&campaign::Player()==player,"running campaign server only");
    switch(fn){
    case 0x8249C618:calls.push_back(Health);break;
    case 0x8249C668:calls.push_back(Armor);break;
    case 0x8249C710:calls.push_back(Weapons);break;
    case 0x8249C760:calls.push_back(Mods);break;
    case 0x8249C7B0:calls.push_back(Gear);break;
    case 0x8249C6C0:calls.push_back(Ammo);break;
    default:Check(false,"unexpected native call");
    }
    Check(campaign::ModGrant::active==(calls.back()==Mods?player:0),"mod context restricted to the native grant");
    if(calls.size()==join_after)W32(connection+0x298,3);
    if(calls.back()==Mods){
        GrantMod();
        Check(R32(weapon+0x5C)==(calls.size()==join_after?0:mod),"pending mod cannot reach multiplayer");
    }
    std::memset(g_base+uint32_t(ctx.r[1])-0x800,0xCD,0x800);
    std::memset(&ctx,0xAB,sizeof(ctx));
    return 0;
}
}
int main() {
    using namespace fixture;
    kernel::g_base=static_cast<uint8_t*>(VirtualAlloc(nullptr,0x100000000ull,MEM_RESERVE,PAGE_NOACCESS));
    Check(kernel::g_base,"reserve guest space");
    for(auto at:{0x10000u,0x82920000u})
        Check(VirtualAlloc(kernel::g_base+at,0x50000,MEM_COMMIT,PAGE_READWRITE)!=nullptr,"commit fixture");
    Setup();
    Check(campaign::Player()==player,"live local campaign");
    Damage(false);AmmoFlags(false);Sight(false);
    const auto menu=Open(true);
    for(auto c:all)Check(!ToggleCampaignCheat(menu,c),"main menu unavailable");
    native_options::End(movie);
    const auto g=Open();
    Check(!ToggleCampaignCheat(menu,CampaignCheat::Health),"stale menu rejected");
    native_options::Suspend(g,true);
    Check(!ToggleCampaignCheat(g,CampaignCheat::Ammo),"suspended menu rejected");
    native_options::Suspend(g,false);
    Check(ToggleCampaignCheat(g,CampaignCheat::GodMode),"enable");
    Damage(true);
    Damage(false,player+0x1000);
    Damage(false,player,object+4);
    Check(ToggleCampaignCheat(g,CampaignCheat::GodMode),"disable");
    Damage(false);
    for(bool enabled:{true,false}){
        Check(ToggleCampaignCheat(g,InfiniteAmmo),"toggle infinite ammo");
        AmmoFlags(enabled);Sight(!enabled);
        Check(ToggleCampaignCheat(g,Ghost),"toggle ghost mode separately");
        AmmoFlags(enabled);Sight(enabled);Tick();
        Check(calls.empty(),"toggles never grant inventory");
    }
    Check(RequestNativeOptionsExit(g)&&!ToggleCampaignCheat(g,CampaignCheat::Ammo),"pending exit rejected");
    native_options::End(movie);
    Check(!ToggleCampaignCheat(g,CampaignCheat::Health),"closed menu rejected");

    for(unsigned i=1;i<=11;++i){
        W32(mission+0x14,i-1);
        std::snprintf(reinterpret_cast<char*>(kernel::g_base+mission+0x1C),64,"worlds\\sp\\mission_%02u\\m%02u.wld",i,i);
        Check(campaign::Player()==player,"campaign mission accepted");
    }
    for(auto cancel:grants){
        Enable();
        Check(ToggleCampaignCheat(Open(),cancel),"cancel one request on reopening");
        native_options::End(movie);Tick();Tick();
        auto expected=grants;std::erase(expected,cancel);
        Check(calls==expected,"only remaining grants run once");
    }
    for(unsigned n=1;n<grants.size();++n){
        Enable();join_after=n;Tick();
        Check(calls==std::vector<CampaignCheat>(grants.begin(),grants.begin()+n),"stop when multiplayer starts during a grant");
        Check(!campaign::ModGrant::active,"transition closes the mod grant context");
        Damage(false);AmmoFlags(false);Sight(false);Tick();
        Check(!GetCampaignCheats().player&&!GetCampaignCheats().Pending(),"drop old requests on transition");
        W32(connection+0x298,4);Tick();
        Check(calls.size()==n,"a new campaign cannot replay requests");
    }
    Enable();Open(true);Tick();
    Check(!GetCampaignCheats().player&&calls.empty(),"main menu cancels earlier campaign requests");
    Enable();
    W8(server+0xACBC,1);Tick();
    Check(calls.empty(),"no grants while paused");
    W8(server+0xACBC,0);Tick();Tick();
    Check(calls==grants&&!GetCampaignCheats().Pending(),"all grants consumed exactly once");
    Check(R32(weapon+0x5C)==mod&&!campaign::ModGrant::active,"grant installs compatible mod and closes context");
    Damage(true);AmmoFlags(true);Sight(true);
    PPCContext ctx{};
    CampaignReset(ctx,kernel::g_base);
    Check(!GetCampaignCheats().player,"reset clears the session");
    Damage(false);AmmoFlags(false);Sight(false);

    auto reject=[](auto change,const char* why) {
        Enable();RefillCampaignArmor(player);change();
        Check(!campaign::Player(),why);
        Damage(false);AmmoFlags(false);Sight(false);Absorb(15,15,100);
        {campaign::ModGrant pending(player);GrantMod();}
        Tick();
        Check(calls.empty()&&!R32(weapon+0x5C),why);
        const auto generation=Open();
        for(auto c:all)Check(!ToggleCampaignCheat(generation,c),why);
    };
    for(uint32_t mode:{0u,1u,2u,3u,5u,0xFFFFFFFFu})
        reject([=]{W32(connection+0x298,mode);},"host, peer and non-campaign connection modes");
    reject([]{W32(manager+0x278,4);},"multiplayer server despite client mode");
    reject([]{W32(0x82936328,1);},"outside gameplay");
    reject([]{W8(0x829363E4,1);},"loading");
    reject([]{W32(0x82938A58,0);},"connection absent");
    reject([]{W32(connection,0);},"connection type mismatch");
    reject([]{W32(0x82940E00,0x60000);},"unreadable server");
    reject([]{W32(0x3A000,0);},"server type mismatch");
    reject([]{W32(0x82935230,0xFFFFFFFC);},"wrapped mission address");
    reject([]{W8(mission+0x10,1);},"custom level");
    reject([]{W32(mission+0x14,11);},"unknown mission");
    reject([]{W32(mission+0x18,1);},"alternate level");
    reject([]{W8(mission+0x1C+7,'m');},"wrong world");
    reject([]{W8(mission+0x1C+23,'2');},"mismatched mission and world");
    reject([]{W32(client+604,0);},"no local player");
    reject([]{W32(client+608,local+4096);},"two local players");
    reject([]{W32(0x8294DD14,players+8);},"two server players");
    reject([]{W32(players,player+1);},"misaligned player");
    reject([]{W32(player,0);},"nonplayer");
    reject([]{W32(player+4,0);},"missing handle");
    reject([]{W32(player+484,0);},"unexpected damage component");
    reject([]{W8(player+0xD4C,0);},"inactive player");
    Enable();
    std::memcpy(kernel::g_base+player+0x1000,kernel::g_base+player,0x1000);
    W32(players,player+0x1000);
    Check(campaign::Player()==player+0x1000,"replacement is a valid campaign player");
    Damage(false);Damage(false,player+0x1000);AmmoFlags(false);Sight(false);Tick();
    Check(calls.empty()&&!GetCampaignCheats().player,"a new player cannot inherit cheats");
    Enable();W32(0x829644F8,client);Damage(false);Sight(false);Tick();
    Check(calls.empty(),"client context cannot run refills");
    Enable();Tick(stack,commands+4);
    Check(calls.empty(),"unrelated command manager");
    Enable();Tick(0x400);
    Check(calls.empty(),"unusable guest stack");
    for(auto at:{0x82966CA8u,0x82967140u,player+3540,inventory+44,inventory+56}){
        Enable({Health,Ammo});W32(at,0);Tick();
        Check(calls==std::vector{Health},"missing database or inventory prevents ammo refill only");
    }
    Enable({Health,Ammo});W16(database+326,0);Tick();
    Check(calls==std::vector{Health},"empty ammo table");
    for(auto offset:{44u,56u}){
        Enable({Health,Ammo});W32(inventory+offset,0x5FFFC);Tick();
        Check(calls==std::vector{Health},"weapon or ammo array crosses into unreadable page");
    }
    TestSight();TestArmor();TestInventory();
    VirtualFree(kernel::g_base,0,MEM_RELEASE);
    std::printf("PASS: %u campaign cheat checks\n",checks);
}
