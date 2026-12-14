#pragma once
#include <stdint.h>

typedef struct {
    char item_id[64];
    int count;
} PouchStackView;

void rt_pouch_on_load(void);
void rt_pouch_on_save(void);
void rt_pouch_tick(void);
int rt_pouch_get_stacked_snapshot(PouchStackView *out, int max_out);
