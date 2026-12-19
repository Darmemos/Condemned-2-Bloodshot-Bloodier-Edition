#pragma once
#include "xdk/hle.h"
#include <cstdint>

namespace condemned2::campaign {
inline bool Readable(uint32_t at,uint32_t size) {
    if(!kernel::g_base||!at||!size||at>UINT32_MAX-size)return false;
    for(uint64_t p=at;p<uint64_t(at)+size;p=(p&~uint64_t(4095))+4096)
        if(!mem::IsCommitted(uint32_t(p)))return false;
    return true;
}

inline uint32_t Player() {
    using kernel::R8;
    using kernel::R32;
    if(!Readable(0x82936328,4)||R32(0x82936328)!=2||!Readable(0x829363E4,1)||R8(0x829363E4))return 0;
    const auto owner=[](uint32_t address,uint32_t size) {
        const uint32_t p=Readable(address,4)?R32(address):0;
        return !(p&3)&&Readable(p,size)?p:0u;
    };
    // The native multiplayer predicate (8232D238) also returns false on a missing or reset connection.
    const uint32_t connection=owner(0x82938A58,0x29C);
    if(!connection||R32(connection)!=0x8201A5A0||R32(connection+0x298)!=4)return 0;
    const uint32_t server=owner(0x82940E00,4),manager=owner(0x8292BB70,0x27C);
    if(!server||R32(server)!=0x82006BC0||!manager||(R32(manager+0x278)&4))return 0;

    // 823002E8 records the resolved world and indices. Fight Club also runs locally.
    char world[]="worlds\\sp\\mission_00\\m00.wld";
    const uint32_t mission=owner(0x82935230,0x1C+sizeof(world));
    if(!mission||R8(mission+0x10)||R32(mission+0x18))return 0;
    const uint32_t index=R32(mission+0x14);
    if(index>=11)return 0;
    world[18]=world[22]=char('0'+(index+1)/10);
    world[19]=world[23]=char('0'+(index+1)%10);
    for(uint32_t i=0;i<sizeof(world);++i){
        uint8_t c=R8(mission+0x1C+i);
        if(c>='A'&&c<='Z')c+='a'-'A';
        if(c!=world[i])return 0;
    }
    const uint32_t client=owner(0x829343AC,620);
    if(!client)return 0;
    uint32_t local=0;
    for(uint32_t i=604;i<620;i+=4){
        const uint32_t player=R32(client+i);
        if(!player)continue;
        if(local||(player&3)||!Readable(player,0xCE0))return 0;
        local=player;
    }
    // 824A1A10 walks the server's list of CPlayerObj pointers, 824B3A40 checks life state.
    const uint32_t begin=owner(0x8294DD10,4);
    if(!local||!begin||!Readable(0x8294DD14,4)||R32(0x8294DD14)!=begin+4)return 0;
    const uint32_t player=owner(begin,0xD4D);
    if(!player||R32(player)!=0x82030FD4||!R32(player+4)||R32(player+484)!=0x820384B4||
       R8(player+0xD4C)!=1)return 0;
    return player;
}
}
