// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: MIT
//
// Ink on the badge: the film plays once, then a card shows how fast each part ran. The same numbers go
// to the console and to /sd/ink/log.txt. F1 plays it again; F2 plays it again at 320x192, which is less
// sharp and half as fast again; the volume keys work; Esc leaves.
// The music is made in the sound's own task, at half the codec's rate, and the place it plays is the
// film's clock.
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include "../src/ink.h"
#include "bsp/device.h"
#include "bsp/display.h"
#include "bsp/input.h"
#include "bsp/led.h"
#include "bsp/storage.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_sys.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "tpk_audio.h"
#include "tpk_crashlog.h"
#include "tpk_display.h"
#include "tpk_sdlog.h"

static char const TAG[] = "ink";
#define DATA_DIR "/sd/ink"
#define RATE     (TPK_AUDIO_SAMPLE_RATE / 2)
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
#define PAPER 0xffdc
#define INDIGO 0x190b
// 3x5 letters, a row in 3 bits, the top row first
static const uint16_t font[] = {['0'] = 075557, ['1'] = 026227, ['2'] = 071747, ['3'] = 071717, ['4'] = 055711, ['5'] = 074717, ['6'] = 074757, ['7'] = 071222, ['8'] = 075757, ['9'] = 075717, ['.'] = 000002, [':'] = 002020, ['/'] = 011244, ['-'] = 000700,
    ['A'] = 025755, ['B'] = 065656, ['C'] = 034443, ['D'] = 065556, ['E'] = 074647, ['F'] = 074644, ['G'] = 034553, ['H'] = 055755, ['I'] = 072227, ['J'] = 011152, ['K'] = 055655, ['L'] = 044447, ['M'] = 057755, ['N'] = 065555, ['O'] = 025552, ['P'] = 065644, ['Q'] = 025563, ['R'] = 065655, ['S'] = 034216, ['T'] = 072222, ['U'] = 055557, ['V'] = 055552, ['W'] = 055775, ['X'] = 055255, ['Y'] = 055222, ['Z'] = 071247};
static void text(uint16_t* pic, int x, int y, uint16_t c, const char* s) {
    for (; *s; s++, x += 8) { unsigned g = (unsigned char)*s < sizeof font / sizeof font[0] ? font[(unsigned char)*s] : 0; for (int r = 0; r < 5; r++) for (int q = 0; q < 3; q++) if (g >> ((4 - r) * 3 + 2 - q) & 1) for (int j = 0; j < 4; j++) if (x + q * 2 + (j & 1) < FW && y + r * 2 + (j >> 1) < FH) pic[(y + r * 2 + (j >> 1)) * FW + x + q * 2 + (j & 1)] = c; }
}
static void results(uint16_t* pic, float secs) {
    char l[64]; int all = 0; for (int i = 0; i < FW * FH; i++) pic[i] = PAPER;      // the card is always 400x240
    snprintf(l, sizeof l, "INK   %dX%d", pic_w, pic_h); text(pic, 8, 8, INDIGO, l); text(pic, 8, 34, 0xa1a6, "PART    FPS WORST  FLOW   ALL");
    ESP_LOGI(TAG, "RESULT part fps worst_ms flow_ms all_ms (%dx%d)", pic_w, pic_h);
    for (int i = 0; i < PARTS; i++) {
        if (!part[i].n) continue;
        const float n = part[i].n * 1e3f; all += part[i].n;
        snprintf(l, sizeof l, "%-5s %5.1f %5.1f %5.1f %5.1f", names[i], part[i].n * 1e6f / part[i].us, part[i].worst / 1e3f, part[i].flow / n, part[i].dye / n);
        text(pic, 8, 52 + i * 16, INDIGO, l); ESP_LOGI(TAG, "RESULT %s", l);
    }
    snprintf(l, sizeof l, "ALL   %5.1f   THE REST IS MS", all / secs); text(pic, 8, 160, 0xb8a5, l); ESP_LOGI(TAG, "RESULT ALL %.1f fps, %d pictures", all / secs, all);
    text(pic, 8, 192, 0xa1a6, "F1: AGAIN        F2: AGAIN AT 320X192 - FASTER"); text(pic, 8, 208, 0xa1a6, "ESC: LAUNCHER    LOG: SD /INK/LOG.TXT"); tpk_sdlog_sync();
}
static void lights(float t) {           // the six LEDs on the beat, in the three inks' colours; out before the beat begins and in the break
    static const uint8_t ink[3][3] = {{10, 22, 60}, {60, 6, 16}, {60, 34, 3}}; static uint32_t was = 1;
    const bool on = (t >= T_JETS && t < T_BREAK) || (t >= T_NIGHT && t < T_TITLE); const int v = on ? (int)(expf(-fmodf(t, BEAT) * 7) * 64) : 0; const uint8_t* k = ink[(int)(t / BEAT) % 3];
    const uint32_t c = (uint32_t)(k[0] * v >> 6) << 16 | (uint32_t)(k[1] * v >> 6) << 8 | (uint32_t)(k[2] * v >> 6);
    if (c == was) return;
    was = c; for (int i = 0; i < 6; i++) bsp_led_set_pixel((uint32_t)i, c);
    bsp_led_send();
}
static void leave(void) {
    tpk_crashlog_pause(true); ESP_LOGI(TAG, "Leaving"); playing = false; tpk_audio_stop(); lights(0);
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
static bool again, fast;
static void show(const uint16_t* p, bool card) {      // a card is 400x240, the film's pictures are pic_w x pic_h in the same memory
    if (card || pic_w == FW) tpk_display_present_async(p); else tpk_display_present_async_sized(p, (size_t)pic_w, (size_t)pic_h, (size_t)pic_w);
}
static void keys(QueueHandle_t q) {
    bsp_input_event_t e;
    while (q && xQueueReceive(q, &e, 0) == pdTRUE) {
        if (e.type == INPUT_EVENT_TYPE_ACTION && e.args_action.type == BSP_INPUT_ACTION_TYPE_POWER_BUTTON && e.args_action.state) leave();
        if (e.type != INPUT_EVENT_TYPE_NAVIGATION || !e.args_navigation.state) continue;
        switch (e.args_navigation.key) {
            case BSP_INPUT_NAVIGATION_KEY_ESC: leave(); break;
            case BSP_INPUT_NAVIGATION_KEY_F1: again = true; fast = false; break;
            case BSP_INPUT_NAVIGATION_KEY_F2: again = true; fast = true; break;
            case BSP_INPUT_NAVIGATION_KEY_VOLUME_UP: tpk_audio_set_volume(tpk_audio_get_volume() + 5); break;
            case BSP_INPUT_NAVIGATION_KEY_VOLUME_DOWN: tpk_audio_set_volume(tpk_audio_get_volume() - 5); break;
            default: break;
        }
    }
    tpk_crashlog_progress();
}
static void film_task(void* arg) {
    (void)arg; QueueHandle_t q = NULL; bsp_input_get_queue(&q); uint16_t* last = NULL; const int64_t a = esp_timer_get_time();
    for (int i = 0; i < 3; i++) if (!(pics[i] = tpk_display_alloc_buffer(FW, FH))) { ESP_LOGE(TAG, "No memory for the pictures"); leave(); }
    if (tpk_display_init(FW, FH) != ESP_OK || !ink_init()) { ESP_LOGE(TAG, "The screen or the memory failed"); leave(); }
    synth_start(RATE);
#if BENCH
    bench(pics[0]);
#endif
    ESP_LOGI(TAG, "Ready in %d ms; internal %u free, largest %u; PSRAM %u free", (int)((esp_timer_get_time() - a) / 1000), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    if (tpk_audio_start(fill) != ESP_OK) { ESP_LOGE(TAG, "The sound did not start"); leave(); }
    tpk_audio_set_volume(40);
    for (;;) {
        memset(part, 0, sizeof part); ink_size(fast ? 320 : FW, fast ? 192 : FH); film_time(); vTaskDelay(pdMS_TO_TICKS(100));
        synth_start(RATE); blk_at = 64; odd = false; prev[0] = prev[1] = cur[0] = cur[1] = 0; pos = 0; pos_us = esp_timer_get_time(); playing = true; again = false;
        int64_t start = esp_timer_get_time(), beat = start; int made = 0; float t = 0, drawn = -1;
        while ((t = film_time()) < T_END && !again) {
            keys(q); const float early = 1 / 62.0f - (t - drawn);    // a tick is 10 ms: sleep while that fits, then wait in short steps
            if (early > 0) { if (early > .010f) vTaskDelay(1); else esp_rom_delay_us(250); continue; }
            const int64_t b = esp_timer_get_time(); uint16_t* p = free_picture(last); ink_frame(p, t); show(p, false);
            last = p; lights(t);
            const int64_t c = esp_timer_get_time(); const int i = part_at(t); const uint32_t us = (uint32_t)(c - b); made++;
            part[i].n++; part[i].us += drawn < 0 ? us : (int64_t)((t - drawn) * 1e6f); part[i].flow += stats.flow; part[i].dye += stats.dye; if (us > part[i].worst) part[i].worst = us;
            drawn = t;
            if (c - beat >= 1000000) { ESP_LOGI(TAG, "t %.1f: %.1f fps, flow %.1f ink %.1f ms", t, made * 1e6f / (c - beat), stats.flow / 1e3f, stats.dye / 1e3f); beat = c; made = 0; }
        }
        const float secs = (esp_timer_get_time() - start) / 1e6f; tpk_display_stats_t shown; tpk_display_get_stats(&shown); ESP_LOGI(TAG, "%.1f s of film took %.1f s; on the panel since the start: %u pictures, %u replaced by a newer one", t, secs, (unsigned)shown.presented, (unsigned)shown.replaced);
        playing = false; lights(0);
        if (!again) { uint16_t* p = free_picture(last); results(p, secs); show(p, true); last = p; }
#if BENCH
        if (!again && !fast) { vTaskDelay(pdMS_TO_TICKS(2000)); again = fast = true; }
#endif
        while (!again) { keys(q); vTaskDelay(pdMS_TO_TICKS(20)); }
    }
}
void app_main(void) {
    const bool crashed = tpk_crashlog_pending(); esp_err_t r = nvs_flash_init();
    if (r == ESP_ERR_NVS_NO_FREE_PAGES || r == ESP_ERR_NVS_NEW_VERSION_FOUND) ESP_LOGW(TAG, "NVS: %s", esp_err_to_name(r));
    const bsp_configuration_t cfg = {.display = {.requested_color_format = BSP_DISPLAY_COLOR_FORMAT_16_565RGB, .num_fbs = 2}};
    if ((r = bsp_device_initialize(&cfg)) != ESP_OK) { ESP_LOGE(TAG, "BSP: %s", esp_err_to_name(r)); return; }
    bool card = false; for (int i = 0; i < 3 && !card; i++) { card = bsp_storage_mount(BSP_STORAGE_TYPE_SDCARD, "/sd") == ESP_OK; if (!card) vTaskDelay(pdMS_TO_TICKS(300)); }
    if (card) { mkdir(DATA_DIR, 0777); tpk_sdlog_start(DATA_DIR "/log.txt", DATA_DIR "/log.old.txt"); }
    char elf[17]; esp_app_get_elf_sha256(elf, sizeof elf); ESP_LOGI(TAG, "Ink %s, ELF %s, card %d", esp_app_get_description()->version, elf, card);
    tpk_crashlog_report(); tpk_sdlog_flush();
    if (crashed) { tpk_sdlog_stop(); bsp_device_restart_to_launcher(); return; }
    tpk_crashlog_watch();
    if (xTaskCreatePinnedToCore(helper_task, "helper", 12288, NULL, 5, &helper, 1) != pdPASS || xTaskCreatePinnedToCore(film_task, "film", 16384, NULL, 5, &film, 0) != pdPASS) ESP_LOGE(TAG, "No memory for the tasks");
}
