/* lines.h: a value from a small text file */
#ifndef RB_LINES_H
#define RB_LINES_H

/* key=value lookup in a .prop file; 0 if found */
int rb_prop_get(const char *path, const char *key, char *out, int len);

/* First line of a small file (a /sys value), trimmed; 0 on success */
int rb_read_line(const char *path, char *out, int len);

#endif
