#pragma once
#include "campaign_player.h"
#include <bit>
#include <cmath>

namespace condemned2::campaign {
inline bool ArmorReady(uint32_t player) {
    if (!Readable(player,0x275) || !(kernel::R8(player+0x274)&1)) return false;
    const float limit=std::bit_cast<float>(kernel::R32(player+0x22C));
    const float current=std::bit_cast<float>(kernel::R32(player+0x230));
    return std::isfinite(limit) && current>=0 && current<limit;
}

inline bool AmmoReady(uint32_t player) {
    if (!Readable(player,0xDD8) || !Readable(0x82967140,4) || !Readable(0x82966CA8,4)) return false;
    const uint32_t db=kernel::R32(0x82967140), inventory=kernel::R32(player+0xDD4);
    if (!Readable(db,0x148) || !Readable(kernel::R32(0x82966CA8),4) || !Readable(inventory,0x3C)) return false;
    const uint32_t weapons=kernel::R16(db+0x144), count=kernel::R16(db+0x146);
    return weapons && count && Readable(kernel::R32(inventory+0x2C),weapons*4) &&
           Readable(kernel::R32(inventory+0x38),count*4);
}

inline bool ModsReady(uint32_t player) {
    using kernel::R32;
    if (!AmmoReady(player) || R32(player+0xDD0)!=player) return false;
    const uint32_t inventory=R32(player+0xDD4), table=R32(inventory+0x2C);
    if (R32(inventory+0x24)!=player) return false;
    const uint32_t count=kernel::R16(R32(0x82967140)+0x144);
    for (uint32_t i=0;i<count;++i) {
        const uint32_t weapon=R32(table+4*i);
        if (weapon && (!Readable(weapon,0xCD) || R32(weapon)!=0x82013D9C)) return false;
    }
    return true;
}

inline bool WeaponsReady(uint32_t player) {
    using kernel::R32;
    if (!ModsReady(player) || !Readable(player,0xDE4)) return false;
    const uint32_t db=R32(0x82967140);
    if (!Readable(db,0x190)) return false;
    // The game resizes the existing slots to its PlayerWeapons list before granting.
    const uint32_t first=R32(db+0x188), last=R32(db+0x18C);
    const uint32_t slots=R32(player+0xDDC), bytes=4u*kernel::R16(player+0xDC8);
    return last>first && !((last-first)&3) && last-first<=4u*kernel::R16(db+0x144) &&
           Readable(first,last-first) && Readable(slots,bytes) && R32(player+0xDE0)==slots+bytes;
}

inline bool GearReady(uint32_t player) {
    using kernel::R32;
    if (!Readable(player,0xDF4) || R32(player+0xDD0)!=player || !Readable(0x82967140,4) ||
        !Readable(0x82966CA8,4) || !Readable(R32(0x82966CA8),4)) return false;
    const uint32_t db=R32(0x82967140), gear=R32(player+0xDEC);
    if (!Readable(db,0x149)) return false;
    const uint32_t count=kernel::R8(db+0x148);
    return Readable(gear,count) && R32(player+0xDF0)==gear+count;
}

struct ModGrant {
    static inline thread_local uint32_t active=0;
    uint32_t previous=active;
    explicit ModGrant(uint32_t player) { active=player; }
    ~ModGrant() { active=previous; }
};
}

void CampaignGrantMod(PPCContext& ctx,uint8_t*) {
    using namespace condemned2::campaign;
    using kernel::R32;
    const uint32_t player=ModGrant::active;
    if (!player || Player()!=player || !Readable(0x829644F8,4) || R32(0x829644F8)!=R32(0x82940E00) ||
        !Readable(player,0xDD8)) return;
    const uint32_t inventory=uint32_t(ctx.r[3]), index=uint32_t(ctx.r[23]), mod=uint32_t(ctx.r[5]);
    if (inventory!=R32(player+0xDD4) || !Readable(inventory,0x30) || R32(inventory+0x24)!=player ||
        !Readable(mod,4) || !Readable(0x82967140,4)) return;
    const uint32_t db=R32(0x82967140), table=R32(inventory+0x2C);
    if (!Readable(db,0x146) || index>=kernel::R16(db+0x144) || !Readable(table,(index+1)*4)) return;
    const uint32_t weapon=R32(table+index*4);
    if (!Readable(weapon,0x6C) || R32(weapon)!=0x82013D9C || !ctx.r[4] || R32(weapon+0x50)!=uint32_t(ctx.r[4])) return;
    // 825105E4 passes null to 8253E858. Restore its first-free-slot behavior
    // using the compatible record resolved by the native loop, once per weapon.
    uint32_t free=0;
    for (uint32_t slot=weapon+0x5C;slot<weapon+0x6C;slot+=4) {
        const uint32_t value=R32(slot);
        if (value==mod) return;
        if (!value && !free) free=slot;
    }
    if (free) kernel::W32(free,mod);
}
