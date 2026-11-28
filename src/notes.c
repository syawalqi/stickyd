#include "notes.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

static const PaperPalette PALETTES[PAPER_COUNT] = {
    { "cream", {0.937, 0.902, 0.784}, {0.898, 0.851, 0.706}, {0.784, 0.729, 0.565}, {0.141, 0.129, 0.098}, {0.424, 0.392, 0.322}, {0.486, 0.376, 0.149} },
    { "sage",  {0.867, 0.902, 0.835}, {0.816, 0.867, 0.773}, {0.694, 0.761, 0.639}, {0.118, 0.149, 0.110}, {0.345, 0.400, 0.325}, {0.247, 0.384, 0.227} },
    { "slate", {0.863, 0.894, 0.925}, {0.804, 0.847, 0.890}, {0.682, 0.745, 0.808}, {0.110, 0.137, 0.169}, {0.333, 0.384, 0.439}, {0.224, 0.353, 0.478} },
    { "stone", {0.910, 0.890, 0.863}, {0.867, 0.839, 0.804}, {0.761, 0.725, 0.678}, {0.145, 0.133, 0.122}, {0.416, 0.388, 0.357}, {0.392, 0.337, 0.286} }
};

static const PaperPalette URGENT_PALETTE = {
    "urgent", {0.953, 0.835, 0.835}, {0.918, 0.757, 0.757}, {0.722, 0.231, 0.231}, {0.180, 0.071, 0.071}, {0.478, 0.173, 0.173}, {0.659, 0.141, 0.141}
};

static const char *MONTHS[12] = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};

static const char *FULL_MONTHS[12] = {
    "January", "February", "March", "April", "May", "June",
    "July", "August", "September", "October", "November", "December"
};

int64_t now_ms(void) {
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (int64_t)tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

const PaperPalette *paper_palette(PaperKind kind, bool urgent) {
    if (urgent) return &URGENT_PALETTE;
    if (kind < 0 || kind >= PAPER_COUNT) kind = PAPER_CREAM;
    return &PALETTES[kind];
}

PaperKind paper_from_str(const char *s) {
    if (!s) return PAPER_CREAM;
    for (int i = 0; i < PAPER_COUNT; i++) {
        if (strcmp(PALETTES[i].id, s) == 0) return (PaperKind)i;
    }
    return PAPER_CREAM;
}

const char *paper_to_str(PaperKind kind) {
    if (kind < 0 || kind >= PAPER_COUNT) kind = PAPER_CREAM;
    return PALETTES[kind].id;
}

void store_init(NoteStore *s, const char *state_path) {
    memset(s, 0, sizeof(*s));
    s->visible = true;
    s->focused_idx = -1;
    snprintf(s->state_path, sizeof(s->state_path), "%s", state_path);
}

void store_free(NoteStore *s) {
    for (int i = 0; i < s->count; i++) free(s->items[i].text);
    free(s->items);
    s->items = NULL;
    s->count = 0;
    s->cap = 0;
}

void note_set_text(Note *n, const char *text) {
    size_t len = text ? strlen(text) : 0;
    if (len + 1 > n->text_cap) {
        size_t ncap = len + 128;
        char *buf = realloc(n->text, ncap);
        if (!buf) return;
        n->text = buf;
        n->text_cap = ncap;
    }
    if (len > 0) memcpy(n->text, text, len);
    n->text[len] = '\0';
    n->text_len = len;
}

void note_append_utf8(Note *n, const char *utf8, size_t len) {
    if (!utf8 || len == 0) return;
    if (n->text_len + len + 1 > n->text_cap) {
        size_t ncap = (n->text_len + len + 128) * 2;
        char *buf = realloc(n->text, ncap);
        if (!buf) return;
        n->text = buf;
        n->text_cap = ncap;
    }
    memcpy(n->text + n->text_len, utf8, len);
    n->text_len += len;
    n->text[n->text_len] = '\0';
}

void note_backspace(Note *n) {
    if (!n->text || n->text_len == 0) return;
    size_t i = n->text_len - 1;
    while (i > 0 && ((unsigned char)n->text[i] & 0xC0) == 0x80) i--;
    n->text_len = i;
    n->text[i] = '\0';
}

void note_snooze(Note *n, int minutes) {
    int64_t now = now_ms();
    int64_t base = n->deadline_at_ms > now ? n->deadline_at_ms : now;
    n->deadline_at_ms = base + (int64_t)minutes * 60000;
    n->last_ping_stage = 0;
    n->last_overdue_ping_ms = 0;
}

UrgencyLevel note_urgency(const Note *n, int64_t now) {
    if (n->deadline_at_ms <= 0) return URGENCY_NONE;
    int64_t diff = n->deadline_at_ms - now;
    if (diff <= 0) return URGENCY_OVERDUE;
    if (diff <= 60 * 60 * 1000) return URGENCY_WARNING;
    return URGENCY_NORMAL;
}

int note_effective_w(const Note *n) {
    int min_w = n->picker.open ? 250 : 210;
    return n->w > min_w ? n->w : min_w;
}

int note_effective_h(const Note *n) {
    int min_h = n->picker.open ? 290 : 150;
    return n->h > min_h ? n->h : min_h;
}

int store_add_note(NoteStore *s, const char *initial_text) {
    if (s->count >= s->cap) {
        int ncap = s->cap ? s->cap * 2 : 8;
        Note *arr = realloc(s->items, (size_t)ncap * sizeof(Note));
        if (!arr) return -1;
        s->items = arr;
        s->cap = ncap;
    }
    Note *n = &s->items[s->count];
    memset(n, 0, sizeof(*n));
    int64_t now = now_ms();
    snprintf(n->id, sizeof(n->id), "note-%lld-%d", (long long)now, s->count);
    n->created_at_ms = now;
    n->w = 270;
    n->h = 210;
    if (s->count > 0) {
        Note *prev = &s->items[s->count - 1];
        n->x = prev->x + 32;
        n->y = prev->y + 32;
        if (n->x > 960) n->x = 48 + (s->count % 6) * 28;
        if (n->y > 540) n->y = 64 + (s->count % 6) * 28;
        n->paper = (PaperKind)((prev->paper + 1) % PAPER_COUNT);
    } else {
        n->x = 48;
        n->y = 64;
        n->paper = PAPER_CREAM;
    }
    note_set_text(n, initial_text ? initial_text : "");
    s->visible = true;
    return s->count++;
}

void store_delete_note(NoteStore *s, int idx) {
    if (idx < 0 || idx >= s->count) return;
    free(s->items[idx].text);
    if (idx < s->count - 1) {
        memmove(&s->items[idx], &s->items[idx + 1], (size_t)(s->count - 1 - idx) * sizeof(Note));
    }
    s->count--;
    if (s->focused_idx == idx) s->focused_idx = -1;
    else if (s->focused_idx > idx) s->focused_idx--;
}

void store_bring_to_front(NoteStore *s, int idx) {
    if (idx < 0 || idx >= s->count - 1) return;
    Note tmp = s->items[idx];
    memmove(&s->items[idx], &s->items[idx + 1], (size_t)(s->count - 1 - idx) * sizeof(Note));
    s->items[s->count - 1] = tmp;
    if (s->focused_idx == idx) s->focused_idx = s->count - 1;
    else if (s->focused_idx > idx) s->focused_idx--;
}

int store_count_layer(const NoteStore *s, bool pinned) {
    int c = 0;
    for (int i = 0; i < s->count; i++) {
        if (s->items[i].pinned == pinned) c++;
    }
    return c;
}

void format_short_date(int64_t ms, char *buf, size_t sz) {
    if (ms <= 0) { buf[0] = '\0'; return; }
    time_t sec = (time_t)(ms / 1000);
    struct tm lt;
    localtime_r(&sec, &lt);
    snprintf(buf, sz, "%s %d", MONTHS[lt.tm_mon], lt.tm_mday);
}

void format_date_time(int64_t ms, char *buf, size_t sz) {
    if (ms <= 0) { buf[0] = '\0'; return; }
    time_t sec = (time_t)(ms / 1000);
    struct tm lt;
    localtime_r(&sec, &lt);
    snprintf(buf, sz, "%s %d · %02d:%02d", MONTHS[lt.tm_mon], lt.tm_mday, lt.tm_hour, lt.tm_min);
}

void format_countdown(int64_t deadline_ms, int64_t now, char *buf, size_t sz) {
    if (deadline_ms <= 0) { buf[0] = '\0'; return; }
    int64_t diff = deadline_ms - now;
    bool overdue = diff <= 0;
    int64_t abs_min = (overdue ? -diff : diff) / 60000;
    if (overdue) {
        if (abs_min < 1) snprintf(buf, sz, "OVERDUE");
        else if (abs_min < 60) snprintf(buf, sz, "OVERDUE %lldm", (long long)abs_min);
        else if (abs_min < 1440) {
            long long h = abs_min / 60, m = abs_min % 60;
            if (m) snprintf(buf, sz, "OVERDUE %lldh %lldm", h, m);
            else snprintf(buf, sz, "OVERDUE %lldh", h);
        } else {
            snprintf(buf, sz, "OVERDUE %lldd", (long long)(abs_min / 1440));
        }
    } else {
        if (abs_min < 1) snprintf(buf, sz, "<1m");
        else if (abs_min < 60) snprintf(buf, sz, "%lldm", (long long)abs_min);
        else if (abs_min < 1440) {
            long long h = abs_min / 60, m = abs_min % 60;
            if (m) snprintf(buf, sz, "%lldh %lldm", h, m);
            else snprintf(buf, sz, "%lldh", h);
        } else {
            long long d = abs_min / 1440, h = (abs_min % 1440) / 60;
            if (h) snprintf(buf, sz, "%lldd %lldh", d, h);
            else snprintf(buf, sz, "%lldd", d);
        }
    }
}

void format_month_year(int year, int month, char *buf, size_t sz) {
    if (month < 0) month = 0;
    if (month > 11) month = 11;
    snprintf(buf, sz, "%s %d", FULL_MONTHS[month], year);
}

void build_calendar_cells(int year, int month, int64_t now, CalCell out[42]) {
    struct tm first = {0};
    first.tm_year = year - 1900;
    first.tm_mon = month;
    first.tm_mday = 1;
    first.tm_hour = 12;
    mktime(&first);
    int offset = (first.tm_wday + 6) % 7; /* Monday-first */

    time_t nsec = (time_t)(now / 1000);
    struct tm today;
    localtime_r(&nsec, &today);

    for (int i = 0; i < 42; i++) {
        struct tm d = first;
        d.tm_mday = 1 - offset + i;
        mktime(&d);
        out[i].year = d.tm_year + 1900;
        out[i].month = d.tm_mon;
        out[i].day = d.tm_mday;
        out[i].in_month = (d.tm_mon == month);
        out[i].is_today = (d.tm_year == today.tm_year && d.tm_mon == today.tm_mon && d.tm_mday == today.tm_mday);
    }
}

void picker_open(Note *n, int64_t now) {
    time_t sec = (time_t)((n->deadline_at_ms > 0 ? n->deadline_at_ms : now + 3600000) / 1000);
    struct tm lt;
    localtime_r(&sec, &lt);
    n->picker.open = true;
    n->picker.view_year = lt.tm_year + 1900;
    n->picker.view_month = lt.tm_mon;
    n->picker.sel_year = lt.tm_year + 1900;
    n->picker.sel_month = lt.tm_mon;
    n->picker.sel_day = lt.tm_mday;
    n->picker.sel_hour = lt.tm_hour;
    n->picker.sel_minute = n->deadline_at_ms > 0 ? lt.tm_min : (lt.tm_min / 5) * 5;
}

void picker_shift_month(PickerState *p, int delta) {
    struct tm d = {0};
    d.tm_year = p->view_year - 1900;
    d.tm_mon = p->view_month + delta;
    d.tm_mday = 1;
    d.tm_hour = 12;
    mktime(&d);
    p->view_year = d.tm_year + 1900;
    p->view_month = d.tm_mon;
}

int64_t picker_commit_ms(const PickerState *p) {
    struct tm d = {0};
    d.tm_year = p->sel_year - 1900;
    d.tm_mon = p->sel_month;
    d.tm_mday = p->sel_day;
    d.tm_hour = p->sel_hour;
    d.tm_min = p->sel_minute;
    d.tm_isdst = -1;
    time_t t = mktime(&d);
    return (int64_t)t * 1000;
}

static void send_critical_ping(const char *text, const char *countdown, bool overdue) {
    char first_line[128] = "Untitled sticky note";
    if (text && text[0]) {
        size_t i = 0;
        while (text[i] && text[i] != '\n' && i < sizeof(first_line) - 4) {
            first_line[i] = text[i];
            i++;
        }
        first_line[i] = '\0';
        if (text[i] && text[i] != '\n') strcat(first_line, "...");
    }
    char body[200];
    snprintf(body, sizeof(body), "%s\n%s", first_line, countdown);
    const char *title = overdue ? "STICKY NOTE OVERDUE" : "Sticky Note Deadline Near";

    pid_t pid = fork();
    if (pid == 0) {
        if (fork() == 0) {
            execlp("notify-send", "notify-send", "-u", "critical", "-a", "Sticky Notes", title, body, (char *)NULL);
            _exit(127);
        }
        _exit(0);
    }
}

bool store_tick_deadlines(NoteStore *s) {
    int64_t now = now_ms();
    bool changed = false;
    for (int i = 0; i < s->count; i++) {
        Note *n = &s->items[i];
        if (n->deadline_at_ms <= 0) continue;
        UrgencyLevel lvl = note_urgency(n, now);
        if (lvl != URGENCY_WARNING && lvl != URGENCY_OVERDUE) continue;

        if (!s->visible) { s->visible = true; changed = true; }
        char cd[64];
        format_countdown(n->deadline_at_ms, now, cd, sizeof(cd));
        int64_t diff = n->deadline_at_ms - now;

        if (lvl == URGENCY_OVERDUE) {
            if (!n->pinned) { n->pinned = true; changed = true; }
            if (n->last_ping_stage < 3 || (now - n->last_overdue_ping_ms) >= 15 * 60 * 1000) {
                n->last_ping_stage = 3;
                n->last_overdue_ping_ms = now;
                send_critical_ping(n->text, cd, true);
                changed = true;
            }
        } else if (diff <= 15 * 60 * 1000) {
            if (n->last_ping_stage < 2) {
                if (!n->pinned) n->pinned = true;
                n->last_ping_stage = 2;
                send_critical_ping(n->text, cd, false);
                changed = true;
            }
        } else {
            if (n->last_ping_stage < 1) {
                if (!n->pinned) n->pinned = true;
                n->last_ping_stage = 1;
                send_critical_ping(n->text, cd, false);
                changed = true;
            }
        }
    }
    return changed;
}

/* ---------- Minimal JSON serializer & parser ---------- */

static void write_json_str(FILE *f, const char *s) {
    fputc('"', f);
    if (s) {
        for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
            switch (*p) {
                case '"':  fputs("\\\"", f); break;
                case '\\': fputs("\\\\", f); break;
                case '\n': fputs("\\n", f);  break;
                case '\r': fputs("\\r", f);  break;
                case '\t': fputs("\\t", f);  break;
                default:
                    if (*p < 0x20) fprintf(f, "\\u%04x", *p);
                    else fputc(*p, f);
            }
        }
    }
    fputc('"', f);
}

bool store_save(const NoteStore *s) {
    char tmp[540];
    snprintf(tmp, sizeof(tmp), "%s.tmp", s->state_path);
    FILE *f = fopen(tmp, "w");
    if (!f) return false;
    fprintf(f, "{\n  \"version\": 1,\n  \"visible\": %s,\n  \"notes\": [\n", s->visible ? "true" : "false");
    for (int i = 0; i < s->count; i++) {
        const Note *n = &s->items[i];
        fprintf(f, "    {\n");
        fprintf(f, "      \"id\": "); write_json_str(f, n->id); fprintf(f, ",\n");
        fprintf(f, "      \"text\": "); write_json_str(f, n->text); fprintf(f, ",\n");
        fprintf(f, "      \"createdAt\": %lld,\n", (long long)n->created_at_ms);
        fprintf(f, "      \"deadlineAt\": %lld,\n", (long long)n->deadline_at_ms);
        fprintf(f, "      \"x\": %d,\n", n->x);
        fprintf(f, "      \"y\": %d,\n", n->y);
        fprintf(f, "      \"width\": %d,\n", n->w);
        fprintf(f, "      \"height\": %d,\n", n->h);
        fprintf(f, "      \"pinned\": %s,\n", n->pinned ? "true" : "false");
        fprintf(f, "      \"paper\": "); write_json_str(f, paper_to_str(n->paper)); fprintf(f, ",\n");
        fprintf(f, "      \"lastPingStage\": %d,\n", n->last_ping_stage);
        fprintf(f, "      \"lastOverduePingAt\": %lld\n", (long long)n->last_overdue_ping_ms);
        fprintf(f, "    }%s\n", (i + 1 < s->count) ? "," : "");
    }
    fprintf(f, "  ]\n}\n");
    fclose(f);
    return rename(tmp, s->state_path) == 0;
}

static void skip_ws(const char **p) {
    while (**p && isspace((unsigned char)**p)) (*p)++;
}

static char *parse_json_str(const char **p) {
    skip_ws(p);
    if (**p != '"') return NULL;
    (*p)++;
    size_t cap = 64, len = 0;
    char *out = malloc(cap);
    if (!out) return NULL;
    while (**p && **p != '"') {
        unsigned char c = (unsigned char)**p;
        (*p)++;
        if (c == '\\' && **p) {
            char e = **p;
            (*p)++;
            switch (e) {
                case 'n':  c = '\n'; break;
                case 'r':  c = '\r'; break;
                case 't':  c = '\t'; break;
                case '"':  c = '"';  break;
                case '\\': c = '\\'; break;
                case '/':  c = '/';  break;
                case 'u': {
                    unsigned int code = 0;
                    for (int k = 0; k < 4 && **p; k++) {
                        char h = **p; (*p)++;
                        code <<= 4;
                        if (h >= '0' && h <= '9') code |= (unsigned)(h - '0');
                        else if (h >= 'a' && h <= 'f') code |= (unsigned)(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') code |= (unsigned)(h - 'A' + 10);
                    }
                    if (len + 4 >= cap) {
                        cap *= 2;
                        char *tmp = realloc(out, cap);
                        if (!tmp) { free(out); return NULL; }
                        out = tmp;
                    }
                    if (code < 0x80) out[len++] = (char)code;
                    else if (code < 0x800) {
                        out[len++] = (char)(0xC0 | (code >> 6));
                        out[len++] = (char)(0x80 | (code & 0x3F));
                    } else {
                        out[len++] = (char)(0xE0 | (code >> 12));
                        out[len++] = (char)(0x80 | ((code >> 6) & 0x3F));
                        out[len++] = (char)(0x80 | (code & 0x3F));
                    }
                    continue;
                }
                default: c = (unsigned char)e; break;
            }
        }
        if (len + 2 >= cap) {
            cap *= 2;
            char *tmp = realloc(out, cap);
            if (!tmp) { free(out); return NULL; }
            out = tmp;
        }
        out[len++] = (char)c;
    }
    if (**p == '"') (*p)++;
    out[len] = '\0';
    return out;
}

static int64_t parse_json_int(const char **p) {
    skip_ws(p);
    char *end = NULL;
    double v = strtod(*p, &end);
    if (end && end != *p) *p = end;
    return (int64_t)v;
}

static bool parse_json_bool(const char **p) {
    skip_ws(p);
    if (strncmp(*p, "true", 4) == 0) { *p += 4; return true; }
    if (strncmp(*p, "false", 5) == 0) { *p += 5; return false; }
    return false;
}

static void skip_json_value(const char **p) {
    skip_ws(p);
    if (**p == '"') { char *s = parse_json_str(p); free(s); return; }
    if (**p == '{') {
        int depth = 1; (*p)++;
        while (**p && depth > 0) {
            if (**p == '"') { char *s = parse_json_str(p); free(s); continue; }
            if (**p == '{') depth++;
            else if (**p == '}') depth--;
            (*p)++;
        }
        return;
    }
    if (**p == '[') {
        int depth = 1; (*p)++;
        while (**p && depth > 0) {
            if (**p == '"') { char *s = parse_json_str(p); free(s); continue; }
            if (**p == '[') depth++;
            else if (**p == ']') depth--;
            (*p)++;
        }
        return;
    }
    while (**p && **p != ',' && **p != '}' && **p != ']' && !isspace((unsigned char)**p)) (*p)++;
}

bool store_load(NoteStore *s) {
    FILE *f = fopen(s->state_path, "r");
    if (!f) {
        store_add_note(s, "Welcome to Sticky Notes!\n\n• Drag header to move\n• Pin icon floats over Hyprland\n• Click 'Set deadline' for calendar & alerts\n• SUPER+SHIFT+S toggles notes");
        store_save(s);
        return true;
    }
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (fsz <= 0 || fsz > 16 * 1024 * 1024) { fclose(f); return false; }
    char *buf = malloc((size_t)fsz + 1);
    if (!buf) { fclose(f); return false; }
    size_t rd = fread(buf, 1, (size_t)fsz, f);
    buf[rd] = '\0';
    fclose(f);

    const char *p = buf;
    skip_ws(&p);
    if (*p != '{') { free(buf); return false; }
    p++;
    while (*p) {
        skip_ws(&p);
        if (*p == '}') break;
        if (*p == ',') { p++; continue; }
        char *key = parse_json_str(&p);
        if (!key) break;
        skip_ws(&p);
        if (*p == ':') p++;
        if (strcmp(key, "visible") == 0) {
            s->visible = parse_json_bool(&p);
        } else if (strcmp(key, "notes") == 0) {
            skip_ws(&p);
            if (*p == '[') {
                p++;
                while (*p) {
                    skip_ws(&p);
                    if (*p == ']') { p++; break; }
                    if (*p == ',') { p++; continue; }
                    if (*p != '{') { skip_json_value(&p); continue; }
                    p++;
                    int idx = store_add_note(s, "");
                    if (idx < 0) break;
                    Note *n = &s->items[idx];
                    while (*p) {
                        skip_ws(&p);
                        if (*p == '}') { p++; break; }
                        if (*p == ',') { p++; continue; }
                        char *nk = parse_json_str(&p);
                        if (!nk) break;
                        skip_ws(&p);
                        if (*p == ':') p++;
                        if (strcmp(nk, "id") == 0) {
                            char *v = parse_json_str(&p);
                            if (v) { snprintf(n->id, sizeof(n->id), "%s", v); free(v); }
                        } else if (strcmp(nk, "text") == 0) {
                            char *v = parse_json_str(&p);
                            if (v) { note_set_text(n, v); free(v); }
                        } else if (strcmp(nk, "createdAt") == 0) {
                            n->created_at_ms = parse_json_int(&p);
                        } else if (strcmp(nk, "deadlineAt") == 0) {
                            n->deadline_at_ms = parse_json_int(&p);
                        } else if (strcmp(nk, "x") == 0) {
                            n->x = (int)parse_json_int(&p);
                        } else if (strcmp(nk, "y") == 0) {
                            n->y = (int)parse_json_int(&p);
                        } else if (strcmp(nk, "width") == 0) {
                            int w = (int)parse_json_int(&p);
                            n->w = w >= 210 ? w : 210;
                        } else if (strcmp(nk, "height") == 0) {
                            int h = (int)parse_json_int(&p);
                            n->h = h >= 150 ? h : 150;
                        } else if (strcmp(nk, "pinned") == 0) {
                            n->pinned = parse_json_bool(&p);
                        } else if (strcmp(nk, "paper") == 0) {
                            char *v = parse_json_str(&p);
                            if (v) { n->paper = paper_from_str(v); free(v); }
                        } else if (strcmp(nk, "lastPingStage") == 0) {
                            n->last_ping_stage = (int)parse_json_int(&p);
                        } else if (strcmp(nk, "lastOverduePingAt") == 0) {
                            n->last_overdue_ping_ms = parse_json_int(&p);
                        } else {
                            skip_json_value(&p);
                        }
                        free(nk);
                    }
                }
            } else {
                skip_json_value(&p);
            }
        } else {
            skip_json_value(&p);
        }
        free(key);
    }
    free(buf);
    return true;
}
