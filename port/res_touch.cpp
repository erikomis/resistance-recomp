/*
 * On-screen controls (Android): TouchPad.java draws them over the game and
 * sends their state here; this file turns it into an SDL virtual game
 * controller. cellPad reads SDL controllers already, so the game sees an
 * ordinary pad, on the first free port.
 *
 * Designed for responsive mobile-FPS controls (CoD Mobile / PUBG Mobile style):
 *   - Button & trigger tap latch: a fast tap (20-30 ms) between two 30 fps
 *     game polls is latched and guaranteed to register on the next poll
 *     instead of being silently dropped.
 *   - Frame-locked look delta integrator: TouchPad sends raw pixel deltas on
 *     every touch move; touch_update() consumes the exact accumulated delta on
 *     each game poll, normalizes by real frame dt, applies a dual-zone
 *     precision/flick curve, and maps directly past Resistance's ~23.6%
 *     in-game stick deadzone (30/127) with radial 2D direction preservation
 *     and zero stop-sliding drift.
 *   - Direct touch look (CoD Mobile style): the same drags also feed a raw
 *     motion accumulator that mouselook.cpp's hooks apply to the player's yaw
 *     and pitch in the game's own look code, so on foot the view turns by the
 *     finger's travel itself, without the game's stick ramp and speed cap.
 *     The stick is still fed (vehicles, turrets, menus); the hook zeroes the
 *     rate the game derives from it. RES_TOUCH_LOOK=0 = stick only.
 */
#include <cmath>
#include <cstdint>

namespace res_touch_math {

/* Resistance: Fall of Man's in-game analog deadzone is ~30/127 (~23.6%,
 * matching PS3_MOUSE_DEADZONE=30 in cellPad.c). Starting look output right
 * above this threshold makes micro-aim adjustments respond immediately. */
static constexpr float kLookGameDead = 0.24f;
static constexpr float kLookCarryMax = 0.55f;
static constexpr float kLookEps      = 0.006f;

/* Convert accumulated look delta (in normalized "full-speed-per-16.67ms"
 * units) + elapsed poll interval dt_ms into radial right-stick axes
 * [-32767, 32767], keeping a small bounded remainder on ultra-fast flicks. */
inline void look_step(float dx, float dy, float dt_ms,
                      float& carry_x, float& carry_y,
                      int16_t& out_rx, int16_t& out_ry)
{
    const float clamped_dt = dt_ms < 6.0f ? 6.0f : (dt_ms > 50.0f ? 50.0f : dt_ms);
    const float dt_frames = clamped_dt / 16.6667f;

    const float tot_x = dx + carry_x;
    const float tot_y = dy + carry_y;
    carry_x = 0.0f;
    carry_y = 0.0f;

    const float vx = tot_x / dt_frames;
    const float vy = tot_y / dt_frames;
    const float mag = std::hypotf(vx, vy);
    if (mag < kLookEps) {
        out_rx = 0;
        out_ry = 0;
        return;
    }

    const float dir_x = vx / mag;
    const float dir_y = vy / mag;

    /* Preserve excess turn distance from fast 180-deg swipes across a 30 fps
     * frame, bounded tightly so stopping the finger never feels floaty. */
    if (mag > 1.0f) {
        const float excess = (mag - 1.0f) * dt_frames;
        const float keep = excess > kLookCarryMax ? kLookCarryMax : excess;
        carry_x = dir_x * keep;
        carry_y = dir_y * keep;
    }

    const float norm = mag > 1.0f ? 1.0f : mag;
    /* Gentle power curve: fine precision for small aim tweaks, full turn
     * authority on medium/fast swipes. */
    const float curved = std::pow(norm, 1.15f);
    const float out_mag = kLookGameDead + (1.0f - kLookGameDead) * curved;

    auto to_i16 = [](float v) -> int16_t {
        const float s = v * 32767.0f;
        if (s >= 32767.0f) return 32767;
        if (s <= -32767.0f) return -32767;
        return (int16_t)std::lround(s);
    };
    out_rx = to_i16(dir_x * out_mag);
    out_ry = to_i16(dir_y * out_mag);
}

/* Map TouchPad trigger value [0, 32767] into SDL's [-32768, 32767] raw
 * joystick range so 0 = fully released (-32768) and 32767 = fully pulled. */
inline int16_t trigger_to_sdl(int32_t v)
{
    if (v <= 0) return -32768;
    if (v >= 32767) return 32767;
    return (int16_t)(v * 2 - 32768);
}

}  // namespace res_touch_math

#if defined(__ANDROID__) && !defined(RES_TOUCH_MATH_ONLY)
#include <SDL2/SDL.h>
#include <jni.h>
#include <time.h>
#include <atomic>
#include <cstdio>

extern "C" unsigned long long res_touch_direct_ms(void) __attribute__((weak));   /* mouselook.cpp */

namespace {

static constexpr float kDeltaScale = 1024.0f;

std::atomic<uint32_t> s_buttons{0};
std::atomic<uint32_t> s_buttons_latched{0};
std::atomic<int16_t>  s_axes[SDL_CONTROLLER_AXIS_MAX];
std::atomic<int16_t>  s_l2_latched{-32768};
std::atomic<int16_t>  s_r2_latched{-32768};

/* Lock-free fixed-point look delta accumulator written by the Android UI
 * thread on every touch move and drained by touch_update() on each poll. */
std::atomic<int32_t>  s_look_dx_fp{0};
std::atomic<int32_t>  s_look_dy_fp{0};
std::atomic<uint32_t> s_look_cancel_gen{0};
std::atomic<int>      s_instance{-1};   /* SDL_JoystickID while attached */

/* Direct look (mouselook.cpp): finger travel in layout units (1/100 of the
 * screen's short side) times the player's touch sensitivity, fixed point. */
std::atomic<int32_t>  s_raw_dx_fp{0};
std::atomic<int32_t>  s_raw_dy_fp{0};
std::atomic<uint64_t> s_raw_ms{0};      /* last look motion (CLOCK_MONOTONIC ms) */
std::atomic<int>      s_fed_rx{0};      /* right-stick deflection fed, -127..127 */
std::atomic<int>      s_fed_ry{0};

/* Only accessed from SDL's pad-polling thread inside touch_update(). */
float    s_carry_x = 0.0f;
float    s_carry_y = 0.0f;
uint32_t s_seen_cancel_gen = 0;
uint64_t s_last_poll_ns = 0;

uint64_t touch_mono_ns()
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

void reset_axes()
{
    for (int a = 0; a < SDL_CONTROLLER_AXIS_MAX; a++) {
        const int16_t rest = (a == SDL_CONTROLLER_AXIS_TRIGGERLEFT ||
                              a == SDL_CONTROLLER_AXIS_TRIGGERRIGHT) ? -32768 : 0;
        s_axes[a].store(rest, std::memory_order_relaxed);
    }
    s_l2_latched.store(-32768, std::memory_order_relaxed);
    s_r2_latched.store(-32768, std::memory_order_relaxed);
    s_look_dx_fp.store(0, std::memory_order_relaxed);
    s_look_dy_fp.store(0, std::memory_order_relaxed);
    s_look_cancel_gen.fetch_add(1, std::memory_order_release);
    s_raw_dx_fp.store(0, std::memory_order_relaxed);
    s_raw_dy_fp.store(0, std::memory_order_relaxed);
}

void SDLCALL touch_update(void*)
{
    const int id = s_instance.load(std::memory_order_acquire);
    SDL_Joystick* js = id >= 0 ? SDL_JoystickFromInstanceID(id) : nullptr;
    if (!js) return;

    /* Deliver current buttons OR any fast tap latched since the previous poll. */
    const uint32_t b = s_buttons.load(std::memory_order_acquire) |
                       s_buttons_latched.exchange(0, std::memory_order_acq_rel);
    for (int i = 0; i < SDL_CONTROLLER_BUTTON_DPAD_RIGHT + 1; i++)
        SDL_JoystickSetVirtualButton(js, i, (b >> i) & 1u);

    /* Left stick: direct from TouchPad. */
    SDL_JoystickSetVirtualAxis(js, SDL_CONTROLLER_AXIS_LEFTX,
                               s_axes[SDL_CONTROLLER_AXIS_LEFTX].load(std::memory_order_relaxed));
    SDL_JoystickSetVirtualAxis(js, SDL_CONTROLLER_AXIS_LEFTY,
                               s_axes[SDL_CONTROLLER_AXIS_LEFTY].load(std::memory_order_relaxed));

    /* Triggers: keep peak latched press so a fast tap never drops. */
    const int16_t cur_l2 = s_axes[SDL_CONTROLLER_AXIS_TRIGGERLEFT].load(std::memory_order_relaxed);
    const int16_t lat_l2 = s_l2_latched.exchange(-32768, std::memory_order_acq_rel);
    SDL_JoystickSetVirtualAxis(js, SDL_CONTROLLER_AXIS_TRIGGERLEFT, cur_l2 > lat_l2 ? cur_l2 : lat_l2);

    const int16_t cur_r2 = s_axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT].load(std::memory_order_relaxed);
    const int16_t lat_r2 = s_r2_latched.exchange(-32768, std::memory_order_acq_rel);
    SDL_JoystickSetVirtualAxis(js, SDL_CONTROLLER_AXIS_TRIGGERRIGHT, cur_r2 > lat_r2 ? cur_r2 : lat_r2);

    /* Right stick: consume frame-locked look deltas (or direct rx/ry fallback). */
    const uint32_t cgen = s_look_cancel_gen.load(std::memory_order_acquire);
    if (cgen != s_seen_cancel_gen) {
        s_seen_cancel_gen = cgen;
        s_carry_x = 0.0f;
        s_carry_y = 0.0f;
    }

    const uint64_t now_ns = touch_mono_ns();
    float dt_ms = 16.6667f;
    if (s_last_poll_ns != 0 && now_ns > s_last_poll_ns) {
        dt_ms = (float)(now_ns - s_last_poll_ns) * 1e-6f;
    }
    s_last_poll_ns = now_ns;

    const int32_t dx_fp = s_look_dx_fp.exchange(0, std::memory_order_acq_rel);
    const int32_t dy_fp = s_look_dy_fp.exchange(0, std::memory_order_acq_rel);

    int16_t rx = s_axes[SDL_CONTROLLER_AXIS_RIGHTX].load(std::memory_order_relaxed);
    int16_t ry = s_axes[SDL_CONTROLLER_AXIS_RIGHTY].load(std::memory_order_relaxed);
    /* On foot the direct look (mouselook.cpp) turns the view by the finger's
     * travel: the stick stays centred so the game builds no turn of its own.
     * Elsewhere (vehicles, turrets, menus) the hook is quiet and the stick
     * takes the drags as before. */
    const bool direct = res_touch_direct_ms &&
                        now_ns / 1000000ull - res_touch_direct_ms() < 150;
    if (direct) {
        s_carry_x = 0.0f;
        s_carry_y = 0.0f;
    } else if (dx_fp != 0 || dy_fp != 0 || s_carry_x != 0.0f || s_carry_y != 0.0f) {
        res_touch_math::look_step((float)dx_fp / kDeltaScale,
                                  (float)dy_fp / kDeltaScale,
                                  dt_ms, s_carry_x, s_carry_y, rx, ry);
    }
    SDL_JoystickSetVirtualAxis(js, SDL_CONTROLLER_AXIS_RIGHTX, rx);
    SDL_JoystickSetVirtualAxis(js, SDL_CONTROLLER_AXIS_RIGHTY, ry);
    s_fed_rx.store(rx / 258, std::memory_order_relaxed);
    s_fed_ry.store(ry / 258, std::memory_order_relaxed);
}

/* The device index of our controller now (indices move as devices come and go). */
int touch_device_index()
{
    const int id = s_instance.load(std::memory_order_acquire);
    if (id < 0) return -1;
    const int n = SDL_NumJoysticks();
    for (int i = 0; i < n; i++)
        if (SDL_JoystickGetDeviceInstanceID(i) == id) return i;
    return -1;
}

}  // namespace

extern "C" {

/* 1 = attached (or already), 0 = SDL not ready yet: try again later. */
JNIEXPORT jint JNICALL Java_io_github_resistancerecomp_TouchPad_nativeAttach(JNIEnv*, jclass)
{
    if (s_instance.load(std::memory_order_acquire) >= 0) return 1;
    if (!SDL_WasInit(SDL_INIT_GAMECONTROLLER)) return 0;
    s_buttons.store(0, std::memory_order_relaxed);
    s_buttons_latched.store(0, std::memory_order_relaxed);
    reset_axes();
    SDL_VirtualJoystickDesc d;
    SDL_zero(d);
    d.version = SDL_VIRTUAL_JOYSTICK_DESC_VERSION;
    d.type = SDL_JOYSTICK_TYPE_GAMECONTROLLER;
    d.naxes = SDL_CONTROLLER_AXIS_MAX;
    d.nbuttons = SDL_CONTROLLER_BUTTON_DPAD_RIGHT + 1;
    d.button_mask = (1u << (SDL_CONTROLLER_BUTTON_DPAD_RIGHT + 1)) - 1u;
    d.axis_mask = (1u << SDL_CONTROLLER_AXIS_MAX) - 1u;
    d.name = "Controle na tela";
    d.Update = touch_update;
    const int idx = SDL_JoystickAttachVirtualEx(&d);
    if (idx < 0) {
        fprintf(stderr, "[touch] virtual controller: %s\n", SDL_GetError());
        return 0;
    }
    s_instance.store(SDL_JoystickGetDeviceInstanceID(idx), std::memory_order_release);
    fprintf(stderr, "[touch] on-screen controller attached (instance %d)\n", s_instance.load());
    return 1;
}

/* A physical controller took over: the on-screen one goes away. */
JNIEXPORT void JNICALL Java_io_github_resistancerecomp_TouchPad_nativeDetach(JNIEnv*, jclass)
{
    const int idx = touch_device_index();
    s_buttons.store(0, std::memory_order_relaxed);
    s_buttons_latched.store(0, std::memory_order_relaxed);
    reset_axes();
    if (idx >= 0) SDL_JoystickDetachVirtual(idx);
    if (s_instance.exchange(-1, std::memory_order_acq_rel) >= 0)
        fprintf(stderr, "[touch] on-screen controller detached\n");
}

JNIEXPORT void JNICALL Java_io_github_resistancerecomp_TouchPad_nativeState(
    JNIEnv*, jclass, jint buttons, jint lx, jint ly, jint rx, jint ry, jint l2, jint r2)
{
    auto clamp = [](jint v, int lo) -> int16_t {
        return (int16_t)(v < lo ? lo : v > 32767 ? 32767 : v);
    };
    const int16_t sdl_l2 = res_touch_math::trigger_to_sdl(l2);
    const int16_t sdl_r2 = res_touch_math::trigger_to_sdl(r2);

    s_axes[SDL_CONTROLLER_AXIS_LEFTX].store(clamp(lx, -32768), std::memory_order_relaxed);
    s_axes[SDL_CONTROLLER_AXIS_LEFTY].store(clamp(ly, -32768), std::memory_order_relaxed);
    s_axes[SDL_CONTROLLER_AXIS_RIGHTX].store(clamp(rx, -32768), std::memory_order_relaxed);
    s_axes[SDL_CONTROLLER_AXIS_RIGHTY].store(clamp(ry, -32768), std::memory_order_relaxed);
    s_axes[SDL_CONTROLLER_AXIS_TRIGGERLEFT].store(sdl_l2, std::memory_order_relaxed);
    s_axes[SDL_CONTROLLER_AXIS_TRIGGERRIGHT].store(sdl_r2, std::memory_order_relaxed);

    if (sdl_l2 > -32768) {
        int16_t prev = s_l2_latched.load(std::memory_order_relaxed);
        while (sdl_l2 > prev && !s_l2_latched.compare_exchange_weak(prev, sdl_l2, std::memory_order_release)) {}
    }
    if (sdl_r2 > -32768) {
        int16_t prev = s_r2_latched.load(std::memory_order_relaxed);
        while (sdl_r2 > prev && !s_r2_latched.compare_exchange_weak(prev, sdl_r2, std::memory_order_release)) {}
    }

    const uint32_t ubtn = (uint32_t)buttons;
    if (ubtn != 0) s_buttons_latched.fetch_or(ubtn, std::memory_order_release);
    s_buttons.store(ubtn, std::memory_order_release);
}

JNIEXPORT void JNICALL Java_io_github_resistancerecomp_TouchPad_nativeLookDelta(
    JNIEnv*, jclass, jfloat dxUnits, jfloat dyUnits)
{
    auto to_fp = [](jfloat v) -> int32_t {
        if (!(v == v)) return 0;
        const float clamped = v > 16.0f ? 16.0f : (v < -16.0f ? -16.0f : v);
        return (int32_t)std::lround(clamped * kDeltaScale);
    };
    const int32_t dx = to_fp(dxUnits);
    const int32_t dy = to_fp(dyUnits);
    if (dx != 0) s_look_dx_fp.fetch_add(dx, std::memory_order_release);
    if (dy != 0) s_look_dy_fp.fetch_add(dy, std::memory_order_release);
}

JNIEXPORT void JNICALL Java_io_github_resistancerecomp_TouchPad_nativeLookCancel(JNIEnv*, jclass)
{
    s_look_dx_fp.store(0, std::memory_order_relaxed);
    s_look_dy_fp.store(0, std::memory_order_relaxed);
    s_look_cancel_gen.fetch_add(1, std::memory_order_release);
    /* raw travel already made stays: the next look frame applies it */
}

/* Finger travel for the direct look, in layout units x sensitivity. */
JNIEXPORT void JNICALL Java_io_github_resistancerecomp_TouchPad_nativeLookRaw(
    JNIEnv*, jclass, jfloat dxU, jfloat dyU)
{
    auto to_fp = [](jfloat v) -> int32_t {
        if (!(v == v)) return 0;
        const float c = v > 200.0f ? 200.0f : (v < -200.0f ? -200.0f : v);
        return (int32_t)std::lround(c * kDeltaScale);
    };
    const int32_t dx = to_fp(dxU), dy = to_fp(dyU);
    if (dx != 0) s_raw_dx_fp.fetch_add(dx, std::memory_order_release);
    if (dy != 0) s_raw_dy_fp.fetch_add(dy, std::memory_order_release);
    if (dx != 0 || dy != 0) s_raw_ms.store(touch_mono_ns() / 1000000ull, std::memory_order_release);
}

/* For mouselook.cpp (same contract as cellPad_host_mouse_look_state/_take):
 * 1 while the touch look drove the right stick in the last 200 ms; fed_rx/ry
 * = the deflection it fed (-127..127), whose sign tells the hook which way
 * the game turns. */
int res_touch_look_state(int* fed_rx, int* fed_ry)
{
    if (fed_rx) *fed_rx = s_fed_rx.load(std::memory_order_relaxed);
    if (fed_ry) *fed_ry = s_fed_ry.load(std::memory_order_relaxed);
    if (s_instance.load(std::memory_order_acquire) < 0) return 0;
    const uint64_t t = s_raw_ms.load(std::memory_order_acquire);
    return t && touch_mono_ns() / 1000000ull - t < 200;
}

/* The travel since the last take (layout units x sensitivity); returns the
 * state above. */
int res_touch_look_take(float* dx, float* dy)
{
    *dx = (float)s_raw_dx_fp.exchange(0, std::memory_order_acq_rel) / kDeltaScale;
    *dy = (float)s_raw_dy_fp.exchange(0, std::memory_order_acq_rel) / kDeltaScale;
    return res_touch_look_state(nullptr, nullptr);
}

}  // extern "C"
#endif
