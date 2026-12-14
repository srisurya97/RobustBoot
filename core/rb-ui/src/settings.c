#include "settings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define MAX_SETTINGS 32
static struct { char key[32]; int val; } S[MAX_SETTINGS];
static int ns;
static char file[256];

void rb_settings_open(const char *path) {
    ns = 0;
    file[0] = 0;
    if (!path) return;
    snprintf(file, sizeof file, "%s", path);
    FILE *f = fopen(file, "r");
    char line[128];
    while (f && fgets(line, sizeof line, f) && ns < MAX_SETTINGS)
        if (sscanf(line, "%31[^=]=%d", S[ns].key, &S[ns].val) == 2) ns++;
    if (f) fclose(f);
}

int rb_setting_int(const char *key, int def) {
    for (int i = 0; i < ns; i++) if (!strcmp(S[i].key, key)) return S[i].val;
    return def;
}

void rb_setting_set_int(const char *key, int val) {
    int i = 0;
    while (i < ns && strcmp(S[i].key, key)) i++;
    if (i == ns) {
        if (ns == MAX_SETTINGS) return;
        snprintf(S[ns++].key, sizeof S[0].key, "%s", key);
    }
    S[i].val = val;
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
    for (int k = 0; k < ns; k++) fprintf(f, "%s=%d\n", S[k].key, S[k].val);
    if (fclose(f) == 0) rename(tmp, file);
}
