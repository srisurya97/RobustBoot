/* model.h: what rb-ui shows. rb-ui never decides anything about the phone itself: rbd (or, for previews,
 * tools/ui/preview.sh) supplies a model as text lines:
 *   key=value                      e.g. device_name=..., battery=78; a key may repeat (adb_peer=...)
 *   part=<name> <bytes> <class>    class: protected | identity | normal | skip
 */
#ifndef RB_MODEL_H
#define RB_MODEL_H
#include <stdint.h>

#define RB_MAX_PARTS 128

typedef enum { RB_PART_NORMAL, RB_PART_PROTECTED, RB_PART_IDENTITY, RB_PART_SKIP } rb_part_class;

typedef struct {
    char name[40];
    uint64_t bytes;
    rb_part_class cls;
} rb_part;

typedef struct {
    rb_part parts[RB_MAX_PARTS];
    int nparts;
} rb_model;

int rb_model_load(rb_model *m, const char *path);   /* 0 on success */
const char *rb_get(const char *key, const char *fallback);
int rb_get_int(const char *key, int fallback);
const char *rb_get_n(const char *key, int n);   /* n-th value of a repeated key, NULL past the end */
void rb_human_size(uint64_t bytes, char *out, int len);

#endif
