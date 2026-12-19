#pragma once
#include "campaign_player.h"
#include "common/native_options.h"

// Native Poltergeist unregisters the player's sight stimulus. Its ID is saved
// at 82450CE8, so reject only the live AI check and leave the record intact.
void CampaignGhost(PPCContext& ctx,uint8_t*) {
    using namespace condemned2;
    using campaign::Readable;
    using kernel::R32;
    if (ctx.r[10]!=1) return;
    const auto cheats=GetCampaignCheats();
    if (!cheats.ghost || !cheats.player) return;
    const uint32_t manager=uint32_t(ctx.r[27]),stimulus=uint32_t(ctx.r[31]);
    if (!Readable(0x8296E6B4,4) || R32(0x8296E6B4)!=manager ||
        !Readable(manager,4) || R32(manager)!=0x82075970 ||
        !Readable(stimulus,0x20) || R32(stimulus+4)!=1 ||
        !Readable(0x829644F8,4) || campaign::Player()!=cheats.player ||
        R32(0x829644F8)!=R32(0x82940E00)) return;
    const uint32_t id=R32(cheats.player+0x164);
    if (id && id!=UINT32_MAX && R32(stimulus+8)==id && R32(stimulus+0x1C)==R32(cheats.player+4))
        ctx.r[10]=0;
}
