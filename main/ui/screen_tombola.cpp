#include "sdkconfig.h"
#include "screen_tombola.h"
#include "ui_strip.h"
#include <M5Unified.h>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

extern "C" {
#include "midi.h"
#include "midi_route.h"
#include "usb_midi_host.h"   // USB_MIDI_HOST_dev_bit: the default outputs
#include "uart_midi.h"       // UART_MIDI_transport_bit
}

// Global instance
static ScreenTombola s_screenTombola;

ScreenTombola& getScreenTombola()
{
    return s_screenTombola;
}

// ---------------------------------------------------------------------------
// Tuning constants
// ---------------------------------------------------------------------------

// Acceleration applied at gravity == 1.0, in circumradii per second squared.
// A ball dropped from the top of the polygon then crosses it in about 1s.
static constexpr float GRAVITY_UNIT = 4.0f;

// Speed clamp (circumradii/s). Balls cannot escape the polygon regardless --
// collision is a half-space test, so an overshooting ball is simply pushed
// back next step -- but a clamp keeps the motion readable and the notes sane.
static constexpr float MAX_SPEED = 8.0f;

// Impact speed (circumradii/s) mapped to the bottom / top of velocity_range.
//
// Contacts below IMPACT_MIN make no note at all. Wall contacts are dominated
// by grazes: simulating the default patch shows half of them below 0.15 and
// 91% below 0.5, because a ball settling into a corner touches the wall over
// and over with an ever smaller normal speed. Those are not hits, and letting
// them through at velocity_range's floor is what made a resting ball sound
// exactly as loud as a real bounce. IMPACT_HARD is where the mapping
// saturates; 99.9% of impacts land under 3.0.
static constexpr float IMPACT_MIN  = 0.15f;
static constexpr float IMPACT_HARD = 3.0f;

// A stalled UI task must not make the simulation explode on the next step.
static constexpr float MAX_DT = 0.05f;

static constexpr int64_t FLASH_US = 90000;  // Hit highlight duration

// Ceiling on how fast a finger may spin the polygon (rad/s). A flick can still
// fling the balls -- the wall drives them through spin_transfer, which is the
// point -- but not at a speed the collision response cannot resolve.
static constexpr float MAX_DRAG_OMEGA = 12.0f;


// Frame pacing. Pushing the play area is the dominant cost of this screen
// (620x620x16bpp is 768KB a frame on Tab5, and CoreS3 pushes its 65KB over
// SPI), and it buys little above 30fps for balls this size. Physics keeps its
// own 10ms step either way, so the note timing does not change with this.
#if defined(UI_LAYOUT_LARGE)
static constexpr int64_t DRAW_INTERVAL_US = 33000;  // ~30fps
#else
static constexpr int64_t DRAW_INTERVAL_US = 50000;  // ~20fps
#endif

// The play area (m_boxX/Y/Size) is the largest square that fits the area
// given to setArea(), centred: on its own screen the content area, so
// Tab5 620x620 / CoreS3 180x180. The repainted rectangle and the polygon are
// sized from it.

// Floor on the finger's distance from the centre when converting a drag into
// rotation, as a fraction of the radius. The conversion divides by that
// distance squared, so without a floor a finger a few pixels off centre would
// swing the polygon through hundreds of degrees: at 5px out, a 20px move is
// 229 degrees. Inside the floor the rotation tapers to nothing at the exact
// centre instead, which is the only stable thing it can do there.
static constexpr float DRAG_MIN_RADIUS = 0.2f;


// ---------------------------------------------------------------------------
// Model
// ---------------------------------------------------------------------------

namespace {

struct Ball {
    bool active;
    float x, y;          // Position, circumradius == 1.0, origin at centre
    float vx, vy;        // Velocity, circumradii/s
    int note;            // -1 => take the note from scale[side]
    int channel;         // -1 => use the sequencer's default channel
    uint16_t color;
    float velScale;
    int64_t lastHitUs;
    int16_t midiKey;     // Spawned by a note sent to the Tombola: channel * 128 + note, else -1
};

struct Hit {
    uint8_t ball;
    uint8_t side;
    uint8_t note;
    uint8_t velocity;
    uint8_t channel;
};

struct Model {
    // Geometry
    int sides;
    float rotationRpm;   // Signed: negative spins the other way
    float radiusRatio;   // Fraction of the usable content area

    // Physics
    float gravity;
    int gravityMode;
    float bounce;
    float friction;
    float spinTransfer;
    float ballSize;

    // Sound
    uint8_t scale[UI_TOMBOLA_MAX_SCALE];
    int scaleLen;
    int channel;
    int durationMs;
    int velMin, velMax;
    int retriggerMs;
    int maxVoices;
    int transport;
    bool transportSet;   // device: given; else the legacy USB + UART, unless routed
    bool sound;          // Let the C side sound hits directly
    bool notify;         // Also queue hits for Ruby (set by Tombola#on_hit)
    bool touchAdd;       // Tapping inside the polygon spawns a ball

    // Runtime
    bool running;
    float angle;         // Current rotation, radians
    int64_t lastStepUs;
    Ball balls[UI_TOMBOLA_MAX_BALLS];
    int flashSide;
    int64_t flashUntilUs;

    // Touch drag. While a finger is down it drives the rotation outright and
    // the rotation parameter is ignored; dragRadians is what the finger has
    // asked for since the last step, consumed by advanceAngle().
    bool dragActive;
    float dragRadians;
};

Model g_model;

// Both the PicoRuby task (setters) and the UI task (stepping, drawing) touch
// the model, and a step is far too long to sit in a spinlock, so use a real
// mutex. Statically allocated: it must exist before app_main runs.
StaticSemaphore_t g_mutexBuf;
SemaphoreHandle_t g_mutex = nullptr;

inline void modelLock()
{
    if (g_mutex) xSemaphoreTake(g_mutex, portMAX_DELAY);
}

inline void modelUnlock()
{
    if (g_mutex) xSemaphoreGive(g_mutex);
}

float randUnit()  // [-1, 1)
{
    return (float)((int32_t)(esp_random() & 0xFFFF) - 32768) / 32768.0f;
}

int clampInt(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

float clampFloat(float v, float lo, float hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// Default General MIDI drum voices: audible on the SAM2695 without any setup.
const uint8_t DEFAULT_SCALE[6] = { 36, 38, 42, 45, 46, 49 };

void modelDefaults()
{
    Model& m = g_model;
    memset(&m, 0, sizeof(m));

    m.sides = 6;
    m.rotationRpm = 12.0f;
    m.radiusRatio = 0.85f;

    m.gravity = 0.5f;
    m.gravityMode = TOMBOLA_GRAVITY_DOWN;
    m.bounce = 0.8f;
    m.friction = 0.99f;
    m.spinTransfer = 0.3f;
    m.ballSize = 0.05f;

    memcpy(m.scale, DEFAULT_SCALE, sizeof(DEFAULT_SCALE));
    m.scaleLen = (int)sizeof(DEFAULT_SCALE);
    m.channel = 9;
    m.durationMs = 120;
    m.velMin = 16;   // The softest audible bounce, not a floor under every graze
    m.velMax = 127;
    m.retriggerMs = 30;
    m.maxVoices = 8;
    m.transport = 0;   // device: not given (transportSet false)
    m.sound = true;
    m.notify = false;
    m.touchAdd = true;

    m.running = false;
    m.angle = 0.0f;
    m.lastStepUs = 0;
    m.dragActive = false;
    m.dragRadians = 0.0f;
    m.flashSide = -1;
    m.flashUntilUs = 0;
}

// Caller holds the lock.
int spawnBall(float nx, float ny, int note, int channel, uint16_t color, float velScale)
{
    Model& m = g_model;
    for (int i = 0; i < UI_TOMBOLA_MAX_BALLS; i++) {
        if (m.balls[i].active) continue;
        Ball& b = m.balls[i];
        b.active = true;
        b.x = nx;
        b.y = ny;
        b.vx = randUnit() * 0.6f;
        b.vy = randUnit() * 0.3f;
        b.note = note;
        b.channel = channel;
        b.color = color;
        b.velScale = velScale;
        b.lastHitUs = 0;
        b.midiKey = -1;
        return i;
    }
    return -1;
}

// ---------------------------------------------------------------------------
// Transport (picoruby-midi)
// ---------------------------------------------------------------------------
//
// The Tombola is a route source and destination like UI::Keys (docs/TOMBOLA.md).
// Its hits go to device: through the note scheduler as before, and to the
// routes from its bit through MIDI_route_dispatch, so filters and listeners
// see them; the routes' note offs are timed here, ticked from ui_tombola_tick.
// Notes sent to it become balls playing those notes.

midi_tmask_t s_bit = 0;

struct PendingOff {
    int64_t atUs;            // 0: free
    midi_tmask_t route;
    uint8_t status;          // 0x80 | channel
    uint8_t note;
};

// More than enough: 16 balls, each retriggering no faster than retrigger_ms
constexpr int MAX_PENDING_OFFS = 32;
PendingOff* s_offs = nullptr;   // [MAX_PENDING_OFFS], made by ui_tombola_init
portMUX_TYPE s_offMux = portMUX_INITIALIZER_UNLOCKED;

int tombolaTxSend(void* ctx, uint8_t cable, uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3)
{
    (void)ctx; (void)cable;
    ui_tombola_receive(cin, b1, b2, b3);
    return 0;
}

bool tombolaTxConnected(void* ctx)
{
    (void)ctx;
    return true;
}

const midi_transport_ops_t s_transportOps = {
    .send_packet     = tombolaTxSend,
    .read_bytes      = nullptr,     // Its hits are pushed, not read
    .bytes_available = nullptr,
    .is_connected    = tombolaTxConnected,
    .transport_id    = MIDI_TRANSPORT_ID_NONE,   // Not a wire transport
    .start_input     = nullptr,  // Nothing to start: it is never read
};

const midi_transport_t s_transport = {
    .ops = &s_transportOps,
    .ctx = nullptr,
};

void dispatchOff(const PendingOff& o)
{
    MIDI_route_dispatch(s_bit, o.route, 0x8, o.status, o.note, 0);
}

// A route note off due at atUs. With every slot taken, the one due first goes
// out now to make room.
void scheduleOff(int64_t atUs, midi_tmask_t route, uint8_t status, uint8_t note)
{
    if (!s_offs) return;
    PendingOff evicted = {};
    portENTER_CRITICAL(&s_offMux);
    int slot = -1, first = 0;
    for (int i = 0; i < MAX_PENDING_OFFS; i++) {
        if (s_offs[i].atUs == 0) { slot = i; break; }
        if (s_offs[i].atUs < s_offs[first].atUs) first = i;
    }
    if (slot < 0) {
        evicted = s_offs[first];
        slot = first;
    }
    s_offs[slot] = { atUs, route, status, note };
    portEXIT_CRITICAL(&s_offMux);
    if (evicted.atUs) dispatchOff(evicted);
}

// Send the note offs due by nowUs (all of them for nowUs < 0)
void serviceOffs(int64_t nowUs)
{
    if (!s_offs) return;
    PendingOff due[MAX_PENDING_OFFS];
    int n = 0;
    portENTER_CRITICAL(&s_offMux);
    for (int i = 0; i < MAX_PENDING_OFFS; i++) {
        if (s_offs[i].atUs == 0 || (nowUs >= 0 && s_offs[i].atUs > nowUs)) continue;
        due[n++] = s_offs[i];
        s_offs[i].atUs = 0;
    }
    portEXIT_CRITICAL(&s_offMux);
    for (int i = 0; i < n; i++) dispatchOff(due[i]);
}

// One hit to device: and the routes. transport / transportSet as the model had them.
void sendHit(const Hit& h, int transport, bool transportSet, int durationMs, bool sound, int64_t nowUs)
{
    uint8_t status = 0x90 | (h.channel & 0x0F);
    midi_tmask_t route = 0;
    if (s_bit) route = MIDI_route_targets(s_bit, 0x9, status) & (midi_tmask_t)~s_bit;   // Never back into itself
    if (sound) {
        // Without device: the first USB host device and the UART, as always,
        // unless the Tombola is routed. Their bits are theirs to tell (none
        // is reserved).
        midi_tmask_t legacy = (midi_tmask_t)(USB_MIDI_HOST_dev_bit(0) | UART_MIDI_transport_bit());
        midi_tmask_t mask = transportSet ? (midi_tmask_t)transport : (route ? 0 : legacy);
        mask &= (midi_tmask_t)~route & (midi_tmask_t)~s_bit;
        if (mask) MIDI_Note_trigger(mask, h.channel, h.note, h.velocity, (uint32_t)durationMs);
    } else {
        route = 0;   // Ruby makes the noise (on_hit); listeners still hear the hit
    }
    if (!s_bit) return;
    MIDI_route_dispatch(s_bit, route, 0x9, status, h.note, h.velocity);
    if (route || (MIDI_route_filtered(s_bit) & MIDI_ROUTE_DST_RUBY)) {
        scheduleOff(nowUs + (int64_t)durationMs * 1000, route, (uint8_t)(0x80 | (h.channel & 0x0F)), h.note);
    }
}

// Advances m.angle for this step and returns the angular velocity it moved at,
// which the wall response needs. Caller holds the lock.
//
// A finger on the screen takes over completely: the polygon turns by exactly
// what the drag asked for, so holding still holds the polygon still, and the
// rotation parameter does not creep underneath. Releasing simply stops
// overriding, and the parameter takes over again from wherever it was left.
float advanceAngle(Model& m, float dt)
{
    float omega;
    if (m.dragActive) {
        omega = (dt > 0.0f) ? (m.dragRadians / dt) : 0.0f;
        omega = clampFloat(omega, -MAX_DRAG_OMEGA, MAX_DRAG_OMEGA);
        m.dragRadians = 0.0f;
    } else {
        omega = m.rotationRpm * 2.0f * (float)M_PI / 60.0f;
    }

    m.angle += omega * dt;
    if (m.angle > 2.0f * (float)M_PI)  m.angle -= 2.0f * (float)M_PI;
    if (m.angle < -2.0f * (float)M_PI) m.angle += 2.0f * (float)M_PI;
    return omega;
}

// One physics step. Caller holds the lock; hits are returned rather than
// sounded here so the MIDI writes happen outside the critical section.
void stepModel(float dt, int64_t nowUs, Hit* hits, int* hitCount)
{
    Model& m = g_model;
    *hitCount = 0;

    const int sides = clampInt(m.sides, UI_TOMBOLA_MIN_SIDES, UI_TOMBOLA_MAX_SIDES);
    const float omega = advanceAngle(m, dt);   // rad/s

    const float step = 2.0f * (float)M_PI / (float)sides;
    const float apothem = cosf((float)M_PI / (float)sides);
    const float ballR = clampFloat(m.ballSize, 0.005f, 0.4f);
    const float wallLimit = apothem - ballR;
    const float wallLimitSq = wallLimit * wallLimit;

    // Outward normals, once per step rather than once per ball per side: the
    // inner loop was by far the biggest consumer of cosf/sinf in the build.
    float normX[UI_TOMBOLA_MAX_SIDES];
    float normY[UI_TOMBOLA_MAX_SIDES];
    for (int s = 0; s < sides; s++) {
        float phi = m.angle + ((float)s + 0.5f) * step;
        normX[s] = cosf(phi);
        normY[s] = sinf(phi);
    }

    for (int i = 0; i < UI_TOMBOLA_MAX_BALLS; i++) {
        Ball& b = m.balls[i];
        if (!b.active) continue;

        // Gravity
        switch (m.gravityMode) {
            case TOMBOLA_GRAVITY_CENTER: {
                float len = sqrtf(b.x * b.x + b.y * b.y);
                if (len > 1e-4f) {
                    float a = GRAVITY_UNIT * m.gravity * dt / len;
                    b.vx -= b.x * a;
                    b.vy -= b.y * a;
                }
                break;
            }
            case TOMBOLA_GRAVITY_NONE:
                break;
            case TOMBOLA_GRAVITY_DOWN:
            default:
                b.vy += GRAVITY_UNIT * m.gravity * dt;
                break;
        }

        float speed = sqrtf(b.vx * b.vx + b.vy * b.vy);
        if (speed > MAX_SPEED) {
            float s = MAX_SPEED / speed;
            b.vx *= s;
            b.vy *= s;
        }

        b.x += b.vx * dt;
        b.y += b.vy * dt;
    }

    const float bounce = clampFloat(m.bounce, 0.0f, 1.2f);

    // Ball-to-ball collisions. Without these, balls that end up in the same
    // corner simply overlap and stop influencing each other, and the pattern
    // goes dead. Equal masses, same restitution as the walls, and no notes --
    // only the polygon is the instrument.
    const float contact = 2.0f * ballR;
    const float contactSq = contact * contact;
    for (int i = 0; i < UI_TOMBOLA_MAX_BALLS; i++) {
        Ball& a = m.balls[i];
        if (!a.active) continue;

        for (int j = i + 1; j < UI_TOMBOLA_MAX_BALLS; j++) {
            Ball& b2 = m.balls[j];
            if (!b2.active) continue;

            float dx = b2.x - a.x;
            float dy = b2.y - a.y;
            float d2 = dx * dx + dy * dy;
            if (d2 >= contactSq) continue;

            float nx, ny, dist;
            if (d2 > 1e-12f) {
                dist = sqrtf(d2);
                nx = dx / dist;
                ny = dy / dist;
            } else {
                // Exactly coincident (two balls spawned on the same spot):
                // pick an axis rather than dividing by zero.
                dist = 0.0f;
                nx = 1.0f;
                ny = 0.0f;
            }

            // Separate them first, half each, so the next step does not see
            // the same overlap again.
            float overlap = (contact - dist) * 0.5f;
            a.x -= nx * overlap;
            a.y -= ny * overlap;
            b2.x += nx * overlap;
            b2.y += ny * overlap;

            float rvx = b2.vx - a.vx;
            float rvy = b2.vy - a.vy;
            float vn = rvx * nx + rvy * ny;
            if (vn >= 0.0f) continue;   // Already separating

            // Equal masses: each takes half of the impulse.
            float impulse = -(1.0f + bounce) * vn * 0.5f;
            a.vx -= impulse * nx;
            a.vy -= impulse * ny;
            b2.vx += impulse * nx;
            b2.vy += impulse * ny;
        }
    }

    for (int i = 0; i < UI_TOMBOLA_MAX_BALLS; i++) {
        Ball& b = m.balls[i];
        if (!b.active) continue;

        // A ball closer to the centre than the wall cannot be touching any of
        // them, because p.n <= |p| for a unit normal. Most balls are in flight
        // most frames, so this skips the side scan nearly every time.
        float distSq = b.x * b.x + b.y * b.y;
        if (distSq < wallLimitSq) continue;

        // Find the most deeply violated side. The polygon is convex, so a
        // single half-space test per side is enough.
        int worstSide = -1;
        float worstDepth = 0.0f;
        float worstNx = 0.0f, worstNy = 0.0f;
        for (int s = 0; s < sides; s++) {
            float d = b.x * normX[s] + b.y * normY[s];
            float depth = d - wallLimit;
            if (depth > worstDepth) {
                worstDepth = depth;
                worstSide = s;
                worstNx = normX[s];
                worstNy = normY[s];
            }
        }
        if (worstSide < 0) continue;

        // Push back inside
        b.x -= worstNx * worstDepth;
        b.y -= worstNy * worstDepth;

        // Velocity of the wall at the contact point (rigid rotation about the
        // centre), so a spinning polygon can actually drive the balls.
        float wallVx = -omega * b.y;
        float wallVy =  omega * b.x;

        float relVx = b.vx - wallVx;
        float relVy = b.vy - wallVy;
        float vn = relVx * worstNx + relVy * worstNy;
        if (vn <= 0.0f) {
            // Already travelling inward: repositioning is enough, and skipping
            // it here is what stops a resting ball from machine-gunning notes.
            continue;
        }

        float relNx = vn * worstNx;
        float relNy = vn * worstNy;
        float relTx = relVx - relNx;
        float relTy = relVy - relNy;

        float friction = clampFloat(m.friction, 0.0f, 1.0f);
        float spin = clampFloat(m.spinTransfer, 0.0f, 1.0f);

        // Resolve in the wall's frame, then return to the world frame by adding
        // the wall velocity back whole. spin_transfer drags the tangential
        // component toward the wall's own speed instead of adding a share of it
        // on top: adding it meant a ball moving against the rotation was kicked
        // further every bounce, so the balls kept gaining speed even at
        // bounce < 1.0. Blending keeps |v_t| between the ball's and the wall's,
        // which cannot run away.
        float tangential = friction * (1.0f - spin);
        b.vx = -bounce * relNx + tangential * relTx + wallVx;
        b.vy = -bounce * relNy + tangential * relTy + wallVy;

        m.flashSide = worstSide;
        m.flashUntilUs = nowUs + FLASH_US;

        // Note emission. A contact too soft to be a hit is still resolved
        // above -- it just does not play.
        if (vn < IMPACT_MIN) continue;

        if (m.retriggerMs > 0 &&
            b.lastHitUs != 0 &&
            (nowUs - b.lastHitUs) < (int64_t)m.retriggerMs * 1000) {
            continue;
        }
        if (*hitCount >= m.maxVoices || *hitCount >= UI_TOMBOLA_MAX_BALLS) {
            continue;
        }
        b.lastHitUs = nowUs;

        int note;
        if (b.note >= 0) {
            note = b.note;
        } else if (m.scaleLen > 0) {
            note = m.scale[worstSide % m.scaleLen];
        } else {
            continue;
        }

        float t = (vn - IMPACT_MIN) / (IMPACT_HARD - IMPACT_MIN);
        t = clampFloat(t, 0.0f, 1.0f);
        int vel = m.velMin + (int)(t * (float)(m.velMax - m.velMin));
        vel = clampInt((int)((float)vel * b.velScale), 1, 127);

        Hit& h = hits[*hitCount];
        h.ball = (uint8_t)i;
        h.side = (uint8_t)worstSide;
        h.note = (uint8_t)clampInt(note, 0, 127);
        h.velocity = (uint8_t)vel;
        h.channel = (uint8_t)clampInt(b.channel >= 0 ? b.channel : m.channel, 0, 15);
        (*hitCount)++;
    }
}

}  // namespace

// ---------------------------------------------------------------------------
// C API (declared in ui_common.h)
// ---------------------------------------------------------------------------

extern "C" void ui_tombola_reset(void)
{
    modelLock();
    modelDefaults();
    modelUnlock();
    serviceOffs(-1);   // The routes' notes still sounding end now
}

extern "C" void ui_tombola_start(void)
{
    modelLock();
    // Restart the clock so a long pause does not arrive as one huge step.
    g_model.lastStepUs = esp_timer_get_time();
    if (ui_tombola_ball_count() == 0) {
        // Nothing to hear otherwise; three balls is the classic starting point.
        for (int i = 0; i < 3; i++) {
            float a = (float)i * 2.0f * (float)M_PI / 3.0f;
            spawnBall(cosf(a) * 0.4f, sinf(a) * 0.4f, -1, -1, UI_COLOR_WHITE, 1.0f);
        }
    }
    g_model.running = true;
    modelUnlock();
}

extern "C" void ui_tombola_stop(void)
{
    modelLock();
    g_model.running = false;
    modelUnlock();
}

extern "C" bool ui_tombola_running(void)
{
    return g_model.running;
}

extern "C" void ui_tombola_tick(void)
{
    int64_t now = esp_timer_get_time();
    // Stopped or not, the notes already sent along routes end on time
    serviceOffs(now);

    // A drag turns the polygon even while the sequencer is stopped, so the
    // finger is never ignored.
    if (!g_model.running && !g_model.dragActive) return;

    if (g_model.lastStepUs == 0) {
        g_model.lastStepUs = now;
        return;
    }
    float dt = (float)(now - g_model.lastStepUs) / 1000000.0f;
    g_model.lastStepUs = now;
    if (dt <= 0.0f) return;
    if (dt > MAX_DT) dt = MAX_DT;

    Hit hits[UI_TOMBOLA_MAX_BALLS];
    int hitCount = 0;
    bool sound, notify, transportSet;
    int transport, duration;

    modelLock();
    if (g_model.running) {
        stepModel(dt, now, hits, &hitCount);
    } else {
        // Stopped: turn the polygon with the finger, leave the balls alone.
        advanceAngle(g_model, dt);
    }
    sound = g_model.sound;
    notify = g_model.notify;
    transport = g_model.transport;
    transportSet = g_model.transportSet;
    duration = g_model.durationMs;
    modelUnlock();

    for (int i = 0; i < hitCount; i++) {
        sendHit(hits[i], transport, transportSet, duration, sound, now);
        if (notify) {
            ui_event_t event;
            event.type = UI_EVENT_TOMBOLA_HIT;
            event.data.tombola.ball = hits[i].ball;
            event.data.tombola.side = hits[i].side;
            event.data.tombola.note = hits[i].note;
            event.data.tombola.velocity = hits[i].velocity;
            ui_event_push(&event);
        }
    }
}

extern "C" bool ui_tombola_set_f(const char* name, float value)
{
    if (!name) return false;
    Model& m = g_model;
    bool ok = true;

    modelLock();
    if      (strcmp(name, "rotation") == 0)      m.rotationRpm = clampFloat(value, -600.0f, 600.0f);
    else if (strcmp(name, "radius") == 0)        m.radiusRatio = clampFloat(value, 0.2f, 1.0f);
    else if (strcmp(name, "gravity") == 0)       m.gravity = clampFloat(value, 0.0f, 4.0f);
    else if (strcmp(name, "bounce") == 0)        m.bounce = clampFloat(value, 0.0f, 1.2f);
    else if (strcmp(name, "friction") == 0)      m.friction = clampFloat(value, 0.0f, 1.0f);
    else if (strcmp(name, "spin_transfer") == 0) m.spinTransfer = clampFloat(value, 0.0f, 1.0f);
    else if (strcmp(name, "ball_size") == 0)     m.ballSize = clampFloat(value, 0.005f, 0.4f);
    else ok = false;
    modelUnlock();

    return ok;
}

extern "C" bool ui_tombola_set_i(const char* name, int value)
{
    if (!name) return false;
    Model& m = g_model;
    bool ok = true;

    modelLock();
    if      (strcmp(name, "sides") == 0)        m.sides = clampInt(value, UI_TOMBOLA_MIN_SIDES, UI_TOMBOLA_MAX_SIDES);
    else if (strcmp(name, "gravity_mode") == 0) m.gravityMode = clampInt(value, 0, 2);
    else if (strcmp(name, "channel") == 0)      m.channel = clampInt(value, 0, 15);
    else if (strcmp(name, "duration") == 0)     m.durationMs = clampInt(value, 1, 10000);
    else if (strcmp(name, "velocity_min") == 0) m.velMin = clampInt(value, 1, 127);
    else if (strcmp(name, "velocity_max") == 0) m.velMax = clampInt(value, 1, 127);
    else if (strcmp(name, "retrigger_ms") == 0) m.retriggerMs = clampInt(value, 0, 5000);
    else if (strcmp(name, "max_voices") == 0)   m.maxVoices = clampInt(value, 1, UI_TOMBOLA_MAX_BALLS);
    else if (strcmp(name, "transport") == 0) {
        // < 0: device: taken away, back to the default
        m.transportSet = value >= 0;
        m.transport = value >= 0 ? value : 0;
    }
    else if (strcmp(name, "sound") == 0)        m.sound = (value != 0);
    else if (strcmp(name, "touch_add") == 0)    m.touchAdd = (value != 0);
    else if (strcmp(name, "notify") == 0)       m.notify = (value != 0);
    else ok = false;
    modelUnlock();

    return ok;
}

extern "C" float ui_tombola_get_f(const char* name)
{
    if (!name) return 0.0f;
    const Model& m = g_model;

    if (strcmp(name, "rotation") == 0)      return m.rotationRpm;
    if (strcmp(name, "radius") == 0)        return m.radiusRatio;
    if (strcmp(name, "gravity") == 0)       return m.gravity;
    if (strcmp(name, "bounce") == 0)        return m.bounce;
    if (strcmp(name, "friction") == 0)      return m.friction;
    if (strcmp(name, "spin_transfer") == 0) return m.spinTransfer;
    if (strcmp(name, "ball_size") == 0)     return m.ballSize;
    return 0.0f;
}

extern "C" int ui_tombola_get_i(const char* name)
{
    if (!name) return 0;
    const Model& m = g_model;

    if (strcmp(name, "sides") == 0)        return m.sides;
    if (strcmp(name, "gravity_mode") == 0) return m.gravityMode;
    if (strcmp(name, "channel") == 0)      return m.channel;
    if (strcmp(name, "duration") == 0)     return m.durationMs;
    if (strcmp(name, "velocity_min") == 0) return m.velMin;
    if (strcmp(name, "velocity_max") == 0) return m.velMax;
    if (strcmp(name, "retrigger_ms") == 0) return m.retriggerMs;
    if (strcmp(name, "max_voices") == 0)   return m.maxVoices;
    if (strcmp(name, "transport") == 0)    return m.transport;
    if (strcmp(name, "sound") == 0)        return m.sound ? 1 : 0;
    if (strcmp(name, "touch_add") == 0)    return m.touchAdd ? 1 : 0;
    if (strcmp(name, "notify") == 0)       return m.notify ? 1 : 0;
    if (strcmp(name, "transport_bit") == 0) return s_bit;
    return 0;
}

extern "C" void ui_tombola_set_scale(const uint8_t* notes, int len)
{
    if (!notes || len <= 0) return;
    if (len > UI_TOMBOLA_MAX_SCALE) len = UI_TOMBOLA_MAX_SCALE;

    modelLock();
    memcpy(g_model.scale, notes, (size_t)len);
    g_model.scaleLen = len;
    modelUnlock();
}

extern "C" int ui_tombola_add_ball(int note, int channel, uint16_t color, float velocity_scale)
{
    // Spawn on a ring inside the polygon so a ball never appears embedded in a
    // wall, at a random angle so repeated calls do not stack them up.
    float a = randUnit() * (float)M_PI;
    modelLock();
    int index = spawnBall(cosf(a) * 0.4f, sinf(a) * 0.4f, note, channel, color,
                          clampFloat(velocity_scale, 0.0f, 2.0f));
    modelUnlock();
    return index;
}

extern "C" bool ui_tombola_remove_ball(int index)
{
    if (index < 0 || index >= UI_TOMBOLA_MAX_BALLS) return false;

    modelLock();
    bool was = g_model.balls[index].active;
    g_model.balls[index].active = false;
    modelUnlock();
    return was;
}

extern "C" void ui_tombola_clear_balls(void)
{
    modelLock();
    for (int i = 0; i < UI_TOMBOLA_MAX_BALLS; i++) {
        g_model.balls[i].active = false;
    }
    modelUnlock();
}

// --- Transport --------------------------------------------------------------

extern "C" void ui_tombola_init(void)
{
    if (s_bit) return;
    s_offs = (PendingOff*)calloc(MAX_PENDING_OFFS, sizeof(PendingOff));
    s_bit = MIDI_transport_register(&s_transport);
    if (s_bit == 0) {
        ESP_LOGW("TOMBOLA", "MIDI transport registry full: the Tombola is no transport");
        return;
    }
    MIDI_route_set_source(s_bit, true);
    // A device on the MIDI Devices screen (both IN and OUT)
    ui_mididev_register("tombola", "Tombola", s_bit, UI_COLOR_PURPLE, true);
}

// Caller holds the lock
static void removeMidiBalls(int channel)   // channel < 0: every channel
{
    for (int i = 0; i < UI_TOMBOLA_MAX_BALLS; i++) {
        Ball& b = g_model.balls[i];
        if (!b.active || b.midiKey < 0) continue;
        if (channel < 0 || b.midiKey / 128 == channel) b.active = false;
    }
}

extern "C" void ui_tombola_receive(uint8_t cin, uint8_t b1, uint8_t b2, uint8_t b3)
{
    int channel = b1 & 0x0F;
    switch (cin & 0x0F) {
    case 0x9:
        if ((b1 & 0xF0) != 0x90 || b2 > 127) return;
        if (b3 > 0) {
            // A ball playing that note on the Tombola's channel, as hard as it was struck
            int16_t key = (int16_t)(channel * 128 + b2);
            float a = randUnit() * (float)M_PI;
            float velScale = clampFloat((float)b3 / 100.0f, 0.1f, 1.27f);
            modelLock();
            bool there = false;
            for (int i = 0; i < UI_TOMBOLA_MAX_BALLS; i++) {
                if (g_model.balls[i].active && g_model.balls[i].midiKey == key) there = true;
            }
            int index = there ? -1 : spawnBall(cosf(a) * 0.4f, sinf(a) * 0.4f, b2, -1,
                                               UI_COLOR_CYAN, velScale);
            if (index >= 0) g_model.balls[index].midiKey = key;
            modelUnlock();
            return;
        }
        [[fallthrough]];   // Velocity 0 is a note off
    case 0x8: {
        if ((b1 & 0xE0) != 0x80 || b2 > 127) return;
        int16_t key = (int16_t)(channel * 128 + b2);
        modelLock();
        for (int i = 0; i < UI_TOMBOLA_MAX_BALLS; i++) {
            Ball& b = g_model.balls[i];
            if (b.active && b.midiKey == key) b.active = false;
        }
        modelUnlock();
        return;
    }
    case 0xB:
        // All Sound Off / All Notes Off: that channel's balls go
        if ((b1 & 0xF0) != 0xB0 || (b2 != 120 && b2 != 123)) return;
        modelLock();
        removeMidiBalls(channel);
        modelUnlock();
        return;
    case 0xF:
        // Start / Continue / Stop run the simulation; System Reset drops the
        // balls notes made. The clock (F8) itself does nothing here.
        if (b1 == 0xFA || b1 == 0xFB) {
            if (!ui_tombola_running()) ui_tombola_start();
        } else if (b1 == 0xFC) {
            ui_tombola_stop();
        } else if (b1 == 0xFF) {
            modelLock();
            removeMidiBalls(-1);
            modelUnlock();
        }
        return;
    default:
        return;
    }
}

// Drag control, used by the screen below. Not part of the ui_tombola_* C API:
// this is a gesture on the Tombola screen, not something a script drives.
namespace {

void dragBegin(int64_t nowUs)
{
    modelLock();
    g_model.dragActive = true;
    g_model.dragRadians = 0.0f;
    // Start the clock here, so the first step of the drag measures the finger's
    // movement over a real frame instead of however long the screen sat idle.
    g_model.lastStepUs = nowUs;
    modelUnlock();
}

void dragRotate(float radians)
{
    modelLock();
    if (g_model.dragActive) g_model.dragRadians += radians;
    modelUnlock();
}

void dragEnd()
{
    modelLock();
    g_model.dragActive = false;
    g_model.dragRadians = 0.0f;
    modelUnlock();
}

}  // namespace

extern "C" int ui_tombola_ball_count(void)
{
    int count = 0;
    for (int i = 0; i < UI_TOMBOLA_MAX_BALLS; i++) {
        if (g_model.balls[i].active) count++;
    }
    return count;
}

// ---------------------------------------------------------------------------
// Screen
// ---------------------------------------------------------------------------

ScreenTombola::ScreenTombola()
    : m_isActive(false)
    , m_drawnSides(0)
    , m_drawnAngle(0.0f)
    , m_drawnRadius(0.0f)
    , m_hasDrawnFrame(false)
    , m_lastDrawUs(0)
    , m_dragTouch(-1)
    , m_dragLastX(0)
    , m_dragLastY(0)
    , m_dragStartX(0)
    , m_dragStartY(0)
    , m_dragMoved(0)
{
    memset(&m_lastKey, 0, sizeof(m_lastKey));
    // Runs during static init, before app_main: the model must be usable by
    // the time PicoRuby (or any other task) can reach the ui_tombola_* API.
    g_mutex = xSemaphoreCreateMutexStatic(&g_mutexBuf);
    modelDefaults();
    memset(m_drawnBalls, 0, sizeof(m_drawnBalls));
    resetArea();
}

void ScreenTombola::setArea(int x, int y, int w, int h)
{
    m_boxSize = (w < h) ? w : h;
    m_boxX = x + (w - m_boxSize) / 2;
    m_boxY = y + (h - m_boxSize) / 2;
    // How far a finger may wander and still count as a tap rather than a
    // drag. Scaled to the play area so it means the same thing at any size.
    m_tapSlop = (m_boxSize / 40 > 6) ? m_boxSize / 40 : 6;
    // The parameter readout: 2 on the big panels' full screen, 1 otherwise
    m_hudTextSize = (m_boxSize >= 400) ? 2 : 1;
    m_hasDrawnFrame = false;
}

void ScreenTombola::resetArea()
{
    setArea(0, UI_CONTENT_Y, UI_SCREEN_WIDTH, UI_CONTENT_HEIGHT);
}

const char* ScreenTombola::getTitle()
{
    return "Tombola";
}

const char* ScreenTombola::getNavCenterLabel()
{
    return ui_tombola_running() ? "Stop" : "Start";
}

void ScreenTombola::getTileStatus(char* buf, int len)
{
    snprintf(buf, len, "%s", ui_tombola_running() ? "Playing" : "");
}

void ScreenTombola::enter()
{
    m_isActive = true;
    m_hasDrawnFrame = false;
}

void ScreenTombola::leave()
{
    m_isActive = false;
    if (m_dragTouch >= 0) {
        // The screen is going away mid-drag; the release will never arrive.
        m_dragTouch = -1;
        dragEnd();
    }
    // The sequencer keeps running on purpose: ui_tombola_tick() is driven from
    // ui_update(), so a patch does not fall silent while the user looks at the
    // Log or MIDI Info screen.
}

void ScreenTombola::onNavCenter()
{
    if (ui_tombola_running()) {
        ui_tombola_stop();
    } else {
        ui_tombola_start();
    }
    ui_request_redraw();  // Repaints the nav bar with the new label
}

void ScreenTombola::onTouch(int touchId, int x, int y, bool pressed)
{
    if (!m_isActive) return;

    if (pressed) {
        if (m_dragTouch >= 0) return;   // Already dragging with another finger
        m_dragTouch = touchId;
        m_dragLastX = x;
        m_dragLastY = y;
        m_dragStartX = x;
        m_dragStartY = y;
        m_dragMoved = 0;
        dragBegin(esp_timer_get_time());
        return;
    }

    if (touchId != m_dragTouch) return;
    m_dragTouch = -1;
    dragEnd();

    // A touch that never really moved was a tap, not a drag: drop a ball where
    // it landed. Deciding on release is what lets the same finger do both.
    if (m_dragMoved > m_tapSlop || !g_model.touchAdd) return;

    int cx, cy;
    float radius;
    geometry(cx, cy, radius);
    if (radius <= 0.0f) return;

    float nx = (float)(m_dragStartX - cx) / radius;
    float ny = (float)(m_dragStartY - cy) / radius;
    if (sqrtf(nx * nx + ny * ny) > 0.7f) return;  // Outside: leave it alone

    modelLock();
    spawnBall(nx, ny, -1, -1, UI_COLOR_WHITE, 1.0f);
    modelUnlock();
}

void ScreenTombola::onTouchMove(int touchId, int x, int y)
{
    if (!m_isActive || touchId != m_dragTouch) return;

    int dx = x - m_dragLastX;
    int dy = y - m_dragLastY;
    m_dragLastX = x;
    m_dragLastY = y;

    int moved = abs(x - m_dragStartX) + abs(y - m_dragStartY);
    if (moved > m_dragMoved) m_dragMoved = moved;

    int cx, cy;
    float radius;
    geometry(cx, cy, radius);
    if (radius <= 0.0f) return;

    // The polygon turns by exactly the angle the finger sweeps around the
    // centre, so whatever is under the fingertip stays under it. This is
    // d(atan2(py,px)) written out -- the cross product of the finger's offset
    // with its movement, over its distance squared -- which is why the match is
    // exact rather than approximate, at any distance and along any path.
    //
    // Grabbing further out therefore turns it less for the same travel, which
    // is the fine-adjustment end of the gesture, and stirring in circles winds
    // it round and round.
    //
    // With screen y growing downward, an increasing angle draws as clockwise
    // (polygonPoint sweeps +x toward +y), so this reads as a real wheel: up on
    // the left or down on the right is clockwise, left along the top or right
    // along the bottom is counter-clockwise.
    float px = (float)(x - cx);
    float py = (float)(y - cy);

    float r2 = px * px + py * py;
    float minR = radius * DRAG_MIN_RADIUS;
    float minR2 = minR * minR;
    if (r2 < minR2) r2 = minR2;

    dragRotate((px * (float)dy - py * (float)dx) / r2);
}

void ScreenTombola::geometry(int& cx, int& cy, float& radius)
{
    cx = m_boxX + m_boxSize / 2;
    cy = m_boxY + m_boxSize / 2;
    // Two pixels of slack so the outermost vertex still lands inside the
    // sprite at radius == 1.0.
    radius = (float)(m_boxSize / 2 - 2) * clampFloat(g_model.radiusRatio, 0.2f, 1.0f);
}

void ScreenTombola::polygonPoint(int cx, int cy, float radius, float angle, int i,
                                 int sides, int& px, int& py)
{
    float a = angle + (float)i * 2.0f * (float)M_PI / (float)sides;
    px = cx + (int)(cosf(a) * radius);
    py = cy + (int)(sinf(a) * radius);
}

void ScreenTombola::drawPolygon(LovyanGFX* g, int cx, int cy, float radius, float angle,
                                int sides, uint16_t color)
{
    if (sides < UI_TOMBOLA_MIN_SIDES) return;

    // One cos/sin pair per vertex rather than one per line end. The polygon is
    // drawn twice a frame (erase the old angle, paint the new one), so this
    // used to be the busiest trigonometry in the screen.
    int px[UI_TOMBOLA_MAX_SIDES];
    int py[UI_TOMBOLA_MAX_SIDES];
    float step = 2.0f * (float)M_PI / (float)sides;
    for (int i = 0; i < sides; i++) {
        float a = angle + (float)i * step;
        px[i] = cx + (int)(cosf(a) * radius);
        py[i] = cy + (int)(sinf(a) * radius);
    }
    for (int i = 0; i < sides; i++) {
        int j = (i + 1) % sides;
        g->drawLine(px[i], py[i], px[j], py[j], color);
    }
}

// Everything one frame shows, copied out of the model once per frame. The
// strip renders a frame band by band, and every band must see the same
// positions or a ball crossing a band edge would come out sheared.
struct TombolaFrame {
    Ball balls[UI_TOMBOLA_MAX_BALLS];
    int cx, cy;
    float radius;
    int sides;
    float angle, ballSize, rotationRpm, gravity, bounce;
    int flashSide;
    bool running;
};

void ScreenTombola::snapshotFrame(TombolaFrame& f)
{
    // Snapshot under the lock, then draw: the pixel pushing must not hold up
    // the PicoRuby task's setters.
    modelLock();
    geometry(f.cx, f.cy, f.radius);
    memcpy(f.balls, g_model.balls, sizeof(f.balls));
    f.sides = clampInt(g_model.sides, UI_TOMBOLA_MIN_SIDES, UI_TOMBOLA_MAX_SIDES);
    f.angle = g_model.angle;
    f.ballSize = g_model.ballSize;
    f.rotationRpm = g_model.rotationRpm;
    f.gravity = g_model.gravity;
    f.bounce = g_model.bounce;
    f.flashSide = (esp_timer_get_time() < g_model.flashUntilUs) ? g_model.flashSide : -1;
    modelUnlock();
    f.running = ui_tombola_running();
}

void ScreenTombola::renderFrame(LovyanGFX* g, int ox, int oy, const TombolaFrame& f)
{
    int cx = f.cx - ox;
    int cy = f.cy - oy;
    float radius = f.radius;
    const Ball* balls = f.balls;
    int sides = f.sides;
    float angle = f.angle;
    int flashSide = f.flashSide;
    int ballCount = 0;

    drawPolygon(g, cx, cy, radius, angle, sides,
                f.running ? UI_COLOR_CYAN : UI_COLOR_DARKGRAY);

    // Highlight the side that was just hit
    if (flashSide >= 0 && flashSide < sides) {
        int x0, y0, x1, y1;
        polygonPoint(cx, cy, radius, angle, flashSide, sides, x0, y0);
        polygonPoint(cx, cy, radius, angle, flashSide + 1, sides, x1, y1);
        g->drawLine(x0, y0, x1, y1, UI_COLOR_WHITE);
    }

    int ballR = (int)(f.ballSize * radius);
    if (ballR < 2) ballR = 2;

    for (int i = 0; i < UI_TOMBOLA_MAX_BALLS; i++) {
        if (!balls[i].active) {
            m_drawnBalls[i].active = false;
            continue;
        }
        ballCount++;
        int px = cx + (int)(balls[i].x * radius);
        int py = cy + (int)(balls[i].y * radius);
        g->fillCircle(px, py, ballR, balls[i].color);

        m_drawnBalls[i].active = true;
        m_drawnBalls[i].x = px + ox;   // Remember in screen coordinates: the
        m_drawnBalls[i].y = py + oy;   // fallback erase path draws on the panel
        m_drawnBalls[i].r = ballR;
    }

    // Parameter readout. Every knob an encoder can own gets one; without it,
    // bounce in particular has no feedback until you hear it. Drawn inside the
    // play area so it is part of the same buffer and cannot flicker on its own.
    char hud[48];
    snprintf(hud, sizeof(hud), "N%d %.0frpm G%.2f B%.2f x%d",
             sides, (double)f.rotationRpm, (double)f.gravity, (double)f.bounce, ballCount);

    int hudX = m_boxX + 4 - ox;
    int hudY = m_boxY + 4 - oy;
    g->fillRect(hudX, hudY, m_boxSize - 8, 8 * m_hudTextSize + 2, UI_COLOR_BLACK);
    g->setTextSize(m_hudTextSize);
    g->setTextColor(UI_COLOR_GRAY, UI_COLOR_BLACK);
    g->setCursor(hudX, hudY);
    g->print(hud);

    m_drawnSides = sides;
    m_drawnAngle = angle;
    m_drawnRadius = radius;
    m_hasDrawnFrame = true;
}

// Paints the previous frame's marks black. Only the direct-draw fallback needs
// it; through the strip every band starts out black.
void ScreenTombola::eraseFrame(LovyanGFX* g, int ox, int oy)
{
    if (!m_hasDrawnFrame) return;

    int cx, cy;
    float radius;
    geometry(cx, cy, radius);

    drawPolygon(g, cx - ox, cy - oy, m_drawnRadius, m_drawnAngle, m_drawnSides,
                UI_COLOR_BLACK);
    for (int i = 0; i < UI_TOMBOLA_MAX_BALLS; i++) {
        if (!m_drawnBalls[i].active) continue;
        g->fillCircle(m_drawnBalls[i].x - ox, m_drawnBalls[i].y - oy,
                      m_drawnBalls[i].r, UI_COLOR_BLACK);
    }
}

void ScreenTombola::paintFrame(bool fullRepaint)
{
    TombolaFrame frame;
    snapshotFrame(frame);

    // Through the shared strip every band starts black, so there is nothing
    // to erase: the whole play area is recomposed each frame.
    if (ui_strip::paint(m_boxX, m_boxY, m_boxSize, m_boxSize, UI_COLOR_BLACK,
                        [&](LovyanGFX* g, int ox, int oy) { renderFrame(g, ox, oy, frame); })) {
        return;
    }

    // Fallback: no strip, so erase the previous frame's marks on the panel
    // and draw over them. It flickers.
    bool clear = fullRepaint || !m_hasDrawnFrame;
    ui_gfx().startWrite();
    if (clear) {
        ui_gfx().fillRect(m_boxX, m_boxY, m_boxSize, m_boxSize, UI_COLOR_BLACK);
    } else {
        eraseFrame(&ui_gfx(), 0, 0);
    }
    renderFrame(&ui_gfx(), 0, 0, frame);
    ui_gfx().endWrite();
}

// True when anything the frame shows differs from what was last drawn.
bool ScreenTombola::frameChanged()
{
    FrameKey key;

    modelLock();
    key.sides = clampInt(g_model.sides, UI_TOMBOLA_MIN_SIDES, UI_TOMBOLA_MAX_SIDES);
    key.angle = g_model.angle;
    key.radius = g_model.radiusRatio;
    key.ballSize = g_model.ballSize;
    key.rotationRpm = g_model.rotationRpm;
    key.gravity = g_model.gravity;
    key.bounce = g_model.bounce;
    key.flash = (esp_timer_get_time() < g_model.flashUntilUs);
    key.running = g_model.running;
    key.ballCount = 0;
    for (int i = 0; i < UI_TOMBOLA_MAX_BALLS; i++) {
        if (g_model.balls[i].active) key.ballCount++;
    }
    modelUnlock();

    bool same = key.sides == m_lastKey.sides &&
                key.ballCount == m_lastKey.ballCount &&
                key.angle == m_lastKey.angle &&
                key.radius == m_lastKey.radius &&
                key.ballSize == m_lastKey.ballSize &&
                key.rotationRpm == m_lastKey.rotationRpm &&
                key.gravity == m_lastKey.gravity &&
                key.bounce == m_lastKey.bounce &&
                key.flash == m_lastKey.flash &&
                key.running == m_lastKey.running;

    m_lastKey = key;
    return !same;
}

void ScreenTombola::update()
{
    if (!m_isActive) return;

    int64_t now = esp_timer_get_time();
    if (now - m_lastDrawUs < DRAW_INTERVAL_US) return;

    // While the sequencer is stopped the balls and the polygon hold still, so
    // repaint only when something visible actually moved. A parked Tombola
    // screen then costs nothing. (frameChanged() must run either way: it is
    // what keeps the comparison baseline current.)
    bool changed = frameChanged();
    if (!changed && !ui_tombola_running()) return;

    m_lastDrawUs = now;
    paintFrame(false);
}

void ScreenTombola::draw()
{
    // Full repaint requested by the UIManager: nothing on screen is ours yet.
    m_hasDrawnFrame = false;
    m_lastDrawUs = esp_timer_get_time();
    frameChanged();
    paintFrame(true);
}
