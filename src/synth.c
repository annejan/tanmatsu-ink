// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// The music: 24 bars at 96 beats a minute, made a sample at a time. Eight voices of two sine waves each
// (one bends the other: an electric piano, a bass, a lead, a bell, an arpeggio), a kick, a snare, a hat,
// noise for the build-up and the crash, and an echo that goes from side to side.
// The chords are Dm9, G13, Cmaj9 and Am11, a bar each. The sixteenths swing a little.
#include "ink.h"

#define SINES 2048
#define SWING .2f
enum { EP, LEAD = 4, BELL, ARP, BASS, HAND, VOICES = HAND + 5 };       // HAND: the notes that a player plays
typedef struct { uint32_t pc, ic, pm, im; float amp, dec, rise, idx, idec, floor, l, r, send; int up; float dl, dr; } voice_t;       // dl, dr: from the old pan to the new one, for a hand's note on a voice that still sounds
static voice_t voice[VOICES];
static float sine[SINES], hz[128];
static struct { uint32_t ph; float sweep, amp; } kick;
static float snare, snare_tone, hat, crash, riser, riser_to, was;
static uint32_t snare_ph, seed;
static int16_t* echo[2]; static int echo_len, echo_cap, echo_at;
static int rate, step; static long at, next;
static volatile int want, half; static int song; static long began;      // song: -1 is the film's; half: the half sixteenth that sounds now, 0 to 127
int synth_now(void) { return half; }
static struct { uint8_t midi, kind; float pan; } keys[16]; static volatile uint32_t key_in; static uint32_t key_out; static int hand;
void synth_play(int s) { want = s; }
void synth_key(int midi, int kind, float pan) { const uint32_t i = key_in; keys[i & 15].midi = (uint8_t)midi; keys[i & 15].kind = (uint8_t)kind; keys[i & 15].pan = pan; __atomic_store_n(&key_in, i + 1, __ATOMIC_RELEASE); }

static void note(int k, int midi, float ratio, float amp, float secs, float idx, float floor, float isecs, float pan, float send) {
    voice_t* o = voice + k; o->ic = (uint32_t)(hz[midi] * 4294967296.0f / rate); o->im = (uint32_t)(hz[midi] * ratio * 4294967296.0f / rate);
    o->up = rate / 250; o->rise = (amp - o->amp) / o->up; o->dec = expf(-1 / (secs * rate));     // 4 ms to the new loudness: no click
    o->idx = idx - floor; o->floor = floor; o->idec = expf(-1 / (isecs * rate)); o->l = .5f - pan * .5f; o->r = .5f + pan * .5f; o->send = send;
}
static const uint8_t chord[4][4] = {{53, 57, 60, 64}, {53, 57, 59, 64}, {52, 55, 59, 62}, {55, 60, 62, 64}}, root[4] = {38, 43, 36, 45};
static const uint8_t tune[4][16] = {
    {76, 0, 0, 74, 0, 0, 72, 0, 0, 69, 0, 0, 72, 0, 0, 0}, {71, 0, 0, 69, 0, 0, 67, 0, 0, 64, 0, 0, 67, 0, 69, 0},
    {67, 0, 0, 71, 0, 0, 74, 0, 0, 76, 0, 0, 74, 0, 0, 0}, {72, 0, 0, 69, 0, 0, 67, 0, 0, 64, 0, 62, 0, 0, 64, 0}};
// What starts at a sixteenth. The parts are those of the film: drops, jets, stir, break, night, title.
static void tick(int s) {
    const int bar = s / 16, q = s & 15, part = bar / 4, c = bar == 23 ? 2 : bar & 3; if (bar >= 24) return;
    const bool groove = part == 1 || part == 2 || part == 4;
    if (bar < 23 && (q == 0 || (q == 10 && groove))) for (int i = 0; i < 4; i++) note(EP + i, chord[c][i], 1, q ? .1f : part == 3 ? .12f : .16f, q ? 1.0f : part == 3 ? 2.6f : 1.9f, 1.7f, .25f, .22f, (i - 1.5f) * .5f, .15f);
    if (bar == 22 && q == 0) for (int i = 0; i < 4; i++) voice[EP + i].dec = expf(-1 / (3.2f * rate));     // the last chord rings
    if (groove) {
        if (q == 0 || q == 8) note(BASS, root[c], 1, .5f, .5f, 1.9f, .9f, .12f, 0, 0);
        else if (q == 11) note(BASS, root[c] + 7, 1, .36f, .3f, 1.7f, .9f, .1f, 0, 0);
        else if (q == 6 && part != 1) note(BASS, root[c] + 12, 1, .32f, .2f, 1.7f, .9f, .1f, 0, 0);
        if (q == 0 || q == 10 || (q == 7 && part == 4)) { kick.ph = 0; kick.sweep = 115; kick.amp = q == 7 ? .5f : .95f; }
        if (q == 4 || q == 12) { snare = .5f; snare_tone = .35f; }
        if (part == 1 ? (q & 3) == 2 : true) hat = q & 1 ? .07f : .2f;
    } else if (q == 0 && part != 0) note(BASS, root[c], 1, part == 5 ? .42f : .3f, 1.3f, 1.6f, .8f, .2f, 0, 0);
    if (part == 5 && q == 0 && bar < 23) { kick.ph = 0; kick.sweep = 100; kick.amp = .7f; }
    if ((part == 2 || part == 4) && tune[c][q]) note(LEAD, tune[c][q], 2, .2f, .42f, 1.3f, .2f, .09f, .15f, .5f);
    if ((part == 0 || part == 5 || (part == 3 && bar < 15)) && (q == 0 || (q == 8 && part != 3)) && bar < 23) note(BELL, chord[c][q ? 1 : 3] + 12, 3.5f, .2f, 1.6f, 2.0f, .3f, .3f, q ? .4f : -.4f, .7f);
    if (part == 4) note(ARP, chord[c][(s * 3) & 3] + (s & 4 ? 24 : 12), 1, .085f, .13f, .9f, .1f, .05f, s & 1 ? .7f : -.7f, .4f);
    if (bar == 15) { riser_to = (q + 1) / 16.0f; if (q >= 8 && (q >= 12 || !(q & 1))) { snare = .15f + .035f * (q - 8); snare_tone = .1f; } }
    if (bar == 16 && q == 0) { riser_to = riser = 0; crash = .5f; }
    if (bar == 20 && q == 0) crash = .3f;
}

void synth_start(int r) {
    want = song = -1; key_out = key_in; hand = 0;
    rate = r; step = 0; at = next = 0; echo_len = (int)(.75f * BEAT * rate); echo_at = 0; seed = 1; was = 0;
    for (int i = 0; i < SINES; i++) sine[i] = sinf(i * 2 * PI / SINES);
    for (int i = 0; i < 128; i++) hz[i] = 440 * powf(2, (i - 69) / 12.0f);
    if (!echo_cap) { echo[0] = plat_fast((size_t)echo_len * 2); echo[1] = plat_fast((size_t)echo_len * 2); echo_cap = echo[0] && echo[1] ? echo_len : -1; }
    if (echo_len > echo_cap) echo_len = 0;      // no memory, or another rate than the first time: no echo
    for (int k = 0; k < 2 && echo_len; k++) memset(echo[k], 0, (size_t)echo_len * 2);
    memset(voice, 0, sizeof voice); memset(&kick, 0, sizeof kick); snare = snare_tone = hat = crash = riser = riser_to = 0; snare_ph = 0;
}

HOT void synth_fill(int16_t* out, int frames) {
    const float per = 4294967296.0f / rate, fast = expf(-1 / (.035f * rate)), kdec = expf(-1 / (.13f * rate)), sdec = expf(-1 / (.07f * rate)), tdec = expf(-1 / (.04f * rate)), hdec = expf(-1 / (.022f * rate)), cdec = expf(-1 / (.6f * rate));
    if (want >= 0 && song < 0) {
        // The film fades at the very end, but only on its way out: give what still sounds that loudness, or it comes back.
        const float t = at / (float)rate, f = t < T_END - 1.5f ? 1 : t < T_END ? (T_END - t) / 1.5f : 0;
        for (int k = 0; k < VOICES; k++) { voice[k].amp *= f; voice[k].rise *= f; }
        kick.amp *= f; snare *= f; snare_tone *= f; hat *= f; crash *= f;
        if (f < 1) for (int k = 0; k < 2; k++) for (int i = 0; i < echo_len; i++) echo[k][i] = (int16_t)(echo[k][i] * f);
        song = want; step = 0; at = next = began = 0; riser = riser_to = 0;
    }
    if (song >= 0 && step) half = (step - 1) * 2 + ((at - began) * 2 > next - began);
    for (const uint32_t in = __atomic_load_n(&key_in, __ATOMIC_ACQUIRE); key_out != in; key_out++) {
        static const float ratio[4] = {1, 2, 3.5f, .5f}, loud[4] = {.26f, .2f, .2f, .3f}, secs[4] = {.7f, .5f, 1.4f, .25f}, bend[4] = {1.9f, 1.3f, 2.0f, 3.0f};
        const int k = keys[key_out & 15].kind & 3; voice_t* o = voice + HAND + hand; const float ol = o->l, or = o->r;      // no click: the wave goes on where it is, and so does the pan
        o->pc += (uint32_t)(int32_t)(sine[o->pm >> 21] * (o->idx + o->floor) * 683565248.0f); o->pm = 0;
        note(HAND + hand, keys[key_out & 15].midi & 127, ratio[k], loud[k], secs[k], bend[k], .25f, k == 3 ? .05f : .25f, keys[key_out & 15].pan, .5f);
        o->dl = (o->l - ol) / o->up; o->dr = (o->r - or) / o->up; o->l = ol; o->r = or; hand = (hand + 1) % (VOICES - HAND);
    }
    for (int i = 0; i < frames; i++, at++) {
        if (song >= 0 && at >= next) {      // four bars go round, and the clock with them; another song starts at the next sixteenth
            static const uint8_t from[SONGS] = {0, 0, 8, 16};
            if (step == 64) { step = 0; at = next = 0; }
            if (song != want) song = want;
            if (song) tick(from[song] * 16 + step);
            step++; began = at; next = (long)((step * .25f + (step & 1 ? SWING * .25f : 0)) * BEAT * rate);
        }
        if (song < 0 && at >= next) { tick(step); step++; next = (long)((step * .25f + (step & 1 ? SWING * .25f : 0)) * BEAT * rate); }
        float l = 0, r = 0, e = 0;
        for (int k = 0; k < VOICES; k++) {
            voice_t* o = voice + k; if (o->up) { o->amp += o->rise; o->l += o->dl; o->r += o->dr; o->up--; } else if (o->amp < 1e-5f) continue; else o->amp *= o->dec;
            o->pm += o->im; o->pc += o->ic; o->idx *= o->idec;
            const float s = sine[(o->pc + (uint32_t)(int32_t)(sine[o->pm >> 21] * (o->idx + o->floor) * 683565248.0f)) >> 21] * o->amp;
            l += s * o->l; r += s * o->r; e += s * o->send;
        }
        seed = seed * 1664525u + 1013904223u; const float white = (int32_t)seed * (1 / 2147483648.0f), hiss = white - was; was = white;
        float mid = 0;
        if (kick.amp > 1e-4f) { kick.ph += (uint32_t)((46 + kick.sweep) * per); kick.sweep *= fast; kick.amp *= kdec; mid += sine[kick.ph >> 21] * kick.amp; }
        if (snare > 1e-4f) { snare_ph += (uint32_t)(185 * per); mid += (white * .6f + hiss * .4f) * snare + sine[snare_ph >> 21] * snare_tone; snare *= sdec; snare_tone *= tdec; }
        if (hat > 1e-4f) { mid += hiss * hat; hat *= hdec; }
        if (crash > 1e-4f) { mid += hiss * crash; e += hiss * crash * .3f; crash *= cdec; }
        riser += (riser_to - riser) * (4.0f / rate); if (riser > 1e-4f) mid += (white * (1 - riser) + hiss * riser) * riser * riser * .28f;
        // the echo: three sixteenths, left then right
        float el = 0, er = 0;
        if (echo_len) {
            el = echo[0][echo_at] * (1 / 32768.0f); er = echo[1][echo_at] * (1 / 32768.0f);
            float in = e + er * .45f; in = in > 1 ? 1 : in < -1 ? -1 : in; echo[0][echo_at] = (int16_t)(in * 32767); echo[1][echo_at] = (int16_t)(el * .8f * 32767);
            if (++echo_at >= echo_len) echo_at = 0;
        }
        l += mid * .5f + el * .6f; r += mid * .5f + er * .6f;
        const float t = at / (float)rate, fade = song < 0 && t > T_END - 1.5f ? (T_END - t) / 1.5f : 1, g = fade <= 0 ? 0 : .8f * fade;
        l *= g; r *= g; l = l > 1.5f ? 1.5f : l < -1.5f ? -1.5f : l; r = r > 1.5f ? 1.5f : r < -1.5f ? -1.5f : r;
        out[i * 2] = (int16_t)((l - l * l * l * (1 / 6.75f)) * 32000); out[i * 2 + 1] = (int16_t)((r - r * r * r * (1 / 6.75f)) * 32000);     // a soft ceiling
    }
}
