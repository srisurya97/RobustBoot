/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Files: a text file page by page, what an archive holds, extract, zip, SHA-256 ----------
 * Reading only. A page is read when it is shown, so a file of any size opens at once. The text comes from the file itself,
 * from a compressed one (.gz .xz .bz2 .zst, as RobustBoot's own kernel logs are), or from an archive without unpacking it. */
static void op_run(int back, ...);
static void sh_arg(char *out, size_t len, const char *a);

enum { SRC_FILE, SRC_PACKED, SRC_MEMBER };
#define VIEW_PAGE 9000
static struct { int src; char path[700], member[400]; long at[400]; int page; int back; } vw;

static bool ends(const char *n, const char *e) { size_t a = strlen(n), b = strlen(e); return a > b && !strcasecmp(n + a - b, e); }
static const char *unpacker(const char *n) {   /* one compressed file; not an archive (.tar.gz) */
    if (ends(n, ".tar.gz") || ends(n, ".tar.xz") || ends(n, ".tar.bz2") || ends(n, ".tar.zst")) return NULL;
    return ends(n, ".gz") ? "busybox gunzip -c" : ends(n, ".xz") ? "xz -dc" : ends(n, ".bz2") ? "bzip2 -dc" : ends(n, ".zst") ? "zstd -dcq" : NULL;
}
static bool is_archive(const char *n) {
    static const char *const X[] = {".zip", ".apk", ".jar", ".tar", ".tgz", ".tar.gz", ".tar.xz", ".tar.bz2", ".tar.zst", ".7z", ".rar", ".iso", ".cpio"};
    for (size_t i = 0; i < sizeof X / sizeof *X; i++) if (ends(n, X[i])) return true;
    return false;
}
/* up to len - 1 bytes from byte <at> on; -1: it cannot be read */
static long view_read(long at, char *buf, size_t len) {
    long n = -1;
    if (vw.src == SRC_FILE) {
        int fd = open(vw.path, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) { n = pread(fd, buf, len - 1, at); close(fd); }
    } else {
        char cmd[2600];
        if (vw.src == SRC_PACKED) { const char *u = unpacker(vw.path); snprintf(cmd, sizeof cmd, "busybox timeout 20 %s", u ? u : "false"); sh_arg(cmd, sizeof cmd, vw.path); }
        else {
            snprintf(cmd, sizeof cmd, "busybox timeout 20 bsdtar -xOf"); sh_arg(cmd, sizeof cmd, vw.path); sh_arg(cmd, sizeof cmd, "--");
            char pat[820]; size_t k = 0;   /* bsdtar takes a pattern: its special characters are escaped */
            for (const char *c = vw.member; *c && k < sizeof pat - 2; c++) { if (strchr("*?[]\\", *c)) pat[k++] = '\\'; pat[k++] = *c; }
            pat[k] = 0; sh_arg(cmd, sizeof cmd, pat);
        }
        size_t l = strlen(cmd);
        snprintf(cmd + l, sizeof cmd - l, " 2>/dev/null | busybox tail -c +%ld | busybox head -c %zu", at + 1, len - 1);
        FILE *f = popen(cmd, "r");
        if (f) { n = (long)fread(buf, 1, len - 1, f); pclose(f); }
    }
    buf[n > 0 ? n : 0] = 0;
    return n;
}
static bool looks_text(const char *b, long n) {   /* no zero byte, hardly any control characters */
    int odd = 0;
    for (long i = 0; i < n; i++) { unsigned char c = (unsigned char)b[i]; if (!c) return false; if (c < 32 && !strchr("\n\r\t\f\033\b", c)) odd++; }
    return odd * 50 <= n;
}
static void view_open(int src, const char *path, const char *member, int back) {
    vw.src = src; vw.page = 0; vw.at[0] = 0; vw.back = back;
    snprintf(vw.path, sizeof vw.path, "%s", path);
    snprintf(vw.member, sizeof vw.member, "%s", member ? member : "");
}
static void view_turn(lv_event_t *e) {
    vw.page += (int)(intptr_t)lv_event_get_user_data(e);
    if (vw.page < 0) vw.page = 0;
    lv_async_call(go_now, (void *)(intptr_t)SCR_VIEW);
}
static lv_obj_t *build_view(void) {
    static char raw[VIEW_PAGE + 1], out[VIEW_PAGE * 2];
    lv_obj_t *s = scroll_screen("View", vw.back ? vw.back : SCR_FILES);
    const char *nm = vw.member[0] ? vw.member : vw.path, *sl = strrchr(nm, '/');
    lv_obj_t *c = card(s);
    if (!live) {   /* the preview has no files to read */
        snprintf(raw, sizeof raw, "%s", "# rb-notes.txt\nBackup before the update: done\nWi-Fi: joined\n\nA text file is shown page by page.\n");
        nm = "notes.txt"; sl = NULL;
    }
    wrap_text_as_is(c, OWN(sl && sl[1] ? sl + 1 : nm), &lv_font_montserrat_24, C_TEXT);
    long at = vw.at[vw.page], n = live ? view_read(at, raw, sizeof raw) : (long)strlen(raw);
    if (n < 0) { wrap_text(c, "It cannot be read.", &lv_font_montserrat_20, C_RED); return s; }
    if (!vw.page && n > 0 && !looks_text(raw, n)) { wrap_text(c, "This is not a text file.", &lv_font_montserrat_20, C_AMBER); return s; }
    if (!n) { wrap_text(c, vw.page ? "The end." : "It is empty.", &lv_font_montserrat_20, C_MUTED); }
    bool more = n == VIEW_PAGE;
    if (more) {   /* a page ends with a line, or at least not inside a character */
        long k = n;
        while (k > n / 2 && raw[k - 1] != '\n') k--;
        if (k <= n / 2) { k = n; while (k > 1 && ((unsigned char)raw[k - 1] & 0xC0) == 0x80) k--; if ((unsigned char)raw[k - 1] >= 0xC0) k--; }
        if (k > 0) n = k;
        raw[n] = 0;
    }
    size_t j = 0;   /* tabs as spaces, no carriage returns, no terminal colours */
    for (long i = 0; i < n && j < sizeof out - 5; i++) {
        if (raw[i] == '\t') { do out[j++] = ' '; while (j % 4 && j < sizeof out - 5); }
        else if (raw[i] == '\033' && raw[i + 1] == '[') { i += 2; while (i < n && !isalpha((unsigned char)raw[i])) i++; }
        else if ((unsigned char)raw[i] >= 32 || raw[i] == '\n') out[j++] = raw[i];
    }
    out[j] = 0;
    lv_obj_t *p = card(s);
    lv_obj_set_style_bg_color(p, lv_color_hex(0x0b0e13), 0);
    wrap_text_as_is(p, OWN(out), &rb_font_mono_18, C_TEXT);
    if (vw.page + 1 < (int)(sizeof vw.at / sizeof *vw.at)) vw.at[vw.page + 1] = at + n; else more = false;
    if (vw.page || more) {
        char t[40]; snprintf(t, sizeof t, "Page %d%s", vw.page + 1, more ? "" : ", the last");
        text(c, t, &lv_font_montserrat_20, C_MUTED);
        lv_obj_t *r = row(s, 12);
        if (vw.page) { lv_obj_t *b = button(r, LV_SYMBOL_LEFT "  Previous", C_CARD, C_TEXT, 76); lv_obj_set_flex_grow(b, 1); lv_obj_add_event_cb(b, view_turn, LV_EVENT_CLICKED, (void *)-1); }
        if (more) { lv_obj_t *b = button(r, "Next  " LV_SYMBOL_RIGHT, C_ACCENT, 0xffffff, 76); lv_obj_set_flex_grow(b, 1); lv_obj_add_event_cb(b, view_turn, LV_EVENT_CLICKED, (void *)1); }
    }
    return s;
}

/* ---- what an archive holds: names and sizes; a tap opens a text file in it ---- */
#define AR_MAX 300
static char ar_path[700];
static struct { char name[400]; uint64_t size; bool dir; } AR[AR_MAX];
static int nar;
static bool ar_more, ar_bad;
static void ar_load(void) {
    static char l[1200];
    char cmd[1600];
    nar = 0; ar_more = ar_bad = false;
    if (!live) {
        static const char *const D[] = {"META-INF/com/google/android/updater-script", "boot.img", "system.new.dat.br", "README.txt"};
        for (nar = 0; nar < 4; nar++) { snprintf(AR[nar].name, sizeof AR[0].name, "%s", D[nar]); AR[nar].size = 4096ull << (nar * 5); AR[nar].dir = false; }
        return;
    }
    snprintf(cmd, sizeof cmd, "busybox timeout 15 bsdtar -tvf"); sh_arg(cmd, sizeof cmd, ar_path);
    size_t n = strlen(cmd); snprintf(cmd + n, sizeof cmd - n, " 2>/dev/null");
    FILE *f = popen(cmd, "r");
    while (f && fgets(l, sizeof l, f)) {
        unsigned long long sz; int o = 0;   /* rights links owner group size month day time name */
        if (sscanf(l, "%*s %*s %*s %*s %llu %*s %*s %*s%n", &sz, &o) < 1 || !o || l[o] != ' ') continue;
        if (nar == AR_MAX) { ar_more = true; break; }
        char *nm = l + o + 1; nm[strcspn(nm, "\n")] = 0;
        char *ln = l[0] == 'l' ? strstr(nm, " -> ") : NULL; if (ln) *ln = 0;
        snprintf(AR[nar].name, sizeof AR[0].name, "%s", nm); AR[nar].size = sz; AR[nar].dir = l[0] == 'd'; nar++;
    }
    int r = f ? pclose(f) : -1;
    ar_bad = !nar || (r != 0 && !ar_more);
}
static void ar_open_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= nar) return;
    view_open(SRC_MEMBER, ar_path, AR[i].name, SCR_ARCHIVE);
    lv_async_call(go_now, (void *)(intptr_t)SCR_VIEW);
}
static void extract_cb(lv_event_t *e) { (void)e; op_run(SCR_FILES, "extract", ar_path, NULL); }
static lv_obj_t *build_archive(void) {
    lv_obj_t *s = scroll_screen("Contents", SCR_FILES);
    ar_load();
    lv_obj_t *c = card(s);
    const char *nm = strrchr(ar_path, '/');
    wrap_text_as_is(c, OWN(nm ? nm + 1 : live ? ar_path : "archive.zip"), &lv_font_montserrat_24, C_TEXT);
    char t[120], z[24];
    uint64_t sum = 0; int files = 0;
    for (int i = 0; i < nar; i++) { sum += AR[i].size; files += !AR[i].dir; }
    rb_human_size(sum, z, sizeof z);
    if (ar_more) snprintf(t, sizeof t, "The first %d items", nar);
    else snprintf(t, sizeof t, "%d file%s  " LV_SYMBOL_BULLET "  %s unpacked", files, files == 1 ? "" : "s", z);
    if (nar) text(c, t, &lv_font_montserrat_20, C_MUTED);
    if (ar_bad) wrap_text(c, nar ? "It could not be read to its end: damaged, or too slow to list." : "It cannot be read: damaged, locked with a password, or of an unknown kind.",
                          &lv_font_montserrat_20, C_AMBER);
    if (!nar) return s;
    lv_obj_add_event_cb(button(s, LV_SYMBOL_UPLOAD "  Extract to a new folder", C_ACCENT, 0xffffff, 76), extract_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *l = card(s);
    for (int i = 0; i < nar; i++) {
        lv_obj_t *r = row(l, 12);
        lv_obj_set_style_pad_ver(r, 8, 0);
        text(r, AR[i].dir ? LV_SYMBOL_DIRECTORY : LV_SYMBOL_FILE, &lv_font_montserrat_20, AR[i].dir ? C_ACCENT : C_MUTED);
        lv_obj_t *w = wrap_text_as_is(r, OWN(AR[i].name), &lv_font_montserrat_20, C_TEXT);
        lv_obj_set_flex_grow(w, 1); lv_obj_set_width(w, 1);
        if (AR[i].dir) continue;
        rb_human_size(AR[i].size, z, sizeof z); text(r, z, &lv_font_montserrat_20, C_MUTED);
        lv_obj_set_clickable(r, true); lv_obj_add_event_cb(r, ar_open_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    return s;
}

/* ---- the buttons for it on the sheet of a file ---- */
static void file_path(char *p, size_t n) { snprintf(p, n, "%s/%s", cwd, sel_entry >= 0 && sel_entry < nent ? ENT[sel_entry].name : ""); }
static void fm_view_cb(lv_event_t *e) {
    (void)e; char p[700]; file_path(p, sizeof p);
    view_open(unpacker(p) ? SRC_PACKED : SRC_FILE, p, NULL, SCR_FILES);
    lv_async_call(go_now, (void *)(intptr_t)SCR_VIEW);
}
static void fm_archive_cb(lv_event_t *e) { (void)e; file_path(ar_path, sizeof ar_path); lv_async_call(go_now, (void *)(intptr_t)SCR_ARCHIVE); }
static void fm_extract_cb(lv_event_t *e) { file_path(ar_path, sizeof ar_path); extract_cb(e); }
static void fm_zip_cb(lv_event_t *e) { (void)e; static char p[700]; file_path(p, sizeof p); op_run(SCR_FILES, "zip", p, NULL); }
static void fm_sum_cb(lv_event_t *e) { (void)e; static char p[700]; file_path(p, sizeof p); op_run(SCR_FILES, "checksum", p, NULL); }
static void fm_button(lv_obj_t *r, const char *t, lv_event_cb_t cb) {
    lv_obj_t *b = button(r, t, C_CARD, C_TEXT, 68);
    lv_obj_set_flex_grow(b, 1); lv_obj_set_width(b, 1);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
}
static void file_more(lv_obj_t *d, const rb_entry *e) {
    bool ar = !e->dir && is_archive(e->name), txt = false;
    if (!e->dir && !ar) {   /* text by its content, whatever its name */
        if (!live) txt = ends(e->name, ".txt");
        else if (unpacker(e->name)) txt = true;
        else {
            char p[700], b[2048]; file_path(p, sizeof p);
            int fd = open(p, O_RDONLY | O_CLOEXEC | O_NONBLOCK); ssize_t n = fd >= 0 ? read(fd, b, sizeof b) : 0; if (fd >= 0) close(fd);
            txt = n > 0 && looks_text(b, n);
        }
    }
    lv_obj_t *r = row(d, 12);
    if (ar) { fm_button(r, LV_SYMBOL_LIST " Contents", fm_archive_cb); fm_button(r, LV_SYMBOL_UPLOAD " Extract", fm_extract_cb); }
    if (txt) fm_button(r, LV_SYMBOL_EYE_OPEN " View", fm_view_cb);
    if (!ar) fm_button(r, LV_SYMBOL_SAVE " Zip", fm_zip_cb);
    if (!e->dir) fm_button(r, LV_SYMBOL_OK " SHA-256", fm_sum_cb);
}
