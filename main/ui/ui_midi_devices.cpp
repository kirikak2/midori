// MIDI Devices model: the device list, the program's IN / OUT and the saved
// patches (docs/UI_MIDI_DEVICES.md).
//
// The patches themselves are picoruby-midi's route table (MIDI.route): the
// screen reads and edits it directly, so routes a script sets up show too.
// What lives here is what the route table does not know: which transport
// bits are devices worth listing, under what name, and -- for the built-ins
// -- the stable key NVS stores patches by (bits of transports registered at
// run time, such as AMY's, change from boot to boot).
//
// Each MIDI device on the USB host port (several through a hub) is a built-in
// of its own, keyed by its VID / PID ("u0582abcd"): the UI task lists it when
// it is plugged in, so its patches are saved and come back with the device.
//
// The script itself is a device too, "Script" (key "script"): picoruby-midi's
// virtual port. A script's midi_out sends to it, which is output from Script
// along its routes; routes into it are the script's midi_in.
//
// Written by the PicoRuby task (register / restore) and the UI task
// (taps on the screen, connection polling); the table is small and guarded
// by one spinlock, NVS is written outside it. The device and saved-patch
// tables are on the heap (docs/MEMORY_ALLOCATION.md), made by the first
// load_saved(); until then every count is 0.

#include "ui_common.h"
#include "midi.h"
#include "midi_route.h"
#include "midi_transport.h"
#include "usb_midi_host.h"
#include "ble_midi_host.h"
#include "freertos/FreeRTOS.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include <cstring>
#include <cstdio>
#include <cstdlib>

static const char* TAG = "MIDI_DEVS";

extern "C" void initialize_nvs(void);   // midori-runtime (picoruby-esp32.c)

static constexpr const char* NVS_NAMESPACE = "midi_devs";
static constexpr int SAVED_MAX = 32;
// One saved patch as text: "from>to:0+1+...+15+clock+sysex" at its longest
static constexpr int ITEM_LEN = 2 * UI_MIDIDEV_KEY_LEN + 56;
static constexpr int PATCHES_LEN = SAVED_MAX * ITEM_LEN;
static constexpr uint32_t TICK_MS = 250;
static constexpr const char* SCRIPT_KEY = "script";

// Patches every board starts with: added once (NVS "defaults" records the
// version applied), so one the user takes off stays off. A board without
// one of the ends simply never routes it.
struct DefaultPatch {
    const char* from;
    const char* to;
    uint32_t sel;
};
static const DefaultPatch DEFAULT_PATCHES[] = {
    { "tempo", "seq", MIDI_ROUTE_SEL_CLOCK },   // The Sequencer plays on the Tempo (version 1)
};
static constexpr uint8_t DEFAULTS_VERSION = 1;

namespace {

struct Device {
    ui_mididev_t pub;
    char defaultName[UI_MIDIDEV_NAME_LEN];   // Built-ins: the name a script may override
    bool wanted;                             // Standby and something needs it
};

struct SavedPatch {
    char from[UI_MIDIDEV_KEY_LEN];
    char to[UI_MIDIDEV_KEY_LEN];
    uint32_t sel;   // MIDI_ROUTE_SEL_*
};

}  // namespace

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static Device* s_devs;               // [UI_MIDIDEV_MAX]
static int s_count;
static SavedPatch* s_saved;          // [SAVED_MAX]
static int s_savedCount;
static bool s_loaded;
static volatile uint32_t s_serial;
static midi_tmask_t s_connected;
static uint32_t s_lastTickMs;

static void copy_str(char* dst, const char* src, size_t len)
{
    if (!src) src = "";
    strncpy(dst, src, len - 1);
    dst[len - 1] = '\0';
}

static void bump()
{
    s_serial = s_serial + 1;
}

static void post(ui_mididev_event_t kind, midi_tmask_t from, midi_tmask_t to, uint32_t sel)
{
    ui_event_t ev;
    ev.type = UI_EVENT_MIDI_DEVICES;
    ev.data.mididev.kind = (uint8_t)kind;
    ev.data.mididev.from = from;
    ev.data.mididev.to = to;
    ev.data.mididev.channel = (int8_t)MIDI_route_channel(sel ? sel : MIDI_ROUTE_SEL_ALL);
    ev.data.mididev.sel = sel;
    ui_event_push(&ev);
}

static bool transport_up(midi_tmask_t bit)
{
    const midi_transport_t* t = MIDI_transport_get(bit);
    return t && t->ops && t->ops->is_connected && t->ops->is_connected(t->ctx);
}

// --- Lookups (callers hold s_mux) ----------------------------------------------

static int find_key_locked(const char* key)
{
    if (!key || !key[0]) return -1;
    for (int i = 0; i < s_count; i++) {
        if (strcmp(s_devs[i].pub.key, key) == 0) return i;
    }
    return -1;
}

static int find_bit_locked(midi_tmask_t bit)
{
    if (bit == 0) return -1;
    for (int i = 0; i < s_count; i++) {
        if (s_devs[i].pub.bit == bit) return i;
    }
    return -1;
}

// --- NVS -----------------------------------------------------------------------
// "patches": "from>to[:sel],..." by key, sel being channels 0..15, "clock"
// and / or "sysex" joined by '+' (none: everything). "in" / "out" were the program's
// IN / OUT before the Script device: read once as patches to / from it.

// "0+9+clock+sysex" -> its MIDI_ROUTE_SEL_* bits; everything when nothing valid
static uint32_t parse_selection(char* text)
{
    uint32_t sel = 0;
    char* save = nullptr;
    for (char* tok = strtok_r(text, "+", &save); tok; tok = strtok_r(nullptr, "+", &save)) {
        if (strcmp(tok, "clock") == 0) {
            sel |= MIDI_ROUTE_SEL_CLOCK;
        } else if (strcmp(tok, "sysex") == 0) {
            sel |= MIDI_ROUTE_SEL_SYSEX;
        } else if (tok[0] >= '0' && tok[0] <= '9') {
            int ch = atoi(tok);
            if (ch >= 0 && ch <= 15) sel |= 1u << ch;
        }
    }
    return sel ? sel : MIDI_ROUTE_SEL_ALL;
}

static void format_selection(uint32_t sel, char* buf, size_t len)
{
    size_t pos = 0;
    buf[0] = '\0';
    for (int ch = 0; ch <= 17; ch++) {
        uint32_t bit = (ch < 16) ? (1u << ch) : (ch == 16) ? MIDI_ROUTE_SEL_CLOCK : MIDI_ROUTE_SEL_SYSEX;
        if (!(sel & bit)) continue;
        int n = (ch < 16)  ? snprintf(buf + pos, len - pos, "%s%d", pos ? "+" : "", ch)
              : (ch == 16) ? snprintf(buf + pos, len - pos, "%sclock", pos ? "+" : "")
                           : snprintf(buf + pos, len - pos, "%ssysex", pos ? "+" : "");
        if (n < 0 || pos + (size_t)n >= len) break;
        pos += (size_t)n;
    }
}

static void parse_patches(const char* text)
{
    s_savedCount = 0;
    const char* p = text;
    while (*p && s_savedCount < SAVED_MAX) {
        const char* end = strchr(p, ',');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        char item[ITEM_LEN];
        if (len < sizeof(item)) {
            memcpy(item, p, len);
            item[len] = '\0';
            char* gt = strchr(item, '>');
            if (gt) {
                *gt = '\0';
                char* to = gt + 1;
                uint32_t sel = MIDI_ROUTE_SEL_ALL;
                char* colon = strchr(to, ':');
                if (colon) {
                    *colon = '\0';
                    sel = parse_selection(colon + 1);
                }
                SavedPatch& sp = s_saved[s_savedCount++];
                copy_str(sp.from, item, sizeof(sp.from));
                copy_str(sp.to, to, sizeof(sp.to));
                sp.sel = sel;
            }
        }
        if (!end) break;
        p = end + 1;
    }
}

static void save_now();
static int saved_find_locked(const char* from, const char* to);

// The default patches not applied yet join the saved ones, and are saved
static void apply_defaults(uint8_t applied)
{
    if (applied >= DEFAULTS_VERSION) return;
    portENTER_CRITICAL(&s_mux);
    for (const DefaultPatch& d : DEFAULT_PATCHES) {
        if (saved_find_locked(d.from, d.to) >= 0 || s_savedCount >= SAVED_MAX) continue;
        SavedPatch& sp = s_saved[s_savedCount++];
        copy_str(sp.from, d.from, sizeof(sp.from));
        copy_str(sp.to, d.to, sizeof(sp.to));
        sp.sel = d.sel;
    }
    portEXIT_CRITICAL(&s_mux);
    save_now();
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "defaults", DEFAULTS_VERSION);
    nvs_commit(h);
    nvs_close(h);
    ESP_LOGI(TAG, "default patches added (version %u)", DEFAULTS_VERSION);
}

static bool alloc_tables()
{
    if (s_devs && s_saved) return true;
    Device* devs = (Device*)calloc(UI_MIDIDEV_MAX, sizeof(Device));
    SavedPatch* saved = (SavedPatch*)calloc(SAVED_MAX, sizeof(SavedPatch));
    if (!devs || !saved) {
        free(devs);
        free(saved);
        ESP_LOGE(TAG, "no memory for the device list");
        return false;
    }
    s_devs = devs;
    s_saved = saved;
    return true;
}

// The old program IN / OUT as a patch into / out of Script, unless there is one
static bool migrate_selection(const char* from, const char* to)
{
    if (!from[0] || !to[0] || saved_find_locked(from, to) >= 0 || s_savedCount >= SAVED_MAX) {
        return false;
    }
    SavedPatch& sp = s_saved[s_savedCount++];
    copy_str(sp.from, from, sizeof(sp.from));
    copy_str(sp.to, to, sizeof(sp.to));
    sp.sel = MIDI_ROUTE_SEL_ALL;
    return true;
}

static void load_saved()
{
    if (s_loaded || !alloc_tables()) return;
    s_loaded = true;
    initialize_nvs();
    uint8_t defaults = 0;
    char in[UI_MIDIDEV_KEY_LEN] = "", out[UI_MIDIDEV_KEY_LEN] = "";
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READONLY, &h) == ESP_OK) {   // Else nothing saved yet
        char* buf = new char[PATCHES_LEN];   // Kept off the caller's stack
        size_t len = PATCHES_LEN;
        if (nvs_get_str(h, "patches", buf, &len) == ESP_OK) parse_patches(buf);
        delete[] buf;
        len = sizeof(in);
        if (nvs_get_str(h, "in", in, &len) != ESP_OK) in[0] = '\0';
        len = sizeof(out);
        if (nvs_get_str(h, "out", out, &len) != ESP_OK) out[0] = '\0';
        if (nvs_get_u8(h, "defaults", &defaults) != ESP_OK) defaults = 0;
        nvs_close(h);
    }
    if (in[0] || out[0]) {
        portENTER_CRITICAL(&s_mux);
        migrate_selection(in, SCRIPT_KEY);
        migrate_selection(SCRIPT_KEY, out);
        portEXIT_CRITICAL(&s_mux);
        save_now();   // Also takes "in" / "out" away
        ESP_LOGI(TAG, "program IN / OUT (%s / %s) became patches of Script", in, out);
    }
    apply_defaults(defaults);
}

// Snapshot of what to write, taken under the lock
struct SavedSnapshot {
    char patches[PATCHES_LEN];
};

static void snapshot_locked(SavedSnapshot& snap)
{
    size_t pos = 0;
    snap.patches[0] = '\0';
    for (int i = 0; i < s_savedCount; i++) {
        char item[ITEM_LEN];
        if (s_saved[i].sel & MIDI_ROUTE_SEL_ALL) {
            snprintf(item, sizeof(item), "%.11s>%.11s", s_saved[i].from, s_saved[i].to);
        } else {
            char sel[ITEM_LEN - 2 * UI_MIDIDEV_KEY_LEN];
            format_selection(s_saved[i].sel, sel, sizeof(sel));
            snprintf(item, sizeof(item), "%.11s>%.11s:%s", s_saved[i].from, s_saved[i].to, sel);
        }
        size_t need = strlen(item) + (pos ? 1 : 0);
        if (pos + need >= sizeof(snap.patches)) break;
        if (pos) snap.patches[pos++] = ',';
        strcpy(snap.patches + pos, item);
        pos += strlen(item);
    }
}

static void write_saved(const SavedSnapshot& snap)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NAMESPACE, NVS_READWRITE, &h) != ESP_OK) {
        ESP_LOGW(TAG, "NVS open failed; patches not saved");
        return;
    }
    nvs_set_str(h, "patches", snap.patches);
    nvs_erase_key(h, "in");    // The old program IN / OUT (load_saved moved them)
    nvs_erase_key(h, "out");
    nvs_commit(h);
    nvs_close(h);
}

static void save_now()
{
    SavedSnapshot* snap = new SavedSnapshot;   // ~2.5KB, kept off the UI task's stack
    portENTER_CRITICAL(&s_mux);
    snapshot_locked(*snap);
    portEXIT_CRITICAL(&s_mux);
    write_saved(*snap);
    delete snap;
}

static int saved_find_locked(const char* from, const char* to)
{
    for (int i = 0; i < s_savedCount; i++) {
        if (strcmp(s_saved[i].from, from) == 0 && strcmp(s_saved[i].to, to) == 0) return i;
    }
    return -1;
}

static void saved_remove_locked(int i)
{
    for (int j = i; j < s_savedCount - 1; j++) s_saved[j] = s_saved[j + 1];
    s_savedCount--;
}

// --- Registering -----------------------------------------------------------------

int ui_mididev_register(const char* key, const char* name, midi_tmask_t bit,
                        uint16_t color, bool builtin)
{
    load_saved();
    if (!s_devs) return -1;
    int index;
    portENTER_CRITICAL(&s_mux);
    index = builtin ? find_key_locked(key) : -1;
    if (index < 0) index = find_bit_locked(bit);
    if (index < 0 && s_count < UI_MIDIDEV_MAX) {
        index = s_count++;
        Device& d = s_devs[index];
        memset(&d, 0, sizeof(d));
        if (builtin) {
            d.pub.flags = UI_MIDIDEV_BUILTIN;
            copy_str(d.pub.key, key, sizeof(d.pub.key));
            copy_str(d.defaultName, name, sizeof(d.defaultName));
        }
    }
    if (index >= 0) {
        Device& d = s_devs[index];
        if (bit != 0) {
            d.pub.bit = bit;
            d.pub.flags &= (uint8_t)~UI_MIDIDEV_STANDBY;
            d.wanted = false;
        } else if (d.pub.bit == 0) {
            d.pub.flags |= UI_MIDIDEV_STANDBY;
        }
        if (name && name[0]) copy_str(d.pub.name, name, sizeof(d.pub.name));
        if (!d.pub.name[0]) copy_str(d.pub.name, d.pub.key, sizeof(d.pub.name));
        d.pub.color = color;
    }
    portEXIT_CRITICAL(&s_mux);
    if (index >= 0) bump();
    return index;
}

bool ui_mididev_unregister(midi_tmask_t bit)
{
    bool found = false;
    portENTER_CRITICAL(&s_mux);
    int i = find_bit_locked(bit);
    if (i >= 0) {
        for (int j = i; j < s_count - 1; j++) s_devs[j] = s_devs[j + 1];
        s_count--;
        found = true;
    }
    portEXIT_CRITICAL(&s_mux);
    if (found) bump();
    return found;
}

static void route_saved(const char* only_key);

bool ui_mididev_activate(const char* key, midi_tmask_t bit)
{
    if (bit == 0) return false;
    bool found = false, was_standby = false;
    portENTER_CRITICAL(&s_mux);
    int i = find_key_locked(key);
    if (i >= 0) {
        was_standby = (s_devs[i].pub.flags & UI_MIDIDEV_STANDBY) != 0;
        s_devs[i].pub.bit = bit;
        s_devs[i].pub.flags &= (uint8_t)~UI_MIDIDEV_STANDBY;
        s_devs[i].wanted = false;
        found = true;
    }
    portEXIT_CRITICAL(&s_mux);
    // Its saved patches could not be routed without a bit: route them now,
    // and only them (the others are as the script left them), and their chains
    if (was_standby) {
        route_saved(key);
        ui_filter_restore(key);
    }
    if (found) bump();
    return found;
}

void ui_mididev_set_no_out(const char* key)
{
    portENTER_CRITICAL(&s_mux);
    int i = find_key_locked(key);
    if (i >= 0) s_devs[i].pub.flags |= UI_MIDIDEV_NO_OUT;
    portEXIT_CRITICAL(&s_mux);
    bump();
}

void ui_mididev_set_no_out_bit(midi_tmask_t bit)
{
    if (bit == 0) return;
    portENTER_CRITICAL(&s_mux);
    int i = find_bit_locked(bit);
    if (i >= 0) s_devs[i].pub.flags |= UI_MIDIDEV_NO_OUT;
    portEXIT_CRITICAL(&s_mux);
    bump();
}

// --- Reading -----------------------------------------------------------------------

int ui_mididev_count(void)
{
    return s_count;
}

bool ui_mididev_get(int index, ui_mididev_t* out)
{
    bool ok = false;
    portENTER_CRITICAL(&s_mux);
    if (index >= 0 && index < s_count && out) {
        *out = s_devs[index].pub;
        ok = true;
    }
    portEXIT_CRITICAL(&s_mux);
    return ok;
}

bool ui_mididev_builtin_key(midi_tmask_t bit, char* key, int len)
{
    bool ok = false;
    portENTER_CRITICAL(&s_mux);
    int i = find_bit_locked(bit);
    if (i >= 0 && (s_devs[i].pub.flags & UI_MIDIDEV_BUILTIN)) {
        copy_str(key, s_devs[i].pub.key, (size_t)len);
        ok = true;
    }
    portEXIT_CRITICAL(&s_mux);
    return ok;
}

midi_tmask_t ui_mididev_bit_of_key(const char* key)
{
    portENTER_CRITICAL(&s_mux);
    int i = find_key_locked(key);
    midi_tmask_t bit = i >= 0 ? s_devs[i].pub.bit : 0;
    portEXIT_CRITICAL(&s_mux);
    return bit;
}

int ui_mididev_find_bit(midi_tmask_t bit)
{
    portENTER_CRITICAL(&s_mux);
    int i = find_bit_locked(bit);
    portEXIT_CRITICAL(&s_mux);
    return i;
}

midi_tmask_t ui_mididev_connected_mask(void)
{
    return s_connected;
}

uint32_t ui_mididev_serial(void)
{
    return s_serial;
}

// --- Script ------------------------------------------------------------------------
// picoruby-midi's virtual port (midi_route.h). A send to its transport --
// the script's midi_out, or a C sender given it as device: -- is output from
// Script, so it goes along Script's routes. The route table never sends
// what is routed into Script to the transport: that is queued for the
// script's midi_in (MIDI.on).

static midi_tmask_t s_scriptBit;

static int script_tx_send(void* ctx, uint8_t cable, uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3)
{
    (void)ctx; (void)cable;
    if (s_scriptBit) MIDI_route_packet(s_scriptBit, cin & 0x0F, b1, b2, b3);
    return 0;
}

static bool script_tx_connected(void* ctx)
{
    (void)ctx;
    return true;
}

static const midi_transport_ops_t s_scriptOps = {
    .send_packet     = script_tx_send,
    .read_bytes      = nullptr,     // What reaches it is queued for Ruby, not read
    .bytes_available = nullptr,
    .is_connected    = script_tx_connected,
    .transport_id    = MIDI_TRANSPORT_ID_NONE,   // Not a wire transport
    .start_input     = nullptr,  // Nothing to start: it is never read
};

static const midi_transport_t s_scriptTransport = {
    .ops = &s_scriptOps,
    .ctx = nullptr,
};

void ui_mididev_script_init(void)
{
    if (s_scriptBit) return;
    s_scriptBit = MIDI_transport_register(&s_scriptTransport);
    if (s_scriptBit == 0) {
        ESP_LOGW(TAG, "MIDI transport registry full: no Script device");
        return;
    }
    MIDI_route_set_source(s_scriptBit, true);
    MIDI_route_set_virtual(s_scriptBit);
    ui_mididev_register(SCRIPT_KEY, "Script", s_scriptBit, UI_COLOR_WHITE, true);
}

midi_tmask_t ui_mididev_script_bit(void)
{
    return s_scriptBit;
}

// --- Patches -------------------------------------------------------------------------

uint32_t ui_mididev_patch_selection(int from, int to)
{
    ui_mididev_t a, b;
    if (!ui_mididev_get(from, &a) || !ui_mididev_get(to, &b)) return 0;
    if (a.bit && b.bit) {
        // Every route from a to b: a script may have routed channels separately
        uint32_t sel = 0;
        for (int i = 0; i < MIDI_ROUTE_MAX; i++) {
            midi_tmask_t src, dst;
            uint32_t s;
            if (!MIDI_route_get_selection(i, &src, &dst, &s)) continue;
            if (src != a.bit || !(dst & b.bit)) continue;
            if (s & MIDI_ROUTE_SEL_ALL) return MIDI_ROUTE_SEL_ALL;
            sel |= s;
        }
        return sel;
    }
    // A standby end: the saved patch is all there is
    uint32_t sel = 0;
    portENTER_CRITICAL(&s_mux);
    int i = saved_find_locked(a.key, b.key);
    if (i >= 0) sel = s_saved[i].sel;
    portEXIT_CRITICAL(&s_mux);
    return sel;
}

void ui_mididev_set_patch(int from, int to, uint32_t sel)
{
    ui_mididev_t a, b;
    if (from == to || !ui_mididev_get(from, &a) || !ui_mididev_get(to, &b)) return;
    load_saved();
    bool add = (sel != 0);
    bool saveable = (a.flags & UI_MIDIDEV_BUILTIN) && (b.flags & UI_MIDIDEV_BUILTIN);

    if (a.bit && b.bit) {
        MIDI_route_remove(a.bit, b.bit);
        // The patch's filters go with it (Ruby takes them down, notes off)
        if (!add) ui_filter_drop(a.bit, b.bit, saveable);
        if (add) {
            if (MIDI_route_add_selection(a.bit, b.bit, sel) != 0) {
                ESP_LOGW(TAG, "Route table full");
                add = false;
            } else {
                MIDI_route_start_source(a.bit);
            }
        }
    }

    // A standby end: only the saved chain there is to take off
    if (!add && saveable && !(a.bit && b.bit)) ui_filter_saved_drop(a.key, b.key);

    if (saveable) {
        portENTER_CRITICAL(&s_mux);
        int i = saved_find_locked(a.key, b.key);
        if (i >= 0) saved_remove_locked(i);
        if (add && s_savedCount < SAVED_MAX) {
            SavedPatch& sp = s_saved[s_savedCount++];
            copy_str(sp.from, a.key, sizeof(sp.from));
            copy_str(sp.to, b.key, sizeof(sp.to));
            sp.sel = sel;
        }
        // A standby end starts once Ruby sees it is wanted
        if (add) {
            if (a.flags & UI_MIDIDEV_STANDBY) s_devs[from].wanted = true;
            if (b.flags & UI_MIDIDEV_STANDBY) s_devs[to].wanted = true;
        }
        portEXIT_CRITICAL(&s_mux);
        save_now();
    }

    bump();
    post(add ? UI_MIDIDEV_EVENT_PATCH : UI_MIDIDEV_EVENT_UNPATCH, a.bit, b.bit, add ? sel : 0);
}

void ui_mididev_toggle_patch(int from, int to)
{
    // A patch comes off whatever it passes; a new one passes everything
    ui_mididev_set_patch(from, to, ui_mididev_patch_selection(from, to) ? 0 : MIDI_ROUTE_SEL_ALL);
}

// Route the saved patches (those involving only_key, or all for NULL); a
// standby end is marked wanted instead. Returns how many were routed.
static int route_saved_count(const char* only_key)
{
    int applied = 0;
    midi_tmask_t sources = 0;
    if (!s_saved) return 0;

    SavedPatch* saved = new SavedPatch[SAVED_MAX];   // ~900 bytes, kept off the caller's stack
    portENTER_CRITICAL(&s_mux);
    int n = s_savedCount;
    memcpy(saved, s_saved, sizeof(SavedPatch) * n);
    portEXIT_CRITICAL(&s_mux);

    for (int p = 0; p < n; p++) {
        if (only_key && strcmp(saved[p].from, only_key) != 0 && strcmp(saved[p].to, only_key) != 0) {
            continue;
        }
        midi_tmask_t src = 0, dst = 0;
        portENTER_CRITICAL(&s_mux);
        int a = find_key_locked(saved[p].from);
        int b = find_key_locked(saved[p].to);
        if (a >= 0 && b >= 0) {
            src = s_devs[a].pub.bit;
            dst = s_devs[b].pub.bit;
            if (!src) s_devs[a].wanted = true;
            if (!dst) s_devs[b].wanted = true;
        }
        portEXIT_CRITICAL(&s_mux);
        // A device this board does not have, or one still on standby
        if (!src || !dst) continue;
        if (MIDI_route_add_selection(src, dst, saved[p].sel) == 0) {
            sources |= src;
            applied++;
        }
    }
    delete[] saved;
    for (midi_tmask_t bit = 1; bit; bit <<= 1) {
        if (sources & bit) MIDI_route_start_source(bit);
    }
    return applied;
}

static void route_saved(const char* only_key)
{
    route_saved_count(only_key);
}

int ui_mididev_restore(void)
{
    load_saved();
    int applied = route_saved_count(nullptr);
    ui_filter_restore(nullptr);
    bump();
    return applied;
}

bool ui_mididev_save(void)
{
    load_saved();
    portENTER_CRITICAL(&s_mux);
    // Saved patches with a standby end, or one not listed now (a USB device
    // that is not plugged in), are not in the route table: keep them
    int keep = 0;
    for (int i = 0; i < s_savedCount; i++) {
        int a = find_key_locked(s_saved[i].from);
        int b = find_key_locked(s_saved[i].to);
        bool standby = a < 0 || b < 0 ||
                       (s_devs[a].pub.flags & UI_MIDIDEV_STANDBY) ||
                       (s_devs[b].pub.flags & UI_MIDIDEV_STANDBY);
        if (standby) s_saved[keep++] = s_saved[i];
    }
    s_savedCount = keep;
    for (int r = 0; r < MIDI_ROUTE_MAX; r++) {
        midi_tmask_t src, dst;
        uint32_t sel;
        if (!MIDI_route_get_selection(r, &src, &dst, &sel)) continue;
        int a = find_bit_locked(src);
        if (a < 0 || !(s_devs[a].pub.flags & UI_MIDIDEV_BUILTIN)) continue;
        for (midi_tmask_t bit = 1; bit; bit <<= 1) {
            if (!(dst & bit)) continue;
            int b = find_bit_locked(bit);
            if (b < 0 || !(s_devs[b].pub.flags & UI_MIDIDEV_BUILTIN)) continue;
            // Routes of the same pair (a script's, one per channel) fold into one
            int k = saved_find_locked(s_devs[a].pub.key, s_devs[b].pub.key);
            if (k >= 0) {
                if ((sel | s_saved[k].sel) & MIDI_ROUTE_SEL_ALL) s_saved[k].sel = MIDI_ROUTE_SEL_ALL;
                else s_saved[k].sel |= sel;
                continue;
            }
            if (s_savedCount >= SAVED_MAX) break;
            SavedPatch& sp = s_saved[s_savedCount++];
            copy_str(sp.from, s_devs[a].pub.key, sizeof(sp.from));
            copy_str(sp.to, s_devs[b].pub.key, sizeof(sp.to));
            sp.sel = sel;
        }
    }
    portEXIT_CRITICAL(&s_mux);
    save_now();
    ui_filter_save_live();
    return true;
}

bool ui_mididev_take_wanted(char* key, int len)
{
    bool found = false;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < s_count; i++) {
        if (s_devs[i].wanted && (s_devs[i].pub.flags & UI_MIDIDEV_STANDBY)) {
            s_devs[i].wanted = false;
            copy_str(key, s_devs[i].pub.key, (size_t)len);
            found = true;
            break;
        }
    }
    portEXIT_CRITICAL(&s_mux);
    return found;
}

// --- USB host devices -----------------------------------------------------------------
// The driver gives each MIDI device a slot with a transport bit of its own
// (slot 0 is 0x01). A device keeps its slot while it is plugged in and usually
// gets it back when it returns, but a slot can pass to another device.

#if CONFIG_USB_MIDI_HOST_ENABLED
// Saved patches of the one "USB Host" device there was before (whatever was
// plugged in): they go to the first device that is plugged in
static constexpr const char* LEGACY_USB_KEY = "usb_host";

// "u" + VID + PID, plus the slot when an identical device on a lower slot is
// plugged in too (so two of the same are two devices)
static void usb_key(int slot, const usb_midi_host_device_info_t& info, char* key)
{
    int len = snprintf(key, UI_MIDIDEV_KEY_LEN, "u%04x%04x", info.vendor_id, info.product_id);
    for (int s = 0; s < slot; s++) {
        usb_midi_host_device_info_t other;
        if (USB_MIDI_HOST_dev_info(s, &other) && other.vendor_id == info.vendor_id &&
            other.product_id == info.product_id) {
            snprintf(key + len, UI_MIDIDEV_KEY_LEN - len, "%d", slot);
            return;
        }
    }
}

// Every route and filter from or to `bit` (the device that had it is gone)
static void drop_routes_of(midi_tmask_t bit)
{
    MIDI_route_remove(bit, MIDI_TMASK_ALL);
    MIDI_route_clear_filter(bit, MIDI_ROUTE_DST_ALL);
    for (midi_tmask_t b = 1; b; b <<= 1) {
        if (b == bit) continue;
        MIDI_route_remove(b, bit);
        MIDI_route_clear_filter(b, bit);
    }
}

static void migrate_legacy_usb(const char* key)
{
    bool changed = false;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < s_savedCount; i++) {
        SavedPatch& sp = s_saved[i];
        if (strcmp(sp.from, LEGACY_USB_KEY) == 0) { copy_str(sp.from, key, sizeof(sp.from)); changed = true; }
        if (strcmp(sp.to, LEGACY_USB_KEY) == 0) { copy_str(sp.to, key, sizeof(sp.to)); changed = true; }
    }
    portEXIT_CRITICAL(&s_mux);
    if (changed) {
        save_now();
        ESP_LOGI(TAG, "patches of %s are now %s's", LEGACY_USB_KEY, key);
    }
}

// List the devices plugged in (UI task, from ui_mididev_tick)
static void sync_usb_host()
{
    if (!s_devs) return;
    for (int slot = 0; slot < USB_MIDI_HOST_MAX_DEVICES; slot++) {
        midi_tmask_t bit = USB_MIDI_HOST_dev_bit(slot);
        usb_midi_host_device_info_t info;
        if (!bit || !USB_MIDI_HOST_dev_info(slot, &info)) continue;
        char key[UI_MIDIDEV_KEY_LEN];
        usb_key(slot, info, key);

        portENTER_CRITICAL(&s_mux);
        int i = find_key_locked(key);
        midi_tmask_t old = i >= 0 ? s_devs[i].pub.bit : 0;
        int holder = find_bit_locked(bit);
        portEXIT_CRITICAL(&s_mux);
        if (i >= 0 && old == bit) continue;   // Listed already

        // The slot had another device: that one's row goes, with its routes
        if (holder >= 0 && holder != i) {
            drop_routes_of(bit);
            ui_mididev_unregister(bit);
        }
        // This device had another slot: the routes there were its
        if (old) drop_routes_of(old);

        char name[UI_MIDIDEV_NAME_LEN];
        copy_str(name, info.product[0] ? info.product : "USB MIDI", sizeof(name));
        migrate_legacy_usb(key);
        if (ui_mididev_register(key, name, bit, UI_COLOR_GREEN, true) < 0) {
            ESP_LOGW(TAG, "device list full: %s not listed", name);
            continue;
        }
        ESP_LOGI(TAG, "USB device %s (%s) is 0x%04X", key, name, (unsigned)bit);
        route_saved(key);
        ui_filter_restore(key);
    }
}
#endif

// --- BLE-MIDI host peripherals --------------------------------------------------------
// Like the USB host's: each peripheral in a slot with a transport bit of its
// own; one that connects again gets its slot back unless another took it.

#if !CONFIG_USB_MIDI_HOST_ENABLED
// (the USB host's helper, for builds without it)
static void drop_routes_of(midi_tmask_t bit)
{
    MIDI_route_remove(bit, MIDI_TMASK_ALL);
    MIDI_route_clear_filter(bit, MIDI_ROUTE_DST_ALL);
    for (midi_tmask_t b = 1; b; b <<= 1) {
        if (b == bit) continue;
        MIDI_route_remove(b, bit);
        MIDI_route_clear_filter(b, bit);
    }
}
#endif

// "b" + the low 4 bytes of the address (the key has room for 11 characters)
static void ble_key(const ble_midi_peer_t& p, char* key)
{
    snprintf(key, UI_MIDIDEV_KEY_LEN, "b%02x%02x%02x%02x", p.addr[2], p.addr[3], p.addr[4], p.addr[5]);
}

// List the peripherals the BLE-MIDI host has had (UI task, from ui_mididev_tick)
static void sync_ble_host()
{
    if (!s_devs || !BLE_MIDI_HOST_available()) return;
    for (int slot = 0; slot < BLE_MIDI_HOST_MAX_DEVICES; slot++) {
        midi_tmask_t bit = BLE_MIDI_HOST_dev_bit(slot);
        ble_midi_peer_t info;
        if (!bit || BLE_MIDI_HOST_dev_info(slot, &info) != 0) continue;
        char key[UI_MIDIDEV_KEY_LEN];
        ble_key(info, key);

        portENTER_CRITICAL(&s_mux);
        int i = find_key_locked(key);
        midi_tmask_t old = i >= 0 ? s_devs[i].pub.bit : 0;
        int holder = find_bit_locked(bit);
        portEXIT_CRITICAL(&s_mux);
        if (i >= 0 && old == bit) continue;   // Listed already

        if (holder >= 0 && holder != i) {
            drop_routes_of(bit);
            ui_mididev_unregister(bit);
        }
        if (old) drop_routes_of(old);

        char name[UI_MIDIDEV_NAME_LEN];
        copy_str(name, info.name[0] ? info.name : "BLE MIDI", sizeof(name));
        if (ui_mididev_register(key, name, bit, UI_COLOR_BLUE, true) < 0) {
            ESP_LOGW(TAG, "device list full: %s not listed", name);
            continue;
        }
        ESP_LOGI(TAG, "BLE peripheral %s (%s) is 0x%04X", key, name, (unsigned)bit);
        route_saved(key);
        ui_filter_restore(key);
    }
}

// --- Housekeeping ----------------------------------------------------------------------

void ui_mididev_tick(void)
{
    ui_filter_tick();
    uint32_t now = (uint32_t)(esp_timer_get_time() / 1000);
    if (now - s_lastTickMs < TICK_MS) return;
    s_lastTickMs = now;
#if CONFIG_USB_MIDI_HOST_ENABLED
    sync_usb_host();
#endif
    sync_ble_host();

    midi_tmask_t bits[UI_MIDIDEV_MAX];
    int n = 0;
    portENTER_CRITICAL(&s_mux);
    for (int i = 0; i < s_count; i++) bits[n++] = s_devs[i].pub.bit;
    portEXIT_CRITICAL(&s_mux);

    midi_tmask_t up = 0;
    for (int i = 0; i < n; i++) {
        if (bits[i] && transport_up(bits[i])) up |= bits[i];
    }
    midi_tmask_t changed = up ^ s_connected;
    if (!changed) return;
    s_connected = up;
    bump();
    for (midi_tmask_t bit = 1; bit; bit <<= 1) {
        if (changed & bit) {
            post((up & bit) ? UI_MIDIDEV_EVENT_CONNECT : UI_MIDIDEV_EVENT_DISCONNECT, bit, 0, 0);
        }
    }
}

void ui_mididev_cleanup(void)
{
    portENTER_CRITICAL(&s_mux);
    // The script's own devices go; built-ins get their names back
    int keep = 0;
    for (int i = 0; i < s_count; i++) {
        Device& d = s_devs[i];
        if (!(d.pub.flags & UI_MIDIDEV_BUILTIN)) continue;
        copy_str(d.pub.name, d.defaultName, sizeof(d.pub.name));
        d.wanted = false;
        s_devs[keep++] = d;
    }
    s_count = keep;
    portEXIT_CRITICAL(&s_mux);
    // The script's filters went with its VM
    ui_filter_cleanup();
    bump();
}
