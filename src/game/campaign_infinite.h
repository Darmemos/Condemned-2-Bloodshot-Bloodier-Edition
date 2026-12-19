#pragma once
#include "campaign_player.h"
#include "common/native_options.h"

// Only override the result of the native flag read. The original tears
// command also grants weapons and changes the client's shared setting.
void CampaignInfiniteAmmoServer(PPCContext& ctx,uint8_t*) {
    if (ctx.r[11]) return;
    const auto cheats=condemned2::GetCampaignCheats();
    if (cheats.infinite && cheats.player && uint32_t(ctx.r[3])==cheats.player &&
        condemned2::campaign::Player()==cheats.player) ctx.r[11]=1;
}

void CampaignInfiniteAmmoClient(PPCContext& ctx,uint8_t*) {
    if (ctx.r[11]) return;
    const auto cheats=condemned2::GetCampaignCheats();
    if (cheats.infinite && cheats.player && condemned2::campaign::Player()==cheats.player) ctx.r[11]=1;
}
