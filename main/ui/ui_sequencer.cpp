// The Sequencer on the device (docs/SEQUENCER.md): its picoruby-midi
// transport, the task that plays it, and the ui_seq_* C API. The song model
// and playback themselves are seq_engine.c.
//
// Whatever arrives on the transport (the clock from MIDI::Clock's esp_timer,
// notes from the MIDI input task, a packet from Ruby) is stamped with the
// time and queued; the sequencer task takes it from there. Forwarding from
// inside send_packet would run a route from inside another route, and keep
// the sender waiting. Between two F8s the task plays three interpolated
// ticks, timed by a one-shot esp_timer from the measured clock period
// (CONFIG_FREERTOS_HZ=100 cannot time 5 ms steps).
//
// The engine is not thread-safe: every call holds s_lock. Its output
// callbacks run with s_lock held and only send MIDI.

#include "ui_sequencer.h"
#include "midi.h"
#include <cstring>
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "esp_timer.h"
#include "esp_log.h"

extern "C" {
#include "midi_transport.h"
#include "midi_route.h"
#if defined(MIDORI_SIM)
#include "sim_rtos.h"
#endif
}

static const char* TAG = "UI_SEQ";

static constexpr int QUEUE_LEN = 64;
static constexpr uint32_t TASK_STACK = 4096;
// Above the MIDI input task (4) and the Ruby VM (3): an F8 plays at once
static constexpr UBaseType_t TASK_PRIO = 5;
static constexpr BaseType_t TASK_CORE = 1;
// A longer gap between two F8s (slower than 10 BPM) is the clock stopping
// and starting again, not its period
static constexpr int64_t MAX_CLOCK_GAP_US = 250000;

enum : uint8_t {
    ITEM_PACKET = 0,
    ITEM_SUBTICK,
};

struct Item {
    uint8_t kind;
    uint8_t cin, b1, b2, b3;
    uint32_t gen;      // ITEM_SUBTICK: the clock it belongs to
    int64_t time;      // When the packet arrived
};

static seq_engine_t* s_eng;
static SemaphoreHandle_t s_lock;
static QueueHandle_t s_queue;
static esp_timer_handle_t s_timer;
static midi_tmask_t s_bit;             // Transport registry bit, 0 if none
static volatile midi_tmask_t s_outMask;   // Destinations of its own, besides the routes
static volatile uint32_t s_dropped;    // Packets the queue had no room for
// UI_EVENT_SEQUENCER for Ruby (UI::Sequencer#on_*): off until a script asks
static volatile bool s_patternEvents;
static volatile bool s_editEvents;
// Steps come many to a beat: they leave the UI event queue this much room
// for the pads and knobs (the queue holds 32)
static constexpr int STEP_EVENTS_MAX_QUEUED = 16;

// Saving (docs/SEQUENCER.md "保存と自動保存"). Edits are counted by the
// engine; these remember the count as of the last save by name / autosave.
static constexpr int64_t AUTOSAVE_QUIET_US = 5000000;    // After the last edit
static constexpr int64_t AUTOSAVE_MAX_US = 60000000;     // Even while edits go on
static constexpr int64_t STATUS_US = 3000000;
static constexpr int MAX_FILES = 64;
static constexpr uint32_t PREVIEW_MS = 400;     // A chord tried from the screen
static uint32_t s_savedEdits;
static uint32_t s_autosavedEdits;
static uint32_t s_lastEditsSeen;
static int64_t s_lastEditUs;
static int64_t s_staleSinceUs;          // When the autosave fell behind
static volatile bool s_stopPending;     // A Stop arrived since the last autosave
static bool s_temporary;                // A script's own song: never autosaved
static bool s_restored;                 // The autosave was loaded since power-up
static seq_engine_t* s_dumpSong;        // What is being written
static seq_dump_t s_dump;
static uint32_t s_dumpEdits;
static seq_loader_t* s_loader;
static int s_reqOp;
static char s_reqName[SEQ_SONG_NAME_LEN + 1];
static char (*s_files)[SEQ_SONG_NAME_LEN + 1];   // Heap, MAX_FILES
static int s_fileCount;
static uint32_t s_filesSerial;
static char s_status[32];
static int64_t s_statusUs;

// Clock timing (sequencer task only, but for s_clockGen read by the timer)
static int64_t s_lastClock;
static int64_t s_period;               // Measured F8 period (µs), 0 until known
static volatile uint32_t s_clockGen;   // Bumped by each clock: stale subticks are dropped
static int64_t s_lastTick;             // When the tick played last was due

struct Lock {
    Lock() { xSemaphoreTakeRecursive(s_lock, portMAX_DELAY); }
    ~Lock() { xSemaphoreGiveRecursive(s_lock); }
};

// --- Output ------------------------------------------------------------------

// The token remembers where the note on went, for its note off: out_mask in
// the low 16 bits, the routes' destinations in the high 16.
static uint32_t out_note_on(void* ctx, uint8_t channel, uint8_t note, uint8_t velocity)
{
    (void)ctx;
    uint8_t status = 0x90 | (channel & 0x0F);
    // Route destinations go through MIDI_route_dispatch so their filters
    // (MIDI.filter) and listeners (MIDI.on) see the note; out_mask is direct.
    midi_tmask_t route = 0;
    if (s_bit) route = MIDI_route_targets(s_bit, 0x9, status) & (midi_tmask_t)~s_bit;   // Never back into itself
    midi_tmask_t mask = s_outMask & (midi_tmask_t)~route & (midi_tmask_t)~s_bit;
    if (mask) MIDI_transport_send(mask, 0, 0x9, status, note, velocity);
    if (s_bit) MIDI_route_dispatch(s_bit, route, 0x9, status, note, velocity);
    return (uint32_t)mask | ((uint32_t)route << 16);
}

static void out_note_off(void* ctx, uint32_t token, uint8_t channel, uint8_t note)
{
    (void)ctx;
    uint8_t status = 0x80 | (channel & 0x0F);
    midi_tmask_t mask = token & 0xFFFF;
    midi_tmask_t route = (token >> 16) & 0xFFFF;
    if (mask) MIDI_transport_send(mask, 0, 0x8, status, note, 0);
    if (s_bit) MIDI_route_dispatch(s_bit, route, 0x8, status, note, 0);
}

// Bank Select / Program Change: to the same places a note would go
static void out_message(void* ctx, uint8_t status, uint8_t d1, uint8_t d2)
{
    (void)ctx;
    uint8_t cin = status >> 4;
    midi_tmask_t route = 0;
    if (s_bit) route = MIDI_route_targets(s_bit, cin, status) & (midi_tmask_t)~s_bit;
    midi_tmask_t mask = s_outMask & (midi_tmask_t)~route & (midi_tmask_t)~s_bit;
    if (mask) MIDI_transport_send(mask, 0, cin, status, d1, d2);
    if (s_bit) MIDI_route_dispatch(s_bit, route, cin, status, d1, d2);
}

// Steps and pattern switches, from the sequencer task (lock held)
static void out_event(void* ctx, int kind, int a, int b, int c)
{
    (void)ctx;
    ui_event_t ev = {};
    ev.type = UI_EVENT_SEQUENCER;
    ev.data.seq.from = -1;
    if (kind == SEQ_EVENT_STEP) {
        if (ui_event_available() >= STEP_EVENTS_MAX_QUEUED) return;   // Late reader: dropped
        ev.data.seq.kind = UI_SEQ_EVENT_STEP;
        ev.data.seq.line = (int8_t)a;
        ev.data.seq.step = (uint16_t)b;
        ev.data.seq.pattern = (int8_t)c;
    } else if (kind == SEQ_EVENT_PATTERN) {
        if (!s_patternEvents) return;
        ev.data.seq.kind = UI_SEQ_EVENT_PATTERN;
        ev.data.seq.pattern = (int8_t)a;
        ev.data.seq.from = (int8_t)b;
        ev.data.seq.line = -1;
    } else {
        return;
    }
    ui_event_push(&ev);
}

// --- Transport ---------------------------------------------------------------

static void enqueue(uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3)
{
    if (!s_queue) return;
    Item item = { ITEM_PACKET, cin, b1, b2, b3, 0, esp_timer_get_time() };
    if (xQueueSend(s_queue, &item, 0) != pdTRUE) s_dropped = s_dropped + 1;
}

static int seq_tx_send_packet(void* ctx, uint8_t cable, uint8_t cin,
                              uint8_t b1, uint8_t b2, uint8_t b3)
{
    (void)ctx; (void)cable;
    enqueue(cin, b1, b2, b3);
    return 0;
}

static bool seq_tx_is_connected(void* ctx)
{
    (void)ctx;
    return true;
}

static const midi_transport_ops_t s_transport_ops = {
    .send_packet     = seq_tx_send_packet,
    .read_bytes      = nullptr,     // Its output is pushed, not read
    .bytes_available = nullptr,
    .is_connected    = seq_tx_is_connected,
    .transport_id    = MIDI_TRANSPORT_ID_NONE,   // Not a wire transport
    .start_input     = nullptr,  // Nothing to start: it is never read
};

static const midi_transport_t s_transport = {
    .ops = &s_transport_ops,
    .ctx = nullptr,
};

// --- Task --------------------------------------------------------------------

static void subtick_timer_cb(void* arg)
{
    (void)arg;
    Item item = { ITEM_SUBTICK, 0, 0, 0, 0, s_clockGen, esp_timer_get_time() };
    xQueueSend(s_queue, &item, 0);   // Lost only if the queue is full; the next F8 catches up
}

static void arm_subtick()
{
    if (s_period <= 0) return;   // Unknown yet: the next F8 plays what is due
    esp_timer_stop(s_timer);
    esp_timer_start_once(s_timer, (uint64_t)(s_period / SEQ_TICKS_PER_CLOCK));
}

// No subtick of an earlier clock may run after this point
static void cancel_subticks()
{
    s_clockGen = s_clockGen + 1;
    esp_timer_stop(s_timer);
}

static void on_clock(int64_t time)
{
    int64_t dt = time - s_lastClock;
    if (s_lastClock != 0 && dt > 0 && dt < MAX_CLOCK_GAP_US) {
        s_period = s_period ? (s_period * 3 + dt) / 4 : dt;
    }
    s_lastClock = time;
    s_lastTick = time;

    cancel_subticks();
    int pending;
    {
        Lock lock;
        seq_engine_clock(s_eng);
        pending = seq_engine_pending(s_eng);
    }
    if (pending > 0) arm_subtick();
}

static void handle_packet(const Item& it)
{
    switch (it.cin & 0x0F) {
        case 0xF:   // Single-byte system messages
            switch (it.b1) {
                case 0xF8:
                    on_clock(it.time);
                    return;
                case 0xFA: {
                    cancel_subticks();
                    Lock lock;
                    seq_engine_start(s_eng);
                    return;
                }
                case 0xFB: {
                    cancel_subticks();
                    Lock lock;
                    seq_engine_continue(s_eng);
                    return;
                }
                case 0xFC: {
                    cancel_subticks();
                    Lock lock;
                    seq_engine_stop(s_eng);
                    s_stopPending = true;
                    return;
                }
                default:
                    return;
            }
        case 0x3:   // Three-byte system common: Song Position Pointer
            if (it.b1 == 0xF2) {
                Lock lock;
                seq_engine_song_position(s_eng, (uint16_t)((it.b2 & 0x7F) | ((it.b3 & 0x7F) << 7)));
            }
            return;
        case 0x8:
        case 0x9: {
            // Recorded on the tick it came nearer to: past half a tick after
            // the last one, the next
            bool next = s_period > 0 && it.time - s_lastTick > s_period / (SEQ_TICKS_PER_CLOCK * 2);
            Lock lock;
            seq_engine_input_at(s_eng, it.b1, it.b2, it.b3, next);
            return;
        }
        default:
            return;
    }
}

// One item of the queue: the body of the task's loop
static void handle_item(const Item& it)
{
    if (it.kind == ITEM_SUBTICK) {
        if (it.gen != s_clockGen) return;   // A clock came first and played it
        s_lastTick = it.time;
        bool more;
        {
            Lock lock;
            more = seq_engine_subtick(s_eng);
        }
        if (more) arm_subtick();
    } else {
        handle_packet(it);
    }
}

#if defined(MIDORI_SIM)
// The simulator has no tasks: its loop drains the queue (sim/port/sim_rtos.h)
static bool seq_step(void* arg)
{
    (void)arg;
    Item it;
    while (xQueueReceive(s_queue, &it, 0) == pdTRUE) handle_item(it);
    return true;
}
#else
static void seq_task(void* arg)
{
    (void)arg;
    Item it;
    for (;;) {
        if (xQueueReceive(s_queue, &it, portMAX_DELAY) != pdTRUE) continue;
        handle_item(it);
    }
}
#endif

// --- C API -------------------------------------------------------------------

extern "C" {

void ui_seq_init(void)
{
    if (s_eng) return;
    s_lock = xSemaphoreCreateRecursiveMutex();
    s_queue = xQueueCreate(QUEUE_LEN, sizeof(Item));
    seq_output_t out = { out_note_on, out_note_off, nullptr, out_message, out_event };
    s_eng = s_lock && s_queue ? seq_engine_new(&out) : nullptr;
    esp_timer_create_args_t targs = {};
    targs.callback = subtick_timer_cb;
    targs.name = "seq_subtick";
#if defined(MIDORI_SIM)
    bool started = s_eng && esp_timer_create(&targs, &s_timer) == ESP_OK;
    if (started) sim_rtos_add_step("sequencer", seq_step, nullptr);
    if (!started) {
#else
    if (!s_eng || esp_timer_create(&targs, &s_timer) != ESP_OK ||
        xTaskCreatePinnedToCore(seq_task, "sequencer", TASK_STACK, nullptr, TASK_PRIO,
                                nullptr, TASK_CORE) != pdPASS) {
#endif
        ESP_LOGE(TAG, "cannot start the sequencer");
        if (s_eng) seq_engine_free(s_eng);
        s_eng = nullptr;
        return;
    }

    // Nothing to save until something changes (the autosave is read later, from Ruby)
    s_savedEdits = s_autosavedEdits = s_lastEditsSeen = s_eng->edits;

    s_bit = MIDI_transport_register(&s_transport);
    if (s_bit == 0) {
        ESP_LOGW(TAG, "MIDI transport registry full: the sequencer is no transport");
    } else {
        MIDI_route_set_source(s_bit, true);
        // A device on the MIDI Devices screen (both IN and OUT)
        ui_mididev_register("seq", "Sequencer", s_bit, UI_COLOR_GREEN, true);
    }
    ESP_LOGI(TAG, "sequencer ready (bit 0x%04x, %u bytes)", s_bit, (unsigned)sizeof(seq_engine_t));
}

void ui_seq_cleanup(void)
{
    if (!s_eng) return;
    s_outMask = 0;
    s_patternEvents = false;
    s_editEvents = false;
    cancel_subticks();
    Lock lock;
    s_eng->step_events = 0;   // The script's on_* went with it
    seq_engine_stop(s_eng);
}

void ui_seq_reset(int lines)
{
    if (!s_eng) return;
    cancel_subticks();
    Lock lock;
    seq_engine_reset(s_eng, lines);
}

static bool name_is(const char* a, const char* b)
{
    return a && strcmp(a, b) == 0;
}

static bool line_ok(int line)
{
    return line >= 0 && line < s_eng->line_count;
}

bool ui_seq_set_i(int pattern, int line, const char* name, int value)
{
    if (!s_eng || !name) return false;
    Lock lock;
    seq_engine_t* e = s_eng;

    // Song
    if (name_is(name, "out_mask")) {
        s_outMask = (midi_tmask_t)value & (midi_tmask_t)~s_bit;
        return true;
    }
    if (name_is(name, "play_pattern")) return seq_select_pattern(e, value);
    if (name_is(name, "edit_pattern")) {
        if (value < -1 || value >= SEQ_MAX_PATTERNS) return false;
        e->edit_pattern = (int8_t)value;
        return true;
    }
    if (name_is(name, "switch")) {
        if (value != SEQ_SWITCH_PATTERN && value != SEQ_SWITCH_BAR) return false;
        e->switch_mode = (uint8_t)value;
        return true;
    }
    if (name_is(name, "armed")) return seq_set_armed(e, value);
    if (name_is(name, "step_events")) {
        e->step_events = (uint16_t)value;
        return true;
    }
    if (name_is(name, "pattern_events")) {
        s_patternEvents = value != 0;
        return true;
    }
    if (name_is(name, "edit_events")) {
        s_editEvents = value != 0;
        return true;
    }
    if (name_is(name, "chain_on")) {
        seq_set_chain_on(e, value != 0);
        return e->chain_on == (value != 0);
    }
    if (name_is(name, "temporary")) {
        s_temporary = value != 0;
        return true;
    }
    if (name_is(name, "restored")) {
        s_restored = value != 0;
        return true;
    }
    if (name_is(name, "mark_clean")) {
        // Not dirty, but the autosave still to be written (a New song)
        s_savedEdits = e->edits;
        return true;
    }
    if (name_is(name, "bpm_x100")) {
        if (value < 0 || value > 30000) return false;
        if (e->bpm_x100 != value) {
            e->bpm_x100 = (uint16_t)value;
            e->edits++;
        }
        return true;
    }
    if (name_is(name, "mark_saved")) {
        // As if just saved and autosaved (an empty New song)
        s_savedEdits = s_autosavedEdits = s_lastEditsSeen = e->edits;
        return true;
    }

    // Pattern
    if (name_is(name, "length")) return seq_pattern_set_length(e, pattern, value);

    // Pattern line
    if (name_is(name, "steps")) return seq_pline_set_steps(e, pattern, line, value);
    if (name_is(name, "rate"))  return seq_pline_set_rate(e, pattern, line, value);
    if (name_is(name, "bars"))  return seq_pline_set_bars(e, pattern, line, value);
    if (name_is(name, "program") || name_is(name, "bank_msb") || name_is(name, "bank_lsb")) {
        bool ok;
        if (name_is(name, "program")) {
            ok = seq_pline_set_program(e, pattern, line, value);
        } else if (name_is(name, "bank_msb")) {
            ok = seq_pline_set_bank(e, pattern, line, value, seq_pline_bank_lsb(e, pattern, line));
        } else {
            ok = seq_pline_set_bank(e, pattern, line, seq_pline_bank_msb(e, pattern, line), value);
        }
        // Changed on the pattern that plays: heard at once
        if (ok && seq_resolve_pattern(e, pattern) == e->play_pattern) seq_send_programs(e, line);
        return ok;
    }

    // Line
    if (!line_ok(line)) return false;
    seq_line_t* l = &e->lines[line];
    if (name_is(name, "mode")) {
        if (value != SEQ_MODE_GRID && value != SEQ_MODE_REALTIME) return false;
        if (l->mode != value) seq_line_release(e, line);
        // Only a realtime line records: a grid one is disarmed
        if (value != SEQ_MODE_REALTIME && e->armed_line == line) seq_set_armed(e, -1);
        l->mode = (uint8_t)value;
    } else if (name_is(name, "channel")) {
        if (value < 0 || value > 15) return false;
        // Notes off on the old channel now, not when they end
        if (l->channel != value) seq_line_release(e, line);
        l->channel = (uint8_t)value;
    } else if (name_is(name, "mute")) {
        l->mute = value ? 1 : 0;
    } else if (name_is(name, "velocity")) {
        if (value < 0 || value > 127) return false;
        l->velocity = (uint8_t)value;
    } else if (name_is(name, "gate")) {
        if (value < 1 || value > 100) return false;
        l->gate = (uint8_t)value;
    } else if (name_is(name, "quantize")) {
        if (value < 0 || value > SEQ_RATE_COUNT) return false;
        l->quantize = (uint8_t)value;
    } else if (name_is(name, "rec_mode")) {
        if (value != 0 && value != 1) return false;
        // Replace erases a fresh loop from here
        if (l->rec_mode != value && e->armed_line == line) seq_rec_restart(e);
        l->rec_mode = (uint8_t)value;
    } else {
        return false;
    }
    e->edits++;
    return true;
}

int ui_seq_get_i(int pattern, int line, const char* name)
{
    if (!name) return 0;
    if (name_is(name, "transport_bit")) return s_bit;
    if (!s_eng) return 0;
    Lock lock;
    seq_engine_t* e = s_eng;

    if (name_is(name, "out_mask"))     return s_outMask;
    if (name_is(name, "running"))      return e->running ? 1 : 0;
    if (name_is(name, "line_count"))   return e->line_count;
    if (name_is(name, "play_pattern")) return e->play_pattern;
    if (name_is(name, "next_pattern")) return e->next_pattern;
    if (name_is(name, "edit_pattern")) return e->edit_pattern;
    if (name_is(name, "switch"))       return e->switch_mode;
    if (name_is(name, "chain_on"))     return e->chain_on ? 1 : 0;
    if (name_is(name, "chain_len"))    return e->chain_len;
    if (name_is(name, "armed"))        return e->armed_line;
    if (name_is(name, "recording"))    return seq_recording(e) ? 1 : 0;
    if (name_is(name, "rec_open"))     return seq_rec_open(e);
    if (name_is(name, "rec_dropped"))  return (int)e->rec_dropped;
    if (name_is(name, "step_events"))  return e->step_events;
    if (name_is(name, "pattern_events")) return s_patternEvents ? 1 : 0;
    if (name_is(name, "edit_events"))  return s_editEvents ? 1 : 0;
    if (name_is(name, "song_tick"))    return (int)e->song_tick;
    if (name_is(name, "pattern_tick")) return (int)e->pattern_tick;
    if (name_is(name, "song_notes"))   return e->song_notes;
    if (name_is(name, "edits"))        return (int)e->edits;
    if (name_is(name, "dropped"))      return (int)s_dropped;
    if (name_is(name, "dirty"))        return e->edits != s_savedEdits ? 1 : 0;
    if (name_is(name, "bpm_x100"))     return e->bpm_x100;
    if (name_is(name, "temporary"))    return s_temporary ? 1 : 0;
    if (name_is(name, "restored"))     return s_restored ? 1 : 0;
    if (name_is(name, "autosave_due")) {
        int64_t now = esp_timer_get_time();
        if (e->edits != s_lastEditsSeen) {
            if (s_lastEditsSeen == s_autosavedEdits) s_staleSinceUs = now;
            s_lastEditsSeen = e->edits;
            s_lastEditUs = now;
        }
        if (s_temporary || e->edits == s_autosavedEdits) return 0;
        return (s_stopPending || now - s_lastEditUs >= AUTOSAVE_QUIET_US ||
                now - s_staleSinceUs >= AUTOSAVE_MAX_US) ? 1 : 0;
    }

    int p = seq_resolve_pattern(e, pattern);
    if (name_is(name, "length")) return (p >= 0 && e->patterns[p]) ? e->patterns[p]->length : 0;
    if (name_is(name, "used"))   return (p >= 0 && e->patterns[p]) ? 1 : 0;
    if (name_is(name, "ticks")) {
        if (p < 0) return 0;
        return (int)(line < 0 ? seq_pattern_ticks(e, p) : seq_line_ticks(e, p, line));
    }
    if (name_is(name, "steps")) return seq_pline_steps(e, p, line);
    if (name_is(name, "rate"))  return seq_pline_rate(e, p, line);
    if (name_is(name, "bars"))  return seq_pline_bars(e, p, line);
    if (name_is(name, "program"))  return seq_pline_program(e, p, line);
    if (name_is(name, "bank_msb")) return seq_pline_bank_msb(e, p, line);
    if (name_is(name, "bank_lsb")) return seq_pline_bank_lsb(e, p, line);

    if (!line_ok(line)) return 0;
    const seq_line_t* l = &e->lines[line];
    if (name_is(name, "mode"))     return l->mode;
    if (name_is(name, "channel"))  return l->channel;
    if (name_is(name, "mute"))     return l->mute;
    if (name_is(name, "velocity")) return l->velocity;
    if (name_is(name, "gate"))     return l->gate;
    if (name_is(name, "quantize")) return l->quantize;
    if (name_is(name, "rec_mode")) return l->rec_mode;
    return 0;
}

bool ui_seq_set_name(int line, const char* name)
{
    if (!s_eng || !name) return false;
    Lock lock;
    if (line < 0) {
        strncpy(s_eng->name, name, SEQ_SONG_NAME_LEN);
        s_eng->name[SEQ_SONG_NAME_LEN] = '\0';
    } else {
        if (!line_ok(line)) return false;
        strncpy(s_eng->lines[line].name, name, SEQ_NAME_LEN);
        s_eng->lines[line].name[SEQ_NAME_LEN] = '\0';
    }
    s_eng->edits++;
    return true;
}

int ui_seq_get_name(int line, char* buf, int size)
{
    if (!buf || size <= 0) return 0;
    buf[0] = '\0';
    if (!s_eng) return 0;
    Lock lock;
    const char* src;
    if (line < 0) {
        src = s_eng->name;
    } else if (line_ok(line)) {
        src = s_eng->lines[line].name;
    } else {
        return 0;
    }
    strncpy(buf, src, (size_t)size - 1);
    buf[size - 1] = '\0';
    return (int)strlen(buf);
}

int ui_seq_add_line(void)
{
    if (!s_eng) return -1;
    Lock lock;
    return seq_line_add(s_eng);
}

bool ui_seq_remove_line(int line)
{
    if (!s_eng) return false;
    Lock lock;
    return seq_line_remove(s_eng, line);
}

bool ui_seq_clear_pattern(int pattern)
{
    if (!s_eng) return false;
    Lock lock;
    return seq_pattern_clear(s_eng, pattern);
}

bool ui_seq_copy_pattern(int src, int dst)
{
    if (!s_eng) return false;
    Lock lock;
    return seq_pattern_copy(s_eng, src, dst);
}

bool ui_seq_copy_line(int src_pattern, int src_line, int dst_pattern, int dst_line)
{
    if (!s_eng) return false;
    Lock lock;
    return seq_pline_copy(s_eng, src_pattern, src_line, dst_pattern, dst_line);
}

int ui_seq_place(int pattern, int line, int step, int len,
                 const uint8_t* notes, const uint8_t* velocities, int n)
{
    if (!s_eng) return -1;
    Lock lock;
    return seq_grid_place(s_eng, pattern, line, step, len, notes, velocities, n);
}

int ui_seq_remove(int pattern, int line, int step, int note)
{
    if (!s_eng) return 0;
    Lock lock;
    return seq_grid_remove(s_eng, pattern, line, step, note);
}

bool ui_seq_set_length(int pattern, int line, int step, int len)
{
    if (!s_eng) return false;
    Lock lock;
    return seq_grid_set_length(s_eng, pattern, line, step, len);
}

bool ui_seq_add_event(int pattern, int line, int pos, int len, int note, int velocity)
{
    if (!s_eng) return false;
    Lock lock;
    return seq_rt_add(s_eng, pattern, line, pos, len, note, velocity);
}

void ui_seq_clear(int pattern, int line, int mode)
{
    if (!s_eng) return;
    Lock lock;
    seq_notes_clear(s_eng, pattern, line, mode);
}

int ui_seq_notes_read(int pattern, int line, int mode, int start, int* out, int max)
{
    if (!s_eng || !out || max <= 0 || start < 0) return 0;
    Lock lock;
    const seq_notes_t* a = seq_notes_get(s_eng, pattern, line, mode);
    if (!a) return 0;
    int n = 0;
    for (int i = start; i < a->n && n < max; i++, n++) {
        out[n * 4 + 0] = a->v[i].pos;
        out[n * 4 + 1] = a->v[i].len;
        out[n * 4 + 2] = a->v[i].note;
        out[n * 4 + 3] = a->v[i].velocity;
    }
    return n;
}

int ui_seq_get_chord(uint8_t* notes, uint8_t* velocities, int max)
{
    if (!s_eng) return 0;
    Lock lock;
    int n = s_eng->chord_n < max ? s_eng->chord_n : max;
    for (int i = 0; i < n; i++) {
        if (notes) notes[i] = s_eng->chord[i];
        if (velocities) velocities[i] = s_eng->chord_vel[i];
    }
    return n;
}

void ui_seq_set_chord(const uint8_t* notes, const uint8_t* velocities, int n)
{
    if (!s_eng || n < 0 || (n > 0 && !notes)) return;
    Lock lock;
    seq_set_chord(s_eng, notes, velocities, n);
}

int ui_seq_get_chain(uint8_t* patterns, uint8_t* repeats, int max)
{
    if (!s_eng) return 0;
    Lock lock;
    int n = s_eng->chain_len < max ? s_eng->chain_len : max;
    for (int i = 0; i < n; i++) {
        if (patterns) patterns[i] = s_eng->chain[i].pattern;
        if (repeats) repeats[i] = s_eng->chain[i].repeat;
    }
    return n;
}

bool ui_seq_set_chain(const uint8_t* patterns, const uint8_t* repeats, int n)
{
    if (!s_eng || n < 0 || n > SEQ_MAX_CHAIN || (n > 0 && (!patterns || !repeats))) return false;
    seq_chain_entry_t entries[SEQ_MAX_CHAIN];
    for (int i = 0; i < n; i++) {
        entries[i].pattern = patterns[i];
        entries[i].repeat = repeats[i];
    }
    Lock lock;
    return seq_set_chain(s_eng, entries, n);
}

void ui_seq_receive(uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3)
{
    enqueue(cin, b1, b2, b3);
}

// --- Files ---

bool ui_seq_dump_begin(bool dirty_flag)
{
    if (!s_eng) return false;
    if (s_dumpSong) seq_engine_free(s_dumpSong);   // One left by a write that failed
    Lock lock;
    s_dumpSong = seq_song_clone(s_eng);
    if (!s_dumpSong) return false;
    s_dumpEdits = s_eng->edits;
    seq_dump_begin(&s_dump, dirty_flag ? SEQ_FILE_DIRTY : 0);
    return true;
}

int ui_seq_dump_next(uint8_t* buf, int cap)
{
    if (!s_dumpSong) return 0;
    return seq_dump_next(s_dumpSong, &s_dump, buf, cap);   // The copy: no lock
}

void ui_seq_dump_end(bool saved, bool autosave)
{
    if (s_dumpSong) {
        seq_engine_free(s_dumpSong);
        s_dumpSong = nullptr;
    }
    if (!s_eng) return;
    Lock lock;
    if (saved) {
        s_savedEdits = s_dumpEdits;
        s_temporary = false;
    }
    if (autosave) {
        s_autosavedEdits = s_dumpEdits;
        s_staleSinceUs = esp_timer_get_time();
        s_stopPending = false;
    }
}

bool ui_seq_load_begin(void)
{
    if (s_loader) seq_load_free(s_loader);
    s_loader = seq_load_begin();
    return s_loader != nullptr;
}

int ui_seq_load_feed(const uint8_t* data, int len)
{
    if (!s_loader) return SEQ_LOAD_NO_MEMORY;
    return seq_load_feed(s_loader, data, len);
}

int ui_seq_load_commit(bool autosave)
{
    if (!s_loader || !s_eng) return SEQ_LOAD_NO_MEMORY;
    seq_engine_t* song = nullptr;
    uint8_t flags = 0;
    int err = seq_load_finish(s_loader, &song, &flags);
    seq_load_free(s_loader);
    s_loader = nullptr;
    if (err != SEQ_LOAD_OK) return err;

    cancel_subticks();
    Lock lock;
    seq_engine_adopt(s_eng, song);
    uint32_t edits = s_eng->edits;
    // A file read by name is saved as it is; the autosave keeps whether it
    // had been saved by name (and is the autosave as it is)
    s_savedEdits = (autosave && (flags & SEQ_FILE_DIRTY)) ? edits - 1 : edits;
    if (autosave) s_autosavedEdits = edits;
    s_lastEditsSeen = edits;
    s_lastEditUs = s_staleSinceUs = esp_timer_get_time();
    s_temporary = false;
    s_restored = true;
    return SEQ_LOAD_OK;
}

void ui_seq_load_abort(void)
{
    if (s_loader) seq_load_free(s_loader);
    s_loader = nullptr;
}

const char* ui_seq_load_error_name(int err)
{
    return seq_load_error_name(err);
}

int ui_seq_take_request(char* name, int size)
{
    if (!s_eng) return UI_SEQ_REQ_NONE;
    Lock lock;
    int op = s_reqOp;
    s_reqOp = UI_SEQ_REQ_NONE;
    if (name && size > 0) {
        strncpy(name, s_reqName, (size_t)size - 1);
        name[size - 1] = '\0';
    }
    return op;
}

void ui_seq_set_files(const char* names)
{
    if (!s_eng || !names) return;
    Lock lock;
    if (!s_files) {
        s_files = (char (*)[SEQ_SONG_NAME_LEN + 1])calloc(MAX_FILES, SEQ_SONG_NAME_LEN + 1);
        if (!s_files) return;
    }
    s_fileCount = 0;
    const char* p = names;
    while (*p && s_fileCount < MAX_FILES) {
        const char* end = strchr(p, '\n');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        if (len > 0) {
            size_t n = len < SEQ_SONG_NAME_LEN ? len : SEQ_SONG_NAME_LEN;
            memcpy(s_files[s_fileCount], p, n);
            s_files[s_fileCount][n] = '\0';
            s_fileCount++;
        }
        if (!end) break;
        p = end + 1;
    }
    s_filesSerial++;
}

void ui_seq_set_status(const char* message)
{
    if (!s_eng || !message) return;
    Lock lock;
    strncpy(s_status, message, sizeof(s_status) - 1);
    s_status[sizeof(s_status) - 1] = '\0';
    s_statusUs = esp_timer_get_time();
}

}  // extern "C"

// --- For the screen ----------------------------------------------------------

namespace ui_seq {

// Whether two arcs of a circle `period` long overlap: [a, a + alen) and
// [b, b + blen), both lengths at most period
static bool arcs_overlap(uint32_t a, uint32_t alen, uint32_t b, uint32_t blen, uint32_t period)
{
    if (period == 0 || alen == 0 || blen == 0) return false;
    return (a + period - b) % period < blen || (b + period - a) % period < alen;
}

static void fill_line(const seq_engine_t* e, int p, int l, int window, int view, LineView& lv, bool notes)
{
    const seq_line_t& ln = e->lines[l];
    lv.mode = ln.mode;
    lv.steps = (uint8_t)seq_pline_steps(e, p, l);
    lv.rate = (uint8_t)seq_pline_rate(e, p, l);
    lv.bars = (uint8_t)seq_pline_bars(e, p, l);
    lv.length = seq_line_ticks(e, p, l);
    lv.program = (int16_t)seq_pline_program(e, p, l);
    bool grid = ln.mode == SEQ_MODE_GRID;
    lv.cols = grid ? lv.steps : (uint16_t)(lv.bars * 16);
    lv.shown = lv.cols < view ? lv.cols : (uint16_t)view;
    lv.s0 = lv.cols > view ? (uint16_t)(window % lv.cols) : 0;
    lv.pos = (e->running && p == e->play_pattern && lv.length)
                 ? (int32_t)(e->pattern_tick % lv.length) : -1;
    if (!notes) return;

    lv.channel = ln.channel;
    lv.mute = ln.mute;
    memcpy(lv.name, ln.name, sizeof(lv.name));
    lv.n = 0;
    lv.truncated = false;
    lv.lo = 127;
    lv.hi = 0;
    const seq_notes_t* a = seq_notes_get(e, p, l, ln.mode);
    if (!a) return;

    // The arc on screen, in the notes' own units
    uint32_t unit = grid ? 1 : RT_UNIT_TICKS;
    uint32_t period = grid ? lv.steps : lv.length;
    uint32_t vis0 = lv.s0 * unit, visLen = lv.shown * unit;
    for (int i = 0; i < a->n; i++) {
        const seq_note_t& nt = a->v[i];
        if (nt.pos >= period) continue;   // Past the line's end: kept, not played
        if (nt.note < lv.lo) lv.lo = nt.note;
        if (nt.note > lv.hi) lv.hi = nt.note;
        uint32_t len = nt.len;
        if (grid && nt.pos + len > period) len = period - nt.pos;
        if (len > period) len = period;
        if (!arcs_overlap(nt.pos, len, vis0, visLen, period)) continue;
        if (lv.n >= VIEW_NOTES) {
            lv.truncated = true;
            continue;
        }
        lv.notes[lv.n] = nt;
        lv.notes[lv.n].len = (uint16_t)len;
        lv.n++;
    }
}

bool snapshot(View* v, int window, int view, bool notes)
{
    if (!s_eng || !v) return false;
    Lock lock;
    const seq_engine_t* e = s_eng;
    int p = seq_resolve_pattern(e, SEQ_PATTERN_EDIT);
    v->edits = e->edits;
    v->patternChanges = e->pattern_changes;
    v->running = e->running;
    v->chainOn = e->chain_on;
    v->play = e->play_pattern;
    v->next = e->next_pattern;
    v->edit = e->edit_pattern;
    v->shown = (int8_t)p;
    v->lineCount = e->line_count;
    v->chainLen = e->chain_len;
    v->armed = e->armed_line;
    v->recording = seq_recording(e);
    v->recOpen = (uint8_t)seq_rec_open(e);
    v->used = 0;
    for (int i = 0; i < SEQ_MAX_PATTERNS; i++) {
        if (e->patterns[i]) v->used |= (uint16_t)(1u << i);
    }
    v->chordN = e->chord_n;
    v->chordSerial = e->chord_serial;
    memcpy(v->chord, e->chord, sizeof(v->chord));
    memcpy(v->name, e->name, sizeof(v->name));
    for (int l = 0; l < e->line_count; l++) fill_line(e, p, l, window, view, v->lines[l], notes);
    return true;
}

uint32_t revision()
{
    if (!s_eng) return 0;
    Lock lock;
    return s_eng->edits + s_eng->pattern_changes;
}

static void chord_velocities(const seq_engine_t* e, int line, uint8_t* vels)
{
    uint8_t fixed = e->lines[line].velocity;
    for (int i = 0; i < e->chord_n; i++) vels[i] = fixed ? fixed : e->chord_vel[i];
}

void notify_edit(int pattern, int line)
{
    if (!s_eng || !s_editEvents) return;
    {
        Lock lock;
        pattern = seq_resolve_pattern(s_eng, pattern);
    }
    ui_event_t ev = {};
    ev.type = UI_EVENT_SEQUENCER;
    ev.data.seq.kind = UI_SEQ_EVENT_EDIT;
    ev.data.seq.pattern = (int8_t)pattern;
    ev.data.seq.from = -1;
    ev.data.seq.line = (int8_t)(line < 0 ? -1 : line);
    ui_event_push(&ev);
}

void request(int op, const char* name)
{
    if (!s_eng) return;
    Lock lock;
    s_reqOp = op;
    strncpy(s_reqName, name ? name : "", SEQ_SONG_NAME_LEN);
    s_reqName[SEQ_SONG_NAME_LEN] = '\0';
}

uint32_t files_serial()
{
    return s_filesSerial;
}

int file_count()
{
    return s_fileCount;
}

bool file_name(int index, char* buf, int size)
{
    if (!s_eng || !buf || size <= 0) return false;
    Lock lock;
    if (index < 0 || index >= s_fileCount || !s_files) return false;
    strncpy(buf, s_files[index], (size_t)size - 1);
    buf[size - 1] = '\0';
    return true;
}

bool status(char* buf, int size)
{
    if (!s_eng || !buf || size <= 0) return false;
    Lock lock;
    if (!s_status[0] || esp_timer_get_time() - s_statusUs > STATUS_US) return false;
    strncpy(buf, s_status, (size_t)size - 1);
    buf[size - 1] = '\0';
    return true;
}

bool dirty()
{
    if (!s_eng) return false;
    Lock lock;
    return s_eng->edits != s_savedEdits;
}

void preview_chord(int line)
{
    if (!s_eng) return;
    Lock lock;
    if (line < 0 || line >= s_eng->line_count) return;
    uint8_t ch = s_eng->lines[line].channel;
    midi_tmask_t mask = s_outMask;
    if (s_bit) mask |= MIDI_route_targets(s_bit, 0x9, (uint8_t)(0x90 | ch)) & (midi_tmask_t)~s_bit;
    if (!mask) return;
    for (int i = 0; i < s_eng->chord_n; i++) {
        MIDI_Note_trigger(mask, ch, s_eng->chord[i], s_eng->chord_vel[i], PREVIEW_MS);
    }
}

midi_tmask_t ensure_clock()
{
    if (!s_bit) return 0;
    midi_tmask_t sources = MIDI_route_sources();
    for (int b = 0; b < MIDI_TRANSPORT_REGISTRY_SIZE; b++) {
        midi_tmask_t src = (midi_tmask_t)(1u << b);
        if ((sources & src) && (MIDI_route_targets(src, 0xF, 0xF8) & s_bit)) return src;
    }
    midi_tmask_t tempo = ui_tempo_bit();
    if (!tempo || MIDI_route_add(tempo, s_bit, MIDI_ROUTE_CLOCK_ONLY) != 0) return 0;
    ESP_LOGI(TAG, "clock routed from the Tempo");
    return tempo;
}

int place_chord(int line, int step, int len)
{
    if (!s_eng) return -1;
    Lock lock;
    if (line < 0 || line >= s_eng->line_count) return -1;
    uint8_t vels[SEQ_MAX_CHORD];
    chord_velocities(s_eng, line, vels);
    return seq_grid_place(s_eng, SEQ_PATTERN_EDIT, line, step, len, s_eng->chord, vels, s_eng->chord_n);
}

int starting_at(int line, int step, int* longest)
{
    if (longest) *longest = 0;
    if (!s_eng) return 0;
    Lock lock;
    const seq_notes_t* a = seq_notes_get(s_eng, SEQ_PATTERN_EDIT, line, SEQ_MODE_GRID);
    if (!a) return 0;
    int count = 0;
    for (int i = 0; i < a->n; i++) {
        if (a->v[i].pos != step) continue;
        count++;
        if (longest && a->v[i].len > *longest) *longest = a->v[i].len;
    }
    return count;
}

bool replace_with_chord(int line, int step)
{
    if (!s_eng) return false;
    Lock lock;
    int longest = 0;
    if (starting_at(line, step, &longest) == 0) return false;
    seq_grid_remove(s_eng, SEQ_PATTERN_EDIT, line, step, -1);
    uint8_t vels[SEQ_MAX_CHORD];
    chord_velocities(s_eng, line, vels);
    return seq_grid_place(s_eng, SEQ_PATTERN_EDIT, line, step, longest, s_eng->chord, vels,
                          s_eng->chord_n) > 0;
}

}  // namespace ui_seq
