#include "campaign_player.h"
#include "campaign_infinite.h"
#include "campaign_ghost.h"
#include "campaign_inventory.h"
#include "common/native_options.h"
#include <array>
#include <cstring>

namespace {
using namespace condemned2;
using campaign::Readable;

bool ServerContext() {
    return Readable(0x829644F8,4) && Readable(0x82940E00,4) &&
           kernel::R32(0x829644F8)==kernel::R32(0x82940E00);
}

void Protect(PPCContext& ctx, uint32_t component, uint32_t object) {
    const auto cheats=GetCampaignCheats();
    if (!cheats.god || !cheats.player || component!=cheats.player+484 || !ServerContext() ||
        campaign::Player()!=cheats.player || kernel::R32(cheats.player+4)!=object) return;
    // Retail God Mode also writes the serialized +0xD58 flag. Only mask the
    // result of this CanDamage read so the player's own flags stay intact.
    ctx.r[11]&=~uint64_t(4);
}

void Refill(const PPCContext& ctx,CampaignCheats request) {
    // The hook interrupts a guest frame. Keep the native calls' stack private.
    std::array<uint8_t,0x11000> saved;
    const uint32_t sp=uint32_t(ctx.r[1]),low=sp-uint32_t(saved.size());
    if (sp<=saved.size() || !Readable(low,uint32_t(saved.size()))) return;
    std::memcpy(saved.data(),kernel::g_base+low,saved.size());
    const auto call=[&](uint32_t fn){
        PPCContext copy=ctx;
        copy.r[1]=(sp-0x100)&~15u;
        kernel::W32(uint32_t(copy.r[1]),sp);
        kernel::CallGuest(copy,fn,{request.player});
    };
    // A guest call may change player or session. Recheck before each grant.
    const uint32_t p=request.player;
    const auto active=[&]{return ServerContext() && campaign::Player()==p;};
    if (request.health && active()) call(0x8249C618);
    if (request.armor && active()) {
        // The campaign player normally has zero native armor capacity.
        if (campaign::ArmorReady(p)) call(0x8249C668);
        else if (!kernel::R32(p+0x22C)) RefillCampaignArmor(p);
    }
    if (request.weapons && active() && campaign::WeaponsReady(p)) call(0x8249C710);
    if (request.mods && active() && campaign::ModsReady(p)) {
        campaign::ModGrant grant(p);
        call(0x8249C760);
    }
    if (request.gear && active() && campaign::GearReady(p)) call(0x8249C7B0);
    if (request.ammo && active() && campaign::AmmoReady(p)) call(0x8249C6C0);
    std::memcpy(kernel::g_base+low,saved.data(),saved.size());
}
}

void CampaignReset(PPCContext&,uint8_t*) { condemned2::ResetCampaignCheats(); }
void CampaignHealthDamage(PPCContext& ctx,uint8_t*) { Protect(ctx,uint32_t(ctx.r[26]),uint32_t(ctx.r[29])); }
void CampaignArmorDamage(PPCContext& ctx,uint8_t*) { Protect(ctx,uint32_t(ctx.r[29]),uint32_t(ctx.r[30])); }

void CampaignAbsorbDamage(PPCContext& ctx,uint8_t*) {
    const auto cheats=GetCampaignCheats();
    if (cheats.armor_points>0 && cheats.player && uint32_t(ctx.r[26])==cheats.player+484 &&
        ServerContext() && campaign::Player()==cheats.player && kernel::R32(cheats.player+4)==uint32_t(ctx.r[29]))
        ctx.f[0]=AbsorbCampaignDamage(cheats.player,ctx.f[0]);
}

void CampaignRefills(PPCContext& ctx,uint8_t*) {
    const auto cheats=GetCampaignCheats();
    if (!cheats.player || !ServerContext() || !Readable(0x8294F74C,4) || !ctx.r[31] ||
        uint32_t(ctx.r[31])!=kernel::R32(0x8294F74C)) return;
    if (campaign::Player()!=cheats.player) { ResetCampaignCheats(); return; }
    if (!cheats.Pending() || !Readable(0x8294C9F8,4)) return;
    const uint32_t server=kernel::R32(0x8294C9F8);
    if (!Readable(server,0xACBD) || kernel::R8(server+0xACBC)) return;
    const auto request=TakeCampaignRefills();
    if (request.player==cheats.player) Refill(ctx,request);
}
