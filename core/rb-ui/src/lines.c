/* lines.c: a value from a small text file (see lines.h) */
#include "lines.h"
#include <stdio.h>
#include <string.h>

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
