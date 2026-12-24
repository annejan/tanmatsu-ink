// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The water and the ink. The water's speed is on a coarse grid, a cell for 4x4 pixels, with a ring of wall
// cells around it. Each picture: the water carries its own speed along, whirls get a push to stay alive,
// and a pressure takes away what would squeeze the water (20 years of "stable fluids", in whole numbers).
// The ink is at the picture's own size, a byte for each of the three inks in one word a pixel (10 or 16 bits
// each look the same, and bytes take fewer multiplications). Each pixel looks back along the flow
// for the ink that arrives there, and its colour is made in the same pass, on both cores: each takes a few
// lines at a time until none are left. The second core first works out the water's next speed, so the ink
// moves with the speed of the picture before. Nobody sees that.
// Speeds are in 1/32 pixel a second, so water at rest is exactly 0 and the ink under it stays as it is.
#include "ink.h"

#define CELL 4
#define MAXVW (FW / CELL + 2)
#define MAXVN (MAXVW * (FH / CELL + 2))
// The picture's size can change between two films: each function takes it, and the grid's, at its start.
// The two that do the work for each picture get the size from their caller, which gives the full size as
// plain numbers: the compiler then makes a copy for that size alone, and that one is 2% faster.
int pic_w = FW, pic_h = FH;
#define GRID const int VW = W / CELL + 2, VH = H / CELL + 2, VN = VW * VH; (void)W; (void)H; (void)VW; (void)VH; (void)VN
#define SIZE const int W = pic_w, H = pic_h; GRID
#define VU 32                   // speed units in a pixel a second
#define SC ((float)W / FW)      // the picture's pixels in one of the film's
#define VMAX 32000
#define FULL INK_FULL
#define B1 INK_BITS             // where the second and the third ink are in a pixel's word
#define B2 (2 * INK_BITS)
#define SWEEPS 4                // times over the pressure, a picture (3 to 8 look the same)
#define LERP(a, b, f) ((a) + ((((b) - (a)) * (f) + 128) >> 8))

static int16_t *u, *v, *u1, *v1, *un, *vn;      // the speed, the speed that was carried along, and the next speed
static int32_t *p, *dv, *src;           // the pressure (it is kept for the next picture), what squeezes, what comes up
static uint8_t* kind;                   // 0: wall; 1: water with water on all four sides; 2: water at a wall
static uint32_t* dye[2];                // a pixel: three inks of INK_BITS each, the first one lowest
static uint8_t* paper;
static int cur;
static float lean_x, lean_y; static int weigh[INKS];     // how the tray leans, and what each ink weighs against water (256: a full weight)
stats_t stats;

INLINE int clampi(int a, int lo, int hi) { return a < lo ? lo : a > hi ? hi : a; }
static uint32_t hash(uint32_t a) { a ^= a >> 16; a *= 0x7feb352du; a ^= a >> 15; a *= 0x846ca68bu; a ^= a >> 16; return a; }

bool fluid_init(void) {
    u = plat_fast(MAXVN * 2); v = plat_fast(MAXVN * 2); u1 = plat_fast(MAXVN * 2); v1 = plat_fast(MAXVN * 2); un = plat_fast(MAXVN * 2); vn = plat_fast(MAXVN * 2);
    p = plat_fast(MAXVN * 4); dv = plat_fast(MAXVN * 4); src = plat_fast(MAXVN * 4); kind = plat_fast(MAXVN);
    dye[0] = plat_big(FW * FH * 4); dye[1] = plat_big(FW * FH * 4); paper = plat_big(FW * FH);
    if (!u || !v || !u1 || !v1 || !un || !vn || !p || !dv || !src || !kind || !dye[0] || !dye[1] || !paper) return false;
    fluid_size(FW, FH); return true;
}
void fluid_size(int w, int h) {
    pic_w = w; pic_h = h; SIZE;
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {       // the paper: darker to the corners, and a grain that also hides the steps of RGB565
        const float dx = (x - W / 2 + .5f) / (W / 2), dy = (y - H / 2 + .5f) / (H / 2), edge = (dx * dx + dy * dy - .3f) * 9;
        const uint32_t h = hash((uint32_t)(y * W + x));
        const int shade = clampi((int)(edge + (h >> 8 & 255) / 256.0f), 0, 15);
        const int grain = (int)(h & 7) + (int)(hash((uint32_t)(y * W + (x >> 2)) + 0x9e3779b9u) & 3) + (int)(hash((uint32_t)((y >> 1) * W + (x >> 1)) + 0x51ed270bu) & 3) + (int)(hash((uint32_t)(y * W + (x >> 4)) + 0x2545f491u) & 1);
        paper[y * W + x] = (uint8_t)(shade << 4 | grain);
    }
    fluid_reset();
}

void fluid_walls(const uint8_t* mask) {
    SIZE;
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
    SIZE;
    memset(u, 0, VN * 2); memset(v, 0, VN * 2); memset(u1, 0, VN * 2); memset(v1, 0, VN * 2); memset(un, 0, VN * 2); memset(vn, 0, VN * 2);
    memset(p, 0, VN * 4); memset(dv, 0, VN * 4); memset(src, 0, VN * 4);
    memset(dye[0], 0, W * H * 4); memset(dye[1], 0, W * H * 4); cur = 0; lean_x = lean_y = 0; fluid_walls(NULL);
}

void fluid_dye(float x, float y, float r, int ink) {
    SIZE;
    x *= SC; y *= SC; r *= SC;
    const int x0 = clampi((int)floorf(x - r), 0, W - 1), x1 = clampi((int)ceilf(x + r), 0, W - 1), y0 = clampi((int)floorf(y - r), 0, H - 1), y1 = clampi((int)ceilf(y + r), 0, H - 1);
    const float q = 1 / (r * r);
    for (int yy = y0; yy <= y1; yy++) for (int xx = x0; xx <= x1; xx++) {
        const float d = ((xx - x) * (xx - x) + (yy - y) * (yy - y)) * q; if (d >= 1) continue;
        const int cov = clampi((int)((1 - d) * 768), 0, 256); uint32_t* c = dye[cur] + yy * W + xx, now = 0;      // full in the middle, soft at the rim
        for (int k = 0; k < INKS; k++) { const int a = (int)(*c >> (B1 * k) & FULL); now |= (uint32_t)(k == ink ? a + (((FULL - a) * cov) >> 8) : a - ((a * cov) >> 8)) << (B1 * k); }
        *c = now;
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
    SIZE;
    x *= SC; y *= SC; r *= SC; vx *= SC; vy *= SC;
    const int tx = clampi((int)(vx * VU), -VMAX, VMAX), ty = clampi((int)(vy * VU), -VMAX, VMAX);
    AROUND(x, y, r, { u[c] = (int16_t)(u[c] + (int)((tx - u[c]) * k * bell)); v[c] = (int16_t)(v[c] + (int)((ty - v[c]) * k * bell)); });
}
void fluid_source(float x, float y, float r, float rate) {      // src is in the units of dv below: 256 for a cell that doubles its area in a second
    SIZE; x *= SC; y *= SC; r *= SC; rate *= SC * SC;
    AROUND(x, y, r, { src[c] += (int)(256 * rate / (CELL * CELL) / (PI * rc * rc) * bell); });
}

void fluid_whirl(float x, float y, float r, float speed, float k) {
    SIZE; x *= SC; y *= SC; r *= SC;
    const float s = speed * SC * VU;
    AROUND(x, y, r, {
        const int tx = clampi((int)(-(j - cy_) / rc * s), -VMAX, VMAX); const int ty = clampi((int)((i - cx_) / rc * s), -VMAX, VMAX);
        u[c] = (int16_t)(u[c] + (int)((tx - u[c]) * k * bell)); v[c] = (int16_t)(v[c] + (int)((ty - v[c]) * k * bell));
    });
}
void fluid_turn(float by) {
    SIZE; const float s = by * CELL * VU;
    for (int j = 1; j < VH - 1; j++) for (int i = 1; i < VW - 1; i++) {
        const int c = j * VW + i; if (!kind[c]) continue;
        u[c] = (int16_t)clampi(u[c] + (int)((j - .5f * (VH - 1)) * s), -VMAX, VMAX); v[c] = (int16_t)clampi(v[c] - (int)((i - .5f * (VW - 1)) * s), -VMAX, VMAX);
    }
}
void fluid_lean(float ax, float ay, const float* weight) { lean_x = ax; lean_y = ay; for (int k = 0; k < INKS; k++) weigh[k] = weight ? (int)(weight[k] * 256) : 0; }

// Reads u and v, which the ink pass reads at the same time, and writes the next speed to un and vn.
static float f_dt, f_calm, f_curl;
INLINE void flow_for(const int W, const int H) {
    GRID;
    const float dt = f_dt, calm = f_calm, curl = f_curl; const int64_t start = plat_us(); const int kc = (int)(dt * 131072), damp = (int)(expf(-calm * dt) * 32768);
    // 1: each cell takes the speed from where its water came from, and loses a little
    for (int j = 1; j < VH - 1; j++) for (int i = 1; i < VW - 1; i++) {
        const int c = j * VW + i; if (!kind[c]) { u1[c] = v1[c] = 0; continue; }
        const int sx = clampi((i << 8) - ((u[c] * kc) >> 16), 0, ((VW - 1) << 8) - 1), sy = clampi((j << 8) - ((v[c] * kc) >> 16), 0, ((VH - 1) << 8) - 1);
        const int q = (sy >> 8) * VW + (sx >> 8), fx = sx & 255, fy = sy & 255;
        int a = LERP(u[q], u[q + 1], fx), b = LERP(u[q + VW], u[q + VW + 1], fx); a = LERP(a, b, fy) * damp; u1[c] = (int16_t)((a + ((a >> 31) & 32767)) >> 15);        // towards 0, so that it gets there
        a = LERP(v[q], v[q + 1], fx); b = LERP(v[q + VW], v[q + VW + 1], fx); a = LERP(a, b, fy) * damp; v1[c] = (int16_t)((a + ((a >> 31) & 32767)) >> 15);
    }
    // Ink that is heavier or lighter than water: the ink in a cell's middle pulls the cell along. A pull that is
    // the same everywhere would do nothing: the tray is closed, and the pressure takes that away.
    if (lean_x != 0 || lean_y != 0) {
        const int ax = (int)(lean_x * SC * dt * VU * 64 / FULL), ay = (int)(lean_y * SC * dt * VU * 64 / FULL); const uint32_t* const ink = dye[cur];
        for (int j = 1; j < VH - 1; j++) for (int i = 1; i < VW - 1; i++) {
            const int c = j * VW + i; const uint32_t a = ink[((j - 1) * CELL + CELL / 2) * W + (i - 1) * CELL + CELL / 2]; if (!a || !kind[c]) continue;
            const int m = (int)(a & FULL) * weigh[0] + (int)(a >> B1 & FULL) * weigh[1] + (int)(a >> B2) * weigh[2];
            u1[c] = (int16_t)clampi(u1[c] + m * ax / 16384, -VMAX, VMAX); v1[c] = (int16_t)clampi(v1[c] + m * ay / 16384, -VMAX, VMAX);
        }
    }
    int64_t now = plat_us(); stats.step[0] = (uint32_t)(now - start);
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
    int64_t was = now; now = plat_us(); stats.step[1] = (uint32_t)(now - was);
    // 3: what flows out of each cell, less what comes up there. The tray is closed, so what comes up in one
    // place goes down, a little, everywhere.
    int64_t sum = 0; int n = 0; for (int c = VW; c < VN - VW; c++) if (kind[c]) sum += src[c], n++;
    const int mean = n ? (int)(sum / n) : 0;
    for (int c = VW; c < VN - VW; c++) { dv[c] = kind[c] ? 4 * ((u1[c + 1] - u1[c - 1]) + (v1[c + VW] - v1[c - VW]) - src[c] + mean) : 0; src[c] = 0; }
    was = now; now = plat_us(); stats.step[2] = (uint32_t)(now - was);
    // 4: the pressure that takes that away: red cells, then black cells, each a bit past the mean of its neighbours
    for (int it = 0; it < SWEEPS * 2; it++) for (int j = 1; j < VH - 1; j++) for (int c = j * VW + 1 + ((j + it) & 1); c < j * VW + VW - 1; c += 2) {
        const int k = kind[c], pc = p[c]; int s;
        if (k == 1) s = p[c - 1] + p[c + 1] + p[c - VW] + p[c + VW];
        else if (k) s = (kind[c - 1] ? p[c - 1] : pc) + (kind[c + 1] ? p[c + 1] : pc) + (kind[c - VW] ? p[c - VW] : pc) + (kind[c + VW] ? p[c + VW] : pc);
        else continue;
        p[c] = pc + ((((s - dv[c] + 2) >> 2) - pc) * 27 >> 4);
    }
    was = now; now = plat_us(); stats.step[3] = (uint32_t)(now - was);
    // 5: the pressure's slope comes off the speed; no water goes into a wall
    for (int c = VW; c < VN - VW; c++) {
        const int k = kind[c]; if (!k) { un[c] = vn[c] = 0; continue; }
        int nu, nv;
        if (k == 1) { nu = u1[c] - ((p[c + 1] - p[c - 1] + 8) >> 4); nv = v1[c] - ((p[c + VW] - p[c - VW] + 8) >> 4); }
        else {
            const int pc = p[c], l = kind[c - 1], r = kind[c + 1], up = kind[c - VW], dn = kind[c + VW];
            nu = u1[c] - (((r ? p[c + 1] : pc) - (l ? p[c - 1] : pc) + 8) >> 4); nv = v1[c] - (((dn ? p[c + VW] : pc) - (up ? p[c - VW] : pc) + 8) >> 4);
            if ((!r && nu > 0) || (!l && nu < 0)) nu = 0;
            if ((!dn && nv > 0) || (!up && nv < 0)) nv = 0;
        }
        un[c] = (int16_t)clampi(nu, -VMAX, VMAX); vn[c] = (int16_t)clampi(nv, -VMAX, VMAX);
    }
    was = now; now = plat_us(); stats.step[4] = (uint32_t)(now - was); stats.flow = (uint32_t)(now - start);
}
static HOT void flow(void) { if (pic_w == FW && pic_h == FH) flow_for(FW, FH); else flow_for(pic_w, pic_h); }

static const look_t* lk; static uint16_t* outp; static int kd;
// The ink that arrives at a pixel: from where the water came from, between four pixels there.
INLINE uint32_t arrive(const uint32_t* s, const uint32_t* here, int sx, int sy, const int dx, const int dy, const int W, const int H) {
    if (!(dx | dy)) return *here;
    sx -= dx; sy -= dy;
    const unsigned mx = (unsigned)((W - 1) << 8) - 1, my = (unsigned)((H - 1) << 8) - 1;
    if ((unsigned)sx > mx) sx = sx < 0 ? 0 : (int)mx;
    if ((unsigned)sy > my) sy = sy < 0 ? 0 : (int)my;
    const uint32_t* q = s + (sy >> 8) * W + (sx >> 8); const uint32_t a = q[0], b = q[1], c = q[W], e = q[W + 1];
    if (a == b && c == e && a == c) return a;       // the same all around: clear water, or one ink at its fullest
    // each of the four with its share of 256
    const uint32_t fx = sx & 255, fy = sy & 255, w3 = (fx * fy + 128) >> 8, w1 = fx - w3, w2 = fy - w3, w0 = 256 - fx - fy + w3;
#if INK_BITS == 8
    // Bytes: the first and the third ink go through one multiplication, 16 bits apart. The shares add up to
    // 256, so a sum stays below 65536 and does not reach the ink above it.
    const uint32_t two = 0x00ff00ff, far = (a & two) * w0 + (b & two) * w1 + (c & two) * w2 + (e & two) * w3,
                   mid = (a >> 8 & 255) * w0 + (b >> 8 & 255) * w1 + (c >> 8 & 255) * w2 + (e >> 8 & 255) * w3;
    return ((far + 0x00800080) >> 8 & two) | ((mid + 128) & 0xff00);
#else
    return ((a & FULL) * w0 + (b & FULL) * w1 + (c & FULL) * w2 + (e & FULL) * w3 + 128) >> 8
         | ((a >> B1 & FULL) * w0 + (b >> B1 & FULL) * w1 + (c >> B1 & FULL) * w2 + (e >> B1 & FULL) * w3 + 128) >> 8 << B1
         | ((a >> B2) * w0 + (b >> B2) * w1 + (c >> B2) * w2 + (e >> B2) * w3 + 128) >> 8 << B2;
#endif
}
// For the title: outside the letters the ink goes, inside them ink 0 takes the place of the others.
INLINE uint32_t gather(const uint32_t pix, const int mm, const int keep, const int fill) {
    const int mf = (mm * fill) >> 8; const uint32_t k = (uint32_t)(keep + (((32768 - keep) * mm) >> 8));
    int c0 = (int)((pix & FULL) * k >> 15), c1 = (int)((pix >> B1 & FULL) * k >> 15), c2 = (int)((pix >> B2) * k >> 15);
    c0 += ((FULL - c0) * mf) >> 8; c1 -= (c1 * mf) >> 8; c2 -= (c2 * mf) >> 8;
    return (uint32_t)c0 | (uint32_t)c1 << B1 | (uint32_t)c2 << B2;
}
INLINE uint16_t colour(const look_t* L, const uint32_t pix, const uint32_t grain) {
    const uint32_t sum = L->ink[0][pix & FULL] + L->ink[1][pix >> B1 & FULL] + L->ink[2][pix >> B2] + L->paper[grain];
    return (uint16_t)(L->r[sum >> 20] | L->g[(sum >> 10) & 1023] | L->b[sum & 1023]);
}
INLINE void rows(const int y0, const int y1, const bool title, const int W, const int H) {
    GRID; const uint32_t* const s = dye[cur]; uint32_t* const dst = dye[cur ^ 1]; const look_t* const L = lk; const int keep = L->keep, fill = L->fill;
    int gu[MAXVW], gv[MAXVW];
    for (int y = y0; y < y1; y++) {
        // this line's shift at each cell's middle, in 1/2048 pixel, from the two lines of cells around it
        const int j0 = (y + 2) >> 2, wy = 2 * ((y + 2) & 3) + 1; const int16_t *ua = u + j0 * VW, *va = v + j0 * VW;
        for (int i = 0; i < VW; i++) { gu[i] = ((ua[i] * (8 - wy) + ua[i + VW] * wy) * kd + 2048) >> 12; gv[i] = ((va[i] * (8 - wy) + va[i + VW] * wy) * kd + 2048) >> 12; }
        const uint32_t* sr = s + y * W; uint32_t* d = dst + y * W; uint16_t* o = outp + y * W; const uint8_t* pm = paper + y * W; const uint8_t* m = title ? L->mask + y * W : NULL;
        // From one cell's middle to the next there are four pixels (two at each end of the line), and the shift
        // goes in a straight line between the two: vu and vv are it, in 1/16384 pixel. The four are written out,
        // not a loop: a loop of four would end, and be guessed wrong, at every cell.
#define ONE do { uint32_t pix = arrive(s, sr, x << 8, y << 8, vu >> 6, vv >> 6, W, H); if (title) pix = gather(pix, m[x], keep, fill); \
        *d = pix; o[x] = colour(L, pix, pm[x]); x++; vu += su; vv += sv; sr++; d++; } while (0)
        for (int i = 0, x = 0; i < VW - 1; i++) {
            const int au = gu[i], su = (gu[i + 1] - au) * 2, av = gv[i], sv = (gv[i + 1] - av) * 2; int vu = au * 8 + (su >> 1) + 32, vv = av * 8 + (sv >> 1) + 32;
            if (i && i < VW - 2) { ONE; ONE; ONE; ONE; }
            else { if (!i) vu += su * 2, vv += sv * 2; ONE; ONE; }
        }
#undef ONE
    }
}
#define LINES 8                 // lines a core takes at a time
static int line_at; bool fluid_solo;
INLINE void share(const int core, const bool title) {
    const int W = pic_w, H = pic_h; if (core) { flow(); if (fluid_solo) return; }
    for (;;) {
        const int y = __atomic_fetch_add(&line_at, LINES, __ATOMIC_RELAXED), y1 = y + LINES < H ? y + LINES : H; if (y >= H) return;
        if (W == FW && H == FH) rows(y, y1, title, FW, FH); else rows(y, y1, title, W, H);
    }
}
static HOT void work_plain(int core) { share(core, false); }
static HOT void work_title(int core) { share(core, true); }
void fluid_frame(uint16_t* out, float dt, float calm, float curl, const look_t* look) {
    const int64_t start = plat_us(); lk = look; outp = out; kd = (int)(dt * 32768); f_dt = dt; f_calm = calm; f_curl = curl; line_at = 0;
    plat_both(look->mask ? work_title : work_plain); cur ^= 1;
    int16_t* t = u; u = un; un = t; t = v; v = vn; vn = t;
    stats.dye = (uint32_t)(plat_us() - start);
}
