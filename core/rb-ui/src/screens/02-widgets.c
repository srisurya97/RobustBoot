/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- building blocks ---------- */

static int accent_now(void) {   /* saved by name, so a longer list later keeps the choice */
    const char *n = rb_setting_str("accent", "lime");
    for (int i = 0; i < NACCENTS; i++) if (!strcmp(ACCENTS[i].name, n)) return i;
    return 0;
}
static bool ground_white(void) { return !strcmp(rb_setting_str("ground", "black"), "white"); }
static void theme_load(void) { theme_set(ground_white(), ACCENTS[accent_now()].c); }
static void theme_widgets(void) {   /* LVGL's own widgets (tick boxes, switches, keys) in the accent too; before a screen is built */
    static uint32_t have = 1;
    lv_display_t *d = lv_display_get_default();
    if (!d || have == (C_ACCENT | TH.white << 24)) return;
    have = C_ACCENT | TH.white << 24;
    lv_display_set_theme(d, lv_theme_default_init(d, lv_color_hex(C_ACCENT), lv_color_hex(C_RED), !TH.white, LV_FONT_DEFAULT));
}

static lv_obj_t *box(lv_obj_t *parent, uint32_t bg, int radius) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    /* Plain LVGL objects are clickable by default, so a decorative box would swallow taps meant for the
     * tile or button around it. Layout objects never take taps; on_tap() makes the real targets clickable. */
    lv_obj_set_clickable(o, false);
    /* a square box in a surface's colour only lays things out: what is under it shows */
    if (radius || (bg != C_CARD && bg != C_CARD2)) lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_radius(o, radius, 0);
    if (bg == C_CARD && radius >= R_IN && radius <= R_CARD) {   /* a surface of its own: the thin edge */
        lv_obj_set_style_border_width(o, 2, 0);
        lv_obj_set_style_border_color(o, lv_color_hex(C_LINE), 0);
    }
    lv_obj_set_scrollable(o, false);
    return o;
}

/* A pane that scrolls: it takes the finger itself. box() makes layout untouchable, so a drag that did not start on one of
 * its buttons or tick boxes used to go past the pane and scroll nothing. */
static void scrolls_here(lv_obj_t *o) {
    lv_obj_set_scrollable(o, true);
    lv_obj_set_clickable(o, true);
}

/* A row with a tick box or a switch: a tap anywhere on it is a tap on the box */
static bool stray_tap(void);
static void row_box_cb(lv_event_t *e) {
    lv_obj_t *b = lv_event_get_user_data(e);
    if (stray_tap() || lv_obj_has_state(b, LV_STATE_DISABLED)) return;
    lv_obj_set_checked(b, !lv_obj_has_state(b, LV_STATE_CHECKED));
    lv_obj_send_event(b, LV_EVENT_VALUE_CHANGED, NULL);
}
static void row_taps(lv_obj_t *r, lv_obj_t *box_) {
    lv_obj_set_clickable(r, true);
    lv_obj_add_event_cb(r, row_box_cb, LV_EVENT_CLICKED, box_);
}

static lv_obj_t *column(lv_obj_t *o, int gap) {
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(o, gap, 0);
    return o;
}

static lv_obj_t *row(lv_obj_t *parent, int gap) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_clickable(o, false);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_size(o, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, gap, 0);
    return o;
}

/* A full-width coloured strip that lays its children out in a row */
static lv_obj_t *row_box(lv_obj_t *parent, uint32_t bg, int radius, int gap) {
    lv_obj_t *o = box(parent, bg, radius);
    lv_obj_set_size(o, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(o, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(o, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(o, gap, 0);
    return o;
}

static lv_obj_t *spacer(lv_obj_t *parent) {
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_clickable(o, false);
    lv_obj_set_height(o, 1);
    lv_obj_set_flex_grow(o, 1);
    return o;
}

static lv_obj_t *text_as_is(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t color) {
    lv_obj_t *l = lv_label_create(parent);
    lv_label_set_text(l, s);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(th_ink(color)), 0);
    return l;
}

/* Words written in the code are RobustBoot's own and speak in lowercase; anything built at run time (files, networks,
 * paths, a system's name) is shown as it is. */
#define OWN(s) (__builtin_constant_p(s) ? th_lower(s) : (s))
#define text(p, s, f, c) text_as_is(p, OWN(s), f, c)
static lv_obj_t *wrap_text_as_is(lv_obj_t *parent, const char *s, const lv_font_t *font, uint32_t color) {
    lv_obj_t *l = text(parent, s, font, color);
    lv_obj_set_width(l, LV_PCT(100));
    lv_label_set_long_mode(l, LV_LABEL_LONG_WRAP);
    return l;
}
#define wrap_text(p, s, f, c) wrap_text_as_is(p, OWN(s), f, c)

static lv_obj_t *card(lv_obj_t *parent) {
    lv_obj_t *c = column(box(parent, C_CARD, R_CARD), 12);
    lv_obj_set_size(c, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(c, 26, 0);
    lv_obj_set_style_pad_ver(c, 22, 0);
    return c;
}
/* on what does it lie: 0 the screen, 1 a card, 2 a sheet */
static int lies_on(lv_obj_t *o) {
    for (; o; o = lv_obj_get_parent(o))
        if (lv_obj_get_style_radius(o, 0) == R_CARD)
            return lv_color_to_u32(lv_obj_get_style_bg_color(o, 0)) == (0xff000000 | C_CARD2) ? 2 : 1;
    return 0;
}
/* one of a card's rows: room above and below, and a hairline between it and the row before */
static lv_obj_t *list_row(lv_obj_t *r) {
    lv_obj_t *p = lv_obj_get_parent(r);
    int gap = lv_obj_get_style_pad_row(p, 0), i = lv_obj_get_index(r);
    bool after_row = i > 0 && !lv_obj_check_type(lv_obj_get_child(p, i - 1), &lv_label_class);
    lv_obj_set_style_pad_top(r, after_row ? 16 : 6, 0);
    lv_obj_set_style_pad_bottom(r, gap < 14 ? 16 - gap : 2, 0);
    if (after_row) {
        lv_obj_set_style_border_width(r, 2, 0);
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_TOP, 0);
        lv_obj_set_style_border_color(r, lv_color_hex(lies_on(p) == 2 ? th_mix(C_CARD2, C_TEXT, 14) : C_HAIR), 0);
    }
    return r;
}

/* LVGL's own controls in our shape. A tick box: 24 dp, rounded like anything inside a card */
static lv_obj_t *tick_box(lv_obj_t *parent) {
    lv_obj_t *cb = lv_checkbox_create(parent);
    lv_obj_set_style_text_font(cb, F_ROW, 0);
    lv_obj_set_style_text_color(cb, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_pad_column(cb, 18, 0);
    const lv_style_selector_t in = LV_PART_INDICATOR, on = LV_PART_INDICATOR | LV_STATE_CHECKED;
    lv_obj_set_style_text_font(cb, F_TINY, in);
    lv_obj_set_style_pad_all(cb, 9, in);
    lv_obj_set_style_radius(cb, R_IN, in);
    lv_obj_set_style_border_width(cb, 4, in);
    lv_obj_set_style_border_color(cb, lv_color_hex(C_MUTED), in);
    lv_obj_set_style_bg_opa(cb, LV_OPA_TRANSP, in);
    lv_obj_set_style_bg_opa(cb, LV_OPA_COVER, on);
    lv_obj_set_style_bg_color(cb, lv_color_hex(C_ACCENT), on);
    lv_obj_set_style_border_color(cb, lv_color_hex(C_ACCENT), on);
    lv_obj_set_style_text_color(cb, lv_color_hex(th_on(C_ACCENT)), on);
    lv_obj_set_ext_click_area(cb, 16);
    return cb;
}
static lv_obj_t *toggle(lv_obj_t *parent) {
    lv_obj_t *sw = lv_switch_create(parent);
    lv_obj_set_size(sw, 100, 56);
    lv_obj_set_ext_click_area(sw, 16);
    lv_obj_set_style_bg_color(sw, lv_color_hex(th_mix(C_CARD, C_TEXT, 28)), 0);
    lv_obj_set_style_bg_color(sw, lv_color_hex(C_ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(sw, lv_color_hex(0xffffff), LV_PART_KNOB);
    lv_obj_set_style_pad_all(sw, -6, LV_PART_KNOB);
    return sw;
}
/* where one types: the accent's edge says it has the keyboard */
static lv_obj_t *field(lv_obj_t *parent) {
    lv_obj_t *ta = lv_textarea_create(parent);
    lv_obj_set_style_bg_color(ta, lv_color_hex(C_CARD), 0);
    lv_obj_set_style_text_color(ta, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_text_font(ta, F_BIG, 0);
    lv_obj_set_style_radius(ta, lies_on(parent) == 1 ? R_IN : R_TILE, 0);
    lv_obj_set_style_border_width(ta, 4, 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_outline_width(ta, 0, LV_STATE_FOCUSED);
    lv_obj_set_style_outline_width(ta, 0, LV_STATE_FOCUS_KEY);
    lv_obj_set_scrollbar_mode(ta, LV_SCROLLBAR_MODE_OFF);
    lv_obj_set_style_pad_hor(ta, 24, 0);
    lv_obj_set_style_pad_ver(ta, 26, 0);
    lv_obj_set_style_border_color(ta, lv_color_hex(C_ACCENT), LV_PART_CURSOR | LV_STATE_FOCUSED);
    return ta;
}
static lv_obj_t *slider(lv_obj_t *parent) {
    lv_obj_t *sl = lv_slider_create(parent);
    lv_obj_set_height(sl, 10);
    lv_obj_set_style_bg_opa(sl, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(sl, lv_color_hex(th_mix(C_CARD, C_TEXT, 24)), 0);
    lv_obj_set_style_bg_color(sl, lv_color_hex(C_ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(sl, lv_color_hex(C_ACCENT), LV_PART_KNOB);
    lv_obj_set_style_pad_all(sl, 14, LV_PART_KNOB);
    lv_obj_set_style_margin_ver(sl, 16, 0);
    lv_obj_set_style_margin_hor(sl, 14, 0);
    lv_obj_set_ext_click_area(sl, 28);
    return sl;
}
/* what is typed on a computer: monospaced, on black (raised on a white ground) */
static lv_obj_t *code_box(lv_obj_t *parent) {
    lv_obj_t *o = box(parent, TH.white ? C_CARD2 : C_BG, R_IN);
    lv_obj_set_size(o, LV_PCT(100), LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(o, 20, 0);
    lv_obj_set_style_border_width(o, 0, 0);
    return o;
}
/* one of several: a ring, filled when it is the one */
static lv_obj_t *radio(lv_obj_t *parent, bool on) {
    lv_obj_t *o = box(parent, C_BG, LV_RADIUS_CIRCLE);
    lv_obj_set_size(o, 44, 44);
    lv_obj_set_style_bg_opa(o, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(o, on ? 14 : 4, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(on ? C_ACCENT : C_MUTED), 0);
    return o;
}
/* a small square of a partition's or a system's colour */
static lv_obj_t *dot(lv_obj_t *parent, uint32_t color) {
    lv_obj_t *o = box(parent, color, 6);
    lv_obj_set_size(o, 20, 20);
    return o;
}

static lv_obj_t *chip(lv_obj_t *parent, const char *s, uint32_t color) {
    lv_obj_t *c = box(parent, th_mix(C_CARD, color, 18), R_IN);
    lv_obj_set_style_border_width(c, 0, 0);
    lv_obj_set_size(c, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_hor(c, 14, 0);
    lv_obj_set_style_pad_ver(c, 6, 0);
    text(c, th_lower(s), F_SMALL, color);
    return c;
}

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
/* A control: the preview's audit (main.c) reports any that nothing listens to */
static void mark_control(lv_obj_t *o) {
    lv_obj_add_flag(o, LV_OBJ_FLAG_USER_1);
    /* held: 0.97 of its size, in 120 ms; no ripple, no colour change */
    static const lv_style_prop_t P[] = {LV_STYLE_TRANSFORM_SCALE_X, LV_STYLE_TRANSFORM_SCALE_Y, 0};
    static lv_style_transition_dsc_t T;
    if (!T.props) lv_style_transition_dsc_init(&T, P, lv_anim_path_ease_out, 120, 0, NULL);
    lv_obj_set_style_transform_pivot_x(o, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(o, LV_PCT(50), 0);
    lv_obj_set_style_transform_scale(o, 248, LV_STATE_PRESSED);
    lv_obj_set_style_transition(o, &T, 0);
    lv_obj_set_style_transition(o, &T, LV_STATE_PRESSED);
}
#pragma GCC diagnostic pop

static lv_obj_t *button(lv_obj_t *parent, const char *s, uint32_t bg, uint32_t fg, int h) {
    if (bg != C_CARD && bg != C_CARD2 && bg != C_BG && fg == 0xffffff) fg = th_on(bg);
    int on = lies_on(parent);
    if (on == 2 && bg == C_CARD2) bg = th_mix(C_CARD2, C_TEXT, 12);
    lv_obj_t *b = box(parent, bg, on == 1 ? R_IN : R_TILE);
    lv_obj_set_size(b, LV_PCT(100), h < 88 ? 88 : h);
    lv_obj_set_clickable(b, true);
    mark_control(b);
    lv_obj_t *l = text(b, th_lower(s), h <= 72 ? F_ROW : F_BIG, fg);   /* the small ones: several side by side */
    lv_obj_center(l);
    return b;
}

/* ---- the on-screen keyboard: a phone's layout, a numbers row on every page, shell symbols on 1# ---- */
/* every key acts on release: a page key acting on press let the release type the new page's key under the finger */
#define KB_T LV_BUTTONMATRIX_CTRL_CLICK_TRIG
#define KB_K(w) (KB_T | LV_BUTTONMATRIX_CTRL_POPOVER | (w))   /* a character key, w units wide */
#define KB_F(w) (KB_T | LV_BUTTONMATRIX_CTRL_CHECKED | (w))   /* a function key (drawn darker) */
static const char *const KB_LOWER[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "q", "w", "e", "r", "t", "y", "u", "i", "o", "p", "\n",
    "a", "s", "d", "f", "g", "h", "j", "k", "l", "\n",
    "ABC", "z", "x", "c", "v", "b", "n", "m", LV_SYMBOL_BACKSPACE, "\n",
    "1#", "/", "-", " ", ".", LV_SYMBOL_NEW_LINE, ""};
static const char *const KB_UPPER[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "Q", "W", "E", "R", "T", "Y", "U", "I", "O", "P", "\n",
    "A", "S", "D", "F", "G", "H", "J", "K", "L", "\n",
    "abc", "Z", "X", "C", "V", "B", "N", "M", LV_SYMBOL_BACKSPACE, "\n",
    "1#", "/", "-", " ", ".", LV_SYMBOL_NEW_LINE, ""};
/* abc lies where 1# was: the same place leads there and back */
static const char *const KB_SYMBOLS[] = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "\n",
    "@", "#", "$", "_", "&", "-", "+", "(", ")", "/", "\n",
    "*", "\"", "'", ":", ";", "!", "?", "=", "%", "\n",
    "[", "]", "{", "}", "<", ">", "\\", "|", LV_SYMBOL_BACKSPACE, "\n",
    "abc", ",", "~", " ", "`", "^", LV_SYMBOL_NEW_LINE, ""};
static const lv_buttonmatrix_ctrl_t KB_CTRL[] = {   /* the letter pages */
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_F(3), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_F(3),
    KB_F(3), KB_K(2), KB_K(2), KB_T | 8, KB_K(2), KB_F(3)};
static const lv_buttonmatrix_ctrl_t KB_CTRL_SYM[] = {
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1), KB_K(1),
    KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_K(2), KB_F(4),
    KB_F(3), KB_K(2), KB_K(2), KB_T | 6, KB_K(2), KB_K(2), KB_F(3)};
static void kb_shift_once(lv_event_t *e) {   /* Shift is for one letter, as on a phone */
    lv_obj_t *kb = lv_event_get_target(e);
    if (lv_keyboard_get_mode(kb) != LV_KEYBOARD_MODE_TEXT_UPPER) return;
    const char *t = lv_buttonmatrix_get_button_text(kb, lv_buttonmatrix_get_selected_button(kb));
    if (t && t[0] >= 'A' && t[0] <= 'Z' && !t[1]) lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
}
/* the keys, their look and their size; what a key does is up to the caller */
static lv_obj_t *keyboard_bare(lv_obj_t *s, int h, int pad, int rows) {
    lv_obj_t *kb = lv_keyboard_create(s);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_LOWER, KB_LOWER, KB_CTRL);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_UPPER, KB_UPPER, KB_CTRL);
    lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_SPECIAL, KB_SYMBOLS, KB_CTRL_SYM);
    lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
    lv_keyboard_set_popovers(kb, true);
    lv_obj_set_size(kb, LV_PCT(100), h);
    lv_obj_set_style_pad_all(kb, pad, 0);
    lv_obj_set_style_pad_row(kb, rows, 0);
    lv_obj_set_style_pad_column(kb, 6, 0);
    lv_obj_set_style_radius(kb, R_IN, LV_PART_ITEMS);
    lv_obj_set_style_text_font(kb, F_BIG, 0);
    lv_obj_set_style_bg_color(kb, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_color(kb, lv_color_hex(C_CARD2), LV_PART_ITEMS);
    lv_obj_set_style_text_color(kb, lv_color_hex(C_TEXT), LV_PART_ITEMS);
    lv_obj_set_style_shadow_width(kb, 0, LV_PART_ITEMS);
    lv_obj_set_style_bg_color(kb, lv_color_hex(th_mix(C_CARD2, C_TEXT, 8)), LV_PART_ITEMS | LV_STATE_CHECKED);
    lv_obj_set_style_bg_color(kb, lv_color_hex(C_ACCENT), LV_PART_ITEMS | LV_STATE_PRESSED);
    lv_obj_set_style_text_color(kb, lv_color_hex(th_on(C_ACCENT)), LV_PART_ITEMS | LV_STATE_PRESSED);
    return kb;
}
/* at the bottom of a column screen, typing into ta; Enter sends ta's READY */
static lv_obj_t *keyboard(lv_obj_t *s, lv_obj_t *ta) {
    bool grows = false;   /* something above takes the free height already (the terminal's output) */
    for (uint32_t i = 0; i < lv_obj_get_child_count(s); i++) grows |= lv_obj_get_style_flex_grow(lv_obj_get_child(s, i), 0) > 0;
    if (!grows) spacer(s);
    lv_obj_t *kb = keyboard_bare(s, 540, 6, 10);
    lv_obj_update_layout(s);   /* where little height is left: lower keys, not a row under the screen's edge */
    int over = lv_obj_get_y2(kb) + lv_obj_get_style_pad_top(s, 0) - (H - 16);
    if (over > 0) lv_obj_set_height(kb, LV_MAX(300, 540 - over));
    lv_obj_add_event_cb(kb, kb_shift_once, LV_EVENT_VALUE_CHANGED, NULL);
    lv_keyboard_set_textarea(kb, ta);
    return kb;
}

static lv_obj_t *screen_base(void) {
    lv_obj_t *s = lv_obj_create(NULL);
    lv_obj_set_style_bg_color(s, lv_color_hex(C_BG), 0);
    lv_obj_set_style_pad_all(s, PAD, 0);
    lv_obj_set_style_pad_top(s, 12, 0);
    column(s, 18);
    lv_obj_set_scrollbar_mode(s, LV_SCROLLBAR_MODE_OFF);
    return s;
}

/* Wi-Fi as rb-wifi.sh reports it (/tmp/rb-wifi.state; previews: the model's wifi_state).
 * Returns 0 off, 1 starting or on, 2 connecting, 3 connected, -1 failed; detail: the rest of the line. */
static int wifi_state(char *detail, int len) {
    char l[200] = "";
    if (live) { if (rb_read_line("/tmp/rb-wifi.state", l, sizeof l)) snprintf(l, sizeof l, "off"); }
    else snprintf(l, sizeof l, "%s", rb_get("wifi_state", "off"));
    const char *sp = strchr(l, ' ');
    if (detail) snprintf(detail, len, "%s", sp ? sp + 1 : "");
    return !strncmp(l, "connected", 9) ? 3 : !strncmp(l, "connecting", 10) ? 2 : !strncmp(l, "fail", 4) ? -1 : !strncmp(l, "nojoin", 6) ? 4
         : !strncmp(l, "off", 3) ? 0 : 1;
}

/* The hottest CPU sensor in degrees, 0 when the kernel shows none. Their files are looked up once: a kernel lists dozens
 * of zones, and reading some of them (chargers, radios) is slow. */
static int cpu_temp(void) {
    static char zone[12][64];
    static int n = -1;
    char p[64], l[32];
    if (!live) return rb_get_int("cpu_temp", 0);
    if (n < 0) {
        n = 0;
        for (int i = 0; i < 100 && n < 12; i++) {
            snprintf(p, sizeof p, "/sys/class/thermal/thermal_zone%d/type", i);
            if (rb_read_line(p, l, sizeof l)) break;
            if (strstr(l, "cpu")) snprintf(zone[n++], sizeof zone[0], "/sys/class/thermal/thermal_zone%d/temp", i);
        }
    }
    int max = 0;
    for (int i = 0; i < n; i++) {
        if (rb_read_line(zone[i], l, sizeof l)) continue;
        int t = atoi(l);
        if (t > 1000) t /= 1000;   /* thousandths, or whole degrees on older kernels */
        if (t > max && t < 150) max = t;
    }
    return max;
}
/* The status bar's own values, brought up to date every few seconds without redrawing the screen */
static lv_obj_t *sb_temp, *sb_bat, *sb_clock;
static lv_timer_t *sb_timer;
static void label_to(lv_obj_t *l, const char *t) { if (l && strcmp(lv_label_get_text(l), t)) lv_label_set_text(l, t); }
static lv_obj_t *sb_load;   /* a plugin's download, on every screen */
static void addon_state(char *out, size_t n);
static void addon_open_cb(lv_event_t *e);
static void sb_gone(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    if (o == sb_load) sb_load = NULL;
    if (o == sb_temp) sb_temp = NULL;
    if (o == sb_bat) sb_bat = NULL;
    if (o == sb_clock) sb_clock = NULL;
}
static void sb_update(lv_timer_t *t) {
    (void)t;
    char b[48], cap[16];
    if (sb_load) {
        addon_state(b, sizeof b);
        label_to(sb_load, b);
        lv_obj_set_hidden(sb_load, !b[0]);
        if (sb_temp) lv_obj_set_hidden(sb_temp, b[0] && current == SCR_HOME && W < 900);   /* beside the logo there is room for one; Home shows it below too */
    }
    if (!sb_bat) return;   /* (called when a download moves on, on any screen) */
    int c = cpu_temp();
    if (sb_temp) {
        snprintf(b, sizeof b, "%d\xC2\xB0", c);
        label_to(sb_temp, c ? b : "");
        lv_obj_set_style_text_color(sb_temp, lv_color_hex(th_ink(c >= 80 ? C_RED : c >= 70 ? C_AMBER : C_TEXT)), 0);
    }
    int bat = rb_get_int("battery", 0);   /* on the phone the kernel's own fuel gauge, the same file the Battery add-on shows */
    if (live && !rb_read_line(rb_get("battery_file", "/sys/class/power_supply/battery/capacity"), cap, sizeof cap)) bat = atoi(cap);
    snprintf(b, sizeof b, "%s %d%%", bat > 75 ? LV_SYMBOL_BATTERY_FULL : bat > 50 ? LV_SYMBOL_BATTERY_3
                          : bat > 25 ? LV_SYMBOL_BATTERY_2 : LV_SYMBOL_BATTERY_1, bat);
    label_to(sb_bat, b);
    if (live) {
        time_t now = time(NULL);
        struct tm tm;
        localtime_r(&now, &tm);
        strftime(b, sizeof b, "%H:%M", &tm);
        label_to(sb_clock, b);
    }
}
/* The top of a screen, one row: its title at the left, or the RobustBoot logo on the screens one starts from; a Back
 * button before it where no bar at the bottom has one; temperature, battery and clock at the right. Returns the row. */
static void nav_back_cb(lv_event_t *e);
static lv_obj_t *back_btn;   /* taken away again where the bar at the bottom has one (add_nav_bar) */
#define STATUS_H 76
static lv_obj_t *title_lbl;
static void title_fit(void) {   /* once the screen is built: a title longer than its room is written smaller */
    if (!title_lbl) return;
    lv_label_set_long_mode(title_lbl, LV_LABEL_LONG_CLIP);   /* its whole text: with dots LVGL changes it */
    lv_obj_update_layout(title_lbl);
    lv_point_t sz;
    lv_text_get_size(&sz, lv_label_get_text(title_lbl), F_HEAD, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (sz.x > lv_obj_get_width(title_lbl)) {
        lv_obj_set_style_text_font(title_lbl, F_BIG, 0);
        lv_obj_set_height(title_lbl, lv_font_get_line_height(F_BIG));
    }
    lv_label_set_long_mode(title_lbl, LV_LABEL_LONG_DOT);
    title_lbl = NULL;
}
static void wordmark(lv_obj_t *r) {
    text(r, RB_SYMBOL_MARK, &rb_font_mark_58, C_TEXT);
    lv_obj_set_style_text_letter_space(text_as_is(r, "RobustBoot", F_HEAD, C_TEXT), 1, 0);
}
static lv_obj_t *status_row(lv_obj_t *s, const char *title, int back) {
    screen_back = back;
    back_btn = NULL;
    lv_obj_t *r = row(s, 14);
    lv_obj_set_height(r, STATUS_H);
    if (back >= 0) {   /* away from the screen's top-left corner, whose touch is unreliable on some panels */
        lv_obj_t *b = box(r, C_CARD2, R_TILE);
        back_btn = b;
        lv_obj_set_size(b, 88, 68);
        lv_obj_set_style_margin_left(b, 20, 0);
        lv_obj_center(text(b, LV_SYMBOL_LEFT, F_BIG, C_TEXT));
        lv_obj_set_ext_click_area(b, 16);
        lv_obj_set_clickable(b, true);
        lv_obj_add_event_cb(b, nav_back_cb, LV_EVENT_CLICKED, NULL);   /* the same as the bar's Back */
    }
    if (title) {
        lv_obj_t *tl = title_lbl = text_as_is(r, title, F_HEAD, C_TEXT);
        lv_label_set_long_mode(tl, LV_LABEL_LONG_CLIP);
        lv_obj_set_size(tl, 1, lv_font_get_line_height(F_HEAD));
        lv_obj_set_flex_grow(tl, 1);
    } else { wordmark(r); spacer(r); }
    sb_load = text(r, "", F_TINY, C_ACCENT);
    lv_obj_set_ext_click_area(sb_load, 20);
    lv_obj_set_clickable(sb_load, true);
    lv_obj_add_event_cb(sb_load, addon_open_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_add_event_cb(sb_load, sb_gone, LV_EVENT_DELETE, NULL);
    int ws = wifi_state(NULL, 0);
    if (ws > 0) on_tap(text(r, LV_SYMBOL_WIFI, F_TINY, ws == 3 ? C_GREEN : C_MUTED), SCR_WIFI);
    if (ADB.usb_cable && ADB.usb_adb) text(r, LV_SYMBOL_USB, F_TINY, C_GREEN);
    sb_temp = text(r, "", F_TINY, C_TEXT);
    sb_bat = text(r, "", F_TINY, C_TEXT);
    sb_clock = text(r, rb_get("time", ""), F_TINY, C_TEXT);
    lv_obj_add_event_cb(sb_temp, sb_gone, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(sb_bat, sb_gone, LV_EVENT_DELETE, NULL);
    lv_obj_add_event_cb(sb_clock, sb_gone, LV_EVENT_DELETE, NULL);
    sb_update(NULL);
    if (live && !sb_timer) sb_timer = lv_timer_create(sb_update, 5000, NULL);
    return r;
}
static void status_bar_as_is(lv_obj_t *s, const char *name, int back) {
    char title[128];   /* th_lower's buffers are used again by the row's own words */
    snprintf(title, sizeof title, "%s", name);
    status_row(s, title, back);
}
/* our own titles in lowercase; a file's or a network's name as it is */
#define status_bar(s, title, back) status_bar_as_is(s, OWN(title), back)
