#pragma once
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include "gpu/shader_target.h"

// DXIL/SPIR-V through DXC; DXBC through Windows FXC. Each target has its own cache.
namespace gpu {

bool CompileHlsl(const std::string& hlsl, const wchar_t* profile, std::vector<uint8_t>& dxil,
                 ShaderTarget target = ShaderTarget::Dxil);
// Cached bytecode only: false when the compiler is needed.
bool FindHlsl(const std::string& hlsl, const wchar_t* profile, std::vector<uint8_t>& dxil,
              ShaderTarget target = ShaderTarget::Dxil);
// Offline preparation: flush and verify every cached result reached disk.
bool FlushShaderCache(size_t& entries, std::string& error, ShaderTarget target = ShaderTarget::Dxil);

// runs job on a shader build thread
void Post(std::function<void()> job);
// Owned by the shader variant until its build completes. Later draws refresh its priority.
using ShaderDemand = std::atomic<uint64_t>;
void RequestShader(ShaderDemand& demand);
void PostShader(std::function<void()> job, ShaderDemand& demand);
// DX12 pipelines have a dedicated worker and can also use idle shader workers.
void PostPipeline(std::function<void()> job);
void WaitForBuilds();

// fast 64 bit hash for the caches
uint64_t Hash64(const void* data, size_t n, uint64_t seed = 0);

}  // namespace gpu
