/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Reboot ---------- */

/* Reboot targets go to init's sys.powerctl. Previews do nothing. */
static void reboot_cb(lv_event_t *e) {
    const char *how = lv_event_get_user_data(e);
    if (!live) return;
    sync();
    char cmd[96];
    snprintf(cmd, sizeof cmd, "setprop sys.powerctl '%s'", how);
    if (system(cmd)) fprintf(stderr, "rb-ui: %s failed\n", cmd);
}

static lv_obj_t *reboot_item(lv_obj_t *parent, const char *sym, const char *title, const char *sub, uint32_t color) {
    lv_obj_t *b = box(parent, C_CARD, R_TILE);
    lv_obj_set_size(b, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(b, 22, 0);
    lv_obj_set_clickable(b, true);
    mark_control(b);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 20, 0);
    text(b, sym, &lv_font_montserrat_36, color);
    lv_obj_t *c = column(box(b, C_CARD, 0), 4);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    text(c, title, &lv_font_montserrat_28, color == C_RED ? C_RED : C_TEXT);
    wrap_text(c, sub, &lv_font_montserrat_20, C_MUTED);
    return b;
}
static void reboot_to(lv_obj_t *b, const char *how) { lv_obj_add_event_cb(b, reboot_cb, LV_EVENT_CLICKED, (void *)how); }

/* System, with RobustBoot in boot: the default system starts now, as the boot menu starts it (its start screen,
 * the launch slot or kexec); a plain restart would only reach RobustBoot's own menu */
static void start_default_cb(lv_event_t *e) {
    (void)e;
    if (!live || load_boots() == 0) return;
    sel_boot = default_boot();   /* the start screen asks "Start EvoX?" first (opened from here, not the menu) */
    lv_async_call(go_now, (void *)(intptr_t)SCR_BOOTING);
}

static lv_obj_t *build_reboot(void) {
    lv_obj_t *s = scroll_screen("Reboot", SCR_HOME);
    char t[160];
    if (rb_in_boot()) {
        /* the systems are boot items: name the default, start it directly */
        int d = load_boots() > 0 ? default_boot() : -1;
        if (d >= 0) {
            snprintf(t, sizeof t, "Start %s now (the default)", BOOTS[d].name);
            lv_obj_t *b = reboot_item(s, LV_SYMBOL_HOME, "System", t, C_ACCENT);
            lv_obj_add_event_cb(b, start_default_cb, LV_EVENT_CLICKED, NULL);
        }
    } else {
        /* boot holds an OS: a plain restart starts it; its name as rb-model.sh read it from its build.prop */
        char held[48] = "";
        if (sscanf(rb_get("boot_holds", ""), "os|%47[^|]", held) != 1) snprintf(held, sizeof held, "the system in boot");
        snprintf(t, sizeof t, "Restart into %s", held);
        reboot_to(reboot_item(s, LV_SYMBOL_HOME, "System", t, C_ACCENT), "reboot,");
    }
    /* RobustBoot in boot: a plain restart reaches it (recovery is the launch slot, holding the last system started) */
    reboot_to(reboot_item(s, LV_SYMBOL_REFRESH, "RobustBoot", "Restart this environment", C_ACCENT),
              rb_in_boot() ? "reboot" : "reboot,recovery");
    if (rb_in_boot())   /* the recovery partition: RobustBoot again, or the last system started (the launch slot) */
        reboot_to(reboot_item(s, LV_SYMBOL_SETTINGS, "Recovery", "RobustBoot from the recovery partition",
                              C_ACCENT), "reboot,recovery");
    reboot_to(reboot_item(s, LV_SYMBOL_DOWNLOAD, "Bootloader", "fastboot mode", C_ACCENT), "reboot,bootloader");
    reboot_to(reboot_item(s, LV_SYMBOL_POWER, "Power off", "Shut the phone down", C_ACCENT), "shutdown,");
    reboot_to(reboot_item(s, LV_SYMBOL_WARNING, "Emergency download (EDL)",
                          "Qualcomm 9008, for unbricking", C_RED), "reboot,edl");
    const char *slot = rb_get("slot", NULL);   /* A/B phones only (BOOT_AB in the device profile) */
    if (slot) {
        char t[64];
        snprintf(t, sizeof t, "Active slot: %s", slot);
        lv_obj_t *sb = reboot_item(s, LV_SYMBOL_SHUFFLE, t, "Switch with: bootctl set-active-boot-slot (Terminal)",
                                   C_ACCENT);
        on_tap(sb, SCR_TERMINAL);
    }
    return s;
}
