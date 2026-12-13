#ifndef UI_STRIP_H
#define UI_STRIP_H

#include "ui_common.h"

#ifdef __cplusplus

#include <M5Unified.h>

// One off-screen buffer shared by every screen, drawn through band by band.
//
// Screens used to own a sprite the size of what they repaint: on Tab5 that is
// 1280x620 for the XYPad (1.5MB), 620x620 for the Tombola, 1280x240 for the
// Main top area and 1280x120 for the Log batch -- 3.2MB together, and none of
// them fits in the P4's internal RAM (768KB, of which this firmware has well
// under 400KB left once linked). They all fell back to PSRAM, where a buffer
// several times the 128KB L2 cache makes every pixel the CPU touches a miss.
//
// Instead there is a single strip of UI_SCREEN_WIDTH x LINES pixels
// in internal RAM. paint() splits a rectangle into horizontal bands that fit
// it, renders each band and copies it out before reusing the memory for the
// next. Only one band is ever live, and only the UI task draws, so no screen
// can see another's pixels. The strip is reshaped per call: a narrower
// rectangle gets more rows (the Tombola's 620px play area takes 132 at a time
// on Tab5).
//
// The draw callback renders the whole picture every band; LovyanGFX clips
// what falls outside. That costs a little CPU per band and buys back a
// buffer that lives in internal RAM.
//
// Nothing survives between bands or calls, so callers repaint everything they
// own (no incremental erase against the previous frame).
namespace ui_strip {

// Rows of the full-width strip: CONFIG_USB_MIDI_UI_STRIP_LINES (32 on Tab5
// and CrowPanel: UI_SCREEN_WIDTH x 32 x 2 bytes = 80KB / 64KB; 64 on the
// small screens: 40KB on CoreS3, 61KB on CoreP4X), or what the console's
// "strip <rows>" saved in NVS. On the Tab5, 64 rows (160KB) left 20KB of
// internal DMA RAM; 32 rows leave 91KB and draw 4-14% slower. Fewer rows leave internal RAM to the USB host and ESP-Hosted's BLE
// buffers but mean more bands, and with them more re-renders, per frame;
// "strip stats on" logs what that costs.
//
// Allocates the strip. Called once from UIManager::init(), which runs at the
// very start of app_main, before USB / audio / PicoRuby fragment the heap.
// Internal RAM at the rows asked for, then three quarters and half of them,
// and only then PSRAM -- or PSRAM first when asked for
// (CONFIG_USB_MIDI_UI_STRIP_PSRAM, "strip <rows> psram"). Safe to call
// again (no-op).
void init(void);

// --- Drawing time ("strip stats on"; logged every few seconds) ------------

// Around one UIManager::update(): the frame's whole time and the part of it
// paint() / compose() took
void frame_begin(void);
void frame_end(void);
struct FrameScope {
    FrameScope() { frame_begin(); }
    ~FrameScope() { frame_end(); }
};

// Around one paint() / compose() (0 = not measuring)
int64_t stats_begin(void);
void stats_end(int64_t start, int bands);

// Rows of the given width that fit in the strip; 0 if there is no strip or
// the width does not fit at all.
int rows_for(int w);

// Paints the screen rectangle (x, y, w, h). For each band the strip is
// reshaped to w x band rows, filled with bg, and draw(g, ox, oy) is called
// with (ox, oy) the screen position of the strip's top-left pixel -- draw at
// screen coordinates minus that. The band is then copied to the panel.
//
// Inside compose() the rectangle is drawn straight into the band being
// composed (it already takes screen coordinates), with (ox, oy) = (0, 0).
//
// @return false if there is no strip; nothing was drawn and the caller should
//         draw straight to M5.Lcd instead.
template <typename F>
bool paint(int x, int y, int w, int h, uint16_t bg, F&& draw);

// Composes full-width screen rows [y, y + h) off-screen, band by band, so a
// full repaint (a screen switch, a redraw request) never shows the panel a
// half-drawn frame. For each band, draw() is called with gfx() pointing at the
// band: code that draws through ui_gfx() at plain screen coordinates lands in
// it unchanged -- the band is a full-height canvas whose buffer is shifted so
// only its own rows are backed, and clipped to exactly those rows. Each band
// starts out black and is copied to the panel once draw() returns.
//
// draw() runs once per band, so it must paint the same picture every time it
// is called (no "skip if unchanged" caches on that path).
//
// @return false if there is no strip (or compose() is already running);
//         nothing was drawn and the caller should draw straight to the panel.
template <typename F>
bool compose(int y, int h, F&& draw);

// Repaints the content area (between the status bar and the nav bar) the way
// compose() repaints the screen: cleared and redrawn off-screen, then replaced
// band by band. For a screen's own full repaint from update() -- a list that
// scrolled, a bank that changed -- which would otherwise clear the area on the
// panel and redraw it in view. draw() follows the same rules as compose()'s.
// Without the strip it clears and draws straight on the panel.
template <typename F>
void repaint_content(F&& draw);

// Where UI drawing goes: the band being composed while compose() runs,
// M5.Lcd otherwise. Only the UI task draws, so this needs no locking.
LovyanGFX& gfx(void);

// True while compose() is running.
bool composing(void);

// --- Internals used by paint() -------------------------------------------

// The shared sprite, reshaped to w x h with LovyanGFX's default text state.
// h must not exceed rows_for(w).
LGFX_Sprite* shape(int w, int h);

// Copies a band to (x, y): straight into the DSI framebuffer when there is
// one (ui_fb.h), else pushSprite().
void push(LGFX_Sprite* sprite, int x, int y);

// Starts a compose() band covering screen rows [y, y + h): the shared sprite
// as a full-width, (y + h)-tall canvas backed only for those rows, clipped to
// them and filled black, with M5.Lcd's text state. gfx() returns it until
// end_band().
LGFX_Sprite* begin_band(int y, int h);
void end_band(void);

template <typename F>
bool paint(int x, int y, int w, int h, uint16_t bg, F&& draw)
{
    if (composing()) {
        // Clipped to the rectangle as well as the band, as the strip itself
        // would be: a layout puts other widgets right next to it, and an
        // XYPad ripple must not paint over them.
        LovyanGFX& g = gfx();
        int32_t cx, cy, cw, ch;
        g.getClipRect(&cx, &cy, &cw, &ch);
        int x0 = (x > cx) ? x : cx;
        int y0 = (y > cy) ? y : cy;
        int x1 = (x + w < cx + cw) ? x + w : cx + cw;
        int y1 = (y + h < cy + ch) ? y + h : cy + ch;
        if (x1 > x0 && y1 > y0) {
            g.setClipRect(x0, y0, x1 - x0, y1 - y0);
            g.fillRect(x, y, w, h, bg);
            draw(&g, 0, 0);
            g.setClipRect(cx, cy, cw, ch);
        }
        return true;
    }

    int rows = rows_for(w);
    if (rows <= 0) return false;

    int64_t t0 = stats_begin();
    int bands = 0;
    for (int top = 0; top < h; top += rows) {
        int bandH = (h - top < rows) ? (h - top) : rows;
        LGFX_Sprite* s = shape(w, bandH);
        s->fillScreen(bg);
        draw(static_cast<LovyanGFX*>(s), x, y + top);
        push(s, x, y + top);
        bands++;
    }
    stats_end(t0, bands);
    return true;
}

template <typename F>
bool compose(int y, int h, F&& draw)
{
    int rows = rows_for(UI_SCREEN_WIDTH);
    if (rows <= 0 || composing()) return false;

    int64_t t0 = stats_begin();
    int bands = 0;
    for (int top = 0; top < h; top += rows) {
        int bandH = (h - top < rows) ? (h - top) : rows;
        begin_band(y + top, bandH);
        draw();
        end_band();
        push(shape(UI_SCREEN_WIDTH, bandH), 0, y + top);
        bands++;
    }
    stats_end(t0, bands);
    return true;
}

template <typename F>
void repaint_content(F&& draw)
{
    auto all = [&]() {
        ui_clear_content_area();
        draw();
    };
    if (!compose(UI_CONTENT_Y, UI_CONTENT_HEIGHT, all)) all();
}

}  // namespace ui_strip

// What UI code draws on: write ui_gfx().fillRect(...) where it used to write
// M5.Lcd.fillRect(...), so the same code serves both direct updates and
// ui_strip::compose(). Settings that belong to the panel itself (brightness)
// still go to M5.Lcd.
inline LovyanGFX& ui_gfx(void) { return ui_strip::gfx(); }

#endif // __cplusplus

#ifdef __cplusplus
extern "C" {
#endif
// The console's "strip" command (console_input.c): args after "strip"
void ui_strip_command(const char* args);
#ifdef __cplusplus
}
#endif

#endif // UI_STRIP_H
