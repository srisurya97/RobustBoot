/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Terminal (TWRP: Terminal, "Open Terminal Here") ---------- */

/* A real terminal (term.c): one root shell on a pseudo-terminal, started in the folder open in Files (or /), kept
 * while RobustBoot runs. Keys go straight to it, so its line editing, history (arrows), Tab completion, Ctrl-C, cd,
 * vi, top and less work. Drag the output to scroll back (2000 lines); a tap brings back the keyboard or the newest
 * lines. The key row has what a phone keyboard lacks: Esc, Tab, Ctrl (for the next key), arrows. */
#include "term.h"

#define TERM_CW 11   /* rb_font_mono_18: 176/16 px per character */
#define TERM_LH 24
static lv_obj_t *term_obj, *term_keys;
static bool term_kb = true, term_ctrl, term_dragged;
static int term_view;   /* lines scrolled back from the newest */
static int32_t term_drag;
static int term_hist_seen;
static char term_dir[512];   /* the folder the shell was last sent to */

static const uint32_t TERM_PAL[16] = {
    0x1b2026, 0xef5350, 0x66bb6a, 0xffca28, 0x42a5f5, 0xab47bc, 0x26c6da, 0xc9d1d9,
    0x6e7681, 0xff7b72, 0x7ee787, 0xffe082, 0x79c0ff, 0xd2a8ff, 0x80deea, 0xffffff};
#define TERM_FG 0xc9d1d9
#define TERM_BG 0x0b0e11

static void term_redraw(void) { if (term_obj) lv_obj_invalidate(term_obj); }

static void term_draw_cb(lv_event_t *e) {
    lv_obj_t *o = lv_event_get_target(e);
    lv_layer_t *layer = lv_event_get_layer(e);
    lv_area_t a;
    lv_obj_get_content_coords(o, &a);
    int rows = term_rows(), cols = term_cols(), h = term_history();
    if (term_view > h) term_view = h;
    int first = h - term_view;
    int cux, cuy;
    bool cur = term_cursor(&cux, &cuy) && term_running() && term_view == 0;
    char run[200];
    for (int r = 0; r < rows; r++) {
        const term_cell *L = term_line(first + r);
        int32_t y = a.y1 + r * TERM_LH;
        if (y > a.y2) break;
        for (int x = 0; x < cols;) {
            const term_cell *c0 = &L[x];
            int e2 = x + 1;
            while (e2 < cols && L[e2].fg == c0->fg && L[e2].bg == c0->bg && L[e2].attr == c0->attr) e2++;
            uint32_t fg = c0->fg == TERM_DEFAULT ? TERM_FG : TERM_PAL[c0->fg & 15];
            uint32_t bg = c0->bg == TERM_DEFAULT ? TERM_BG : TERM_PAL[c0->bg & 15];
            if ((c0->attr & TERM_BOLD) && c0->fg < 8) fg = TERM_PAL[c0->fg + 8];
            if (c0->attr & TERM_REVERSE) { uint32_t t = fg; fg = bg; bg = t; }
            lv_area_t ra = {a.x1 + x * TERM_CW, y, a.x1 + e2 * TERM_CW - 1, y + TERM_LH - 1};
            if (bg != TERM_BG) {
                lv_draw_rect_dsc_t rd;
                lv_draw_rect_dsc_init(&rd);
                rd.bg_color = lv_color_hex(bg);
                rd.bg_opa = LV_OPA_COVER;
                lv_draw_rect(layer, &rd, &ra);
            }
            int n = 0, last = 0;
            for (int i = x; i < e2 && n < (int)sizeof run - 1; i++) {
                run[n++] = (char)(L[i].ch >= 32 && L[i].ch < 127 ? L[i].ch : ' ');
                if (run[n - 1] != ' ') last = n;
            }
            run[last] = 0;
            if (last || (c0->attr & TERM_UNDERLINE)) {
                lv_draw_label_dsc_t ld;
                lv_draw_label_dsc_init(&ld);
                ld.font = &rb_font_mono_18;
                ld.color = lv_color_hex(fg);
                ld.text = run;
                ld.text_local = 1;
                ld.flag = LV_TEXT_FLAG_EXPAND;
                if (c0->attr & TERM_UNDERLINE) ld.decor = LV_TEXT_DECOR_UNDERLINE;
                lv_draw_label(layer, &ld, &ra);
            }
            x = e2;
        }
        if (cur && r == cuy) {   /* the cursor: a block, the character over it in the background colour */
            lv_area_t ca = {a.x1 + cux * TERM_CW, y, a.x1 + (cux + 1) * TERM_CW - 1, y + TERM_LH - 1};
            lv_draw_rect_dsc_t rd;
            lv_draw_rect_dsc_init(&rd);
            rd.bg_color = lv_color_hex(C_GREEN);
            rd.bg_opa = LV_OPA_COVER;
            lv_draw_rect(layer, &rd, &ca);
            char ch[2] = {(char)L[cux].ch, 0};
            if (ch[0] > 32 && ch[0] < 127) {
                lv_draw_label_dsc_t ld;
                lv_draw_label_dsc_init(&ld);
                ld.font = &rb_font_mono_18;
                ld.color = lv_color_hex(TERM_BG);
                ld.text = ch;
                ld.text_local = 1;
                lv_draw_label(layer, &ld, &ca);
            }
        }
    }
    if (term_view > 0 && h > 0) {   /* scrolled back: where in the history, on the right */
        int32_t H = a.y2 - a.y1, bar = H * rows / (h + rows);
        if (bar < 40) bar = 40;
        int32_t y = a.y1 + (H - bar) * (h - term_view) / h;
        lv_area_t ba = {a.x2 - 5, y, a.x2, y + bar};
        lv_draw_rect_dsc_t rd;
        lv_draw_rect_dsc_init(&rd);
        rd.bg_color = lv_color_hex(C_ACCENT);
        rd.bg_opa = LV_OPA_80;
        rd.radius = 3;
        lv_draw_rect(layer, &rd, &ba);
    }
}

static void term_fit(lv_obj_t *o) {   /* the shell's size: what the output area holds */
    lv_area_t a;
    lv_obj_get_content_coords(o, &a);
    int cols = (a.x2 - a.x1 + 1) / TERM_CW, rows = (a.y2 - a.y1 + 1) / TERM_LH;
    if (cols > 0 && rows > 0) term_size(cols, rows);
}

static void term_tick(lv_timer_t *t) {
    int r = term_poll();
    if (!r) return;
    int h = term_history();
    if (term_view > 0 && h > term_hist_seen) term_view += h - term_hist_seen;   /* scrolled back: the view stays put */
    term_hist_seen = h;
    term_redraw();
}

static void term_input(const char *s, size_t n) {
    if (!live) return;
    if (!term_running()) {   /* the shell ended: this key starts a new one */
        term_start(term_dir[0] ? term_dir : "/");
        term_hist_seen = term_history();
        return;
    }
    term_send(s, n);
    if (term_view) { term_view = 0; term_redraw(); }
    lv_display_trigger_activity(NULL);
}
static void term_char(char c) {
    if (term_ctrl) {   /* Ctrl with the next key: letters and @[\]^_ become control characters, ? DEL */
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 1);
        else if (c >= '@' && c <= '_') c = (char)(c - '@');
        else if (c == '?') c = 127;
        else if (c == ' ') c = 0;
        term_ctrl = false;
        if (term_keys) lv_buttonmatrix_clear_button_ctrl(term_keys, 2, LV_BUTTONMATRIX_CTRL_CHECKED);
    }
    term_input(&c, 1);
}
static void term_arrow(char d) {
    char s[3] = {27, term_app_cursor() ? 'O' : '[', d};
    term_input(s, 3);
}

static void term_kb_cb(lv_event_t *e) {   /* the on-screen keyboard: its key's text, then Shift for one letter */
    lv_obj_t *kb = lv_event_get_target(e);
    uint32_t id = lv_buttonmatrix_get_selected_button(kb);
    if (id == LV_BUTTONMATRIX_BUTTON_NONE) return;
    const char *t = lv_buttonmatrix_get_button_text(kb, id);
    if (!t || !strcmp(t, "ABC") || !strcmp(t, "abc") || !strcmp(t, "1#")) return;
    if (!strcmp(t, LV_SYMBOL_BACKSPACE)) term_input("\177", 1);
    else if (!strcmp(t, LV_SYMBOL_NEW_LINE)) term_input("\r", 1);
    else if (t[0] && !t[1]) term_char(t[0]);
    if (lv_keyboard_get_mode(kb) == LV_KEYBOARD_MODE_TEXT_UPPER && t[0] >= 'A' && t[0] <= 'Z' && !t[1])
        lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
}

/* Only forget term_keys if the object being deleted is the current one. go_now() builds the new screen (which
 * sets term_keys to the NEW button-matrix) BEFORE deleting the old screen, so an unconditional NULL here would
 * clobber the new pointer on every same-screen rebuild (e.g. the keyboard hide/unhide). */
static void term_keys_gone(lv_event_t *e) { if (lv_event_get_target(e) == term_keys) term_keys = NULL; }
static const char *const TERM_KEYS[] = {"Esc", "Tab", "Ctrl", LV_SYMBOL_LEFT, LV_SYMBOL_UP, LV_SYMBOL_DOWN,
                                        LV_SYMBOL_RIGHT, LV_SYMBOL_KEYBOARD, ""};
static void term_keys_cb(lv_event_t *e) {
    lv_obj_t *m = lv_event_get_target(e);
    uint32_t id = lv_buttonmatrix_get_selected_button(m);
    switch (id) {
    case 0: term_input("\033", 1); break;
    case 1: term_input("\t", 1); break;
    case 2:
        term_ctrl = !term_ctrl;
        if (term_ctrl) lv_buttonmatrix_set_button_ctrl(m, 2, LV_BUTTONMATRIX_CTRL_CHECKED);
        else lv_buttonmatrix_clear_button_ctrl(m, 2, LV_BUTTONMATRIX_CTRL_CHECKED);
        break;
    case 3: term_arrow('D'); break;
    case 4: term_arrow('A'); break;
    case 5: term_arrow('B'); break;
    case 6: term_arrow('C'); break;
    case 7: term_kb = !term_kb; lv_async_call(go_now, (void *)(intptr_t)SCR_TERMINAL); break;
    }
}

/* Dragging the output scrolls through the history; a tap shows the keyboard again, or the newest lines */
static void term_touch_cb(lv_event_t *e) {
    lv_event_code_t code = lv_event_get_code(e);
    if (code == LV_EVENT_PRESSED) { term_drag = 0; term_dragged = false; return; }
    if (code == LV_EVENT_PRESSING) {
        lv_point_t v;
        lv_indev_get_vect(lv_indev_active(), &v);
        term_drag += v.y;
        int n = term_drag / TERM_LH;
        if (!n) return;
        term_drag -= n * TERM_LH;
        term_dragged = true;
        int h = term_history(), nv = term_view + n;
        nv = nv < 0 ? 0 : nv > h ? h : nv;
        if (nv != term_view) { term_view = nv; term_redraw(); }
        return;
    }
    if (code == LV_EVENT_CLICKED && !term_dragged) {
        if (!term_kb) { term_kb = true; lv_async_call(go_now, (void *)(intptr_t)SCR_TERMINAL); }
        else if (term_view) { term_view = 0; term_redraw(); }
        return;
    }
    if (code == LV_EVENT_SIZE_CHANGED) term_fit(lv_event_get_target(e));
    /* Same rule as term_keys_gone: the new screen is built (setting term_obj to the new output object) before the
     * old one is deleted, so only forget term_obj when the object going away is still the current one. Otherwise a
     * same-screen rebuild (keyboard hide/unhide) left term_obj NULL → term_redraw() and the USB-key path bailed,
     * so the shell kept the keys but the screen never updated: "terminal not taking input". */
    if (code == LV_EVENT_DELETE && lv_event_get_target(e) == term_obj) term_obj = NULL;
}

/* USB keyboards (main.c): every key goes to the shell while the Terminal is open */
bool rb_ui_term_key(int code, char ch, bool ctrl) {
    if (current != SCR_TERMINAL || !term_obj) return false;
    if (ch) {
        if (ctrl) { bool c = term_ctrl; term_ctrl = true; term_char(ch); term_ctrl = c; }
        else term_input(&ch, 1);
        return true;
    }
    switch (code) {
    case KEY_BACKSPACE: term_input("\177", 1); break;
    case KEY_ENTER: case KEY_KPENTER: term_input("\r", 1); break;
    case KEY_TAB: term_input("\t", 1); break;
    case KEY_ESC: term_input("\033", 1); break;
    case KEY_UP: term_arrow('A'); break;
    case KEY_DOWN: term_arrow('B'); break;
    case KEY_RIGHT: term_arrow('C'); break;
    case KEY_LEFT: term_arrow('D'); break;
    case KEY_HOME: term_input("\033[H", 3); break;
    case KEY_END: term_input("\033[F", 3); break;
    case KEY_DELETE: term_input("\033[3~", 4); break;
    case KEY_PAGEUP: term_input("\033[5~", 4); break;
    case KEY_PAGEDOWN: term_input("\033[6~", 4); break;
    default: return false;
    }
    return true;
}

static lv_obj_t *build_terminal(void) {
    static lv_timer_t *tick;
    lv_obj_t *s = screen_base();
    lv_obj_set_style_pad_hor(s, 8, 0);
    lv_obj_set_style_pad_row(s, 10, 0);
    lv_obj_set_style_pad_bottom(s, NAVBAR_H + 8, 0);   /* the Back and Home bar, under the keyboard */
    lv_obj_set_scrollable(s, false);
    status_bar(s, "Terminal", SCR_HOME);

    lv_obj_t *o = term_obj = lv_obj_create(s);
    lv_obj_remove_style_all(o);
    lv_obj_set_width(o, LV_PCT(100));
    lv_obj_set_flex_grow(o, 1);
    lv_obj_set_style_bg_color(o, lv_color_hex(TERM_BG), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, 10, 0);
    lv_obj_set_style_pad_all(o, 8, 0);
    lv_obj_set_style_border_width(o, 1, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(C_LINE), 0);
    lv_obj_set_scrollable(o, false);
    lv_obj_set_scroll_chain(o, false);
    lv_obj_set_clickable(o, true);
    lv_obj_add_event_cb(o, term_draw_cb, LV_EVENT_DRAW_MAIN, NULL);
    lv_obj_add_event_cb(o, term_touch_cb, LV_EVENT_ALL, NULL);

    lv_obj_t *k = term_keys = lv_buttonmatrix_create(s);
    lv_buttonmatrix_set_map(k, TERM_KEYS);
    lv_obj_set_size(k, LV_PCT(100), 72);
    lv_obj_set_style_pad_all(k, 4, 0);
    lv_obj_set_style_pad_column(k, 6, 0);
    lv_obj_set_style_radius(k, 10, LV_PART_ITEMS);
    lv_obj_set_style_text_font(k, &lv_font_montserrat_24, 0);
    lv_obj_set_style_bg_color(k, lv_color_hex(C_ACCENT), LV_PART_ITEMS | LV_STATE_CHECKED);
    if (term_ctrl) lv_buttonmatrix_set_button_ctrl(k, 2, LV_BUTTONMATRIX_CTRL_CHECKED);
    lv_obj_add_event_cb(k, term_keys_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(k, term_keys_gone, LV_EVENT_DELETE, NULL);

    if (term_kb) {
        lv_obj_t *kb = lv_keyboard_create(s);
        lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_LOWER, KB_LOWER, KB_CTRL);
        lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_TEXT_UPPER, KB_UPPER, KB_CTRL);
        lv_keyboard_set_map(kb, LV_KEYBOARD_MODE_SPECIAL, KB_SYMBOLS, KB_CTRL_SYM);
        lv_keyboard_set_mode(kb, LV_KEYBOARD_MODE_TEXT_LOWER);
        lv_keyboard_set_popovers(kb, true);
        lv_obj_set_size(kb, LV_PCT(100), 470);
        lv_obj_set_style_pad_all(kb, 4, 0);
        lv_obj_set_style_pad_row(kb, 8, 0);
        lv_obj_set_style_pad_column(kb, 6, 0);
        lv_obj_set_style_radius(kb, 10, LV_PART_ITEMS);
        lv_obj_set_style_text_font(kb, &lv_font_montserrat_28, 0);
        lv_obj_add_event_cb(kb, term_kb_cb, LV_EVENT_VALUE_CHANGED, NULL);
    }

    lv_obj_update_layout(s);
    term_fit(o);
    const char *dir = cwd[0] ? cwd : "/";
    if (live) {
        if (!term_running()) {
            term_start(dir);
            snprintf(term_dir, sizeof term_dir, "%s", dir);
        } else if (strcmp(dir, term_dir)) {   /* opened from another folder in Files: go there */
            char c[600] = "cd ";
            sh_arg(c, sizeof c, dir);
            size_t n = strlen(c);
            snprintf(c + n, sizeof c - n, "\r");
            term_send(c, strlen(c));
            snprintf(term_dir, sizeof term_dir, "%s", dir);
        }
        if (!tick) tick = lv_timer_create(term_tick, 30, NULL);   /* reads the shell even while another screen is open */
        term_hist_seen = term_history();
    } else if (!term_history() && !term_running()) {   /* the preview: what a session looks like */
        static bool fed;
        if (!fed) {
            fed = true;
            const char *demo =
                "/ # ls /rb\r\n\033[1;34mbin\033[0m  \033[1;34minit\033[0m  devices  device.env  prop.default\r\n"
                "/ # df -h /cache\r\nFilesystem      Size  Used Avail Use% Mounted on\r\n"
                "/dev/block/mmcblk0p25  248.0M  6.1M  242.0M   2% /cache\r\n/ # ";
            term_feed(demo, strlen(demo));
        }
    }
    return s;
}
