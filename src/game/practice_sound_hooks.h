#pragma once
#include "xdk/hle.h"

bool ReuseCampaignSoundBank(PPCContext& ctx, uint8_t* base);
void ResolvePracticeSound2D(PPCContext& ctx, uint8_t* base);
void ResolvePracticeSound3D(PPCContext& ctx, uint8_t* base);
