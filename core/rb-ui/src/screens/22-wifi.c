/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Wi-Fi ----------
 * rb-wifi.sh does the work in the background; this screen shows its state and the networks it found, and redraws
 * when either file changes. Saved networks: the ssid="..." lines of /cache/robustboot/wifi/wpa.conf. */
#define WIFI_MAX 24
typedef struct { int dbm; bool lock, saved; char ssid[64]; } wifi_net;
static wifi_net NETS[WIFI_MAX];
static int nnets, wifi_pick = -1;
static lv_timer_t *wifi_timer;
static char wifi_seen[400];

static long wifi_log_from;   /* where the last join attempt's part of wpa_supplicant's log starts */
static void wifi_run(const char *cmd, const char *a, const char *b) {
    if (!live) return;
    if (!strcmp(cmd, "connect")) wifi_log_from = file_size("/tmp/rb-wpa.log");
    char c[400] = "sh /system/bin/rb-wifi.sh ";
    size_t n = strlen(c);
    snprintf(c + n, sizeof c - n, "%s", cmd);
    if (a) sh_arg(c, sizeof c, a);
    if (b) sh_arg(c, sizeof c, b);
    n = strlen(c);
    snprintf(c + n, sizeof c - n, " </dev/null >/dev/null 2>&1 &");
    if (system(c)) fprintf(stderr, "rb-ui: %s failed\n", c);
}
static bool wifi_saved(const char *ssid) {
    FILE *f = fopen(live ? "/cache/robustboot/wifi/wpa.conf" : "/dev/null", "r");
    char l[200], q[80];
    snprintf(q, sizeof q, "ssid=\"%s\"", ssid);
    bool found = !live && !strcmp(ssid, rb_get("wifi_saved_demo", ""));
    while (f && fgets(l, sizeof l, f)) {
        char *t = l;
        while (*t == ' ' || *t == '\t') t++;
        t[strcspn(t, "\n")] = 0;
        if (!strcmp(t, q)) found = true;
    }
    if (f) fclose(f);
    return found;
}
static void wifi_load(void) {
    nnets = 0;
    char l[200];
    FILE *f = live ? fopen("/tmp/rb-wifi.scan", "r") : NULL;
    for (int k = 0; nnets < WIFI_MAX; k++) {
        const char *v;
        if (f) { if (!fgets(l, sizeof l, f)) break; l[strcspn(l, "\n")] = 0; v = l; }
        else if (live || !(v = rb_get_n("wifi_net", k))) break;
        wifi_net *w = &NETS[nnets];
        int lk = 0;
        if (sscanf(v, "%d|%d|%63[^\n]", &w->dbm, &lk, w->ssid) == 3) {
            w->lock = lk;
            w->saved = wifi_saved(w->ssid);
            nnets++;
        }
    }
    if (f) fclose(f);
}
static time_t wifi_scan_at;   /* Scan tapped: "Scanning" until new results, 8 s at most */
static bool wifi_scanning(void) {
    struct stat sb;
    return wifi_scan_at && time(NULL) - wifi_scan_at < 8 &&
           (stat("/tmp/rb-wifi.scan", &sb) || sb.st_mtime < wifi_scan_at);
}
/* what the screen shows changed: the state line or the scan file */
static void wifi_tick(lv_timer_t *t) {
    if (current != SCR_WIFI) { lv_timer_delete(t); wifi_timer = NULL; return; }
    char now[400] = "", st[200] = "";
    struct stat sb;
    rb_read_line("/tmp/rb-wifi.state", st, sizeof st);
    snprintf(now, sizeof now, "%s|%ld|%d", st, stat("/tmp/rb-wifi.scan", &sb) ? 0L : (long)sb.st_mtime, wifi_scanning());
    if (strcmp(now, wifi_seen)) { snprintf(wifi_seen, sizeof wifi_seen, "%s", now); lv_async_call(go_now, (void *)(intptr_t)SCR_WIFI); }
}
static void wifi_switch_cb(lv_event_t *e) {
    bool on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
    if (live) {   /* show the change at once; the script writes the real state */
        FILE *f = fopen("/tmp/rb-wifi.state", "w");
        if (f) { fputs(on ? "starting\n" : "off\n", f); fclose(f); }
    }
    wifi_run(on ? "on" : "off", NULL, NULL);
    /* so it comes back on after a reboot/power cycle (Settings > Remember, default on). rb-ui-start.sh restores it. */
    if (rb_setting_int("remember", 1)) rb_setting_set_int("wifi_on", on);
    lv_async_call(go_now, (void *)(intptr_t)SCR_WIFI);
}
static void wifi_scan_cb(lv_event_t *e) {
    (void)e;
    wifi_run("scan", NULL, NULL);
    wifi_scan_at = time(NULL);
    lv_async_call(go_now, (void *)(intptr_t)SCR_WIFI);
}
static void wifi_forget_cb(lv_event_t *e) {
    wifi_run("forget", (const char *)lv_event_get_user_data(e), NULL);
}
static void wifi_net_cb(lv_event_t *e) {
    int i = (int)(intptr_t)lv_event_get_user_data(e);
    if (i < 0 || i >= nnets) return;
    wifi_pick = i;
    if (!NETS[i].lock || NETS[i].saved) {   /* open, or saved: join now */
        wifi_run("connect", NETS[i].ssid, NULL);
        return;
    }
    lv_async_call(go_now, (void *)(intptr_t)SCR_WIFI_PASS);
}
static const char *signal_word(int dbm) { return dbm >= -55 ? "Strong" : dbm >= -70 ? "Good" : dbm >= -80 ? "Weak" : "Poor"; }

static lv_obj_t *build_wifi(void) {
    lv_obj_t *s = scroll_screen("Wi-Fi", SCR_HOME);
    char d[200], t[240];
    int ws = wifi_state(d, sizeof d);
    lv_obj_t *c = card(s);
    lv_obj_t *r = row(c, 12);
    text(r, LV_SYMBOL_WIFI, &lv_font_montserrat_28, ws == 3 ? C_GREEN : ws > 0 ? C_ACCENT : C_MUTED);
    text(r, "Wi-Fi", &lv_font_montserrat_28, C_TEXT);
    spacer(r);
    lv_obj_t *sw = lv_switch_create(r);
    lv_obj_set_size(sw, 96, 52);
    lv_obj_set_ext_click_area(sw, 12);
    if (ws != 0 && ws != -1) lv_obj_set_checked(sw, true);
    lv_obj_set_style_bg_color(sw, lv_color_hex(C_GREEN), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(sw, wifi_switch_cb, LV_EVENT_VALUE_CHANGED, NULL);
    char cur[64] = "", ip[40] = "";
    if (ws == 3) sscanf(d, "%63[^|]|%39s", cur, ip);
    if (ws == 3) snprintf(t, sizeof t, "Connected to %s  " LV_SYMBOL_BULLET "  %s", cur, ip);
    else if (ws == 2) snprintf(t, sizeof t, "Connecting to %s ...", d);
    else if (ws == -1 || ws == 4) snprintf(t, sizeof t, "%s", d);
    else if (ws == 0) snprintf(t, sizeof t, "Off");
    else { wifi_load(); snprintf(t, sizeof t, "%s", nnets ? "Not connected" : "Starting ..."); }
    wrap_text(c, t, &lv_font_montserrat_20, ws == -1 || ws == 4 ? C_RED : ws == 3 ? C_GREEN : C_MUTED);
    if (ws == 3) {
        static char forget[64];
        snprintf(forget, sizeof forget, "%s", cur);
        lv_obj_t *fb = small_button(c, LV_SYMBOL_CLOSE " Forget", C_RED);
        lv_obj_add_event_cb(fb, wifi_forget_cb, LV_EVENT_CLICKED, forget);
    }

    if (live && (ws == 2 || ws == 4)) log_card(s, "/tmp/rb-wpa.log", wifi_log_from, 8, NULL);
    if (ws > 0) {
        wifi_load();
        lv_obj_t *n = card(s);
        lv_obj_t *nh = row(n, 12);
        text(nh, "Networks", &lv_font_montserrat_28, C_TEXT);
        spacer(nh);
        lv_obj_add_event_cb(small_button(nh, wifi_scanning() ? "Scanning ..." : LV_SYMBOL_REFRESH " Scan", C_ACCENT),
                            wifi_scan_cb, LV_EVENT_CLICKED, NULL);
        if (!nnets) wrap_text(n, "Scanning ...", &lv_font_montserrat_20, C_MUTED);
        for (int i = 0; i < nnets; i++) {
            const wifi_net *w = &NETS[i];
            bool here = ws == 3 && !strcmp(w->ssid, cur);
            lv_obj_t *nr = row(n, 14);
            lv_obj_set_style_pad_ver(nr, 10, 0);
            text(nr, LV_SYMBOL_WIFI, &lv_font_montserrat_24, w->dbm >= -70 ? C_GREEN : w->dbm >= -80 ? C_AMBER : C_RED);
            lv_obj_t *col = column(box(nr, C_CARD, 0), 2);
            lv_obj_set_size(col, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
            lv_obj_set_flex_grow(col, 1);
            lv_obj_set_width(col, 1);
            lv_obj_t *nl = text(col, w->ssid, &lv_font_montserrat_24, here ? C_GREEN : C_TEXT);
            lv_label_set_long_mode(nl, LV_LABEL_LONG_DOT);
            lv_obj_set_width(nl, LV_PCT(100));
            snprintf(t, sizeof t, "%s  " LV_SYMBOL_BULLET "  %s", here ? "Connected" : w->saved ? "Saved" : signal_word(w->dbm),
                     w->lock ? "secured" : "open");
            text(col, t, &lv_font_montserrat_20, C_MUTED);
            if (!here && ws != 2) {
                lv_obj_set_clickable(nr, true);
                mark_control(nr);
                lv_obj_add_event_cb(nr, wifi_net_cb, LV_EVENT_CLICKED, (void *)(intptr_t)i);
            }
        }
    }
    if (live && !wifi_timer) { wifi_seen[0] = 0; wifi_timer = lv_timer_create(wifi_tick, 1000, NULL); }
    return s;
}

static lv_obj_t *wifi_ta, *wifi_msg;
static void wifi_show_cb(lv_event_t *e) {
    if (wifi_ta) lv_textarea_set_password_mode(wifi_ta, !lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}
static void wifi_join_cb(lv_event_t *e) {
    (void)e;
    if (wifi_pick < 0 || wifi_pick >= nnets || !wifi_ta) return;
    const char *pw = lv_textarea_get_text(wifi_ta);
    if (strlen(pw) < 8) { if (wifi_msg) lv_label_set_text(wifi_msg, "At least 8 characters"); return; }
    wifi_run("connect", NETS[wifi_pick].ssid, pw);
    wifi_ta = NULL;
    lv_async_call(go_now, (void *)(intptr_t)SCR_WIFI);
}
static lv_obj_t *build_wifi_pass(void) {
    lv_obj_t *s = screen_base();
    if (wifi_pick < 0 || wifi_pick >= nnets) { wifi_load(); wifi_pick = nnets ? 0 : -1; }
    status_bar(s, wifi_pick >= 0 ? NETS[wifi_pick].ssid : "Wi-Fi", SCR_WIFI);
    lv_obj_t *c = card(s);
    text(c, "Password", &lv_font_montserrat_24, C_TEXT);
    wifi_ta = lv_textarea_create(c);
    lv_obj_set_size(wifi_ta, LV_PCT(100), 70);
    lv_textarea_set_one_line(wifi_ta, true);
    lv_textarea_set_password_mode(wifi_ta, true);
    lv_textarea_set_max_length(wifi_ta, 63);
    lv_obj_set_style_text_font(wifi_ta, &lv_font_montserrat_24, 0);
    lv_obj_add_event_cb(wifi_ta, wifi_join_cb, LV_EVENT_READY, NULL);
    lv_obj_t *sr = row(c, 12);
    lv_obj_t *cb = lv_checkbox_create(sr);
    lv_checkbox_set_text(cb, "Show");
    lv_obj_set_style_text_font(cb, &lv_font_montserrat_20, 0);
    lv_obj_set_style_text_color(cb, lv_color_hex(C_MUTED), 0);
    lv_obj_add_event_cb(cb, wifi_show_cb, LV_EVENT_VALUE_CHANGED, NULL);
    spacer(sr);
    wifi_msg = text(sr, "", &lv_font_montserrat_20, C_RED);
    lv_obj_add_event_cb(button(s, LV_SYMBOL_OK "  Connect", C_ACCENT, 0xffffff, 80), wifi_join_cb, LV_EVENT_CLICKED, NULL);
    keyboard(s, wifi_ta);
    return s;
}
