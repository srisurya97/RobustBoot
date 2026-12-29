/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Plugins: a program with a screen of its own (docs/design/ADDONS.md) ----------
 * There is no list of them in here: each folder with an addon.prop is one, and is listed under plugins on Home.
 * It draws into a file in memory, this screen shows that and hands it the touches; both speak in lines through two pipes.
 * Leaving the screen only hides it: it goes on (a download), and the status row of every screen says how far it is.
 * It runs locked in (core/rb-addon) and from a copy in memory that was checked (rb-addon.sh); its folder for downloads is /downloads to it.
 *   to it:   touch <x> <y> <0|1>, go <words>, type <field> <words>, back, hide, show, release, place <the folder's name>, downloads /downloads, shown, quit
 *   from it: frame <0|1> (which of the two pictures in the file; the other is free once we say shown), ask <words>, edit <field> <1: hidden> <words>, loads <n> <percent> <name>, saved <right|wrong|unknown> <path>,
 *            released, where <0|1>, keep <0|1>, report (collect everything for finding a fault, into its /report), home; and from rb-addon: closed, opened <0|1> */
#define AO_OWN "/cache/robustboot/addons"            /* RobustBoot's own place: there without a card, and it stays when data or caches are wiped */
#define AO_ON_STORAGE "RobustBoot/addons"            /* or in this folder of a storage */
#define AO_SIDE 4                                    /* its frame uses the screen's whole width */
#define AO_IN 3
#define AO_BOX_H (H - NAVBAR_H - ROW_TOP - STATUS_H - 8)
typedef struct {
    char id[40], name[40], desc[96], version[24], author[40], rights[120];
    char dir[300];               /* where it is installed */
    char once[512];              /* a folder chosen for its downloads, not kept for later ones yet */
    int answer;                  /* of rb-addon, about that folder: 0 none yet, 1 closed or not there, 2 open */
    pid_t pid;
    int in, out, w, h, vw, vh;   /* the screen it was started for, and its own part of that */
    uint8_t *px;
    lv_image_dsc_t img;
    char buf[8192]; size_t have;
    int loads, percent, saved;
    bool hidden, released, wrong, due, there, off;
    char field[16];
    lv_timer_t *timer;
} addon;
#define AO_MAX 24
static addon AO[AO_MAX];     /* a place stays its plugin's as long as that is installed or running */
static addon *ao_on;         /* the one on the plugin screen */
static addon *ao_pick;       /* a folder for this one's downloads is being chosen in Files */
static bool ao_pick_once;    /* it is asked for one file: "keep" says whether for the next ones too */
static int ao_pick_back;
static lv_obj_t *ao_view, *ao_pane, *ao_ta;
static bool on_screen(const addon *x) { return current == SCR_ADDON && x == ao_on; }
static const char *ao_file(const addon *x, const char *end) { static char f[80]; snprintf(f, sizeof f, "/tmp/rb-addon-%s.%s", x->id, end); return f; }

static addon *addon_place(const char *id) {
    for (int i = 0; i < AO_MAX; i++) if (!strcmp(AO[i].id, id)) return &AO[i];
    for (int i = 0; i < AO_MAX; i++) if (!AO[i].id[0]) { AO[i] = (addon){.in = -1, .out = -1}; snprintf(AO[i].id, sizeof AO[i].id, "%s", id); return &AO[i]; }
    return NULL;
}
static bool id_ok(const char *id) {   /* docs/design/ADDONS.md: a letter, then letters, digits, "-" */
    size_t n = strlen(id);
    return n >= 2 && n <= 32 && id[0] >= 'a' && id[0] <= 'z' && strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789-") == n;
}
static int by_name(const void *a, const void *b) { return strcasecmp((*(addon *const *)a)->name, (*(addon *const *)b)->name); }
static void addon_read_one(const char *root) {
    DIR *d = opendir(root);
    for (struct dirent *e; d && (e = readdir(d));) {
        char f[400], l[300];
        if (!id_ok(e->d_name)) continue;
        snprintf(f, sizeof f, "%s/%s/addon.prop", root, e->d_name);
        FILE *in = fopen(f, "r");
        if (!in) continue;
        addon *x = addon_place(e->d_name);
        if (!x || x->there) { fclose(in); continue; }   /* the same one in two places: the first counts */
        x->name[0] = x->desc[0] = x->version[0] = x->author[0] = x->rights[0] = 0;
        while (fgets(l, sizeof l, in)) {
            l[strcspn(l, "\r\n")] = 0;
            const struct { const char *k; char *to; size_t n; } K[] = {{"name=", x->name, sizeof x->name}, {"description=", x->desc, sizeof x->desc},
                {"version=", x->version, sizeof x->version}, {"author=", x->author, sizeof x->author}, {"rights=", x->rights, sizeof x->rights}};
            for (size_t i = 0; i < sizeof K / sizeof *K; i++) if (!strncmp(l, K[i].k, strlen(K[i].k)) && !K[i].to[0]) snprintf(K[i].to, K[i].n, "%s", l + strlen(K[i].k));
        }
        fclose(in);
        snprintf(x->dir, sizeof x->dir, "%s/%s", root, e->d_name);
        snprintf(f, sizeof f, "%s/disable", x->dir);
        x->off = !access(f, F_OK);
        x->there = x->name[0] != 0;
    }
    if (d) closedir(d);
}
/* the installed plugins by name (all: also those switched off): what lies in the folders, nothing is known beforehand */
static int addons_load(addon **out, bool all) {
    int n = 0;
    for (int i = 0; i < AO_MAX; i++) AO[i].there = false;
    if (!live) {
        char l[200], *save, *w;
        snprintf(l, sizeof l, "%s", rb_get("demo_addons", ""));
        for (w = strtok_r(l, ",", &save); w; w = strtok_r(NULL, ",", &save)) {   /* name:what it does */
            char *d = strchr(w, ':');
            if (d) *d++ = 0;
            addon *x = addon_place(w);
            if (!x) break;
            snprintf(x->name, sizeof x->name, "%s", w); snprintf(x->desc, sizeof x->desc, "%s", d ? d : "");
            snprintf(x->version, sizeof x->version, "0.1"); snprintf(x->author, sizeof x->author, "srisurya");
            snprintf(x->rights, sizeof x->rights, "screen,network,downloads,background");
            snprintf(x->dir, sizeof x->dir, AO_OWN "/%s", w);
            x->there = true;
        }
    } else {
        rb_storage st[RB_MAX_STORAGE];
        int k = rb_storage_load(st, RB_MAX_STORAGE);
        addon_read_one(AO_OWN);
        for (int i = 0; i < k; i++) {
            char root[300];
            if (!st[i].mounted || !strcmp(st[i].kind, "data") || !strcmp(st[i].kind, "pc")) continue;
            snprintf(root, sizeof root, "%s/" AO_ON_STORAGE, st[i].path);
            addon_read_one(root);
        }
    }
    for (int i = 0; i < AO_MAX; i++) {
        if (!AO[i].there && !AO[i].pid && &AO[i] != ao_on && &AO[i] != ao_pick) AO[i].id[0] = 0;
        if (AO[i].id[0] && (AO[i].there || AO[i].pid) && (all || !AO[i].off)) out[n++] = &AO[i];
    }
    qsort(out, (size_t)n, sizeof *out, by_name);
    return n;
}
static bool may(const addon *x, const char *right) {
    size_t n = strlen(right);
    for (const char *p = x->rights; (p = strstr(p, right)); p += n) if ((p == x->rights || p[-1] == ',') && (!p[n] || p[n] == ',')) return true;
    return false;
}
static void addon_say(addon *x, const char *w) {
    char l[4600];
    int n = snprintf(l, sizeof l, "%s\n", w);
    if (x->in < 0 || n >= (int)sizeof l) return;
    if (write(x->in, l, (size_t)n) != n) fprintf(stderr, "rb-ui: plugin %s does not listen\n", x->id);
}
/* while one with "network" runs, nothing on the phone itself reaches adb's port: adb asks for no key */
static void addon_guard(void) {
    static bool on;
    bool need = false;
    for (int i = 0; i < AO_MAX; i++) need |= AO[i].pid && may(&AO[i], "network");
    if (need != on) rb_adb_guard(on = need);
}
static void addon_gone(addon *x) {
    if (!x->pid) return;
    kill(x->pid, SIGTERM);   /* rb-addon ends all of it */
    int i = 0;
    while (i++ < 100 && !waitpid(x->pid, NULL, WNOHANG)) usleep(10000);
    if (i > 100) { kill(x->pid, SIGKILL); waitpid(x->pid, NULL, 0); }
    addon_guard();
    close(x->in); close(x->out);
    if (ao_view && x == ao_on) lv_image_set_src(ao_view, NULL);
    lv_image_cache_drop(&x->img);
    if (x->px) munmap(x->px, x->img.data_size * 2ul);
    unlink(ao_file(x, "frame"));
    x->once[0] = 0;
    x->pid = 0; x->in = x->out = -1; x->px = NULL; x->have = 0; x->loads = x->saved = 0; x->wrong = false;
}
/* where its downloads go: what the user chose; else "Download" on the SD card, a USB drive, or the internal storage when it is open.
 * words: how that is called on the screens ("SD card, Download") */
static const rb_storage *stor_of(const char *path) {
    const rb_storage *b = NULL;
    for (int k = 0; k < nstor; k++) {
        size_t n = strlen(STOR[k].path);
        if (STOR[k].mounted && strcmp(STOR[k].kind, "pc") && !strncmp(path, STOR[k].path, n) && (!path[n] || path[n] == '/') && (!b || n >= strlen(b->path))) b = &STOR[k];
    }
    return b;
}
static bool folder_there(const char *path) { struct stat st; return path[0] == '/' && !stat(path, &st) && S_ISDIR(st.st_mode) && stor_of(path); }
static bool addon_folder(const addon *x, char *out, size_t n, char *words, size_t wn) {
    char key[64];
    bool ok = false;
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    snprintf(key, sizeof key, "addon_%s_folder", x->id);
    if (!live) { snprintf(out, n, "/sdcard1/Download"); snprintf(words, wn, "SD card, Download"); return true; }
    snprintf(out, n, "%s", x->once);
    if (!(ok = folder_there(out))) { snprintf(out, n, "%s", rb_setting_str(key, "")); ok = folder_there(out); }
    static const char *const order[3] = {"sd", "usb", "internal"};
    for (int o = 0; !ok && o < 3; o++)
        for (int k = 0; !ok && k < nstor; k++) {
            if (!STOR[k].mounted || strcmp(STOR[k].kind, order[o])) continue;
            snprintf(out, n, "%s/Download", STOR[k].path);
            ok = !mkdir(out, 0775) || errno == EEXIST;
        }
    const rb_storage *st = ok ? stor_of(out) : NULL;
    const char *rel = st ? out + strlen(st->path) : "";
    while (*rel == '/') rel++;
    snprintf(words, wn, "%s%s%s", st ? st->name : "", *rel ? ", " : "", rel);
    return st != NULL;
}
static void addon_word(addon *x, char *l);
static void folder_pick(addon *x, int back, bool once);
static void addon_read(addon *x) {
    while (x->pid) {
        ssize_t n = read(x->out, x->buf + x->have, sizeof x->buf - 1 - x->have);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
        if (n <= 0) {   /* it ended */
            addon_gone(x);
            if (on_screen(x) || current == SCR_ADDON_INFO || current == SCR_ADDONS) lv_async_call(go_now, (void *)(intptr_t)current);
            return;
        }
        x->have += (size_t)n;
        for (char *nl; x->pid && (nl = memchr(x->buf, '\n', x->have));) {
            *nl = 0;
            addon_word(x, x->buf);
            if (!x->pid) return;
            x->have -= (size_t)(nl + 1 - x->buf);
            memmove(x->buf, nl + 1, x->have);
        }
        if (x->have == sizeof x->buf - 1) x->have = 0;
    }
}
/* before a storage is changed under it, or a restart: it closes its files, a download can go on later */
static void addon_freeze(const addon *x, bool on) {   /* without the right "background" it stands still while another screen is shown */
    char f[120];
    snprintf(f, sizeof f, "/sys/fs/cgroup/rb-addon-%s/cgroup.freeze", x->id);
    int fd = open(f, O_WRONLY | O_CLOEXEC);
    if (fd >= 0) { if (write(fd, on ? "1" : "0", 1) < 0) {} close(fd); }
}
static bool addon_ask(addon *x, int sig) {   /* rb-addon: /downloads away (SIGUSR1), or there again (SIGUSR2) */
    x->answer = 0;
    if (!x->pid || !may(x, "downloads") || kill(x->pid, sig)) return false;
    for (int i = 0; i < 200 && x->pid && !x->answer; i++) { addon_read(x); if (!x->answer) usleep(10000); }
    return x->answer == 2;
}
static void folder_note(const addon *x, const char *path) {
    FILE *f = fopen(ao_file(x, "folder"), "w");
    if (f) { fprintf(f, "%s\n", path); fclose(f); }
}
/* the folder as it is chosen now, given to the running one */
static void addon_folder_give(addon *x) {
    char p[600], w[200], l[300];
    if (!x->pid || !may(x, "downloads")) return;
    addon_ask(x, SIGUSR1);
    bool ok = addon_folder(x, p, sizeof p, w, sizeof w);
    folder_note(x, ok ? p : "");
    if (!ok || !addon_ask(x, SIGUSR2)) return;
    snprintf(l, sizeof l, "place %.79s", w);
    addon_say(x, l);
    addon_say(x, "downloads /downloads");
}
/* rb-report.sh for the plugin with the right "report", in a group of its own: ended with all it started, it closes what it opened */
static pid_t report_pid;
static bool report_runs(void) {
    if (report_pid && waitpid(report_pid, NULL, WNOHANG)) {   /* ended: a last word is written for it when it could not (killed, no memory) */
        char l[400], e[8] = "";
        FILE *f = fopen("/tmp/rb-report/status", "a+");
        report_pid = 0;
        while (f && fgets(l, sizeof l, f)) snprintf(e, sizeof e, "%.7s", l);
        if (f && strcmp(e, "done\n") && strcmp(e, "stopped") && strncmp(e, "fail ", 5)) fputs("fail The collector was ended before it was finished.\n", f);
        if (f) fclose(f);
    }
    return report_pid;
}
static void report_start(void) {
    if (!live || report_runs()) return;
    if (!(report_pid = fork())) {
        setsid();
        int z = open("/dev/null", O_RDWR);
        dup2(z, 0); dup2(z, 1); dup2(z, 2);
        if (syscall(436, 3, ~0u, 0)) for (int i = 3; i < 1024; i++) close(i);
        signal(SIGPIPE, SIG_DFL);
        if (nice(5) == -1) {}
        execl("/system/bin/sh", "sh", "/system/bin/rb-report.sh", (char *)NULL);
        _exit(127);
    }
    if (report_pid < 0) report_pid = 0;
}
static void report_stop(void) {
    if (!report_runs()) return;
    kill(-report_pid, SIGTERM);
    for (int i = 0; i < 500 && report_runs(); i++) usleep(10000);
    if (report_pid) kill(-report_pid, SIGKILL);
}
static void addon_let_go(addon *x, bool end) {
    if (may(x, "report")) report_stop();
    if (!x->pid) return;
    if (!may(x, "background")) addon_freeze(x, false);
    x->released = false;
    addon_say(x, "release");
    for (int i = 0; i < 300 && x->pid && !x->released; i++) { addon_read(x); if (!x->released) usleep(10000); }
    if (!x->released) fprintf(stderr, "rb-ui: plugin %s did not let go: ended\n", x->id);
    if (end || !x->released) addon_gone(x);
    else addon_ask(x, SIGUSR1);
}
static void addon_release(bool end) { for (int i = 0; i < AO_MAX; i++) addon_let_go(&AO[i], end); }
static addon *loading(void) { for (int i = 0; i < AO_MAX; i++) if (AO[i].pid && AO[i].loads > 0) return &AO[i]; return NULL; }
/* is a download running? then the plugin screen is that one's (the restart screen leads there) */
static bool addon_loading(void) { addon *x = loading(); if (x) ao_on = x; return x; }
/* before a job of rb-do.sh; those that only read files or work on others beside it do not disturb it */
static void addon_before_op(const char *cmd) {
    static const char *const beside[] = {"backup", "copy-list", "move-list", "delete-list", "delete-file", "rename-file", "extract", "zip", "checksum",
                                         "addon", "addon-add", "mount", "mount-storage", "unlock-data", "unlock-files", "fastbootd", "rename-item", "delete-snapshot"};
    const char *a = strchr(cmd, '\'');
    if (!a) return;
    for (size_t i = 0; i < sizeof beside / sizeof *beside; i++) { size_t n = strlen(beside[i]); if (!strncmp(a + 1, beside[i], n) && a[1 + n] == '\'') return; }
    addon_release(false);
}

/* ---- the keyboard, over the plugin's lower part ---- */
static void ao_pane_gone(lv_event_t *e) { (void)e; ao_pane = ao_ta = NULL; }
static void ao_pane_close(void) { if (ao_pane) lv_obj_delete_async(ao_pane); ao_pane = ao_ta = NULL; }
static void ao_enter_cb(lv_event_t *e) {
    (void)e;
    addon *x = ao_on;
    if (!ao_ta || !x) return;
    static char w[4400];
    if (x->field[0]) snprintf(w, sizeof w, "type %s %s", x->field, lv_textarea_get_text(ao_ta));
    else snprintf(w, sizeof w, "go %s", lv_textarea_get_text(ao_ta));
    addon_say(x, w);
    memset(w, 0, sizeof w);   /* it may be a password */
    ao_pane_close();
}
static void ao_clear_cb(lv_event_t *e) { (void)e; if (ao_ta) lv_textarea_set_text(ao_ta, ""); }
static void ao_type(const char *was, bool secret) {
    ao_pane_close();
    lv_obj_t *s = lv_screen_active(), *p = ao_pane = column(box(s, C_BG, 0), 10);
    lv_obj_set_floating(p, true);
    lv_obj_add_event_cb(p, ao_pane_gone, LV_EVENT_DELETE, NULL);
    lv_obj_set_size(p, W, LV_MIN(700, H));
    lv_obj_set_pos(p, -lv_obj_get_style_pad_left(s, 0), H - LV_MIN(700, H) - lv_obj_get_style_pad_top(s, 0));
    lv_obj_set_style_pad_all(p, 14, 0);
    lv_obj_set_clickable(p, true);
    lv_obj_t *r = row(p, 12);
    ao_ta = field(r);
    lv_obj_set_size(ao_ta, 1, 96);
    lv_obj_set_flex_grow(ao_ta, 1);
    lv_textarea_set_one_line(ao_ta, true);
    lv_textarea_set_password_mode(ao_ta, secret);
    lv_textarea_set_max_length(ao_ta, 4000);
    lv_textarea_set_text(ao_ta, was);
    lv_obj_add_event_cb(ao_ta, ao_enter_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(small_button(r, LV_SYMBOL_CLOSE, C_TEXT), ao_clear_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *kb = keyboard_bare(p, 1, 6, 10);
    lv_obj_set_flex_grow(kb, 1);
    lv_obj_add_event_cb(kb, kb_shift_once, LV_EVENT_VALUE_CHANGED, NULL);
    lv_keyboard_set_textarea(kb, ao_ta);
    lv_obj_add_state(ao_ta, LV_STATE_FOCUSED);
}

static void addon_word(addon *x, char *l) {
    char *a = strchr(l, ' ');
    a = a ? a + 1 : l + strlen(l);
    if (!strncmp(l, "frame ", 6)) {
        x->img.data = x->px + (*a == '1' ? x->img.data_size : 0);
        if (ao_view && x == ao_on) { x->due = true; lv_image_cache_drop(&x->img); lv_obj_invalidate(ao_view); } else addon_say(x, "shown"); }
    else if (!strncmp(l, "ask ", 4) || !strcmp(l, "ask")) { x->field[0] = 0; if (on_screen(x)) ao_type(a, false); }
    else if (!strncmp(l, "edit ", 5)) {
        int kind = 0, at = 0;
        if (on_screen(x) && sscanf(a, "%15s %d%n", x->field, &kind, &at) == 2) ao_type(a + at + (a[at] == ' '), kind == 1);
    } else if (!strncmp(l, "loads ", 6)) { x->percent = -1; x->loads = 0; sscanf(a, "%d %d", &x->loads, &x->percent); sb_update(NULL); }
    else if (!strncmp(l, "saved ", 6)) { x->saved++; if (!strncmp(a, "wrong", 5)) x->wrong = true; sb_update(NULL); }
    else if (!strncmp(l, "released", 8)) { x->released = true; x->loads = 0; }
    else if (!strcmp(l, "closed")) x->answer = 1;
    else if (!strncmp(l, "opened ", 7)) x->answer = *a == '1' ? 2 : 1;
    else if (!strncmp(l, "where", 5)) { if (on_screen(x) && may(x, "downloads")) folder_pick(x, SCR_ADDON, *a == '1'); }
    else if (!strncmp(l, "keep ", 5) && x->once[0]) {   /* the folder chosen for one file: for the next ones too? */
        if (*a == '1') { char key[64]; snprintf(key, sizeof key, "addon_%s_folder", x->id); rb_setting_set_str(key, x->once); x->once[0] = 0; }
        else { x->once[0] = 0; addon_folder_give(x); }
    }
    else if (!strcmp(l, "report")) { if (may(x, "report")) report_start(); }
    else if (!strncmp(l, "home", 4)) { if (on_screen(x)) lv_async_call(nav_home_do, NULL); }
}
static void addon_tick(lv_timer_t *t) {
    addon *x = lv_timer_get_user_data(t);
    report_runs();
    bool shown = on_screen(x) && !rb_ui_dark();
    if (!x->pid) { lv_timer_delete(t); x->timer = NULL; return; }
    if (shown == x->hidden) {
        x->hidden = !shown;
        if (shown && x->released) { x->released = false; addon_folder_give(x); }
        if (shown && !may(x, "background")) addon_freeze(x, false);
        addon_say(x, shown ? "show" : "hide");
        if (!shown && !may(x, "background")) addon_freeze(x, true);
        lv_timer_set_period(t, shown ? 8 : 200);
    }
    addon_read(x);
    if (shown && x->due) lv_refr_now(NULL);   /* at once: it waits for this before it draws on */
}
/* its picture is on the screen: it may draw the next one into the same memory */
static void ao_shown_cb(lv_event_t *e) { (void)e; addon *x = ao_on; if (x && x->due) { x->due = false; addon_say(x, "shown"); } }
static bool addon_start(addon *x) {
    static bool told;
    if (!told) { told = true; lv_display_add_event_cb(lv_display_get_default(), ao_shown_cb, LV_EVENT_REFR_READY, NULL); }
    int a[2], b[2];
    char size[24], acc[12], folder[600] = "", words[200] = "", frame[80], note[80];
    if (x->pid || !x->there || x->off) return x->pid != 0;
    snprintf(frame, sizeof frame, "%s", ao_file(x, "frame"));
    snprintf(note, sizeof note, "%s", ao_file(x, "folder"));
    x->w = W; x->h = H;
    x->vw = W - 2 * AO_SIDE - 2 * AO_IN; x->vh = AO_BOX_H - 2 * AO_IN;
    size_t n = (size_t)x->vw * (size_t)x->vh * 4;
    unlink(frame);
    int fd = open(frame, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    void *px = ftruncate(fd, (off_t)n * 2) ? MAP_FAILED : mmap(NULL, n * 2, PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (px == MAP_FAILED) return false;
    if (pipe2(a, O_CLOEXEC)) { munmap(px, n * 2); return false; }
    if (pipe2(b, O_CLOEXEC)) { munmap(px, n * 2); close(a[0]); close(a[1]); return false; }
    snprintf(size, sizeof size, "%dx%d", x->vw, x->vh);
    snprintf(acc, sizeof acc, "%06x", (unsigned)C_ACCENT & 0xffffff);
    /* checked once more and locked in by rb-addon.sh; what follows the folder file is for the plugin */
    char *argv[24] = {"sh", "/system/bin/rb-addon.sh", "start", x->dir, frame, note, "--paced", "--framed", "--size", size, "--accent", acc};
    int k = 12;
    if (TH.white) argv[k++] = "--white";
    if (may(x, "downloads")) {
        if (addon_folder(x, folder, sizeof folder, words, sizeof words)) { argv[k++] = "--place"; argv[k++] = words; }
        folder_note(x, folder);
    }
    signal(SIGPIPE, SIG_IGN);
    if (!(x->pid = fork())) {
        char *env[] = {"PATH=/rb/bin:/system/bin", NULL};
        int log = open(ao_file(x, "log"), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        dup2(a[0], 0); dup2(b[1], 1); dup2(log < 0 ? b[1] : log, 2);
        if (syscall(436, 3, ~0u, 0)) for (int i = 3; i < 1024; i++) close(i);   /* close_range: nothing of ours stays open in it */
        signal(SIGPIPE, SIG_DFL);
        if (nice(3) == -1) {}
        execve("/system/bin/sh", argv, env);
        _exit(127);
    }
    close(a[0]); close(b[1]);
    if (x->pid < 0) { x->pid = 0; close(a[1]); close(b[0]); munmap(px, n * 2); return false; }
    x->in = a[1]; x->out = b[0]; x->px = px;
    fcntl(x->in, F_SETFL, O_NONBLOCK); fcntl(x->out, F_SETFL, O_NONBLOCK);
    x->img = (lv_image_dsc_t){.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_XRGB8888, .w = (uint32_t)x->vw, .h = (uint32_t)x->vh, .stride = (uint32_t)x->vw * 4},
                              .data_size = (uint32_t)n, .data = px};
    x->hidden = x->released = false;
    addon_guard();
    x->timer = lv_timer_create(addon_tick, 8, x);
    return true;
}
static void ao_touch_cb(lv_event_t *e) {
    static lv_point_t was;
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t p;
    char w[48];
    addon *x = ao_on;
    if (!x) return;
    if (ao_pane) { if (c == LV_EVENT_PRESSED) { ao_pane_close(); was.x = -1; } return; }   /* beside the keyboard: it goes */
    lv_indev_get_point(lv_indev_active(), &p);
    if (was.x == -1 && c != LV_EVENT_PRESSED) return;
    if (c == LV_EVENT_PRESSING && p.x == was.x && p.y == was.y) return;
    was = p;
    lv_area_t at;
    lv_obj_get_coords(ao_view, &at);
    snprintf(w, sizeof w, "touch %d %d %d", (int)(p.x - at.x1), (int)(p.y - at.y1), c == LV_EVENT_PRESSED || c == LV_EVENT_PRESSING);
    addon_say(x, w);
}
static void ao_view_gone(lv_event_t *e) { if (lv_event_get_target(e) == ao_view) ao_view = NULL; }
static lv_obj_t *build_addon(void) {
    screen_back = SCR_HOME;
    addon *all[AO_MAX];
    if (!ao_on && addons_load(all, false)) ao_on = all[0];   /* (previews) */
    addon *x = ao_on;
    if (!x) return scroll_screen("plugin", SCR_HOME);
    if (x->pid && (x->w != W || x->h != H)) addon_let_go(x, true);   /* the phone was turned: it starts anew for that width */
    if (live && !x->pid) { addons_load(all, false); addon_start(x); }
    if (!x->pid) {
        lv_obj_t *s = scroll_screen_as_is(x->name, SCR_HOME), *c = card(s);
        text(c, "It has ended", F_BIG, C_TEXT);
        wrap_text(c, "It could not start, or it stopped by itself.", F_SMALL, C_MUTED);
        on_tap(button(c, LV_SYMBOL_REFRESH "  start again", C_ACCENT, 0xffffff, 72), SCR_ADDON);
        if (live) log_card(s, ao_file(x, "log"), 0, 8, NULL);
        return s;
    }
    x->saved = 0; x->wrong = false;
    lv_obj_t *s = screen_base();
    column(s, 8);
    lv_obj_set_scrollable(s, false);
    status_bar_as_is(s, x->name, SCR_HOME);
    lv_obj_t *f = box(s, C_BG, R_TILE + 4);
    lv_obj_set_size(f, W - 2 * AO_SIDE, AO_BOX_H);
    lv_obj_set_style_translate_x(f, AO_SIDE - PAD, 0);
    lv_obj_set_style_border_width(f, 2, 0);
    lv_obj_set_style_border_color(f, lv_color_hex(C_LINE), 0);
    ao_view = lv_image_create(f);
    lv_image_set_src(ao_view, &x->img);
    lv_obj_center(ao_view);
    lv_obj_set_clickable(ao_view, true);
    lv_obj_set_scrollable(ao_view, false);
    for (int i = 0; i < 4; i++) lv_obj_add_event_cb(ao_view, ao_touch_cb, (lv_event_code_t[]){LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST}[i], NULL);
    lv_obj_add_event_cb(ao_view, ao_view_gone, LV_EVENT_DELETE, NULL);
    return s;
}
/* the bar's Back: the keyboard goes first, then the plugin's own steps; on its first one it says home */
static bool addon_back(void) {
    addon *x = ao_on;
    if (current != SCR_ADDON || !x || !x->pid) return false;
    if (ao_pane) ao_pane_close(); else addon_say(x, "back");
    return true;
}
/* the status row's word about them: "" when there is nothing to say */
static addon *telling(void) {
    addon *x = loading();
    for (int i = 0; !x && i < AO_MAX; i++) if (AO[i].pid && AO[i].saved) x = &AO[i];
    return x;
}
static void addon_state(char *out, size_t n) {
    addon *x = telling();
    *out = 0;
    if (!x) return;
    if (x->loads > 0 && x->percent >= 0) snprintf(out, n, LV_SYMBOL_DOWNLOAD " %d%%", x->percent);
    else snprintf(out, n, "%s", x->loads > 0 ? LV_SYMBOL_DOWNLOAD : x->wrong ? LV_SYMBOL_DOWNLOAD " " LV_SYMBOL_WARNING : LV_SYMBOL_DOWNLOAD " " LV_SYMBOL_OK);
}
static void addon_open_cb(lv_event_t *e) {   /* its open button, or the status row's word (no plugin named: the one that tells something) */
    if (stray_tap()) return;
    addon *x = lv_event_get_user_data(e);
    if (!x && !(x = telling())) return;
    ao_on = x;
    lv_async_call(go_now, (void *)(intptr_t)SCR_ADDON);
}
static void addon_info_cb(lv_event_t *e);
static lv_obj_t *build_addons(void);

/* ---- a folder for its downloads, chosen in Files ---- */
static void folder_pick(addon *x, int back, bool once) {
    char p[600], w[200];
    ao_pick = x; ao_pick_back = back; ao_pick_once = once;
    if (addon_folder(x, p, sizeof p, w, sizeof w)) {   /* begins where it is now */
        const rb_storage *st = stor_of(p);
        cwd_stor = (int)(st - STOR); open_stor = -1; open_entry = -1; sel_entry = -1;
        snprintf(cwd, sizeof cwd, "%s", p);
    }
    lv_async_call(go_now, (void *)(intptr_t)SCR_FILES);
}
static void pick_done_cb(lv_event_t *e) {
    addon *x = ao_pick;
    char key[64];
    ao_pick = NULL;
    if (x && lv_event_get_user_data(e) && live && folder_there(cwd) && !strchr(cwd, '\n')) {
        snprintf(key, sizeof key, "addon_%s_folder", x->id);
        if (ao_pick_once) snprintf(x->once, sizeof x->once, "%s", cwd);
        else { x->once[0] = 0; rb_setting_set_str(key, cwd); }
        addon_folder_give(x);
    }
    lv_async_call(go_now, (void *)(intptr_t)(x ? ao_pick_back : SCR_FILES));
}
static bool pick_card(lv_obj_t *s) {
    if (!ao_pick) return false;
    lv_obj_t *c = card(s), *r;
    char t[100];
    snprintf(t, sizeof t, "%s: a folder for downloads", ao_pick->name);
    wrap_text(c, t, F_ROW, C_TEXT);
    wrap_text(c, "Open the storage and folder you want, or make a new one.", F_SMALL, C_MUTED);
    r = row(c, 12);
    for (int i = 0; i < 2; i++) {
        lv_obj_t *b = button(r, i ? "use this folder" : "cancel", i ? C_ACCENT : C_CARD2, i ? 0xffffff : C_TEXT, 72);
        lv_obj_set_width(b, 1);
        lv_obj_set_flex_grow(b, i ? 2 : 1);
        lv_obj_add_event_cb(b, pick_done_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
    return true;
}

/* ---- what a zip or a folder says it is (rb-addon.sh look): asked once, until the file changes ---- */
typedef struct { char id[40], name[40], version[24], author[40], description[200], rights[120], signature[8], signer[80], no[200]; long code; uint64_t size; } ao_what;
static bool addon_look(const char *path, ao_what *w) {
    static char was[800];
    static ao_what held;
    static bool is;
    char f[700], now[800];
    struct stat st;
    snprintf(f, sizeof f, "%s/addon.prop", path);
    if (stat(f, &st) && stat(path, &st)) return false;
    snprintf(now, sizeof now, "%s|%lld|%lld", path, (long long)st.st_size, (long long)st.st_mtime);
    if (strcmp(was, now)) {
        snprintf(was, sizeof was, "%s", now);
        memset(&held, 0, sizeof held);
        char cmd[1600] = "sh /system/bin/rb-addon.sh look", l[300];
        sh_arg(cmd, sizeof cmd, path);
        FILE *p = popen(cmd, "r");
        while (p && fgets(l, sizeof l, p)) {
            l[strcspn(l, "\n")] = 0;
            char *v = strchr(l, '=');
            if (!v) continue;
            *v++ = 0;
            const struct { const char *k; char *to; size_t n; } K[] = {{"id", held.id, sizeof held.id}, {"name", held.name, sizeof held.name}, {"version", held.version, sizeof held.version},
                {"author", held.author, sizeof held.author}, {"description", held.description, sizeof held.description}, {"rights", held.rights, sizeof held.rights},
                {"signature", held.signature, sizeof held.signature}, {"signer", held.signer, sizeof held.signer}, {"no", held.no, sizeof held.no}};
            for (size_t i = 0; i < sizeof K / sizeof *K; i++) if (!strcmp(l, K[i].k)) snprintf(K[i].to, K[i].n, "%s", v);
            if (!strcmp(l, "size")) held.size = strtoull(v, NULL, 10);
            if (!strcmp(l, "versionCode")) held.code = atol(v);
        }
        is = p && pclose(p) == 0;
    }
    *w = held;
    return is;
}
static void demo_what(ao_what *w) {
    *w = (ao_what){.id = "browser", .name = "RobustBrowserLite", .version = "0.1", .author = "srisurya", .description = "pages and downloads", .rights = "screen,network,downloads,background",
                   .signature = "signed", .signer = "RobustBoot plugins", .code = 1, .size = 2600000};
}
/* its rights in words; what no plugin ever gets */
static void rights_card(lv_obj_t *s, const char *rights) {
    static const char *const R[][3] = {{"network", LV_SYMBOL_WIFI, "Connect to the internet"}, {"downloads", LV_SYMBOL_DOWNLOAD, "Save downloads to the folder you choose"},
                                       {"background", LV_SYMBOL_REFRESH, "Keep running in the background"},
                                       {"report", LV_SYMBOL_EYE_OPEN, "Read a report about this phone"}};
    addon y = {0};
    snprintf(y.rights, sizeof y.rights, "%s", rights);
    lv_obj_t *c = card(s);
    section(c, "PERMISSIONS");
    for (size_t i = 0; i < sizeof R / sizeof *R; i++) {
        if (!may(&y, R[i][0])) continue;
        lv_obj_t *r = row(c, 16);
        lv_obj_set_width(text(r, R[i][1], F_ROW, C_ACCENT), 38);
        text(r, R[i][2], F_ROW, C_TEXT);
    }
    wrap_text(c, "Runs in a sandbox. It cannot access your other files, partitions, passwords or RobustBoot itself.", F_SMALL, C_MUTED);
}
static void signed_row(lv_obj_t *c, const ao_what *w) {
    char t[160];
    bool ok = !strcmp(w->signature, "signed"), bad = !strcmp(w->signature, "bad");
    if (ok) snprintf(t, sizeof t, "signed by %s", w->signer);
    else snprintf(t, sizeof t, "%s", bad ? "its signature does not fit" : !strcmp(w->signature, "other") ? "signed, but RobustBoot does not know by whom" : "not signed: nobody says who made it");
    lv_obj_t *r = row(c, 14);
    text(r, ok ? LV_SYMBOL_OK : LV_SYMBOL_WARNING, F_ROW, ok ? C_GREEN : bad ? C_RED : C_AMBER);
    lv_obj_t *l = wrap_text(r, t, F_SMALL, ok ? C_GREEN : bad ? C_RED : C_AMBER);
    lv_obj_set_width(l, 1);
    lv_obj_set_flex_grow(l, 1);
}

/* ---- adding one: Install, when the chosen zip is a plugin ---- */
static char add_zip[700], add_to[300];
static addon *ao_page;       /* whose page is open */
static addon *installed(const char *id) {
    addon *all[AO_MAX];
    int n = addons_load(all, true);
    for (int i = 0; i < n; i++) if (!strcmp(all[i]->id, id) && all[i]->there) return all[i];
    return NULL;
}
static void add_go_cb(lv_event_t *e) {
    (void)e;
    ao_what w;
    if (!live || !addon_look(add_zip, &w)) return;
    addon *x = installed(w.id);
    if (x) addon_let_go(x, true);
    if (!x) x = addon_place(w.id);
    if (!x) return;
    ao_page = x;
    op_run(SCR_ADDON_INFO, "addon-add", add_zip, add_to, NULL);
    op_quick = true;
}
static void add_place_cb(lv_event_t *e) {
    int k = (int)(intptr_t)lv_event_get_user_data(e);
    if (k < 0) snprintf(add_to, sizeof add_to, AO_OWN);
    else if (k < nstor) snprintf(add_to, sizeof add_to, "%s/" AO_ON_STORAGE, STOR[k].path);
    lv_async_call(go_now, (void *)(intptr_t)current);
}
static bool addon_zip_now(void) {   /* is the zip chosen in Files one? */
    ao_what w;
    if (!live) return rb_get("demo_addon_zip", NULL) != NULL;
    const rb_entry *e = chosen("zip");
    if (!e) return false;
    snprintf(add_zip, sizeof add_zip, "%s/%s", cwd, e->name);
    return addon_look(add_zip, &w);
}
static lv_obj_t *build_addon_add(void) {
    lv_obj_t *s = scroll_screen("plugin", SCR_FILES), *c = card(s);
    ao_what w;
    char t[300], z[32];
    static char for_zip[700];
    if (live) addon_look(add_zip, &w); else demo_what(&w);
    addon *x = installed(w.id);
    text_as_is(c, w.name, F_HEAD, C_TEXT);
    if (w.description[0]) wrap_text_as_is(c, w.description, F_ROW, C_TEXT);
    rb_human_size(w.size, z, sizeof z);
    snprintf(t, sizeof t, "version %s%s%s, %s", w.version, w.author[0] ? ", by " : "", w.author, z);
    wrap_text(c, t, F_SMALL, C_MUTED);
    signed_row(c, &w);
    if (w.no[0]) {
        lv_obj_t *b = card(s);
        lv_obj_set_style_border_color(b, lv_color_hex(C_RED), 0);
        text(b, "it cannot be added", F_BIG, C_RED);
        wrap_text(b, w.no, F_ROW, C_TEXT);
        if (side_chosen()) lv_obj_add_event_cb(button(s, LV_SYMBOL_CLOSE "  cancel", C_CARD, C_TEXT, 76), side_cancel_cb, LV_EVENT_CLICKED, NULL);
        return s;
    }
    rights_card(s, w.rights);
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    if (x) { snprintf(add_to, sizeof add_to, "%s", x->dir); char *sl = strrchr(add_to, '/'); if (sl) *sl = 0; }
    else {   /* RobustBoot's own place when it is small beside what is free there; else the first storage with room */
        struct statvfs v;
        uint64_t left = live ? (!statvfs("/cache/robustboot", &v) ? (uint64_t)v.f_bavail * v.f_frsize : 0) : 145u << 20;
        bool own = left > w.size * 2 + (32u << 20);
        if (strcmp(for_zip, add_zip) || !add_to[0]) {
            snprintf(for_zip, sizeof for_zip, "%s", add_zip);
            snprintf(add_to, sizeof add_to, AO_OWN);
            static const char *const order[3] = {"sd", "internal", "usb"};
            for (int o = 0; !own && o < 3; o++) for (int k = 0; k < nstor; k++)
                if (STOR[k].mounted && !strcmp(STOR[k].kind, order[o]) && STOR[k].avail > w.size + (1u << 20)) { snprintf(add_to, sizeof add_to, "%s/" AO_ON_STORAGE, STOR[k].path); own = true; break; }
        }
        lv_obj_t *p = card(s);
        section(p, "WHERE IT IS KEPT");
        for (int k = -1; k < nstor; k++) {
            char to[300], sub[120];
            if (k >= 0 && (!STOR[k].mounted || !strcmp(STOR[k].kind, "pc") || !strcmp(STOR[k].kind, "data"))) continue;
            if (k < 0) snprintf(to, sizeof to, AO_OWN); else snprintf(to, sizeof to, "%s/" AO_ON_STORAGE, STOR[k].path);
            rb_human_size(k < 0 ? left : STOR[k].avail, z, sizeof z);
            snprintf(sub, sizeof sub, "%s free, %s", z, k < 0 ? "always there" : !strcmp(STOR[k].kind, "internal") ? "only while the files are unlocked" : "only while it is in the phone");
            lv_obj_t *r = list_row(row(p, 18));
            radio(r, !strcmp(to, add_to));
            lv_obj_t *col = column(box(r, C_CARD, 0), 0);
            lv_obj_set_size(col, 1, LV_SIZE_CONTENT);
            lv_obj_set_flex_grow(col, 1);
            text(col, k < 0 ? "RobustBoot's own folder" : STOR[k].name, F_ROW, C_TEXT);
            wrap_text(col, sub, F_SMALL, C_MUTED);
            lv_obj_set_clickable(r, true);
            mark_control(r);
            lv_obj_add_event_cb(r, add_place_cb, LV_EVENT_CLICKED, (void *)(intptr_t)k);
        }
        wrap_text(p, "Only files are added. No partition is changed.", F_SMALL, C_MUTED);
    }
    if (x && x->pid && x->loads > 0) wrap_text(s, "Its download stops for this; it can go on afterwards.", F_SMALL, C_AMBER);
    if (!x) snprintf(t, sizeof t, LV_SYMBOL_PLUS "  add it");
    else if (!strcmp(x->version, w.version)) snprintf(t, sizeof t, LV_SYMBOL_REFRESH "  add %s again", w.version);
    else snprintf(t, sizeof t, LV_SYMBOL_REFRESH "  change %s to %s", x->version, w.version);
    lv_obj_add_event_cb(button(s, t, C_ACCENT, 0xffffff, 88), add_go_cb, LV_EVENT_CLICKED, NULL);
    if (side_chosen()) lv_obj_add_event_cb(button(s, LV_SYMBOL_CLOSE "  cancel", C_CARD, C_TEXT, 76), side_cancel_cb, LV_EVENT_CLICKED, NULL);   /* the computer waits for an answer */
    return s;
}

/* ---- a plugin's page: open, where its downloads go, on or off, remove ---- */
static addon *rm_armed;
static void addon_info_cb(lv_event_t *e) {
    if (stray_tap()) return;
    ao_page = lv_event_get_user_data(e);
    rm_armed = NULL;
    lv_async_call(go_now, (void *)(intptr_t)SCR_ADDON_INFO);
}
static void addon_stop_cb(lv_event_t *e) {
    addon_let_go(lv_event_get_user_data(e), true);
    lv_async_call(go_now, (void *)(intptr_t)current);   /* the button is "open" again */
}
static void addon_sw_cb(lv_event_t *e) {
    addon *x = lv_event_get_user_data(e);
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    if (!live) return;
    if (!on) addon_let_go(x, true);
    op_run(current, "addon", x->dir, on ? "on" : "off", NULL);
    op_quick = true;
}
static void addon_rm_cb(lv_event_t *e) {
    addon *x = lv_event_get_user_data(e);
    if (rm_armed != x) { rm_armed = x; lv_async_call(go_now, (void *)(intptr_t)current); return; }
    rm_armed = NULL;
    if (!live) return;
    char key[64];
    snprintf(key, sizeof key, "addon_%s_folder", x->id);
    addon_let_go(x, true);
    rb_setting_set_str(key, "");
    if (ao_on == x) ao_on = NULL;
    ao_page = NULL;
    op_run(SCR_ADDONS, "addon", x->dir, "remove", NULL);
    op_quick = true;
}
static void addon_where_cb(lv_event_t *e) { folder_pick(lv_event_get_user_data(e), SCR_ADDON_INFO, false); }
static void where_kept(const addon *x, char *out, size_t n) {
    const rb_storage *st = strncmp(x->dir, AO_OWN "/", sizeof AO_OWN) ? stor_of(x->dir) : NULL;
    snprintf(out, n, "%s", st ? st->name : "RobustBoot's own folder");
}
static lv_obj_t *build_addon_info(void) {
    addon *all[AO_MAX], *x = ao_page;
    int n = addons_load(all, true);
    if (!live && !x && n) x = ao_page = all[0];
    if (!x || !x->there) return build_addons();
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    char t[300], z[200], p[600];
    ao_what w;
    if (live) addon_look(x->dir, &w); else demo_what(&w);
    lv_obj_t *s = scroll_screen_as_is(x->name, SCR_ADDONS), *c = card(s);
    if (x->desc[0]) wrap_text_as_is(c, x->desc, F_BIG, C_TEXT);
    rb_human_size(w.size, z, sizeof z);
    snprintf(t, sizeof t, "version %s%s%s, %s", x->version, x->author[0] ? ", by " : "", x->author, z);
    wrap_text(c, t, F_SMALL, C_MUTED);
    signed_row(c, &w);
    if (w.no[0]) wrap_text(c, w.no, F_SMALL, C_RED);
    if (!x->off && !w.no[0]) {
        if (x->pid) {   /* it runs: to its screen, or end it */
            lv_obj_t *two = row(s, 14);
            for (int i = 0; i < 2; i++) {
                lv_obj_t *b = button(two, i ? "show" : LV_SYMBOL_STOP "  stop", i ? C_ACCENT : C_CARD2, i ? 0xffffff : C_TEXT, 88);
                lv_obj_set_width(b, 1);
                lv_obj_set_flex_grow(b, 1);
                lv_obj_add_event_cb(b, i ? addon_open_cb : addon_stop_cb, LV_EVENT_CLICKED, x);
            }
        } else lv_obj_add_event_cb(button(s, LV_SYMBOL_PLAY "  open", C_ACCENT, 0xffffff, 88), addon_open_cb, LV_EVENT_CLICKED, x);
        if (x->pid && x->loads > 0) wrap_text(s, "A download is running. Stopping pauses it; it can continue later.", F_SMALL, C_MUTED);
    }
    lv_obj_t *o = card(s);
    lv_obj_t *r = toggle_row(o, "enabled", x->off ? "Off: it cannot be opened" : "It can be opened", !x->off);
    lv_obj_add_event_cb(lv_obj_get_child(r, -1), addon_sw_cb, LV_EVENT_VALUE_CHANGED, x);
    if (may(x, "downloads")) {
        bool ok = addon_folder(x, p, sizeof p, z, sizeof z);
        lv_obj_t *b = action_row(o, LV_SYMBOL_DIRECTORY, C_ACCENT, "downloads go into", "", "change", C_TEXT, -1);
        label_to(lv_obj_get_child(lv_obj_get_child(lv_obj_get_parent(b), 1), 1), ok ? z : "no storage is there");
        lv_obj_add_event_cb(b, addon_where_cb, LV_EVENT_CLICKED, x);
    }
    where_kept(x, z, sizeof z);
    snprintf(t, sizeof t, "kept in: %s", z);
    lv_obj_t *l = text(list_row(row(o, 14)), t, F_SMALL, C_MUTED);
    lv_obj_set_flex_grow(l, 1);
    rights_card(s, x->rights);
    bool armed = rm_armed == x;
    if (armed) wrap_text(s, "Its files go. What you downloaded stays.", F_SMALL, C_MUTED);
    lv_obj_add_event_cb(button(s, armed ? LV_SYMBOL_TRASH "  tap again to remove it" : LV_SYMBOL_TRASH "  remove", armed ? C_RED : C_CARD, armed ? 0xffffff : C_RED, 88), addon_rm_cb, LV_EVENT_CLICKED, x);
    return s;
}

/* ---- all of them ---- */
static lv_obj_t *build_addons(void) {
    lv_obj_t *s = scroll_screen("plugins", SCR_HOME);
    addon *all[AO_MAX];
    int n = addons_load(all, true);
    char t[200];
    rm_armed = NULL;
    lv_obj_t *c = card(s);
    if (!n) {
        text(c, "none yet", F_BIG, C_TEXT);
        wrap_text(c, "A plugin gives RobustBoot something new, such as a browser. It is one zip: copy it to the SD card or send it from a computer, then add it here.", F_SMALL, C_MUTED);
    }
    for (int i = 0; i < n; i++) {
        addon *x = all[i];
        lv_obj_t *r = list_row(row(c, 18));
        text(r, RB_SYMBOL_ADDON, F_BIG, x->off ? C_MUTED : C_ACCENT);
        lv_obj_t *col = column(box(r, C_CARD, 0), 0);
        lv_obj_set_size(col, 1, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(col, 1);
        text_as_is(col, x->name, F_ROW, x->off ? C_MUTED : C_TEXT);
        snprintf(t, sizeof t, "version %s%s", x->version, x->off ? ", off" : x->pid ? ", running" : "");
        wrap_text(col, t, F_SMALL, C_MUTED);
        if (!x->off) lv_obj_add_event_cb(small_button(r, x->pid ? "stop" : "open", x->pid ? C_TEXT : C_ACCENT), x->pid ? addon_stop_cb : addon_open_cb, LV_EVENT_CLICKED, x);
        text(r, LV_SYMBOL_RIGHT, F_ROW, C_MUTED);   /* the rest of the row: its page */
        lv_obj_set_clickable(r, true);
        mark_control(r);
        lv_obj_add_event_cb(r, addon_info_cb, LV_EVENT_CLICKED, x);
    }
    on_tap(button(s, LV_SYMBOL_PLUS "  add one", C_ACCENT, 0xffffff, 88), SCR_INSTALL_FROM);
    return s;
}
static void addons_word(char *out, size_t n) {
    addon *all[AO_MAX];
    int k = addons_load(all, true);
    if (k) snprintf(out, n, "%d installed", k); else snprintf(out, n, "none yet, a browser for example");
}
