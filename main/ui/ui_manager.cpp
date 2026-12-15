#include "ui_manager.h"
#include "screen_log.h"
#include "screen_main.h"
#include "screen_pad.h"
#include "screen_midi_devices.h"
#include "screen_script.h"
#include "screen_settings.h"
#include "screen_tombola.h"
#include "screen_knob.h"
#include "screen_xypad.h"
#include "screen_keys.h"
#include "screen_sequencer.h"
#include "screen_bluetooth.h"
#include "screen_timer.h"
#include "ble_midi_settings.h"
#include "screen_home.h"
#include "screen_layout.h"
#include "ui_layout.h"
#include "ui_strip.h"
#include <stdio.h>
#include <string.h>
#include <M5Unified.h>
#include "esp_log.h"

extern "C" {
#include "midi.h"
#include "midi_route.h"
#include "midi_transport.h"
#include "ble_midi_device.h"
#include "ble_midi_host.h"
#include "usb_midi_host.h"
#include "usb_midi_device.h"
#include "uart_midi.h"
}

static const char* TAG = "UI_MANAGER";

// UIManager implementation
UIManager& UIManager::getInstance()
{
    static UIManager instance;
    return instance;
}

UIManager::UIManager()
    : m_currentIndex(0)
    , m_currentArg(-1)
    , m_previousIndex(-1)
    , m_previousArg(-1)
    , m_menuHidden(0)
    , m_requestMux(portMUX_INITIALIZER_UNLOCKED)
    , m_pendingIndex(-1)
    , m_pendingArg(-1)
    , m_initialized(false)
    , m_needsRedraw(true)
    , m_loading(true)
    , m_loadingDone(0)
    , m_loadingTotal(0)
    , m_loadingSerial(1)
    , m_loadingDrawn(0)
    , m_internalBpm(UI_BPM_DEFAULT)
    , m_externalBpm(0.0f)
    , m_selectedExternalBpmSource(MIDI_INTERFACE_USB)
    , m_syncMode(false)
    , m_bpmChangeCallback(nullptr)
    , m_padEventCallback(nullptr)
{
    for (int i = 0; i < UI_SCREEN_COUNT; i++) {
        m_screens[i] = nullptr;
    }
    for (int i = 0; i < MAX_TOUCH_POINTS; i++) {
        m_touchStates[i].isPressed = false;
        m_touchStates[i].inContent = false;
        m_touchStates[i].x = 0;
        m_touchStates[i].y = 0;
    }
    for (int i = 0; i < MIDI_INTERFACE_COUNT; i++) {
        m_externalBpmBySource[i] = 0.0f;
    }
    m_clockWatch = 0;
    // Locked from power-up: main_task.rb ends it once /sd is loaded
    snprintf(m_loadingLabel, sizeof(m_loadingLabel), "Starting");
}

UIManager::~UIManager()
{
    // Placeholder screens are static, no need to delete
}

esp_err_t UIManager::init()
{
    if (m_initialized) {
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Initializing UI Manager");

    // Before anything else claims internal RAM: the screens' off-screen
    // buffer only fits there if it is taken while the heap is still whole.
    ui_strip::init();
    ui_layout::init();
    // The script itself is the first MIDI device (midi_in / midi_out)
    ui_mididev_script_init();
    // The tempo's clock is a MIDI device from the start (MIDI Devices, MIDI.route)
    ui_tempo_init();
    // The sequencer is always there too (a transport, playing on the clock it gets)
    ui_seq_init();
    // So are the Tombola and the XYPad (route sources; notes sent to the Tombola are balls)
    ui_tombola_init();
    ui_xypad_default();   // The default pad (main_task.rb lists it on MIDI Devices)

    // Initialize screens (placeholders for now)
    initScreens();

    // Reset any text-scroll state left over from lcd_console boot screen.
    // Without this, setTextScroll(true) and setScrollRect from lcd_console_init
    // remain active globally and cause flicker (the scroll-rect area gets
    // filled with the scroll-rect's bgcolor whenever a print() crosses an
    // invisible boundary).
    M5.Lcd.setTextScroll(false);
    M5.Lcd.setScrollRect(0, 0, M5.Lcd.width(), M5.Lcd.height());

    // Enter the first screen. The first update() paints it, replacing the
    // boot console in one go.
    m_currentIndex = UI_SCREEN_HOME;
    if (m_screens[m_currentIndex]) {
        m_screens[m_currentIndex]->enter();
    }

    m_initialized = true;
    m_needsRedraw = true;

    return ESP_OK;
}

void UIManager::initScreens()
{
    // Initialize all screens
    m_screens[UI_SCREEN_MAIN] = &getScreenMain();
    m_screens[UI_SCREEN_PADS] = &getScreenPads();
    m_screens[UI_SCREEN_MIDI_INFO] = &getScreenMidiDevices();
    m_screens[UI_SCREEN_LOGS] = &getScreenLog();
    m_screens[UI_SCREEN_SCRIPTS] = &getScreenScripts();
    m_screens[UI_SCREEN_SETTINGS] = &getScreenSettings();
    m_screens[UI_SCREEN_TOMBOLA] = &getScreenTombola();
    m_screens[UI_SCREEN_KNOBS] = &getScreenKnobs();
    m_screens[UI_SCREEN_XYPAD] = &getScreenXYPad();
    m_screens[UI_SCREEN_LAYOUT] = &getScreenLayout();
    m_screens[UI_SCREEN_HOME] = &getScreenHome();
    m_screens[UI_SCREEN_KEYS] = &getScreenKeys();
    m_screens[UI_SCREEN_SEQUENCER] = &getScreenSequencer();
    m_screens[UI_SCREEN_TIMER] = &getScreenTimer();
    // Only with BLE-MIDI in the build (a missing screen is left out of Home)
    m_screens[UI_SCREEN_BLUETOOTH] = ble_midi_settings_available() ? &getScreenBluetooth() : nullptr;
}

// The BLE transports whose clock the Tempo screen's BLE source follows: the
// BLE-MIDI device (a Mac / iPad), then the peripherals of the BLE-MIDI host
static int ble_clock_bits(midi_tmask_t* out, int max)
{
    int n = 0;
    midi_tmask_t dev = BLE_MIDI_DEVICE_transport_bit();
    if (dev && n < max) out[n++] = dev;
    for (int i = 0; i < BLE_MIDI_HOST_MAX_DEVICES && n < max; i++) {
        midi_tmask_t b = BLE_MIDI_HOST_dev_bit(i);
        if (b) out[n++] = b;
    }
    return n;
}

// The USB-MIDI host's devices whose clock the Tempo screen's USB-H source
// follows (every slot that has a transport bit; no bit is reserved)
static int usb_host_clock_bits(midi_tmask_t* out, int max)
{
    int n = 0;
    for (int i = 0; i < USB_MIDI_HOST_MAX_DEVICES && n < max; i++) {
        midi_tmask_t b = USB_MIDI_HOST_dev_bit(i);
        if (b) out[n++] = b;
    }
    return n;
}

// The first of `bits` that has a tempo
static float first_external_bpm(const midi_tmask_t* bits, int n)
{
    for (int i = 0; i < n; i++) {
        float bpm = MIDI_Input_get_external_bpm_from(bits[i]);
        if (bpm > 0.0f) return bpm;
    }
    return 0.0f;
}

static float ble_external_bpm()
{
    midi_tmask_t bits[1 + BLE_MIDI_HOST_MAX_DEVICES];
    return first_external_bpm(bits, ble_clock_bits(bits, 1 + BLE_MIDI_HOST_MAX_DEVICES));
}

static float usb_host_external_bpm()
{
    midi_tmask_t bits[USB_MIDI_HOST_MAX_DEVICES];
    return first_external_bpm(bits, usb_host_clock_bits(bits, USB_MIDI_HOST_MAX_DEVICES));
}

void UIManager::update()
{
    if (!m_initialized) return;
    ui_strip::FrameScope frame;   // "strip stats": this frame's drawing time

    // Update external BPM from C side (every 100ms)
    static uint32_t lastBpmUpdate = 0;
    uint32_t now = esp_timer_get_time() / 1000;  // Convert to ms
    if (now - lastBpmUpdate > 100) {
        updateClockWatch();

        float usbBpm = usb_host_external_bpm();
        float samBpm = MIDI_Input_get_external_bpm_from(UART_MIDI_transport_bit());
        float devBpm = MIDI_Input_get_external_bpm_from(USB_MIDI_DEVICE_transport_bit());

        // Track if any source just started receiving BPM
        bool usbStarted = (m_externalBpmBySource[MIDI_INTERFACE_USB] <= 0.0f && usbBpm > 0.0f);
        bool samStarted = (m_externalBpmBySource[MIDI_INTERFACE_DIN] <= 0.0f && samBpm > 0.0f);
        bool devStarted = (m_externalBpmBySource[MIDI_INTERFACE_USB_DEVICE] <= 0.0f && devBpm > 0.0f);

        setExternalBpmSource(MIDI_INTERFACE_USB, usbBpm);
        setExternalBpmSource(MIDI_INTERFACE_DIN, samBpm);
        // BLE-MIDI (device, then the host's peripherals)
        setExternalBpmSource(MIDI_INTERFACE_BLE, ble_external_bpm());
        setExternalBpmSource(MIDI_INTERFACE_USB_DEVICE, devBpm);

        // Auto-select source if currently selected source has no BPM
        float currentSourceBpm = m_externalBpmBySource[m_selectedExternalBpmSource];
        if (currentSourceBpm <= 0.0f) {
            // Try to find a source with BPM (prefer DIN > USB host > USB device > BLE)
            if (samBpm > 0.0f) {
                setExternalBpmSourceSelection(MIDI_INTERFACE_DIN);
            } else if (usbBpm > 0.0f) {
                setExternalBpmSourceSelection(MIDI_INTERFACE_USB);
            } else if (devBpm > 0.0f) {
                setExternalBpmSourceSelection(MIDI_INTERFACE_USB_DEVICE);
            }
        }
        // Also auto-select when a new source starts receiving (prefer DIN)
        else if (samStarted) {
            setExternalBpmSourceSelection(MIDI_INTERFACE_DIN);
        } else if (usbStarted && m_selectedExternalBpmSource != MIDI_INTERFACE_DIN) {
            setExternalBpmSourceSelection(MIDI_INTERFACE_USB);
        } else if (devStarted && m_selectedExternalBpmSource != MIDI_INTERFACE_DIN
                   && m_selectedExternalBpmSource != MIDI_INTERFACE_USB) {
            setExternalBpmSourceSelection(MIDI_INTERFACE_USB_DEVICE);
        }

        lastBpmUpdate = now;
    }

    // Switches requested from other tasks (UI.show) happen here, on the task
    // that owns the screens, before this pass touches or draws anything.
    applyPendingRequest();

    // Handle touch input
    handleTouch();

    // Step the tombola sequencer. Deliberately outside the current-screen
    // check: a running patch must keep playing while the user is looking at
    // another screen.
    ui_tombola_tick();
    ui_mididev_tick();
    ui_tempo_tick();
    ui_timer_tick();     // After the tempo: Start / Stop of the clock start / halt it

    // The loading box changed (or came and went): repaint it with the rest
    if (m_loadingSerial != m_loadingDrawn) {
        m_loadingDrawn = m_loadingSerial;
        m_needsRedraw = true;
    }

    // Update current screen. Not when a full repaint is pending (a screen
    // was just switched to, say): update() draws its incremental changes
    // straight to the panel, over whatever is still showing, and the repaint
    // below covers all of it anyway. Nor while loading: it would draw over
    // the loading box.
    if (m_screens[m_currentIndex] && !m_needsRedraw && !m_loading) {
        m_screens[m_currentIndex]->update();
    }

    // Full repaint: the whole screen is composed off-screen through the
    // shared strip and replaced band by band, so the panel never shows it
    // cleared or half-drawn (screens no longer draw in enter()). Without the
    // strip it is drawn straight to the panel.
    if (m_needsRedraw) {
        Screen* screen = m_screens[m_currentIndex];
        auto paintAll = [&]() {
            drawStatusBar();
            ui_clear_content_area();
            if (screen) screen->draw();
            drawNavBar();
            if (m_loading) drawLoading();
        };
        if (!ui_strip::compose(0, UI_SCREEN_HEIGHT, paintAll)) {
            M5.Lcd.startWrite();
            paintAll();
            M5.Lcd.endWrite();
        }
        m_needsRedraw = false;
    }

    // Push this pass's drawing out of the CPU cache.
    //
    // Tab5's panel is a framebuffer panel: LovyanGFX draws with the CPU into
    // cached write-back PSRAM, and the MIPI-DSI scans that memory out by DMA
    // without snooping the cache. Panel_FrameBufferBase tracks what was
    // modified and writes those lines back -- but only in display(), which
    // endWrite() does not call. Nothing here called it, so drawing reached the
    // panel only when a cache line happened to be evicted: in whatever order,
    // whenever, and never at all for a region small enough to sit in cache
    // undisturbed. The screen showed a mixture of new and stale pixels.
    //
    // Large fills hid this by evicting each other, which is why it only became
    // obvious with the Knobs screen, whose drawing is a scatter of thin arcs
    // and three-character numbers.
    //
    // display() writes back just the modified range, costs nothing when
    // nothing was drawn, and is an empty no-op on CoreS3's SPI panel, where
    // the pixels went out over the bus as they were drawn.
    M5.Lcd.display();
}

void UIManager::handleTouch()
{
    // Get number of active touch points
    uint8_t touchCount = M5.Touch.getCount();

    // Track which touch points are currently active (by touch ID)
    bool currentlyPressed[MAX_TOUCH_POINTS] = {false};

    // Process each active touch point
    for (uint8_t i = 0; i < touchCount && i < MAX_TOUCH_POINTS; i++) {
        auto touch = M5.Touch.getDetail(i);
        if (!touch.isPressed()) continue;

        // Use the actual touch ID from the hardware
        uint8_t touchId = touch.id;
        if (touchId >= MAX_TOUCH_POINTS) continue;

        currentlyPressed[touchId] = true;
        int x = touch.x;
        int y = touch.y;

        if (!m_touchStates[touchId].isPressed) {
            // New touch start
            m_touchStates[touchId].isPressed = true;
            m_touchStates[touchId].inContent = false;
            m_touchStates[touchId].x = x;
            m_touchStates[touchId].y = y;

            // Check which area was touched
            if (m_loading) {
                // Locked: the touch is tracked (so it stays ignored until it
                // lifts, even if loading ends first) but goes nowhere
            } else if (y < UI_STATUS_BAR_HEIGHT) {
                // Status bar - ignore
            } else if (y >= UI_SCREEN_HEIGHT - UI_NAV_BAR_HEIGHT) {
                // Navigation bar - only handle on first touch point (touchId 0)
                if (touchId == 0) {
                    if (x < UI_NAV_ZONE_LEFT_END) {
                        goHome();
                    } else if (x >= UI_NAV_ZONE_RIGHT_START) {
                        goBack();
                    } else {
                        if (m_screens[m_currentIndex]) {
                            m_screens[m_currentIndex]->onNavCenter();
                        }
                    }
                }
            } else {
                // Content area - pass to current screen with touch ID
                m_touchStates[touchId].inContent = true;
                if (m_screens[m_currentIndex]) {
                    m_screens[m_currentIndex]->onTouch(touchId, x, y, true);
                }
            }
        } else {
            // Touch point moved
            m_touchStates[touchId].x = x;
            m_touchStates[touchId].y = y;
            if (m_touchStates[touchId].inContent && m_screens[m_currentIndex]) {
                m_screens[m_currentIndex]->onTouchMove(touchId, x, y);
            }
        }
    }

    // Check for released touch points
    for (int touchId = 0; touchId < MAX_TOUCH_POINTS; touchId++) {
        if (m_touchStates[touchId].isPressed && !currentlyPressed[touchId]) {
            // Touch released. Keyed off where the press landed, not where the
            // finger ended up: a drag that wanders onto the nav bar before
            // lifting still has to reach the screen, or it never learns the
            // touch ended (a pad would stay stuck down, a drag stuck active).
            if (m_touchStates[touchId].inContent && m_screens[m_currentIndex]) {
                m_screens[m_currentIndex]->onTouch(touchId, m_touchStates[touchId].x, m_touchStates[touchId].y, false);
            }

            m_touchStates[touchId].isPressed = false;
            m_touchStates[touchId].inContent = false;
        }
    }
}

void UIManager::drawStatusBar()
{
    if (m_screens[m_currentIndex]) {
        ui_draw_status_bar(m_screens[m_currentIndex]->getTitle());
    }
}

void UIManager::drawNavBar()
{
    const char* centerLabel = nullptr;
    if (m_screens[m_currentIndex]) {
        centerLabel = m_screens[m_currentIndex]->getNavCenterLabel();
    }
    if (!centerLabel) {
        centerLabel = m_screens[m_currentIndex] ? m_screens[m_currentIndex]->getTitle() : "";
    }
    ui_draw_nav_bar(centerLabel, m_currentIndex != UI_SCREEN_HOME, canGoBack());
}

// --- Loading lock -------------------------------------------------------------

void UIManager::setLoading(const char* label, int done, int total)
{
    portENTER_CRITICAL(&m_requestMux);
    m_loading = label != nullptr;
    if (label) {
        strncpy(m_loadingLabel, label, sizeof(m_loadingLabel) - 1);
        m_loadingLabel[sizeof(m_loadingLabel) - 1] = '\0';
    }
    m_loadingDone = done;
    m_loadingTotal = total;
    m_loadingSerial = m_loadingSerial + 1;
    portEXIT_CRITICAL(&m_requestMux);
}

// A box over the middle of the content: "Loading", what is being loaded and
// a bar (when the total is known). Called from the full repaint.
void UIManager::drawLoading()
{
    char label[sizeof(m_loadingLabel)];
    int done, total;
    portENTER_CRITICAL(&m_requestMux);
    memcpy(label, m_loadingLabel, sizeof(label));
    done = m_loadingDone;
    total = m_loadingTotal;
    portEXIT_CRITICAL(&m_requestMux);

#if defined(UI_LAYOUT_LARGE)
    const int text = 2, pad = 24, barH = 20;
#else
    const int text = 1, pad = 10, barH = 10;
#endif
    const int lineH = 8 * text;
    int w = UI_SCREEN_WIDTH * 2 / 3;
    int h = pad * 4 + lineH * 2 + barH;
    int x = (UI_SCREEN_WIDTH - w) / 2;
    int y = UI_CONTENT_Y + (UI_CONTENT_HEIGHT - h) / 2;

    auto& g = ui_gfx();
    g.fillRect(x, y, w, h, UI_COLOR_BLACK);
    g.drawRect(x, y, w, h, UI_COLOR_GRAY);

    g.setTextSize(text);
    g.setTextColor(UI_COLOR_WHITE, UI_COLOR_BLACK);
    g.setCursor(x + pad, y + pad);
    if (total > 0) {
        g.printf("Loading... %d / %d", done, total);
    } else {
        g.print("Loading...");
    }
    // The label, cut to the box
    int maxChars = (w - pad * 2) / (6 * text);
    if (maxChars < 0) maxChars = 0;
    if ((int)strlen(label) > maxChars) label[maxChars] = '\0';
    g.setTextColor(UI_COLOR_GRAY, UI_COLOR_BLACK);
    g.setCursor(x + pad, y + pad * 2 + lineH);
    g.print(label);

    int bx = x + pad, by = y + pad * 3 + lineH * 2, bw = w - pad * 2;
    g.drawRect(bx, by, bw, barH, UI_COLOR_DARKGRAY);
    if (total > 0) {
        if (done > total) done = total;
        int fw = (bw - 4) * done / total;
        if (fw > 0) g.fillRect(bx + 2, by + 2, fw, barH - 4, UI_COLOR_GREEN);
    }
}

// --- Navigation --------------------------------------------------------------

// The Home menu, in display order. UI_SCREEN_LAYOUT stands for every live
// layout, each of which becomes an item of its own.
static const struct { ui_screen_index_t screen; uint8_t group; } MENU_ORDER[] = {
    { UI_SCREEN_PADS,      MENU_GROUP_PERFORM },
    { UI_SCREEN_KNOBS,     MENU_GROUP_PERFORM },
    { UI_SCREEN_XYPAD,     MENU_GROUP_PERFORM },
    { UI_SCREEN_KEYS,      MENU_GROUP_PERFORM },
    { UI_SCREEN_SEQUENCER, MENU_GROUP_PERFORM },
    { UI_SCREEN_TOMBOLA,   MENU_GROUP_PERFORM },
    { UI_SCREEN_LAYOUT,    MENU_GROUP_PERFORM },
    { UI_SCREEN_MAIN,      MENU_GROUP_STATE },
    { UI_SCREEN_TIMER,     MENU_GROUP_STATE },
    { UI_SCREEN_MIDI_INFO, MENU_GROUP_STATE },
    { UI_SCREEN_BLUETOOTH, MENU_GROUP_STATE },
    { UI_SCREEN_SCRIPTS,   MENU_GROUP_SYSTEM },
    { UI_SCREEN_LOGS,      MENU_GROUP_SYSTEM },
    { UI_SCREEN_SETTINGS,  MENU_GROUP_SYSTEM },
};

// Screens a script may never hide: without them there is no way back to the
// menu, or to stopping the script that hid everything.
static constexpr uint32_t MENU_ALWAYS_VISIBLE =
    (1u << UI_SCREEN_HOME) | (1u << UI_SCREEN_SCRIPTS);

bool UIManager::isAvailable(ui_screen_index_t index, int arg) const
{
    if (index < 0 || index >= UI_SCREEN_COUNT) return false;
    if (!m_screens[index]) return false;
    if ((m_menuHidden & ~MENU_ALWAYS_VISIBLE) & (1u << index)) return false;
    if (index == UI_SCREEN_LAYOUT) {
        // -1 means "the layout last shown"; it still has to exist
        if (arg < 0) arg = ui_layout_last_shown();
        return ui_layout_exists(arg);
    }
    return true;
}

int UIManager::menuCapacity() const
{
    return (int)(sizeof(MENU_ORDER) / sizeof(MENU_ORDER[0])) + ui_layout_count();
}

int UIManager::buildMenu(MenuItem* out, int max) const
{
    int n = 0;
    for (const auto& e : MENU_ORDER) {
        if (e.screen == UI_SCREEN_LAYOUT) {
            for (int id = ui_layout_next(-1); id >= 0; id = ui_layout_next(id)) {
                if (n >= max) return n;
                if (!isAvailable(UI_SCREEN_LAYOUT, id)) continue;
                out[n++] = { UI_SCREEN_LAYOUT, id, e.group };
            }
            continue;
        }
        if (n >= max) return n;
        if (!isAvailable(e.screen, -1)) continue;
        out[n++] = { e.screen, -1, e.group };
    }
    return n;
}

void UIManager::setMenuHidden(uint32_t hidden)
{
    m_menuHidden = hidden & ~MENU_ALWAYS_VISIBLE;
    // The tiles and the Back button may have changed
    if (m_currentIndex == UI_SCREEN_HOME || m_previousIndex >= 0) {
        m_needsRedraw = true;
    }
}

uint32_t UIManager::getMenuHidden() const
{
    return m_menuHidden;
}

void UIManager::setScreen(ui_screen_index_t index, int arg, ui_screen_source_t source)
{
    if (index < 0 || index >= UI_SCREEN_COUNT || !m_screens[index]) {
        return;
    }
    if (index == UI_SCREEN_LAYOUT && arg < 0) {
        arg = ui_layout_last_shown();
    }

    // Already there: only the argument (a Knobs bank) can still change. A
    // different layout is a different page, so that does switch for real.
    if (index == m_currentIndex &&
        !(index == UI_SCREEN_LAYOUT && arg != m_currentArg)) {
        if (arg >= 0) m_screens[index]->onShowArg(arg);
        return;
    }

    int from = m_currentIndex;
    int fromArg = m_currentArg;

    if (m_screens[m_currentIndex]) {
        m_screens[m_currentIndex]->leave();
    }

    m_currentIndex = index;
    m_currentArg = (index == UI_SCREEN_LAYOUT) ? arg : -1;
    if (arg >= 0) {
        m_screens[m_currentIndex]->onShowArg(arg);
    }
    m_screens[m_currentIndex]->enter();

    // Back skips Home: going A -> Home -> B leaves Back pointing at A, so it
    // flips between the two screens actually in use.
    if (from != UI_SCREEN_HOME) {
        m_previousIndex = from;
        m_previousArg = fromArg;
    }

    m_needsRedraw = true;

    ui_event_t event;
    event.type = UI_EVENT_SCREEN_CHANGE;
    event.data.screen.index = (uint8_t)index;
    event.data.screen.from = (uint8_t)from;
    event.data.screen.source = (uint8_t)source;
    event.data.screen.layout = (int16_t)m_currentArg;
    ui_event_push(&event);

    ESP_LOGD(TAG, "Switched to screen %d (arg %d)", m_currentIndex, arg);
}

void UIManager::goHome()
{
    setScreen(UI_SCREEN_HOME, -1, UI_SCREEN_SOURCE_TOUCH);
}

bool UIManager::canGoBack() const
{
    int prev = m_previousIndex;
    if (prev < 0) return false;
    if (prev == m_currentIndex && m_previousArg == m_currentArg) return false;
    return isAvailable((ui_screen_index_t)prev, m_previousArg);
}

void UIManager::goBack()
{
    if (!canGoBack()) return;
    setScreen((ui_screen_index_t)m_previousIndex, m_previousArg, UI_SCREEN_SOURCE_TOUCH);
}

bool UIManager::resolveStep(int dir, ui_screen_index_t& index, int& arg) const
{
    int cap = menuCapacity();
    MenuItem* items = (MenuItem*)malloc(sizeof(MenuItem) * cap);
    if (!items) return false;
    int n = buildMenu(items, cap);
    if (n == 0) {
        free(items);
        return false;
    }

    int pos = -1;
    for (int i = 0; i < n; i++) {
        if (items[i].screen == m_currentIndex &&
            (items[i].screen != UI_SCREEN_LAYOUT || items[i].arg == m_currentArg)) {
            pos = i;
            break;
        }
    }

    int next;
    if (pos < 0) {
        // On Home (or a screen that just got hidden): start from either end
        next = (dir > 0) ? 0 : n - 1;
    } else {
        next = (pos + (dir > 0 ? 1 : n - 1)) % n;
    }
    index = items[next].screen;
    arg = items[next].arg;
    free(items);
    return true;
}

bool UIManager::requestScreen(ui_screen_index_t index, int arg)
{
    if (!isAvailable(index, arg)) return false;

    portENTER_CRITICAL(&m_requestMux);
    m_pendingIndex = index;
    m_pendingArg = arg;
    portEXIT_CRITICAL(&m_requestMux);
    return true;
}

bool UIManager::requestBack()
{
    // Resolved now, against what is on screen now, so UI.screen can report
    // the destination before the UI task gets round to it.
    if (!canGoBack()) return false;
    return requestScreen((ui_screen_index_t)m_previousIndex, m_previousArg);
}

bool UIManager::requestStep(int dir)
{
    ui_screen_index_t index;
    int arg;
    if (!resolveStep(dir, index, arg)) return false;
    return requestScreen(index, arg);
}

ui_screen_index_t UIManager::getRequestedScreen(int* arg) const
{
    portENTER_CRITICAL(const_cast<portMUX_TYPE*>(&m_requestMux));
    int index = m_pendingIndex;
    int pendingArg = m_pendingArg;
    portEXIT_CRITICAL(const_cast<portMUX_TYPE*>(&m_requestMux));

    if (index < 0) {
        index = m_currentIndex;
        pendingArg = m_currentArg;
    } else if (index == UI_SCREEN_LAYOUT && pendingArg < 0) {
        pendingArg = ui_layout_last_shown();
    }
    if (arg) *arg = (index == UI_SCREEN_LAYOUT) ? pendingArg : -1;
    return (ui_screen_index_t)index;
}

void UIManager::applyPendingRequest()
{
    portENTER_CRITICAL(&m_requestMux);
    int index = m_pendingIndex;
    int arg = m_pendingArg;
    m_pendingIndex = -1;
    portEXIT_CRITICAL(&m_requestMux);

    if (index >= 0) {
        setScreen((ui_screen_index_t)index, arg, UI_SCREEN_SOURCE_SCRIPT);
    }

    // Free the layouts of a script that has ended
    ui_layout::collect();

    // The layout on screen was deleted (or its script ended): fall back to the
    // menu rather than showing a page nothing answers to any more.
    if (m_currentIndex == UI_SCREEN_LAYOUT && !ui_layout_exists(m_currentArg)) {
        setScreen(UI_SCREEN_HOME, -1, UI_SCREEN_SOURCE_SYSTEM);
    }
}

void UIManager::scriptCleanup()
{
    m_menuHidden = 0;
    ui_layout_cleanup();
    ui_keys_cleanup();
    ui_seq_cleanup();
    ui_mididev_cleanup();
    ui_timer_cleanup();
    // A VM that died loading /sd must not leave the screen locked
    if (m_loading) setLoading(nullptr, 0, 0);
    m_needsRedraw = true;
}

ui_screen_index_t UIManager::getCurrentScreenIndex() const
{
    return static_cast<ui_screen_index_t>(m_currentIndex);
}

int UIManager::getCurrentArg() const
{
    return m_currentArg;
}

Screen* UIManager::getCurrentScreen()
{
    return m_screens[m_currentIndex];
}

Screen* UIManager::getScreen(ui_screen_index_t index)
{
    if (index < 0 || index >= UI_SCREEN_COUNT) return nullptr;
    return m_screens[index];
}

void UIManager::setBpm(float bpm)
{
    if (bpm < UI_BPM_MIN) bpm = UI_BPM_MIN;
    if (bpm > UI_BPM_MAX) bpm = UI_BPM_MAX;

    if (m_internalBpm != bpm) {
        m_internalBpm = bpm;
        ui_tempo_bpm_changed(bpm);   // The MIDI clock runs at it
        // Push UI event for Ruby hooks
        ui_event_t event;
        event.type = UI_EVENT_BPM_CHANGE;
        event.data.bpm = bpm;
        ui_event_push(&event);
        if (m_bpmChangeCallback) {
            m_bpmChangeCallback(bpm);
        }
        // NOTE: do NOT set m_needsRedraw here. The Main screen's update() polls
        // for BPM changes and updates only the BPM area. Setting m_needsRedraw
        // would force a full-screen redraw (status bar + content + nav bar) on
        // every external MIDI clock tick (~48 Hz in sync mode), causing visible
        // flicker.
    }
}

float UIManager::getBpm() const
{
    return m_syncMode ? m_externalBpm : m_internalBpm;
}

void UIManager::setExternalBpm(float bpm)
{
    m_externalBpm = bpm;
    // NOTE: do NOT set m_needsRedraw here. The Main screen's update() polls
    // ui.getBpm() (which returns externalBpm in sync mode) and ui.getExternalBpm()
    // and refreshes only the affected widgets. Forcing a full-screen redraw on
    // every MIDI clock tick (~48 Hz at 120 BPM) caused severe flicker.
}

float UIManager::getExternalBpm() const
{
    return m_externalBpm;
}

// The input task reads the USB device and the UART only while something is
// routed from them, so their clock would go unmeasured. While the Tempo screen
// is up or Sync is on, ask for every source that is there to be read.
void UIManager::updateClockWatch()
{
    midi_tmask_t want = 0;
    if (m_currentIndex == UI_SCREEN_MAIN || m_syncMode) {
        // Every source the Tempo screen can follow that is there (each tells
        // its own bit; none is reserved)
        midi_tmask_t others[2 + USB_MIDI_HOST_MAX_DEVICES + 1 + BLE_MIDI_HOST_MAX_DEVICES] = {
            UART_MIDI_transport_bit(), USB_MIDI_DEVICE_transport_bit() };
        int n = 2;
        n += usb_host_clock_bits(others + n, USB_MIDI_HOST_MAX_DEVICES);
        n += ble_clock_bits(others + n, 1 + BLE_MIDI_HOST_MAX_DEVICES);
        for (int i = 0; i < n; i++) {
            midi_tmask_t bit = others[i];
            if (bit == 0) continue;
            const midi_transport_t* t = MIDI_transport_get(bit);
            if (t && t->ops && t->ops->is_connected && t->ops->is_connected(t->ctx)) want |= bit;
        }
    }
    if (want == m_clockWatch) return;
    midi_tmask_t added = want & (midi_tmask_t)~m_clockWatch;
    m_clockWatch = want;
    MIDI_route_set_watch(MIDI_WATCH_APP, want);
    for (midi_tmask_t bit = 1; bit; bit <<= 1) {
        if (added & bit) MIDI_route_start_source(bit);
    }
}

void UIManager::setExternalBpmSource(midi_interface_t source, float bpm)
{
    if (source < 0 || source >= MIDI_INTERFACE_COUNT) return;
    m_externalBpmBySource[source] = bpm;

    // Update main external BPM if this is the selected source
    if (source == m_selectedExternalBpmSource) {
        m_externalBpm = bpm;
        // NOTE: do NOT set m_needsRedraw. Same reason as setExternalBpm() above
        // (called ~48 Hz from MIDI clock; full-screen redraw causes flicker).
    }
}

float UIManager::getExternalBpmBySource(midi_interface_t source) const
{
    if (source < 0 || source >= MIDI_INTERFACE_COUNT) return 0.0f;
    return m_externalBpmBySource[source];
}

void UIManager::setExternalBpmSourceSelection(midi_interface_t source)
{
    if (source < 0 || source >= MIDI_INTERFACE_COUNT) return;
    m_selectedExternalBpmSource = source;
    m_externalBpm = m_externalBpmBySource[source];
    if (m_syncMode && m_currentIndex == UI_SCREEN_MAIN) {
        m_needsRedraw = true;
    }
}

midi_interface_t UIManager::getExternalBpmSourceSelection() const
{
    return m_selectedExternalBpmSource;
}

void UIManager::setSyncMode(bool enabled)
{
    if (m_syncMode != enabled) {
        m_syncMode = enabled;

        // When enabling sync mode, auto-select a source with BPM if current source has none
        if (enabled) {
            float currentBpm = m_externalBpmBySource[m_selectedExternalBpmSource];
            if (currentBpm <= 0.0f) {
                // Try to find a source with BPM
                if (m_externalBpmBySource[MIDI_INTERFACE_DIN] > 0.0f) {
                    setExternalBpmSourceSelection(MIDI_INTERFACE_DIN);
                } else if (m_externalBpmBySource[MIDI_INTERFACE_USB] > 0.0f) {
                    setExternalBpmSourceSelection(MIDI_INTERFACE_USB);
                } else if (m_externalBpmBySource[MIDI_INTERFACE_USB_DEVICE] > 0.0f) {
                    setExternalBpmSourceSelection(MIDI_INTERFACE_USB_DEVICE);
                } else if (m_externalBpmBySource[MIDI_INTERFACE_BLE] > 0.0f) {
                    setExternalBpmSourceSelection(MIDI_INTERFACE_BLE);
                }
            }
        }

        if (m_currentIndex == UI_SCREEN_MAIN) {
            m_needsRedraw = true;
        }
    }
}

bool UIManager::getSyncMode() const
{
    return m_syncMode;
}

void UIManager::setBpmChangeCallback(bpm_change_cb_t cb)
{
    m_bpmChangeCallback = cb;
}


void UIManager::setPadEventCallback(pad_event_cb_t cb)
{
    m_padEventCallback = cb;
}

pad_event_cb_t UIManager::getPadEventCallback() const
{
    return m_padEventCallback;
}

void UIManager::requestRedraw()
{
    m_needsRedraw = true;
}

// C API implementation
extern "C" {

esp_err_t ui_init(void)
{
    return UIManager::getInstance().init();
}

void ui_update(void)
{
    UIManager::getInstance().update();
}

void ui_set_bpm(float bpm)
{
    UIManager::getInstance().setBpm(bpm);
}

float ui_get_bpm(void)
{
    return UIManager::getInstance().getBpm();
}

void ui_set_external_bpm(float bpm)
{
    UIManager::getInstance().setExternalBpm(bpm);
}

float ui_get_external_bpm(void)
{
    return UIManager::getInstance().getExternalBpm();
}

void ui_set_external_bpm_source(midi_interface_t source, float bpm)
{
    UIManager::getInstance().setExternalBpmSource(source, bpm);
}

float ui_get_external_bpm_by_source(midi_interface_t source)
{
    return UIManager::getInstance().getExternalBpmBySource(source);
}

void ui_set_external_bpm_source_selection(midi_interface_t source)
{
    UIManager::getInstance().setExternalBpmSourceSelection(source);
}

midi_interface_t ui_get_external_bpm_source_selection(void)
{
    return UIManager::getInstance().getExternalBpmSourceSelection();
}

void ui_set_sync_mode(bool enabled)
{
    UIManager::getInstance().setSyncMode(enabled);
}

bool ui_get_sync_mode(void)
{
    return UIManager::getInstance().getSyncMode();
}

void ui_set_bpm_change_callback(bpm_change_cb_t cb)
{
    UIManager::getInstance().setBpmChangeCallback(cb);
}


void ui_set_screen(ui_screen_index_t index)
{
    UIManager::getInstance().requestScreen(index, -1);
}

bool ui_request_screen(ui_screen_index_t index, int arg)
{
    return UIManager::getInstance().requestScreen(index, arg);
}

bool ui_request_back(void)
{
    return UIManager::getInstance().requestBack();
}

bool ui_request_step(int dir)
{
    return UIManager::getInstance().requestStep(dir);
}

int ui_get_requested_screen(int* arg)
{
    return (int)UIManager::getInstance().getRequestedScreen(arg);
}

void ui_menu_set_hidden(uint32_t hidden)
{
    UIManager::getInstance().setMenuHidden(hidden);
}

uint32_t ui_menu_get_hidden(void)
{
    return UIManager::getInstance().getMenuHidden();
}

void ui_script_cleanup(void)
{
    UIManager::getInstance().scriptCleanup();
}

void ui_set_loading(const char* label, int done, int total)
{
    UIManager::getInstance().setLoading(label, done, total);
}

ui_screen_index_t ui_get_current_screen(void)
{
    return UIManager::getInstance().getCurrentScreenIndex();
}

void ui_set_pad_event_callback(pad_event_cb_t cb)
{
    UIManager::getInstance().setPadEventCallback(cb);
}

void ui_request_redraw(void)
{
    UIManager::getInstance().requestRedraw();
}

} // extern "C"
