// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Ink: coloured ink in a tray of water, moved by the music. The badge computes all of it: the water's
// flow, the ink, the paper and the music. This file is what the parts share.
#pragma once
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#ifdef ESP_PLATFORM
#include "esp_attr.h"
#define HOT IRAM_ATTR __attribute__((noinline))
#else
#define HOT __attribute__((noinline))
#endif
#define INLINE static inline __attribute__((always_inline))
// The film is laid out for 400x240: all places, sizes and speeds in ink.c and for fluid.c's calls are in
// those units. The picture is that size, or smaller in the same shape (a multiple of 4 each way): less sharp,
// and less work.
#define FW 400
#define FH 240
extern int pic_w, pic_h;                     // the picture's size now
#define PI 3.14159265f

// ---- the film's time: 96 beats a minute, so a bar is 2.5 seconds ----
#define BPM 96.0f
#define BEAT (60.0f / BPM)
#define BAR (4 * BEAT)
#define T_JETS (4 * BAR)        // 10 s: ink shoots in from the sides; the beat begins
#define T_STIR (8 * BAR)        // 20 s: a rod stirs a figure of eight
#define T_BREAK (12 * BAR)      // 30 s: the break: clear water opens holes, then all of it starts to turn
#define T_NIGHT (16 * BAR)      // 40 s: the drop: the paper goes black and the ink glows
#define T_TITLE (20 * BAR)      // 50 s: paper again; the ink settles into the title
#define T_END (24 * BAR)        // 60 s

// ---- what the PC and the badge each bring along ----
void*   plat_big(size_t size);               // zeroed; PSRAM on the badge
void*   plat_fast(size_t size);              // zeroed; internal RAM on the badge (PSRAM when that is full)
void    plat_both(void (*work)(int core));   // on both cores, and waits
int64_t plat_us(void);

// ---- the film (ink.c): init once, start, then a picture for each time ----
bool ink_init(void);
void ink_size(int w, int h);                 // between two films: FW x FH, or 320x192. Clear water after it.
void ink_start(void);                        // clear water again
void ink_frame(uint16_t* out, float t);      // pic_w x pic_h, RGB565. The water moves on from the last picture's time.
void ink_still(uint16_t* out);               // for a measurement: a picture in which nothing happens
typedef struct { uint32_t flow, dye, step[5]; } stats_t;      // microseconds of the last picture: the water's flow (on the second core, while the ink moves), and both together; step: the five steps of the flow
extern stats_t stats;

// ---- the water and the ink (fluid.c) ----
// Places and sizes are in the film's pixels (400x240), speeds in those a second.
#define INKS 3
#ifndef INK_BITS
#define INK_BITS 8              // of each ink's amount in a pixel
#endif
#define INK_FULL ((1 << INK_BITS) - 1)
// How ink becomes colour. Each ink's amount (0 to INK_FULL) gives three sums of 10 bits (red << 20, green << 10,
// blue); the paper's map (0 to 255) gives a fourth. The sum of the four, at most 1023, picks the red,
// green and blue of the pixel. So the same tables give ink that takes light away from paper, or ink that glows.
typedef struct {
    uint32_t ink[INKS][INK_FULL + 1], paper[256];
    uint16_t r[1024], g[1024], b[1024];      // already at their place in RGB565
    const uint8_t* mask;                     // the picture's size, 0 to 255, or NULL: where ink 0 gathers
    int keep, fill;                          // with a mask: what stays of all ink in a picture (of 32768), and how much of the mask fills up (of 256)
} look_t;
look_t* ink_look(bool night, float white, float gain);     // the colours for a picture outside the film: paper or night, how white, how much more glow
#define SETS 4
void ink_set(int set);                       // other inks, until ink_start; 0: the film's
uint32_t ink_light(int ink);                 // an ink's light, 0xrrggbb; 3: water
const uint8_t* ink_title(void);              // the title's letters, as a mask
bool fluid_init(void);
void fluid_size(int w, int h);               // sets pic_w and pic_h, makes the paper for them, and resets
void fluid_reset(void);
void fluid_walls(const uint8_t* mask);       // the picture's size, 0 to 255: a cell with a tenth of it covered is a wall. NULL: only the tray's edge
void fluid_dye(float x, float y, float r, int ink);                         // a round spot of this ink in place of what was there; ink -1: clear water
void fluid_push(float x, float y, float r, float vx, float vy, float k);    // pull the water's speed to (vx, vy); k: how much of the way, 0 to 1
void fluid_source(float x, float y, float r, float rate);                   // new liquid comes up here: pixels of area a second
void fluid_whirl(float x, float y, float r, float speed, float k);          // pull the water round this place; speed: at r, over 0 is clockwise
void fluid_turn(float by);                   // the tray turns clockwise by this much more, in radians a second: the water stays behind
void fluid_lean(float ax, float ay, const float* weight);   // the tray leans: how hard it pulls, in pixels/s2, on full ink of weight 1. weight: of each ink; under 0 it floats
// A picture: moves the ink with the water and gives it its colours, and works out the water's next speed.
// calm: how fast the water comes to rest, 1/s; curl: how much the whirls are kept up.
void fluid_frame(uint16_t* out, float dt, float calm, float curl, const look_t* look);
extern bool fluid_solo;                      // for a measurement: the second core leaves the ink to the first

// ---- the music (synth.c): the same for the same place in the film ----
void synth_start(int rate);
void synth_fill(int16_t* out, int frames);   // stereo
// Free play: after synth_play the film's song is over, and four bars of one of its parts go round (SONG_OFF: none).
// Both can be called while another task is in synth_fill.
enum { SONG_OFF, SONG_SLOW, SONG_GROOVE, SONG_NIGHT, SONGS };
void synth_play(int song);
int  synth_now(void);            // free play: which half of which sixteenth of the four bars sounds, 0 to 127
void synth_key(int midi, int kind, float pan);   // a note; kind: the sound of ink 0 to 2, or 3: water
