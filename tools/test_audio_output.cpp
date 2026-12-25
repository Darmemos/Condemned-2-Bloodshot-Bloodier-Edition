#include <cmath>
#include <limits>
#include <cstdio>
#include <cstdlib>
#include "../sdk/runtime/audio/xaudio2.cpp"
namespace logx { void Write(Level, const char*, ...) {} }
namespace {
unsigned checks = 0;
void Check(bool ok, const char* label) {
    ++checks;
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", label); std::exit(1); }
}
bool Near(float a, float b) { return std::abs(a - b) < 0.00001f; }
}
int main() {
    using namespace audio;
    Check(kOutputAuto==0 && kOutputStereo==1 && kOutputSurround==2 && kOutputMono==3 && kOutputSurround71==4,
          "persisted output IDs remain compatible");
    constexpr DWORD stereo = SPEAKER_FRONT_LEFT | SPEAKER_FRONT_RIGHT;
    constexpr DWORD back51 = kFront | kBack, side51 = kFront | kSide, surround71 = kFront | kBack | kSide;
    struct Case { uint32_t mode; DWORD mask; uint32_t channels, active; bool expanded, fallback; };
    for (auto c : {
        Case{kOutputAuto,stereo,2,kOutputStereo,false,false},
        Case{kOutputAuto,back51,6,kOutputSurround,false,false},
        Case{kOutputAuto,side51,6,kOutputSurround,false,false},
        Case{kOutputAuto,surround71,8,kOutputSurround71,true,false},
        Case{kOutputSurround71,surround71,8,kOutputSurround71,true,false},
        Case{kOutputSurround71,back51,6,kOutputSurround,false,true},
        Case{kOutputSurround71,side51,6,kOutputSurround,false,true},
        Case{kOutputSurround71,stereo,2,kOutputStereo,false,true},
        Case{kOutputSurround,stereo,2,kOutputStereo,false,true},
        Case{kOutputSurround,surround71,8,kOutputSurround,false,false},
        Case{kOutputStereo,surround71,8,kOutputStereo,false,false},
        Case{kOutputMono,surround71,8,kOutputMono,false,false},
        Case{kOutputAuto,SPEAKER_FRONT_CENTER,1,kOutputMono,false,false},
        Case{kOutputSurround71,SPEAKER_FRONT_CENTER,1,kOutputMono,false,true},
        Case{kOutputAuto,0,8,kOutputStereo,false,false},
        Case{kOutputAuto,0xFF,8,kOutputSurround,false,false},
        Case{kOutputSurround71,0xFF,8,kOutputSurround,false,true},
        Case{kOutputSurround71,surround71,2,kOutputStereo,false,true},
    }) {
        auto plan=OutputRouting(c.mode,c.mask,c.channels);
        Check(plan.active==c.active && plan.expanded==c.expanded && plan.fallback==c.fallback,"mode and endpoint fallback selection");
        Check(plan.matrix.size()==c.channels*kChannels,"matrix dimensions match real source and destination counts");
        Check(std::all_of(plan.matrix.begin(),plan.matrix.end(),[](float v){return std::isfinite(v)&&v>=0&&v<=1;}),"routing coefficients finite and bounded");
    }
    // Recreate the measured combat overloads and a sum that only clips after folding to stereo.
    const auto discrete = OutputRouting(kOutputSurround, surround71, 8).matrix;
    const auto fold = OutputRouting(kOutputStereo, stereo, 2).matrix;
    OutputLimiter limiter;
    Slot block{};
    for (unsigned i = 0; i < kMaxFrames; ++i) block[i * kChannels] = 0.25f;
    auto original = block;
    limiter.Process(block.data(), kMaxFrames, discrete);
    Check(block == original, "normal audio remains bit exact");
    block[200 * kChannels + 1] = -2.142859f;
    block[200 * kChannels + 3] = 0.5f;
    limiter.Process(block.data(), 256, discrete);
    Check(block[151 * kChannels] == 0.25f && block[199 * kChannels] < 0.13f, "smooth attack before impact");
    Check(Near(block[200 * kChannels + 1], -0.9999f), "front right peak stays below full scale");
    Check(Near(block[200 * kChannels + 3], 2 * block[200 * kChannels]), "same gain across speakers and sub");
    const float end = block[255 * kChannels];
    Check(end > block[200 * kChannels] && end < 0.25f, "gradual release");
    Check(block[256 * kChannels] == 0.25f, "no write beyond submission");
    block = original;
    limiter.Process(block.data(), kMaxFrames, discrete);
    Check(block[0] > end && block[0] - end < 0.0001f, "release continues across blocks");
    for (unsigned i = 0; i < 4; ++i) {
        block = original;
        limiter.Process(block.data(), kMaxFrames, discrete);
    }
    Check(block == original, "normal gain fully restored");
    float impact[] = {0.9f, 0.1f, 0.6f, 0, 0.6f, 0.1f};
    limiter.Process(impact, 1, discrete);
    Check(impact[0] == 0.9f, "no attenuation for inactive stereo fold");
    limiter.Process(impact, 1, fold);
    Check(Near(impact[0] + 0.7071f * (impact[2] + impact[4]), 0.9999f), "actual downmix peak limited");
    float quiet[] = {0.8f, -0.8f, 0, 2.0f, -0.8f, 0.8f};
    OutputLimiter{}.Process(quiet, 1, fold);
    Check(quiet[0] == 0.8f, "cancellation and an unrouted LFE do not duck stereo");
    float bad[] = {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), 0.2f, 0, 0, 0};
    OutputLimiter{}.Process(bad, 1, discrete);
    Check(bad[0] == 0 && bad[1] == 0 && bad[2] == 0.2f, "invalid samples isolated");
    for (uint32_t mode : {kOutputMono, kOutputStereo, kOutputSurround, kOutputSurround71}) {
        const auto matrix = OutputRouting(mode, surround71, 8).matrix;
        OutputLimiter test;
        for (unsigned n = 0; n < 3; ++n) {
            for (size_t i = 0; i < block.size(); ++i)
                block[i] = float(int((i * 131 + n) % 451) - 225) * 0.01f;
            test.Process(block.data(), kMaxFrames, matrix);
            float peak = 0;
            for (unsigned i = 0; i < kMaxFrames; ++i) {
                for (size_t row = 0; row < matrix.size(); row += kChannels) {
                    float sum = 0;
                    for (unsigned c = 0; c < kChannels; ++c) sum += block[i * kChannels + c] * matrix[row + c];
                    peak = std::max(peak, std::abs(sum));
                }
            }
            Check(peak <= 1.0f && peak > 0.9f, "repeated multichannel overloads bounded without muting");
        }
    }
    auto expanded=OutputRouting(kOutputSurround71,surround71,8);
    for (unsigned source=0; source<6; ++source) {
        float energy=0;
        for (unsigned output=0; output<8; ++output) {
            float expected=source<4 && source==output ? 1.f :
                source==4 && (output==4 || output==6) ? kSurroundSplit :
                source==5 && (output==5 || output==7) ? kSurroundSplit : 0.f;
            float actual=expanded.matrix[output*6+source];
            Check(Near(actual,expected),"7.1 channel impulse stays on correct speaker side");
            energy+=actual*actual;
        }
        Check(Near(energy,1),"7.1 expansion preserves each source channel power");
    }
    for (DWORD mask : {back51,side51}) {
        auto plan=OutputRouting(kOutputSurround,mask,6);
        for (unsigned out=0;out<6;++out) for(unsigned source=0;source<6;++source)
            Check(plan.matrix[out*6+source]==float(out==source),"5.1 back and side endpoints retain all six discrete source channels");
    }
    auto plain51=OutputRouting(kOutputSurround,surround71,8);
    Check(plain51.matrix[4*6+4]==1 && plain51.matrix[5*6+5]==1 && plain51.matrix[6*6+4]==0 && plain51.matrix[7*6+5]==0,
          "explicit 5.1 does not silently enable surround expansion");
    auto folded=OutputRouting(kOutputStereo,stereo,2);
    const float expected_stereo[]{1,0,.7071f,0,.7071f,0, 0,1,.7071f,0,0,.7071f};
    for (unsigned i=0;i<12;++i) Check(Near(folded.matrix[i],expected_stereo[i]),"stereo downmix preserves front, folds center/surround, omits sub");
    auto mono=OutputRouting(kOutputMono,SPEAKER_FRONT_CENTER,1);
    Check(Near(mono.matrix[0],.5f)&&Near(mono.matrix[1],.5f)&&Near(mono.matrix[2],.7071f)&&
          mono.matrix[3]==0&&Near(mono.matrix[4],.35355f)&&Near(mono.matrix[5],.35355f),"mono is average of stereo fold");
    auto unusual=OutputRouting(kOutputStereo,SPEAKER_FRONT_CENTER|SPEAKER_LOW_FREQUENCY,2);
    Check(unusual.matrix[0]>.0f && std::all_of(unusual.matrix.begin()+6,unusual.matrix.end(),[](float v){return v==0;}),
          "frontless endpoint never sends audible fold into LFE");
    Check(OutputRouting(kOutputSurround71,0,0).matrix.empty() && OutputRouting(kOutputSurround71,0,65).matrix.empty(),
          "invalid endpoint channel counts rejected");
    SetOutputMode(kOutputSurround71);
    auto state=GetOutputStatus(); Check(state.requested_mode==kOutputSurround71 && state.pending && !state.ready,"requested mode exposed before output exists");
    SetOutputMode(999); Check(GetOutputStatus().requested_mode==kOutputAuto,"invalid requested mode becomes Auto");
    uint32_t target = 99;
    Check(QueuedBuffers(&target) == 0 && target == 0, "no device selects clock-paced mixing");
    QueueDepth depth;
    depth.Observe(0, 0);
    Check(depth.target == 3, "opening an empty voice is not a starvation");
    depth.fed = true;
    depth.Observe(0, 10);
    Check(depth.target == 4, "an empty, previously fed voice gains one buffer");
    for (unsigned i = 0; i < 10; ++i) depth.Observe(0, 20 + i);
    Check(depth.target == 10, "repeated starvations stop at ten buffers");
    depth.Observe(1, 30);
    depth.Observe(10, 100);
    depth.Observe(7, 120099);
    Check(depth.target == 10, "settling starts on refill and takes two full minutes");
    depth.Observe(8, 120100);
    Check(depth.target == 4, "deepest drain plus one spare remains queued");
    depth.Observe(4, 120101);
    depth.Observe(1, 120102);
    depth.Observe(3, 240101);
    Check(depth.target == 4, "keep the spare when it is the last buffer");
    depth.Observe(4, 240102);
    depth.Observe(4, 360102);
    Check(depth.target == 3, "unused buffers retire down to the original floor");
    depth.Observe(0, 360103);
    depth.Observe(4, 360104);
    depth.Observe(0, 480103);
    depth.Observe(5, 480104);
    Check(depth.target == 5, "starvation just before settling restarts the interval");
    Device detached;
    Check(detached.depth.target == 3 && !detached.depth.fed, "each new device starts with a fresh queue");
#ifdef _WIN32
    detached.OnCriticalError(E_FAIL);
    Check(detached.critical.load()==E_FAIL,"engine callback records failure without device or lock work");
#else
    detached.OnCriticalError(&detached, 0x80004005u);
    Check(detached.critical.load()==int32_t(0x80004005u),"engine callback records failure without device or lock work");
#endif
    std::printf("PASS: %u audio output checks, including adaptive queue recovery and routing, no device opened\n",checks);
}
