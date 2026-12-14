#include "model.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RB_MAX_KV 128
static char keys[RB_MAX_KV][48];
static char vals[RB_MAX_KV][160];
static int nkv;

static void trim_nl(char *s) {
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r')) s[--n] = 0;
}

int rb_model_load(rb_model *m, const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    char line[256];
    m->nparts = 0;
    nkv = 0;
    while (fgets(line, sizeof line, f)) {
        trim_nl(line);
        if (!line[0] || line[0] == '#') continue;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        const char *k = line, *v = eq + 1;
        if (!strcmp(k, "part")) {
            if (m->nparts >= RB_MAX_PARTS) continue;
            rb_part *p = &m->parts[m->nparts];
            char cls[24] = "normal";
            unsigned long long b = 0;
            if (sscanf(v, "%39s %llu %23s", p->name, &b, cls) < 2) continue;
            p->bytes = b;
            p->cls = !strcmp(cls, "protected") ? RB_PART_PROTECTED
                   : !strcmp(cls, "identity")  ? RB_PART_IDENTITY
                   : !strcmp(cls, "skip")      ? RB_PART_SKIP : RB_PART_NORMAL;
            m->nparts++;
        } else if (nkv < RB_MAX_KV) {
            snprintf(keys[nkv], sizeof keys[0], "%s", k);
            snprintf(vals[nkv], sizeof vals[0], "%s", v);
            nkv++;
        }
    }
    fclose(f);
    return 0;
}

const char *rb_get(const char *key, const char *fallback) {
    for (int i = 0; i < nkv; i++)
        if (!strcmp(keys[i], key)) return vals[i];
    return fallback;
}

const char *rb_get_n(const char *key, int n) {
    for (int i = 0; i < nkv; i++)
        if (!strcmp(keys[i], key) && n-- == 0) return vals[i];
    return NULL;
}

int rb_get_int(const char *key, int fallback) {
    const char *v = rb_get(key, NULL);
    return v ? atoi(v) : fallback;
}

void rb_human_size(uint64_t b, char *out, int len) {
    const char *u[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    double v = (double)b;
    int i = 0;
    while (v >= 1024 && i < 4) { v /= 1024; i++; }
    if (i == 0 || v >= 100) snprintf(out, len, "%.0f %s", v, u[i]);
    else snprintf(out, len, "%.1f %s", v, u[i]);
}
