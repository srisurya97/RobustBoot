/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Restore: confirmation for an identity partition ---------- */

static void check_row(lv_obj_t *parent, const char *what, const char *detail) {
    lv_obj_t *r = row(parent, 14);
    lv_obj_set_flex_align(r, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    text(r, LV_SYMBOL_OK, &lv_font_montserrat_24, C_GREEN);
    lv_obj_t *col = column(box(r, C_CARD2, 0), 2);
    lv_obj_set_style_bg_opa(col, LV_OPA_TRANSP, 0);   /* sits on a card or a dialog alike */
    lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(col, 1);
    lv_obj_set_width(col, 1);
    text(col, what, &lv_font_montserrat_24, C_TEXT);
    wrap_text(col, detail, &lv_font_montserrat_20, C_MUTED);
}

static lv_obj_t *small_button(lv_obj_t *parent, const char *s, uint32_t fg);

/* Dangerous actions take a slide, not a tap */
static lv_obj_t *slide_to(lv_obj_t *parent, const char *label) {
    lv_obj_t *sl = lv_slider_create(parent);
    lv_obj_set_size(sl, LV_PCT(100), 76);
    lv_slider_set_range(sl, 0, 100);
    lv_slider_set_value(sl, 8, LV_ANIM_OFF);
    /* the track must differ from what is behind it: dark inside a dialog, card-coloured on a screen */
    bool on_screen = lv_obj_get_screen(parent) == parent;
    lv_obj_set_style_bg_color(sl, lv_color_hex(on_screen ? C_CARD2 : C_BG), LV_PART_MAIN);
    lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, LV_PART_MAIN);
    lv_obj_set_style_bg_color(sl, lv_color_hex(C_AMBER), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_hex(0xffffff), LV_PART_KNOB);
    lv_obj_set_style_radius(sl, 38, LV_PART_MAIN);
    lv_obj_set_style_radius(sl, 38, LV_PART_INDICATOR);
    lv_obj_set_style_pad_all(sl, -6, LV_PART_KNOB);   /* knob inside the track, not larger than it */
    char t[96];
    snprintf(t, sizeof t, "%s  " LV_SYMBOL_RIGHT, label);
    lv_obj_center(text(sl, t, &lv_font_montserrat_24, C_MUTED));
    return sl;
}

/* A slide pushed to the end runs fn; let go earlier and it springs back */
static void slide_released(lv_event_t *e) {
    lv_obj_t *sl = lv_event_get_target(e);
    void (*fn)(void) = (void (*)(void))lv_event_get_user_data(e);
    if (lv_slider_get_value(sl) >= 92) fn();
    else lv_slider_set_value(sl, 8, LV_ANIM_ON);
}
static void slide_do(lv_obj_t *sl, void (*fn)(void)) {
    lv_obj_add_event_cb(sl, slide_released, LV_EVENT_RELEASED, (void *)fn);
}

/* ---- A live log: the newest lines of a log file written from byte <from> on (this operation's part) ---- */
static long file_size(const char *path) { struct stat sb; return stat(path, &sb) ? 0 : (long)sb.st_size; }
static void log_tail(const char *path, long from, int lines, char *buf, size_t len) {
    buf[0] = 0;
    FILE *f = fopen(path, "r");
    if (!f) return;
    long size = file_size(path), at = from > size ? 0 : from;   /* a log that was emptied starts again at 0 */
    bool cut = size - at > (long)len - 1;
    if (cut) at = size - (long)len + 1;
    fseek(f, at, SEEK_SET);
    size_t n = fread(buf, 1, len - 1, f);
    fclose(f);
    buf[n] = 0;
    while (n && buf[n - 1] == '\n') buf[--n] = 0;
    char *p = buf + n;   /* back <lines> line starts from the end */
    for (int k = 0; p > buf; p--) if (p[-1] == '\n' && ++k == lines) break;
    if (p == buf && cut) { char *nl = strchr(buf, '\n'); if (nl) p = nl + 1; }   /* no half first line */
    memmove(buf, p, strlen(p) + 1);
}
static lv_obj_t *log_card(lv_obj_t *parent, const char *path, long from, int lines, lv_event_cb_t hide) {
    static char buf[6000];
    lv_obj_t *c = card(parent);
    lv_obj_set_style_bg_color(c, lv_color_hex(0x0b0e13), 0);
    lv_obj_t *h = row(c, 12);
    text(h, LV_SYMBOL_LIST "  Log", &lv_font_montserrat_24, C_TEXT);
    spacer(h);
    if (hide) lv_obj_add_event_cb(small_button(h, "Hide", C_MUTED), hide, LV_EVENT_CLICKED, NULL);
    log_tail(path, from, lines, buf, sizeof buf);
    wrap_text(c, buf[0] ? buf : "(nothing yet)", &lv_font_montserrat_16, C_MUTED);
    return c;
}

/* ---- Real actions: core/scripts/rb-do.sh runs one at a time; the Operation screen follows its progress ----
 * /tmp/rb-op.status: title / step / ok / fail / done lines; /tmp/rb-op.exit: its exit code once it has ended.
 * Afterwards the model is built again from the phone (rb-model.sh), so every screen shows what is there now. */
static int op_back = SCR_HOME;
/* what the progress screen offers when an install ends: the system to start now */
static bool op_was_install;
static char op_new_id[48], op_new_name[48];
static bool op_reloaded;
static long op_log_from;   /* where this operation's part of /tmp/rb-op.log starts */
static lv_timer_t *op_timer;
static char op_disk[24];
static uint64_t op_w0, op_wlast, op_bps;
static long op_tlast;
static time_t op_t0;
static void load_snapshots(void);
#define MODEL_LIVE "/tmp/rb-model.txt"
static void model_reload(void) {
    if (!live) return;
    if (system("sh /system/bin/rb-model.sh > /tmp/rb-model.new 2>/tmp/rb-model.err && mv /tmp/rb-model.new "
               MODEL_LIVE)) fprintf(stderr, "rb-ui: rb-model.sh failed\n");
    if (rb_model_load(M, MODEL_LIVE)) fprintf(stderr, "rb-ui: cannot read %s\n", MODEL_LIVE);
    load_snapshots();
}
/* one shell word, single-quoted */
static void sh_arg(char *out, size_t len, const char *a) {
    size_t n = strlen(out);
    if (n + 3 >= len) return;
    out[n++] = ' ';
    out[n++] = '\'';
    for (; *a && n + 5 < len; a++) {
        if (*a == '\'') { memcpy(out + n, "'\\''", 4); n += 4; }
        else out[n++] = *a;
    }
    out[n++] = '\'';
    out[n] = 0;
}
static void op_start(int back, const char *cmd);
/* args: the rb-do.sh command and its words, NULL-terminated */
static void op_run(int back, ...) {
    char cmd[1200] = "sh /system/bin/rb-do.sh";
    va_list ap;
    va_start(ap, back);
    for (const char *a; (a = va_arg(ap, const char *));) sh_arg(cmd, sizeof cmd, a);
    va_end(ap);
    op_start(back, cmd);
}
static void op_runv(int back, int argc, const char *const *argv) {
    static char cmd[4000];
    snprintf(cmd, sizeof cmd, "sh /system/bin/rb-do.sh");
    for (int i = 0; i < argc; i++) sh_arg(cmd, sizeof cmd, argv[i]);
    op_start(back, cmd);
}
/* an operation of rb-do.sh is running: its lock names a live process */
static bool op_busy(void) {
    char b[32];
    ssize_t n = readlink("/tmp/rb-op.lock", b, sizeof b - 1);   /* a link naming the process */
    if (n <= 0) return false;
    b[n] = 0;
    int pid = atoi(b);
    return pid > 0 && kill(pid, 0) == 0;
}
static int op_stop;
static bool op_quick;       /* a small job (delete, rename): back to where it was asked once it is done, no job screen */
static bool op_refused;     /* another job was running: this one was not started, the job screen says so */
static void op_start(int back, const char *cmd) {
    op_back = back;
    op_was_install = false;   /* an install sets it after starting */
    op_reloaded = false;
    op_stop = 0;
    op_quick = op_refused = false;
    op_t0 = 0;
    op_disk[0] = 0;
    if (live && op_busy()) {   /* one operation at a time (rb-do.sh refuses a second): the running one is shown */
        fprintf(stderr, "rb-ui: an operation is running: not started: %s\n", cmd);
        op_refused = true;
        lv_async_call(go_now, (void *)(intptr_t)SCR_OP);
        return;
    }
    if (live) {
        unlink("/tmp/rb-op.status");
        unlink("/tmp/rb-op.exit");
        op_log_from = file_size("/tmp/rb-op.log");
        static char full[4200];
        snprintf(full, sizeof full, "(%s; echo $? > /tmp/rb-op.exit) </dev/null >/dev/null 2>&1 &", cmd);
        fprintf(stderr, "rb-ui: %s\n", cmd);
        if (system(full)) fprintf(stderr, "rb-ui: cannot start the action\n");
    }
    lv_async_call(go_now, (void *)(intptr_t)SCR_OP);
}

/* Restore: the ticked ordinary partitions from the chosen snapshot (those it does not hold are skipped). Identity
 * ones only from Advanced, one choice at a time. */
static void restore_parts(bool adv) {
    static const char *argv[RB_MAX_PARTS + 2];
    if (!nsnaps) return;
    const snapshot *p = &SNAPS[sel_snap < nsnaps ? sel_snap : 0];
    int n = 0;
    argv[n++] = "restore";
    argv[n++] = p->dir;
    for (int i = 0; i < M->nparts; i++) {
        if (adv ? M->parts[i].cls == RB_PART_IDENTITY && adv_on[i] : M->parts[i].cls == RB_PART_NORMAL && !rs_off[i])
            argv[n++] = M->parts[i].name;
    }
    if (n > 2) op_runv(SCR_RESTORE, n, argv);
}
static void restore_go(void) { restore_parts(false); }
static void adv_restore_go(void) { restore_parts(true); }

/* A dialog over the screen it came from (dimmed): checks, then a slide instead of a tap */
static lv_obj_t *confirm_dialog(lv_obj_t *s, const char *title, const char *body, const char *geometry, int cancel,
                                void (*go)(void)) {
    lv_obj_t *dim = box(s, 0x000000, 0);
    lv_obj_set_ignore_layout(dim, true);
    lv_obj_set_style_bg_opa(dim, LV_OPA_70, 0);
    lv_obj_set_size(dim, W, H);
    lv_obj_set_pos(dim, -PAD, -lv_obj_get_style_pad_top(s, 0));   /* a scrolling screen has more room at its top */

    lv_obj_t *d = column(box(dim, C_CARD2, 26), R_IN);
    lv_obj_set_size(d, W - 2 * PAD, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(d, 26, 0);
    lv_obj_align(d, LV_ALIGN_CENTER, 0, 0);

    lv_obj_t *h = row(d, 14);
    text(h, LV_SYMBOL_WARNING, &lv_font_montserrat_36, C_AMBER);
    text(h, title, &lv_font_montserrat_36, C_TEXT);
    wrap_text(d, body, &lv_font_montserrat_20, C_MUTED);
    text(d, "Checked while restoring:", &lv_font_montserrat_20, C_MUTED);
    check_row(d, "Images intact", "sha256 checked before writing");
    check_row(d, "Fits", geometry);
    check_row(d, "Read-back", "Each partition read back and compared");

    if (go) slide_do(slide_to(d, "Slide to restore"), go);
    on_tap(button(d, "Cancel", C_CARD, C_TEXT, 76), cancel);
    return s;
}


static lv_obj_t *build_restore_confirm(void) {
    lv_obj_t *s = build_snapshot();
    char t[96], b[460];
    int n = 0;
    for (int i = 0; i < M->nparts; i++) n += M->parts[i].cls == RB_PART_NORMAL && !rs_off[i];
    snprintf(t, sizeof t, "Restore %d partitions?", n);
    const snapshot *p = nsnaps ? &SNAPS[sel_snap < nsnaps ? sel_snap : 0] : NULL;
    int o = snprintf(b, sizeof b, "Replaced with snapshot %s (%s).", p ? p->id : "-", p ? p->where : "-");
    char f[300], lock[24] = "";   /* rb-do.sh backup notes the screen lock userdata had */
    bool data = false;
    for (int i = 0; i < M->nparts; i++) data |= !strcmp(M->parts[i].name, "userdata") && !rs_off[i];
    snprintf(f, sizeof f, "%s/LOCK", p ? p->dir : "");
    if (data && !rb_read_line(f, lock, sizeof lock))
        snprintf(b + o, sizeof b - (size_t)o, "\nIts Android has a %s. If the phone was reset, or another Android was started for "
                 "the first time since, the security chip refuses it and you cannot unlock.", lock);
    return confirm_dialog(s, t, b, "Each image is no bigger than its partition", SCR_SNAPSHOT, n ? restore_go : NULL);
}

static lv_obj_t *build_adv_confirm(void) {
    char names[200] = "", t[120], b[400];
    int n = 0;
    for (int i = 0; i < M->nparts; i++)
        if (M->parts[i].cls == RB_PART_IDENTITY && adv_on[i]) {
            size_t l = strlen(names);
            snprintf(names + l, sizeof names - l, "%s%s", n ? ", " : "", M->parts[i].name);
            n++;
        }
    if (n == 1) snprintf(t, sizeof t, "Restore %s?", names);
    else if (n > 1) snprintf(t, sizeof t, "Restore %d critical partitions?", n);
    else snprintf(t, sizeof t, "Nothing chosen");
    snprintf(b, sizeof b, n ? "%s: this phone's IMEI, calibration and keys. Only from its own snapshot."
                            : "Tick the critical partitions to restore first.%s", names);
    return confirm_dialog(build_adv_restore(), t, b, "Each image is no bigger than its partition", SCR_ADV_RESTORE,
                          n ? adv_restore_go : NULL);
}
