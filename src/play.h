// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Free play: what the hands do to the tray, and the options. No badge code: main/main.c turns keys, pads, mice
// and the motion sensor into a hand_t, desktop/main.c plays a script.
#pragma once
#include "ink.h"

#define WATER 3                 // where an ink is asked for: clear water
// What the hands do now. The rod is the place that moves; it always stirs.
typedef struct {
    float move_x, move_y;       // arrows, stick: -1 to 1
    float go_x, go_y;           // mouse: so far since the last picture, in the film's pixels
    uint8_t pour;               // at the rod, a bit each: ink 0, 1, 2, clear water
    float jet, whirl;           // at the rod: a jet the way it last went, 0 to 1; a whirl, -1 to 1 (over 0: clockwise)
    float lean_x, lean_y;       // which way is down in the picture's plane, m/s2
    float spin;                 // how fast the tray turns, clockwise, radians a second
    float push_x, push_y;       // the right stick leans the tray too: -1 to 1
} hand_t;

enum { O_KEYS, O_PAPER, O_INKS, O_MIRROR, O_TILT, O_MUSIC, O_LOOP, O_LETTERS, O_FADE, O_WATER, O_ALONE, O_SIZE, O_EMPTY, OPTIONS };
#define KEYS_WRITE 5            // a value of O_KEYS: the keys write
extern uint8_t play_opt[OPTIONS];
void play_option(int which, int by);        // the next (1) or the one before (-1)
void play_option_check(int which);          // a value that was stored: back in its range
extern int  play_page;                      // 0: the ink; 1: the options; 2: the keys
void play_menu(int down, int by);           // on page 1: another line, another value

bool play_init(void);
void play_start(void);                      // the tray stays as it is; the letters are walls no more
void play_key(int row, int col, bool down); // a key of the four rows (0: the digits): ink at that place in the tray, and a note
void play_shake(void);                      // the tray got a knock
bool play_writes(void);                     // the keys write now: the space bars, Backspace and Enter go to play_type
void play_type(char c);                     // ' ', '\b' or '\n'
void play_comb(int way);                    // pull a comb through the tray: -1 to the left, 1 to the right
void play_say(const char* s);               // a line at the bottom, for a moment
// A print: the next picture goes to *play_print without anything over it, and play_printed counts up. The buffer is
// the reader's until it sets play_print_busy back to false.
void play_ask_print(void);
extern uint16_t* play_print; extern int play_print_w, play_print_h; extern volatile bool play_print_busy;
void play_frame(uint16_t* out, float dt, const hand_t* hand);
extern uint32_t play_led[6];                // the LEDs, 0xrrggbb

// 3x5 letters at twice their size, 8 pixels apart, on a picture of w x h
void ink_text(uint16_t* pic, int w, int h, int x, int y, uint16_t c, const char* s);
#define PAPER 0xffdc
#define INDIGO 0x190b
#define CRIMSON 0xb8a5
#define RUST 0xa1a6
