#ifndef STICKYD_NOTES_H
#define STICKYD_NOTES_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

typedef enum {
    PAPER_CREAM = 0,
    PAPER_SAGE  = 1,
    PAPER_SLATE = 2,
    PAPER_STONE = 3,
    PAPER_COUNT = 4
} PaperKind;

typedef enum {
    URGENCY_NONE = 0,
    URGENCY_NORMAL,
    URGENCY_WARNING,
    URGENCY_OVERDUE
} UrgencyLevel;

typedef struct {
    double r, g, b;
} Rgb;

typedef struct {
    const char *id;
    Rgb paper;
    Rgb header;
    Rgb border;
    Rgb ink;
    Rgb muted;
    Rgb accent;
} PaperPalette;

typedef struct {
    int year, month, day; /* month: 0..11 */
    bool in_month;
    bool is_today;
} CalCell;

typedef struct {
    bool open;
    int view_year, view_month;
    int sel_year, sel_month, sel_day;
    int sel_hour, sel_minute;
} PickerState;

typedef struct {
    char id[64];
    char *text;
    size_t text_len;
    size_t text_cap;
    int64_t created_at_ms;
    int64_t deadline_at_ms;
    int x, y, w, h;
    bool pinned;
    PaperKind paper;
    int last_ping_stage;
    int64_t last_overdue_ping_ms;
    PickerState picker;
} Note;

typedef struct {
    Note *items;
    int count;
    int cap;
    bool visible;
    int focused_idx;
    char state_path[512];
} NoteStore;

int64_t now_ms(void);
const PaperPalette *paper_palette(PaperKind kind, bool urgent);
PaperKind paper_from_str(const char *s);
const char *paper_to_str(PaperKind kind);

void store_init(NoteStore *s, const char *state_path);
void store_free(NoteStore *s);
bool store_load(NoteStore *s);
bool store_save(const NoteStore *s);

int store_add_note(NoteStore *s, const char *initial_text);
void store_delete_note(NoteStore *s, int idx);
void store_bring_to_front(NoteStore *s, int idx);

void note_set_text(Note *n, const char *text);
void note_append_utf8(Note *n, const char *utf8, size_t len);
void note_backspace(Note *n);
void note_snooze(Note *n, int minutes);

UrgencyLevel note_urgency(const Note *n, int64_t now);
int note_effective_w(const Note *n);
int note_effective_h(const Note *n);

void format_short_date(int64_t ms, char *buf, size_t sz);
void format_date_time(int64_t ms, char *buf, size_t sz);
void format_countdown(int64_t deadline_ms, int64_t now, char *buf, size_t sz);
void format_month_year(int year, int month, char *buf, size_t sz);
void build_calendar_cells(int year, int month, int64_t now, CalCell out[42]);
void picker_open(Note *n, int64_t now);
void picker_shift_month(PickerState *p, int delta);
int64_t picker_commit_ms(const PickerState *p);

bool store_tick_deadlines(NoteStore *s);
int store_count_layer(const NoteStore *s, bool pinned);

#endif
