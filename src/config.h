/* Manhunt 2: Reborn - configuration and key bindings.
 *
 * Portable, so the same parser is used by the Windows host and by the tests.
 * Format is a flat INI file (manhunt2reborn.ini) next to the executable.
 */
#ifndef M2R_CONFIG_H
#define M2R_CONFIG_H

#ifdef __cplusplus
extern "C" {
#endif

#define CFG_PATH_LEN 260

typedef struct M2RConfig {
    /* Video */
    int   width;
    int   height;
    int   fullscreen;
    int   vsync;
    int   anisotropic;

    /* Audio */
    float volume_master;
    float volume_music;
    float volume_sfx;

    /* Input */
    float mouse_sensitivity;
    int   invert_mouse_y;
    int   controller_enabled;
    float controller_deadzone;

    /* Key bindings: virtual key codes (VK_* on Windows, letters on Linux). */
    int key_forward;
    int key_back;
    int key_left;
    int key_right;
    int key_crouch;
    int key_action;
    int key_aim;
    int key_run;
    int key_inventory;
    int key_pause;
    int key_execute;
} M2RConfig;

void config_defaults(M2RConfig* cfg);

/* Returns 0 on success. A missing file leaves the defaults in place and
 * returns 0 so first run is not an error. */
int config_load(M2RConfig* cfg, const char* path);
int config_save(const M2RConfig* cfg, const char* path);

#ifdef __cplusplus
}
#endif

#endif /* M2R_CONFIG_H */
