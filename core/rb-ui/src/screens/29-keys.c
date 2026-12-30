/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- keys: Volume Up / Down move between the controls in screen order, Power presses ---------- */
static lv_group_t *keys;
static int keys_collect(lv_obj_t *o, bool top) {
    if (lv_obj_is_hidden(o)) return 0;
    bool kb = lv_obj_check_type(o, &lv_keyboard_class) || lv_obj_check_type(o, &lv_textarea_class);   /* touch */
    bool widget = lv_obj_check_type(o, &lv_button_class) || lv_obj_check_type(o, &lv_switch_class) ||
                  lv_obj_check_type(o, &lv_checkbox_class) || lv_obj_check_type(o, &lv_slider_class);
    int n = 0;
    if (!top && !kb && lv_obj_is_clickable(o) && (widget || lv_obj_get_event_count(o) > 0)) {
        lv_group_add_obj(keys, o);
        lv_obj_set_style_outline_width(o, 4, LV_STATE_FOCUS_KEY);
        lv_obj_set_style_outline_color(o, lv_color_hex(C_ACCENT), LV_STATE_FOCUS_KEY);
        lv_obj_set_style_outline_pad(o, -4, LV_STATE_FOCUS_KEY);   /* inside the edge: a card cannot clip it */
        n++;
    }
    if (kb) return n;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) n += keys_collect(lv_obj_get_child(o, i), false);
    return n;
}
static void keys_fill(lv_obj_t *scr) {
    if (!keys) return;
    lv_group_remove_all_objs(keys);
    keys_collect(scr, true);
    /* the boot menu: its rows come first; the default one has the focus */
    if (current == SCR_BOOTMENU && default_boot() > 0)
        for (int k = 0; k < default_boot(); k++) lv_group_focus_next(keys);
}

/* The first key on a screen only shows where the focus is (it was not drawn): it moves and presses nothing */
bool rb_ui_key_first(void) {
    lv_obj_t *f = keys ? lv_group_get_focused(keys) : NULL;
    if (!f || lv_obj_has_state(f, LV_STATE_FOCUS_KEY)) return false;
    lv_obj_add_state(f, LV_STATE_FOCUS_KEY);
    lv_obj_scroll_to_view_recursive(f, LV_ANIM_ON);
    lv_display_trigger_activity(NULL);
    return true;
}
void rb_ui_keys(lv_group_t *g) { keys = g; keys_fill(lv_screen_active()); }   /* after the first screen */

/* USB keyboards (HID, main.c): Esc goes back as the screen's back button does; typed text goes into the screen's
 * text field, and Enter confirms it as the on-screen keyboard's OK does (LV_EVENT_READY) */
void rb_ui_back(void) {
    if (addon_back()) return;
    if (screen_back >= 0 && current != SCR_OP) lv_async_call(go_now, (void *)(intptr_t)screen_back);
}
/* The keys below the screen, on phones that have them: the same as Back and Home at the bottom of our screens. Not while
 * something runs, and never past the lock. */
void rb_ui_nav_key(bool home) {
    switch (current) {
    case SCR_SPLASH: case SCR_BOOTING: case SCR_OP: case SCR_LOCK: return;
    case SCR_HOME: case SCR_BOOTMENU: if (home) return; break;
    default: break;
    }
    if (home) lv_async_call(nav_home_do, NULL);
    else if (scr_has_navbar(lv_screen_active(), current)) lv_async_call(nav_back_do, NULL);
    else rb_ui_back();
}
static lv_obj_t *find_textarea(lv_obj_t *o) {
    if (lv_obj_is_hidden(o)) return NULL;
    if (lv_obj_check_type(o, &lv_textarea_class)) return o;
    for (uint32_t i = 0; i < lv_obj_get_child_count(o); i++) {
        lv_obj_t *t = find_textarea(lv_obj_get_child(o, i));
        if (t) return t;
    }
    return NULL;
}
bool rb_ui_type(uint32_t c) {   /* a character, or 8 (Backspace), 127 (Delete), 10 (Enter): false when no text field */
    lv_obj_t *ta = find_textarea(lv_screen_active());
    if (!ta) return false;
    if (c == 8) lv_textarea_delete_char(ta);
    else if (c == 127) lv_textarea_delete_char_forward(ta);
    else if (c == 10) lv_obj_send_event(ta, LV_EVENT_READY, NULL);
    else if (c >= 32 && c < 127) lv_textarea_add_char(ta, c);
    lv_display_trigger_activity(NULL);
    return true;
}

int rb_ui_splash_screen(void) { return current = SCR_SPLASH; }

lv_obj_t *rb_ui_build(int i) {
    theme_widgets();
    npicks = 0;
    /* While locked only the lock screen and the boot menu are built */
    if (locked && i != SCR_LOCK && i != SCR_BOOTMENU && i != SCR_BOOTING) {
        lock_return = i;
        lock_mode = 0;
        current = i = SCR_LOCK;
    }
    pinned_bar = title_lbl = NULL;
    lv_obj_t *scr = SCREENS[i].build();
    if (pinned_bar && !sheet_dim) lv_obj_move_foreground(pinned_bar);
    pinned_bar = NULL;
    add_nav_bar(scr, i);
    title_fit();
    log_pane_fit();
    return scr;
}
