/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Terminal (TWRP: Terminal, "Open Terminal Here") ---------- */

/* Each command runs with sh in the folder that was open in Files (or /), rb-tools first on PATH, for at most 30 s.
 * The output stays while RobustBoot runs (the newest 6 KiB). */
static char term_buf[6144];
static void term_add(const char *t) {
    size_t n = strlen(term_buf), l = strlen(t);
    if (l >= sizeof term_buf) { t += l - (sizeof term_buf - 1); l = sizeof term_buf - 1; }
    if (n + l >= sizeof term_buf) {   /* drop the oldest */
        size_t cut = n + l - (sizeof term_buf - 1);
        memmove(term_buf, term_buf + cut, n - cut + 1);
        n -= cut;
    }
    memcpy(term_buf + n, t, l + 1);
}
static void term_run_cb(lv_event_t *e) {
    lv_obj_t *ta = lv_event_get_target(e);
    const char *c = lv_textarea_get_text(ta);
    if (!c || !c[0]) return;
    char line[600];
    snprintf(line, sizeof line, "%s # %s\n", cwd[0] ? cwd : "/", c);
    term_add(line);
    if (live) {
        char cmd[1400];
        snprintf(cmd, sizeof cmd, "cd ");
        sh_arg(cmd, sizeof cmd, cwd[0] ? cwd : "/");
        size_t n = strlen(cmd);
        snprintf(cmd + n, sizeof cmd - n, " && PATH=/rb/bin:$PATH timeout 30 sh -c ");
        sh_arg(cmd, sizeof cmd, c);
        n = strlen(cmd);
        snprintf(cmd + n, sizeof cmd - n, " 2>&1 </dev/null");
        FILE *f = popen(cmd, "r");
        char out[1024];
        size_t r;
        while (f && (r = fread(out, 1, sizeof out - 1, f)) > 0) { out[r] = 0; term_add(out); }
        if (f) {
            int st = pclose(f);
            if (st) { snprintf(out, sizeof out, "(exit %d)\n", WIFEXITED(st) ? WEXITSTATUS(st) : -1); term_add(out); }
        }
    } else term_add("(preview: nothing runs)\n");
    lv_textarea_set_text(ta, "");
    lv_async_call(go_now, (void *)(intptr_t)SCR_TERMINAL);
}

static lv_obj_t *build_terminal(void) {
    lv_obj_t *s = screen_base();
    status_bar(s, "Terminal", SCR_HOME);
    lv_obj_t *out = box(s, C_BG, 12);
    lv_obj_set_width(out, LV_PCT(100));
    lv_obj_set_flex_grow(out, 1);
    lv_obj_set_style_pad_all(out, 14, 0);
    lv_obj_set_style_border_width(out, 1, 0);
    lv_obj_set_style_border_color(out, lv_color_hex(C_LINE), 0);
    lv_obj_set_scrollable(out, true);
    if (!term_buf[0]) term_add("RobustBoot shell (root). rb-tools are on PATH: sgdisk, blkid, mkfs.*, fsck.*, "
                               "bsdtar, zstd ... Each command may run 30 s.\n");
    lv_obj_t *l = wrap_text(out, term_buf, &lv_font_montserrat_20, C_GREEN);
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    lv_obj_update_layout(out);
    lv_obj_scroll_to_y(out, LV_COORD_MAX, LV_ANIM_OFF);
    lv_obj_t *ta = lv_textarea_create(s);
    lv_obj_set_size(ta, LV_PCT(100), 70);
    lv_textarea_set_one_line(ta, true);
    lv_textarea_set_placeholder_text(ta, "command, then Enter");
    lv_obj_set_style_text_font(ta, &lv_font_montserrat_24, 0);
    lv_obj_add_event_cb(ta, term_run_cb, LV_EVENT_READY, NULL);
    keyboard(s, ta);
    return s;
}
