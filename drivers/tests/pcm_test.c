#include "../screamer/pcm.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static const unsigned full[2] = {65536, 65536};
static double error(unsigned rate, unsigned channels, unsigned bits, double limit) {
    PCM p;
    assert(pcm_format(&p, rate, channels, bits));
    unsigned n = rate / 2, out = 44100 / 2 - 100, used = 0, b = pcm_frame_bytes(&p);
    unsigned char *s = malloc(n * b);
    for (unsigned i = 0; i < n; i++)
        for (unsigned c = 0; c < channels; c++) {
            double v = 0.9 * sin(2 * M_PI * (c ? 300 : 200) * i / rate);
            unsigned char *q = s + i * b + c * bits / 8;
            if (bits == 8)
                *q = (unsigned char)lrint(128 + 128 * v);
            else {
                int w = (int)lrint(32767 * v);
                q[0] = (unsigned char)w;
                q[1] = (unsigned char)(w >> 8);
            }
        }
    unsigned needs = pcm_needs(&p, out);
    double worst = 0;
    for (unsigned i = 0; i < out; i++) {
        p.phase += p.step;
        for (; p.phase >> 16; p.phase -= 65536, used++)
            pcm_feed(&p, s + used * b);
        unsigned f = pcm_output(&p, full);
        double t = (double)(i + 1) * p.step / 65536 - 2; /* from the first source frame; two frames of delay */
        if (t < 1)
            continue;
        for (unsigned c = 0; c < 2; c++) {
            double want = 0.9 * sin(2 * M_PI * (c && channels == 2 ? 300 : 200) * t / rate);
            double got = (short)(c ? f : f >> 16) / 32767.0;
            if (fabs(want - got) > worst)
                worst = fabs(want - got);
        }
    }
    assert(needs == used);
    printf("%5u Hz %u channel(s) %2u bits: worst error %.4f\n", rate, channels, bits, worst);
    assert(worst < limit);
    free(s);
    return worst;
}
int main(void) {
    PCM p;
    assert(!pcm_format(&p, 96000, 2, 16) && !pcm_format(&p, 44100, 3, 16) && !pcm_format(&p, 44100, 2, 24));
    error(44100, 2, 16, 0.0001);
    error(22050, 2, 16, 0.002);
    error(11025, 1, 8, 0.005);
    error(8000, 1, 16, 0.01);
    error(48000, 2, 16, 0.002);
    error(22050, 1, 8, 0.005);
    /* Extremes: full scale steps must not overflow; half and zero volume. */
    unsigned char hi[4] = {0xff, 0x7f, 0xff, 0x7f}, lo[4] = {0, 0x80, 0, 0x80};
    unsigned half[2] = {32768, 0};
    assert(pcm_format(&p, 44100, 2, 16));
    pcm_feed(&p, lo);
    pcm_feed(&p, hi);
    for (p.phase = 0; p.phase < 65536; p.phase += 255) {
        int v = (short)(pcm_output(&p, full) >> 16), want = (int)(-32768 + 65535.0 * p.phase / 65536);
        assert(abs(v - want) <= 3);
    }
    p.phase = 0;
    assert(pcm_output(&p, full) == 0x80008000 && pcm_output(&p, half) == 0xc0000000);
    puts("PASS pcm");
}
