#ifndef STICKYD_RENDER_H
#define STICKYD_RENDER_H

#include "notes.h"
#include <cairo/cairo.h>
#include <stdbool.h>

typedef enum {
    HIT_NONE = 0,
    HIT_HEADER_DRAG,
    HIT_SWATCH,
    HIT_SNOOZE,
    HIT_PIN,
    HIT_ADD,
    HIT_DELETE,
    HIT_BODY,
    HIT_DEADLINE_BTN,
    HIT_RESIZE,
    HIT_PICKER_PRESET_30M,
    HIT_PICKER_PRESET_2H,
    HIT_PICKER_PRESET_TMRW,
    HIT_PICKER_PRESET_CLEAR,
    HIT_PICKER_PREV_MON,
    HIT_PICKER_NEXT_MON,
    HIT_PICKER_DAY,
    HIT_PICKER_HOUR_MINUS,
    HIT_PICKER_HOUR_PLUS,
    HIT_PICKER_MIN_MINUS,
    HIT_PICKER_MIN_PLUS,
    HIT_PICKER_CANCEL,
    HIT_PICKER_SET
} HitKind;

typedef struct {
    HitKind kind;
    int note_idx;
    int day_cell_idx; /* 0..41 for HIT_PICKER_DAY */
} HitResult;

void render_layer(cairo_t *cr, const NoteStore *store, bool pinned_layer, int64_t now);
HitResult hit_test_layer(const NoteStore *store, bool pinned_layer, int px, int py, int64_t now);

#endif
