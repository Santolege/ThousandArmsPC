#ifndef TAPC_FREECAM_H
#define TAPC_FREECAM_H

#ifdef __cplusplus
extern "C" {
#endif

/* Per-frame continuous control sample in normalized [-1, +1] / pixel units. */
typedef struct TapcFreeCamInput {
    float move_right;     /* +1 = right (D), -1 = left (A) */
    float move_up;        /* +1 = up (E/Space/R2), -1 = down (Q/C/L2) */
    float move_forward;   /* +1 = forward (W), -1 = backward (S) */
    float look_yaw;       /* +1 = turn right, -1 = turn left (arrows / R-stick) */
    float look_pitch;     /* +1 = look up, -1 = look down (arrows / R-stick) */
    float look_roll;      /* +1 = roll clockwise (O), -1 = counter-clockwise (U) */
    float mouse_dx;       /* raw mouse drag delta X in pixels (accumulated since last frame) */
    float mouse_dy;       /* raw mouse drag delta Y in pixels (accumulated since last frame) */
    float zoom_delta;     /* +1 = zoom in (Z/=), -1 = zoom out (X/-) */
    int   fast;           /* Shift held: 3x speed */
    int   slow;           /* Alt held: 0.25x precision speed */
} TapcFreeCamInput;

/* Toggle Free Camera ON/OFF (hotkey F4 or F10 menu). Returns new active state (0 or 1). */
int  tapc_freecam_toggle(void);
void tapc_freecam_set_active(int active);
int  tapc_freecam_is_active(void);

/* Reset position, orientation (yaw/pitch/roll), and FOV zoom to the game's original camera. */
void tapc_freecam_reset(void);

/* Toggle whether Free Camera suppresses game controller/keyboard input (hotkey L).
 * Locked (1) by default so WASD/Arrows/Gamepad move the camera instead of Meis or
 * advancing cutscene dialogue. Unlock (0) to play/advance cutscenes from a custom angle! */
int  tapc_freecam_toggle_input_lock(void);
int  tapc_freecam_blocks_game_input(void);

/* Adjust base camera speed smoothly (mouse wheel or '[' / ']'). */
void tapc_freecam_adjust_speed(float wheel_steps);

/* Advance camera state by dt_sec and push the 6-DOF pose + FOV scale into the PS1 GTE. */
void tapc_freecam_step(const TapcFreeCamInput *in, double dt_sec);

#ifdef __cplusplus
}
#endif

#endif /* TAPC_FREECAM_H */
