/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Reboot ---------- */

static void addon_release(bool end);
static bool addon_loading(void);
/* Reboot targets go to init's sys.powerctl. Previews do nothing. */
static void reboot_cb(lv_event_t *e) {
    const char *how = lv_event_get_user_data(e);
    if (!live) return;
    addon_release(true);
    sync();
    char cmd[96];
    snprintf(cmd, sizeof cmd, "setprop sys.powerctl '%s'", how);
    if (system(cmd)) fprintf(stderr, "rb-ui: %s failed\n", cmd);
}

static lv_obj_t *reboot_item(lv_obj_t *parent, const char *sym, const char *title, const char *sub, uint32_t color) {
    lv_obj_t *b = list_row(row(parent, 24));
    lv_obj_set_clickable(b, true);
    mark_control(b);
    text(b, sym, F_BIG, color);
    lv_obj_t *c = column(box(b, C_CARD, 0), 2);
    lv_obj_set_size(c, 1, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    text(c, title, F_BIG, color == C_RED ? C_RED : C_TEXT);
    wrap_text(c, sub, F_SMALL, C_MUTED);
    text(b, LV_SYMBOL_RIGHT, F_ROW, C_MUTED);
    return b;
}
static void reboot_to(lv_obj_t *b, const char *how) { lv_obj_add_event_cb(b, reboot_cb, LV_EVENT_CLICKED, (void *)how); }

/* System, with RobustBoot in boot: the default system starts now, as the boot menu starts it (its start screen,
 * from memory); a plain restart would only reach RobustBoot's own menu */
static void start_default_cb(lv_event_t *e) {
    (void)e;
    if (!live || load_boots() == 0) return;
    sel_boot = default_boot();   /* the start screen asks "Start EvoX?" first (opened from here, not the menu) */
    lv_async_call(go_now, (void *)(intptr_t)SCR_BOOTING);
}

/* ---------- Fastbootd (rb-do.sh fastbootd, core/rb-fastbootd): fastboot next to adb, while this screen is open ---------- */
#define FB_ON "/tmp/rb-fastbootd.on"
static lv_timer_t *fb_timer;
static long fb_seen;
static long fb_state(void) { return file_size("/tmp/rb-fastbootd.log") * 4 + (access(FB_ON, F_OK) == 0 ? 1 : 0) + (ADB.usb_cable ? 2 : 0); }
static void fb_tick(lv_timer_t *t) {   /* what the computer asked for appears by itself */
    if (current != SCR_FASTBOOT) { lv_timer_delete(t); fb_timer = NULL; return; }
    long now = fb_state();
    if (now != fb_seen) lv_async_call(go_now, (void *)(intptr_t)SCR_FASTBOOT);
}
static void fb_switch_cb(lv_event_t *e) {
    bool on = lv_event_get_user_data(e) != NULL;
    op_run(on ? SCR_FASTBOOT : SCR_REBOOT, "fastbootd", on ? "on" : "off", NULL);
    op_quick = true;
}
static lv_obj_t *build_fastboot(void) {
    lv_obj_t *s = scroll_screen("fastbootd", SCR_REBOOT);
    bool on = !live || access(FB_ON, F_OK) == 0;
    lv_obj_t *c = card(s), *r = row(c, 12);
    text(r, LV_SYMBOL_USB, F_BIG, on ? C_GREEN : C_MUTED);
    text(r, on ? "fastboot is on" : "fastboot is off", F_BIG, C_TEXT);
    spacer(r);
    if (on) chip(r, ADB.usb_cable || !live ? LV_SYMBOL_OK " computer connected" : "no cable", ADB.usb_cable || !live ? C_GREEN : C_MUTED);
    if (on) {
        lv_obj_t *k = code_box(c);
        wrap_text_as_is(k, "fastboot devices\nfastboot flash system system.img\nfastboot getvar all", F_CODE, C_ACCENT);
    }
    wrap_text(c, "For any computer with fastboot, over the cable; adb stays on. What a computer flashes is checked like everything "
              "here: the bootloader and this phone's identity are refused, and recovery takes only RobustBoot.",
              F_SMALL, C_MUTED);
    lv_obj_t *b = button(s, on ? LV_SYMBOL_CLOSE "  switch off" : LV_SYMBOL_PLAY "  switch on", on ? C_CARD : C_ACCENT, on ? C_TEXT : 0xffffff, 80);
    lv_obj_add_event_cb(b, fb_switch_cb, LV_EVENT_CLICKED, on ? NULL : (void *)1);
    if (live) {
        fb_seen = fb_state();
        if (on) log_card(s, "/tmp/rb-fastbootd.log", 0, 0, NULL);
        if (!fb_timer) fb_timer = lv_timer_create(fb_tick, 500, NULL);
    }
    return s;
}

static lv_obj_t *build_reboot(void) {
    lv_obj_t *s = scroll_screen("reboot", SCR_HOME);
    char t[160];
    if (addon_loading()) boot_note(s, C_AMBER, "a download is running", "a restart stops it; it can go on later", "show", SCR_ADDON);
    lv_obj_t *c = card(s);
    if (rb_in_boot()) {
        /* the systems are boot items: name the default, start it directly */
        int d = load_boots() > 0 ? default_boot() : -1;
        if (d >= 0) {
            snprintf(t, sizeof t, "start %s now (the default)", BOOTS[d].name);
            lv_obj_t *b = reboot_item(c, RB_SYMBOL_SYSTEMS, "system", t, C_ACCENT);
            lv_obj_add_event_cb(b, start_default_cb, LV_EVENT_CLICKED, NULL);
        }
    } else {
        /* boot holds an OS: a plain restart starts it; its name as rb-model.sh read it from its build.prop */
        char held[48] = "";
        if (sscanf(rb_get("boot_holds", ""), "os|%47[^|]", held) != 1) snprintf(held, sizeof held, "the system in boot");
        snprintf(t, sizeof t, "restart into %s", held);
        reboot_to(reboot_item(c, RB_SYMBOL_SYSTEMS, "system", t, C_ACCENT), "reboot,");
    }
    /* RobustBoot in boot: a plain restart reaches it */
    reboot_to(reboot_item(c, LV_SYMBOL_REFRESH, "RobustBoot", "restart this environment", C_ACCENT),
              rb_in_boot() ? "reboot" : "reboot,recovery");
    if (rb_in_boot())   /* the recovery partition: its own RobustBoot */
        reboot_to(reboot_item(c, LV_SYMBOL_SETTINGS, "recovery", "RobustBoot from the recovery partition",
                              C_ACCENT), "reboot,recovery");
    reboot_to(reboot_item(c, LV_SYMBOL_DOWNLOAD, "bootloader", "the bootloader's own fastboot", C_ACCENT), "reboot,bootloader");
    on_tap(reboot_item(c, LV_SYMBOL_USB, "fastbootd", "fastboot in RobustBoot, no restart: also the partitions inside super",
                       C_ACCENT), SCR_FASTBOOT);
    reboot_to(reboot_item(c, LV_SYMBOL_POWER, "power off", "shut the phone down", C_ACCENT), "shutdown,");
    reboot_to(reboot_item(card(s), LV_SYMBOL_WARNING, "emergency download (EDL)",
                          "Qualcomm 9008, for unbricking", C_RED), "reboot,edl");
    const char *slot = rb_get("slot", NULL);   /* A/B phones only (BOOT_AB in the device profile) */
    if (slot) {
        char t[64];
        snprintf(t, sizeof t, "active slot: %s", slot);
        lv_obj_t *sb = reboot_item(c, LV_SYMBOL_SHUFFLE, t, "switch with: bootctl set-active-boot-slot (Terminal)",
                                   C_ACCENT);
        on_tap(sb, SCR_TERMINAL);
    }
    return s;
}
