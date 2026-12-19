/* term.c: the Terminal screen's shell session. A shell on a pseudo-terminal (so line editing, Ctrl-C, cd, vi, top
 * and less work as in any terminal) and a small VT100/xterm screen that keeps what it shows, with scrollback. */
#ifndef RB_TERM_H
#define RB_TERM_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define TERM_DEFAULT 255   /* the default colour (fg or bg) */
#define TERM_BOLD 1
#define TERM_REVERSE 2
#define TERM_UNDERLINE 4

typedef struct { uint8_t ch, fg, bg, attr; } term_cell;   /* ch: printable ASCII; fg/bg: 0-15 or TERM_DEFAULT */

bool term_running(void);
bool term_start(const char *dir);              /* the shell in dir, at the current size */
void term_size(int cols, int rows);            /* the visible size; the shell is told (SIGWINCH) */
int term_cols(void);
int term_rows(void);
int term_poll(void);                           /* read the shell's output: 1 the screen changed, 0 no, -1 it ended */
void term_send(const char *s, size_t n);       /* keys to the shell */
void term_feed(const char *s, size_t n);       /* output to the screen (the preview, messages) */
int term_history(void);                        /* lines above the screen (0 on the alternate screen) */
const term_cell *term_line(int i);             /* 0 = the oldest history line ... history + rows - 1 */
bool term_cursor(int *x, int *y);              /* false when the program hid it */
bool term_app_cursor(void);                    /* arrows send ESC O x instead of ESC [ x */
#endif
