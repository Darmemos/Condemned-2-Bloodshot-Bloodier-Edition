#pragma once
#include "gpu/shaders.h"
#include <cstdint>
#include <iterator>
#include <string_view>

namespace condemned2 {
inline constexpr uint8_t kFlashlightCutout = 2;

// TU 0x201 solid effects whose native depth shader tests diffuse alpha.
// The bump variants bind the bump map at s0 and the diffuse map at s1.
inline constexpr int8_t FlashlightCutoutFetch(std::string_view effect) {
    if (effect == R"(shaders\solid\specular_alphatest.fxo)" ||
        effect == R"(shaders\solid\specular_alphatest_ramp.fxo)" ||
        effect == R"(shaders\solid\specular_env_alphatest.fxo)") return 0;
    if (effect == R"(shaders\solid\specular_alphatest_bump.fxo)" ||
        effect == R"(shaders\solid\specular_alphatest_bump_ramp.fxo)") return 1;
    return -1;
}

inline void ApplyFlashlightCutout(int8_t fetch, const gpu::ShaderInfo& info, gpu::ShaderOptions& options) {
    if (fetch < 0 || fetch > 1 || info.writes_depth) return;
    // Texture bindings are ordered by first use, independently of guest slot numbers.
    for (size_t i = 0; i < info.textures.size() && i < std::size(options.tex_flags); ++i)
        if (info.textures[i].fetch == fetch) options.tex_flags[i] |= kFlashlightCutout;
}
}
