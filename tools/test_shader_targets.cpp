#include "shader_prep_assets.h"
#include "gpu/compiler.h"
#include "gpu/spot_shadow.h"
#include "core/log.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <future>
#include <thread>

namespace app { std::filesystem::path ExeDir() { return std::filesystem::current_path()/"out/tests/shader-targets"; } }
namespace logx { void Write(Level, const char* text, ...) {
    va_list args; va_start(args,text); std::vfprintf(stderr,text,args); va_end(args); std::fputc('\n',stderr);
} }
static void Check(bool ok, const char* why) {
    if(!ok) { std::fprintf(stderr,"FAIL: %s\n",why); std::exit(1); }
}
static void CheckBuildWorkers() {
    using namespace std::chrono_literals;
    const int workers = std::clamp(int(std::thread::hardware_concurrency()) - 3, 1, 4);
    std::promise<void> busy, unblock, pipeline, release_one, ordered;
    auto single = release_one.get_future();
    auto gate = unblock.get_future().share();
    std::atomic<int> entered = 0, finished = 0;
    for (int i = 0; i < workers; ++i) {
        gpu::Post([&, i] {
            if (++entered == workers) busy.set_value();
            if (i == 0) single.wait();
            else gate.wait();
            ++finished;
        });
    }
    Check(busy.get_future().wait_for(5s) == std::future_status::ready, "shader workers started");
    gpu::PostPipeline([&] { pipeline.set_value(); });
    Check(pipeline.get_future().wait_for(5s) == std::future_status::ready, "pipeline runs while shaders are busy");
    // Release one worker to make dispatch order observable without racing other workers.
    gpu::ShaderDemand demand[3]{};
    std::vector<int> order;
    for (int i = 0; i < 3; ++i) {
        gpu::PostShader([&, i] {
            order.push_back(i);
            if (order.size() == 3) ordered.set_value();
        }, demand[i]);
    }
    gpu::RequestShader(demand[1]);
    release_one.set_value();
    Check(ordered.get_future().wait_for(5s) == std::future_status::ready, "pending shaders finished");
    Check(order == std::vector<int>{1, 2, 0}, "new draw reprioritizes queued variant");
    unblock.set_value();
    for (int i = 0; i < 64; ++i) gpu::PostPipeline([&] { ++finished; });
    gpu::WaitForBuilds();
    Check(finished == workers + 64, "every outstanding build completed before renderer teardown");
}

int main() {
    CheckBuildWorkers();
    using gpu::ShaderTarget;
    const std::string hlsl="float4 main(float4 p:SV_Position):SV_Target{return float4(p.xy,0,1);}";
    std::vector<uint8_t> bytes, cached;
    for(auto target:{ShaderTarget::Dxil,ShaderTarget::Dxbc,ShaderTarget::Spirv}) {
        const auto profile=target==ShaderTarget::Dxbc?L"ps_5_0":L"ps_6_0";
        Check(gpu::CompileHlsl(hlsl,profile,bytes,target),"compile requested target");
        uint32_t magic=0; Check(bytes.size()>4,"shader binary present"); std::memcpy(&magic,bytes.data(),4);
        Check(magic==(target==ShaderTarget::Spirv?0x07230203u:0x43425844u),"binary format matches target");
        Check(gpu::FindHlsl(hlsl,profile,cached,target)&&cached==bytes,"target cache round trip");
        Check(!gpu::CompileHlsl("invalid shader",profile,bytes,target)&&bytes.empty(),"failure clears stale bytecode");
        size_t entries=0; std::string error;
        Check(gpu::FlushShaderCache(entries,error,target)&&entries>0,"target cache persisted and verified");
    }
    bytes={1}; Check(!gpu::FindHlsl(hlsl,L"ps_6_0",bytes,ShaderTarget(255))&&bytes.empty(),"invalid target refused");
    auto shaders=c2shader::Parse(c2shader::ReadFile("evidence/xdk-shader-verified/yeti.shaderlib"));
    Check(!shaders.empty(),"real game shader library loaded");
    size_t count=0;
    bool checked_caster=false, checked_receiver=false;
    for(const auto& shader:shaders) {
        const bool vertex=shader.stage==gpu::ShaderStage::Vertex;
        for(auto target:{ShaderTarget::Dxil,ShaderTarget::Dxbc,ShaderTarget::Spirv}) {
            gpu::ShaderInfo info; gpu::ShaderOptions options;
            options.vpos_reg=shader.vpos;
            options.alpha_test=shader.stage==gpu::ShaderStage::Pixel;
            auto source=gpu::TranslateShader(shader.stage,shader.code.data(),shader.code.size(),options,info,target);
            auto profile=target==ShaderTarget::Dxbc?(vertex?L"vs_5_0":L"ps_5_0"):(vertex?L"vs_6_0":L"ps_6_0");
            if(!gpu::CompileHlsl(source,profile,bytes,target)) {
                std::fprintf(stderr,"shader %zu target %u failed\n",count,unsigned(target)); return 1;
            }
            Check(source.find("SpotProject(")==std::string::npos,"native shaders do not depend on a map");
            if(vertex ? checked_caster : checked_receiver) continue;
            for(unsigned phase=vertex?1:2;phase<=2;++phase) {
                options.spot_shadow=uint8_t(phase);
                auto mapped=gpu::TranslateShader(shader.stage,shader.code.data(),shader.code.size(),options,info,target);
                const char* params=target==ShaderTarget::Spirv?"register(b0, space3)":target==ShaderTarget::Dxbc?"register(b5)":"register(b4)";
                Check(mapped.find(std::string("SpotShadowParams : ")+params)!=std::string::npos,"flashlight constants match backend");
                Check((mapped.find("TEXCOORD16")!=std::string::npos)==(phase==2),"only receivers use a light interpolator");
                if(!vertex) {
                    const char* depth=target==ShaderTarget::Spirv?"register(t1, space3)":target==ShaderTarget::Dxbc?"register(t32)":"register(t0, space2)";
                    Check(mapped.find(std::string("spotShadowDepth : ")+depth)!=std::string::npos,"flashlight depth matches backend");
                    Check(mapped.find("static const int spotSize = "+std::to_string(gpu::kSpotShadowSize)+";")!=std::string::npos,
                          "flashlight filter uses the allocated shadow map size");
                    Check(mapped.find("oC[0].rgb *= SpotVisibility(i.shadow)")!=std::string::npos,"keep receiver alpha intact");
                }
                Check(gpu::CompileHlsl(mapped,profile,bytes,target),"compile flashlight variant");
            }
        }
        (vertex?checked_caster:checked_receiver)=true;
        ++count;
        if(count%100==0) { std::printf("Compiled %zu game shaders for all targets\n",count); std::fflush(stdout); }
    }
    Check(checked_caster&&checked_receiver,"checked both flashlight stages");
    std::printf("PASS: %zu game shaders and flashlight variants compiled for DXIL, DXBC and SPIR-V with cache isolation and recovery\n",count);
}
