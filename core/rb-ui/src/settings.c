#include "settings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

/* Values are kept as text: rb-do.sh writes some (boot_default, os_name) into the same file. Every change reads the
 * file again first, so a value another program wrote in the meantime is kept. */
#define MAX_SETTINGS 48
static struct { char key[32]; char val[96]; } S[MAX_SETTINGS];
static int ns;
static char file[256];

static void load(void) {
    if (!file[0]) return;
    ns = 0;
    FILE *f = fopen(file, "r");
    char line[160];
    while (f && fgets(line, sizeof line, f) && ns < MAX_SETTINGS) {
        line[strcspn(line, "\n")] = 0;
        char *eq = strchr(line, '=');
        if (!eq || eq == line || eq - line >= (int)sizeof S[0].key) continue;
        *eq = 0;
        int i = 0;
        while (i < ns && strcmp(S[i].key, line)) i++;   /* a key written twice: the last one wins */
        if (i == ns) ns++;
        snprintf(S[i].key, sizeof S[i].key, "%s", line);
        snprintf(S[i].val, sizeof S[i].val, "%s", eq + 1);
    }
    if (f) fclose(f);
}

void rb_settings_open(const char *path) {
    ns = 0;
    file[0] = 0;
    if (path) snprintf(file, sizeof file, "%s", path);
    load();
}

const char *rb_setting_str(const char *key, const char *def) {
    for (int i = 0; i < ns; i++) if (!strcmp(S[i].key, key)) return S[i].val;
    return def;
}

int rb_setting_int(const char *key, int def) {
    const char *v = rb_setting_str(key, NULL);
    return v && *v ? atoi(v) : def;
}

void rb_setting_set_str(const char *key, const char *val) {
    load();
    int i = 0;
    while (i < ns && strcmp(S[i].key, key)) i++;
    if (i == ns) {
        if (ns == MAX_SETTINGS) return;
        snprintf(S[ns++].key, sizeof S[0].key, "%s", key);
    }
    snprintf(S[i].val, sizeof S[i].val, "%s", val);
    if (!file[0]) return;
    /* the folder may not exist yet; write a new file and rename it over the old one, so a power cut leaves one of
     * the two whole */
    char dir[256], tmp[300];
    snprintf(dir, sizeof dir, "%s", file);
    char *sl = strrchr(dir, '/');
    if (sl) { *sl = 0; mkdir(dir, 0700); }
    snprintf(tmp, sizeof tmp, "%s.new", file);
    FILE *f = fopen(tmp, "w");
    if (!f) { fprintf(stderr, "rb-ui: cannot save settings to %s\n", file); return; }
    for (int k = 0; k < ns; k++) fprintf(f, "%s=%s\n", S[k].key, S[k].val);
    if (fclose(f) == 0) rename(tmp, file);
}

void rb_setting_set_int(const char *key, int val) {
    char v[16];
    snprintf(v, sizeof v, "%d", val);
    rb_setting_set_str(key, v);
}
