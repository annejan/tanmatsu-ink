// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Free play. The keyboard lies over the tray: each key of its four rows pours ink at its own place and plays
// a note, or writes a letter in ink. A rod stirs, pours, shoots and whirls; a comb goes through all of it. The tray can lean (indigo and crimson are heavier than water,
// gold is lighter) and turn. When nobody does anything for a while, the tray plays by itself.
#include "play.h"
#include <stdio.h>

uint8_t play_opt[OPTIONS] = {[O_TILT] = 1, [O_MUSIC] = 1, [O_FADE] = 1, [O_WATER] = 1, [O_ALONE] = 1};
int play_page; uint32_t play_led[6];
uint16_t* play_print; int play_print_w, play_print_h; volatile bool play_print_busy;
static const struct { const char* name; uint8_t many; const char* is[6]; } opts[OPTIONS] = {
    [O_KEYS] = {"KEYS POUR", 6, {"ALL IN TURN", "INK 1", "INK 2", "INK 3", "WATER", "WORDS"}}, [O_PAPER] = {"PAPER", 2, {"DAY", "NIGHT"}},
    [O_INKS] = {"INKS", SETS, {"THE FILM", "SUMI", "GARDEN", "PRINTER"}}, [O_MIRROR] = {"MIRROR", 3, {"OFF", "TWO", "FOUR"}},
    [O_TILT] = {"TILT", 3, {"OFF", "FROM HERE", "GRAVITY"}}, [O_MUSIC] = {"MUSIC", 4, {"OFF", "SLOW", "GROOVE", "NIGHT"}}, [O_LOOP] = {"LOOP", 2, {"OFF", "ON"}},
    [O_LETTERS] = {"LETTERS", 2, {"OFF", "ON"}}, [O_FADE] = {"INK FADES", 3, {"NEVER", "SLOWLY", "FAST"}}, [O_WATER] = {"WATER", 3, {"HONEY", "CALM", "WILD"}},
    [O_ALONE] = {"PLAYS ALONE", 2, {"OFF", "AFTER 25 S"}}, [O_SIZE] = {"SIZE", 2, {"400X240", "320X192 FAST"}}, [O_EMPTY] = {"EMPTY THE TRAY", 1, {"PRESS RIGHT"}},
};
static const char* const help[] = {
    "LETTERS DIGITS: INK AND A NOTE THERE", "TAB: THEIR INK OR WORDS   CTRL: LOOP", "ARROWS: STIR WITH THE ROD", "SPACE BARS: POUR INK 1 2 3 AT THE ROD", "BACKSPACE: WATER   ENTER: JET", "ALT LEFT RIGHT: WHIRL   SHIFT: COMB",
    "LEFT OF 1: EMPTY THE TRAY", "BACKSLASH: PRINT TO THE SD CARD", "TILT TURN SHAKE THE BADGE", "F1 FILM  F2 NIGHT  F3 TILT  F4 MUSIC", "F5 LETTERS   F6 OPTIONS", "PAD: STICKS  A B X Y  TRIGGERS", "MOUSE: BUTTONS POUR  WHEEL WHIRLS"};
static const char* const hints[] = {"PRESS ANY LETTER", "ARROWS AND A SPACE BAR: DRAW", "TILT OR SHAKE THE BADGE", "SHIFT: COMB   F6: ALL KEYS AND OPTIONS"};
#define HINTS 4
static const float weight[INKS] = {1, .5f, -.6f};
static const uint8_t scale[5] = {0, 3, 5, 7, 10};       // D F G A C: fits each chord of the song

typedef struct { float x, y, age, size; int8_t ink; uint8_t on, held, row, col; } pour_t;
#define POURS 16
static pour_t pours[POURS];
typedef struct { uint8_t step, row, col, ink, life; int born; } event_t;     // the loop: what was played, on which sixteenth
#define EVENTS 48
static event_t events[EVENTS]; static int steps, at_step, event_at;
static float x_, y_, vx_, vy_, dir_x, dir_y, idle, since, alone, flash, fade, spun, lean0_x, lean0_y, at_x, at_y, led[6], hint, said, comb_x, pale; static int turn_, line, last_ink, hint_at, drops, comb, pen; static bool zero, knock, shown, ask; static int8_t led_ink[6]; static char say[40];
static uint8_t* none;       // a mask with nothing in it: the way to let ink fade
static float rnd(void) { static uint32_t s = 1; s = s * 1664525u + 1013904223u; return (s >> 8) / 16777216.0f; }
static float clampf(float a, float lo, float hi) { return a < lo ? lo : a > hi ? hi : a; }

bool play_init(void) { none = plat_big(FW * FH); play_print = plat_big(FW * FH * 2); return none && play_print; }
static void walls(void) { fluid_walls(play_opt[O_LETTERS] ? ink_title() : NULL); }
static void clean(void) { memset(pours, 0, sizeof pours); memset(events, 0, sizeof events); drops = 0; pen = 0; spun = 0; }
void play_start(void) {
    clean(); memset(led, 0, sizeof led); x_ = FW / 2; y_ = FH / 2; vx_ = vy_ = 0; dir_x = 1; dir_y = 0; idle = alone = flash = fade = said = pale = 0; since = 9; hint = 9; hint_at = 0; drops = 9; comb = 0; zero = true; knock = shown = ask = false; play_page = 0; at_step = -1; steps = 0;
    ink_set(play_opt[O_INKS]); walls(); synth_play(play_opt[O_MUSIC]);
}
void play_say(const char* s) { snprintf(say, sizeof say, "%s", s); said = 1.8f; }
void play_option(int which, int by) {
    play_opt[which] = (uint8_t)((play_opt[which] + opts[which].many + by) % opts[which].many); idle = 0;
    switch (which) {
        case O_KEYS: pen = 0; break;
        case O_PAPER: since = 0; break;
        case O_INKS: ink_set(play_opt[O_INKS]); break;
        case O_TILT: zero = true; break;
        case O_MUSIC: synth_play(play_opt[O_MUSIC]); break;
        case O_LOOP: memset(events, 0, sizeof events); break;
        case O_LETTERS: walls(); break;
        case O_SIZE: ink_size(play_opt[O_SIZE] ? 320 : FW, play_opt[O_SIZE] ? 192 : FH); ink_set(play_opt[O_INKS]); walls(); clean(); break;
        case O_EMPTY: fluid_reset(); walls(); clean(); break;
        default: break;
    }
    if (by && !play_page) { char s[40]; if (which == O_EMPTY) play_say("A CLEAN TRAY"); else { snprintf(s, sizeof s, "%s: %s", opts[which].name, opts[which].is[play_opt[which]]); play_say(s); } }
}
void play_option_check(int which) { if (play_opt[which] >= opts[which].many) play_opt[which] = 0; }
void play_menu(int down, int by) {
    idle = 0; if (play_page != 1) return;
    line = (line + OPTIONS + down) % OPTIONS; if (by) play_option(line, by);
}

// ---- the mirror: what the hands do also happens on the other side, or in all four quarters ----
#define EACH(body) for (int m = 0, many = play_opt[O_MIRROR] == 2 ? 4 : play_opt[O_MIRROR] ? 2 : 1; m < many; m++) { const bool fx = m & 1, fy = m & 2; const float X = fx ? FW - x : x, Y = fy ? FH - y : y; (void)fx; (void)fy; body }
static void dye(float x, float y, float r, int ink) { EACH(fluid_dye(X, Y, r, ink < INKS ? ink : -1);) }
static void source(float x, float y, float r, float rate) { EACH(fluid_source(X, Y, r, rate);) }
static void push(float x, float y, float r, float vx, float vy, float k) { EACH(fluid_push(X, Y, r, fx ? -vx : vx, fy ? -vy : vy, k);) }
static void whirl(float x, float y, float r, float speed, float k) { EACH(fluid_whirl(X, Y, r, fx != fy ? -speed : speed, k);) }

static void glow(float x, int ink) { const int i = (int)clampf(x * 6 / FW, 0, 5); led[i] = 1; led_ink[i] = (int8_t)ink; flash = 1; }
static pour_t* pour(float x, float y, int ink, float size) {      // none free: the oldest one. With a mirror each is two or four, so there are fewer
    const int room = play_opt[O_MIRROR] == 2 ? 5 : play_opt[O_MIRROR] ? 9 : POURS; pour_t* p = pours;
    for (int i = 0; i < room; i++) { if (!pours[i].on) { p = &pours[i]; break; } if (pours[i].age > p->age) p = &pours[i]; }
    *p = (pour_t){.x = x, .y = y, .size = size, .ink = (int8_t)ink, .on = 1}; glow(x, ink); if (ink < INKS) drops++;
    return p;
}
static int next_ink(void) {     // clear water does nothing in a clean tray, so the first few are ink
    if (play_opt[O_KEYS] && play_opt[O_KEYS] < KEYS_WRITE) return play_opt[O_KEYS] - 1;
    const int k = turn_, all = play_opt[O_KEYS] == KEYS_WRITE || drops < 5 ? INKS : INKS + 1; turn_ = (turn_ + 1) % (INKS + 1); return k < all ? k : (turn_ = 1, 0);
}
static void sing(int deg, int ink, float x) { synth_key(50 + 12 * (deg / 5) + scale[deg % 5], ink, clampf(x / (FW / 2) - 1, -1, 1)); }
static pour_t* key_pour(int row, int col, int ink, float size) {
    static const float in[4] = {0, .5f, .75f, 1.25f}; const float x = (col + .7f + in[row & 3]) * FW / 13.4f, y = 32 + 58 * (row & 3);
    sing(col + (3 - (row & 3)) * 3, ink, x); return pour(x, y, ink, size);
}
static void next_hint(int from) { if (hint_at == from && hint > 1.2f) hint = 1.2f; }

// ---- words in ink: the 3x5 letters as round spots that run together ----
#define PENS 27                 // three lines of nine
static const uint16_t font[128];
bool play_writes(void) { return play_opt[O_KEYS] == KEYS_WRITE && !play_page; }
static void letter(int at, char c, int ink) {
    const unsigned g = (unsigned char)c < 128 ? font[(unsigned char)c] : 0; const float x0 = 27 + (at % 9) * 41.5f, y0 = 28 + (at / 9) * 74, s = 12; 
    // M, N and W need slanted strokes: in 3x5 points an M is an H. From, by way of, to: in points
    static const struct { char c; uint8_t p[6]; } slant[3] = {{'M', {0, 0, 1, 2, 2, 0}}, {'N', {0, 0, 1, 2, 2, 4}}, {'W', {0, 4, 1, 2, 2, 4}}};
    for (int k = 0; k < 3; k++) if (slant[k].c == c) {
        const uint8_t* p = slant[k].p;
        for (int i = 0; i <= 8; i++) { fluid_dye(x0, y0 + i * s / 2, 6, ink); fluid_dye(x0 + 2 * s, y0 + i * s / 2, 6, ink); }
        for (int j = 0; j < 4; j += 2) for (int i = 0; i <= 4; i++) fluid_dye(x0 + (p[j] + (p[j + 2] - p[j]) * i / 4.0f) * s, y0 + (p[j + 1] + (p[j + 3] - p[j + 1]) * i / 4.0f) * s, 5, ink);
        return;
    }
#define ON(q, r) ((q) >= 0 && (q) < 3 && (r) < 5 && (g >> ((4 - (r)) * 3 + 2 - (q)) & 1))
    for (int r = 0; r < 5; r++) for (int q = 0; q < 3; q++) if (ON(q, r)) {
        const float x = x0 + q * s, y = y0 + r * s; fluid_dye(x, y, 6.5f, ink); if (ON(q + 1, r)) fluid_dye(x + s / 2, y, 6.5f, ink);
        if (ON(q, r + 1)) fluid_dye(x, y + s / 2, 6.5f, ink);
        if (ON(q + 1, r + 1) && !ON(q + 1, r) && !ON(q, r + 1)) fluid_dye(x + s / 2, y + s / 2, 6.5f, ink);
        if (ON(q - 1, r + 1) && !ON(q - 1, r) && !ON(q, r + 1)) fluid_dye(x - s / 2, y + s / 2, 6.5f, ink);
    }
#undef ON
}
void play_type(char c) {
    idle = 0;
    if (c == '\n') pen = (pen / 9 + 1) * 9 % PENS;
    else if (c == '\b') { if (pen > 0) pen--; const float x = 39 + (pen % 9) * 41.5f, y = 52 + (pen / 9) * 74; for (int i = -1; i < 2; i++) fluid_dye(x, y + i * 18, 24, -1); sing(4, WATER, x); }
    else { if (c != ' ') { const int ink = next_ink(); letter(pen, c, ink); const float x = 39 + (pen % 9) * 41.5f; sing(5 + pen % 9 + (2 - pen / 9) * 2, ink, x); glow(x, ink); drops++; } pen = (pen + 1) % PENS; }
}
void play_key(int row, int col, bool down) {
    if (!down) { for (int i = 0; i < POURS; i++) if (pours[i].held && pours[i].row == row && pours[i].col == col) pours[i].held = 0; return; }
    idle = 0; next_hint(0);
    if (play_writes()) { static const char* const keys[4] = {"1234567890-", "QWERTYUIOP", "ASDFGHJKL", "ZXCVBNM ./"}; if (col < (int)strlen(keys[row & 3])) play_type(keys[row & 3][col]); return; }
    const int ink = next_ink(); pour_t* p = key_pour(row, col, ink, 1); p->held = 1; p->row = (uint8_t)row; p->col = (uint8_t)col;
    if (play_opt[O_LOOP]) { events[event_at] = (event_t){.step = (uint8_t)((synth_now() + 1) / 2 % 64), .row = (uint8_t)row, .col = (uint8_t)col, .ink = (uint8_t)ink, .life = 5, .born = steps}; event_at = (event_at + 1) % EVENTS; }
}
void play_shake(void) { knock = true; }
void play_comb(int way) { if (!comb) { comb = way; comb_x = way > 0 ? 4 : FW - 4; idle = 0; next_hint(3); } }
void play_ask_print(void) { if (play_print_busy) play_say("STILL AT THE LAST ONE"); else ask = true; }

// ---- what lies over the picture ----
// a row in 3 bits, the top row first
static const uint16_t font[128] = {['0'] = 075557, ['1'] = 026227, ['2'] = 071747, ['3'] = 071717, ['4'] = 055711, ['5'] = 074717, ['6'] = 074757, ['7'] = 071222, ['8'] = 075757, ['9'] = 075717, ['.'] = 000002, [':'] = 002020, ['/'] = 011244, ['-'] = 000700, ['<'] = 012421, ['>'] = 042124,
    ['A'] = 025755, ['B'] = 065656, ['C'] = 034443, ['D'] = 065556, ['E'] = 074647, ['F'] = 074644, ['G'] = 034553, ['H'] = 055755, ['I'] = 072227, ['J'] = 011152, ['K'] = 055655, ['L'] = 044447, ['M'] = 057755, ['N'] = 065555, ['O'] = 025552, ['P'] = 065644, ['Q'] = 025563, ['R'] = 065655, ['S'] = 034216, ['T'] = 072222, ['U'] = 055557, ['V'] = 055552, ['W'] = 055775, ['X'] = 055255, ['Y'] = 055222, ['Z'] = 071247};
static void dot(uint16_t* pic, int w, int h, int x, int y, uint16_t c) { if (x >= 0 && x < w && y >= 0 && y < h) pic[y * w + x] = c; }
void ink_text(uint16_t* pic, int w, int h, int x, int y, uint16_t c, const char* s) {
    for (; *s; s++, x += 8) { const unsigned g = (unsigned char)*s < 128 ? font[(unsigned char)*s] : 0; for (int r = 0; r < 5; r++) for (int q = 0; q < 3; q++) if (g >> ((4 - r) * 3 + 2 - q) & 1) for (int j = 0; j < 4; j++) dot(pic, w, h, x + q * 2 + (j & 1), y + r * 2 + (j >> 1), c); }
}
static void box(uint16_t* pic, int x0, int y0, int x1, int y1) { for (int y = y0 < 0 ? 0 : y0; y < y1 && y < pic_h; y++) for (int x = x0 < 0 ? 0 : x0; x < x1 && x < pic_w; x++) pic[y * pic_w + x] = PAPER; }
static void ring(uint16_t* out, float r, uint16_t c) { const float s = (float)pic_w / FW; for (int i = 0; i < 28; i++) { const float a = i * 2 * PI / 28; dot(out, pic_w, pic_h, (int)(x_ * s + r * cosf(a)), (int)(y_ * s + r * sinf(a)), c); } }
static uint16_t rgb565(uint32_t c) { return (uint16_t)((c >> 8 & 0xf800) | (c >> 5 & 0x07e0) | (c >> 3 & 0x1f)); }
static void bottom(uint16_t* out, const char* s, uint16_t c) { const int n = (int)strlen(s) * 8, x = (pic_w - n) / 2; box(out, x - 7, pic_h - 22, x + n + 5, pic_h - 4); ink_text(out, pic_w, pic_h, x, pic_h - 18, c, s); }
static void over(uint16_t* out, const hand_t* h) {
    const int W = pic_w, H = pic_h, tall = H < FH ? 12 : 15;
    if (shown) {
        ring(out, 6, play_opt[O_PAPER] ? 0xffff : INDIGO); ring(out, 7, play_opt[O_PAPER] ? 0x0000 : 0xffff);
        if (h->pour | (h->jet > .1f)) for (int j = -2; j < 3; j++) for (int i = -2; i < 3; i++) dot(out, W, H, (int)(x_ * W / FW) + i, (int)(y_ * H / FH) + j, rgb565(ink_light(last_ink)));
    }
    if (play_writes() && !(steps & 4)) { const int x = (int)((21 + (pen % 9) * 41.5f) * W / FW), y = (28 + pen / 9 * 74 + 60) * H / FH; for (int i = 0; i < 32 * W / FW; i++) for (int j = 0; j < 2; j++) dot(out, W, H, x + i, y + j, play_opt[O_PAPER] ? 0xffff : INDIGO); }
    if (play_page == 1) {
        const int x = (W - 280) / 2, y = (H - (OPTIONS * tall + 30)) / 2; box(out, x, y, x + 280, y + OPTIONS * tall + 30); ink_text(out, W, H, x + 10, y + 7, RUST, "OPTIONS      F6: KEYS  ESC: BACK");
        for (int i = 0; i < OPTIONS; i++) {
            const int yy = y + 25 + i * tall; const uint16_t c = i == line ? CRIMSON : INDIGO; if (i == line) ink_text(out, W, H, x + 10, yy, c, ">");
            ink_text(out, W, H, x + 26, yy, c, opts[i].name); ink_text(out, W, H, x + 154, yy, c, opts[i].is[play_opt[i]]);
        }
    } else if (play_page == 2) {
        const int many = sizeof help / sizeof help[0], x = (W - 312) / 2, y = (H - (many * tall + 28)) / 2; box(out, x, y, x + 312, y + many * tall + 28); ink_text(out, W, H, x + 8, y + 7, RUST, "KEYS           ESC: BACK TO THE INK");
        for (int i = 0; i < many; i++) ink_text(out, W, H, x + 8, y + 24 + i * tall, INDIGO, help[i]);
    } else if (said > 0) bottom(out, say, CRIMSON);
    else if (hint_at < HINTS) bottom(out, hints[hint_at], INDIGO);
}

void play_frame(uint16_t* out, float dt, const hand_t* h) {
    dt = clampf(dt, 1e-3f, 1 / 15.0f); since += dt; idle += dt; if (!play_page) { said -= dt; if ((hint -= dt) < 0 && hint_at < HINTS) { hint_at++; hint = 9; } }
    const float pull = 1 - expf(-dt * 25);
    // the rod: it goes where the stick says, or as far as the mouse went
    const bool busy = play_page == 0; const float mx = busy ? h->move_x : 0, my = busy ? h->move_y : 0, k = 1 - expf(-dt * 9), len = sqrtf(mx * mx + my * my), top = 300 / (len > 1 ? len : 1);
    vx_ += (mx * top - vx_) * k; vy_ += (my * top - vy_) * k; if (len == 0 && vx_ * vx_ + vy_ * vy_ < 25) vx_ = vy_ = 0;
    const float was_x = x_, was_y = y_; x_ = clampf(x_ + vx_ * dt + (busy ? h->go_x : 0), 6, FW - 6); y_ = clampf(y_ + vy_ * dt + (busy ? h->go_y : 0), 6, FH - 6);
    const float dx = x_ - was_x, dy = y_ - was_y, far = sqrtf(dx * dx + dy * dy), speed = far / dt; const uint8_t pouring = busy ? h->pour : 0;
    if (far > .3f) { dir_x = dx / far; dir_y = dy / far; const float s = speed > 900 ? 900 / speed : 1; push(x_, y_, 12, dx / dt * s, dy / dt * s, pull); }
    if (far > .3f || pouring || h->jet > .1f || h->whirl != 0) { idle = 0; shown = true; if (pouring && far > .3f) next_hint(1); }
    if (!busy || h->push_x != 0 || h->push_y != 0) idle = 0;       // somebody reads the options, or leans the tray with the stick
    if (idle > 3) shown = false;
    static uint8_t poured; static float beat;       // a note when it starts, and one now and then while it goes on
    for (int i = 0; i < 4; i++) if (pouring >> i & 1) {
        last_ink = i; const float r = speed > 40 ? 5 : 9; const int n = (int)(far / 2) + 1;
        if (speed < 200) source(x_, y_, 12, 9000 * (1 - speed / 200));
        for (int j = 1; j <= n; j++) dye(was_x + dx * j / n, was_y + dy * j / n, r, i);
        if (!(poured >> i & 1) || (beat += dt) > BEAT / 2) { beat = 0; sing((int)(x_ * 10 / FW) + (int)((FH - y_) * 6 / FH), i, x_); glow(x_, i); if (i < INKS) drops++; }
    }
    poured = pouring;
    if (busy && h->jet > .1f) { push(x_ + dir_x * 8, y_ + dir_y * 8, 10, dir_x * 420 * h->jet, dir_y * 420 * h->jet, .9f); dye(x_ + dir_x * 4, y_ + dir_y * 4, 6, last_ink); }
    if (busy && h->whirl != 0) whirl(x_, y_, 34, 260 * h->whirl, 1 - expf(-dt * 8));
    // the comb: seven teeth from one side to the other in about a second, and a run of notes
    if (comb) {
        const float to = comb_x + comb * 420 * dt; for (int half = 0; half < 2; half++) for (int i = 0; i < 7; i++) fluid_push(half ? to : (comb_x + to) / 2, 17 + i * 34.3f, 7, comb * 420, 0, 1 - expf(-dt * 20));
        if ((int)(comb_x * 7 / FW) != (int)(to * 7 / FW)) { sing(6 + (int)(clampf(to, 0, FW - 1) * 7 / FW), 1, clampf(to, 0, FW)); glow(clampf(to, 0, FW), last_ink); }
        comb_x = to; idle = 0; if (to < 0 || to > FW) comb = 0;
    }
    // the song's sixteenths that went by: the loop plays again what was played on them, a little less each time
    { const int now = synth_now() / 2; int gone = at_step < 0 ? 0 : (now - at_step + 64) % 64; if (gone > 16) gone = 0;
      for (int g = 1; g <= gone; g++) {
          const int s = (at_step + g) % 64; steps++; int few = 0;
          for (int i = 0; i < EVENTS && play_opt[O_LOOP]; i++) { event_t* e = &events[i]; if (e->life && e->step == s && steps - e->born > 24 && few < 4) { few++; e->life--; key_pour(e->row, e->col, e->ink, .35f + .13f * e->life); idle = 0; } }
          if (play_opt[O_MUSIC] && !(s & 3)) { if (flash < .55f) flash = .55f; for (int i = 0; i < 6; i++) if (led[i] < .3f) { led[i] = .3f; led_ink[i] = (int8_t)(s / 4 % INKS); } }     // the beat, in the light
      }
      at_step = now; }
    // the keys' ink: a drop at least, more while the key is down, then a trickle. 30 s: a release that got lost
    for (int i = 0; i < POURS; i++) {
        pour_t* p = &pours[i]; if (!p->on) continue;
        p->age += dt; if (p->age > 30 || (!p->held && p->age > .3f)) { p->on = p->held = 0; continue; }
        source(p->x, p->y, 12, (p->age < .3f ? 7000 : p->age < 1.6f ? 3500 : 900) * p->size); dye(p->x, p->y, 9 * sqrtf(p->size), p->ink);
    }
    // nobody there: a drop on each second beat, and now and then a whirl
    if (play_opt[O_ALONE] && idle > 25) { alone += dt; if (alone > 2 * BEAT) { alone = 0; const int ink = (int)(rnd() * 4); const float x = 40 + 320 * rnd(), y = 35 + 170 * rnd(); pour(x, y, ink, 1); if (play_opt[O_MUSIC]) sing(3 + (int)(x * 10 / FW), ink, x); if (rnd() < .5f) whirl(FW - x, FH - y, 50, rnd() < .5f ? -260 : 260, .8f); } }
    // the tray leans, turns, or gets a knock
    if (zero) { lean0_x = play_opt[O_TILT] == 2 ? 0 : h->lean_x; lean0_y = play_opt[O_TILT] == 2 ? 0 : h->lean_y; zero = false; at_x = h->lean_x; at_y = h->lean_y; }
    if (play_opt[O_TILT] == 1) { const float k0 = 1 - expf(-dt / 15); lean0_x += (h->lean_x - lean0_x) * k0; lean0_y += (h->lean_y - lean0_y) * k0; }      // "here" follows slowly: a badge that is put down comes to rest
    if ((h->lean_x - at_x) * (h->lean_x - at_x) + (h->lean_y - at_y) * (h->lean_y - at_y) > 4) { at_x = h->lean_x; at_y = h->lean_y; idle = 0; next_hint(2); }       // a change counts as somebody there, a badge that stands at an angle does not
    float lx = play_opt[O_TILT] ? h->lean_x - lean0_x : 0, ly = play_opt[O_TILT] ? h->lean_y - lean0_y : 0; if (lx * lx + ly * ly < .7f * .7f) lx = ly = 0;       // a hand is never quite still, and water at rest should be
    lx = clampf(lx, -14, 14) + 10 * h->push_x; ly = clampf(ly, -14, 14) + 10 * h->push_y; fluid_lean(lx * 34, ly * 34, weight);
    const float spin = play_opt[O_TILT] ? clampf(h->spin, -12, 12) : 0; if (fabsf(spin - spun) > .25f || (spin == 0 && spun != 0)) { fluid_turn((spin - spun) * .8f); if (fabsf(spin) > 1) idle = 0; spun = spin; }
    if (knock) { knock = false; next_hint(2); if (play_opt[O_TILT]) { idle = 0; for (int i = 0; i < 5; i++) fluid_whirl(50 + 300 * rnd(), 40 + 160 * rnd(), 40, rnd() < .5f ? -420 : 420, .9f); flash = 1; } }

    flash *= expf(-dt * 6); const bool night = play_opt[O_PAPER]; look_t* look = ink_look(night, since < 2 ? expf(-since * 4) : 0, night ? flash * .35f : 0);
    static const float per[3] = {0, 7, 28}; fade += per[play_opt[O_FADE]] * (night ? .6f : 1) * dt;         // a step of 1 in 255 off all ink, now and then: 36 s, 9 s
    int keep = 32768; if (fade >= 1) { fade -= 1; if (fade > 1) fade = 1; keep = 32640; }
    if (pale > 0) { pale -= dt; keep = (int)(32768 * expf(-dt * 1.5f)); }       // a print took some of the ink
    look->mask = play_opt[O_LETTERS] ? ink_title() : keep < 32768 ? none : NULL; look->keep = keep; look->fill = play_opt[O_LETTERS] ? (int)(256 * (1 - expf(-dt * 3))) : 0;
    static const float calm[3] = {4, .45f, .12f}, curl[3] = {0, .6f, 1.1f}; fluid_frame(out, dt, calm[play_opt[O_WATER]], curl[play_opt[O_WATER]], look);
    if (ask) {      // the paper goes on the ink and comes off again
        ask = false; play_print_w = pic_w; play_print_h = pic_h; memcpy(play_print, out, (size_t)(pic_w * pic_h) * 2); play_print_busy = true; since = 0; pale = .4f; idle = 0;
        for (int i = 0; i < 6; i++) { led[i] = 1; led_ink[i] = WATER; } sing(12, 2, FW / 3); sing(14, 2, FW * 2 / 3);
    }
    over(out, h);
    for (int i = 0; i < 6; i++) {
        led[i] *= expf(-dt * 4); const uint32_t c = ink_light(led_ink[i]); const int v = led[i] < .03f ? 0 : (int)(led[i] * 60);
        play_led[i] = ((c >> 16 & 255) * v >> 8) << 16 | ((c >> 8 & 255) * v >> 8) << 8 | ((c & 255) * v >> 8);
    }
}
