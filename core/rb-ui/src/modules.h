/* modules.h: Magisk modules, read-only.
 *
 * Magisk modules: one folder each under /data/adb/modules (the model's magisk_modules key), described by
 * module.prop (id, name, version, author, description). Magisk's own flag files say what happens on the next
 * boot: "disable" (off), "remove" (deleted), "update" (new version waiting). Switching and removing a module
 * is creating or deleting those flag files: rbd's job, like every other change.
 *
 * rb-ui shows them (Home -> Modules) only once Magisk is installed. */
#ifndef RB_MODULES_H
#define RB_MODULES_H
#include <stdbool.h>

#define RB_MAX_MODULES 32

typedef struct {
    char id[48], name[64], version[32], author[48], desc[200], dir[256];
    bool disabled, removing, updating;
} rb_module;

/* key=value lookup in a .prop file; 0 if found */
int rb_prop_get(const char *path, const char *key, char *out, int len);

/* Magisk modules in dir, by name; -1 if dir cannot be read (e.g. /data still locked) */
int rb_magisk_list(const char *dir, rb_module *m, int max);

/* First line of a small file (a /sys value), trimmed; 0 on success */
int rb_read_line(const char *path, char *out, int len);

#endif
