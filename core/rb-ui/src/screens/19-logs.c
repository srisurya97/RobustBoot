/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Logs (TWRP: Copy Log, with kernel log and logcat) ---------- */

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
static int log_pstore_i;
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

static lv_obj_t *build_logs(void) {
    lv_obj_t *s = scroll_screen("Logs", SCR_HOME);
    lv_obj_t *p = card(s);
    lv_obj_t *pr = row(p, 12);
    const char *ps = live ? pstore_file() : "demo";
    text(pr, LV_SYMBOL_WARNING, &lv_font_montserrat_28, ps ? C_AMBER : C_MUTED);
    lv_obj_t *pc = column(box(pr, C_CARD, 0), 2);
    lv_obj_set_size(pc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(pc, 1);
    text(pc, "Last boot", &lv_font_montserrat_28, C_TEXT);
    text(pc, ps ? (live ? "Its console was saved (pstore)" : rb_get("pstore", "Nothing saved")) : "Nothing saved",
         &lv_font_montserrat_20, C_MUTED);
    {   /* rb-crashlog.sh keeps the logs of the kernels that ran before, over restarts */
        int crashed = 0, ended = 0;
        DIR *kd = live ? opendir("/cache/robustboot/kernel-logs") : NULL;
        for (struct dirent *e; kd && (e = readdir(kd));) {
            if (!strstr(e->d_name, ".txt.gz")) continue;
            if (strstr(e->d_name, "-restart.")) ended++; else crashed++;
        }
        if (kd) closedir(kd);
        char kt[120];
        snprintf(kt, sizeof kt, "kernel logs kept: %d stopped by themselves, %d restarted", crashed, ended);
        if (crashed + ended) wrap_text(p, kt, &lv_font_montserrat_20, crashed ? C_AMBER : C_MUTED);
    }
    if (ps) on_pick(small_button(pr, log_pstore_i ? "Kernel log" : "View", C_ACCENT), SCR_LOGS, &log_pstore_i,
                    !log_pstore_i);

    lv_obj_t *k = card(s);
    lv_obj_t *kr = row(k, 12);
    text(kr, log_pstore_i ? "Last boot's console" : "Kernel log", &lv_font_montserrat_28, C_TEXT);
    spacer(kr);
    if (live && !log_pstore_i) chip(kr, LV_SYMBOL_REFRESH " live", C_GREEN);
    /* A fixed-height pane that scrolls on its own: an LV_SIZE_CONTENT box grew one enormous label the page could
     * not scroll through usefully. Now the last ~80 lines sit inside, and dragging the pane scrolls them (and
     * chains to the page at the ends). */
    lv_obj_t *code = box(k, C_BG, 12);
    lv_obj_set_size(code, LV_PCT(100), 560);
    lv_obj_set_style_pad_all(code, 14, 0);
    lv_obj_set_scrollable(code, true);
    lv_obj_set_scroll_dir(code, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(code, LV_SCROLLBAR_MODE_AUTO);
    static char klog[8192];
    int got = !live ? 0 : log_pstore_i ? (ps ? tail_file(ps, klog, sizeof klog, 80) : -1)
                                       : rb_kernel_log_tail(klog, sizeof klog, 80);
    if (got <= 0)
        snprintf(klog, sizeof klog, "%s", live ? "(it cannot be read)" : rb_get("demo_klog", "(on the phone: the newest kernel messages)"));
    lv_obj_t *kl = wrap_text(code, klog, &lv_font_montserrat_20, C_TEXT);
    lv_label_set_long_mode(kl, LV_LABEL_LONG_WRAP);

    lv_obj_t *c = card(s);
    int dk = backup_storage();
    char t[96];
    snprintf(t, sizeof t, "Save to the %s", dk >= 0 ? STOR[dk].name : "SD card");
    text(c, t, &lv_font_montserrat_28, C_TEXT);
    flag_switch(c, "RobustBoot log", NULL, &lg_rb);
    flag_switch(c, "Kernel log", NULL, &lg_kernel);
    flag_switch(c, "Android log (logcat)", NULL, &lg_logcat);
    flag_switch(c, "Last boot and kept kernel logs", NULL, &lg_pstore);
    if (dk >= 0) {
        lv_obj_add_event_cb(button(c, LV_SYMBOL_SAVE "  Save logs", C_ACCENT, 0xffffff, 76), logs_save_cb,
                            LV_EVENT_CLICKED, NULL);
    } else wrap_text(c, "No storage mounted.", &lv_font_montserrat_20, C_AMBER);
    return s;
}
