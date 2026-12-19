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
    lv_obj_t *b = box(parent, C_CARD, 20);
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

static lv_obj_t *build_reboot(void) {
    lv_obj_t *s = scroll_screen("Reboot", SCR_HOME);
    reboot_to(reboot_item(s, LV_SYMBOL_HOME, "System", rb_get("os_name", "Android"), C_ACCENT), "reboot,");
    /* RobustBoot in boot: a plain restart reaches it (recovery is the launch slot, holding the last system started) */
    reboot_to(reboot_item(s, LV_SYMBOL_REFRESH, "RobustBoot", "Restart this environment", C_ACCENT),
              rb_in_boot() ? "reboot" : "reboot,recovery");
    if (rb_in_boot())   /* the recovery partition: RobustBoot again, started as recovery (TWRP's full start, /data unlocked) */
        reboot_to(reboot_item(s, LV_SYMBOL_SETTINGS, "Recovery", "RobustBoot as recovery: full start, /data unlocked",
                              C_ACCENT), "reboot,recovery");
    reboot_to(reboot_item(s, LV_SYMBOL_DOWNLOAD, "Bootloader", "fastboot mode", C_ACCENT), "reboot,bootloader");
    reboot_to(reboot_item(s, LV_SYMBOL_DRIVE, "Fastboot (userspace)", "fastbootd, for partitions inside super",
                          C_ACCENT), "reboot,fastboot");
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
