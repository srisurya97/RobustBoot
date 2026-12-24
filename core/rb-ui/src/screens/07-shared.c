/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- shared pieces for the screens below ---------- */

static lv_obj_t *section(lv_obj_t *parent, const char *t) {
    char low[64];
    size_t i = 0;
    for (; t[i] && i < sizeof low - 1; i++) low[i] = (char)tolower((unsigned char)t[i]);
    low[i] = 0;
    lv_obj_t *l = text(parent, low, &lv_font_montserrat_20, C_MUTED);
    lv_obj_set_style_pad_top(l, 6, 0);
    return l;
}

static lv_obj_t *toggle_row(lv_obj_t *parent, const char *title, const char *sub, bool on) {
    lv_obj_t *r = row(parent, 12);
    lv_obj_set_style_pad_ver(r, 6, 0);
    lv_obj_t *c = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    text(c, title, &lv_font_montserrat_24, C_TEXT);
    if (sub) wrap_text(c, sub, &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *sw = lv_switch_create(r);
    lv_obj_set_size(sw, 84, 46);
    lv_obj_set_ext_click_area(sw, 10);
    if (on) lv_obj_set_checked(sw, true);
    lv_obj_set_style_bg_color(sw, lv_color_hex(C_ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
    row_taps(r, sw);
    return r;
}

static lv_obj_t *value_row(lv_obj_t *parent, const char *title, const char *value) {
    lv_obj_t *r = row(parent, 12);
    lv_obj_set_style_pad_ver(r, 8, 0);
    text(r, title, &lv_font_montserrat_24, C_TEXT);
    spacer(r);
    text(r, value, &lv_font_montserrat_20, C_ACCENT);
    text(r, LV_SYMBOL_RIGHT, &lv_font_montserrat_20, C_MUTED);
    return r;
}

/* A switch kept in the settings file (key=0|1) */
static void set_switch_cb(lv_event_t *e) {
    rb_setting_set_int(lv_event_get_user_data(e), lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED));
}
static lv_obj_t *setting_switch_as_is(lv_obj_t *p, const char *title, const char *sub, const char *key, int def) {
    lv_obj_t *r = toggle_row(p, title, sub, rb_setting_int(key, rb_get_int(key, def)));
    lv_obj_add_event_cb(lv_obj_get_child(r, -1), set_switch_cb, LV_EVENT_VALUE_CHANGED, (void *)key);
    return r;
}
#define setting_switch(p, title, sub, key, def) setting_switch_as_is(p, OWN(title), OWN(sub), key, def)
/* A switch for a choice that lasts while RobustBoot runs (one install's options) */
static void flag_switch_cb(lv_event_t *e) {
    *(bool *)lv_event_get_user_data(e) = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
}
static lv_obj_t *flag_switch_as_is(lv_obj_t *p, const char *title, const char *sub, bool *v) {
    lv_obj_t *r = toggle_row(p, title, sub, *v);
    lv_obj_add_event_cb(lv_obj_get_child(r, -1), flag_switch_cb, LV_EVENT_VALUE_CHANGED, v);
    return r;
}
#define flag_switch(p, title, sub, v) flag_switch_as_is(p, OWN(title), OWN(sub), v)
/* A setting with a few values: each tap steps to the next, kept in the settings file */
typedef struct { const char *key; const char *const *vals, *const *labels; int n; } cycle_def;
static const char *cfg(const char *key, const char *def) { return rb_setting_str(key, rb_get(key, def)); }
static int cycle_index(const cycle_def *c) {
    const char *cur = cfg(c->key, c->vals[0]);
    for (int i = 0; i < c->n; i++) if (!strcmp(c->vals[i], cur)) return i;
    return 0;
}
static void cycle_cb(lv_event_t *e) {
    const cycle_def *c = lv_event_get_user_data(e);
    rb_setting_set_str(c->key, c->vals[(cycle_index(c) + 1) % c->n]);
    lv_async_call(go_now, (void *)(intptr_t)current);
}
static lv_obj_t *cycle_row_as_is(lv_obj_t *p, const char *title, const cycle_def *c) {
    lv_obj_t *r = value_row(p, title, c->labels[cycle_index(c)]);
    lv_obj_set_clickable(r, true);
    mark_control(r);
    lv_obj_add_event_cb(r, cycle_cb, LV_EVENT_CLICKED, (void *)c);
    return r;
}
#define cycle_row(p, title, c) cycle_row_as_is(p, OWN(title), c)

/* A long screen scrolls under its title bar: the bar is FLOATING (out of the layout, does not scroll), painted with
 * the background, and kept on top (rb_ui_build raises it once the screen is built), so Back is always reachable. */
static lv_obj_t *pinned_bar;
static lv_obj_t *scroll_screen(const char *title, int back) {
    lv_obj_t *s = screen_base();
    scrolls_here(s);
    lv_obj_set_scroll_dir(s, LV_DIR_VER);
    status_bar(s, title, back);
    lv_obj_t *bar = lv_obj_get_child(s, -1);
    lv_obj_set_floating(bar, true);
    /* the back button sits away from the top-left corner, whose touch is unreliable on some panels */
    int top = back >= 0 ? 34 : 12;
    lv_obj_set_style_pad_top(s, top + 64 + 18, 0);          /* room for the bar */
    lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(bar, lv_color_hex(C_BG), 0);
    lv_obj_set_style_pad_top(bar, top, 0);
    lv_obj_set_style_pad_hor(bar, PAD, 0);
    if (back >= 0) lv_obj_set_style_pad_left(bar, PAD + 26, 0);
    lv_obj_set_size(bar, W, top + 64);
    lv_obj_set_pos(bar, -PAD, -(top + 64 + 18));
    pinned_bar = bar;
    return s;
}

/* ---------- bottom navigation bar (Back + Home), on content screens ---------- */
#define NAVBAR_H 88
/* run after the current event (go_now deletes the screen the button lives on; see the note by go_now) */
static void nav_back_do(void *u) {
    (void)u;
    if (current == SCR_FILES && cwd_stor >= 0 && cwd_stor < nstor && strcmp(cwd, STOR[cwd_stor].path)) {   /* in a folder: up one */
        open_entry = -2;
        go_now((void *)(intptr_t)SCR_FILES);
        return;
    }
    if (nav_hp > 0) { nav_back_move = true; go_now((void *)(intptr_t)nav_hist[--nav_hp]); }
    else go_now((void *)(intptr_t)(screen_back >= 0 ? screen_back : SCR_HOME));
}
static void nav_home_do(void *u) { (void)u; nav_hp = 0; nav_back_move = true; go_now((void *)(intptr_t)SCR_HOME); }
static void nav_back_cb(lv_event_t *e) { (void)e; if (stray_tap()) return; lv_async_call(nav_back_do, NULL); }
static void nav_home_cb(lv_event_t *e) { (void)e; lv_async_call(nav_home_do, NULL); }

static bool scr_has_navbar(lv_obj_t *s, int scr) {
    switch (scr) {   /* full-screen / self-contained flows have no room (or no need) for it */
    case SCR_SPLASH: case SCR_BOOTING: case SCR_OP:
    case SCR_HOME: case SCR_LOCK: case SCR_BOOTMENU:   /* top-level / full-screen: their own roots, no Back/Home */
    case SCR_WIPE_CONFIRM: case SCR_PART_SHEET: case SCR_CARD_PART:   /* a dimmed sheet rises over these; a floating bar would sit on it */
        return false;
    case SCR_TERMINAL: return true;   /* build_terminal leaves the room, keyboard shown or not */
    default: break;
    }
    /* a screen whose bottom is a full on-screen keyboard: skip, the keyboard owns that space */
    for (uint32_t i = 0; i < lv_obj_get_child_count(s); i++)
        if (lv_obj_check_type(lv_obj_get_child(s, i), &lv_keyboard_class)) return false;
    return true;
}

static lv_obj_t *nav_button(lv_obj_t *bar, const char *sym, const char *label, lv_event_cb_t cb) {
    lv_obj_t *b = box(bar, C_CARD2, R_IN);
    lv_obj_set_size(b, 300, 64);
    lv_obj_set_flex_flow(b, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(b, 12, 0);
    text(b, sym, &lv_font_montserrat_28, C_TEXT);
    text(b, label, &lv_font_montserrat_24, C_TEXT);
    lv_obj_set_clickable(b, true);
    lv_obj_set_ext_click_area(b, 10);
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    return b;
}

/* A floating bar pinned to the screen's bottom edge. Reserves bottom padding first so it never covers content
 * (a column is pushed up; a scroll screen gains scroll room). Positioned relative to the content origin, so it
 * lands at the same screen place whatever the (possibly large) top padding a scroll screen set. */
static lv_obj_t *sheet_dim;   /* the open sheet (sheet_over): it ends where the bar at the bottom begins */
static void add_nav_bar(lv_obj_t *s, int scr) {
    lv_obj_t *sheet = sheet_dim;
    sheet_dim = NULL;
    if (!scr_has_navbar(s, scr)) return;
    if (back_btn) {
        lv_obj_t *r = lv_obj_get_parent(back_btn);
        lv_obj_set_style_pad_left(r, lv_obj_get_style_pad_right(r, 0), 0);
        /* the bar sat lower only for that button: up, as on the home screen */
        if (lv_obj_is_floating(r)) {   /* scroll_screen: pinned, with the room for it in the screen's top */
            const int top = 12;
            lv_obj_set_style_pad_top(s, top + 64 + 18, 0);
            lv_obj_set_style_pad_top(r, top, 0);
            lv_obj_set_height(r, top + 64);
            lv_obj_set_y(r, -(top + 64 + 18));
        } else {
            lv_obj_set_style_pad_top(r, 0, 0);
            lv_obj_set_height(r, 64);
        }
        lv_obj_delete(back_btn);
        back_btn = NULL;
    }
    if (scr != SCR_TERMINAL) lv_obj_set_style_pad_bottom(s, lv_obj_get_style_pad_bottom(s, 0) + NAVBAR_H + 14, 0);

    if (sheet) {
        lv_obj_set_y(sheet, -lv_obj_get_style_pad_top(s, 0));
        lv_obj_set_height(sheet, H - NAVBAR_H);
    }
    lv_obj_t *bar = box(s, C_CARD, 0);
    lv_obj_set_floating(bar, true);
    lv_obj_set_size(bar, W, NAVBAR_H);
    lv_obj_set_pos(bar, -lv_obj_get_style_pad_left(s, 0), H - NAVBAR_H - lv_obj_get_style_pad_top(s, 0));
    lv_obj_set_style_border_width(bar, 1, 0);
    lv_obj_set_style_border_color(bar, lv_color_hex(C_LINE), 0);
    lv_obj_set_style_border_side(bar, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_flex_flow(bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(bar, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    nav_button(bar, LV_SYMBOL_LEFT, "back", nav_back_cb);
    nav_button(bar, LV_SYMBOL_HOME, "home", nav_home_cb);
    lv_obj_move_foreground(bar);
}

static lv_obj_t *action_row_as_is(lv_obj_t *parent, const char *sym, uint32_t color, const char *title, const char *sub,
                            const char *btn, uint32_t btn_color, int target) {
    lv_obj_t *r = row(parent, 14);
    lv_obj_set_style_pad_ver(r, 6, 0);
    text(r, sym, &lv_font_montserrat_28, color);
    lv_obj_t *c = column(box(r, C_CARD, 0), 2);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(c, 1);
    text(c, title, &lv_font_montserrat_24, C_TEXT);
    if (sub) wrap_text(c, sub, &lv_font_montserrat_20, C_MUTED);
    lv_obj_t *b = small_button(r, btn, btn_color);
    if (target >= 0) on_tap(b, target);
    return b;
}
#define action_row(parent, sym, color, title, sub, btn, btn_color, target) action_row_as_is(parent, sym, color, OWN(title), OWN(sub), OWN(btn), btn_color, target)

/* A sheet rising from the bottom over a dimmed screen; tapping outside goes to close_to */
static lv_obj_t *sheet_over(lv_obj_t *s, int close_to) {
    lv_obj_t *dim = box(s, 0x000000, 0);
    lv_obj_set_floating(dim, true);   /* it stays while the screen under it is scrolled */
    sheet_dim = dim;
    lv_obj_set_style_bg_opa(dim, LV_OPA_70, 0);
    lv_obj_set_size(dim, W, H);
    lv_obj_set_pos(dim, -PAD, -lv_obj_get_style_pad_top(s, 0));   /* a scrolling screen has more room at its top */
    on_tap(dim, close_to);
    lv_obj_t *d = column(box(dim, C_CARD2, 26), R_IN);
    lv_obj_set_size(d, W, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(d, 28, 0);
    lv_obj_set_style_pad_bottom(d, 40, 0);
    lv_obj_set_style_max_height(d, H - NAVBAR_H - 60, 0);
    lv_obj_align(d, LV_ALIGN_BOTTOM_MID, 0, 26);
    lv_obj_set_clickable(d, true);   /* taps on the sheet itself do not close it */
    return d;
}
