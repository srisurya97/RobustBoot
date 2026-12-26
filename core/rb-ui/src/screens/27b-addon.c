/* Part of ui.c (included by it, in this order: one translation unit, so the screens share its static helpers). */
/* ---------- Add-ons: a program with a screen of its own (docs/design/ADDONS.md) ----------
 * There is no list of them in here: each folder with an addon.prop is one, and gets its tile on Home.
 * It draws into a file in memory, this screen shows that and hands it the touches; both speak in lines through two pipes.
 * Leaving the screen only hides it: it goes on (a download), and the status row of every screen says how far it is.
 *   to it:   touch <x> <y> <0|1>, go <words>, type <field> <words>, back, hide, show, release, downloads <folder>, shown, quit
 *   from it: frame <0|1> (which of the two pictures in the file; the other is free once we say shown), ask <words>, edit <field> <1: hidden> <words>, loads <n> <percent> <name>, saved <right|wrong|unknown> <path>,
 *            released, home */
#define AO_DIR "/tmp/addons"     /* for now only what was put there by hand: signatures and check values come with the installer */
#define AO_IN 12                                     /* between the border and its picture: the round corners stay free */
#define AO_BOX_H (H - NAVBAR_H - ROW_TOP - STATUS_H - 8)
typedef struct {
    char id[40], name[40], desc[96], start[96];
    pid_t pid;
    int in, out, w, h, vw, vh;   /* the screen it was started for, and its own part of that */
    uint8_t *px;
    lv_image_dsc_t img;
    char buf[8192]; size_t have;
    int loads, percent, saved;
    bool hidden, released, wrong, due, there;
    char field[16];
    lv_timer_t *timer;
    lv_obj_t *tile;              /* its line on Home */
} addon;
#define AO_MAX 24
static addon AO[AO_MAX];     /* a place stays its add-on's as long as that is installed or running */
static addon *ao_on;         /* the one on the add-on screen */
static lv_obj_t *ao_view, *ao_pane, *ao_ta;
static bool on_screen(const addon *x) { return current == SCR_ADDON && x == ao_on; }
static const char *ao_file(const addon *x, const char *end) { static char f[80]; snprintf(f, sizeof f, "/tmp/rb-addon-%s.%s", x->id, end); return f; }

static addon *addon_place(const char *id) {
    for (int i = 0; i < AO_MAX; i++) if (!strcmp(AO[i].id, id)) return &AO[i];
    for (int i = 0; i < AO_MAX; i++) if (!AO[i].id[0]) { AO[i] = (addon){.in = -1, .out = -1}; snprintf(AO[i].id, sizeof AO[i].id, "%s", id); return &AO[i]; }
    return NULL;
}
static bool id_ok(const char *id) {   /* docs/design/ADDONS.md: a letter, then letters, digits, "-" */
    size_t n = strlen(id);
    return n >= 2 && n <= 32 && id[0] >= 'a' && id[0] <= 'z' && strspn(id, "abcdefghijklmnopqrstuvwxyz0123456789-") == n;
}
static int by_name(const void *a, const void *b) { return strcasecmp((*(addon *const *)a)->name, (*(addon *const *)b)->name); }
/* the add-ons with a screen that are here and on, by name: what Home shows is what lies in the folder, nothing is known beforehand */
static int addons_load(addon **out) {
    int n = 0;
    for (int i = 0; i < AO_MAX; i++) AO[i].there = false;
    if (!live) {
        char l[200], *save, *w;
        snprintf(l, sizeof l, "%s", rb_get("demo_addons", ""));
        for (w = strtok_r(l, ",", &save); w; w = strtok_r(NULL, ",", &save)) {   /* name:what it does */
            char *d = strchr(w, ':');
            if (d) *d++ = 0;
            addon *x = addon_place(w);
            if (!x) break;
            snprintf(x->name, sizeof x->name, "%s", w); snprintf(x->desc, sizeof x->desc, "%s", d ? d : "");
            x->there = true;
        }
    }
    DIR *d = live ? opendir(AO_DIR) : NULL;
    for (struct dirent *e; d && (e = readdir(d));) {
        char f[300], l[300];
        if (!id_ok(e->d_name)) continue;
        snprintf(f, sizeof f, AO_DIR "/%s/disable", e->d_name);
        if (!access(f, F_OK)) continue;
        snprintf(f, sizeof f, AO_DIR "/%s/addon.prop", e->d_name);
        FILE *in = fopen(f, "r");
        if (!in) continue;
        addon *x = addon_place(e->d_name);
        bool app = false;
        if (x) x->name[0] = x->desc[0] = x->start[0] = 0;
        while (x && fgets(l, sizeof l, in)) {
            l[strcspn(l, "\r\n")] = 0;
            if (!strncmp(l, "name=", 5)) snprintf(x->name, sizeof x->name, "%s", l + 5);
            else if (!strncmp(l, "description=", 12)) snprintf(x->desc, sizeof x->desc, "%s", l + 12);
            else if (!strncmp(l, "start=", 6)) snprintf(x->start, sizeof x->start, "%s", l + 6);
            else if (!strcmp(l, "type=app")) app = true;
        }
        fclose(in);
        if (x) x->there = app && x->name[0] && x->start[0] && !strstr(x->start, "..");
    }
    if (d) closedir(d);
    for (int i = 0; i < AO_MAX; i++) {
        if (!AO[i].there && !AO[i].pid && !AO[i].tile && &AO[i] != ao_on) AO[i].id[0] = 0;
        if (AO[i].id[0] && (AO[i].there || AO[i].pid)) out[n++] = &AO[i];
    }
    qsort(out, (size_t)n, sizeof *out, by_name);
    return n;
}
static void addon_say(addon *x, const char *w) {
    char l[4600];
    int n = snprintf(l, sizeof l, "%s\n", w);
    if (x->in < 0 || n >= (int)sizeof l) return;
    if (write(x->in, l, (size_t)n) != n) fprintf(stderr, "rb-ui: add-on %s does not listen\n", x->id);
}
static void addon_gone(addon *x) {
    if (!x->pid) return;
    kill(x->pid, SIGKILL);
    waitpid(x->pid, NULL, 0);
    close(x->in); close(x->out);
    if (ao_view && x == ao_on) lv_image_set_src(ao_view, NULL);
    lv_image_cache_drop(&x->img);
    if (x->px) munmap(x->px, x->img.data_size * 2ul);
    unlink(ao_file(x, "frame"));
    x->pid = 0; x->in = x->out = -1; x->px = NULL; x->have = 0; x->loads = x->saved = 0; x->wrong = false;
}
/* where its downloads go: the SD card, a USB drive, or the internal storage when it is open */
static bool addon_folder(char *out, size_t n) {
    nstor = rb_storage_load(STOR, RB_MAX_STORAGE);
    static const char *const order[3] = {"sd", "usb", "internal"};
    for (int o = 0; o < 3; o++)
        for (int k = 0; k < nstor; k++) {
            if (!STOR[k].mounted || strcmp(STOR[k].kind, order[o])) continue;
            snprintf(out, n, "%s/Download", STOR[k].path);
            if (!mkdir(out, 0775) || errno == EEXIST) return true;
        }
    return false;
}
static void addon_word(addon *x, char *l);
static void addon_read(addon *x) {
    while (x->pid) {
        ssize_t n = read(x->out, x->buf + x->have, sizeof x->buf - 1 - x->have);
        if (n < 0 && (errno == EAGAIN || errno == EINTR)) return;
        if (n <= 0) {   /* it ended */
            addon_gone(x);
            if (on_screen(x)) lv_async_call(go_now, (void *)(intptr_t)SCR_ADDON);
            return;
        }
        x->have += (size_t)n;
        for (char *nl; x->pid && (nl = memchr(x->buf, '\n', x->have));) {
            *nl = 0;
            addon_word(x, x->buf);
            if (!x->pid) return;
            x->have -= (size_t)(nl + 1 - x->buf);
            memmove(x->buf, nl + 1, x->have);
        }
        if (x->have == sizeof x->buf - 1) x->have = 0;
    }
}
/* before a storage is changed under it, or a restart: it closes its files, a download can go on later */
static void addon_let_go(addon *x, bool end) {
    if (!x->pid) return;
    x->released = false;
    addon_say(x, "release");
    for (int i = 0; i < 300 && x->pid && !x->released; i++) { addon_read(x); if (!x->released) usleep(10000); }
    if (!x->released) fprintf(stderr, "rb-ui: add-on %s did not let go: ended\n", x->id);
    if (end || !x->released) addon_gone(x);
}
static void addon_release(bool end) { for (int i = 0; i < AO_MAX; i++) addon_let_go(&AO[i], end); }
static addon *loading(void) { for (int i = 0; i < AO_MAX; i++) if (AO[i].pid && AO[i].loads > 0) return &AO[i]; return NULL; }
/* is a download running? then the add-on screen is that one's (the restart screen leads there) */
static bool addon_loading(void) { addon *x = loading(); if (x) ao_on = x; return x; }
/* before a job of rb-do.sh; those that only read files or work on others beside it do not disturb it */
static void addon_before_op(const char *cmd) {
    static const char *const beside[] = {"backup", "copy-list", "move-list", "delete-list", "delete-file", "rename-file", "extract", "zip", "checksum",
                                         "module", "modules-off", "mount", "mount-storage", "unlock-data", "unlock-files", "fastbootd", "rename-item", "delete-snapshot"};
    const char *a = strchr(cmd, '\'');
    if (!a) return;
    for (size_t i = 0; i < sizeof beside / sizeof *beside; i++) { size_t n = strlen(beside[i]); if (!strncmp(a + 1, beside[i], n) && a[1 + n] == '\'') return; }
    addon_release(false);
}

/* ---- the keyboard, over the add-on's lower part ---- */
static void ao_pane_gone(lv_event_t *e) { (void)e; ao_pane = ao_ta = NULL; }
static void ao_pane_close(void) { if (ao_pane) lv_obj_delete_async(ao_pane); ao_pane = ao_ta = NULL; }
static void ao_enter_cb(lv_event_t *e) {
    (void)e;
    addon *x = ao_on;
    if (!ao_ta || !x) return;
    static char w[4400];
    if (x->field[0]) snprintf(w, sizeof w, "type %s %s", x->field, lv_textarea_get_text(ao_ta));
    else snprintf(w, sizeof w, "go %s", lv_textarea_get_text(ao_ta));
    addon_say(x, w);
    memset(w, 0, sizeof w);   /* it may be a password */
    ao_pane_close();
}
static void ao_clear_cb(lv_event_t *e) { (void)e; if (ao_ta) lv_textarea_set_text(ao_ta, ""); }
static void ao_type(const char *was, bool secret) {
    ao_pane_close();
    lv_obj_t *s = lv_screen_active(), *p = ao_pane = column(box(s, C_BG, 0), 10);
    lv_obj_set_floating(p, true);
    lv_obj_add_event_cb(p, ao_pane_gone, LV_EVENT_DELETE, NULL);
    lv_obj_set_size(p, W, LV_MIN(700, H));
    lv_obj_set_pos(p, -lv_obj_get_style_pad_left(s, 0), H - LV_MIN(700, H) - lv_obj_get_style_pad_top(s, 0));
    lv_obj_set_style_pad_all(p, 14, 0);
    lv_obj_set_clickable(p, true);
    lv_obj_t *r = row(p, 12);
    ao_ta = field(r);
    lv_obj_set_size(ao_ta, 1, 96);
    lv_obj_set_flex_grow(ao_ta, 1);
    lv_textarea_set_one_line(ao_ta, true);
    lv_textarea_set_password_mode(ao_ta, secret);
    lv_textarea_set_max_length(ao_ta, 4000);
    lv_textarea_set_text(ao_ta, was);
    lv_obj_add_event_cb(ao_ta, ao_enter_cb, LV_EVENT_READY, NULL);
    lv_obj_add_event_cb(small_button(r, LV_SYMBOL_CLOSE, C_TEXT), ao_clear_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t *kb = keyboard_bare(p, 1, 6, 10);
    lv_obj_set_flex_grow(kb, 1);
    lv_obj_add_event_cb(kb, kb_shift_once, LV_EVENT_VALUE_CHANGED, NULL);
    lv_keyboard_set_textarea(kb, ao_ta);
    lv_obj_add_state(ao_ta, LV_STATE_FOCUSED);
}

static void tile_line(addon *x) { if (x->tile) label_to(x->tile, x->pid && x->loads > 0 ? "downloading" : x->desc); }
static void addon_word(addon *x, char *l) {
    char *a = strchr(l, ' ');
    a = a ? a + 1 : l + strlen(l);
    if (!strncmp(l, "frame ", 6)) {
        x->img.data = x->px + (*a == '1' ? x->img.data_size : 0);
        if (ao_view && x == ao_on) { x->due = true; lv_image_cache_drop(&x->img); lv_obj_invalidate(ao_view); } else addon_say(x, "shown"); }
    else if (!strncmp(l, "ask ", 4) || !strcmp(l, "ask")) { x->field[0] = 0; if (on_screen(x)) ao_type(a, false); }
    else if (!strncmp(l, "edit ", 5)) {
        int kind = 0, at = 0;
        if (on_screen(x) && sscanf(a, "%15s %d%n", x->field, &kind, &at) == 2) ao_type(a + at + (a[at] == ' '), kind == 1);
    } else if (!strncmp(l, "loads ", 6)) { x->percent = -1; x->loads = 0; sscanf(a, "%d %d", &x->loads, &x->percent); sb_update(NULL); tile_line(x); }
    else if (!strncmp(l, "saved ", 6)) { x->saved++; if (!strncmp(a, "wrong", 5)) x->wrong = true; sb_update(NULL); }
    else if (!strncmp(l, "released", 8)) { x->released = true; x->loads = 0; }
    else if (!strncmp(l, "home", 4)) { if (on_screen(x)) lv_async_call(nav_home_do, NULL); }
}
static void addon_tick(lv_timer_t *t) {
    addon *x = lv_timer_get_user_data(t);
    bool shown = on_screen(x) && !rb_ui_dark();
    if (!x->pid) { lv_timer_delete(t); x->timer = NULL; return; }
    if (shown == x->hidden) {
        x->hidden = !shown;
        if (shown && x->released) { char f[300] = "downloads "; if (addon_folder(f + 10, sizeof f - 10)) addon_say(x, f); x->released = false; }
        addon_say(x, shown ? "show" : "hide");
        lv_timer_set_period(t, shown ? 8 : 200);
    }
    addon_read(x);
    if (shown && x->due) lv_refr_now(NULL);   /* at once: it waits for this before it draws on */
}
/* its picture is on the screen: it may draw the next one into the same memory */
static void ao_shown_cb(lv_event_t *e) { (void)e; addon *x = ao_on; if (x && x->due) { x->due = false; addon_say(x, "shown"); } }
static bool addon_start(addon *x) {
    static bool told;
    if (!told) { told = true; lv_display_add_event_cb(lv_display_get_default(), ao_shown_cb, LV_EVENT_REFR_READY, NULL); }
    int a[2], b[2];
    char prog[300], size[24], acc[12], folder[300] = "";
    if (x->pid || !x->there) return x->pid != 0;
    char frame[80];
    snprintf(frame, sizeof frame, "%s", ao_file(x, "frame"));
    snprintf(prog, sizeof prog, AO_DIR "/%s/%s", x->id, x->start);
    x->w = W; x->h = H;
    x->vw = W - 2 * PAD - 2 * AO_IN; x->vh = AO_BOX_H - 2 * AO_IN;
    size_t n = (size_t)x->vw * (size_t)x->vh * 4;
    unlink(frame);
    int fd = open(frame, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    void *px = ftruncate(fd, (off_t)n * 2) ? MAP_FAILED : mmap(NULL, n * 2, PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (px == MAP_FAILED) return false;
    if (pipe2(a, O_CLOEXEC)) { munmap(px, n * 2); return false; }
    if (pipe2(b, O_CLOEXEC)) { munmap(px, n * 2); close(a[0]); close(a[1]); return false; }
    snprintf(size, sizeof size, "%dx%d", x->vw, x->vh);
    snprintf(acc, sizeof acc, "%06x", (unsigned)C_ACCENT & 0xffffff);
    char *argv[16] = {prog, "--frame", frame, "--paced", "--framed", "--size", size, "--accent", acc};
    int k = 9;
    if (TH.white) argv[k++] = "--white";
    if (addon_folder(folder, sizeof folder)) { argv[k++] = "--downloads"; argv[k++] = folder; }
    signal(SIGPIPE, SIG_IGN);
    if (!(x->pid = fork())) {
        char *env[] = {"PATH=/none", NULL};
        int log = open(ao_file(x, "log"), O_WRONLY | O_CREAT | O_TRUNC, 0600);
        dup2(a[0], 0); dup2(b[1], 1); dup2(log < 0 ? b[1] : log, 2);
        if (syscall(436, 3, ~0u, 0)) for (int i = 3; i < 1024; i++) close(i);   /* close_range: nothing of ours stays open in it */
        signal(SIGPIPE, SIG_DFL);
        if (nice(3) == -1) {}
        execve(prog, argv, env);
        _exit(127);
    }
    close(a[0]); close(b[1]);
    if (x->pid < 0) { x->pid = 0; close(a[1]); close(b[0]); munmap(px, n * 2); return false; }
    x->in = a[1]; x->out = b[0]; x->px = px;
    fcntl(x->in, F_SETFL, O_NONBLOCK); fcntl(x->out, F_SETFL, O_NONBLOCK);
    x->img = (lv_image_dsc_t){.header = {.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_XRGB8888, .w = (uint32_t)x->vw, .h = (uint32_t)x->vh, .stride = (uint32_t)x->vw * 4},
                              .data_size = (uint32_t)n, .data = px};
    x->hidden = x->released = false;
    x->timer = lv_timer_create(addon_tick, 8, x);
    return true;
}
static void ao_touch_cb(lv_event_t *e) {
    static lv_point_t was;
    lv_event_code_t c = lv_event_get_code(e);
    lv_point_t p;
    char w[48];
    addon *x = ao_on;
    if (!x) return;
    if (ao_pane) { if (c == LV_EVENT_PRESSED) { ao_pane_close(); was.x = -1; } return; }   /* beside the keyboard: it goes */
    lv_indev_get_point(lv_indev_active(), &p);
    if (was.x == -1 && c != LV_EVENT_PRESSED) return;
    if (c == LV_EVENT_PRESSING && p.x == was.x && p.y == was.y) return;
    was = p;
    lv_area_t at;
    lv_obj_get_coords(ao_view, &at);
    snprintf(w, sizeof w, "touch %d %d %d", (int)(p.x - at.x1), (int)(p.y - at.y1), c == LV_EVENT_PRESSED || c == LV_EVENT_PRESSING);
    addon_say(x, w);
}
static void ao_view_gone(lv_event_t *e) { if (lv_event_get_target(e) == ao_view) ao_view = NULL; }
static lv_obj_t *build_addon(void) {
    screen_back = SCR_HOME;
    addon *all[AO_MAX];
    if (!ao_on && addons_load(all)) ao_on = all[0];   /* (previews) */
    addon *x = ao_on;
    if (!x) return scroll_screen("add-on", SCR_HOME);
    if (x->pid && (x->w != W || x->h != H)) addon_let_go(x, true);   /* the phone was turned: it starts anew for that width */
    if (live && !x->pid) addon_start(x);
    if (!x->pid) {
        lv_obj_t *s = scroll_screen_as_is(x->name, SCR_HOME), *c = card(s);
        text(c, "It has ended", F_BIG, C_TEXT);
        wrap_text(c, "It could not start, or it stopped by itself.", F_SMALL, C_MUTED);
        on_tap(button(c, LV_SYMBOL_REFRESH "  start again", C_ACCENT, 0xffffff, 72), SCR_ADDON);
        if (live) log_card(s, ao_file(x, "log"), 0, 8, NULL);
        return s;
    }
    x->saved = 0; x->wrong = false;
    lv_obj_t *s = screen_base();
    column(s, 8);
    lv_obj_set_scrollable(s, false);
    status_bar_as_is(s, x->name, SCR_HOME);
    lv_obj_t *f = box(s, C_BG, R_CARD);
    lv_obj_set_size(f, LV_PCT(100), AO_BOX_H);
    lv_obj_set_style_border_width(f, 2, 0);
    lv_obj_set_style_border_color(f, lv_color_hex(C_LINE), 0);
    ao_view = lv_image_create(f);
    lv_image_set_src(ao_view, &x->img);
    lv_obj_center(ao_view);
    lv_obj_set_clickable(ao_view, true);
    lv_obj_set_scrollable(ao_view, false);
    for (int i = 0; i < 4; i++) lv_obj_add_event_cb(ao_view, ao_touch_cb, (lv_event_code_t[]){LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST}[i], NULL);
    lv_obj_add_event_cb(ao_view, ao_view_gone, LV_EVENT_DELETE, NULL);
    return s;
}
/* the bar's Back: the keyboard goes first, then the add-on's own steps; on its first one it says home */
static bool addon_back(void) {
    addon *x = ao_on;
    if (current != SCR_ADDON || !x || !x->pid) return false;
    if (ao_pane) ao_pane_close(); else addon_say(x, "back");
    return true;
}
/* the status row's word about them: "" when there is nothing to say */
static addon *telling(void) {
    addon *x = loading();
    for (int i = 0; !x && i < AO_MAX; i++) if (AO[i].pid && AO[i].saved) x = &AO[i];
    return x;
}
static void addon_state(char *out, size_t n) {
    addon *x = telling();
    *out = 0;
    if (!x) return;
    if (x->loads > 0 && x->percent >= 0) snprintf(out, n, LV_SYMBOL_DOWNLOAD " %d%%", x->percent);
    else snprintf(out, n, "%s", x->loads > 0 ? LV_SYMBOL_DOWNLOAD : x->wrong ? LV_SYMBOL_DOWNLOAD " " LV_SYMBOL_WARNING : LV_SYMBOL_DOWNLOAD " " LV_SYMBOL_OK);
}
static void addon_open_cb(lv_event_t *e) {   /* a tile, or the status row's word (no add-on named: the one that tells something) */
    if (stray_tap()) return;
    addon *x = lv_event_get_user_data(e);
    if (!x && !(x = telling())) return;
    ao_on = x;
    lv_async_call(go_now, (void *)(intptr_t)SCR_ADDON);
}
static void tile_gone(lv_event_t *e) { addon *x = lv_event_get_user_data(e); if (lv_event_get_target(e) == x->tile) x->tile = NULL; }
static bool addons_there(void) { addon *all[AO_MAX]; return addons_load(all) > 0; }
/* Home: a tile for each, after RobustBoot's own */
static void addon_tiles(lv_obj_t *s, lv_obj_t **fill) {
    addon *all[AO_MAX];
    for (int i = 0, n = addons_load(all); i < n; i++) {
        lv_obj_t *c = home_card(s, fill, RB_SYMBOL_ADDON, all[i]->name, all[i]->pid && all[i]->loads > 0 ? "downloading" : all[i]->desc, C_ACCENT, -1);
        lv_obj_set_clickable(c, true);
        lv_obj_add_event_cb(c, addon_open_cb, LV_EVENT_CLICKED, all[i]);
        all[i]->tile = lv_obj_get_child(c, -1);
        lv_obj_add_event_cb(all[i]->tile, tile_gone, LV_EVENT_DELETE, all[i]);
    }
}
