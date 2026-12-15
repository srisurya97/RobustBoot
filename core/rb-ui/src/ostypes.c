/* The system-type catalogue: one line per kind, fields separated by | (see core/recovery/os-types.conf) */
#include "ostypes.h"
#include <fnmatch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static rb_ostype T[16];
static int nt = -1;

static void fs_size(char *f, char *fs, size_t len, uint32_t *mib, uint32_t *x) {
    char *c = strchr(f, ':');
    if (c) *c++ = 0;
    snprintf(fs, len, "%s", f);
    if (!c) return;
    if (*c == 'x') { if (x) *x = (uint32_t)strtoul(c + 1, NULL, 10); }
    else *mib = (uint32_t)strtoul(c, NULL, 10);
}

int rb_ostypes(const rb_ostype **out) {
    if (nt < 0) {
        nt = 0;
        /* the recovery's copy; previews run with the source tree at /rb */
        FILE *f = fopen("/rb/os-types.conf", "r");
        if (!f) f = fopen("/rb/core/recovery/os-types.conf", "r");
        char l[400];
        while (f && nt < 16 && fgets(l, sizeof l, f)) {
            if (l[0] == '#' || l[0] == '\n') continue;
            l[strcspn(l, "\n")] = 0;
            char *fld[8] = {0};
            int n = 0;
            for (char *p = l, *s; n < 8 && (s = strsep(&p, "|"));) fld[n++] = s;
            if (n < 8) continue;
            rb_ostype *t = &T[nt];
            memset(t, 0, sizeof *t);
            snprintf(t->id, sizeof t->id, "%s", fld[0]);
            snprintf(t->name, sizeof t->name, "%s", fld[1]);
            t->by_file = !strncmp(fld[2], "file:", 5);
            snprintf(t->match, sizeof t->match, "%s", strchr(fld[2], ':') ? strchr(fld[2], ':') + 1 : fld[2]);
            fs_size(fld[3], t->sys_fs, sizeof t->sys_fs, &t->sys_mib, NULL);
            fs_size(fld[4], t->data_fs, sizeof t->data_fs, &t->data_mib, &t->data_x);
            fs_size(fld[5], t->meta_fs, sizeof t->meta_fs, &t->meta_mib, NULL);
            snprintf(t->installer, sizeof t->installer, "%s", fld[6]);
            nt++;
        }
        if (f) fclose(f);
    }
    if (out) *out = T;
    return nt;
}

int rb_ostype_id(const char *id) {
    for (int i = 0; i < rb_ostypes(NULL); i++) if (!strcmp(T[i].id, id)) return i;
    return -1;
}

int rb_ostype_of_name(const char *file) {
    for (int i = 0; i < rb_ostypes(NULL); i++) if (T[i].by_file && !fnmatch(T[i].match, file, 0)) return i;
    return -1;
}
