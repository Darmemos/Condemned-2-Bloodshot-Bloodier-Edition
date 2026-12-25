// Private fixture: execute the title's blur on a sub-texel highlight at higher render scales.
#define main HdrPipelineMain
#define C2_RASTER_HEIGHT 256
#include "test_hdr_pipeline.cpp"
#undef main

// A diagonal light with linked alpha exposes the first pass's nonlinear
// weighting. The game uses point sampling for both passes.
static void CheckDiagonalLight() {
    Afterimage hooks(nullptr);
    auto blur=[](size_t address) {
        auto code=Microcode(address);
        gpu::ShaderInfo info;
        return gpu::TranslateShader(gpu::ShaderStage::Pixel,code.data(),code.size(),{},info);
    };
    gpu::g_shader_hooks=nullptr;
    Raster nativeVertical(blur(0x19798),D3D12_FILTER_MIN_MAG_MIP_POINT);
    gpu::g_shader_hooks=&hooks;
    Raster horizontal(blur(0x1541C),D3D12_FILTER_MIN_MAG_MIP_POINT);
    Raster vertical(blur(0x19798),D3D12_FILTER_MIN_MAG_MIP_POINT);
    auto h=Constants(918),v=Constants(921);
    for(float scale:{1.f,1.25f,1.5f,2.f,2.5f,3.f,4.f,6.f}) {
        h[219]=v[219]={W/scale,H/scale,0,0};
        auto data=Inputs();
        const float center=std::floor(W/(2*scale))+.5f;
        for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W;++x) {
            float d=((y+.5f)/scale-center)+((x+.5f)/scale-center)/3.f;
            float g=std::exp(-.5f*d*d/.09f);
            data[0][y*W+x]={g,.7f*g,.35f*g,g};
        }
        data[0]=horizontal.Draw(data,h);
        for(auto& pixel:data[0])for(float& value:pixel)
            value=std::round(std::clamp(value,0.f,1.f)*255.f)/255.f;
        auto reference=v;
        reference[219][0]=W; // Same vertical reconstruction without horizontal filtering.
        auto before=vertical.Draw(data,reference),after=vertical.Draw(data,v);
        if(scale==1)Check(after==nativeVertical.Draw(data,v),"native point-sampled bloom unchanged");
        for(unsigned k=0;k<3;++k) {
            double a=0,b=0;
            for(unsigned i=0;i<N;++i){a+=before[i][k];b+=after[i][k];}
            Check(a>0 && std::abs(a-b)<a*1e-5,"summed bloom light preserved per channel");
        }
        auto variation=[](const auto& pixels) {
            double least=1e9,most=0,sum=0;
            for(unsigned x=48;x<W-48;++x) {
                double column=0;
                for(unsigned y=0;y<H;++y)column+=pixels[y*W+x][0];
                least=std::min(least,column);most=std::max(most,column);sum+=column;
            }
            return (most-least)*(W-96)/sum;
        };
        const double previous=variation(before),current=variation(after);
        printf("diagonal scale %.2f column variation %.5f -> %.5f\n",scale,previous,current);
        if(scale>1)Check(current<previous,"scaled diagonal bloom has less column variation");
        if(scale==1.5f || scale==3 || scale==4 || scale==6) {
            Check(previous>.1,"fixture exposes repeated bright columns");
            Check(current<(scale==1.5f ? .04 : .01),"diagonal bloom suppresses brightness steps");
        }
    }
    gpu::g_shader_hooks=nullptr;
}

int main() {
  CheckDiagonalLight();
  for(bool vertical:{false,true}) {
    auto code=Microcode(vertical?0x19798:0x1541C); gpu::ShaderInfo info;
    gpu::g_shader_hooks=nullptr;
    Raster native(gpu::TranslateShader(gpu::ShaderStage::Pixel,code.data(),code.size(),{},info));
    Afterimage hooks(nullptr); gpu::g_shader_hooks=&hooks;
    Raster patched(gpu::TranslateShader(gpu::ShaderStage::Pixel,code.data(),code.size(),{},info));
    std::string invalid="float4 ft = t0.Sample(s0, uv);";
    Check(!hooks.TransformPixelSource(code.data(),code.size(),invalid),"changed blur layout is refused");
    for(float scale:{1.f,1.25f,2.f,3.f,4.f}) {
        auto c=Constants(vertical?921:918); c[219]={W/scale,H/scale,0,0};
        auto data=Inputs();
        const float center=std::floor(W/(2*scale))+.5f;
        for(unsigned y=0;y<H;++y) for(unsigned x=0;x<W;++x) {
            float distance=(((vertical?y:x)+.5f)/scale-center)/.3f;
            float v=std::exp(-.5f*distance*distance);
            data[0][y*W+x]={v,v,v,0};
        }
        auto before=native.Draw(data,c),after=patched.Draw(data,c);
        auto reversals=[&](const auto& pixels) {
            float total=0;
            for(unsigned x=unsigned(center*scale)+2;x+1<W && x<(center+6)*scale;++x)
                total+=std::max(0.f,pixels[vertical?(x+1)*W:x+1][0]-pixels[vertical?x*W:x][0]);
            return total;
        };
        printf("%s scale %.2f outward brightness reversals: native %.8f patched %.8f\n",vertical?"vertical":"horizontal",scale,reversals(before),reversals(after));
        if(scale==1) Check(before==after,"native resolution remains bit-identical");
        Check(reversals(after)<.000001f,"scaled bloom has no outward brightness stripes");
        for(bool hdr:{false,true}) {
            data=Inputs({.8f,.4f,.2f,.37f});
            auto uniform=patched.Draw(data,c,hdr);
            if(!hdr) {
                auto reference=native.Draw(data,c);
                for(unsigned channel=0;channel<4;++channel)
                    Near(uniform[W*(H/2)+W/2][channel],reference[W*(H/2)+W/2][channel],.000001f,"SDR uniform brightness and alpha unchanged");
            }
            for(const auto& pixel:uniform) for(unsigned channel=0;channel<4;++channel)
                Near(pixel[channel],uniform[W*(H/2)+W/2][channel],.000001f,"uniform light remains uniform including edges");
        }
    }
  }
}
