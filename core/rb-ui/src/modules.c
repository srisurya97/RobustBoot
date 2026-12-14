/* modules.c: Magisk modules and RobustBoot add-ons, read-only (see modules.h) */
#include "modules.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static void trim(char *s) {
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r' || s[n - 1] == ' ' || s[n - 1] == '\t')) s[--n] = 0;
}

int rb_prop_get(const char *path, const char *key, char *out, int len) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[512];
    size_t kl = strlen(key);
    int rc = -1;
    while (fgets(line, sizeof line, f)) {
        if (!strncmp(line, key, kl) && line[kl] == '=') {
            trim(line);
            snprintf(out, len, "%s", line + kl + 1);
            rc = 0;
            break;
        }
    }
    fclose(f);
    return rc;
}

int rb_read_line(const char *path, char *out, int len) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char *ok = fgets(out, len, f);
    fclose(f);
    if (!ok) return -1;
    trim(out);
    return 0;
}

static bool exists(const char *dir, const char *name) {
    char p[320];
    snprintf(p, sizeof p, "%s/%s", dir, name);
    return access(p, F_OK) == 0;
}

static int by_module_name(const void *a, const void *b) {
    return strcasecmp(((const rb_module *)a)->name, ((const rb_module *)b)->name);
}

int rb_magisk_list(const char *dir, rb_module *m, int max) {
    DIR *d = opendir(dir);
    if (!d) return -1;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (e->d_name[0] == '.') continue;
        rb_module *x = &m[n];
        memset(x, 0, sizeof *x);
        snprintf(x->dir, sizeof x->dir, "%s/%s", dir, e->d_name);
        char prop[320];
        snprintf(prop, sizeof prop, "%s/module.prop", x->dir);
        if (rb_prop_get(prop, "id", x->id, sizeof x->id)) continue;   /* not a module */
        if (rb_prop_get(prop, "name", x->name, sizeof x->name)) snprintf(x->name, sizeof x->name, "%s", x->id);
        rb_prop_get(prop, "version", x->version, sizeof x->version);
        rb_prop_get(prop, "author", x->author, sizeof x->author);
        rb_prop_get(prop, "description", x->desc, sizeof x->desc);
        x->disabled = exists(x->dir, "disable");
        x->removing = exists(x->dir, "remove");
        x->updating = exists(x->dir, "update");
        n++;
    }
    closedir(d);
    qsort(m, n, sizeof *m, by_module_name);
    return n;
}

static int by_addon_name(const void *a, const void *b) {
    return strcasecmp(((const rb_addon *)a)->name, ((const rb_addon *)b)->name);
}

int rb_addon_list(const char *dir, const char *source, rb_addon *a, int n, int max) {
    DIR *d = opendir(dir);
    if (!d) return n;
    int first = n;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (e->d_name[0] == '.') continue;
        rb_addon *x = &a[n];
        memset(x, 0, sizeof *x);
        snprintf(x->dir, sizeof x->dir, "%s/%s", dir, e->d_name);
        char prop[320], api[8] = "";
        snprintf(prop, sizeof prop, "%s/addon.prop", x->dir);
        if (rb_prop_get(prop, "id", x->id, sizeof x->id)) continue;   /* not an add-on */
        if (rb_prop_get(prop, "name", x->name, sizeof x->name)) snprintf(x->name, sizeof x->name, "%s", x->id);
        rb_prop_get(prop, "version", x->version, sizeof x->version);
        rb_prop_get(prop, "author", x->author, sizeof x->author);
        rb_prop_get(prop, "description", x->desc, sizeof x->desc);
        rb_prop_get(prop, "icon", x->icon, sizeof x->icon);
        rb_prop_get(prop, "api", api, sizeof api);
        x->api = atoi(api);
        snprintf(x->source, sizeof x->source, "%s", source);
        n++;
    }
    closedir(d);
    qsort(a + first, n - first, sizeof *a, by_addon_name);
    return n;
}
