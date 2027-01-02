#pragma once
#include <algorithm>
#include <cstdint>

// Stereo waveform similarity overlap-add. One shared alignment for both
// channels. Input and output have the same sample rate. The absolute cursor
// advances independently of local alignment so pitch matching cannot drift.
struct Tempo {
    using Sample = std::int16_t;
    static constexpr unsigned mask = 4095, max_hop = 576;
    Sample input[mask+1][2], tail[max_hop][2], output[2*max_hop];
    unsigned rate = 0;
    std::uint64_t count = 0;
    double cursor = 0;
    bool primed = false;
    void reset() { rate = 0; count = 0; cursor = 0; primed = false; }

    int align(unsigned center, int hop) const {
        const int radius = hop/2;
        int best = 0;
        std::uint64_t error = ~std::uint64_t{0};
        auto compare = [&](int shift) {
            std::uint64_t sum = 0;
            for (int i=0; i<hop; i+=8) {
                const Sample *p = input[(center+shift+i)&mask];
                const int l = int(p[0])-tail[i][0], r = int(p[1])-tail[i][1];
                sum += std::int64_t(l)*l + std::int64_t(r)*r;
                if (sum >= error) return;
            }
            error = sum;
            best = shift;
        };
        compare(0);
        if (!error) return 0;
        for (int i=4; i<=radius; i+=4) { compare(-i); compare(i); }
        const int coarse = best;
        for (int i=std::max(-radius,coarse-3); i<=std::min(radius,coarse+3); ++i) compare(i);
        return best;
    }

    template<class Emit> void feed(const Sample *p, unsigned frames, unsigned hz, float speed, Emit emit) {
        if (rate != hz) { reset(); rate = hz; }
        const int hop = hz == 32000 ? 384 : 576;
        const unsigned look = 2*hop + hop/2;
        const double advance = hop * std::clamp(speed, .5f, 5.5f);
        while (frames--) {
            auto &dst = input[count&mask];
            dst[0]=*p++; dst[1]=*p++;
            ++count;
            if (count < std::uint64_t(cursor)+look) continue;
            unsigned start = unsigned(std::uint64_t(cursor)&mask);
            if (primed) start += align(start,hop);
            for (int i=0; i<hop; ++i) {
                const auto &a=input[(start+i)&mask], &b=input[(start+hop+i)&mask];
                for (int c=0;c<2;++c) {
                    output[2*i+c] = primed ? (tail[i][c]*(hop-i)+a[c]*i)/hop : a[c];
                    tail[i][c] = b[c];
                }
            }
            primed=true;
            cursor+=advance;
            emit(output, unsigned(hop), hz);
        }
    }
};
