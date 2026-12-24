// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The film: what happens to the water at each beat, and how the ink looks. Six parts of four bars:
// drops, jets, a rod that stirs, a break with clear water, a night part where the ink glows, and the title.
// The water is not the same twice: it moves on by the time between two pictures, so a slower badge
// gets the same film with other whirls.
#include "ink.h"

#define EIGHTH (BEAT / 2)
static look_t look;
static uint8_t* title;                  // the letters, at the picture's size
static uint8_t curve[2][1024];          // how much colour an amount of ink gives: on paper, at night
static float dim[1024], glow[1024];     // what the sums do to light: paper lets less through, the night gives more
static uint16_t lit[256];               // at night: how much light a colour value of an ink is, for the sum
static float last; static bool walled; static int mode;
static float key[3];

// ---- the colours ----
// On paper each ink takes red, green and blue away (255: nearly all of it): indigo, crimson, gold.
// At night each ink gives light: blue, pink, amber.
// The other sets are for free play. At night the three together may not give more than a sum holds: see LIGHT.
static const uint8_t taken[SETS][INKS][3] = {{{235, 190, 95}, {30, 215, 170}, {8, 38, 215}}, {{240, 238, 225}, {225, 70, 90}, {40, 165, 220}}, {{225, 95, 175}, {120, 25, 220}, {40, 220, 95}}, {{250, 55, 20}, {15, 245, 75}, {5, 18, 240}}},
    given[SETS][INKS][3] = {{{25, 150, 255}, {255, 40, 130}, {255, 170, 20}}, {{150, 160, 190}, {10, 200, 180}, {255, 90, 15}}, {{10, 175, 110}, {160, 230, 20}, {255, 30, 170}}, {{255, 35, 30}, {30, 235, 50}, {45, 70, 255}}};
static int set_;
#define takes taken[set_]
#define gives given[set_]
static const float sheet[3] = {1.0f, .965f, .89f};
// A screen's values are not light: about its square root. Glows add up as light, so at night the sums are light,
// and become a screen's value (sRGB) after that. Added as values, two inks give a pale edge where they meet.
// On paper the inks multiply, and that is the same either way. LIGHT: as fine as the 10 bits of a sum allow.
#define LIGHT 320.0f
static float to_light(float v) { return v <= .04045f ? v / 12.92f : powf((v + .055f) / 1.055f, 2.4f); }
static float to_value(float l) { return l <= .0031308f ? l * 12.92f : 1.055f * powf(l, 1 / 2.4f) - .055f; }
static float smooth(float a, float b, float x) { x = (x - a) / (b - a); x = x < 0 ? 0 : x > 1 ? 1 : x; return x * x * (3 - 2 * x); }
static void tables(bool night, float white, float gain) {
    if (mode != (int)night) {
        mode = night;
        for (int k = 0; k < INKS; k++) for (int i = 0; i <= INK_FULL; i++) {
            const uint8_t* c = night ? gives[k] : takes[k]; const uint32_t f = curve[night][i * 1023 / INK_FULL];
            const uint32_t r = f * c[0] >> 8, g = f * c[1] >> 8, b = f * c[2] >> 8;
            look.ink[k][i] = night ? (uint32_t)lit[r] << 20 | (uint32_t)lit[g] << 10 | lit[b] : r << 20 | g << 10 | b;
        }
        for (int i = 0; i < 256; i++) {
            const uint32_t shade = (uint32_t)i >> 4, grain = ((uint32_t)i & 15) >> 2;
            look.paper[i] = night ? (grain >> 1) << 20 | (grain >> 1) << 10 | lit[4 + grain + (15 - shade) / 3] : (shade * 2 + grain) << 20 | (shade * 9 / 4 + grain) << 10 | (shade * 3 + grain);
        }
    }
    if (key[0] == (float)night && key[1] == white && key[2] == gain) return;
    key[0] = night; key[1] = white; key[2] = gain;
    for (int i = 0; i < 1024; i++) {
        float c[3];
        for (int k = 0; k < 3; k++) { float x = night ? glow[i] * gain : sheet[k] * dim[i]; if (x > 1) x = 1; c[k] = x + (1 - x) * white; }
        look.r[i] = (uint16_t)((int)(c[0] * 31 + .5f) << 11); look.g[i] = (uint16_t)((int)(c[1] * 63 + .5f) << 5); look.b[i] = (uint16_t)(int)(c[2] * 31 + .5f);
    }
}

// ---- the title: thick lines with round ends, in the film's pixels ----
static const float strokes[][4] = {
    {101, 70, 101, 170},                                            // I
    {139, 170, 139, 70}, {139, 70, 205, 170}, {205, 170, 205, 70},  // N
    {243, 70, 243, 170}, {243, 128, 299, 70}, {262, 108, 301, 170}, // K
};
static void make_title(void) {
    const int W = pic_w, H = pic_h;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        float best = 1e9f;
        for (unsigned k = 0; k < sizeof strokes / sizeof strokes[0]; k++) {
            const float* s = strokes[k]; const float ax = s[2] - s[0], ay = s[3] - s[1], px = (x + .5f) * FW / W - s[0], py = (y + .5f) * FH / H - s[1];
            float h = (px * ax + py * ay) / (ax * ax + ay * ay); h = h < 0 ? 0 : h > 1 ? 1 : h;
            const float dx = px - ax * h, dy = py - ay * h, d = dx * dx + dy * dy; if (d < best) best = d;
        }
        const float in = (11 - sqrtf(best)) / 1.4f + .5f; title[y * W + x] = (uint8_t)(in <= 0 ? 0 : in >= 1 ? 255 : in * 255);
    }
}

// ---- what pours in: a place that gives ink for a while ----
// A drop: ink comes up and pushes all that is there outwards, in rings. A jet: ink with a speed.
typedef struct { float x, y, vx, vy, t0, dur, rate; int8_t ink, on; } spout_t;
#define SPOUTS 16
static spout_t spouts[SPOUTS];
static void spout(float t, float x, float y, float vx, float vy, int ink, float rate, float dur) {
    for (int i = 0; i < SPOUTS; i++) if (!spouts[i].on) { spouts[i] = (spout_t){x, y, vx, vy, t, dur, rate, (int8_t)ink, 1}; return; }
}
static void drop(float t, float x, float y, int ink, float area, float dur) { spout(t, x, y, 0, 0, ink, area / dur, dur); }
static void jet(float t, float x, float y, float vx, float vy, int ink, float dur) { spout(t, x, y, vx, vy, ink, 0, dur); }
static float rnd(int n) { uint32_t a = (uint32_t)n * 0x9e3779b9u; a ^= a >> 15; a *= 0x85ebca6bu; a ^= a >> 13; return (a & 0xffff) / 65536.0f; }

// The rod: it drags the water along, and can leave a thin line of ink.
static float rod_x, rod_y; static bool rod_was, rod_now;
static void rod(float x, float y, float vx, float vy, float pull, int ink) {
    fluid_push(x, y, 12, vx, vy, pull);
    if (ink >= 0) {
        const float dx = x - rod_x, dy = y - rod_y, far = sqrtf(dx * dx + dy * dy); const int n = rod_was && far < 60 ? (int)(far / 2) + 1 : 1;
        for (int i = 1; i <= n; i++) fluid_dye(x - dx * (n - i) / n, y - dy * (n - i) / n, 2.6f, ink);
    }
    rod_x = x; rod_y = y; rod_now = true;
}

// ---- the score: once at each eighth note ----
static void eighth(int n) {
    const float t = n * EIGHTH; const int bar = n / 8, pos = n & 7;
    switch (bar / 4) {
    case 0:     // a drop on beats 1 and 3, near the middle: ink, then clear water, and each pushes the others out into rings
        if (!(pos & 3)) { static const int8_t inks[8] = {0, -1, 0, -1, 1, -1, 0, 1}; const int k = bar * 2 + pos / 4; drop(t, FW / 2 + 7 * cosf(k * 2.4f), FH / 2 + 7 * sinf(k * 2.4f), inks[k], inks[k] < 0 ? 2500 : k == 7 ? 4000 : 5000, .5f); }
        break;
    case 1:     // a jet on each beat, from the left and the right in turn; gold drops between
        if (!(pos & 1)) { const int k = (bar - 4) * 4 + pos / 2; const bool left = !(k & 1); jet(t, left ? 10 : FW - 10, FH / 2 + 75 * sinf(k * 1.9f + 1), left ? 300 : -300, 40 * sinf(k * 2.7f), left ? 1 : 0, .35f); }
        else if ((pos & 3) == 3) drop(t, 60 + 280 * rnd(n), 40 + 160 * rnd(n + 99), 2, 1300, .3f);
        break;
    case 2:     // gold on beats 2 and 4, across the tray from the rod
        if ((pos & 3) == 2) drop(t, FW - rod_x, FH - rod_y, 2, 2200, .35f);
        break;
    case 3:     // clear water opens three holes
        if (!pos && bar < 15) { static const float at[3][2] = {{130, 90}, {285, 150}, {200, 105}}; drop(t, at[bar - 12][0], at[bar - 12][1], -1, 9000, .8f); }
        break;
    case 4:     // all of it: a drop on each beat (each fourth is clear water: a black hole), and jets from the corners between
        if (!(pos & 1)) { const int k = (n / 2) & 3; drop(t, 50 + 300 * rnd(n * 3), 40 + 160 * rnd(n * 3 + 1), k == 3 ? -1 : k, k == 3 ? 5200 : 3600, .3f); }
        else { const int k = (n / 2) & 3; const float x = k == 0 || k == 3 ? 15 : FW - 15, y = k < 2 ? 15 : FH - 15, far = sqrtf((FW / 2 - x) * (FW / 2 - x) + (FH / 2 - y) * (FH / 2 - y)); jet(t, x, y, (FW / 2 - x) / far * 320, (FH / 2 - y) / far * 320, (n / 2 + 1) % 3, .25f); }
        break;
    default: break;
    }
}

bool ink_init(void) {
    if (!fluid_init() || !(title = plat_big(FW * FH))) return false;
    make_title();
    for (int i = 0; i < 1024; i++) {
        const float x = i / 1023.0f;
        curve[0][i] = (uint8_t)(255 * (.75f * smooth(.04f, .5f, x) + .25f * x)); curve[1][i] = (uint8_t)(255 * smooth(.02f, .7f, x));
        dim[i] = expf(-i / 96.0f); glow[i] = to_value(1 - expf(-i / LIGHT));
    }
    for (int i = 0; i < 256; i++) lit[i] = (uint16_t)(-LIGHT * logf(1 - to_light(1 - expf(-i / 110.0f))) + .5f);
    ink_start(); return true;
}
void ink_size(int w, int h) {
    if (w != pic_w || h != pic_h) { fluid_size(w, h); make_title(); }
    ink_start();
}
void ink_start(void) { fluid_reset(); memset(spouts, 0, sizeof spouts); last = -1; walled = false; rod_was = false; ink_set(0); }

void ink_set(int set) { set_ = set; mode = -1; key[0] = -1; }
uint32_t ink_light(int ink) { return ink < INKS ? (uint32_t)gives[ink][0] << 16 | (uint32_t)gives[ink][1] << 8 | gives[ink][2] : 0x8090a0; }
look_t* ink_look(bool night, float white, float gain) { tables(night, floorf(white * 64) / 64, 1 + floorf(gain * 16) / 16); return &look; }
const uint8_t* ink_title(void) { return title; }
void ink_still(uint16_t* out) { tables(false, 0, 1); look.mask = NULL; fluid_frame(out, 1 / 30.0f, .5f, .6f, &look); }
void ink_frame(uint16_t* out, float t) {
    float dt = last < 0 ? 1 / 60.0f : t - last; dt = dt < 1e-3f ? 1e-3f : dt > 1 / 15.0f ? 1 / 15.0f : dt;
    for (int n = last < 0 ? 0 : (int)floorf(last / EIGHTH) + 1; n * EIGHTH <= t && n < 24 * 8; n++) eighth(n);
    if (t >= T_TITLE && !walled) { fluid_walls(title); walled = true; }
    for (int i = 0; i < SPOUTS; i++) {
        spout_t* s = spouts + i; if (!s->on) continue;
        if (t >= s->t0 + s->dur) { s->on = 0; continue; }
        if (s->rate > 0) fluid_source(s->x, s->y, 12, s->rate); else fluid_push(s->x, s->y, 10, s->vx, s->vy, .9f);
        fluid_dye(s->x, s->y, s->rate > 0 ? 9 : 6, s->ink);
    }
    float calm = .5f, curl = .6f; const float pull = 1 - expf(-dt * 25); rod_now = false;
    if (t >= T_STIR && t < T_BREAK) {           // a figure of eight, once in two bars, with a line of ink behind it
        const float w = 2 * PI / (2 * BAR), a = (t - T_STIR) * w; calm = .4f;
        rod(FW / 2 + 140 * sinf(a), FH / 2 + 75 * sinf(2 * a), 140 * w * cosf(a), 150 * w * cosf(2 * a), pull, (int)((t - T_STIR) / BAR) & 1 ? 0 : 1);
    } else if (t >= T_BREAK && t < T_NIGHT) {   // the water comes to rest; in the last bar six pushes turn all of it, faster and faster
        const float s = (t - (T_NIGHT - BAR)) / BAR; calm = s > 0 ? .3f : .5f + smooth(T_BREAK, T_NIGHT - BAR, t);
        if (s > 0) for (int k = 0; k < 6; k++) { const float a = k * PI / 3 + t; fluid_push(FW / 2 + 80 * cosf(a), FH / 2 + 70 * sinf(a), 14, -260 * s * s * sinf(a), 260 * s * s * cosf(a), 1 - expf(-dt * 6)); }
    } else if (t >= T_NIGHT && t < T_TITLE) {   // the rod goes round, a turn a bar, and the other way after two bars
        const int bar = (int)((t - T_NIGHT) / BAR); const float w = (bar & 2 ? -1 : 1) * 2 * PI / BAR, a = (t - T_NIGHT) * w; calm = .3f;
        rod(FW / 2 + 120 * cosf(a), FH / 2 + 70 * sinf(a), -120 * w * sinf(a), 70 * w * cosf(a), pull, bar % 3);
    } else if (t >= T_TITLE) {                  // a slow rod around the letters, so that ink streams past them; then rest
        const float w = 2 * PI / (2 * BAR), a = (t - T_TITLE) * w, f = 1 - smooth(T_TITLE + 4, T_TITLE + 6.5f, t); calm = .8f + 1.2f * (1 - f); curl = .3f;
        if (f > 0) rod(FW / 2 + 172 * cosf(a), FH / 2 + 98 * sinf(a), -172 * w * sinf(a) * f, 98 * w * cosf(a) * f, pull * f, -1);
    } else if (t >= T_JETS) calm = .4f;
    rod_was = rod_now;

    const bool night = t >= T_NIGHT && t < T_TITLE; float white = t < 1 ? (1 - t) * (1 - t) : 0;
    if (t >= T_NIGHT && t < T_NIGHT + 2) white = expf(-(t - T_NIGHT) * 4);
    if (t >= T_TITLE && t < T_TITLE + 2) white = expf(-(t - T_TITLE) * 4);
    tables(night, floorf(white * 64) / 64, night ? 1 + floorf(expf(-fmodf(t, BEAT) * 7) * 16) / 16 * .35f : 1);
    look.mask = t >= T_TITLE ? title : NULL;
    look.fill = (int)(256 * (1 - expf(-dt * 3 * smooth(T_TITLE + .3f, T_TITLE + 2.3f, t))));
    look.keep = (int)(32768 * expf(-dt * 1.2f * smooth(T_TITLE + 2.5f, T_TITLE + 6, t)));
    fluid_frame(out, dt, calm, curl, &look); last = t;
}
