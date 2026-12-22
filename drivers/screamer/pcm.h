/* PCM of any rate, 8 or 16 bits, mono or stereo, to 44100 Hz 16-bit stereo frames. Integer only: it runs in a DPC.
 * No kernel interface here, so tests/pcm_test.c can run it on the host. */
#ifndef PCM_H
#define PCM_H

typedef struct {
    unsigned rate, channels, bits;
    unsigned step, phase; /* 16.16 source frames for each output frame */
    int previous[2], current[2];
} PCM;

static inline int pcm_format(PCM *p, unsigned rate, unsigned channels, unsigned bits) {
    if (rate < 4000 || rate > 48000 || channels < 1 || channels > 2 || (bits != 8 && bits != 16))
        return 0;
    p->rate = rate;
    p->channels = channels;
    p->bits = bits;
    p->step = (rate << 16) / 44100;
    p->phase = 0;
    p->previous[0] = p->previous[1] = p->current[0] = p->current[1] = 0;
    return 1;
}
static inline unsigned pcm_frame_bytes(const PCM *p) {
    return p->channels * p->bits / 8;
}
/* Source frames that `output` more frames take. */
static inline unsigned pcm_needs(const PCM *p, unsigned output) {
    return (p->phase + output * p->step) >> 16;
}
static inline int pcm_sample(const PCM *p, const unsigned char *s) {
    return p->bits == 8 ? (s[0] - 128) * 256 : (short)(s[0] | s[1] << 8);
}
/* The next source frame, or silence (NULL). */
static inline void pcm_feed(PCM *p, const unsigned char *s) {
    p->previous[0] = p->current[0];
    p->previous[1] = p->current[1];
    p->current[0] = s ? pcm_sample(p, s) : 0;
    p->current[1] = !s ? 0 : p->channels == 1 ? p->current[0] : pcm_sample(p, s + p->bits / 8);
}
/* gain: 0 to 65536. The result is left << 16 | right, as the sound chip wants it in big-endian memory. */
static inline unsigned pcm_output(const PCM *p, const unsigned gain[2]) {
    int out[2];
    for (int k = 0; k < 2; k++) { /* 15-bit fraction: the product of a 17-bit difference fits in 32 bits */
        int v = p->previous[k] + ((p->current[k] - p->previous[k]) * (int)(p->phase >> 1) >> 15);
        out[k] = gain[k] == 65536 ? v : v * (int)(gain[k] >> 1) >> 15;
    }
    return (unsigned)out[0] << 16 | (out[1] & 0xffff);
}
#endif
