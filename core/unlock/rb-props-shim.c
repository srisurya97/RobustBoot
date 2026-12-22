/* rb-props-shim: Android system properties without Android's init, for the unlock chroot (LD_PRELOAD).
 * Reads name=value lines from $RB_PROPS (default /tmp/rb-props); a set is kept in memory and in that file, so the
 * vendor's daemons see each other's (qseecomd sets vendor.sys.listeners.registered, the Keymaster library waits for
 * it). Only bionic's public property calls are replaced; nothing here talks to a real property service. */
#include <dlfcn.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <unistd.h>

#define PROP_VALUE_MAX 92
typedef struct prop_info { char name[128]; char value[PROP_VALUE_MAX]; } prop_info;
static prop_info found[64];
static int nfound;

static const char *file(void) { const char *f = getenv("RB_PROPS"); return f ? f : "/tmp/rb-props"; }
static int lookup2(const char *name, char *value);
static int lookup(const char *name, char *value) {
    int r = lookup2(name, value);
    if (getenv("RB_PROPS_TRACE")) dprintf(2, "[prop] %s = %s\n", name, r ? value : "(none)");
    return r;
}
static int lookup2(const char *name, char *value) {   /* the newest line for name wins */
    FILE *f = fopen(file(), "re");
    if (!f) return 0;
    char line[256];
    size_t n = strlen(name);
    int got = 0;
    while (fgets(line, sizeof line, f))
        if (!strncmp(line, name, n) && line[n] == '=') {
            char *v = line + n + 1;
            v[strcspn(v, "\n")] = 0;
            snprintf(value, PROP_VALUE_MAX, "%s", v);
            got = 1;
        }
    fclose(f);
    return got;
}
/* Props we don't define fall through to bionic's real property area (RTLD_NEXT), so the vendor's Keymaster/QSEE
 * see ro.hardware, ro.boot.*, ro.vndk.version and the rest exactly as they do under a normal boot. Only the names
 * present in $RB_PROPS are overridden here. prop_info handles we return point into found[]; a handle from the real
 * find() does not, so the read hooks route by whether the pointer lies inside found[]. */
static int ours(const prop_info *pi) { return pi >= found && pi < found + 64; }
static void *real(const char *sym) { return dlsym(RTLD_NEXT, sym); }

int __system_property_get(const char *name, char *value) {
    value[0] = 0;
    if (lookup(name, value)) return (int)strlen(value);
    int (*r)(const char *, char *) = real("__system_property_get");
    return r ? r(name, value) : 0;
}
const prop_info *__system_property_find(const char *name) {
    char v[PROP_VALUE_MAX];
    if (lookup(name, v)) {
        for (int i = 0; i < nfound; i++) if (!strcmp(found[i].name, name)) return &found[i];
        if (nfound == 64) return NULL;
        snprintf(found[nfound].name, sizeof found[nfound].name, "%s", name);
        return &found[nfound++];
    }
    const prop_info *(*r)(const char *) = real("__system_property_find");
    return r ? r(name) : NULL;
}
void __system_property_read_callback(const prop_info *pi, void (*cb)(void *, const char *, const char *, uint32_t),
                                     void *cookie) {
    if (ours(pi)) {
        char v[PROP_VALUE_MAX] = "";
        lookup(pi->name, v);
        cb(cookie, pi->name, v, 0);
        return;
    }
    void (*r)(const prop_info *, void (*)(void *, const char *, const char *, uint32_t), void *) =
        real("__system_property_read_callback");
    if (r) r(pi, cb, cookie);
}
int __system_property_read(const prop_info *pi, char *name, char *value) {
    if (ours(pi)) {
        if (name) strcpy(name, pi->name);
        value[0] = 0;
        lookup(pi->name, value);
        return (int)strlen(value);
    }
    int (*r)(const prop_info *, char *, char *) = real("__system_property_read");
    return r ? r(pi, name, value) : 0;
}
int __system_property_set(const char *name, const char *value) {
    int fd = open(file(), O_WRONLY | O_APPEND | O_CREAT | O_CLOEXEC, 0644);
    if (fd < 0) return -1;
    flock(fd, LOCK_EX);
    dprintf(fd, "%s=%s\n", name, value);
    close(fd);
    return 0;
}

/* Android's log (liblog) to stderr: no logd runs in the chroot, and the vendor's messages say why a step failed */
#include <stdarg.h>
static void logline(int prio, const char *tag, const char *text) {
    if (prio < 3 && !getenv("RB_LOG_ALL")) return;   /* verbose and debug only on request */
    dprintf(2, "[%c %s] %s\n", "??VDIWEF"[prio & 7], tag ? tag : "", text ? text : "");
}
int __android_log_write(int prio, const char *tag, const char *text) { logline(prio, tag, text); return 1; }
int __android_log_buf_write(int buf, int prio, const char *tag, const char *text) { (void)buf; logline(prio, tag, text); return 1; }
int __android_log_vprint(int prio, const char *tag, const char *fmt, va_list ap) {
    char b[1024];
    vsnprintf(b, sizeof b, fmt, ap);
    logline(prio, tag, b);
    return 1;
}
int __android_log_print(int prio, const char *tag, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = __android_log_vprint(prio, tag, fmt, ap);
    va_end(ap);
    return r;
}
int __android_log_buf_print(int buf, int prio, const char *tag, const char *fmt, ...) {
    (void)buf;
    va_list ap;
    va_start(ap, fmt);
    int r = __android_log_vprint(prio, tag, fmt, ap);
    va_end(ap);
    return r;
}
