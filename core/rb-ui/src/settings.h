#ifndef RB_SETTINGS_H
#define RB_SETTINGS_H
/* RobustBoot's own settings that must survive a reboot: key=value lines in one small file.
 * On the phone it lives on /cache (mounted in recovery, not encrypted, not touched by a ROM install);
 * with no file (the PC preview) the values stay in memory. */
void rb_settings_open(const char *path);   /* NULL: memory only */
int rb_setting_int(const char *key, int def);
const char *rb_setting_str(const char *key, const char *def);
void rb_setting_set_str(const char *key, const char *val);
void rb_setting_set_int(const char *key, int val);
#endif
