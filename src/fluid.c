// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The water and the ink. The water's speed is on a coarse grid, a cell for 4x4 pixels, with a ring of wall
// cells around it. Each picture: the water carries its own speed along, whirls get a push to stay alive,
// and a pressure takes away what would squeeze the water (20 years of "stable fluids", in whole numbers).
// The ink is at the picture's own size, three inks of 16 bits a pixel. Each pixel looks back along the flow
// for the ink that arrives there, and its colour is made in the same pass, on both cores.
// Speeds are in 1/32 pixel a second, so water at rest is exactly 0 and the ink under it stays as it is.
#include "ink.h"

#define CELL 4
#define VW (W / CELL + 2)
#define VH (H / CELL + 2)
#define VN (VW * VH)
#define VU 32                   // speed units in a pixel a second
#define VMAX 32000
#define FULL 65535
#define SWEEPS 8                // times over the pressure, a picture
#define LERP(a, b, f) ((a) + ((((b) - (a)) * (f) + 128) >> 8))

static int16_t *u, *v, *u1, *v1;        // the speed, and the speed that was carried along
static int32_t *p, *dv, *src;           // the pressure (it is kept for the next picture), what squeezes, what comes up
static uint8_t* kind;                   // 0: wall; 1: water with water on all four sides; 2: water at a wall
static uint16_t* dye[2];                // 4 numbers a pixel: three inks and a spare
static uint8_t* paper;
static int cur;
stats_t stats;

INLINE int clampi(int a, int lo, int hi) { return a < lo ? lo : a > hi ? hi : a; }
static uint32_t hash(uint32_t a) { a ^= a >> 16; a *= 0x7feb352du; a ^= a >> 15; a *= 0x846ca68bu; a ^= a >> 16; return a; }

bool fluid_init(void) {
    u = plat_fast(VN * 2); v = plat_fast(VN * 2); u1 = plat_fast(VN * 2); v1 = plat_fast(VN * 2);
    p = plat_fast(VN * 4); dv = plat_fast(VN * 4); src = plat_fast(VN * 4); kind = plat_fast(VN);
    dye[0] = plat_big(W * H * 8); dye[1] = plat_big(W * H * 8); paper = plat_big(W * H);
    if (!u || !v || !u1 || !v1 || !p || !dv || !src || !kind || !dye[0] || !dye[1] || !paper) return false;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {       // the paper: darker to the corners, and a grain that also hides the steps of RGB565
        const float dx = (x - W / 2 + .5f) / (W / 2), dy = (y - H / 2 + .5f) / (H / 2), edge = (dx * dx + dy * dy - .3f) * 9;
        const uint32_t h = hash((uint32_t)(y * W + x));
        const int shade = clampi((int)(edge + (h >> 8 & 255) / 256.0f), 0, 15);
        const int grain = (int)(h & 7) + (int)(hash((uint32_t)(y * W + (x >> 2)) + 0x9e3779b9u) & 3) + (int)(hash((uint32_t)((y >> 1) * W + (x >> 1)) + 0x51ed270bu) & 3) + (int)(hash((uint32_t)(y * W + (x >> 4)) + 0x2545f491u) & 1);
        paper[y * W + x] = (uint8_t)(shade << 4 | grain);
    }
    fluid_reset(); return true;
}
uint8_t fluid_paper(int x, int y) { return paper[y * W + x]; }

void fluid_walls(const uint8_t* mask) {
    for (int j = 0; j < VH; j++) for (int i = 0; i < VW; i++) {
        int open = i > 0 && i < VW - 1 && j > 0 && j < VH - 1;
        if (open && mask) { int sum = 0; for (int k = 0; k < CELL * CELL; k++) sum += mask[((j - 1) * CELL + k / CELL) * W + (i - 1) * CELL + k % CELL]; open = sum < 24 * CELL * CELL; }
        kind[j * VW + i] = (uint8_t)open;
    }
    for (int c = VW; c < VN - VW; c++) {
        if (kind[c]) kind[c] = kind[c - 1] && kind[c + 1] && kind[c - VW] && kind[c + VW] ? 1 : 2;      // a neighbour is 0 or not 0, before and after
        else u[c] = v[c] = u1[c] = v1[c] = 0, p[c] = 0;
    }
}
void fluid_reset(void) {
    memset(u, 0, VN * 2); memset(v, 0, VN * 2); memset(u1, 0, VN * 2); memset(v1, 0, VN * 2);
    memset(p, 0, VN * 4); memset(dv, 0, VN * 4); memset(src, 0, VN * 4);
    memset(dye[0], 0, W * H * 8); memset(dye[1], 0, W * H * 8); cur = 0; fluid_walls(NULL);
}

void fluid_dye(float x, float y, float r, int ink) {
    const int x0 = clampi((int)floorf(x - r), 0, W - 1), x1 = clampi((int)ceilf(x + r), 0, W - 1), y0 = clampi((int)floorf(y - r), 0, H - 1), y1 = clampi((int)ceilf(y + r), 0, H - 1);
    const float q = 1 / (r * r);
    for (int yy = y0; yy <= y1; yy++) for (int xx = x0; xx <= x1; xx++) {
        const float d = ((xx - x) * (xx - x) + (yy - y) * (yy - y)) * q; if (d >= 1) continue;
        const int cov = clampi((int)((1 - d) * 768), 0, 256); uint16_t* c = dye[cur] + (yy * W + xx) * 4;      // full in the middle, soft at the rim
        for (int k = 0; k < INKS; k++) c[k] = (uint16_t)(k == ink ? c[k] + (((FULL - c[k]) * cov) >> 8) : c[k] - ((c[k] * cov) >> 8));
    }
}
// The cells around a place, with a bell-shaped weight; a cell's middle is at pixel (i - 0.5) * CELL.
#define AROUND(x, y, r, body) do { \
    const float cx_ = (x) / CELL + .5f, cy_ = (y) / CELL + .5f, rc = (r) / CELL < .8f ? .8f : (r) / CELL, q_ = 1 / (rc * rc); const int span_ = (int)(rc * 2.5f) + 1; \
    for (int j = clampi((int)cy_ - span_, 1, VH - 2); j <= clampi((int)cy_ + span_ + 1, 1, VH - 2); j++) for (int i = clampi((int)cx_ - span_, 1, VW - 2); i <= clampi((int)cx_ + span_ + 1, 1, VW - 2); i++) { \
        const int c = j * VW + i; const float d_ = ((i - cx_) * (i - cx_) + (j - cy_) * (j - cy_)) * q_; if (!kind[c] || d_ > 6) continue; \
        const float bell = expf(-d_); body \
    } } while (0)
void fluid_push(float x, float y, float r, float vx, float vy, float k) {
    const int tx = clampi((int)(vx * VU), -VMAX, VMAX), ty = clampi((int)(vy * VU), -VMAX, VMAX);
    AROUND(x, y, r, { u[c] = (int16_t)(u[c] + (int)((tx - u[c]) * k * bell)); v[c] = (int16_t)(v[c] + (int)((ty - v[c]) * k * bell)); });
}
void fluid_source(float x, float y, float r, float rate) {      // src is in the units of dv below: 256 for a cell that doubles its area in a second
    AROUND(x, y, r, { src[c] += (int)(256 * rate / (CELL * CELL) / (PI * rc * rc) * bell); });
}

HOT void fluid_step(float dt, float calm, float curl) {
    const int64_t start = plat_us(); const int kc = (int)(dt * 131072), damp = (int)(expf(-calm * dt) * 32768);
    // 1: each cell takes the speed from where its water came from, and loses a little
    for (int j = 1; j < VH - 1; j++) for (int i = 1; i < VW - 1; i++) {
        const int c = j * VW + i; if (!kind[c]) { u1[c] = v1[c] = 0; continue; }
        const int sx = clampi((i << 8) - ((u[c] * kc) >> 16), 0, ((VW - 1) << 8) - 1), sy = clampi((j << 8) - ((v[c] * kc) >> 16), 0, ((VH - 1) << 8) - 1);
        const int q = (sy >> 8) * VW + (sx >> 8), fx = sx & 255, fy = sy & 255;
        int a = LERP(u[q], u[q + 1], fx), b = LERP(u[q + VW], u[q + VW + 1], fx); a = LERP(a, b, fy) * damp; u1[c] = (int16_t)((a + ((a >> 31) & 32767)) >> 15);        // towards 0, so that it gets there
        a = LERP(v[q], v[q + 1], fx); b = LERP(v[q + VW], v[q + VW + 1], fx); a = LERP(a, b, fy) * damp; v1[c] = (int16_t)((a + ((a >> 31) & 32767)) >> 15);
    }
    // 2: a coarse grid smooths the small whirls away; push each one around its middle to keep it
    if (curl > 0) {
        const float e = curl * dt;
        for (int c = VW; c < VN - VW; c++) dv[c] = kind[c] == 1 ? (v1[c + 1] - v1[c - 1]) - (u1[c + VW] - u1[c - VW]) : 0;
        for (int c = VW; c < VN - VW; c++) {
            const int w = dv[c]; if (kind[c] != 1 || abs(w) < 24) continue;
            const int gx = abs(dv[c + 1]) - abs(dv[c - 1]), gy = abs(dv[c + VW]) - abs(dv[c - VW]); if (!(gx | gy)) continue;
            const float n = e * w / sqrtf((float)gx * gx + (float)gy * gy);
            u1[c] = (int16_t)clampi(u1[c] + (int)(gy * n), -VMAX, VMAX); v1[c] = (int16_t)clampi(v1[c] - (int)(gx * n), -VMAX, VMAX);
        }
    }
    // 3: what flows out of each cell, less what comes up there. The tray is closed, so what comes up in one
    // place goes down, a little, everywhere.
    int64_t sum = 0; int n = 0; for (int c = VW; c < VN - VW; c++) if (kind[c]) sum += src[c], n++;
    const int mean = n ? (int)(sum / n) : 0;
    for (int c = VW; c < VN - VW; c++) { dv[c] = kind[c] ? 4 * ((u1[c + 1] - u1[c - 1]) + (v1[c + VW] - v1[c - VW]) - src[c] + mean) : 0; src[c] = 0; }
    // 4: the pressure that takes that away: red cells, then black cells, each a bit past the mean of its neighbours
    for (int it = 0; it < SWEEPS * 2; it++) for (int j = 1; j < VH - 1; j++) for (int c = j * VW + 1 + ((j + it) & 1); c < j * VW + VW - 1; c += 2) {
        const int k = kind[c], pc = p[c]; int s;
        if (k == 1) s = p[c - 1] + p[c + 1] + p[c - VW] + p[c + VW];
        else if (k) s = (kind[c - 1] ? p[c - 1] : pc) + (kind[c + 1] ? p[c + 1] : pc) + (kind[c - VW] ? p[c - VW] : pc) + (kind[c + VW] ? p[c + VW] : pc);
        else continue;
        p[c] = pc + ((((s - dv[c] + 2) >> 2) - pc) * 27 >> 4);
    }
    // 5: the pressure's slope comes off the speed; no water goes into a wall
    for (int c = VW; c < VN - VW; c++) {
        const int k = kind[c]; if (!k) { u[c] = v[c] = 0; continue; }
        int nu, nv;
        if (k == 1) { nu = u1[c] - ((p[c + 1] - p[c - 1] + 8) >> 4); nv = v1[c] - ((p[c + VW] - p[c - VW] + 8) >> 4); }
        else {
            const int pc = p[c], l = kind[c - 1], r = kind[c + 1], up = kind[c - VW], dn = kind[c + VW];
            nu = u1[c] - (((r ? p[c + 1] : pc) - (l ? p[c - 1] : pc) + 8) >> 4); nv = v1[c] - (((dn ? p[c + VW] : pc) - (up ? p[c - VW] : pc) + 8) >> 4);
            if ((!r && nu > 0) || (!l && nu < 0)) nu = 0;
            if ((!dn && nv > 0) || (!up && nv < 0)) nv = 0;
        }
        u[c] = (int16_t)clampi(nu, -VMAX, VMAX); v[c] = (int16_t)clampi(nv, -VMAX, VMAX);
    }
    stats.flow = (uint32_t)(plat_us() - start);
}

static const look_t* lk; static uint16_t* outp; static int kd;
INLINE void rows(const int y0, const int y1, const bool title) {
    const uint16_t* const s = dye[cur]; uint16_t* const dst = dye[cur ^ 1]; const look_t* const L = lk; const int keep = L->keep, fill = L->fill;
    int gu[VW], gv[VW], lu[W + 4], lv[W + 4];
    for (int y = y0; y < y1; y++) {
        // this line's shift, in 1/256 pixel: between two lines of cells first, then between the cells along the line
        const int j0 = (y + 2) >> 2, wy = 2 * ((y + 2) & 3) + 1; const int16_t *ua = u + j0 * VW, *va = v + j0 * VW;
        for (int i = 0; i < VW; i++) { gu[i] = ((ua[i] * (8 - wy) + ua[i + VW] * wy) * kd + 2048) >> 12; gv[i] = ((va[i] * (8 - wy) + va[i + VW] * wy) * kd + 2048) >> 12; }
        for (int i = 0; i < VW - 1; i++) {
            int a = gu[i], d = (gu[i + 1] - a) * 2, val = a * 8 + (d >> 1); for (int k = 0; k < 4; k++, val += d) lu[i * 4 + k] = (val + 32) >> 6;
            a = gv[i]; d = (gv[i + 1] - a) * 2; val = a * 8 + (d >> 1); for (int k = 0; k < 4; k++, val += d) lv[i * 4 + k] = (val + 32) >> 6;
        }
        const uint16_t* sr = s + (size_t)y * W * 4; uint16_t* d = dst + (size_t)y * W * 4; uint16_t* o = outp + y * W; const uint8_t* pm = paper + y * W; const uint8_t* m = title ? L->mask + y * W : NULL;
        for (int x = 0; x < W; x++, sr += 4, d += 4) {
            const int dx = lu[x + 2], dy = lv[x + 2]; int c0, c1, c2;
            if (!(dx | dy)) { c0 = sr[0]; c1 = sr[1]; c2 = sr[2]; }
            else {
                const int sx = clampi((x << 8) - dx, 0, ((W - 1) << 8) - 1), sy = clampi((y << 8) - dy, 0, ((H - 1) << 8) - 1), fx = sx & 255, fy = sy & 255;
                const uint16_t* q = s + (((sy >> 8) * W + (sx >> 8)) << 2); const uint16_t* r = q + W * 4;
                int a = LERP((int)q[0], (int)q[4], fx), b = LERP((int)r[0], (int)r[4], fx); c0 = LERP(a, b, fy);
                a = LERP((int)q[1], (int)q[5], fx); b = LERP((int)r[1], (int)r[5], fx); c1 = LERP(a, b, fy);
                a = LERP((int)q[2], (int)q[6], fx); b = LERP((int)r[2], (int)r[6], fx); c2 = LERP(a, b, fy);
            }
            if (title) {    // outside the letters the ink goes, inside them ink 0 takes the place of the others
                const int mm = m[x], mf = (mm * fill) >> 8; const uint32_t k = (uint32_t)(keep + (((32768 - keep) * mm) >> 8));
                c0 = (int)((uint32_t)c0 * k >> 15); c1 = (int)((uint32_t)c1 * k >> 15); c2 = (int)((uint32_t)c2 * k >> 15);
                c0 += ((FULL - c0) * mf) >> 8; c1 -= (c1 * mf) >> 8; c2 -= (c2 * mf) >> 8;
            }
            d[0] = (uint16_t)c0; d[1] = (uint16_t)c1; d[2] = (uint16_t)c2;
            const uint32_t a = L->ink[0][c0 >> 6] + L->ink[1][c1 >> 6] + L->ink[2][c2 >> 6] + L->paper[pm[x]];
            o[x] = (uint16_t)(L->r[a >> 20] | L->g[(a >> 10) & 1023] | L->b[a & 1023]);
        }
    }
}
static HOT void half_plain(int core) { rows(core ? H / 2 : 0, core ? H : H / 2, false); }
static HOT void half_title(int core) { rows(core ? H / 2 : 0, core ? H : H / 2, true); }
void fluid_draw(uint16_t* out, float dt, const look_t* look) {
    const int64_t start = plat_us(); lk = look; outp = out; kd = (int)(dt * 32768);
    plat_both(look->mask ? half_title : half_plain); cur ^= 1;
    stats.dye = (uint32_t)(plat_us() - start);
}
