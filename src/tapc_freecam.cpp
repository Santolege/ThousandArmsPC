#include "tapc_freecam.h"
#include "tapc_qol.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>

#include "gte_view.h"
#include "host_osd.h"
#include "mod_plugins.h"

extern "C" void gte_set_fov_scale(int num, int den);
extern "C" void gpu_freecam_set_active(int enabled);

namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kMaxPitch = 85.0 * kPi / 180.0;
constexpr double kDefaultSpeed = 900.0;   /* GTE camera units per second */
constexpr double kMinSpeed = 80.0;
constexpr double kMaxSpeed = 8000.0;
constexpr double kKeyLookSpeed = 1.65;    /* radians per second */
constexpr double kRollSpeed = 1.35;       /* radians per second */
constexpr double kMouseSens = 0.0042;     /* radians per pixel */
constexpr double kZoomSpeed = 0.85;       /* zoom factor per second */

std::atomic<int> g_active{0};
std::atomic<int> g_input_lock{1};

/* Camera state in the game's original GTE camera space (+X right, +Y down, +Z forward). */
double g_pos[3] = {0.0, 0.0, 0.0};
double g_yaw = 0.0;
double g_pitch = 0.0;
double g_roll = 0.0;
double g_speed = kDefaultSpeed;
double g_zoom = 1.0;

void push_identity_to_gte() {
    PSXModRenderView empty;
    std::memset(&empty, 0, sizeof(empty));
    gte_render_pose_set(&empty);
    gte_set_fov_scale(1, 1);
}

void build_rotation_matrix(double yaw, double pitch, double roll, double R[9]) {
    const double cy = std::cos(yaw),   sy = std::sin(yaw);
    const double cp = std::cos(pitch), sp = std::sin(pitch);
    const double cr = std::cos(roll),  sr = std::sin(roll);

    /* PS1 GTE camera space: +X right, +Y down, +Z forward.
     * Turning right (yaw > 0) shifts forward (0,0,1) toward -X:
     *   Ry = [ cy  0 -sy ;  0  1  0 ; sy  0  cy ]
     * Looking up (pitch > 0) shifts forward (0,0,1) toward +Y (down on screen):
     *   Rx = [ 1   0   0 ;  0 cp sp ; 0 -sp  cp ]
     * Rolling clockwise (roll > 0):
     *   Rz = [ cr sr   0 ; -sr cr 0 ; 0   0   1 ]
     * Combined R = Rz * Rx * Ry. */
    const double a00 = cy,       a01 = 0.0, a02 = -sy;
    const double a10 = sp * sy,  a11 = cp,  a12 = sp * cy;
    const double a20 = cp * sy,  a21 = -sp, a22 = cp * cy;

    R[0] = cr * a00 + sr * a10;
    R[1] = cr * a01 + sr * a11;
    R[2] = cr * a02 + sr * a12;

    R[3] = -sr * a00 + cr * a10;
    R[4] = -sr * a01 + cr * a11;
    R[5] = -sr * a02 + cr * a12;

    R[6] = a20;
    R[7] = a21;
    R[8] = a22;
}

void push_current_pose_to_gte() {
    double R[9];
    build_rotation_matrix(g_yaw, g_pitch, g_roll, R);

    /* v_free = R * (v_orig - pos) = R * v_orig + (-R * pos) */
    double t[3];
    for (int row = 0; row < 3; ++row) {
        t[row] = -(R[row * 3 + 0] * g_pos[0] +
                   R[row * 3 + 1] * g_pos[1] +
                   R[row * 3 + 2] * g_pos[2]);
    }

    PSXModRenderView view;
    std::memset(&view, 0, sizeof(view));
    view.struct_size = static_cast<uint32_t>(sizeof(view));
    for (int i = 0; i < 9; ++i) {
        view.rotation_q12[i] = static_cast<int32_t>(std::llround(R[i] * 4096.0));
        view.rotation[i] = R[i];
    }
    for (int i = 0; i < 3; ++i) {
        double clamped = t[i];
        if (clamped > 200000.0) clamped = 200000.0;
        if (clamped < -200000.0) clamped = -200000.0;
        view.translation[i] = static_cast<int32_t>(std::llround(clamped));
        view.translation_precise[i] = clamped;
    }
    view.projection = 0;
    view.precise = 0;
    gte_render_pose_set(&view);

    const int num = static_cast<int>(std::llround(g_zoom * 1000.0));
    gte_set_fov_scale(num < 250 ? 250 : (num > 4000 ? 4000 : num), 1000);
}

void update_status_banner() {
    if (!g_active.load(std::memory_order_relaxed)) {
        host_osd_set_status(nullptr);
        return;
    }
    char buf[160];
    std::snprintf(
        buf, sizeof(buf),
        "FREE CAM [F4] | %s [L] | Zoom %.2fx [Z/X] | Speed %.0f | Reset [R]",
        g_input_lock.load(std::memory_order_relaxed) ? "Input Locked" : "Input Live",
        g_zoom, g_speed);
    host_osd_set_status(buf);
}

}  // namespace

extern "C" {

int tapc_freecam_is_active(void) {
    return g_active.load(std::memory_order_relaxed);
}

int tapc_freecam_blocks_game_input(void) {
    return g_active.load(std::memory_order_relaxed) &&
           g_input_lock.load(std::memory_order_relaxed);
}

void tapc_freecam_reset(void) {
    g_pos[0] = g_pos[1] = g_pos[2] = 0.0;
    g_yaw = 0.0;
    g_pitch = 0.0;
    g_roll = 0.0;
    g_zoom = 1.0;
    g_speed = kDefaultSpeed;
    if (g_active.load(std::memory_order_relaxed)) {
        push_current_pose_to_gte();
        update_status_banner();
        host_osd_push("Free Camera: Reset", 1400);
    } else {
        push_identity_to_gte();
    }
}

void tapc_freecam_set_active(int active) {
    const int want = active ? 1 : 0;
    const int prev = g_active.exchange(want, std::memory_order_relaxed);
    if (want == prev) return;

    if (want) {
        g_pos[0] = g_pos[1] = g_pos[2] = 0.0;
        g_yaw = 0.0;
        g_pitch = 0.0;
        g_roll = 0.0;
        g_zoom = 1.0;
        g_input_lock.store(1, std::memory_order_relaxed);
        gpu_freecam_set_active(1);
        push_current_pose_to_gte();
        update_status_banner();
        host_osd_push(
            "Free Camera ON (F4) | Full Scene | WASD+Q/E Move | Mouse/Arrows Look | Z/X Zoom | R Reset | L Input",
            4000);
    } else {
        gpu_freecam_set_active(0);
        push_identity_to_gte();
        host_osd_set_status(nullptr);
        host_osd_push("Free Camera OFF", 1600);
    }
}

int tapc_freecam_toggle(void) {
    const int next = g_active.load(std::memory_order_relaxed) ? 0 : 1;
    tapc_freecam_set_active(next);
    return next;
}

int tapc_freecam_toggle_input_lock(void) {
    if (!g_active.load(std::memory_order_relaxed)) return 0;
    const int next = g_input_lock.load(std::memory_order_relaxed) ? 0 : 1;
    g_input_lock.store(next, std::memory_order_relaxed);
    update_status_banner();
    host_osd_push(
        next ? "Free Camera: Game Input LOCKED (L to unlock)"
             : "Free Camera: Game Input LIVE (L to lock)",
        2000);
    return next;
}

void tapc_freecam_adjust_speed(float wheel_steps) {
    if (!g_active.load(std::memory_order_relaxed)) return;
    if (wheel_steps == 0.0f) return;
    g_speed *= std::pow(1.20, static_cast<double>(wheel_steps));
    if (g_speed < kMinSpeed) g_speed = kMinSpeed;
    if (g_speed > kMaxSpeed) g_speed = kMaxSpeed;
    update_status_banner();
}

void tapc_freecam_step(const TapcFreeCamInput *in, double dt_sec) {
    if (!g_active.load(std::memory_order_relaxed)) return;
    if (!in) {
        push_current_pose_to_gte();
        return;
    }
    if (dt_sec <= 0.0 || dt_sec > 0.25) dt_sec = 1.0 / 60.0;

    bool status_dirty = false;

    /* Orientation update */
    g_yaw   += static_cast<double>(in->look_yaw)   * kKeyLookSpeed * dt_sec +
               static_cast<double>(in->mouse_dx)   * kMouseSens;
    g_pitch += static_cast<double>(in->look_pitch) * kKeyLookSpeed * dt_sec -
               static_cast<double>(in->mouse_dy)   * kMouseSens;
    g_roll  += static_cast<double>(in->look_roll)  * kRollSpeed    * dt_sec;

    if (g_pitch >  kMaxPitch) g_pitch =  kMaxPitch;
    if (g_pitch < -kMaxPitch) g_pitch = -kMaxPitch;

    /* Wrap yaw/roll cleanly to [-pi, pi] */
    while (g_yaw >  kPi) g_yaw -= 2.0 * kPi;
    while (g_yaw < -kPi) g_yaw += 2.0 * kPi;
    while (g_roll >  kPi) g_roll -= 2.0 * kPi;
    while (g_roll < -kPi) g_roll += 2.0 * kPi;

    /* Build basis vectors from current camera rotation */
    double R[9];
    build_rotation_matrix(g_yaw, g_pitch, g_roll, R);
    const double right[3]   = { R[0],  R[1],  R[2] };
    const double up[3]      = {-R[3], -R[4], -R[5] }; /* -Y is up in PS1 camera space */
    const double forward[3] = { R[6],  R[7],  R[8] };

    double mult = 1.0;
    if (in->fast) mult *= 3.0;
    if (in->slow) mult *= 0.25;
    const double step = g_speed * mult * dt_sec;

    const double mr = static_cast<double>(in->move_right);
    const double mu = static_cast<double>(in->move_up);
    const double mf = static_cast<double>(in->move_forward);

    for (int i = 0; i < 3; ++i) {
        g_pos[i] += (right[i] * mr + up[i] * mu + forward[i] * mf) * step;
    }

    if (in->zoom_delta != 0.0f) {
        g_zoom *= std::exp(static_cast<double>(in->zoom_delta) * kZoomSpeed * dt_sec);
        if (g_zoom < 0.35) g_zoom = 0.35;
        if (g_zoom > 3.50) g_zoom = 3.50;
        status_dirty = true;
    }

    push_current_pose_to_gte();
    if (status_dirty) update_status_banner();
}

}  // extern "C"
