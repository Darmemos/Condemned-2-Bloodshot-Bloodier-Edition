#pragma once
#include <cstdio>
#include <cstdint>

namespace gpu {
inline constexpr uint32_t kSpotShadowSize = 2048;
// Value snapshot queued with the draw; never retain guest scene pointers.
struct SpotShadow {
    uint64_t id = 0;
    uint32_t phase = 0; // 0 native, 1 depth replay, 2 this light's receivers
    bool exclude = false;
    int8_t cutout_fetch = -1; // guest diffuse fetch for alpha-tested casters, -1 for solid
    float projection[4]{}; // camera tangents and offsets
    float light[4]{}; // camera-space light xyz and map near plane
    float range[4]{}; // map far plane, tangent, world-space receiver bias

    bool Receives(uint64_t map_id, bool valid, uint32_t draws) const {
        return phase == 2 && !exclude && id && id == map_id && valid && draws;
    }

    void Capture(FILE* out, bool receiver, uint32_t draws) const {
        std::fprintf(out, "     spotlight id %llu phase %u excluded %d receiver %d casters %u\n",
                     static_cast<unsigned long long>(id), phase, exclude, receiver, draws);
        if (phase == 1)
            std::fprintf(out, "     spotlight_material diffuse_slot %d projection %.9g %.9g %.9g %.9g"
                              " light %.9g %.9g %.9g %.9g range %.9g %.9g %.9g %.9g\n",
                         cutout_fetch, projection[0], projection[1], projection[2], projection[3],
                         light[0], light[1], light[2], light[3], range[0], range[1], range[2], range[3]);
    }
};
inline thread_local SpotShadow current_spot_shadow{};
}
