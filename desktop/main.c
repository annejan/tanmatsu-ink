// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
// The badge's own code on a PC.
//   ink FPS out.raw [FROM TO]   the film's pictures, raw rgb565le, 400x240 (the water always starts at 0)
//   ink small FPS out.raw ...   the same at 320x192
//   ink wav out.wav             the music, 22050 Hz as on the badge
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include "../src/ink.h"
void* plat_big(size_t n) { return calloc(1, n); }
void* plat_fast(size_t n) { return calloc(1, n); }
int64_t plat_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000ll + t.tv_nsec / 1000; }
static void* other(void* f) { ((void (*)(int))f)(1); return NULL; }
void plat_both(void (*f)(int)) { pthread_t p; pthread_create(&p, NULL, other, (void*)f); f(0); pthread_join(p, NULL); }
int main(int n, char** a) {
    if (n == 3 && !strcmp(a[1], "wav")) {
        const int rate = 22050, frames = (int)((T_END + .5f) * rate); FILE* f = fopen(a[2], "wb"); if (!f) return 1;
        const uint32_t h[11] = {0x46464952, 36 + (uint32_t)frames * 4, 0x45564157, 0x20746d66, 16, 0x00020001, (uint32_t)rate, (uint32_t)rate * 4, 0x00100004, 0x61746164, (uint32_t)frames * 4};
        fwrite(h, 4, 11, f); synth_start(rate); int16_t b[512];
        for (int i = 0; i < frames; i += 256) { const int k = frames - i < 256 ? frames - i : 256; synth_fill(b, k); fwrite(b, 4, (size_t)k, f); }
        fclose(f); return 0;
    }
    const bool small = n > 1 && !strcmp(a[1], "small"); if (small) n--, a++;
    if (n < 3 || !ink_init()) { fprintf(stderr, "ink [small] FPS out.raw [FROM TO] | ink wav out.wav\n"); return 1; }
    if (small) ink_size(320, 192);
    const float fps = atof(a[1]), from = n > 4 ? atof(a[3]) : 0, to = n > 4 ? atof(a[4]) : T_END; FILE* f = fopen(a[2], "wb"); if (!f) return 1;
    static uint16_t p[FW * FH]; const int W = pic_w, H = pic_h; int k = 0; int64_t flow = 0, dye = 0;
    for (int i = 0; i / fps < to; i++) { const float t = i / fps; ink_frame(p, t); flow += stats.flow; dye += stats.dye; k++; if (t >= from) fwrite(p, 2, (size_t)(W * H), f); }
    fclose(f); fprintf(stderr, "%dx%d: %d pictures; here the flow takes %.2f ms and the ink %.2f ms a picture\n", W, H, k, flow / 1e3 / k, dye / 1e3 / k); return 0;
}
