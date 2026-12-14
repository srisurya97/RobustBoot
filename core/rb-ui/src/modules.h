/* modules.h: things that extend a phone or RobustBoot itself, read-only.
 *
 * Magisk modules: one folder each under /data/adb/modules (the model's magisk_modules key), described by
 * module.prop (id, name, version, author, description). Magisk's own flag files say what happens on the next
 * boot: "disable" (off), "remove" (deleted), "update" (new version waiting). Switching and removing a module
 * is creating or deleting those flag files: rbd's job, like every other change.
 *
 * RobustBoot add-ons: one folder each under an add-ons directory (model key addons_dir, may repeat), holding
 *   addon.prop   id, name, version, author, description, icon, api=1
 *   screen.txt   what the add-on shows: see docs/MODULES.md
 * rb-ui draws screen.txt and reads its values from files live; actions an add-on declares go to rbd. */
#ifndef RB_MODULES_H
#define RB_MODULES_H
#include <stdbool.h>

#define RB_MAX_MODULES 32

typedef struct {
    char id[48], name[64], version[32], author[48], desc[200], dir[256];
    bool disabled, removing, updating;
} rb_module;

typedef struct {
    char id[48], name[64], version[32], author[48], desc[200], icon[16], dir[256], source[32];
    int api;
} rb_addon;

/* key=value lookup in a .prop file; 0 if found */
int rb_prop_get(const char *path, const char *key, char *out, int len);

/* Magisk modules in dir, by name; -1 if dir cannot be read (e.g. /data still locked) */
int rb_magisk_list(const char *dir, rb_module *m, int max);

/* Add-ons in dir (folders with an addon.prop), by name, appended at a[n..]; returns the new count.
 * source: where they came from, shown to the user ("Built in", "SD card"). */
int rb_addon_list(const char *dir, const char *source, rb_addon *a, int n, int max);

/* First line of a small file (a /sys value), trimmed; 0 on success */
int rb_read_line(const char *path, char *out, int len);

#endif
