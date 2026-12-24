// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
// The badge's own code on a PC.
//   ink FPS out.raw [FROM TO]   the film's pictures, raw rgb565le, 400x240 (the water always starts at 0)
//   ink small FPS out.raw ...   the same at 320x192
//   ink wav out.wav             the music, 22050 Hz as on the badge
//   ink play FPS out.raw [wav]  free play after the end of the film: 60 s of a script that uses each thing a hand can do
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include "../src/play.h"
void* plat_big(size_t n) { return calloc(1, n); }
void* plat_fast(size_t n) { return calloc(1, n); }
int64_t plat_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000ll + t.tv_nsec / 1000; }
static void* other(void* f) { ((void (*)(int))f)(1); return NULL; }
void plat_both(void (*f)(int)) { pthread_t p; pthread_create(&p, NULL, other, (void*)f); f(0); pthread_join(p, NULL); }
// The script, in seconds: letters, the rod, pouring, jet and whirl, night, tilt both ways, a turn, a knock, the letters, both pages, the small size.
static int script(float fps, const char* pics, const char* sound) {
    static uint16_t p[FW * FH]; FILE *f = fopen(pics, "wb"), *w = sound ? fopen(sound, "wb") : NULL; if (!f || !ink_init() || !play_init()) return 1;
    synth_start(22050); for (int i = 0; i / fps < T_END; i++) ink_frame(p, i / fps);
    play_start(); int down = -1; const float dt = 1 / fps; int64_t us = 0; int k = 0;
    for (int i = 0; i * dt < 60; i++) {
        const float t = i * dt, was = t - dt; hand_t h = {.lean_x = 0, .lean_y = 5};
#define AT(s) (was < (s) && t >= (s))
        if (t < 8 && (int)(t * 4) != (int)(was * 4)) { static const uint8_t keys[] = {0x15, 0x24, 0x19, 0x12, 0x06, 0x37, 0x2b, 0x00, 0x18}; if (down >= 0) play_key(down >> 4, down & 15, false); down = keys[(int)(t * 4) % 9]; play_key(down >> 4, down & 15, true); }
        if (AT(8) && down >= 0) play_key(down >> 4, down & 15, false);
        if (t > 8 && t < 14) { h.move_x = cosf(t * 2); h.move_y = sinf(t * 2); h.pour = t < 10 ? 1 : t < 12 ? 2 : 4; }
        if (t > 14 && t < 16) { h.go_x = 90 * dt; h.jet = t > 14.5f; }
        if (t > 16 && t < 18) h.whirl = t < 17 ? 1 : -1;
        if (AT(18)) play_option(O_PAPER, 1);
        if (AT(18)) play_option(O_MUSIC, -1);
        if (t > 18 && t < 21) h.pour = 1 << ((int)(t * 2) & 3), h.move_x = -.5f;
        if (t > 21 && t < 25) h.lean_x = 6; else if (t > 25 && t < 28) h.lean_x = -6;
        if (t > 28 && t < 30) h.spin = 4;
        if (AT(31)) play_shake();
        if (AT(33)) play_option(O_PAPER, 1);
        if (AT(33)) play_option(O_LETTERS, 1);
        if (t > 34 && t < 37) h.push_x = sinf(t * 3);
        if (AT(38)) play_page = 1;
        if (AT(39)) play_menu(1, 0);
        if (AT(40)) play_page = 2;
        if (AT(41.5f)) play_page = 0, play_option(O_LETTERS, 1), play_option(O_EMPTY, 1), play_option(O_KEYS, KEYS_WRITE);
        if (t > 41.5f && t < 45.5f && (int)(t * 4) != (int)(was * 4) && (int)(t * 4) - 166 < 17 && (int)(t * 4) >= 166) play_type("TANMATSU INK 2026"[(int)(t * 4) - 166]);
        if (AT(46.5f)) play_comb(1);
        if (AT(47.8f)) play_ask_print();
        if (AT(49)) play_option(O_KEYS, 1), play_option(O_MIRROR, 2), play_option(O_PAPER, 1), play_option(O_EMPTY, 1), play_option(O_LOOP, 1);
        if (t > 49 && t < 53 && (int)(t * 5) != (int)(was * 5)) { const int q = (int)(t * 5); play_key(q & 3, (q * 3) % 5, true); play_key(q & 3, (q * 3) % 5, false); }
        if (AT(53)) play_option(O_INKS, 1);
        if (AT(54.5f)) play_option(O_INKS, 1);
        if (AT(56)) play_option(O_INKS, 1);
        if (AT(57)) play_option(O_SIZE, 1);
        if (t > 57) h.pour = 2, h.move_y = sinf(t * 3);
        if (AT(58)) play_page = 1;
        if (AT(59)) play_page = 2;
        const int64_t b = plat_us(); play_frame(p, dt, &h); play_print_busy = false; us += plat_us() - b; k++; fwrite(p, 2, (size_t)(pic_w * pic_h), f);
        if (w) { int16_t s[2048]; for (int left = (int)(22050 * (t + dt)) - (int)(22050 * t); left > 0;) { const int m = left < 1024 ? left : 1024; synth_fill(s, m); fwrite(s, 4, (size_t)m, w); left -= m; } }
    }
    fclose(f); if (w) fclose(w); fprintf(stderr, "%d pictures of play, %.2f ms each here\n", k, us / 1e3 / k); return 0;
}
int main(int n, char** a) {
    if (n == 3 && !strcmp(a[1], "wav")) {
        const int rate = 22050, frames = (int)((T_END + .5f) * rate); FILE* f = fopen(a[2], "wb"); if (!f) return 1;
        const uint32_t h[11] = {0x46464952, 36 + (uint32_t)frames * 4, 0x45564157, 0x20746d66, 16, 0x00020001, (uint32_t)rate, (uint32_t)rate * 4, 0x00100004, 0x61746164, (uint32_t)frames * 4};
        fwrite(h, 4, 11, f); synth_start(rate); int16_t b[512];
        for (int i = 0; i < frames; i += 256) { const int k = frames - i < 256 ? frames - i : 256; synth_fill(b, k); fwrite(b, 4, (size_t)k, f); }
        fclose(f); return 0;
    }
    if (n > 3 && !strcmp(a[1], "play")) return script(atof(a[2]), a[3], n > 4 ? a[4] : NULL);
    const bool small = n > 1 && !strcmp(a[1], "small"); if (small) n--, a++;
    if (n < 3 || !ink_init()) { fprintf(stderr, "ink [small] FPS out.raw [FROM TO] | ink wav out.wav\n"); return 1; }
    if (small) ink_size(320, 192);
    const float fps = atof(a[1]), from = n > 4 ? atof(a[3]) : 0, to = n > 4 ? atof(a[4]) : T_END; FILE* f = fopen(a[2], "wb"); if (!f) return 1;
    static uint16_t p[FW * FH]; const int W = pic_w, H = pic_h; int k = 0; int64_t flow = 0, dye = 0;
    for (int i = 0; i / fps < to; i++) { const float t = i / fps; ink_frame(p, t); flow += stats.flow; dye += stats.dye; k++; if (t >= from) fwrite(p, 2, (size_t)(W * H), f); }
    fclose(f); fprintf(stderr, "%dx%d: %d pictures; here the flow takes %.2f ms and the ink %.2f ms a picture\n", W, H, k, flow / 1e3 / k, dye / 1e3 / k); return 0;
}
