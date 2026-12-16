#ifndef UI_COMMON_H
#define UI_COMMON_H

#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include "sdkconfig.h"
#include "midi_transport.h"   // midi_tmask_t (picoruby-midi)

#ifdef __cplusplus
extern "C" {
#endif

// Boards roomy enough for the spacious layout: bigger fonts, a 4x3 grid,
// centred pad/knob grids. Screens branch on this rather than on a board
// symbol, so a new large-screen board only has to add its geometry below.
// Everything in the large branches is expressed relative to UI_SCREEN_WIDTH /
// UI_CONTENT_* where the position matters.
#if defined(CONFIG_USB_MIDI_BOARD_M5STACK_TAB5) || \
    defined(CONFIG_USB_MIDI_BOARD_ELECROW_CROWPANEL)
#define UI_LAYOUT_LARGE 1
#endif

// Screen dimensions - board specific
#if defined(CONFIG_USB_MIDI_BOARD_M5STACK_TAB5)
// M5Stack Tab5: 5-inch 1280x720 display
#define UI_SCREEN_WIDTH         1280
#define UI_SCREEN_HEIGHT        720

// Layout constants for Tab5 (larger screen)
#define UI_STATUS_BAR_HEIGHT     40
#define UI_NAV_BAR_HEIGHT        60
#define UI_CONTENT_HEIGHT       (UI_SCREEN_HEIGHT - UI_STATUS_BAR_HEIGHT - UI_NAV_BAR_HEIGHT)  // 620px
#define UI_CONTENT_Y            UI_STATUS_BAR_HEIGHT

// Navigation bar touch zones (3 equal sections)
#define UI_NAV_ZONE_WIDTH       (UI_SCREEN_WIDTH / 3)
#define UI_NAV_ZONE_LEFT_END    426
#define UI_NAV_ZONE_RIGHT_START 854

// Pad configuration for Tab5 (4x3 grid = 12 pads)
#define UI_PAD_COUNT       12
#define UI_PAD_COLS        4
#define UI_PAD_ROWS        3
#define UI_PAD_WIDTH      280
#define UI_PAD_HEIGHT     180
#define UI_PAD_MARGIN      20

// Knob configuration for Tab5 (4x3 grid = 12 knobs).
// The bank strip fits in the margin the pad grid already leaves at the sides,
// so the cells keep the pad dimensions here; only the grid shifts left.
#define UI_KNOB_COUNT      12
#define UI_KNOB_COLS        4
#define UI_KNOB_ROWS        3
#define UI_KNOB_CELL_W    280
#define UI_KNOB_CELL_H    180
#define UI_KNOB_GAP_X      20
#define UI_KNOB_GAP_Y      20
#define UI_KNOB_GRID_X     20
#define UI_KNOB_GRID_Y     60
#define UI_KNOB_R_OUT      68     // Ring outer radius
#define UI_KNOB_R_IN       52     // Ring inner radius
#define UI_KNOB_RING_CY    76     // Ring centre, from the cell's top edge
#define UI_KNOB_LABEL_Y   150     // Label baseline, from the cell's top edge
#define UI_KNOB_TEXT_SIZE   3
#define UI_KNOB_BANK_X   1215     // Bank strip
#define UI_KNOB_BANK_W     50
#define UI_KNOB_BANK_H    140
#define UI_KNOB_BANK_GAP   20

// Layout DSL default gap between cells (and around the grid)
#define UI_LAYOUT_GAP      20

#elif defined(CONFIG_USB_MIDI_BOARD_ELECROW_CROWPANEL)
// Elecrow CrowPanel Advanced 7": 1024x600 display, native landscape
#define UI_SCREEN_WIDTH         1024
#define UI_SCREEN_HEIGHT        600

// Layout constants (same bar heights as the Tab5; only the middle shrinks)
#define UI_STATUS_BAR_HEIGHT     40
#define UI_NAV_BAR_HEIGHT        60
#define UI_CONTENT_HEIGHT       (UI_SCREEN_HEIGHT - UI_STATUS_BAR_HEIGHT - UI_NAV_BAR_HEIGHT)  // 500px
#define UI_CONTENT_Y            UI_STATUS_BAR_HEIGHT

// Navigation bar touch zones (3 equal sections)
#define UI_NAV_ZONE_WIDTH       (UI_SCREEN_WIDTH / 3)
#define UI_NAV_ZONE_LEFT_END    341
#define UI_NAV_ZONE_RIGHT_START 683

// Pad configuration (4x3 grid = 12 pads).
// screen_pad centres the grid: 4*230 + 3*20 = 980 of 1024 across,
// 3*150 + 2*20 = 490 of the 500px content area down.
#define UI_PAD_COUNT       12
#define UI_PAD_COLS        4
#define UI_PAD_ROWS        3
#define UI_PAD_WIDTH      230
#define UI_PAD_HEIGHT     150
#define UI_PAD_MARGIN      20

// Knob configuration (4x3 grid = 12 knobs).
// The grid is shifted left to leave room for the bank strip at the right
// edge: 12 + 4*226 + 3*16 = 964, strip at 972..1016.
#define UI_KNOB_COUNT      12
#define UI_KNOB_COLS        4
#define UI_KNOB_ROWS        3
#define UI_KNOB_CELL_W    226
#define UI_KNOB_CELL_H    150
#define UI_KNOB_GAP_X      16
#define UI_KNOB_GAP_Y      16
#define UI_KNOB_GRID_X     12
#define UI_KNOB_GRID_Y     52
#define UI_KNOB_R_OUT      56     // Ring outer radius
#define UI_KNOB_R_IN       43     // Ring inner radius
#define UI_KNOB_RING_CY    62     // Ring centre, from the cell's top edge
#define UI_KNOB_LABEL_Y   126     // Label baseline, from the cell's top edge
#define UI_KNOB_TEXT_SIZE   2
#define UI_KNOB_BANK_X    972     // Bank strip: 4*112 + 3*16 = 496 of 500px
#define UI_KNOB_BANK_W     44
#define UI_KNOB_BANK_H    112
#define UI_KNOB_BANK_GAP   16

#define UI_LAYOUT_GAP      16

#elif defined(CONFIG_USB_MIDI_BOARD_M5STACK_COREP4X)
// M5Stack CoreP4X: 2.64-inch 480x480 display (square, ~257 ppi).
// Uses the compact layout (no UI_LAYOUT_LARGE): the large one's fixed sizes
// assume a screen 1024px or more across and would run off this one. Only the
// geometry below is sized for 480x480; screens that place things relative to
// UI_SCREEN_* / UI_CONTENT_* grow with it, the compact constants inside the
// screens keep their CoreS3 size (docs/COREP4X.md).
#define UI_SCREEN_WIDTH         480
#define UI_SCREEN_HEIGHT        480

// Layout constants (about 1.5x the CoreS3's bars: same physical size at the
// higher pixel density)
#define UI_STATUS_BAR_HEIGHT     30
#define UI_NAV_BAR_HEIGHT        56
#define UI_CONTENT_HEIGHT       (UI_SCREEN_HEIGHT - UI_STATUS_BAR_HEIGHT - UI_NAV_BAR_HEIGHT)  // 394px
#define UI_CONTENT_Y            UI_STATUS_BAR_HEIGHT

// Navigation bar touch zones (3 equal sections)
#define UI_NAV_ZONE_WIDTH       (UI_SCREEN_WIDTH / 3)
#define UI_NAV_ZONE_LEFT_END    160
#define UI_NAV_ZONE_RIGHT_START 320

// Pad configuration (3x3 grid = 9 pads, for the square screen).
// The compact pad screen starts at x = 10, y = content + 8 with 5px gaps:
// 10 + 3*150 + 2*5 = 470 of 480 across, 8 + 3*122 + 2*5 = 384 of 394 down.
#define UI_PAD_COUNT       9
#define UI_PAD_COLS        3
#define UI_PAD_ROWS        3
#define UI_PAD_WIDTH      150
#define UI_PAD_HEIGHT     122
#define UI_PAD_MARGIN      8

// Knob configuration (3x3 grid = 9 knobs), bank strip at the right edge:
// 6 + 3*136 + 2*6 = 426, strip at 432..474.
#define UI_KNOB_COUNT       9
#define UI_KNOB_COLS        3
#define UI_KNOB_ROWS        3
#define UI_KNOB_CELL_W    136
#define UI_KNOB_CELL_H    124
#define UI_KNOB_GAP_X       6
#define UI_KNOB_GAP_Y       6
#define UI_KNOB_GRID_X      6
#define UI_KNOB_GRID_Y     34     // 3*124 + 2*6 = 384 -> ends at 418 of 424
#define UI_KNOB_R_OUT      44     // Ring outer radius
#define UI_KNOB_R_IN       34     // Ring inner radius
#define UI_KNOB_RING_CY    52     // Ring centre, from the cell's top edge
#define UI_KNOB_LABEL_Y   110     // Label baseline, from the cell's top edge
#define UI_KNOB_TEXT_SIZE   2
#define UI_KNOB_BANK_X    432     // Bank strip: 4*92 + 3*8 = 392 of 394px
#define UI_KNOB_BANK_W     42
#define UI_KNOB_BANK_H     92
#define UI_KNOB_BANK_GAP    8

#define UI_LAYOUT_GAP       8

#else
// M5Stack CoreS3 SE: 320x240 display (default)
#define UI_SCREEN_WIDTH         320
#define UI_SCREEN_HEIGHT        240

// Layout constants
#define UI_STATUS_BAR_HEIGHT     20
#define UI_NAV_BAR_HEIGHT        40
#define UI_CONTENT_HEIGHT       (UI_SCREEN_HEIGHT - UI_STATUS_BAR_HEIGHT - UI_NAV_BAR_HEIGHT)  // 180px
#define UI_CONTENT_Y            UI_STATUS_BAR_HEIGHT

// Navigation bar touch zones (3 equal sections)
#define UI_NAV_ZONE_WIDTH       (UI_SCREEN_WIDTH / 3)
#define UI_NAV_ZONE_LEFT_END    106
#define UI_NAV_ZONE_RIGHT_START 214

// Pad configuration (3x2 grid = 6 pads)
#define UI_PAD_COUNT       6
#define UI_PAD_COLS        3
#define UI_PAD_ROWS        2
#define UI_PAD_WIDTH      95
#define UI_PAD_HEIGHT     75
#define UI_PAD_MARGIN      8

// Knob configuration (3x2 grid = 6 knobs).
// Cells are narrower than the pads' to make room for the bank strip. The ring
// is unaffected -- 30px radius fits either width -- so what is given up is the
// blank space beside it.
#define UI_KNOB_COUNT       6
#define UI_KNOB_COLS        3
#define UI_KNOB_ROWS        2
#define UI_KNOB_CELL_W     92
#define UI_KNOB_CELL_H     86
#define UI_KNOB_GAP_X       5
#define UI_KNOB_GAP_Y       4
#define UI_KNOB_GRID_X      3
#define UI_KNOB_GRID_Y     22
#define UI_KNOB_R_OUT      30     // Ring outer radius
#define UI_KNOB_R_IN       23     // Ring inner radius
#define UI_KNOB_RING_CY    34     // Ring centre, from the cell's top edge
#define UI_KNOB_LABEL_Y    70     // Label baseline, from the cell's top edge
#define UI_KNOB_TEXT_SIZE   1
#define UI_KNOB_BANK_X    292     // Bank strip
#define UI_KNOB_BANK_W     26
#define UI_KNOB_BANK_H     42
#define UI_KNOB_BANK_GAP    4

#define UI_LAYOUT_GAP       6
#endif

// Screen count
#define UI_SCREEN_COUNT         15

// Screen indices
// New screens must be appended: Ruby's UI::SCREEN_* constants mirror these
// values, so renumbering an existing entry would break SD-card scripts.
typedef enum {
    UI_SCREEN_MAIN = 0,
    UI_SCREEN_PADS,
    UI_SCREEN_MIDI_INFO,
    UI_SCREEN_LOGS,
    UI_SCREEN_SCRIPTS,
    UI_SCREEN_SETTINGS,
    UI_SCREEN_TOMBOLA,
    UI_SCREEN_KNOBS,
    UI_SCREEN_XYPAD,
    UI_SCREEN_LAYOUT,     // Script-defined layouts (docs/UI_LAYOUT_DSL.md)
    UI_SCREEN_HOME,       // Tile menu every other screen is reached from
    UI_SCREEN_KEYS,       // On-screen keyboard (docs/KEYS.md)
    UI_SCREEN_SEQUENCER,  // Step / realtime sequencer (docs/SEQUENCER.md)
    UI_SCREEN_BLUETOOTH,  // BLE-MIDI device / host (docs/BLE_MIDI.md); BLE builds only
    UI_SCREEN_TIMER,      // Countdown started by MIDI Start, ends with Stop (docs/TIMER.md)
} ui_screen_index_t;

// What caused a screen switch, reported with UI_EVENT_SCREEN_CHANGE
typedef enum {
    UI_SCREEN_SOURCE_TOUCH = 0,   // Home tile, Home / Back on the nav bar
    UI_SCREEN_SOURCE_SCRIPT,      // UI.show and friends
    UI_SCREEN_SOURCE_SYSTEM,      // The firmware itself (a layout went away)
} ui_screen_source_t;

// BPM configuration
#define UI_BPM_MIN         20.0f
#define UI_BPM_MAX        300.0f
#define UI_BPM_DEFAULT    120.0f

// TAP tempo configuration
#define UI_TAP_TEMPO_SAMPLES     4
#define UI_TAP_TEMPO_TIMEOUT_MS  2000

// Color definitions (RGB565)
typedef enum {
    UI_COLOR_BLACK     = 0x0000,
    UI_COLOR_WHITE     = 0xFFFF,
    UI_COLOR_RED       = 0xF800,
    UI_COLOR_GREEN     = 0x07E0,
    UI_COLOR_BLUE      = 0x001F,
    UI_COLOR_YELLOW    = 0xFFE0,
    UI_COLOR_CYAN      = 0x07FF,
    UI_COLOR_MAGENTA   = 0xF81F,
    UI_COLOR_ORANGE    = 0xFD20,
    UI_COLOR_PURPLE    = 0x8010,
    UI_COLOR_GRAY      = 0x8410,
    UI_COLOR_DARKGRAY  = 0x4208,
    UI_COLOR_NAVY      = 0x000F,
    UI_COLOR_DARKGREEN = 0x03E0,
} ui_color_t;

// Pad color type (for Ruby API)
typedef enum {
    PAD_COLOR_RED     = UI_COLOR_RED,
    PAD_COLOR_GREEN   = UI_COLOR_GREEN,
    PAD_COLOR_BLUE    = UI_COLOR_BLUE,
    PAD_COLOR_YELLOW  = UI_COLOR_YELLOW,
    PAD_COLOR_CYAN    = UI_COLOR_CYAN,
    PAD_COLOR_MAGENTA = UI_COLOR_MAGENTA,
    PAD_COLOR_ORANGE  = UI_COLOR_ORANGE,
    PAD_COLOR_PURPLE  = UI_COLOR_PURPLE,
    PAD_COLOR_WHITE   = UI_COLOR_WHITE,
    PAD_COLOR_GRAY    = UI_COLOR_GRAY,
} pad_color_t;

// Pad button type
typedef enum {
    PAD_TYPE_TRIGGER,    // Fire once on tap
    PAD_TYPE_MOMENTARY,  // ON while pressed
    PAD_TYPE_TOGGLE,     // Toggle ON/OFF
} pad_type_t;

// Pad configuration structure
typedef struct {
    bool assigned;           // Set from Ruby
    char label[16];          // Display label
    pad_color_t color;       // Button color
    pad_type_t type;         // Button type
    bool state;              // Current state (toggle/momentary)
} pad_config_t;

// --- Knobs ----------------------------------------------------------------
// A knob holds a continuous value the user turns by sweeping a finger around
// it. Nothing here knows about MIDI: the Ruby block attached to the knob is
// what sends anything, exactly as it is for pads.
#define UI_KNOB_BANKS       4     // A B C D

typedef enum {
    KNOB_ORIGIN_MIN = 0,    // Gauge grows from the start of the sweep
    KNOB_ORIGIN_CENTER,     // Gauge grows either way from 12 o'clock
} knob_origin_t;

typedef struct {
    bool     assigned;      // Set from Ruby
    char     label[16];     // Display label
    uint16_t color;         // Gauge color (RGB565, shares pad_color_t values)
    float    value;
    float    min, max;
    float    step;          // Quantum; 0 for continuous
    float    initial;       // Where ui_knob_reset() puts it back
    float    sensitivity;   // 1.0 = the gauge tracks the fingertip exactly
    uint8_t  origin;        // knob_origin_t
    bool     notify;        // Queue changes for Ruby (a block is attached)
} knob_config_t;

// Bank 1 is static; banks 2-4 are allocated the first time a script writes to
// them. Four banks of config would otherwise be ~2.3KB of .bss on Tab5, and
// large static buffers here have broken the display before (docs/MEMORY_ALLOCATION.md).
extern knob_config_t  g_knob_bank0[UI_KNOB_COUNT];
extern knob_config_t *g_knob_banks[UI_KNOB_BANKS];

// Every setter runs on the caller's task (usually PicoRuby) and only mutates
// shared state, marking the knob dirty; ScreenKnobs::update() does the drawing.
void ui_knob_set_config(uint8_t bank, uint8_t index, const char* label,
                        uint16_t color, float min, float max, float step,
                        float value, uint8_t origin, float sensitivity,
                        bool notify);
void ui_knob_clear(uint8_t bank, uint8_t index);
void ui_knob_clear_all(void);           // Every bank; frees the allocated ones

float ui_knob_get_value(uint8_t bank, uint8_t index);
// Clamps and quantizes. Returns true when the stored value actually changed,
// which is also the only case that marks the knob dirty or queues an event.
// notify additionally requires the knob to carry a Ruby block.
bool  ui_knob_set_value(uint8_t bank, uint8_t index, float value, bool notify);
// Clamp to the knob's range and snap to its step (what every setter applies)
float ui_knob_quantize(const knob_config_t* k, float value);
bool  ui_knob_reset(uint8_t bank, uint8_t index);
void  ui_knob_notify_all(uint8_t bank); // Re-announce every knob (the [Send] key)

void ui_knob_set_label(uint8_t bank, uint8_t index, const char* label);
void ui_knob_set_color(uint8_t bank, uint8_t index, uint16_t color);
// NULL for an out-of-range index or a bank no script has touched yet; both
// draw as unassigned.
const knob_config_t* ui_knob_get_config(uint8_t bank, uint8_t index);
bool ui_knob_bank_in_use(uint8_t bank);

uint8_t ui_knob_get_bank(void);
void    ui_knob_set_bank(uint8_t bank);

// Repaint tracking for the visible bank only, same as the pads'. Split in two
// because the two kinds of change cost very different amounts to draw: a new
// value only needs the wedge between the old and new angles repainted, while a
// new label or colour needs the whole cell.
void     ui_knob_mark_dirty(uint8_t index);    // Value moved
uint32_t ui_knob_take_dirty(void);
void     ui_knob_mark_repaint(uint8_t index);  // Appearance changed
uint32_t ui_knob_take_repaint(void);

// --- Tombola sequencer ---------------------------------------------------
// Physics runs in normalized units: the polygon's circumradius is 1.0 and the
// origin is the polygon centre, so the same patch behaves identically on the
// 320x240 CoreS3 and the 1280x720 Tab5. Pixels only enter at draw time.
#define UI_TOMBOLA_MAX_BALLS    16
#define UI_TOMBOLA_MIN_SIDES     3
#define UI_TOMBOLA_MAX_SIDES    16
#define UI_TOMBOLA_MAX_SCALE    16

typedef enum {
    TOMBOLA_GRAVITY_DOWN = 0,   // Constant downward pull (classic)
    TOMBOLA_GRAVITY_CENTER,     // Pull toward the polygon centre
    TOMBOLA_GRAVITY_NONE,       // Free floating: even, non-decaying patterns
} tombola_gravity_mode_t;

// Log source type
typedef enum {
    LOG_SOURCE_ESP,      // ESP-IDF ESP_LOGx
    LOG_SOURCE_RUBY,     // PicoRuby puts/print
    LOG_SOURCE_MIDI,     // MIDI messages
} log_source_t;

// MIDI interface type (external clock sources on the Tempo screen)
typedef enum {
    MIDI_INTERFACE_USB,          // USB-MIDI host
    MIDI_INTERFACE_DIN,          // UART (SAM2695)
    MIDI_INTERFACE_BLE,
    MIDI_INTERFACE_USB_DEVICE,   // USB-MIDI device: what the PC sends
    MIDI_INTERFACE_COUNT
} midi_interface_t;

// BPM change callback type
typedef void (*bpm_change_cb_t)(float new_bpm);

// Pad event callback type
typedef void (*pad_event_cb_t)(uint8_t index, bool pressed);

// UI Event types (for Ruby hooks)
typedef enum {
    UI_EVENT_NONE = 0,
    UI_EVENT_BPM_CHANGE,      // BPM was changed via UI
    UI_EVENT_PAD_PRESS,       // Pad was pressed
    UI_EVENT_PAD_RELEASE,     // Pad was released
    UI_EVENT_SYNC_MODE,       // Sync mode was toggled
    UI_EVENT_SCREEN_CHANGE,   // Screen was changed
    UI_EVENT_TOMBOLA_HIT,     // A tombola ball hit a wall
    UI_EVENT_KNOB_CHANGE,     // A knob was turned
    UI_EVENT_KNOB_BANK,       // The visible knob bank was switched
    UI_EVENT_XYPAD_TOUCH,     // An XYPad slot's touch moved through a phase
    UI_EVENT_WIDGET,          // A pad / knob on a layout was operated
    UI_EVENT_KEY,             // A key of the on-screen keyboard went down / up
    UI_EVENT_MIDI_DEVICES,    // MIDI Devices: selection, patch or connection changed
    UI_EVENT_SEQUENCER,       // Sequencer: a step, a pattern switch, an edit on its screen
    UI_EVENT_TIMER,           // Timer: started, a second down, finished, stopped (ui_timer_event_t)
} ui_event_type_t;

typedef enum {
    UI_SEQ_EVENT_STEP = 0,    // = SEQ_EVENT_STEP
    UI_SEQ_EVENT_PATTERN,     // = SEQ_EVENT_PATTERN
    UI_SEQ_EVENT_EDIT,        // The song was changed on the Sequencer screen
} ui_seq_event_t;

typedef enum {
    UI_WIDGET_PRESS = 0,      // Pad pressed
    UI_WIDGET_RELEASE,        // Pad released
    UI_WIDGET_CHANGE,         // Knob value moved
} ui_widget_phase_t;

typedef enum {
    XYPAD_PHASE_DOWN = 0,
    XYPAD_PHASE_MOVE,
    XYPAD_PHASE_UP,
} xypad_phase_t;

// UI Event structure
typedef struct {
    ui_event_type_t type;
    union {
        float bpm;           // For UI_EVENT_BPM_CHANGE
        struct {
            uint8_t index;   // For UI_EVENT_PAD_*
            bool state;
        } pad;
        bool sync_mode;      // For UI_EVENT_SYNC_MODE
        struct {
            uint8_t index;   // For UI_EVENT_SCREEN_CHANGE (ui_screen_index_t)
            uint8_t from;
            uint8_t source;  // ui_screen_source_t
            int16_t layout;  // Layout id when index is UI_SCREEN_LAYOUT, else -1
        } screen;
        struct {
            uint8_t ball;    // For UI_EVENT_TOMBOLA_HIT
            uint8_t side;
            uint8_t note;
            uint8_t velocity;
        } tombola;
        struct {
            uint8_t bank;    // For UI_EVENT_KNOB_CHANGE
            uint8_t index;
            bool    final;   // Last one of a drag, sent on release
            float   value;
        } knob;
        uint8_t knob_bank;   // For UI_EVENT_KNOB_BANK
        struct {
            uint8_t pad;     // For UI_EVENT_XYPAD_TOUCH: which pad (ui_xypad_* id)
            uint8_t slot;    // 0-based
            uint8_t phase;   // xypad_phase_t
            uint8_t channel;
            uint8_t note;
            float   bend_semitones;  // Meaningful when the slot's x_mode is :note
            float   x;               // Meaningful when the slot's x_mode is :cc
            float   y;
        } xypad;
        struct {
            uint16_t layout; // For UI_EVENT_WIDGET: layout id
            uint8_t id;      // Widget index within the layout
            uint8_t kind;    // ui_widget_kind_t
            uint8_t phase;   // ui_widget_phase_t
            bool    state;   // Pad state after the press / release
            bool    final;   // Knob: last change of a drag
            float   value;   // Knob value
        } widget;
        struct {
            uint8_t note;    // For UI_EVENT_KEY
            uint8_t velocity;
            uint8_t channel;
            bool    on;
            uint8_t keys;    // Which keyboard (ui_keys_create / ui_keys_default id)
        } key;
        struct {
            uint8_t kind;    // For UI_EVENT_MIDI_DEVICES: ui_mididev_event_t
            midi_tmask_t from;   // Transport bit (the device for select / connect)
            midi_tmask_t to;     // Transport bit (patches)
            int8_t  channel; // Patches: 0..15, -1 all, -2 clock, -3 several (see sel)
            uint32_t sel;    // Patches: MIDI_ROUTE_SEL_* (0 for the other kinds)
        } mididev;
        struct {
            uint8_t kind;    // For UI_EVENT_SEQUENCER: ui_seq_event_t
            int8_t  pattern; // Step: the playing one; pattern: the new one; edit: the one shown
            int8_t  from;    // Pattern: the one before (else -1)
            int8_t  line;    // Step / edit (-1: the whole pattern)
            uint16_t step;   // Step: grid step, or a realtime line's sixteenth
        } seq;
        struct {
            uint8_t kind;        // For UI_EVENT_TIMER: ui_timer_event_t
            uint16_t remaining;  // Seconds left after this event
        } timer;
    } data;
} ui_event_t;

// Global pad configuration
extern pad_config_t g_pads[UI_PAD_COUNT];

// Drawing functions
void ui_draw_status_bar(const char* title);
// home_enabled / back_enabled grey the two side buttons out when they would
// do nothing (Home while already on Home, Back with nowhere to go back to).
void ui_draw_nav_bar(const char* center_label, bool home_enabled, bool back_enabled);
void ui_draw_button(int x, int y, int w, int h, const char* label, uint16_t bg_color, uint16_t text_color, bool pressed);
void ui_clear_content_area(void);

// MIDI indicator
void ui_set_midi_indicator(bool connected);
bool ui_get_midi_indicator(void);

// Color utilities
uint16_t ui_lighten_color(uint16_t color);
uint16_t ui_darken_color(uint16_t color);

// Pad functions
void ui_pad_set(uint8_t index, const char* label, pad_color_t color, pad_type_t type);
void ui_pad_clear(uint8_t index);
void ui_pad_clear_all(void);
bool ui_pad_get_state(uint8_t index);
void ui_pad_set_state(uint8_t index, bool state);
void ui_pad_set_label(uint8_t index, const char* label);
void ui_pad_set_color(uint8_t index, pad_color_t color);
const pad_config_t* ui_pad_get_config(uint8_t index);

// Pad repaint tracking.
// ui_pad_set/ui_pad_clear/ui_pad_set_label/ui_pad_set_color only mutate the
// shared pad state -- they cannot draw, because they run on the caller's task
// (PicoRuby) and only the UI task may touch the LCD. They instead mark the pad
// dirty here, and ScreenPads::update() repaints whatever it takes.
// ui_pad_take_dirty() returns a bitmask (bit N = pad N) and clears it.
void ui_pad_mark_dirty(uint8_t index);
uint32_t ui_pad_take_dirty(void);

// Tombola functions.
// Every setter here is called from the PicoRuby task and only mutates shared
// state; ui_tombola_tick() (UI task) does the stepping and the drawing.
void ui_tombola_reset(void);          // Restore defaults and drop every ball
void ui_tombola_start(void);
void ui_tombola_stop(void);
bool ui_tombola_running(void);
void ui_tombola_tick(void);           // Physics step, called from ui_update()

// Named parameter access. Keeping this string-keyed lets the Ruby binding stay
// two functions wide no matter how many knobs the sequencer grows.
// Float keys : rotation radius gravity bounce friction spin_transfer ball_size
// Int keys   : sides gravity_mode channel duration velocity_min velocity_max
//              retrigger_ms max_voices transport sound touch_add notify
//              transport_bit (read-only). transport < 0 unsets device:
bool  ui_tombola_set_f(const char* name, float value);
bool  ui_tombola_set_i(const char* name, int value);
float ui_tombola_get_f(const char* name);
int   ui_tombola_get_i(const char* name);

void ui_tombola_set_scale(const uint8_t* notes, int len);
// note < 0 / channel < 0 mean "inherit from the scale / default channel".
int  ui_tombola_add_ball(int note, int channel, uint16_t color, float velocity_scale);
bool ui_tombola_remove_ball(int index);
void ui_tombola_clear_balls(void);
int  ui_tombola_ball_count(void);

// The Tombola as a picoruby-midi transport (docs/TOMBOLA.md). init registers
// it (UIManager::init). Its hits go to device: ("transport") and along the
// routes from its bit; a note sent to it adds a ball playing that note (its
// note off takes it away), Start / Continue / Stop run and stop it.
// get_i("transport_bit") is its bit (0 if the registry was full).
void ui_tombola_init(void);
void ui_tombola_receive(uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3);

// --- XYPad ------------------------------------------------------------------
// Up to five simultaneous touches, each an independent "slot": its own X
// meaning (scale + glide, or a raw CC), its own Y range, channel and hold
// flag. A touch claims the lowest-numbered free slot on touchdown and uses
// that slot's own settings until it is released. Nothing here knows about
// MIDI destinations, CC numbers or velocity -- those live in the Ruby class
// alongside the block that actually sends (mrbgems/picoruby-ui/mrblib/ui.rb),
// exactly as it is for knobs.
//
// Must match MAX_TOUCH_POINTS in ui_manager.h. Kept as a separate constant
// because that one is a C++ constexpr and this header has to stay C-compatible
// (platform_freenove.c and the mrubyc bindings include it as plain C).
#define UI_XYPAD_MAX_TOUCHES  5
#define UI_XYPAD_MAX_SCALE   16    // Same cap as Tombola's scale

typedef enum {
    XYPAD_XMODE_NOTE = 0,      // X: snap to the scale, then glide via pitch bend
    XYPAD_XMODE_CC,            // X: absolute value -> CC, same treatment as Y
} xypad_xmode_t;

typedef struct {
    // --- Configuration (set via ui_xypad_set_f/set_i/set_scale) ---
    uint8_t  x_mode;             // xypad_xmode_t
    uint8_t  scale[UI_XYPAD_MAX_SCALE];
    uint8_t  scale_len;
    float    glide_range;        // Semitones of bend across the full width
    float    x_min, x_max;       // Value range when x_mode is XYPAD_XMODE_CC
    float    y_min, y_max;
    bool     y_invert;
    uint8_t  gate_note;          // Fixed note used to gate when x_mode is CC
    uint8_t  channel;
    bool     hold;

    // --- Runtime state (changes over a touch's lifecycle) ---
    bool     active;             // A finger is currently down on this slot
    bool     latched;            // Held past release because hold was true
    int      touch_id;           // Hardware touch id occupying this slot, -1 if free
    uint8_t  note;                // Sounding note (landed note, or gate_note copy)
    float    bend_semitones;     // -glide_range .. +glide_range (:note only)
    float    x;                   // x_min .. x_max (:cc only)
    float    y;                   // y_min .. y_max
    int16_t  touchdown_x;         // Pixel X at touchdown, for the relative bend
    // Snapshot of the mode/range in effect for this touch, taken at touchdown
    // so a mid-drag config change (pad.slot(n, ...) from the script) cannot
    // flip what an in-progress touch means.
    uint8_t  touch_x_mode;
    float    touch_glide_range;
} xypad_slot_t;

// Any number of pads up to UI_XYPAD_MAX_PADS, each with its slots and a
// transport bit of its own (a device of its own on the MIDI Devices screen,
// its own routes out): 0 is the default pad (the one main_task.rb registers as
// the built-in "xypad" and the XYPad screen starts on), 1.. the ones scripts
// make (UI::XYPad.new). Every call names the pad first; one that is not open
// is ignored (getters give defaults). Implemented in ui_xypad.cpp.
#define UI_XYPAD_MAX_PADS     4
#define UI_XYPAD_DEFAULT      0

int  ui_xypad_default(void);                   // UI_XYPAD_DEFAULT, made on first use (-1: no memory)
int  ui_xypad_create(void);                    // A fresh pad: its id, or -1 if none is free
void ui_xypad_destroy(int pad);                // Its transport goes; the default is only reset
bool ui_xypad_alive(int pad);
uint32_t ui_xypad_generation(int pad);         // Bumped by reset / close: views drop their touches
// The pad the XYPad screen shows (the default unless another was shown and
// is still open)
void ui_xypad_set_shown(int pad);
int  ui_xypad_shown(void);
// A script ended: its pads close, the default goes back to defaults
void ui_xypad_cleanup(void);

void ui_xypad_reset(int pad);                  // Every slot back to defaults, drops all touches
void ui_xypad_set_max_touches(int pad, uint8_t n);   // Clamped to UI_XYPAD_MAX_TOUCHES
uint8_t ui_xypad_get_max_touches(int pad);

// Named-parameter access per slot (index 0-based), the same shape as Tombola's
// ui_tombola_set_f/set_i: keeps the mrubyc binding two functions wide no
// matter how many slot parameters exist. Only the configuration fields are
// touched -- an in-progress touch's runtime state is left alone, except for
// the hold-release transition documented on the definition.
// Float keys : glide_range x_min x_max y_min y_max
//              touch_glide_range (read-only; the glide_range snapshotted for
//              whichever touch currently occupies the slot, see xypad_slot_t)
// Int keys   : x_mode y_invert gate_note channel hold
bool  ui_xypad_set_f(int pad, uint8_t index, const char* name, float value);
bool  ui_xypad_set_i(int pad, uint8_t index, const char* name, int value);
float ui_xypad_get_f(int pad, uint8_t index, const char* name);
int   ui_xypad_get_i(int pad, uint8_t index, const char* name);

void    ui_xypad_set_scale(int pad, uint8_t index, const uint8_t* notes, uint8_t len);
uint8_t ui_xypad_get_scale(int pad, uint8_t index, uint8_t* out, uint8_t max_len);  // Returns the count

// A pad as a picoruby-midi transport that only sends (docs/XYPAD.md).
// Ruby still makes its MIDI (UI::XYPad); it hands each message to dispatch,
// which forwards it along the routes from the pad's bit (filters and
// listeners included). targets is where a message would go, taken at a
// touch's down and kept for the rest of it.
midi_tmask_t ui_xypad_transport_bit(int pad);   // 0 if none (closed, or the registry was full)
midi_tmask_t ui_xypad_targets(int pad, uint8_t cin, uint8_t b1);
void         ui_xypad_dispatch(int pad, midi_tmask_t route, uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3);

// NULL for an out-of-range index or a pad never opened (a closed one still
// answers, so a view can fade it out); the screen draws it as an empty slot.
const xypad_slot_t* ui_xypad_get_slot(int pad, uint8_t index);

// Driven by an XYPadView's touch handlers. content_x/y/w/h describe the pad's
// area in screen pixels, which is what X/Y get mapped against. Finds/frees the
// slot itself and returns which one it used (-1 when down finds no free slot,
// or move/up are called for a touch that never claimed one), so the view
// knows what to (re)draw without keeping its own touch-to-slot map.
int ui_xypad_touch_down(int pad, int touch_id, int x, int y, int content_x, int content_y, int content_w, int content_h);
int ui_xypad_touch_move(int pad, int touch_id, int x, int y, int content_x, int content_y, int content_w, int content_h);
int ui_xypad_touch_up(int pad, int touch_id);

// --- Keys -------------------------------------------------------------------
// An on-screen keyboard of 1 to 7 octaves (13 to 85 keys) that is also a
// picoruby-midi transport (docs/KEYS.md). Implemented in ui_keys.cpp.
//
// As a source, a touched key sends its note on / off from the UI task, in C,
// to the keyboard's own destinations (out_mask) and to wherever MIDI.route
// sends what comes from its transport bit -- the same latency argument as
// Tombola's. As a destination (MIDI::Device.new(keys), MIDI.route(x, keys))
// incoming notes light the keys, so the keyboard can mirror what another
// instrument plays.
//
// Any number of keyboards up to UI_KEYS_MAX, each with a model, a transport
// bit of its own (a device of its own on the MIDI Devices screen, its own
// routes in and out) and an id: 0 is the default keyboard (the one
// main_task.rb registers as the built-in "keys" and the Keys screen starts
// on), 1.. are the ones scripts make (UI::Keys.new). A model is allocated the
// first time its slot is used and kept for reuse: the per-note tables are
// ~1.5KB, which is not something to leave in .bss (docs/MEMORY_ALLOCATION.md),
// and the UI task may still be drawing a keyboard as it is closed.
#define UI_KEYS_MAX           8
#define UI_KEYS_DEFAULT       0
#define UI_KEYS_MIN_OCTAVES   1
#define UI_KEYS_MAX_OCTAVES   7
#define UI_KEYS_MAX_KEYS     (UI_KEYS_MAX_OCTAVES * 12 + 1)   // 85

typedef enum {
    KEYS_VELOCITY_FIXED = 0,   // Always the configured velocity
    KEYS_VELOCITY_POSITION,    // Softer near the top of a key, louder at its bottom
} keys_velocity_mode_t;

// Making and closing keyboards (any task).
int  ui_keys_default(void);              // UI_KEYS_DEFAULT, made on first use (-1: no memory)
int  ui_keys_create(void);               // A fresh keyboard with defaults: its id, or -1 if none is free
void ui_keys_destroy(int id);            // Its transport goes; the default is only reset
bool ui_keys_alive(int id);
// The keyboard the Keys screen shows (the default unless another was shown
// and is still open)
void ui_keys_set_shown(int id);
int  ui_keys_shown(void);

// Every setter may be called from any task; drawing happens on the UI task.
// An id that is not open is ignored (getters give 0 / defaults).
void ui_keys_reset(int id);              // Defaults, lights and key colours cleared

// Named parameters, string-keyed like Tombola's.
// Int keys: octaves low channel velocity velocity_mode slide labels notify
//           out_mask white_color black_color press_color light_color
//           transport_bit (read-only)
// low is moved down to the nearest white key; octaves is clamped to
// UI_KEYS_MIN_OCTAVES..UI_KEYS_MAX_OCTAVES and low so the top key fits 0..127.
bool ui_keys_set_i(int id, const char* name, int value);
int  ui_keys_get_i(int id, const char* name);

// Per-note colour (RGB565), shown while the key is neither pressed nor lit.
// color < 0 clears it back to plain white / black.
void ui_keys_set_key_color(int id, int note, int color);
int  ui_keys_get_key_color(int id, int note);    // -1 when not set
void ui_keys_clear_key_colors(int id);
// Colour incoming notes on a channel light their key with; color < 0 clears
// it back to light_color.
void ui_keys_set_channel_color(int id, int channel, int color);

// The keyboard as a destination: what its transport's send_packet does.
// Note on / off light and unlight keys, All Notes Off / All Sound Off and
// System Reset clear the lights.
void ui_keys_receive(int id, uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3);
void ui_keys_clear_lights(int id);

bool ui_keys_is_lit(int id, int note);           // Lit by incoming MIDI
bool ui_keys_is_pressed(int id, int note);       // Held down by a finger

// A script ended: its keyboards close, the default goes back to defaults
// (any task, including the MIDI clock's).
void ui_keys_cleanup(void);

// --- Sequencer --------------------------------------------------------------
// A step / realtime sequencer of up to 16 lines and 16 patterns that is also
// a picoruby-midi transport (docs/SEQUENCER.md). The song model and playback
// are seq_engine.c; ui_sequencer.cpp runs it on a task of its own and
// implements this API.
//
// It plays on the MIDI clock it receives as a destination (F8, and Start /
// Continue / Stop / Song Position), and takes the notes it receives as the
// chord to place on the grid. What it plays goes, in C, to its own
// destinations (out_mask) and wherever MIDI.route sends what comes from its
// transport bit. Always there on a board with a display (ui_seq_init from
// UIManager::init); a script's end stops it but keeps the song.
//
// Every function may be called from any task.
#define UI_SEQ_PATTERN_EDIT  (-2)    // The pattern being edited (follows the playing one)

void ui_seq_init(void);                  // UIManager::init
void ui_seq_cleanup(void);               // A script ended: stopped, out_mask cleared
void ui_seq_reset(int lines);            // An empty song of `lines` lines (1..16)

// Named parameters. The name decides what `pattern` / `line` mean:
//   song     (both ignored): out_mask play_pattern (set: picks it, queued
//            while running) edit_pattern (-1 follows) switch chain_on
//            bpm_x100 temporary restored armed (the line recording, -1
//            none; set false for a grid line); set-only: mark_clean
//            mark_saved; read-only: transport_bit running line_count
//            next_pattern chain_len song_tick pattern_tick song_notes edits
//            dirty autosave_due recording rec_open rec_dropped; events
//            for UI_EVENT_SEQUENCER: step_events (bit n: line n's steps),
//            pattern_events / edit_events (0 / 1); all off at a script's end
//   line     (line):          mode channel mute velocity gate quantize rec_mode
//   pattern  (pattern):       length (0 auto, 1..8 bars); read-only: used ticks
//   pattern line (both):      steps rate bars program bank_msb bank_lsb
//            (-1: none; a change to the playing pattern is sent at once);
//            read-only: ticks
// `pattern` may be UI_SEQ_PATTERN_EDIT. set returns false for an unknown name
// or a value out of range.
bool ui_seq_set_i(int pattern, int line, const char* name, int value);
int  ui_seq_get_i(int pattern, int line, const char* name);
// Names: line < 0 is the song's
bool ui_seq_set_name(int line, const char* name);
int  ui_seq_get_name(int line, char* buf, int size);

int  ui_seq_add_line(void);              // Index, or -1 with 16 lines
bool ui_seq_remove_line(int line);
bool ui_seq_clear_pattern(int pattern);
bool ui_seq_copy_pattern(int src, int dst);
// One line of a pattern over another (notes and steps / rate / bars)
bool ui_seq_copy_line(int src_pattern, int src_line, int dst_pattern, int dst_line);

// Grid notes (positions and lengths in steps): see seq_grid_place & co.
int  ui_seq_place(int pattern, int line, int step, int len,
                  const uint8_t* notes, const uint8_t* velocities, int n);
int  ui_seq_remove(int pattern, int line, int step, int note);   // note < 0: all at step
bool ui_seq_set_length(int pattern, int line, int step, int len);
// Realtime notes (positions and lengths in ticks, 96 PPQN)
bool ui_seq_add_event(int pattern, int line, int pos, int len, int note, int velocity);
// line < 0: every line; mode < 0: grid and realtime
void ui_seq_clear(int pattern, int line, int mode);
// Copies notes from index `start` as pos, len, note, velocity quadruples
// into out (room for `max` notes). Returns how many.
int  ui_seq_notes_read(int pattern, int line, int mode, int start, int* out, int max);

// The chord placed on the grid: the last one played into it, or set here
int  ui_seq_get_chord(uint8_t* notes, uint8_t* velocities, int max);
void ui_seq_set_chord(const uint8_t* notes, const uint8_t* velocities, int n);
int  ui_seq_get_chain(uint8_t* patterns, uint8_t* repeats, int max);
bool ui_seq_set_chain(const uint8_t* patterns, const uint8_t* repeats, int n);

// The sequencer as a destination: what its transport's send_packet does
void ui_seq_receive(uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3);

// Files (.mseq). File I/O is Ruby's -- only PicoRuby's VFS reaches /sd --
// so C turns the song into pieces and back. One write and one read at a
// time. Writing copies the song first (begin), so edits made while Ruby
// writes cannot tear the file. dump_end tells what the file was: saved by
// name (no longer dirty) and / or the autosave.
bool ui_seq_dump_begin(bool dirty_flag);
int  ui_seq_dump_next(uint8_t* buf, int cap);       // 0 once done; cap >= UI_SEQ_DUMP_MAX
void ui_seq_dump_end(bool saved, bool autosave);
#define UI_SEQ_DUMP_MAX  (8 + 4 + 512 * 8)
// Reading: nothing changes until commit, which checks the file and swaps the
// song in (autosave: it was the autosave, whose dirty flag is kept). Returns
// 0 or a negative error (ui_seq_load_error_name).
bool ui_seq_load_begin(void);
int  ui_seq_load_feed(const uint8_t* data, int len);
int  ui_seq_load_commit(bool autosave);
void ui_seq_load_abort(void);
const char* ui_seq_load_error_name(int err);

// What the screen's File sheet asks Ruby to do: the operation, and the file
// name (without directory or extension) in name.
typedef enum {
    UI_SEQ_REQ_NONE = 0,
    UI_SEQ_REQ_SAVE,       // Under its name (a new one if it has none)
    UI_SEQ_REQ_SAVE_NEW,   // Under a new name
    UI_SEQ_REQ_LOAD,
    UI_SEQ_REQ_NEW,        // An empty song
    UI_SEQ_REQ_DELETE,
    UI_SEQ_REQ_LIST,       // List the files again
} ui_seq_request_t;
int  ui_seq_take_request(char* name, int size);
void ui_seq_set_files(const char* names);           // Newline-separated, for the sheet
void ui_seq_set_status(const char* message);        // Shown in the header for a while

// --- Layouts ----------------------------------------------------------------
// Script-defined screens of pads, knobs, XYPad... placed on a grid by Ruby
// (docs/UI_LAYOUT_DSL.md). Any number live at once (memory permitting), each a
// Home tile, all shown through UI_SCREEN_LAYOUT. A layout is known by its id,
// 0..UI_LAYOUT_MAX_ID, which Ruby picks. Implemented in ui_layout.cpp.
#define UI_LAYOUT_MAX_ID    0x7FFF
#define UI_LAYOUT_MAX_WIDGETS 64   // LayoutDef::dirty has a bit per widget
#define UI_LAYOUT_TITLE_LEN   24

typedef enum {
    UI_WIDGET_PAD = 0,
    UI_WIDGET_KNOB,
    UI_WIDGET_XYPAD,      // A pad (xypad.id), drawn by an XYPadView of its own
    UI_WIDGET_TOMBOLA,    // Likewise the Tombola's
    UI_WIDGET_KEYS,       // A keyboard (keys.id), drawn by a KeysView of its own
    UI_WIDGET_TEMPO,      // Likewise the Tempo screen's
    UI_WIDGET_SEQUENCER,  // Likewise the Sequencer's
    UI_WIDGET_ENVELOPE,   // ADSR editor (docs/ENVELOPE.md)
    UI_WIDGET_TIMER,      // The Timer screen's view (docs/TIMER.md)
} ui_widget_kind_t;

// An ADSR envelope edited by dragging its breakpoints (docs/ENVELOPE.md).
// Times in ms, sustain 0..1. Like a knob, nothing here sends anything: Ruby
// reads the values back when it is told they moved.
#define UI_ENV_ATTACK   0
#define UI_ENV_DECAY    1
#define UI_ENV_SUSTAIN  2
#define UI_ENV_RELEASE  3

typedef struct {
    char     label[16];
    uint16_t color;
    bool     notify;        // Ruby wants change events (a block or to:)
    float    adsr[4];       // UI_ENV_* order
    float    initial[4];    // Where ui_layout_envelope_reset() puts it back
    float    max_time;      // ms of an A / D / R segment at full length
} envelope_config_t;

typedef struct {
    uint8_t kind;          // ui_widget_kind_t
    int16_t x, y, w, h;    // Screen pixels, resolved by Ruby
    union {
        pad_config_t      pad;
        knob_config_t     knob;
        envelope_config_t env;
        struct {
            int8_t id;     // UI_WIDGET_KEYS: which keyboard (ui_keys_*)
        } keys;
        struct {
            int8_t id;     // UI_WIDGET_XYPAD: which pad (ui_xypad_*)
        } xypad;
    };
} ui_widget_t;

// Defining a layout (PicoRuby task): begin, add each widget (each returns its
// id, or -1), commit. Nothing is visible until commit swaps the whole layout
// in, replacing whatever was in that slot.
bool ui_layout_begin(int slot, const char* title);
int  ui_layout_add_pad(int x, int y, int w, int h, const char* label,
                       uint16_t color, uint8_t type);
int  ui_layout_add_knob(int x, int y, int w, int h, const char* label,
                        uint16_t color, float min, float max, float step,
                        float value, uint8_t origin, float sensitivity,
                        bool notify);
int  ui_layout_add_envelope(int x, int y, int w, int h, const char* label,
                            uint16_t color, float attack, float decay,
                            float sustain, float release, float max_time,
                            bool notify);
int  ui_layout_add_view(uint8_t kind, int x, int y, int w, int h);
// A keyboard (ui_keys_* id). Any number per layout, each a keyboard of its own.
int  ui_layout_add_keys(int x, int y, int w, int h, int keys_id);
// An XYPad (ui_xypad_* id). Any number per layout, each a pad of its own.
int  ui_layout_add_xypad(int x, int y, int w, int h, int pad_id);
bool ui_layout_commit(void);
void ui_layout_delete(int slot);

// Operating a widget from Ruby (PicoRuby task). Changes are drawn by the UI
// task. ui_layout_knob_set_value returns whether the value moved.
bool  ui_layout_pad_state(int slot, int id);
void  ui_layout_set_label(int slot, int id, const char* label);
void  ui_layout_set_color(int slot, int id, uint16_t color);
float ui_layout_knob_value(int slot, int id);
bool  ui_layout_knob_set_value(int slot, int id, float value);
bool  ui_layout_knob_reset(int slot, int id);
// Envelope values in UI_ENV_* order; false if there is no such envelope.
// _set leaves a negative argument's value as it is and returns whether
// anything moved (clamped and rounded as a drag would).
bool  ui_layout_envelope_get(int slot, int id, float out[4]);
bool  ui_layout_envelope_set(int slot, int id, float attack, float decay,
                             float sustain, float release);
bool  ui_layout_envelope_reset(int slot, int id);
// Clamp and round one value the way every setter does
float ui_env_quantize(const envelope_config_t* e, int stage, float value);

// Queues a layout knob change, coalesced per knob like ui_knob_event_post
void ui_widget_knob_event_post(int layout, uint8_t id, float value, bool final);
// Queues "this envelope moved", coalesced per envelope. Carries no values:
// Ruby reads all four when it gets the event.
void ui_widget_env_event_post(int layout, uint8_t id, bool final);

bool ui_layout_exists(int slot);
int  ui_layout_last_shown(void);                 // -1 before any was shown
// The next live layout id after `after` (-1 for the first), or -1. Ids go up
// in the order Ruby defined the layouts.
int  ui_layout_next(int after);
int  ui_layout_count(void);
void ui_layout_title(int slot, char* buf, int len);
// The script that defined them is gone: drop every layout. Any task.
void ui_layout_cleanup(void);

// --- MIDI Devices -------------------------------------------------------------
// The devices the MIDI Devices screen patches between (docs/UI_MIDI_DEVICES.md),
// each a picoruby-midi transport bit. Patches are MIDI.route's route table;
// this keeps the device list, the program's IN / OUT selection and the saved
// patches (NVS). Implemented in ui_midi_devices.cpp.
#define UI_MIDIDEV_MAX      16   // = MIDI_TRANSPORT_REGISTRY_SIZE
#define UI_MIDIDEV_KEY_LEN  12
#define UI_MIDIDEV_NAME_LEN 16

enum {
    UI_MIDIDEV_BUILTIN = 0x01,   // The firmware's: survives scripts, its patches are saved
    UI_MIDIDEV_STANDBY = 0x02,   // Not started yet, no bit (AMY until first used)
    UI_MIDIDEV_NO_OUT  = 0x04,   // Only sends: no MIDI OUT column (Tempo)
};

typedef enum {
    UI_MIDIDEV_EVENT_SELECT_IN = 0,   // No longer sent (the Prog IN / OUT became Script)
    UI_MIDIDEV_EVENT_SELECT_OUT,
    UI_MIDIDEV_EVENT_PATCH,
    UI_MIDIDEV_EVENT_UNPATCH,
    UI_MIDIDEV_EVENT_CONNECT,
    UI_MIDIDEV_EVENT_DISCONNECT,
} ui_mididev_event_t;

typedef struct {
    midi_tmask_t bit;                   // Transport bit, 0 while standby
    uint8_t  flags;                     // UI_MIDIDEV_*
    uint16_t color;                     // RGB565
    char     key[UI_MIDIDEV_KEY_LEN];   // Built-ins: what NVS knows it by
    char     name[UI_MIDIDEV_NAME_LEN];
} ui_mididev_t;

// Registering (PicoRuby task). A device is found again by its key (built-ins)
// or its bit: registering it again renames it. bit 0 registers a built-in
// standby. Returns the entry's index, or -1 when the list is full.
int  ui_mididev_register(const char* key, const char* name, midi_tmask_t bit,
                         uint16_t color, bool builtin);
bool ui_mididev_unregister(midi_tmask_t bit);
// A standby device started and got its bit
bool ui_mididev_activate(const char* key, midi_tmask_t bit);
// Mark a built-in as only sending (UI_MIDIDEV_NO_OUT)
void ui_mididev_set_no_out(const char* key);
// The same for any listed device, by its bit (a script's UI::XYPad)
void ui_mididev_set_no_out_bit(midi_tmask_t bit);

// Reading (any task)
int  ui_mididev_count(void);
bool ui_mididev_get(int index, ui_mididev_t* out);
int  ui_mididev_find_bit(midi_tmask_t bit);      // index, or -1
midi_tmask_t ui_mididev_connected_mask(void);    // Transports that are up
uint32_t ui_mididev_serial(void);                // Bumped on every change

// The script as a device, "Script": picoruby-midi's virtual port. Sending to
// it is output from it (along its routes, the script's midi_out); routes into
// it are the script's midi_in. Registered by UIManager::init, first in the list.
void         ui_mididev_script_init(void);
midi_tmask_t ui_mididev_script_bit(void);   // 0 if there is none

// What a patch passes is a route selection (midi_route.h): MIDI_ROUTE_SEL_ALL
// for everything, else any of channels 0..15 (bits 0..15), the clock
// (MIDI_ROUTE_SEL_CLOCK) and SysEx (MIDI_ROUTE_SEL_SYSEX). 0: no patch.

// Patches from the screen (UI task), saved when both are built-ins.
// set_patch replaces the route between two entries (sel 0 removes it);
// toggle_patch removes it, or patches everything when there is none.
void ui_mididev_set_patch(int from, int to, uint32_t sel);
void ui_mididev_toggle_patch(int from, int to);
// What the routes between two entries pass, or 0
uint32_t ui_mididev_patch_selection(int from, int to);

// Saved patches (NVS)
int  ui_mididev_restore(void);                   // Route them again; how many
bool ui_mididev_save(void);                      // Save the live ones
// A standby device something needs (a saved patch, the selection): copies its
// key and clears the request. Polled by Ruby, which starts it.
bool ui_mididev_take_wanted(char* key, int len);

void ui_mididev_tick(void);      // UI task: connection changes -> events
void ui_mididev_cleanup(void);   // A script ended (any task)

// Saved here by bit too: is it a built-in, and under what key (NVS)
bool ui_mididev_builtin_key(midi_tmask_t bit, char* key, int len);
// The built-in by key: its bit (0 while standby / unknown)
midi_tmask_t ui_mididev_bit_of_key(const char* key);

// --- Named filters --------------------------------------------------------------
// MIDI::Filter as the MIDI Devices screen sees it (docs/MIDI_FILTER_REGISTRY.md):
// the filters Ruby registered (their names and declared parameters) and the
// chain of filters on each patch. The filters themselves run in Ruby; Ruby
// mirrors its chains here and applies the ones the screen changes (each
// chain has a revision for that). Chains between built-ins are saved (NVS
// "chains"). Implemented in ui_filters.cpp.
#define UI_FILTER_MAX          16
#define UI_FILTER_NAME_LEN     16
#define UI_FILTER_LABEL_LEN    12
#define UI_FILTER_PARAM_MAX    16
#define UI_FILTER_CHOICE_MAX    8
#define UI_FILTER_CHOICE_LEN    8
#define UI_FILTER_CHAIN_MAX     4
#define UI_FILTER_CHAINS       16
// A chain as text, "name(param:value,...),name2" at its longest
#define UI_FILTER_CHAIN_TEXT  512

typedef enum {
    UI_FILTER_INT = 0,
    UI_FILTER_ENUM,
    UI_FILTER_BOOL,
    UI_FILTER_NOTE,
    UI_FILTER_CHANNEL,
    UI_FILTER_CHANNELS,                  // A set of channels: bit n = channel n (0..0xFFFF)
} ui_filter_kind_t;

typedef struct {
    char    name[UI_FILTER_LABEL_LEN];
    char    label[UI_FILTER_LABEL_LEN];
    uint8_t kind;                        // ui_filter_kind_t
    uint8_t nchoices;
    int32_t min, max, def, step;         // Values as integers (an enum's index)
    char    choices[UI_FILTER_CHOICE_MAX][UI_FILTER_CHOICE_LEN];
} ui_filter_param_t;

typedef struct {
    char    name[UI_FILTER_NAME_LEN];
    char    label[UI_FILTER_LABEL_LEN];
    uint8_t nparams;
    ui_filter_param_t params[UI_FILTER_PARAM_MAX];
} ui_filter_def_t;

// One filter of a chain: its name and parameter values (by parameter name,
// so they survive the filter being redefined)
typedef struct {
    char    name[UI_FILTER_NAME_LEN];
    uint8_t nvalues;
    char    pnames[UI_FILTER_PARAM_MAX][UI_FILTER_LABEL_LEN];
    int32_t values[UI_FILTER_PARAM_MAX];
} ui_filter_stage_t;

typedef struct {
    uint8_t len;
    ui_filter_stage_t stages[UI_FILTER_CHAIN_MAX];
} ui_filter_chain_t;

typedef enum {
    UI_FILTER_SAVE_NONE = 0,   // A script's: lasts the script
    UI_FILTER_SAVE_LATER,      // A value turned on a panel: saved a moment later, if saved at all
    UI_FILTER_SAVE_NOW,        // The screen's: saved when both ends are built-ins
} ui_filter_save_t;

// Registered filters (PicoRuby task). params is one line per parameter,
// "name|label|kind|min|max|default|step|choice;choice;..." (kind as
// ui_filter_kind_t). Defining a name again replaces it.
bool ui_filter_define(const char* name, const char* label, const char* params);
bool ui_filter_undefine(const char* name);
int  ui_filter_count(void);
bool ui_filter_get(int index, ui_filter_def_t* out);
int  ui_filter_find(const char* name);    // index, or -1

// Bumped whenever a filter is defined or a chain changes
uint32_t ui_filter_serial(void);

// Chains, by patch (transport bits). set replaces the chain (len 0 removes
// it) and returns its new revision (0: the table is full).
bool     ui_filter_chain_get(midi_tmask_t src, midi_tmask_t dst, ui_filter_chain_t* out);
uint32_t ui_filter_chain_set(midi_tmask_t src, midi_tmask_t dst, const ui_filter_chain_t* chain,
                             ui_filter_save_t save);
// Change one value (the screen's parameter page)
void     ui_filter_set_value(midi_tmask_t src, midi_tmask_t dst, int stage, const char* pname,
                             int32_t value);
// The patch went away (the screen took it off): its chain goes, and its saved
// chain when save
void     ui_filter_drop(midi_tmask_t src, midi_tmask_t dst, bool save);
// Saved chains by built-in keys: for a patch with an end on standby (it is
// put on the patch when that end starts)
bool     ui_filter_saved_get(const char* from, const char* to, ui_filter_chain_t* out);
void     ui_filter_saved_set(const char* from, const char* to, const ui_filter_chain_t* chain);
void     ui_filter_saved_drop(const char* from, const char* to);
// How many filters a patch's live / saved chain has (0: none)
int      ui_filter_chain_len(midi_tmask_t src, midi_tmask_t dst);
int      ui_filter_saved_len(const char* from, const char* to);
// Live chains for Ruby to apply: count, then each by index
int      ui_filter_live_count(void);
bool     ui_filter_live_get(int index, midi_tmask_t* src, midi_tmask_t* dst, uint32_t* rev,
                            ui_filter_chain_t* out);
// Text form (Ruby, NVS)
int  ui_filter_chain_format(const ui_filter_chain_t* chain, char* buf, int len);
bool ui_filter_chain_parse(const char* text, ui_filter_chain_t* out);

// Saved chains: put back on the patches that exist (all, or those with the
// built-in key at one end), save the live ones of built-in pairs
void ui_filter_restore(const char* only_key);
void ui_filter_save_live(void);

void ui_filter_tick(void);      // UI task: the delayed save
void ui_filter_cleanup(void);   // A script ended: its filters and chains are gone

// --- Tempo ------------------------------------------------------------------------
// The tempo is a MIDI device that sends clock (docs/TEMPO.md): picoruby-midi's
// MIDI::Clock (one per process), listed on the MIDI Devices screen as "Tempo"
// and routed like any other source (MIDI.route / the MIDI Devices screen). Its
// tempo is the UI's internal BPM; in Sync mode it follows the external clock.
// Implemented in ui_tempo.cpp.
void    ui_tempo_init(void);          // UIManager::init: lists the clock as a device
void    ui_tempo_tick(void);          // UI task, every pass: BPM to / from the clock, Sync
void    ui_tempo_bpm_changed(float bpm);      // UIManager::setBpm: the clock follows
midi_tmask_t ui_tempo_bit(void);      // The clock's transport bit, 0 if there is none
void    ui_tempo_set_running(bool running);   // Sends Start (FA) / Stop (FC)
bool    ui_tempo_running(void);
void    ui_tempo_tap(void);           // One tap of TAP tempo
void    ui_tempo_tap_reset(void);     // Forget the taps so far
bool    ui_tempo_sync(void);          // Following the external clock
void    ui_tempo_set_sync(bool on);   // Only takes when an external clock is there

// --- Timer ------------------------------------------------------------------------
// A countdown (docs/TIMER.md). While armed, MIDI::Clock's Start (the Tempo
// screen's Play, UI::Tempo.start, MIDI::Clock.start) starts it from the time
// set; every second down is a UI_EVENT_TIMER for Ruby, and at 0 it stops the
// clock (MIDI Stop to wherever the tempo is routed). A Stop before that halts
// it where it is. One per process. Implemented in ui_timer.cpp.
#define UI_TIMER_MAX_SECONDS  5999   // 99:59
#define UI_TIMER_DEFAULT_SECONDS 60

typedef enum {
    UI_TIMER_IDLE = 0,        // Showing the time set, waiting for Start
    UI_TIMER_RUNNING,         // Counting down
    UI_TIMER_STOPPED,         // A Stop came before 0: halted at the time left
    UI_TIMER_FINISHED,        // Reached 0 (and sent Stop)
} ui_timer_state_t;

typedef enum {
    UI_TIMER_EVENT_START = 0, // Counting from the time set (remaining = it)
    UI_TIMER_EVENT_TICK,      // One second down (remaining = what is left, 0 last)
    UI_TIMER_EVENT_FINISH,    // Reached 0; Stop has been sent
    UI_TIMER_EVENT_STOP,      // Stopped by a Stop before 0
} ui_timer_event_t;

void ui_timer_tick(void);             // UI task, every pass: watches the clock's Start / Stop
void ui_timer_set_seconds(int seconds);   // 1..UI_TIMER_MAX_SECONDS; the next run if one is going
int  ui_timer_seconds(void);
int  ui_timer_remaining(void);
int  ui_timer_state(void);            // ui_timer_state_t
// Back to the time set. While counting, starts the countdown over (the clock
// keeps running).
void ui_timer_reset(void);
// Armed: Start starts the countdown. by_script: armed from Ruby, which a
// script's end takes back; the screen's Arm button is the user's and stays.
// Disarming clears both.
void ui_timer_set_armed(bool on, bool by_script);
bool ui_timer_armed(void);
uint32_t ui_timer_serial(void);       // Changes with anything the screen shows
void ui_timer_cleanup(void);          // A script ended

// UI Event queue functions (for Ruby hooks)
void ui_event_init(void);
void ui_event_push(const ui_event_t* event);
// Queues a knob change, replacing the value of one already waiting for the
// same knob instead of appending. A drag emits a change every few degrees, and
// only the newest value is worth anything; this keeps the pending count at one
// per knob so a slow poller gets coarser updates rather than a backlog.
void ui_knob_event_post(uint8_t bank, uint8_t index, float value, bool final);
// Queues an XYPad touch phase. MOVE replaces a pending MOVE for the same slot
// the same way knob changes coalesce; DOWN and UP are never coalesced away
// since they are what tells Ruby to gate a note on or off.
void ui_xypad_event_post(uint8_t pad, uint8_t slot, xypad_phase_t phase, uint8_t channel,
                         uint8_t note, float bend_semitones, float x, float y);
bool ui_event_pop(ui_event_t* event);
int ui_event_available(void);

// Get current UI BPM value (for Ruby to read)
float ui_get_bpm(void);

// Set UI BPM value (used by Ruby to seed the on-screen tempo widget
// with a script-supplied initial value).
void ui_set_bpm(float bpm);

// Log functions (for Ruby to output to screen log)
void ui_add_log(const char* text);
void ui_clear_logs(void);

// ESP-IDF log hook (captures ESP_LOGx to screen log)
// serial_vprintf: the real serial output function (before any LCD redirect)
typedef int (*vprintf_like_t)(const char*, va_list);
void ui_log_hook_init_with_serial(vprintf_like_t serial_vprintf);

#ifdef __cplusplus
}
#endif

#endif // UI_COMMON_H
