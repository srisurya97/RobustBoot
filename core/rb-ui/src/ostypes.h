/* The kinds of system RobustBoot installs into a boot item (core/recovery/os-types.conf, /rb/os-types.conf) */
#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct {
    char id[24], name[48];
    char match[48];      /* a zip member, or a file name pattern */
    bool by_file;        /* recognised by the package's own name (file:), else by a member of a zip (zip:) */
    char sys_fs[16], data_fs[16], meta_fs[16];   /* "-": none */
    uint32_t sys_mib, data_mib, meta_mib;        /* the least; sys 0: the size the package states */
    uint32_t data_x;                             /* data = this times the package's unpacked size (0: data_mib) */
    char installer[24];                          /* the rb-do.sh command */
} rb_ostype;

int rb_ostypes(const rb_ostype **out);            /* loaded once */
int rb_ostype_id(const char *id);                 /* its index, -1 if none */
int rb_ostype_of_name(const char *file);          /* a type recognised by the file's own name, -1 if none */
