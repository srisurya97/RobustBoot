/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- ADB ---------- */
/* USB adb is always on: it is how a computer reaches a phone that does not boot, so it is the default and
 * this screen offers no switch for it. Wireless adb is off until switched on here. */

static void act_wireless(void *p) { rb_adb_set_wireless((int)(intptr_t)p); }

static void act_usb_drive(void *p) { op_run(SCR_ADB, "usb-drive", (intptr_t)p ? "on" : "off", NULL); op_quick = true; }
static void adb_tick(lv_timer_t *t);

/* Disconnect = block the address and cut it (see adb.h for why a plain disconnect does not last) */
static void act_disconnect(void *p) {
    int i = (int)(intptr_t)p;
    for (int k = 0; k < ADB.npeers; k++)
        if (i < 0 || i == k) rb_adb_block(ADB.peers[k].addr);
    adb_tick(NULL);   /* cuts them now and redraws */
}

static void act_allow(void *p) {
    int i = (int)(intptr_t)p;
    if (i >= 0 && i < ADB.nblocked) rb_adb_allow(ADB.blocked[i]);
    adb_tick(NULL);
}

typedef struct { lv_async_cb_t fn; int arg; } action;
static action actions[2 + RB_ADB_MAX_PEERS + RB_ADB_MAX_BLOCKED];
static int nactions;

static void action_cb(lv_event_t *e) {
    action *a = lv_event_get_user_data(e);
    if (a->fn == act_wireless) {   /* the switch: on or off is the switch's new state */
        lv_obj_t *sw = lv_event_get_target(e);
        a->arg = lv_obj_has_state(sw, LV_STATE_CHECKED) ? rb_get_int("adb_port", 5555) : 0;
    }
    lv_async_call(a->fn, (void *)(intptr_t)a->arg);
}

static void on_action(lv_obj_t *o, lv_event_code_t ev, lv_async_cb_t fn, int arg) {
    if (!live || nactions >= (int)(sizeof actions / sizeof actions[0])) return;
    actions[nactions] = (action){fn, arg};
    lv_obj_add_event_cb(o, action_cb, ev, &actions[nactions++]);
}

static lv_obj_t *small_button(lv_obj_t *parent, const char *s, uint32_t fg) {
    lv_obj_t *b = box(parent, C_CARD2, R_IN);
    lv_obj_set_size(b, LV_SIZE_CONTENT, 60);
    lv_obj_set_style_pad_hor(b, 20, 0);
    lv_obj_set_clickable(b, true);
    mark_control(b);
    lv_obj_set_ext_click_area(b, 8);
    lv_obj_center(text(b, th_lower(s), &lv_font_montserrat_20, fg));
    return b;
}

static lv_obj_t *build_adb(void) {
    nactions = 0;
    lv_obj_t *s = scroll_screen("ADB", SCR_HOME);
    char t[160];

    /* USB: one line of state, one line of why */
    lv_obj_t *u = card(s);
    lv_obj_t *ur = row(u, 12);
    text(ur, LV_SYMBOL_USB, &lv_font_montserrat_28, ADB.usb_adb ? C_GREEN : C_RED);
    text(ur, "USB", &lv_font_montserrat_28, C_TEXT);
    spacer(ur);
    if (!ADB.usb_adb) chip(ur, LV_SYMBOL_WARNING " Off, switching back on", C_RED);
    else chip(ur, ADB.usb_cable ? LV_SYMBOL_OK " Computer connected" : "No cable", ADB.usb_cable ? C_GREEN : C_MUTED);
    wrap_text(u, "Always on",
              &lv_font_montserrat_20, C_MUTED);

    /* The screen on a computer (remote.c): over the cable or wireless, whatever adb goes through */
    lv_obj_t *rc = card(s);
    lv_obj_t *rr = row(rc, 12);
    bool seen = live && rb_remote_seen();
    text(rr, LV_SYMBOL_EYE_OPEN, &lv_font_montserrat_28, seen ? C_GREEN : C_MUTED);
    text(rr, "Screen on a computer", &lv_font_montserrat_28, C_TEXT);
    spacer(rr);
    if (seen) chip(rr, LV_SYMBOL_OK " In use", C_GREEN);
    lv_obj_t *rk = box(rc, C_BG, 12);
    lv_obj_set_size(rk, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(rk, 16, 0);
    snprintf(t, sizeof t, "adb forward tcp:%d tcp:%d\nhttp://localhost:%d", RB_REMOTE_PORT, RB_REMOTE_PORT, RB_REMOTE_PORT);
    wrap_text(rk, t, &lv_font_montserrat_24, C_ACCENT);
    wrap_text(rc, "Type the first line in the computer's terminal, open the second in its browser: this screen, with mouse "
              "and keyboard. By cable or wireless; only through adb.", &lv_font_montserrat_20, C_MUTED);

    /* The SD card as an ordinary drive (rb-do.sh usb-drive); the cable only */
    bool shown = live && access("/tmp/rb-usb-drive", F_OK) == 0;
    lv_obj_t *dc = card(s);
    lv_obj_t *dr = row(dc, 12);
    text(dr, LV_SYMBOL_DRIVE, &lv_font_montserrat_28, shown ? C_GREEN : C_MUTED);
    text(dr, "SD card as a USB drive", &lv_font_montserrat_28, C_TEXT);
    spacer(dr);
    lv_obj_t *ds = lv_switch_create(dr);
    lv_obj_set_size(ds, 96, 52);
    lv_obj_set_ext_click_area(ds, 12);
    if (shown) lv_obj_set_checked(ds, true);
    lv_obj_set_style_bg_color(ds, lv_color_hex(C_GREEN), LV_PART_INDICATOR | LV_STATE_CHECKED);
    on_action(ds, LV_EVENT_VALUE_CHANGED, act_usb_drive, !shown);
    wrap_text(dc, shown ? "The computer has the card; the phone does not see it meanwhile. Eject it on the computer first, then switch this off."
              : "Over the cable the card shows up on the computer like a USB stick: Mac, Windows, Linux. adb stays on.",
              &lv_font_montserrat_20, shown ? C_AMBER : C_MUTED);

    /* Wireless */
    lv_obj_t *w = card(s);
    lv_obj_t *wr = row(w, 12);
    text(wr, LV_SYMBOL_WIFI, &lv_font_montserrat_28, ADB.tcp_port ? C_GREEN : C_MUTED);
    text(wr, "Wireless", &lv_font_montserrat_28, C_TEXT);
    spacer(wr);
    lv_obj_t *sw = lv_switch_create(wr);
    lv_obj_set_size(sw, 96, 52);
    lv_obj_set_ext_click_area(sw, 12);
    if (ADB.tcp_port) lv_obj_set_checked(sw, true);
    lv_obj_set_style_bg_color(sw, lv_color_hex(C_GREEN), LV_PART_INDICATOR | LV_STATE_CHECKED);
    on_action(sw, LV_EVENT_VALUE_CHANGED, act_wireless, 0);
    /* a build whose adbd cannot serve adb over the network says why in /rb/no-wireless-adb (make-image.sh):
     * then no switch that would do nothing (live only; the previews show the switch) */
    char why[200] = "";
    if (live && !rb_read_line("/rb/no-wireless-adb", why, sizeof why) && why[0] && !ADB.tcp_port) {
        lv_obj_add_state(sw, LV_STATE_DISABLED);
        wrap_text(w, why, &lv_font_montserrat_20, C_MUTED);
    } else if (!ADB.tcp_port) {
        wrap_text(w, "Off", &lv_font_montserrat_20, C_MUTED);
    } else {
        if (ADB.wifi_ip[0]) snprintf(t, sizeof t, "%s:%d", ADB.wifi_ip, ADB.tcp_port);
        else snprintf(t, sizeof t, "port %d", ADB.tcp_port);
        text(w, t, &lv_font_montserrat_36, C_TEXT);
        lv_obj_t *code = box(w, C_BG, 12);
        lv_obj_set_size(code, LV_PCT(100), LV_SIZE_CONTENT);
        lv_obj_set_style_pad_all(code, 16, 0);
        if (ADB.wifi_ip[0]) snprintf(t, sizeof t, "adb connect %s:%d", ADB.wifi_ip, ADB.tcp_port);
        else snprintf(t, sizeof t, "adb forward tcp:%d tcp:%d\nadb connect 127.0.0.1:%d", ADB.tcp_port, ADB.tcp_port, ADB.tcp_port);
        wrap_text(code, t, &lv_font_montserrat_24, C_ACCENT);
        if (!ADB.wifi_ip[0])
            wrap_text(w, wifi_state(NULL, 0) == 3 ? "Wi-Fi has joined a network but has no address yet: it appears here when the "
                                                    "router gives one. Until then, over the cable with the commands above."
                         : "Wi-Fi is not connected. adb is listening; a computer on the cable can reach it with the commands above.",
                      &lv_font_montserrat_20, C_MUTED);
        if (!ADB.secure) {
            lv_obj_t *wa = row(w, 12);
            text(wa, LV_SYMBOL_WARNING, &lv_font_montserrat_24, C_AMBER);
            wrap_text(wa, "No key check: anyone on this network gets a root shell.", &lv_font_montserrat_20, C_AMBER);
            lv_obj_set_flex_grow(lv_obj_get_child(wa, 1), 1);
        }
    }

    /* Who is connected over the network, live */
    lv_obj_t *k = card(s);
    lv_obj_t *kr = row(k, 12);
    bool usb_peer = ADB.usb_cable && ADB.usb_adb;
    snprintf(t, sizeof t, "Connected computers  (%d)", ADB.npeers + usb_peer);
    text(kr, t, &lv_font_montserrat_28, C_TEXT);
    spacer(kr);
    if (live) chip(kr, LV_SYMBOL_REFRESH " live", C_GREEN);
    if (usb_peer) {
        lv_obj_t *pr = row(k, 14);
        lv_obj_set_style_pad_ver(pr, 4, 0);
        text(pr, LV_SYMBOL_USB, &lv_font_montserrat_24, C_GREEN);
        lv_obj_t *pc = column(box(pr, C_CARD, 0), 2);
        lv_obj_set_size(pc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(pc, 1);
        text(pc, "USB cable", &lv_font_montserrat_24, C_TEXT);
        text(pc, "Always allowed", &lv_font_montserrat_20, C_MUTED);
    }
    if (!ADB.npeers && !usb_peer) wrap_text(k, "None.", &lv_font_montserrat_20, C_MUTED);
    for (int i = 0; i < ADB.npeers; i++) {
        const rb_adb_peer *p = &ADB.peers[i];
        lv_obj_t *pr = row(k, 14);
        lv_obj_set_style_pad_ver(pr, 4, 0);
        bool local = !strcmp(p->addr, "127.0.0.1") || !strcmp(p->addr, "::1");
        text(pr, LV_SYMBOL_WIFI, &lv_font_montserrat_24, C_GREEN);
        lv_obj_t *pc = column(box(pr, C_CARD, 0), 2);
        lv_obj_set_size(pc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_grow(pc, 1);
        snprintf(t, sizeof t, "%s:%d", p->addr, p->port);
        text(pc, t, &lv_font_montserrat_24, C_TEXT);
        text(pc, local ? "Network, forwarded over the cable" : "Over the network", &lv_font_montserrat_20, C_MUTED);
        on_action(small_button(pr, "Disconnect", C_RED), LV_EVENT_CLICKED, act_disconnect, i);
    }
    if (ADB.npeers > 1)
        on_action(button(k, LV_SYMBOL_CLOSE "  Disconnect all", C_CARD2, C_RED, 72), LV_EVENT_CLICKED, act_disconnect, -1);

    lv_obj_t *sd = row_box(s, C_CARD, 22, R_IN);
    lv_obj_set_style_pad_all(sd, 22, 0);
    text(sd, LV_SYMBOL_DOWNLOAD, &lv_font_montserrat_28, C_ACCENT);
    lv_obj_t *sdc = column(box(sd, C_CARD, 0), 2);
    lv_obj_set_size(sdc, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(sdc, 1);
    text(sdc, "Sideload", &lv_font_montserrat_28, C_TEXT);
    text(sdc, "Install a zip straight from the computer", &lv_font_montserrat_20, C_MUTED);
    text(sd, LV_SYMBOL_RIGHT, &lv_font_montserrat_24, C_MUTED);
    on_tap(sd, SCR_SIDELOAD);

    if (ADB.nblocked) {
        lv_obj_t *b = card(s);
        snprintf(t, sizeof t, "Blocked  (%d)", ADB.nblocked);
        text(b, t, &lv_font_montserrat_28, C_TEXT);
        wrap_text(b, "Their connections are refused, so they cannot simply redial. Allow lets one back in; "
                     "switching Wireless off clears the list.", &lv_font_montserrat_20, C_MUTED);
        for (int i = 0; i < ADB.nblocked; i++) {
            lv_obj_t *br = row(b, 14);
            text(br, LV_SYMBOL_CLOSE, &lv_font_montserrat_24, C_RED);
            bool lo = !strcmp(ADB.blocked[i], "127.0.0.1") || !strcmp(ADB.blocked[i], "::1");
            lv_obj_t *l = text(br, lo ? "localhost (adb forward)" : ADB.blocked[i], &lv_font_montserrat_24, C_TEXT);
            lv_obj_set_flex_grow(l, 1);
            on_action(small_button(br, "Allow", C_GREEN), LV_EVENT_CLICKED, act_allow, i);
        }
    }
    return s;
}
