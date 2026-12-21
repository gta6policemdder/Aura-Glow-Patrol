#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace police_air {
// LPDFR's 22050 Hz mono output to 48000 Hz interleaved stereo. The mixer
// consumes blocks of 256. Pad the last block to keep the squelch intact.
struct Feed {
    const std::vector<int16_t>& samples;
    unsigned pos = 0;
    unsigned total() const {
        return (unsigned((samples.size()*320+146)/147)+255u)/256u*256u+512u;
    }
    unsigned fill(float* ring, unsigned mask, unsigned write, unsigned read) {
        const unsigned ahead=write-read;
        if (ahead>=4608 || pos>=total()) return 0;
        const unsigned count=std::min(4608u-ahead,total()-pos);
        for(unsigned i=0; i<count; ++i,++pos) {
            const auto t=std::uint64_t(pos)*147;
            auto j=static_cast<std::size_t>(t/320);
            float v=0;
            if(j<samples.size()) {
                const float a=samples[j], b=samples[std::min(j+1,samples.size()-1)];
                v=(a+(b-a)*float(t%320)/320.f)/32768.f;
            }
            const auto q=2*((write+i)&mask);
            ring[q]=v;ring[q+1]=v;
        }
        return count;
    }
};
}
