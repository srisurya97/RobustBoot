/* A short buzz (vibrate.c): a tap, an operation that ended. Nothing happens on a phone without a vibration motor. */
#pragma once
#include <stdbool.h>
typedef enum { RB_BUZZ_TAP, RB_BUZZ_DONE, RB_BUZZ_FAIL } rb_buzz_kind;
void rb_buzz(rb_buzz_kind k);
void rb_buzz_open(void);
bool rb_buzz_there(void);   /* the phone has a motor this kernel drives */
