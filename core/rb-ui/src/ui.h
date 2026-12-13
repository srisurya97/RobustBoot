#ifndef RB_UI_H
#define RB_UI_H
#include "lvgl.h"
#include "model.h"
void rb_ui_init(rb_model *m, bool touch);
int rb_ui_count(void);
const char *rb_ui_name(int i);
lv_obj_t *rb_ui_build(int i);
#endif
