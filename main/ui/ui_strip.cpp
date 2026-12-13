#include "sdkconfig.h"
#include "ui_strip.h"
#include "ui_fb.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "nvs.h"
#ifndef MIDORI_SIM
#include "nvs_flash.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char* TAG = "UI_STRIP";

#ifndef CONFIG_USB_MIDI_UI_STRIP_LINES
#define CONFIG_USB_MIDI_UI_STRIP_LINES 64
#endif
#ifndef CONFIG_USB_MIDI_UI_STRIP_PSRAM
#define CONFIG_USB_MIDI_UI_STRIP_PSRAM 0
#endif
#ifndef CONFIG_USB_MIDI_UI_STRIP_STATS
#define CONFIG_USB_MIDI_UI_STRIP_STATS 0
#endif

namespace ui_strip {

namespace {

// Cache-line aligned, so a band never shares a cache line with anything else.
constexpr size_t ALIGN = 64;

// Where the console's "strip" command keeps its settings (read at start-up)
constexpr const char* NVS_NAMESPACE = "ui_strip";
constexpr int MIN_LINES = 8;
constexpr int MAX_LINES = 128;
// How often "strip stats" logs
constexpr int64_t STATS_WINDOW_US = 5 * 1000 * 1000;

void* g_buf = nullptr;
size_t g_bytes = 0;
int g_lines = 0;              // Rows of the full-width strip as allocated
bool g_in_psram = false;
bool g_tried = false;
LGFX_Sprite* g_sprite = nullptr;
LovyanGFX* g_target = nullptr;   // The band while compose() runs

// Drawing time, while "strip stats" is on. Only the UI task draws and logs.
volatile bool g_stats = CONFIG_USB_MIDI_UI_STRIP_STATS;
volatile bool g_stats_restart = false;   // "strip stats on": start a new window
struct {
    int64_t window_start;
    uint32_t frames, busy_frames, calls, bands;
    int64_t frame_sum, frame_max;     // UIManager::update(), all of it
    int64_t strip_sum, strip_max;     // paint() / compose() in a frame
} g_st;
int64_t g_frame_start;
int64_t g_frame_strip;

size_t strip_bytes(int lines) { return (size_t)UI_SCREEN_WIDTH * lines * 2; }

void* alloc_in(int lines, bool psram)
{
    uint32_t caps = psram ? (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
                          : (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT | MALLOC_CAP_DMA);
    return heap_caps_aligned_alloc(ALIGN, strip_bytes(lines), caps);
}

// The rows and the place asked for: NVS (the console's "strip" command),
// else the build's configuration
void read_settings(int* lines, bool* psram)
{
    *lines = CONFIG_USB_MIDI_UI_STRIP_LINES;
    *psram = CONFIG_USB_MIDI_UI_STRIP_PSRAM;
#ifndef MIDORI_SIM
    // The strip comes before anything else in app_main, NVS included; a
    // second nvs_flash_init() later is a no-op. Unusable NVS (to be erased
    // by picoruby-esp32's start-up) leaves the defaults.
    if (nvs_flash_init() != ESP_OK) return;
#endif
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) != ESP_OK) return;
    uint8_t v;
    if (nvs_get_u8(h, "lines", &v) == ESP_OK && v >= MIN_LINES && v <= MAX_LINES) *lines = v;
    if (nvs_get_u8(h, "psram", &v) == ESP_OK) *psram = v != 0;
    nvs_close(h);
}

void log_internal_ram(const char* when)
{
    ESP_LOGI(TAG, "%s: internal RAM %u free (largest %u), internal DMA %u free (largest %u)", when,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
}

void stats_reset(int64_t now)
{
    memset(&g_st, 0, sizeof(g_st));
    g_st.window_start = now;
}

}  // namespace

void init(void)
{
    if (g_tried) return;
    g_tried = true;

    int lines;
    bool psram;
    read_settings(&lines, &psram);
    log_internal_ram("Before the strip");

    if (psram) {
        g_buf = alloc_in(lines, true);
        if (g_buf) {
            g_lines = lines;
            g_in_psram = true;
        } else {
            ESP_LOGW(TAG, "No room in PSRAM for %d rows, trying internal RAM", lines);
        }
    }
    // Internal RAM: the rows asked for, then three quarters, then half
    const int tries[] = { lines, lines * 3 / 4, lines / 2 };
    for (int i = 0; !g_buf && i < 3; i++) {
        if (tries[i] < MIN_LINES || (i > 0 && tries[i] == tries[i - 1])) continue;
        if (i > 0) {
            ESP_LOGW(TAG, "%dx%d strip does not fit in internal RAM, trying %d rows",
                     UI_SCREEN_WIDTH, tries[i - 1], tries[i]);
        }
        g_buf = alloc_in(tries[i], false);
        if (g_buf) g_lines = tries[i];
    }
    if (!g_buf && !psram) {
        // Slow, but still flicker-free; the screens' direct-draw fallback is not.
        ESP_LOGW(TAG, "No room in internal RAM, putting the %dx%d strip in PSRAM",
                 UI_SCREEN_WIDTH, lines);
        g_buf = alloc_in(lines, true);
        if (g_buf) {
            g_lines = lines;
            g_in_psram = true;
        }
    }
    if (!g_buf) {
        ESP_LOGE(TAG, "Failed to allocate the strip, screens draw directly");
        return;
    }
    g_bytes = strip_bytes(g_lines);

    g_sprite = new LGFX_Sprite(&M5.Lcd);
    ESP_LOGI(TAG, "Strip ready: %dx%d (%u bytes) in %s", UI_SCREEN_WIDTH, g_lines,
             (unsigned)g_bytes, g_in_psram ? "PSRAM" : "internal RAM");
    log_internal_ram("After the strip");
    stats_reset(esp_timer_get_time());
}

int64_t stats_begin(void)
{
    return g_stats ? esp_timer_get_time() : 0;
}

void stats_end(int64_t start, int bands)
{
    if (start == 0) return;
    int64_t d = esp_timer_get_time() - start;
    g_frame_strip += d;
    g_st.calls++;
    g_st.bands += bands;
}

void frame_begin(void)
{
    if (g_stats_restart) {
        g_stats_restart = false;
        stats_reset(esp_timer_get_time());
    }
    g_frame_strip = 0;
    g_frame_start = g_stats ? esp_timer_get_time() : 0;
}

void frame_end(void)
{
    if (g_frame_start == 0) return;
    int64_t now = esp_timer_get_time();
    int64_t d = now - g_frame_start;
    g_frame_start = 0;
    g_st.frames++;
    g_st.frame_sum += d;
    if (d > g_st.frame_max) g_st.frame_max = d;
    if (g_frame_strip > 0) {
        g_st.busy_frames++;
        g_st.strip_sum += g_frame_strip;
        if (g_frame_strip > g_st.strip_max) g_st.strip_max = g_frame_strip;
    }
    int64_t window = now - g_st.window_start;
    if (window < STATS_WINDOW_US) return;
    // frame: the whole of UIManager::update(); strip: paint() / compose() in
    // the frames that drew through the strip
    ESP_LOGI(TAG, "%d rows %s | %.1f s, %u frames: avg %.2f ms, max %.2f ms | "
             "strip in %u frames: avg %.2f ms, max %.2f ms, %u calls, %u bands",
             g_lines, g_in_psram ? "PSRAM" : "internal", window / 1e6, (unsigned)g_st.frames,
             g_st.frames ? g_st.frame_sum / 1e3 / g_st.frames : 0.0, g_st.frame_max / 1e3,
             (unsigned)g_st.busy_frames,
             g_st.busy_frames ? g_st.strip_sum / 1e3 / g_st.busy_frames : 0.0, g_st.strip_max / 1e3,
             (unsigned)g_st.calls, (unsigned)g_st.bands);
    stats_reset(now);
}

int rows_for(int w)
{
    if (!g_buf || w <= 0 || w > UI_SCREEN_WIDTH) return 0;
    return (int)(g_bytes / ((size_t)w * 2));
}

LGFX_Sprite* shape(int w, int h)
{
    // setBuffer() wraps the memory without taking ownership (deleteSprite()
    // never frees it) and resets the clip rectangle to the new size.
    g_sprite->setBuffer(g_buf, w, h, 16);

    // Text state lives in the sprite object, not the buffer, so it would leak
    // from one screen to the next (Main turns wrapping off, for instance).
    // Start every band from what a freshly created sprite has.
    g_sprite->setFont(&fonts::Font0);
    g_sprite->setTextSize(1);
    g_sprite->setTextDatum(textdatum_t::top_left);
    g_sprite->setTextWrap(true, false);
    g_sprite->setTextPadding(0);
    g_sprite->setCursor(0, 0);
    return g_sprite;
}

LGFX_Sprite* begin_band(int y, int h)
{
    // Point the sprite's row 0 at y rows before the strip, so screen row y is
    // the strip's first row. Rows above y have no memory behind them; the
    // clip rectangle keeps every drawing call out of them (LovyanGFX clips
    // all primitives, text and fills against it).
    uint8_t* origin = static_cast<uint8_t*>(g_buf) - (size_t)y * UI_SCREEN_WIDTH * 2;
    g_sprite->setBuffer(origin, UI_SCREEN_WIDTH, y + h, 16);
    g_sprite->setClipRect(0, y, UI_SCREEN_WIDTH, h);

    // Same text state the code would have found on M5.Lcd.
    g_sprite->setFont(M5.Lcd.getFont());
    g_sprite->setTextStyle(M5.Lcd.getTextStyle());
    g_sprite->setTextWrap(true, false);
    g_sprite->setCursor(0, 0);

    g_sprite->fillRect(0, y, UI_SCREEN_WIDTH, h, UI_COLOR_BLACK);
    g_target = g_sprite;
    return g_sprite;
}

void end_band(void)
{
    // Hand the text state back, as if the band had been drawn on M5.Lcd:
    // incremental drawing after a full repaint used to inherit whatever the
    // repaint left set there.
    M5.Lcd.setFont(g_sprite->getFont());
    M5.Lcd.setTextStyle(g_sprite->getTextStyle());
    g_target = nullptr;
}

LovyanGFX& gfx(void)
{
    return g_target ? *g_target : static_cast<LovyanGFX&>(M5.Lcd);
}

bool composing(void)
{
    return g_target != nullptr;
}

void push(LGFX_Sprite* sprite, int x, int y)
{
    // Tab5 / CrowPanel copy straight into the DSI framebuffer; elsewhere
    // pushSprite() does it. Both are synchronous, so the strip is free again
    // when this returns.
    if (!ui_fb::blit(sprite, x, y)) {
        sprite->pushSprite(x, y);
    }
}

}  // namespace ui_strip

// The console's "strip" command:
//   strip                      what is in use, what is saved, the internal RAM
//   strip <rows> [internal|psram]
//                              save rows and place for the next start
//   strip default              drop what was saved (the build's configuration)
//   strip stats [on|off]       log the drawing time every few seconds
// Runs on the console task; reads the strip's state, which the UI task only
// writes in init(). The stats flag is a bool the UI task reads.
extern "C" void ui_strip_command(const char* args)
{
    using namespace ui_strip;
    while (*args == ' ') args++;

    if (*args == '\0') {
        printf("Strip: %dx%d (%u bytes) in %s; stats %s\n", UI_SCREEN_WIDTH, g_lines,
               (unsigned)g_bytes, g_buf ? (g_in_psram ? "PSRAM" : "internal RAM") : "nothing",
               g_stats ? "on" : "off");
        nvs_handle_t h;
        uint8_t lines = 0, psram = 0;
        bool saved = false;
        if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {
            saved = nvs_get_u8(h, "lines", &lines) == ESP_OK;
            nvs_get_u8(h, "psram", &psram);
            nvs_close(h);
        }
        if (saved) {
            printf("Saved: %u rows in %s (from the next start)\n", lines, psram ? "PSRAM" : "internal RAM");
        } else {
            printf("Saved: nothing (the build's %d rows in %s)\n", CONFIG_USB_MIDI_UI_STRIP_LINES,
                   CONFIG_USB_MIDI_UI_STRIP_PSRAM ? "PSRAM" : "internal RAM");
        }
        printf("Internal RAM: %u free (largest %u); internal DMA: %u free (largest %u)\n",
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
               (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
               (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA),
               (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
        fflush(stdout);
        return;
    }

    if (strncmp(args, "stats", 5) == 0) {
        const char* a = args + 5;
        while (*a == ' ') a++;
        if (strcmp(a, "on") == 0) {
            g_stats_restart = true;
            g_stats = true;
        }
        else if (strcmp(a, "off") == 0) g_stats = false;
        else if (*a != '\0') {
            printf("Usage: strip stats [on|off]\n");
            fflush(stdout);
            return;
        }
        printf("Strip stats %s%s\n", g_stats ? "on" : "off",
               g_stats ? " (logged every 5 s, UI_STRIP)" : "");
        fflush(stdout);
        return;
    }

    nvs_handle_t h;
    if (strcmp(args, "default") == 0) {
        if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
            nvs_erase_all(h);
            nvs_commit(h);
            nvs_close(h);
        }
        printf("Strip: the build's %d rows in %s from the next start (restart)\n",
               CONFIG_USB_MIDI_UI_STRIP_LINES, CONFIG_USB_MIDI_UI_STRIP_PSRAM ? "PSRAM" : "internal RAM");
        fflush(stdout);
        return;
    }

    char* end;
    long lines = strtol(args, &end, 10);
    while (*end == ' ') end++;
    bool psram = false;
    bool ok = end != args && lines >= MIN_LINES && lines <= MAX_LINES;
    if (ok && *end != '\0') {
        if (strcmp(end, "psram") == 0) psram = true;
        else if (strcmp(end, "internal") != 0) ok = false;
    }
    if (!ok) {
        printf("Usage: strip [<rows %d-%d> [internal|psram] | default | stats [on|off]]\n",
               MIN_LINES, MAX_LINES);
        fflush(stdout);
        return;
    }
    bool saved = false;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) == ESP_OK) {
        saved = nvs_set_u8(h, "lines", (uint8_t)lines) == ESP_OK
             && nvs_set_u8(h, "psram", psram ? 1 : 0) == ESP_OK
             && nvs_commit(h) == ESP_OK;
        nvs_close(h);
    }
    if (saved) {
        printf("Strip: %ld rows in %s from the next start (%u bytes; restart)\n", lines,
               psram ? "PSRAM" : "internal RAM", (unsigned)strip_bytes((int)lines));
    } else {
        printf("Strip: could not save the setting\n");
    }
    fflush(stdout);
}
