/*
 * PicoRuby UI - Platform-specific UI event API
 *
 * This header provides the interface for the mrubyc bindings.
 * The actual implementation is platform-specific.
 */

#ifndef PICORUBY_UI_H_
#define PICORUBY_UI_H_

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Simplified UI Event structure for mrubyc binding */
typedef struct {
    uint8_t type;        /* Event type (see UI_EVENT_* constants) */
    float bpm;           /* For BPM change events */
    uint8_t pad_index;   /* For pad events */
    bool pad_state;      /* For pad events */
    bool sync_mode;      /* For sync mode events */
    uint8_t screen;      /* For screen change events: the new screen */
    uint8_t screen_from;   /* ...the screen left */
    uint8_t screen_source; /* ...0 touch / 1 script / 2 system */
    int16_t screen_layout; /* ...layout id when screen is the layout screen, else -1 */
    uint8_t hit_ball;    /* For tombola hit events */
    uint8_t hit_side;    /* For tombola hit events */
    uint8_t hit_note;    /* For tombola hit events */
    uint8_t hit_velocity;/* For tombola hit events */
    uint8_t knob_bank;   /* For knob events (0-based) */
    uint8_t knob_index;  /* For knob change events (0-based) */
    bool knob_final;     /* For knob change events */
    float knob_value;    /* For knob change events */
    uint8_t xypad_pad;     /* For XYPad touch events: which pad (UI::XYPad id) */
    uint8_t xypad_slot;    /* ...0-based */
    uint8_t xypad_phase;   /* 0=down 1=move 2=up */
    uint8_t xypad_channel;
    uint8_t xypad_note;
    float xypad_bend;      /* Meaningful when the slot's x_mode is :note */
    float xypad_x;         /* Meaningful when the slot's x_mode is :cc */
    float xypad_y;
    uint16_t widget_layout; /* For layout widget events: layout id */
    uint8_t widget_id;     /* ...widget index within the layout */
    uint8_t widget_kind;   /* ...0 pad / 1 knob / 7 envelope */
    uint8_t widget_phase;  /* ...0 press / 1 release / 2 change */
    bool widget_state;     /* ...pad state */
    bool widget_final;     /* ...knob: last change of a drag */
    float widget_value;    /* ...knob value */
    uint8_t key_note;      /* For key events */
    uint8_t key_velocity;  /* ...0 on release */
    uint8_t key_channel;
    bool key_on;
    uint8_t key_keyboard;  /* ...which keyboard (UI::Keys id) */
    uint8_t mididev_kind;  /* For MIDI Devices events: 0 select_in / 1 select_out /
                              2 patch / 3 unpatch / 4 connect / 5 disconnect */
    uint16_t mididev_from; /* ...transport bit (the device for select / connect) */
    uint16_t mididev_to;   /* ...transport bit (patches) */
    int8_t  mididev_channel; /* ...patches: 0..15, -1 all, -2 the clock alone,
                                -3 several (mididev_sel) */
    uint32_t mididev_sel;  /* ...patches: channel bits 0..15, 0x10000 the clock, 0x40000 SysEx */
    uint8_t seq_kind;      /* For Sequencer events: 0 step / 1 pattern / 2 edit */
    int8_t  seq_pattern;   /* ...step: the playing one; pattern: the new one; edit: the one edited */
    int8_t  seq_from;      /* ...pattern: the one before (else -1) */
    int8_t  seq_line;      /* ...step / edit, -1 for none (the whole pattern) */
    uint16_t seq_step;     /* ...step: grid step, or a realtime line's sixteenth */
    uint8_t timer_kind;    /* For Timer events: 0 start / 1 tick / 2 finish / 3 stop */
    uint16_t timer_remaining; /* ...seconds left */
} picoruby_ui_event_t;

/* Event type constants */
#define PICORUBY_UI_EVENT_NONE          0
#define PICORUBY_UI_EVENT_BPM_CHANGE    1
#define PICORUBY_UI_EVENT_PAD_PRESS     2
#define PICORUBY_UI_EVENT_PAD_RELEASE   3
#define PICORUBY_UI_EVENT_SYNC_MODE     4
#define PICORUBY_UI_EVENT_SCREEN_CHANGE 5
#define PICORUBY_UI_EVENT_TOMBOLA_HIT   6
#define PICORUBY_UI_EVENT_KNOB_CHANGE   7
#define PICORUBY_UI_EVENT_KNOB_BANK     8
#define PICORUBY_UI_EVENT_XYPAD_TOUCH   9
#define PICORUBY_UI_EVENT_WIDGET       10
#define PICORUBY_UI_EVENT_KEY          11
#define PICORUBY_UI_EVENT_MIDI_DEVICES 12
#define PICORUBY_UI_EVENT_SEQUENCER    13
#define PICORUBY_UI_EVENT_TIMER        14

/* Platform-specific functions (implemented in ports/) */
bool picoruby_ui_pop_event(picoruby_ui_event_t *event);
int picoruby_ui_events_available(void);
float picoruby_ui_get_bpm(void);
void picoruby_ui_set_bpm(float bpm);

/* Log output to Screen Log */
void picoruby_ui_add_log(const char *text);

/* Pad functions */
void picoruby_ui_pad_set(int index, const char *label, int color, int type);
void picoruby_ui_pad_clear(int index);
void picoruby_ui_pad_clear_all(void);
bool picoruby_ui_pad_get_state(int index);
void picoruby_ui_pad_set_label(int index, const char *label);
void picoruby_ui_pad_set_color(int index, int color);

/* Knobs.
 * Continuous values the user turns with a finger. Nothing here sends MIDI:
 * the Ruby block attached to the knob does that, as it does for pads.
 * bank and index are 0-based. */
void  picoruby_ui_knob_set(int bank, int index, const char *label, int color,
                           float min, float max, float step, float value,
                           int origin, float sensitivity, bool notify);
void  picoruby_ui_knob_clear(int bank, int index);
void  picoruby_ui_knob_clear_all(void);
float picoruby_ui_knob_get_value(int bank, int index);
bool  picoruby_ui_knob_set_value(int bank, int index, float value);
bool  picoruby_ui_knob_reset(int bank, int index);
void  picoruby_ui_knob_set_label(int bank, int index, const char *label);
void  picoruby_ui_knob_set_color(int bank, int index, int color);
bool  picoruby_ui_knob_assigned(int bank, int index);
int   picoruby_ui_knob_count(void);
int   picoruby_ui_knob_banks(void);
int   picoruby_ui_knob_get_bank(void);
void  picoruby_ui_knob_set_bank(int bank);

/* Screen switching. Requests are applied by the UI task; the request
 * functions return false (and queue nothing) for a screen that does not
 * exist or is hidden from the menu. arg is screen-specific (the Knobs bank,
 * the layout slot), -1 for none. */
void picoruby_ui_set_screen(int index);
int  picoruby_ui_current_screen(void);
bool picoruby_ui_request_screen(int index, int arg);
bool picoruby_ui_request_back(void);
bool picoruby_ui_request_step(int dir);
int  picoruby_ui_requested_screen(int *arg);
void picoruby_ui_menu_set_hidden(uint32_t hidden);
uint32_t picoruby_ui_menu_get_hidden(void);

/* Screen facts for the layout DSL: width, height, content x / y / w / h,
 * large-layout flag (0/1), default grid gap. */
void picoruby_ui_display(int out[8]);

/* Layouts (docs/UI_LAYOUT_DSL.md). Defined by begin, add_*, commit; the add
 * functions return the widget id or -1. Rectangles are screen pixels. */
bool  picoruby_ui_layout_begin(int slot, const char *title);
int   picoruby_ui_layout_add_pad(int x, int y, int w, int h, const char *label,
                                 int color, int type);
int   picoruby_ui_layout_add_knob(int x, int y, int w, int h, const char *label,
                                  int color, float min, float max, float step,
                                  float value, int origin, float sensitivity,
                                  bool notify);
int   picoruby_ui_layout_add_envelope(int x, int y, int w, int h, const char *label,
                                      int color, float attack, float decay,
                                      float sustain, float release, float max_time,
                                      bool notify);
int   picoruby_ui_layout_add_view(int kind, int x, int y, int w, int h);
int   picoruby_ui_layout_add_keys(int x, int y, int w, int h, int keys_id);
int   picoruby_ui_layout_add_xypad(int x, int y, int w, int h, int pad_id);
bool  picoruby_ui_layout_commit(void);
void  picoruby_ui_layout_delete(int slot);
bool  picoruby_ui_layout_pad_state(int slot, int id);
void  picoruby_ui_layout_set_label(int slot, int id, const char *label);
void  picoruby_ui_layout_set_color(int slot, int id, int color);
float picoruby_ui_layout_knob_value(int slot, int id);
bool  picoruby_ui_layout_knob_set_value(int slot, int id, float value);
bool  picoruby_ui_layout_knob_reset(int slot, int id);
/* Envelopes (docs/ENVELOPE.md): attack / decay / sustain / release. _set
 * leaves a negative value alone and returns whether anything moved. */
bool  picoruby_ui_layout_envelope_get(int slot, int id, float out[4]);
bool  picoruby_ui_layout_envelope_set(int slot, int id, float attack, float decay,
                                      float sustain, float release);
bool  picoruby_ui_layout_envelope_reset(int slot, int id);

/* A script ended (called from picoruby_esp32_midi_cleanup). Any task. */
void picoruby_ui_cleanup(void);

/* Loading lock (main_task.rb loading /sd): a progress box over the screen,
 * touches ignored. On from power-up; label NULL ends it. */
void picoruby_ui_set_loading(const char *label, int done, int total);

/* Tombola sequencer.
 * Parameters are string-keyed so this bridge stays fixed in size as the
 * sequencer grows knobs; see ui_common.h for the accepted names. */
void  picoruby_ui_tombola_reset(void);
void  picoruby_ui_tombola_start(void);
void  picoruby_ui_tombola_stop(void);
bool  picoruby_ui_tombola_running(void);
bool  picoruby_ui_tombola_set_f(const char *name, float value);
bool  picoruby_ui_tombola_set_i(const char *name, int value);
float picoruby_ui_tombola_get_f(const char *name);
int   picoruby_ui_tombola_get_i(const char *name);
void  picoruby_ui_tombola_set_scale(const uint8_t *notes, int len);
int   picoruby_ui_tombola_add_ball(int note, int channel, int color, float velocity_scale);
bool  picoruby_ui_tombola_remove_ball(int index);
void  picoruby_ui_tombola_clear_balls(void);
int   picoruby_ui_tombola_ball_count(void);
/* The Tombola as a transport: a packet sent to it (note on adds a ball) */
void  picoruby_ui_tombola_receive(int cin, int b1, int b2, int b3);

/* XYPad.
 * Up to five simultaneous touches, each an independent "slot" with its own
 * X meaning (scale + glide, or a raw CC), Y range, channel and hold flag.
 * Parameters are string-keyed like Tombola's so this bridge stays fixed in
 * size; see ui_common.h for the accepted names. index is 0-based. */
int     picoruby_ui_xypad_default(void);
int     picoruby_ui_xypad_create(void);
void    picoruby_ui_xypad_destroy(int pad);
void    picoruby_ui_xypad_set_shown(int pad);
void    picoruby_ui_xypad_reset(int pad);
void    picoruby_ui_xypad_set_max_touches(int pad, int n);
int     picoruby_ui_xypad_get_max_touches(int pad);
bool    picoruby_ui_xypad_set_f(int pad, int index, const char *name, float value);
bool    picoruby_ui_xypad_set_i(int pad, int index, const char *name, int value);
float   picoruby_ui_xypad_get_f(int pad, int index, const char *name);
int     picoruby_ui_xypad_get_i(int pad, int index, const char *name);
void    picoruby_ui_xypad_set_scale(int pad, int index, const uint8_t *notes, int len);
int     picoruby_ui_xypad_get_scale(int pad, int index, uint8_t *out, int max_len);
/* The XYPad as a transport that only sends: its bit, where a message from it
 * would be routed, and one message along those routes (filters included) */
int     picoruby_ui_xypad_transport_bit(int pad);
int     picoruby_ui_xypad_targets(int pad, int cin, int b1);
void    picoruby_ui_xypad_dispatch(int pad, int route, int cin, int b1, int b2, int b3);

/* Keys: the on-screen keyboard, also a picoruby-midi transport
 * (docs/KEYS.md). Parameters are string-keyed like Tombola's; see
 * ui_common.h for the accepted names. Colours are RGB565, -1 to clear. */
int  picoruby_ui_keys_default(void);
int  picoruby_ui_keys_create(void);
void picoruby_ui_keys_destroy(int id);
void picoruby_ui_keys_set_shown(int id);
void picoruby_ui_keys_reset(int id);
bool picoruby_ui_keys_set_i(int id, const char *name, int value);
int  picoruby_ui_keys_get_i(int id, const char *name);
void picoruby_ui_keys_set_key_color(int id, int note, int color);
int  picoruby_ui_keys_get_key_color(int id, int note);
void picoruby_ui_keys_clear_key_colors(int id);
void picoruby_ui_keys_set_channel_color(int id, int channel, int color);
void picoruby_ui_keys_receive(int id, int cin, int b1, int b2, int b3);
void picoruby_ui_keys_clear_lights(int id);
bool picoruby_ui_keys_is_lit(int id, int note);
bool picoruby_ui_keys_is_pressed(int id, int note);

/* Sequencer (docs/SEQUENCER.md): a step / realtime sequencer, also a
 * picoruby-midi transport. Named parameters as ui_common.h lists them;
 * pattern may be PICORUBY_UI_SEQ_PATTERN_EDIT (the one being edited). */
#define PICORUBY_UI_SEQ_PATTERN_EDIT (-2)
void picoruby_ui_seq_reset(int lines);
bool picoruby_ui_seq_set_i(int pattern, int line, const char *name, int value);
int  picoruby_ui_seq_get_i(int pattern, int line, const char *name);
bool picoruby_ui_seq_set_name(int line, const char *name);
int  picoruby_ui_seq_get_name(int line, char *buf, int size);
int  picoruby_ui_seq_add_line(void);
bool picoruby_ui_seq_remove_line(int line);
bool picoruby_ui_seq_clear_pattern(int pattern);
bool picoruby_ui_seq_copy_pattern(int src, int dst);
bool picoruby_ui_seq_copy_line(int src_pattern, int src_line, int dst_pattern, int dst_line);
int  picoruby_ui_seq_place(int pattern, int line, int step, int len,
                           const uint8_t *notes, const uint8_t *velocities, int n);
int  picoruby_ui_seq_remove(int pattern, int line, int step, int note);
bool picoruby_ui_seq_set_length(int pattern, int line, int step, int len);
bool picoruby_ui_seq_add_event(int pattern, int line, int pos, int len, int note, int velocity);
void picoruby_ui_seq_clear(int pattern, int line, int mode);
/* pos, len, note, velocity per note into out (room for max notes) */
int  picoruby_ui_seq_notes_read(int pattern, int line, int mode, int start, int *out, int max);
int  picoruby_ui_seq_get_chord(uint8_t *notes, uint8_t *velocities, int max);
void picoruby_ui_seq_set_chord(const uint8_t *notes, const uint8_t *velocities, int n);
int  picoruby_ui_seq_get_chain(uint8_t *patterns, uint8_t *repeats, int max);
bool picoruby_ui_seq_set_chain(const uint8_t *patterns, const uint8_t *repeats, int n);
void picoruby_ui_seq_receive(int cin, int b1, int b2, int b3);
/* Files: C makes the pieces, Ruby does the I/O (see ui_common.h) */
#define PICORUBY_UI_SEQ_DUMP_MAX (8 + 4 + 512 * 8)
bool picoruby_ui_seq_dump_begin(bool dirty_flag);
int  picoruby_ui_seq_dump_next(uint8_t *buf, int cap);
void picoruby_ui_seq_dump_end(bool saved, bool autosave);
bool picoruby_ui_seq_load_begin(void);
int  picoruby_ui_seq_load_feed(const uint8_t *data, int len);
int  picoruby_ui_seq_load_commit(bool autosave);
void picoruby_ui_seq_load_abort(void);
const char *picoruby_ui_seq_load_error_name(int err);
int  picoruby_ui_seq_take_request(char *name, int size);
void picoruby_ui_seq_set_files(const char *names);
void picoruby_ui_seq_set_status(const char *message);

/* Tempo (docs/TEMPO.md): a MIDI device that sends clock at the UI BPM.
 * tempo_bit is its transport bit (0 when the registry was full). */
int  picoruby_ui_tempo_bit(void);
void picoruby_ui_tempo_set_running(bool running);
bool picoruby_ui_tempo_running(void);
void picoruby_ui_tempo_tap(void);
bool picoruby_ui_tempo_sync(void);
void picoruby_ui_tempo_set_sync(bool on);

/* Timer (docs/TIMER.md): a countdown that MIDI::Clock's Start starts while
 * armed and that sends Stop at 0. state: 0 idle / 1 running / 2 stopped /
 * 3 finished. by_script: armed for the script only (its end takes it back). */
void picoruby_ui_timer_set_seconds(int seconds);
int  picoruby_ui_timer_seconds(void);
int  picoruby_ui_timer_remaining(void);
int  picoruby_ui_timer_state(void);
void picoruby_ui_timer_reset(void);
void picoruby_ui_timer_set_armed(bool on, bool by_script);
bool picoruby_ui_timer_armed(void);

/* MIDI Devices (docs/UI_MIDI_DEVICES.md): the device list, the program's IN /
 * OUT and the saved patches. Devices are picoruby-midi transport bits; key
 * names a built-in ("" for a script's device), bit 0 registers a standby one.
 * Indices are positions in the list, -1 for none. */
int  picoruby_ui_mididev_register(const char *key, const char *name, int bit,
                                  int color, bool builtin);
bool picoruby_ui_mididev_unregister(int bit);
/* Mark built-in `key` as only sending: no MIDI OUT column */
void picoruby_ui_mididev_set_no_out(const char *key);
void picoruby_ui_mididev_set_no_out_bit(int bit);
bool picoruby_ui_mididev_activate(const char *key, int bit);
int  picoruby_ui_mididev_count(void);
/* Copies entry `index`: its bit, flags (1 built-in, 2 standby), key and name */
bool picoruby_ui_mididev_get(int index, int *bit, int *flags, char *key, int key_len,
                             char *name, int name_len);
int  picoruby_ui_mididev_restore(void);
bool picoruby_ui_mididev_save(void);
bool picoruby_ui_mididev_take_wanted(char *key, int len);
int  picoruby_ui_mididev_connected_mask(void);
int  picoruby_ui_mididev_serial(void);

/* Named filters (docs/MIDI_FILTER_REGISTRY.md): the filters registered in
 * Ruby, as the MIDI Devices screen lists them, and the chain on each patch.
 * params: one line per parameter, "name|label|kind|min|max|default|step|
 * choice;choice". Chains go over as text: "name(param:value,...),name2". */
bool picoruby_ui_filter_define(const char *name, const char *label, const char *params);
bool picoruby_ui_filter_undefine(const char *name);
int  picoruby_ui_filter_serial(void);
int  picoruby_ui_filter_live_count(void);
/* Live chain `index`: false when that slot is unused */
bool picoruby_ui_filter_live_get(int index, int *src, int *dst, int *rev, char *text, int len);
/* save: 0 a script's, 1 a panel's value (saved later, if saved at all).
 * Returns the chain's revision, 0 when the table is full. */
int  picoruby_ui_filter_chain_set(int src, int dst, const char *text, int save);

#ifdef __cplusplus
}
#endif

#endif /* PICORUBY_UI_H_ */
