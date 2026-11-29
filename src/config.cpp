#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

void config_defaults(M2RConfig* c)
{
    memset(c, 0, sizeof(*c));

    c->width  = 1280;
    c->height = 720;
    c->fullscreen  = 0;
    c->vsync       = 1;
    c->anisotropic = 1;

    c->volume_master = 1.0f;
    c->volume_music  = 1.0f;
    c->volume_sfx    = 1.0f;

    c->mouse_sensitivity = 1.0f;
    c->invert_mouse_y    = 0;
    c->controller_enabled = 1;
    c->controller_deadzone = 0.25f;

    /* Default bindings follow the classic PC third-person layout. Values are
     * Win32 virtual key codes; the Linux test build treats them as opaque. */
    c->key_forward  = 0x57;  /* W */
    c->key_back     = 0x53;  /* S */
    c->key_left     = 0x41;  /* A */
    c->key_right    = 0x44;  /* D */
    c->key_crouch   = 0x43;  /* C */
    c->key_action   = 0x45;  /* E */
    c->key_aim      = 0x02;  /* right mouse */
    c->key_run      = 0x10;  /* shift */
    c->key_inventory = 0x49; /* I */
    c->key_pause    = 0x1B;  /* escape */
    c->key_execute  = 0x0D;  /* enter */
}

static void trim(char* s)
{
    char* p = s;
    size_t n;
    while (*p && isspace((unsigned char)*p)) p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    n = strlen(s);
    while (n && isspace((unsigned char)s[n - 1])) s[--n] = '\0';
}

static int key_from_name(const char* name, int fallback)
{
    if (!name[0]) return fallback;
    if (name[0] >= '0' && name[0] <= '9') return atoi(name);
    if (strlen(name) == 1) {
        char ch = (char)toupper((unsigned char)name[0]);
        if (ch >= 'A' && ch <= 'Z') return ch;   /* matches Win32 VK for A-Z */
    }
    return fallback;
}

int config_load(M2RConfig* cfg, const char* path)
{
    FILE* f;
    char line[512];

    config_defaults(cfg);

    f = fopen(path, "r");
    if (!f) return 0;   /* first run: keep defaults */

    while (fgets(line, sizeof(line), f)) {
        char* eq;
        char* key;
        char* val;

        trim(line);
        if (line[0] == '#' || line[0] == ';' || line[0] == '[' || line[0] == '\0')
            continue;

        eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        key = line;
        val = eq + 1;
        trim(key);
        trim(val);

        if      (!strcmp(key, "width"))            cfg->width  = atoi(val);
        else if (!strcmp(key, "height"))           cfg->height = atoi(val);
        else if (!strcmp(key, "fullscreen"))       cfg->fullscreen  = atoi(val);
        else if (!strcmp(key, "vsync"))            cfg->vsync       = atoi(val);
        else if (!strcmp(key, "anisotropic"))      cfg->anisotropic = atoi(val);
        else if (!strcmp(key, "volume_master"))    cfg->volume_master = (float)atof(val);
        else if (!strcmp(key, "volume_music"))     cfg->volume_music  = (float)atof(val);
        else if (!strcmp(key, "volume_sfx"))       cfg->volume_sfx    = (float)atof(val);
        else if (!strcmp(key, "mouse_sensitivity")) cfg->mouse_sensitivity = (float)atof(val);
        else if (!strcmp(key, "invert_mouse_y"))   cfg->invert_mouse_y = atoi(val);
        else if (!strcmp(key, "controller_enabled")) cfg->controller_enabled = atoi(val);
        else if (!strcmp(key, "controller_deadzone")) cfg->controller_deadzone = (float)atof(val);
        else if (!strcmp(key, "key_forward"))   cfg->key_forward  = key_from_name(val, cfg->key_forward);
        else if (!strcmp(key, "key_back"))      cfg->key_back     = key_from_name(val, cfg->key_back);
        else if (!strcmp(key, "key_left"))      cfg->key_left     = key_from_name(val, cfg->key_left);
        else if (!strcmp(key, "key_right"))     cfg->key_right    = key_from_name(val, cfg->key_right);
        else if (!strcmp(key, "key_crouch"))    cfg->key_crouch   = key_from_name(val, cfg->key_crouch);
        else if (!strcmp(key, "key_action"))    cfg->key_action   = key_from_name(val, cfg->key_action);
        else if (!strcmp(key, "key_aim"))       cfg->key_aim      = key_from_name(val, cfg->key_aim);
        else if (!strcmp(key, "key_run"))       cfg->key_run      = key_from_name(val, cfg->key_run);
        else if (!strcmp(key, "key_inventory")) cfg->key_inventory = key_from_name(val, cfg->key_inventory);
        else if (!strcmp(key, "key_pause"))     cfg->key_pause    = key_from_name(val, cfg->key_pause);
        else if (!strcmp(key, "key_execute"))   cfg->key_execute  = key_from_name(val, cfg->key_execute);
    }

    fclose(f);

    /* Keep the app in a sane state even if the file was hand edited. */
    if (cfg->width  < 320 || cfg->width  > 7680) cfg->width  = 1280;
    if (cfg->height < 200 || cfg->height > 4320) cfg->height = 720;
    if (cfg->mouse_sensitivity <= 0.0f || cfg->mouse_sensitivity > 20.0f)
        cfg->mouse_sensitivity = 1.0f;
    if (cfg->volume_master < 0.0f) cfg->volume_master = 0.0f;
    if (cfg->volume_master > 1.0f) cfg->volume_master = 1.0f;
    if (cfg->volume_music < 0.0f) cfg->volume_music = 0.0f;
    if (cfg->volume_music > 1.0f) cfg->volume_music = 1.0f;
    if (cfg->volume_sfx < 0.0f) cfg->volume_sfx = 0.0f;
    if (cfg->volume_sfx > 1.0f) cfg->volume_sfx = 1.0f;
    if (cfg->controller_deadzone < 0.0f) cfg->controller_deadzone = 0.0f;
    if (cfg->controller_deadzone > 0.9f) cfg->controller_deadzone = 0.9f;

    return 0;
}

int config_save(const M2RConfig* cfg, const char* path)
{
    FILE* f = fopen(path, "w");
    if (!f) return -1;

    fprintf(f, "# Manhunt 2: Reborn configuration\n");
    fprintf(f, "[video]\n");
    fprintf(f, "width=%d\nheight=%d\nfullscreen=%d\nvsync=%d\nanisotropic=%d\n\n",
            cfg->width, cfg->height, cfg->fullscreen, cfg->vsync, cfg->anisotropic);
    fprintf(f, "[audio]\n");
    fprintf(f, "volume_master=%.2f\nvolume_music=%.2f\nvolume_sfx=%.2f\n\n",
            cfg->volume_master, cfg->volume_music, cfg->volume_sfx);
    fprintf(f, "[input]\n");
    fprintf(f, "mouse_sensitivity=%.2f\ninvert_mouse_y=%d\n",
            cfg->mouse_sensitivity, cfg->invert_mouse_y);
    fprintf(f, "controller_enabled=%d\ncontroller_deadzone=%.2f\n\n",
            cfg->controller_enabled, cfg->controller_deadzone);
    fprintf(f, "[keys]\n");
    fprintf(f, "key_forward=%d\nkey_back=%d\nkey_left=%d\nkey_right=%d\n",
            cfg->key_forward, cfg->key_back, cfg->key_left, cfg->key_right);
    fprintf(f, "key_crouch=%d\nkey_action=%d\nkey_aim=%d\nkey_run=%d\n",
            cfg->key_crouch, cfg->key_action, cfg->key_aim, cfg->key_run);
    fprintf(f, "key_inventory=%d\nkey_pause=%d\nkey_execute=%d\n",
            cfg->key_inventory, cfg->key_pause, cfg->key_execute);

    fclose(f);
    return 0;
}
