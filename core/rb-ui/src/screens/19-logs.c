/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Logs: the kernel's now, the last boot's, and saving them all ---------- */

/* The last lines of a text file (the last boot's console, kept by pstore) */
static int tail_file(const char *path, char *out, int len, int lines) {
    FILE *f = fopen(path, "r");
    if (!f) return -1;
    static char buf[65536];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    int k = 0;
    char *p = buf + n;
    while (p > buf && k <= lines) if (*--p == '\n') k++;
    snprintf(out, len, "%s", p == buf ? p : p + 1);
    return (int)strlen(out);
}
static const char *pstore_file(void) {
    static const char *const P[3] = {"/sys/fs/pstore/console-ramoops-0", "/sys/fs/pstore/console-ramoops",
                                     "/proc/last_kmsg"};
    for (int i = 0; i < 3; i++) if (access(P[i], R_OK) == 0) return P[i];
    return NULL;
}
static int log_tab;   /* 0 the kernel now, 1 the last boot, 2 save */
static lv_timer_t *log_timer;
static bool lg_rb = true, lg_kernel = true, lg_logcat = true, lg_pstore = true;
static void logs_save_cb(lv_event_t *e) {
    (void)e;
    const char *argv[8];
    int n = 0, k = backup_storage();
    if (k < 0) return;
    static char dir[300];
    char id[32];
    time_t now = time(NULL);
    strftime(id, sizeof id, "%Y-%m-%d-%H%M%S", localtime(&now));
    snprintf(dir, sizeof dir, "%s/RobustBoot-logs/%s", STOR[k].path, id);
    argv[n++] = "save-logs";
    argv[n++] = dir;
    if (lg_rb) argv[n++] = "rb";
    if (lg_kernel) argv[n++] = "kernel";
    if (lg_logcat) argv[n++] = "logcat";
    if (lg_pstore) argv[n++] = "pstore";
    op_runv(SCR_LOGS, n, argv);
}

/* The kernel's newest messages, drawn again as they come, but not while older ones are read */
static char klog[16384];
static void kernel_log(void) {
    if (!live) snprintf(klog, sizeof klog, "%s", rb_get("demo_klog", "(on the phone: the newest kernel messages)"));
    else if (rb_kernel_log_tail(klog, sizeof klog, 200) <= 0) snprintf(klog, sizeof klog, "(it cannot be read)");
}
static void log_tick(lv_timer_t *t) {
    if (current != SCR_LOGS || log_tab || !log_text) { lv_timer_delete(t); log_timer = NULL; return; }
    if (log_at >= 0) return;
    kernel_log();
    if (!strcmp(klog, lv_label_get_text(log_text))) return;
    lv_label_set_text(log_text, klog);
    log_pane_fit();
}
static lv_obj_t *build_logs(void) {
    static const char *const TAB[3] = {"kernel", "last boot", "save"};
    lv_obj_t *s = scroll_screen("logs", SCR_HOME);
    lv_obj_t *g = seg_box(s);
    for (int i = 0; i < 3; i++) {
        lv_obj_t *o = seg_item(g, TAB[i], i == log_tab);
        if (i != log_tab) on_pick(o, SCR_LOGS, &log_tab, i);
        else lv_obj_set_clickable(o, false);
    }
    lv_obj_t *c = card(s);
    if (log_tab == 0) {
        lv_obj_t *r = row(c, 12);
        text(r, "kernel log", F_BIG, C_TEXT);
        spacer(r);
        chip(r, LV_SYMBOL_REFRESH " live", C_GREEN);
        kernel_log();
        log_fill(c, "kernel", klog);
        if (live && !log_timer) log_timer = lv_timer_create(log_tick, 1000, NULL);
        return s;
    }
    if (log_tab == 1) {
        const char *ps = live ? pstore_file() : "demo";
        lv_obj_t *r = row(c, 12);
        text(r, LV_SYMBOL_WARNING, F_BIG, ps ? C_AMBER : C_MUTED);
        text(r, "last boot's console", F_BIG, C_TEXT);
        wrap_text(c, ps ? (live ? "saved by the kernel (pstore)" : rb_get("pstore", "nothing saved")) : "nothing saved", F_SMALL, C_MUTED);
        int crashed = 0, ended = 0;   /* rb-crashlog.sh keeps the logs of the kernels that ran before, over restarts */
        DIR *kd = live ? opendir("/cache/robustboot/kernel-logs") : NULL;
        for (struct dirent *e; kd && (e = readdir(kd));) {
            if (!strstr(e->d_name, ".txt.gz")) continue;
            if (strstr(e->d_name, "-restart.")) ended++; else crashed++;
        }
        if (kd) closedir(kd);
        char kt[120];
        snprintf(kt, sizeof kt, "kernel logs kept: %d failed, %d restarted normally", crashed, ended);
        if (crashed + ended) wrap_text(c, kt, F_SMALL, crashed ? C_AMBER : C_MUTED);
        if (!ps) return s;
        if (!live) snprintf(klog, sizeof klog, "%s", rb_get("demo_klog", "(on the phone: the last boot's messages)"));
        else if (tail_file(ps, klog, sizeof klog, 200) <= 0) snprintf(klog, sizeof klog, "(it cannot be read)");
        log_fill(c, "last boot", klog);
        return s;
    }
    int dk = backup_storage();
    char t[96];
    snprintf(t, sizeof t, "save to the %s", dk >= 0 ? STOR[dk].name : "SD card");
    text(c, t, F_BIG, C_TEXT);
    flag_switch(c, "RobustBoot log", NULL, &lg_rb);
    flag_switch(c, "kernel log", NULL, &lg_kernel);
    flag_switch(c, "Android log (logcat)", NULL, &lg_logcat);
    flag_switch(c, "last boot and kept kernel logs", NULL, &lg_pstore);
    if (dk >= 0) {
        lv_obj_add_event_cb(button(c, LV_SYMBOL_SAVE "  save logs", C_ACCENT, 0xffffff, 76), logs_save_cb,
                            LV_EVENT_CLICKED, NULL);
    } else wrap_text(c, "No storage mounted.", F_SMALL, C_AMBER);
    return s;
}
