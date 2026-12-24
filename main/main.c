// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Ink on the badge: the film plays once, then the tray is yours: keys, tilt, a USB pad or mouse (src/play.c).
// A letter or a space bar goes there at any time. Esc shows a card with how fast each part of the film ran, and
// Esc again leaves; the same numbers go to the console and to /sd/ink/log.txt. On the card and in the film, F1 plays
// the film again and F2 plays it at 320x192, which is less sharp and half as fast again. The volume keys always work.
// The music is made in the sound's own task, at half the codec's rate, and the place it plays is the
// film's clock.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "../src/play.h"
#include "badge_hid_host.h"
#include "bsp/device.h"
#include "bsp/display.h"
#include "bsp/input.h"
#include "bsp/led.h"
#include "bsp/orientation.h"
#include "bsp/power.h"
#include "bsp/storage.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "tpk_audio.h"
#include "tpk_crashlog.h"
#include "tpk_display.h"
#include "tpk_sdlog.h"

static char const TAG[] = "ink";
#define DATA_DIR "/sd/ink"
#define RATE     (TPK_AUDIO_SAMPLE_RATE / 2)
#ifndef TEST
#define TEST     0      // 1: a run with no hands: 6 s of film, 30 s of free play by a script, then the launcher
#endif
#define BENCH    0      // 1: measure the memory and the ink pass before the film, to the console, and let the run at 320x192 follow by itself

// ---- what the film's code needs ----
void* plat_big(size_t n) { return heap_caps_aligned_calloc(128, 1, (n + 127) & ~(size_t)127, MALLOC_CAP_SPIRAM); }
void* plat_fast(size_t n) {
    void* p = heap_caps_aligned_calloc(64, 1, (n + 63) & ~(size_t)63, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!p) ESP_LOGW(TAG, "%u bytes did not fit in internal RAM: slower", (unsigned)n);
    return p ? p : plat_big(n);
}
int64_t plat_us(void) { return esp_timer_get_time(); }
static TaskHandle_t helper, film;
static void (*volatile job)(int);
static void helper_task(void* arg) {
    (void)arg;
    for (;;) { ulTaskNotifyTake(pdTRUE, portMAX_DELAY); job(1); xTaskNotifyGive(film); }
}
void plat_both(void (*work)(int)) { job = work; xTaskNotifyGive(helper); work(0); ulTaskNotifyTake(pdTRUE, portMAX_DELAY); }

// ---- the sound, which also keeps the time ----
static volatile bool     playing;
static volatile uint32_t pos;           // codec frames since the start
static volatile int64_t  pos_us;        // when the last block was asked for
static int16_t           blk[64 * 2], prev[2], cur[2];
static int               blk_at;
static bool              odd;
static void IRAM_ATTR fill(int16_t* out, int frames) {
    if (!playing) { memset(out, 0, (size_t)frames * 4); return; }
    pos_us = esp_timer_get_time();
    for (int i = 0; i < frames; i++, odd = !odd) {      // each made sample twice: first halfway from the one before
        if (odd) { out[i * 2] = cur[0]; out[i * 2 + 1] = cur[1]; continue; }
        if (blk_at == 64) { synth_fill(blk, 64); blk_at = 0; }
        prev[0] = cur[0]; prev[1] = cur[1]; cur[0] = blk[blk_at * 2]; cur[1] = blk[blk_at * 2 + 1]; blk_at++;
        out[i * 2] = (int16_t)((prev[0] + cur[0]) >> 1); out[i * 2 + 1] = (int16_t)((prev[1] + cur[1]) >> 1);
    }
    pos = pos + (uint32_t)frames;
}
static float film_time(void) {          // smooth between two blocks of sound, and never back
    static float was; uint32_t p; int64_t u; do { p = pos; u = pos_us; } while (p != pos);
    if (!playing) return was = 0;
    float ago = (esp_timer_get_time() - u) / 1e6f; if (ago > .012f) ago = .012f;
    float t = p / (float)TPK_AUDIO_SAMPLE_RATE - .035f + ago; if (t > was || t < was - 1) was = t;
    return was < 0 ? 0 : was;
}

// ---- the results ----
#define PARTS 6
static const char* const names[PARTS] = {"DROPS", "JETS", "STIR", "BREAK", "NIGHT", "TITLE"};
static struct { int n; int64_t us, flow, dye; uint32_t worst; } part[PARTS];
static int part_at(float t) { const int i = (int)(t / (4 * BAR)); return i < 0 ? 0 : i >= PARTS ? PARTS - 1 : i; }
static int film_w, film_h; static float film_secs, film_t; static bool logged;       // logged: the card's numbers are in the log
static void text(uint16_t* pic, int x, int y, uint16_t c, const char* s) { ink_text(pic, FW, FH, x, y, c, s); }
static void results(uint16_t* pic, float secs, bool log) {
    char l[64]; int all = 0; for (int i = 0; i < FW * FH; i++) pic[i] = PAPER;      // the card is always 400x240
    snprintf(l, sizeof l, "INK   %dX%d", film_w, film_h); text(pic, 8, 8, INDIGO, l); text(pic, 8, 34, RUST, "PART    FPS WORST  FLOW   ALL");
    if (log) ESP_LOGI(TAG, "RESULT part fps worst_ms flow_ms all_ms (%dx%d)", film_w, film_h);
    for (int i = 0; i < PARTS; i++) {
        if (!part[i].n) continue;
        const float n = part[i].n * 1e3f; all += part[i].n;
        snprintf(l, sizeof l, "%-5s %5.1f %5.1f %5.1f %5.1f", names[i], part[i].n * 1e6f / part[i].us, part[i].worst / 1e3f, part[i].flow / n, part[i].dye / n);
        text(pic, 8, 52 + i * 16, INDIGO, l); if (log) ESP_LOGI(TAG, "RESULT %s", l);
    }
    snprintf(l, sizeof l, "ALL   %5.1f   THE REST IS MS", secs > 0 ? all / secs : 0.0f); text(pic, 8, 160, CRIMSON, l); if (log) ESP_LOGI(TAG, "RESULT ALL %.1f fps, %d pictures", secs > 0 ? all / secs : 0.0f, all);
    text(pic, 8, 184, CRIMSON, "SPACE: PLAY WITH THE INK"); text(pic, 8, 200, RUST, "F1: THE FILM     F2: AT 320X192 - FASTER"); text(pic, 8, 216, RUST, "ESC: LAUNCHER    LOG: SD /INK/LOG.TXT"); if (log) tpk_sdlog_sync();
}
static void lights(float t) {           // the six LEDs on the beat, in the three inks' colours; out before the beat begins and in the break
    static const uint8_t ink[3][3] = {{10, 22, 60}, {60, 6, 16}, {60, 34, 3}}; static uint32_t was = 1;
    const bool on = (t >= T_JETS && t < T_BREAK) || (t >= T_NIGHT && t < T_TITLE); const int v = on ? (int)(expf(-fmodf(t, BEAT) * 7) * 64) : 0; const uint8_t* k = ink[(int)(t / BEAT) % 3];
    const uint32_t c = (uint32_t)(k[0] * v >> 6) << 16 | (uint32_t)(k[1] * v >> 6) << 8 | (uint32_t)(k[2] * v >> 6);
    if (c == was) return;
    was = c; for (int i = 0; i < 6; i++) bsp_led_set_pixel((uint32_t)i, c);
    bsp_led_send();
}
// ---- the motion sensor and, in free play, the LEDs: from a task of their own, they hang on a slow bus ----
static volatile float lean_x, lean_y, spin; static volatile bool knocked, leds, side_on, rezero;      // rezero: the way the badge is held has to be taken again
static void side_task(void* arg) {
    (void)arg; const esp_err_t a = bsp_orientation_enable_accelerometer(), g = bsp_orientation_enable_gyroscope(); const bool ok = a == ESP_OK; uint32_t shown[6] = {0}; int fails = 0; int64_t knock_at = 0;
    ESP_LOGI(TAG, "Motion sensor: accelerometer %s, gyroscope %s", esp_err_to_name(a), esp_err_to_name(g));
    for (int n = 0; side_on; n++) {
        bool gr = false, ar = false; float gz = 0, x = 0, y = 0, z = 0;
        // A read ends in a busy wait of 450 us in the sensor's driver, so not more of them than it takes: 50 a second
        // in free play, 10 in the film, and one a second when the sensor does not answer.
        if (ok && n % (fails >= 20 ? 100 : leds ? 2 : 10) == 0) {
            if (bsp_orientation_get(&gr, &ar, NULL, NULL, &gz, &x, &y, &z) != ESP_OK) { if (fails < 20 && ++fails == 20) { ESP_LOGW(TAG, "The motion sensor does not answer: no tilt"); lean_x = lean_y = spin = 0; rezero = true; } }
            else {
                const bool back = fails >= 20; if (back && ar) { lean_x = y; lean_y = -x; rezero = true; }
                if (!back || ar) fails = 0;
                if (ar) {       // an axis that points at the ground reads -9.8; +x is the badge's bottom, +y its left side, +z its back
                    lean_x += (y - lean_x) * .58f; lean_y += (-x - lean_y) * .58f;
                    const float all = sqrtf(x * x + y * y + z * z); const int64_t now = esp_timer_get_time(); if ((all > 18 || all < 2.5f) && now - knock_at > 500000) { knock_at = now; knocked = true; }
                }
                if (gr) spin += (gz * (PI / 180) - spin) * .75f;        // about the axis into the screen: over 0 is clockwise
            }
        }
        if (n % 5 == 0) {
            bool same = true; for (int i = 0; i < 6; i++) { const uint32_t c = leds ? play_led[i] : 0; if (!leds && !shown[i]) continue; if (c != shown[i]) { same = false; shown[i] = c; bsp_led_set_pixel((uint32_t)i, c); } }
            if (!same) bsp_led_send();
        }
        vTaskDelay(1);
    }
    vTaskDelete(NULL);
}
// ---- the USB port: a keyboard goes into the BSP's queue, the pad and the mouse are read for each picture ----
static volatile bool usb;
static void usb_task(void* arg) {
    (void)arg; vTaskDelay(pdMS_TO_TICKS(3000)); QueueHandle_t q = NULL; bsp_input_get_queue(&q); esp_err_t r = bsp_power_set_usb_host_boost_enabled(true);
    if (r == ESP_OK && (r = badge_hid_init(q)) != ESP_OK) bsp_power_set_usb_host_boost_enabled(false);
    if (r != ESP_OK) ESP_LOGW(TAG, "No USB pad or mouse: %s", esp_err_to_name(r)); else { usb = true; ESP_LOGI(TAG, "USB host on; internal %u free, largest %u", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)); }
    vTaskDelete(NULL);
}
// ---- a print of the tray, to the card: from a task of its own, a little at a time ----
static TaskHandle_t printer; static bool card_in; static volatile int print_done;       // print_done: a number, or -1
static void print_task(void* arg) {
    (void)arg; static int number;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY); const int w = play_print_w, h = play_print_h; const uint32_t size = (uint32_t)(w * h * 2); char name[40]; struct stat st; int n = number + 1;
        while (snprintf(name, sizeof name, DATA_DIR "/print%03d.bmp", n) > 0 && n < 1000 && stat(name, &st) == 0) n++;
        FILE* f = card_in && n < 1000 ? fopen(name, "wb") : NULL; bool ok = f != NULL;
        if (f) {        // a BMP of 16 bits, the top line first: the picture goes out as it is
            uint8_t b[66] = {'B', 'M'}; const uint32_t head[16] = {66 + size, 0, 66, 40, (uint32_t)w, (uint32_t)-h, 1 | 16 << 16, 3, size, 2835, 2835, 0, 0, 0xf800, 0x07e0, 0x001f}; memcpy(b + 2, head, sizeof head);
            ok = fwrite(b, 1, sizeof b, f) == sizeof b;
            for (uint32_t at = 0; ok && at < size; at += 4096) { const uint32_t m = size - at < 4096 ? size - at : 4096; ok = fwrite((const uint8_t*)play_print + at, 1, m, f) == m; vTaskDelay(1); }
            ok = fclose(f) == 0 && ok; if (!ok) remove(name);
        }
        if (ok) number = n;
        ESP_LOGI(TAG, "Print %s: %s", name, ok ? "written" : "failed"); print_done = ok ? n : -1; play_print_busy = false;
    }
}
// ---- the options, kept from one time to the next: all but the size ----
#define OPT_VERSION 2
static bool chosen;     // the player picked a music, so the film's part does not
static void options(bool save) {
    nvs_handle_t h; uint8_t b[OPTIONS + 2] = {OPT_VERSION, chosen}; size_t n = sizeof b; if (nvs_open("ink", save ? NVS_READWRITE : NVS_READONLY, &h) != ESP_OK) return;
    if (save) { memcpy(b + 2, play_opt, OPTIONS); b[2 + O_SIZE] = b[2 + O_LOOP] = 0; uint8_t was[sizeof b]; size_t m = sizeof was; if (nvs_get_blob(h, "opt", was, &m) != ESP_OK || m != n || memcmp(was, b, n)) { const esp_err_t r = nvs_set_blob(h, "opt", b, n); if (r != ESP_OK || nvs_commit(h) != ESP_OK) ESP_LOGW(TAG, "The options were not kept"); } }
    else if (nvs_get_blob(h, "opt", b, &n) == ESP_OK && n == sizeof b && b[0] == OPT_VERSION) { chosen = b[1]; for (int i = 0; i < OPTIONS; i++) { play_opt[i] = b[2 + i]; play_option_check(i); } }
    nvs_close(h);
}
static void leave(void) {
    tpk_crashlog_pause(true); ESP_LOGI(TAG, "Leaving"); playing = false; tpk_audio_stop(); lights(0); leds = false; vTaskDelay(pdMS_TO_TICKS(80)); side_on = false;
    if (usb && badge_hid_deinit() == ESP_OK) bsp_power_set_usb_host_boost_enabled(false);       // with a device still in, the power stays: the restart resets the host
    for (int i = 0; i < 300 && play_print_busy; i++) vTaskDelay(1);
    if (!TEST) options(true);
    tpk_display_present_wait_ms(500); tpk_sdlog_flush(); tpk_sdlog_stop(); bsp_device_restart_to_launcher();
}
#if BENCH
#define HALF (288 * 1024)
static uint8_t *copy_a, *copy_b;
static void copy_half(int core) { memcpy(copy_b + core * HALF, copy_a + core * HALF, HALF); }
static void bench(uint16_t* p) {
    copy_a = plat_big(2 * HALF); copy_b = plat_big(2 * HALF);
    if (copy_a && copy_b) {
        const int64_t a = esp_timer_get_time(); memcpy(copy_b, copy_a, 2 * HALF); const int64_t b = esp_timer_get_time(); plat_both(copy_half); const int64_t c = esp_timer_get_time();
        ESP_LOGI(TAG, "BENCH copy 576 KB of PSRAM: one core %d us, both cores %d us", (int)(b - a), (int)(c - b));
    }
    heap_caps_free(copy_a); heap_caps_free(copy_b);
    for (int solo = 0; solo < 2; solo++) {
        fluid_solo = solo; ink_start(); uint32_t still = 0, moving = 0, flow = 0;
        for (int i = 0; i < 8; i++) { ink_still(p); if (i >= 2) still += stats.dye; }
        uint32_t step[5] = {0};
        for (int i = 0; i < 20; i++) { ink_frame(p, i / 30.0f); if (i >= 8) { moving += stats.dye; flow += stats.flow; for (int k = 0; k < 5; k++) step[k] += stats.step[k]; } }
        if (!solo) ESP_LOGI(TAG, "BENCH %dx%d; the flow's steps: carry %.1f, whirls %.1f, squeeze %.1f, pressure %.1f, slope %.1f ms", pic_w, pic_h, step[0] / 12e3f, step[1] / 12e3f, step[2] / 12e3f, step[3] / 12e3f, step[4] / 12e3f);
        ESP_LOGI(TAG, "BENCH %s: still water %.1f ms, moving %.1f ms a picture; the flow is %.1f ms on the second core", solo ? "one core for the ink" : "both cores for the ink", still / 6e3f, moving / 12e3f, flow / 12e3f);
    }
    fluid_solo = false;
}
#endif
static uint16_t* pics[3];
static uint16_t* free_picture(const uint16_t* last) {
    for (;;) { for (int i = 0; i < 3; i++) if (pics[i] != last && !tpk_display_picture_busy(pics[i])) return pics[i]; vTaskDelay(1); }
}
enum { STAY, FILM, PLAY, CARD };
static int go; static bool fast;       // what comes next, and whether the film is small
static void show(const uint16_t* p, bool card) {      // a card is 400x240, the film's pictures are pic_w x pic_h in the same memory
    if (card || pic_w == FW) tpk_display_present_async(p); else tpk_display_present_async_sized(p, (size_t)pic_w, (size_t)pic_h, (size_t)pic_w);
}
static bool volume(int key) {
    if (key != BSP_INPUT_NAVIGATION_KEY_VOLUME_UP && key != BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN) return false;
    tpk_audio_set_volume(tpk_audio_get_volume() + (key == BSP_INPUT_NAVIGATION_KEY_VOLUME_UP ? 5 : -5)); return true;
}
static bool place(int code, int* row, int* col) {       // a scancode of the four rows of letters and digits
    static const uint8_t first[4] = {BSP_INPUT_SCANCODE_1, BSP_INPUT_SCANCODE_Q, BSP_INPUT_SCANCODE_A, BSP_INPUT_SCANCODE_Z}, last[4] = {BSP_INPUT_SCANCODE_EQUAL, BSP_INPUT_SCANCODE_RIGHTBRACE, BSP_INPUT_SCANCODE_APOSTROPHE, BSP_INPUT_SCANCODE_SLASH};
    for (int i = 0; i < 4; i++) if (code >= first[i] && code <= last[i]) { *row = i; *col = code - first[i]; return true; }
    return false;
}
static badge_hid_state_t hid; static uint32_t pad_was, pad_mute; static int mouse_x, mouse_y, mouse_z; static bool mouse_known;       // pad_mute: buttons that closed a page, until they are let go
static uint32_t pad_edges(void) {       // the pad's buttons that went down since the last picture
    if (!usb) return 0;
    badge_hid_take_state(&hid, true, true); const uint32_t now = hid.gamepad_seen && hid.gamepad.valid ? hid.gamepad.buttons.val : 0, down = now & ~pad_was; pad_was = now; return down;
}
static void power(const bsp_input_event_t* e) { if (e->type == INPUT_EVENT_TYPE_ACTION && e->args_action.type == BSP_INPUT_ACTION_TYPE_POWER_BUTTON && e->args_action.state) leave(); }
// A key as a navigation key, and whether it went down. The badge's keys come as both, a USB keyboard's as scancodes
// alone, so all but the three space bars (one scancode for the three) are read as scancodes.
static int named(const bsp_input_event_t* e, bool* down) {
    if (e->type == INPUT_EVENT_TYPE_NAVIGATION) { const int k = (int)e->args_navigation.key; *down = e->args_navigation.state; return k == BSP_INPUT_NAVIGATION_KEY_SPACE_L || k == BSP_INPUT_NAVIGATION_KEY_SPACE_M || k == BSP_INPUT_NAVIGATION_KEY_SPACE_R ? k : 0; }
    if (e->type != INPUT_EVENT_TYPE_SCANCODE) return 0;
    const int code = (int)e->args_scancode.scancode; *down = !(code & BSP_INPUT_SCANCODE_RELEASE_MODIFIER);
    switch (code & ~BSP_INPUT_SCANCODE_RELEASE_MODIFIER) {
        case BSP_INPUT_SCANCODE_ESC: return BSP_INPUT_NAVIGATION_KEY_ESC;
        case BSP_INPUT_SCANCODE_F1: return BSP_INPUT_NAVIGATION_KEY_F1;
        case BSP_INPUT_SCANCODE_F2: return BSP_INPUT_NAVIGATION_KEY_F2;
        case BSP_INPUT_SCANCODE_F3: return BSP_INPUT_NAVIGATION_KEY_F3;
        case BSP_INPUT_SCANCODE_F4: return BSP_INPUT_NAVIGATION_KEY_F4;
        case BSP_INPUT_SCANCODE_F5: return BSP_INPUT_NAVIGATION_KEY_F5;
        case BSP_INPUT_SCANCODE_F6: return BSP_INPUT_NAVIGATION_KEY_F6;
        case BSP_INPUT_SCANCODE_TAB: return BSP_INPUT_NAVIGATION_KEY_TAB;
        case BSP_INPUT_SCANCODE_BACKSPACE: return BSP_INPUT_NAVIGATION_KEY_BACKSPACE;
        case BSP_INPUT_SCANCODE_ENTER: case BSP_INPUT_SCANCODE_ESCAPED_KPENTER: return BSP_INPUT_NAVIGATION_KEY_RETURN;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_UP: return BSP_INPUT_NAVIGATION_KEY_UP;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_DOWN: return BSP_INPUT_NAVIGATION_KEY_DOWN;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_LEFT: return BSP_INPUT_NAVIGATION_KEY_LEFT;
        case BSP_INPUT_SCANCODE_ESCAPED_GREY_RIGHT: return BSP_INPUT_NAVIGATION_KEY_RIGHT;
        case BSP_INPUT_SCANCODE_ESCAPED_VOLUME_UP: return BSP_INPUT_NAVIGATION_KEY_VOLUME_UP;
        case BSP_INPUT_SCANCODE_ESCAPED_VOLUME_DOWN: return BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN;
        default: return 0;
    }
}
static void keys(QueueHandle_t q, bool in_film) {     // in the film and on the card. What starts free play goes back in the queue: it is its first drop
    bsp_input_event_t e; int a, b;
    while (q && xQueueReceive(q, &e, 0) == pdTRUE) {
        power(&e);
        if (e.type == INPUT_EVENT_TYPE_SCANCODE && place((int)e.args_scancode.scancode, &a, &b)) { go = PLAY; xQueueSendToFront(q, &e, 0); return; }
        bool down = false; const int key = named(&e, &down); if (!key || !down || volume(key)) continue;
        switch (key) {
            case BSP_INPUT_NAVIGATION_KEY_ESC: if (in_film) go = CARD; else leave(); break;
            case BSP_INPUT_NAVIGATION_KEY_F1: go = FILM; fast = false; break;
            case BSP_INPUT_NAVIGATION_KEY_F2: go = FILM; fast = true; break;
            case BSP_INPUT_NAVIGATION_KEY_SPACE_L: case BSP_INPUT_NAVIGATION_KEY_SPACE_M: case BSP_INPUT_NAVIGATION_KEY_SPACE_R: go = PLAY; xQueueSendToFront(q, &e, 0); return;
            default: break;
        }
    }
    if (pad_edges() || hid.mouse_pressed) go = PLAY;
    tpk_crashlog_progress();
}
// Free play: which keys are down, and from them, the pad, the mouse and the sensor, what the hands do.
static struct { bool left, right, up, down, jet, round_left, round_right; uint8_t pour; } held;
static float wheel;
static void page(int by) { pad_mute = pad_was; play_page = by ? (play_page + by) % 3 : 0; memset(&held, 0, sizeof held); }
static void press(int key, bool down) {
    const bool menu = play_page != 0;
    if (play_writes() && (key == BSP_INPUT_NAVIGATION_KEY_BACKSPACE || key == BSP_INPUT_NAVIGATION_KEY_RETURN || key == BSP_INPUT_NAVIGATION_KEY_SPACE_L || key == BSP_INPUT_NAVIGATION_KEY_SPACE_M || key == BSP_INPUT_NAVIGATION_KEY_SPACE_R)) {
        held.pour = 0; held.jet = false; if (down) play_type(key == BSP_INPUT_NAVIGATION_KEY_BACKSPACE ? '\b' : key == BSP_INPUT_NAVIGATION_KEY_RETURN ? '\n' : ' ');
        return;
    }
    const uint8_t bit = key == BSP_INPUT_NAVIGATION_KEY_SPACE_L ? 1 : key == BSP_INPUT_NAVIGATION_KEY_SPACE_M ? 2 : key == BSP_INPUT_NAVIGATION_KEY_SPACE_R ? 4 : key == BSP_INPUT_NAVIGATION_KEY_BACKSPACE ? 8 : 0;
    if (bit) { held.pour = (uint8_t)(down && !menu ? held.pour | bit : held.pour & ~bit); if (down && menu && bit != 8) play_menu(0, 1); return; }
    switch (key) {
        case BSP_INPUT_NAVIGATION_KEY_LEFT: held.left = down && !menu; if (down && menu) play_menu(0, -1); return;
        case BSP_INPUT_NAVIGATION_KEY_RIGHT: held.right = down && !menu; if (down && menu) play_menu(0, 1); return;
        case BSP_INPUT_NAVIGATION_KEY_UP: held.up = down && !menu; if (down && menu) play_menu(-1, 0); return;
        case BSP_INPUT_NAVIGATION_KEY_DOWN: held.down = down && !menu; if (down && menu) play_menu(1, 0); return;
        case BSP_INPUT_NAVIGATION_KEY_RETURN: held.jet = down && !menu; if (down && menu) play_menu(0, 1); return;
        default: break;
    }
    if (!down || volume(key)) return;
    switch (key) {
        case BSP_INPUT_NAVIGATION_KEY_ESC: if (menu) page(0); else go = CARD; break;
        case BSP_INPUT_NAVIGATION_KEY_F1: go = FILM; fast = false; break;
        case BSP_INPUT_NAVIGATION_KEY_F2: play_option(O_PAPER, 1); break;
        case BSP_INPUT_NAVIGATION_KEY_F3: play_option(O_TILT, 1); break;
        case BSP_INPUT_NAVIGATION_KEY_F4: play_option(O_MUSIC, 1); chosen = true; break;
        case BSP_INPUT_NAVIGATION_KEY_F5: play_option(O_LETTERS, 1); break;
        case BSP_INPUT_NAVIGATION_KEY_F6: page(1); break;
        case BSP_INPUT_NAVIGATION_KEY_TAB: play_option(O_KEYS, 1); break;
        default: break;
    }
}
static float stick(uint8_t v) { const float a = (v - 128) / 127.0f, b = fabsf(a) - .18f; return b <= 0 ? 0 : (a < 0 ? -b : b) / .82f; }
static void hands(QueueHandle_t q, hand_t* h, float dt) {
    bsp_input_event_t e; memset(h, 0, sizeof *h);
    while (q && xQueueReceive(q, &e, 0) == pdTRUE) {
        power(&e);
        bool went = false; const int name = named(&e, &went); if (name) press(name, went);
        if (e.type != INPUT_EVENT_TYPE_SCANCODE) continue;
        const int code = (int)e.args_scancode.scancode; const bool down = !(code & BSP_INPUT_SCANCODE_RELEASE_MODIFIER); const int key = code & ~BSP_INPUT_SCANCODE_RELEASE_MODIFIER; int row, col;
        if (key == BSP_INPUT_SCANCODE_LEFTALT) held.round_left = down; else if (key == BSP_INPUT_SCANCODE_ESCAPED_RALT) held.round_right = down;
        else if (key == BSP_INPUT_SCANCODE_GRAVE) { if (down && !play_page) play_option(O_EMPTY, 1); }
        else if (key == BSP_INPUT_SCANCODE_BACKSLASH) { if (down && !play_page) { if (card_in) play_ask_print(); else play_say("NO SD CARD FOR A PRINT"); } }
        else if (key == BSP_INPUT_SCANCODE_LEFTSHIFT || key == BSP_INPUT_SCANCODE_RIGHTSHIFT) { if (down && !play_page) play_comb(key == BSP_INPUT_SCANCODE_LEFTSHIFT ? -1 : 1); }
        else if (key == BSP_INPUT_SCANCODE_LEFTCTRL || key == BSP_INPUT_SCANCODE_ESCAPED_RCTRL) { if (down && !play_page) play_option(O_LOOP, 1); }
        else if (place(key, &row, &col) && (!down || !play_page)) play_key(row, col, down);
    }
    h->move_x = (float)held.right - held.left; h->move_y = (float)held.down - held.up; h->pour = held.pour; h->jet = held.jet; h->whirl = (float)held.round_right - held.round_left;
    if (rezero) { rezero = false; play_option(O_TILT, 0); }
    h->lean_x = lean_x; h->lean_y = lean_y; h->spin = spin; if (knocked) { knocked = false; play_shake(); }
    // the pad: the left stick is the rod, the right one leans the tray, the buttons pour in their own colours (on an Xbox pad)
    gamepad_report_t b = {0}; b.buttons.val = pad_edges();
    if (usb && hid.gamepad_seen && hid.gamepad.valid) {
        pad_mute &= hid.gamepad.buttons.val; gamepad_report_t live = hid.gamepad; live.buttons.val &= ~pad_mute; const gamepad_report_t* g = &live;
        if (play_page) { if (b.buttons.up | b.buttons.down | b.buttons.left | b.buttons.right | b.buttons.a) play_menu((int)b.buttons.down - (int)b.buttons.up, b.buttons.a ? 1 : (int)b.buttons.right - (int)b.buttons.left); if (b.buttons.b) page(0); }
        else {
            h->move_x += stick(g->lx) + (float)g->dpad_right - g->dpad_left; h->move_y += stick(g->ly) + (float)g->dpad_down - g->dpad_up; h->push_x = stick(g->rx); h->push_y = stick(g->ry);
            h->pour |= (uint8_t)(g->buttons.x | g->buttons.b << 1 | g->buttons.y << 2 | g->buttons.a << 3);
            const float rt = g->rt ? g->rt / 255.0f : g->buttons.r2, lt = g->lt ? g->lt / 255.0f : g->buttons.l2; if (rt > .1f) h->jet = rt; if (lt > .1f) h->whirl = -lt; if (g->buttons.l1) h->whirl = 1;
            if (b.buttons.r1) play_option(O_PAPER, 1);
            if (b.buttons.select) { play_option(O_MUSIC, 1); chosen = true; }
            if (b.buttons.l3) play_option(O_LETTERS, 1);
            if (b.buttons.r3) play_option(O_EMPTY, 1);
        }
        if (b.buttons.start) page(1);
    }
    // the mouse
    if (usb && hid.mouse_seen) {
        if (mouse_known) { h->go_x = (hid.mouse_x - mouse_x) * .5f; h->go_y = (hid.mouse_y - mouse_y) * .5f; wheel += (hid.mouse_scroll - mouse_z) * .2f; }
        mouse_known = true; mouse_x = hid.mouse_x; mouse_y = hid.mouse_y; mouse_z = hid.mouse_scroll; const uint8_t m = hid.mouse.buttons.val | hid.mouse_pressed; if (!play_page) h->pour |= m & 7;
    }
    if (wheel != 0) { h->whirl = wheel > 0 ? 1 : -1; const float w = fabsf(wheel) - dt; wheel = w <= 0 ? 0 : (wheel > 0 ? 1 : -1) * (w > 1 ? 1 : w); }
    if (print_done) { char l[32]; if (print_done > 0) snprintf(l, sizeof l, "PRINT %d IS ON THE SD CARD", (int)print_done); play_say(print_done > 0 ? l : "THE PRINT DID NOT WORK"); print_done = 0; }
    tpk_crashlog_progress();
}
#if TEST
static void script(hand_t* h, float t, float was) {
#define AT(s) (was < (s) && t >= (s))
    if (t < 5 && (int)(t * 4) != (int)(was * 4)) { const int k = (int)(t * 4); play_key((k * 3) & 3, (k * 5) % 10, true); play_key((k * 3) & 3, (k * 5) % 10, false); }
    if (t > 5 && t < 9) { h->move_x = cosf(t * 2); h->move_y = sinf(t * 2); h->pour = (uint8_t)(1 << ((int)t & 3)); }
    if (AT(9)) play_comb(1);
    if (AT(10.5f)) play_ask_print();
    if (t > 12 && t < 14) { h->whirl = 1; h->push_x = 1; }
    if (AT(14)) { play_option(O_PAPER, 1); play_opt[O_MIRROR] = 2; play_opt[O_LOOP] = 1; }
    if (t > 14 && t < 20 && (int)(t * 6) != (int)(was * 6)) { const int k = (int)(t * 6); play_key(k & 3, (k * 3) % 5, true); play_key(k & 3, (k * 3) % 5, false); h->pour = 1; }
    if (AT(20)) { play_opt[O_MIRROR] = 0; play_option(O_PAPER, 1); play_option(O_EMPTY, 1); play_option(O_KEYS, KEYS_WRITE - play_opt[O_KEYS]); }
    if (t > 20 && t < 24 && (int)(t * 4) != (int)(was * 4)) play_type("TANMATSU INK 2026"[(int)(t * 4) - 80]);
    if (AT(24.2f)) play_comb(-1);
    if (AT(25)) { play_option(O_KEYS, 1); play_option(O_LETTERS, 1); play_option(O_INKS, 1); }
    if (AT(27) || AT(28.5f)) page(1);
}
#endif
static uint16_t* free_play(QueueHandle_t q, uint16_t* last) {
    static bool printing;
    memset(&held, 0, sizeof held); wheel = 0; mouse_known = false; knocked = false; pad_mute = 0; go = STAY; play_opt[O_SIZE] = pic_w != FW; play_start(); lights(0); leds = true;
    int64_t was = esp_timer_get_time(), beat = was; int made = 0; uint32_t worst = 0; hand_t h; float t = 0; ESP_LOGI(TAG, "Free play");
    while (!go) {
        const int64_t now = esp_timer_get_time(); const float dt = (now - was) / 1e6f, early = 1 / 62.0f - dt; if (early > 0) { if (early > .010f) vTaskDelay(1); else esp_rom_delay_us(250); continue; }
        hands(q, &h, dt); if (go) break;
#if TEST
        script(&h, t + dt, t); if (t > 30) { ESP_LOGI(TAG, "TEST done"); tpk_sdlog_sync(); leave(); }
#endif
        t += dt; was = now; uint16_t* p = free_picture(last); const int64_t b = esp_timer_get_time(); play_frame(p, dt, &h); if (play_print_busy && !printing) xTaskNotifyGive(printer); printing = play_print_busy; show(p, false); last = p; made++;
        const int64_t c = esp_timer_get_time(); if ((uint32_t)(c - b) > worst) worst = (uint32_t)(c - b);
        if (c - beat >= 1000000) { ESP_LOGI(TAG, "play %.1f: %.1f fps, worst %.1f, flow %.1f all %.1f ms; lean %.1f %.1f spin %.2f%s%s", t, made * 1e6f / (c - beat), worst / 1e3f, stats.flow / 1e3f, stats.dye / 1e3f, h.lean_x, h.lean_y, h.spin, hid.gamepad_seen ? " pad" : "", hid.mouse_seen ? " mouse" : ""); beat = c; made = 0; worst = 0; }
    }
    leds = false; return last;
}
static void film_task(void* arg) {
    (void)arg; QueueHandle_t q = NULL; bsp_input_get_queue(&q); uint16_t* last = NULL; const int64_t a = esp_timer_get_time();
    for (int i = 0; i < 3; i++) if (!(pics[i] = tpk_display_alloc_buffer(FW, FH))) { ESP_LOGE(TAG, "No memory for the pictures"); leave(); }
    if (tpk_display_init(FW, FH) != ESP_OK || !ink_init() || !play_init()) { ESP_LOGE(TAG, "The screen or the memory failed"); leave(); }
    options(false); synth_start(RATE);
#if BENCH
    bench(pics[0]);
#endif
    ESP_LOGI(TAG, "Ready in %d ms; internal %u free, largest %u; PSRAM %u free", (int)((esp_timer_get_time() - a) / 1000), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    if (tpk_audio_start(fill) != ESP_OK) { ESP_LOGE(TAG, "The sound did not start"); leave(); }
    tpk_audio_set_volume(40);
    go = FILM;
    for (;;) {
        const int now = go; go = STAY;
        if (now == FILM) {
            memset(part, 0, sizeof part); logged = false; playing = false; film_time(); ink_size(fast ? 320 : FW, fast ? 192 : FH); film_w = pic_w; film_h = pic_h; vTaskDelay(pdMS_TO_TICKS(100));
            synth_start(RATE); blk_at = 64; odd = false; prev[0] = prev[1] = cur[0] = cur[1] = 0; pos = 0; pos_us = esp_timer_get_time(); playing = true;
            int64_t start = esp_timer_get_time(), beat = start; int made = 0; float t = 0, drawn = -1;
            while ((t = film_time()) < T_END && !go) {
                keys(q, true); const float early = 1 / 62.0f - (t - drawn);    // a tick is 10 ms: sleep while that fits, then wait in short steps
                if (early > 0) { if (early > .010f) vTaskDelay(1); else esp_rom_delay_us(250); continue; }
                const int64_t b = esp_timer_get_time(); uint16_t* p = free_picture(last); ink_frame(p, t); show(p, false);
                last = p; lights(t);
                const int64_t c = esp_timer_get_time(); const int i = part_at(t); const uint32_t us = (uint32_t)(c - b); made++;
                part[i].n++; part[i].us += drawn < 0 ? us : (int64_t)((t - drawn) * 1e6f); part[i].flow += stats.flow; part[i].dye += stats.dye; if (us > part[i].worst) part[i].worst = us;
                drawn = t;
                if (c - beat >= 1000000) { ESP_LOGI(TAG, "t %.1f: %.1f fps, flow %.1f ink %.1f ms", t, made * 1e6f / (c - beat), stats.flow / 1e3f, stats.dye / 1e3f); beat = c; made = 0; }
#if TEST
                if (t > 6) go = PLAY;
#endif
            }
            film_t = t; film_secs = (esp_timer_get_time() - start) / 1e6f; tpk_display_stats_t shown; tpk_display_get_stats(&shown); ESP_LOGI(TAG, "%.1f s of film took %.1f s; on the panel since the start: %u pictures, %u replaced by a newer one", t, film_secs, (unsigned)shown.presented, (unsigned)shown.replaced);
            lights(0); if (!go) { uint16_t* p = free_picture(last); results(p, film_secs, logged = true); go = PLAY; }      // the numbers go to the log; the card itself comes at Esc
#if BENCH
            if (!fast) { go = FILM; fast = true; }
#endif
        } else if (now == PLAY) {       // the ink of the film is still there, and so is the sound
            if (playing) {      // from the film: night stays night, and the music goes on in the same mood
                static const uint8_t mood[PARTS] = {SONG_SLOW, SONG_GROOVE, SONG_GROOVE, SONG_SLOW, SONG_NIGHT, SONG_SLOW}; const int i = part_at(film_t); play_opt[O_PAPER] = i == 4; if (!chosen) play_opt[O_MUSIC] = mood[i];
            } else { synth_start(RATE); synth_play(play_opt[O_MUSIC]); blk_at = 64; playing = true; }      // the song first, or a block of the film's can sound
            last = free_play(q, last);
        } else {
            playing = false; uint16_t* p = free_picture(last); results(p, film_secs, !logged); logged = true; show(p, true); last = p; vTaskDelay(pdMS_TO_TICKS(100));
            while (!go) { keys(q, false); vTaskDelay(pdMS_TO_TICKS(20)); }
        }
    }
}
void app_main(void) {
    const bool crashed = tpk_crashlog_pending(); esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) ESP_LOGW(TAG, "NVS: %s", esp_err_to_name(r));
    const bsp_configuration_t cfg = {.display = {.requested_color_format = BSP_DISPLAY_COLOR_FORMAT_16_565RGB, .num_fbs = 2}};
    if ((r = bsp_device_initialize(&cfg)) != ESP_OK) { ESP_LOGE(TAG, "BSP: %s", esp_err_to_name(r)); return; }
    bool card = false; for (int i = 0; i < 3 && !card; i++) { card = bsp_storage_mount(BSP_STORAGE_TYPE_SDCARD, "/sd") == ESP_OK; if (!card) vTaskDelay(pdMS_TO_TICKS(300)); }
    card_in = card; if (card) { mkdir(DATA_DIR, 0777); tpk_sdlog_start(DATA_DIR "/log.txt", DATA_DIR "/log.old.txt"); }
    char elf[17]; esp_app_get_elf_sha256(elf, sizeof elf); ESP_LOGI(TAG, "Ink %s, ELF %s, card %d", esp_app_get_description()->version, elf, card);
    tpk_crashlog_report(); tpk_sdlog_flush();
    if (crashed) { tpk_sdlog_stop(); bsp_device_restart_to_launcher(); return; }
    tpk_crashlog_watch(); side_on = true; esp_log_level_set("BADGE_HID_HOST", ESP_LOG_WARN); esp_log_level_set("BADGE_HID_DRIVER", ESP_LOG_ERROR);       // the first logs every report
    if (xTaskCreatePinnedToCore(helper_task, "helper", 12288, NULL, 5, &helper, 1) != pdPASS || xTaskCreatePinnedToCore(film_task, "film", 16384, NULL, 5, &film, 0) != pdPASS) ESP_LOGE(TAG, "No memory for the tasks");
    if (xTaskCreatePinnedToCore(side_task, "side", 4096, NULL, 6, NULL, 0) != pdPASS || xTaskCreatePinnedToCore(usb_task, "usb", 4096, NULL, 4, NULL, 0) != pdPASS || xTaskCreatePinnedToCore(print_task, "print", 4096, NULL, 3, &printer, 1) != pdPASS) ESP_LOGW(TAG, "No memory for the sensor, the USB port or the prints");
}
