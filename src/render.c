#include "render.h"

#include <math.h>
#include <pango/pangocairo.h>
#include <stdio.h>
#include <string.h>

#define HEADER_H 28
#define FOOTER_H 26

static void set_rgb(cairo_t *cr, Rgb c, double a) {
    cairo_set_source_rgba(cr, c.r, c.g, c.b, a);
}

static void rounded_rect(cairo_t *cr, double x, double y, double w, double h, double r) {
    if (r > w / 2.0) r = w / 2.0;
    if (r > h / 2.0) r = h / 2.0;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2.0, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2.0);
    cairo_arc(cr, x + r, y + h - r, r, M_PI / 2.0, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 3.0 * M_PI / 2.0);
    cairo_close_path(cr);
}

static void draw_text_line(cairo_t *cr, const char *txt, double x, double y, double max_w, double h,
                           const char *font_desc, Rgb color, double alpha, bool center, bool elide) {
    PangoLayout *layout = pango_cairo_create_layout(cr);
    PangoFontDescription *desc = pango_font_description_from_string(font_desc);
    pango_layout_set_font_description(layout, desc);
    pango_layout_set_text(layout, txt ? txt : "", -1);
    if (max_w > 0) {
        pango_layout_set_width(layout, (int)(max_w * PANGO_SCALE));
        if (elide) pango_layout_set_ellipsize(layout, PANGO_ELLIPSIZE_END);
        if (center) pango_layout_set_alignment(layout, PANGO_ALIGN_CENTER);
    }
    int tw = 0, th = 0;
    pango_layout_get_pixel_size(layout, &tw, &th);
    double ty = y + (h - th) / 2.0;
    double tx = x;
    if (center && max_w <= 0) tx = x - tw / 2.0;
    set_rgb(cr, color, alpha);
    cairo_move_to(cr, tx, ty);
    pango_cairo_show_layout(cr, layout);
    pango_font_description_free(desc);
    g_object_unref(layout);
}

static bool pt_in(int px, int py, int x, int y, int w, int h) {
    return px >= x && px < x + w && py >= y && py < y + h;
}

/* Compute exact picker geometry relative to note (nx, ny, nw, nh) */
typedef struct {
    int bx, by, bw, bh;
    int preset_y, preset_w;
    int mon_y;
    int grid_y, cell_w, cell_h;
    int time_y;
} PickerGeo;

static PickerGeo picker_geo(int nx, int ny, int nw, int nh) {
    PickerGeo g;
    g.bx = nx + 8;
    g.by = ny + HEADER_H + 8;
    g.bw = nw - 16;
    g.bh = nh - HEADER_H - FOOTER_H - 16;
    g.preset_y = g.by;
    g.preset_w = (g.bw - 12) / 4;
    g.mon_y = g.preset_y + 26;
    g.grid_y = g.mon_y + 40;
    g.cell_w = g.bw / 7;
    g.cell_h = 20;
    g.time_y = g.grid_y + 6 * (g.cell_h + 2) + 8;
    return g;
}

static void render_picker(cairo_t *cr, const Note *n, const PaperPalette *pal, int64_t now) {
    int nx = n->x, ny = n->y, nw = note_effective_w(n), nh = note_effective_h(n);
    PickerGeo g = picker_geo(nx, ny, nw, nh);

    /* Quick presets */
    static const char *presets[4] = { "+30m", "+2h", "Tmrw", "Clear" };
    for (int i = 0; i < 4; i++) {
        int px = g.bx + i * (g.preset_w + 4);
        rounded_rect(cr, px, g.preset_y, g.preset_w, 20, 3);
        set_rgb(cr, pal->ink, 0.06);
        cairo_fill_preserve(cr);
        set_rgb(cr, pal->border, 0.85);
        cairo_set_line_width(cr, 1.0);
        cairo_stroke(cr);
        draw_text_line(cr, presets[i], px, g.preset_y, g.preset_w, 20,
                       "Sans 8", (i == 3 ? pal->muted : pal->ink), 1.0, true, false);
    }

    /* Month header */
    char mybuf[48];
    format_month_year(n->picker.view_year, n->picker.view_month, mybuf, sizeof(mybuf));
    draw_text_line(cr, "‹", g.bx, g.mon_y, 22, 20, "Sans Bold 11", pal->ink, 1.0, true, false);
    draw_text_line(cr, mybuf, g.bx + 22, g.mon_y, g.bw - 44, 20, "Sans Bold 9", pal->ink, 1.0, true, false);
    draw_text_line(cr, "›", g.bx + g.bw - 22, g.mon_y, 22, 20, "Sans Bold 11", pal->ink, 1.0, true, false);

    /* Weekday headers */
    static const char *wdays[7] = { "Mo", "Tu", "We", "Th", "Fr", "Sa", "Su" };
    for (int i = 0; i < 7; i++) {
        draw_text_line(cr, wdays[i], g.bx + i * g.cell_w, g.mon_y + 22, g.cell_w, 16,
                       "Sans 7.5", pal->muted, 1.0, true, false);
    }

    /* 7x6 Calendar cells */
    CalCell cells[42];
    build_calendar_cells(n->picker.view_year, n->picker.view_month, now, cells);
    for (int i = 0; i < 42; i++) {
        int col = i % 7, row = i / 7;
        int cx = g.bx + col * g.cell_w;
        int cy = g.grid_y + row * (g.cell_h + 2);
        bool sel = (cells[i].year == n->picker.sel_year &&
                    cells[i].month == n->picker.sel_month &&
                    cells[i].day == n->picker.sel_day);
        if (sel) {
            rounded_rect(cr, cx + 1, cy, g.cell_w - 2, g.cell_h, 3);
            set_rgb(cr, pal->ink, 1.0);
            cairo_fill(cr);
        } else if (cells[i].is_today) {
            rounded_rect(cr, cx + 1.5, cy + 0.5, g.cell_w - 3, g.cell_h - 1, 3);
            set_rgb(cr, pal->accent, 0.9);
            cairo_set_line_width(cr, 1.0);
            cairo_stroke(cr);
        }
        char dbuf[8];
        snprintf(dbuf, sizeof(dbuf), "%d", cells[i].day);
        Rgb tc = sel ? pal->paper : (cells[i].in_month ? pal->ink : pal->muted);
        double ta = sel ? 1.0 : (cells[i].in_month ? 1.0 : 0.45);
        draw_text_line(cr, dbuf, cx, cy, g.cell_w, g.cell_h,
                       (sel || cells[i].is_today) ? "Sans Bold 8" : "Sans 8", tc, ta, true, false);
    }

    /* Divider */
    set_rgb(cr, pal->border, 0.8);
    cairo_set_line_width(cr, 1.0);
    cairo_move_to(cr, g.bx, g.time_y - 4);
    cairo_line_to(cr, g.bx + g.bw, g.time_y - 4);
    cairo_stroke(cr);

    /* Time steppers (left) */
    int tx = g.bx;
    char hbuf[8], mbuf[8];
    snprintf(hbuf, sizeof(hbuf), "%02d", n->picker.sel_hour);
    snprintf(mbuf, sizeof(mbuf), "%02d", n->picker.sel_minute);

    int boxes[4] = { tx, tx + 42, tx + 70, tx + 112 };
    const char *syms[4] = { "−", "+", "−", "+" };
    for (int i = 0; i < 4; i++) {
        rounded_rect(cr, boxes[i], g.time_y, 18, 20, 3);
        set_rgb(cr, pal->ink, 0.08);
        cairo_fill(cr);
        draw_text_line(cr, syms[i], boxes[i], g.time_y, 18, 20, "Sans Bold 9", pal->ink, 1.0, true, false);
    }
    draw_text_line(cr, hbuf, tx + 20, g.time_y, 20, 20, "Sans Bold 9", pal->ink, 1.0, true, false);
    draw_text_line(cr, ":", tx + 61, g.time_y, 8, 20, "Sans Bold 9", pal->muted, 1.0, true, false);
    draw_text_line(cr, mbuf, tx + 90, g.time_y, 20, 20, "Sans Bold 9", pal->ink, 1.0, true, false);

    /* Cancel & Set (right) */
    int set_x = g.bx + g.bw - 38;
    int can_x = set_x - 26;
    draw_text_line(cr, "×", can_x, g.time_y, 22, 20, "Sans 11", pal->muted, 1.0, true, false);
    rounded_rect(cr, set_x, g.time_y, 38, 20, 3);
    set_rgb(cr, pal->ink, 1.0);
    cairo_fill(cr);
    draw_text_line(cr, "Set", set_x, g.time_y, 38, 20, "Sans Bold 8.5", pal->paper, 1.0, true, false);
}

static void render_note(cairo_t *cr, const Note *n, bool focused, int64_t now) {
    UrgencyLevel urg = note_urgency(n, now);
    bool is_urgent = (urg == URGENCY_WARNING || urg == URGENCY_OVERDUE);
    const PaperPalette *pal = paper_palette(n->paper, is_urgent);

    int x = n->x, y = n->y;
    int w = note_effective_w(n), h = note_effective_h(n);

    cairo_save(cr);

    /* Subtle drop shadow */
    rounded_rect(cr, x + 2, y + 3, w, h, 3);
    cairo_set_source_rgba(cr, 0.0, 0.0, 0.0, 0.18);
    cairo_fill(cr);

    /* Paper card background */
    rounded_rect(cr, x, y, w, h, 3);
    set_rgb(cr, pal->paper, 1.0);
    cairo_fill(cr);

    /* Clip interior to card */
    rounded_rect(cr, x, y, w, h, 3);
    cairo_clip(cr);

    /* Header adhesive band */
    cairo_rectangle(cr, x, y, w, HEADER_H);
    set_rgb(cr, pal->header, 1.0);
    cairo_fill(cr);

    set_rgb(cr, pal->border, 0.75);
    cairo_set_line_width(cr, 1.0);
    cairo_move_to(cr, x, y + HEADER_H + 0.5);
    cairo_line_to(cr, x + w, y + HEADER_H + 0.5);
    cairo_stroke(cr);

    /* Left: paper swatch + created date */
    int date_x = x + 10;
    if (!is_urgent) {
        rounded_rect(cr, x + 9, y + 9, 10, 10, 2);
        set_rgb(cr, pal->paper, 1.0);
        cairo_fill_preserve(cr);
        set_rgb(cr, pal->accent, 1.0);
        cairo_set_line_width(cr, 1.0);
        cairo_stroke(cr);
        date_x = x + 25;
    }
    char created_buf[32];
    format_short_date(n->created_at_ms, created_buf, sizeof(created_buf));
    draw_text_line(cr, created_buf, date_x, y, 90, HEADER_H, "Sans 8.5", pal->muted, 1.0, false, true);

    /* Right buttons: [Snooze] [Pin] [+] [×] */
    int del_x = x + w - 24;
    int add_x = del_x - 22;
    int pin_x = add_x - 24;

    if (is_urgent) {
        int snz_x = pin_x - 42;
        rounded_rect(cr, snz_x, y + 4, 38, 20, 3);
        set_rgb(cr, pal->accent, 0.92);
        cairo_fill(cr);
        draw_text_line(cr, "+15m", snz_x, y + 4, 38, 20, "Sans Bold 8", (Rgb){1, 1, 1}, 1.0, true, false);
    }

    if (n->pinned) {
        rounded_rect(cr, pin_x, y + 4, 22, 20, 3);
        set_rgb(cr, pal->accent, 0.2);
        cairo_fill(cr);
    }
    draw_text_line(cr, n->pinned ? "●" : "○", pin_x, y + 4, 22, 20, "Sans 9.5",
                   n->pinned ? pal->accent : pal->muted, 1.0, true, false);
    draw_text_line(cr, "+", add_x, y + 4, 20, 20, "Sans 11", pal->muted, 1.0, true, false);
    draw_text_line(cr, "×", del_x, y + 4, 20, 20, "Sans 11", pal->muted, 1.0, true, false);

    /* Body: DatePicker OR Note Text */
    if (n->picker.open) {
        render_picker(cr, n, pal, now);
    } else {
        int bx = x + 10, by = y + HEADER_H + 8;
        int bw = w - 20, bh = h - HEADER_H - FOOTER_H - 14;
        cairo_save(cr);
        cairo_rectangle(cr, bx, by, bw, bh);
        cairo_clip(cr);

        PangoLayout *layout = pango_cairo_create_layout(cr);
        PangoFontDescription *desc = pango_font_description_from_string("Sans 10");
        pango_layout_set_font_description(layout, desc);
        pango_layout_set_width(layout, bw * PANGO_SCALE);
        pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);

        if (n->text_len == 0 && !focused) {
            pango_layout_set_text(layout, "Write a reminder...", -1);
            set_rgb(cr, pal->muted, 0.65);
            cairo_move_to(cr, bx, by);
            pango_cairo_show_layout(cr, layout);
        } else {
            pango_layout_set_text(layout, n->text ? n->text : "", (int)n->text_len);
            set_rgb(cr, pal->ink, 1.0);
            cairo_move_to(cr, bx, by);
            pango_cairo_show_layout(cr, layout);

            if (focused) {
                PangoRectangle strong;
                pango_layout_get_cursor_pos(layout, (int)n->text_len, &strong, NULL);
                double cx = bx + (double)strong.x / PANGO_SCALE;
                double cy = by + (double)strong.y / PANGO_SCALE;
                double ch = (double)strong.height / PANGO_SCALE;
                if (ch < 12) ch = 14;
                set_rgb(cr, pal->accent, 0.95);
                cairo_set_line_width(cr, 1.5);
                cairo_move_to(cr, cx + 0.5, cy);
                cairo_line_to(cr, cx + 0.5, cy + ch);
                cairo_stroke(cr);
            }
        }
        pango_font_description_free(desc);
        g_object_unref(layout);
        cairo_restore(cr);
    }

    /* Footer divider + overflow-safe deadline chip + resize grip */
    int fy = y + h - FOOTER_H;
    set_rgb(cr, pal->border, 0.65);
    cairo_set_line_width(cr, 1.0);
    cairo_move_to(cr, x, fy + 0.5);
    cairo_line_to(cr, x + w, fy + 0.5);
    cairo_stroke(cr);

    int chip_w = w - 32;
    if (chip_w > 20) {
        if (n->picker.open || is_urgent) {
            rounded_rect(cr, x + 8, fy + 3, chip_w, 20, 3);
            set_rgb(cr, is_urgent ? pal->accent : pal->ink, is_urgent ? 0.14 : 0.08);
            cairo_fill(cr);
        }
        char dl_buf[96];
        if (n->deadline_at_ms <= 0) {
            snprintf(dl_buf, sizeof(dl_buf), "Set deadline");
        } else {
            char cd[40], dt[40];
            format_countdown(n->deadline_at_ms, now, cd, sizeof(cd));
            if (is_urgent) {
                snprintf(dl_buf, sizeof(dl_buf), "! %s", cd);
            } else {
                format_date_time(n->deadline_at_ms, dt, sizeof(dt));
                snprintf(dl_buf, sizeof(dl_buf), "%s (%s)", dt, cd);
            }
        }
        draw_text_line(cr, dl_buf, x + 12, fy + 3, chip_w - 8, 20,
                       is_urgent ? "Sans Bold 8.5" : "Sans 8.5",
                       is_urgent ? pal->accent : (n->deadline_at_ms > 0 ? pal->ink : pal->muted),
                       1.0, false, true);
    }

    /* Resize grip */
    draw_text_line(cr, "◢", x + w - 18, fy + 6, 16, 16, "Sans 7.5", pal->muted, 0.65, true, false);

    cairo_restore(cr);

    /* Outer border (drawn after clip restore) */
    rounded_rect(cr, x + 0.5, y + 0.5, w - 1, h - 1, 3);
    set_rgb(cr, pal->border, 1.0);
    cairo_set_line_width(cr, is_urgent ? 2.0 : 1.0);
    cairo_stroke(cr);
}

void render_layer(cairo_t *cr, const NoteStore *store, bool pinned_layer, int64_t now) {
    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_SOURCE);
    cairo_set_source_rgba(cr, 0, 0, 0, 0);
    cairo_paint(cr);
    cairo_restore(cr);

    if (!store->visible) return;
    for (int i = 0; i < store->count; i++) {
        if (store->items[i].pinned != pinned_layer) continue;
        render_note(cr, &store->items[i], (i == store->focused_idx), now);
    }
}

HitResult hit_test_layer(const NoteStore *store, bool pinned_layer, int px, int py, int64_t now) {
    HitResult res = { HIT_NONE, -1, -1 };
    if (!store->visible) return res;

    /* Iterate top-most note first */
    for (int i = store->count - 1; i >= 0; i--) {
        const Note *n = &store->items[i];
        if (n->pinned != pinned_layer) continue;
        int x = n->x, y = n->y, w = note_effective_w(n), h = note_effective_h(n);
        if (!pt_in(px, py, x, y, w, h)) continue;

        res.note_idx = i;
        UrgencyLevel urg = note_urgency(n, now);
        bool is_urgent = (urg == URGENCY_WARNING || urg == URGENCY_OVERDUE);

        /* Header */
        if (py < y + HEADER_H) {
            int del_x = x + w - 24;
            int add_x = del_x - 22;
            int pin_x = add_x - 24;
            if (pt_in(px, py, del_x, y, 24, HEADER_H)) { res.kind = HIT_DELETE; return res; }
            if (pt_in(px, py, add_x, y, 22, HEADER_H)) { res.kind = HIT_ADD; return res; }
            if (pt_in(px, py, pin_x, y, 24, HEADER_H)) { res.kind = HIT_PIN; return res; }
            if (is_urgent && pt_in(px, py, pin_x - 42, y, 40, HEADER_H)) { res.kind = HIT_SNOOZE; return res; }
            if (!is_urgent && pt_in(px, py, x + 4, y + 4, 20, 20)) { res.kind = HIT_SWATCH; return res; }
            res.kind = HIT_HEADER_DRAG;
            return res;
        }

        /* Footer */
        int fy = y + h - FOOTER_H;
        if (py >= fy) {
            if (px >= x + w - 22) { res.kind = HIT_RESIZE; return res; }
            res.kind = HIT_DEADLINE_BTN;
            return res;
        }

        /* Body / DatePicker */
        if (n->picker.open) {
            PickerGeo g = picker_geo(x, y, w, h);
            for (int k = 0; k < 4; k++) {
                int bx = g.bx + k * (g.preset_w + 4);
                if (pt_in(px, py, bx, g.preset_y, g.preset_w, 20)) {
                    res.kind = (HitKind)(HIT_PICKER_PRESET_30M + k);
                    return res;
                }
            }
            if (pt_in(px, py, g.bx, g.mon_y, 24, 20)) { res.kind = HIT_PICKER_PREV_MON; return res; }
            if (pt_in(px, py, g.bx + g.bw - 24, g.mon_y, 24, 20)) { res.kind = HIT_PICKER_NEXT_MON; return res; }

            if (py >= g.grid_y && py < g.grid_y + 6 * (g.cell_h + 2) && px >= g.bx && px < g.bx + 7 * g.cell_w) {
                int col = (px - g.bx) / g.cell_w;
                int row = (py - g.grid_y) / (g.cell_h + 2);
                if (col >= 0 && col < 7 && row >= 0 && row < 6) {
                    res.kind = HIT_PICKER_DAY;
                    res.day_cell_idx = row * 7 + col;
                    return res;
                }
            }

            int tx = g.bx;
            if (pt_in(px, py, tx, g.time_y, 18, 20)) { res.kind = HIT_PICKER_HOUR_MINUS; return res; }
            if (pt_in(px, py, tx + 42, g.time_y, 18, 20)) { res.kind = HIT_PICKER_HOUR_PLUS; return res; }
            if (pt_in(px, py, tx + 70, g.time_y, 18, 20)) { res.kind = HIT_PICKER_MIN_MINUS; return res; }
            if (pt_in(px, py, tx + 112, g.time_y, 18, 20)) { res.kind = HIT_PICKER_MIN_PLUS; return res; }
            int set_x = g.bx + g.bw - 38;
            int can_x = set_x - 26;
            if (pt_in(px, py, can_x, g.time_y, 24, 20)) { res.kind = HIT_PICKER_CANCEL; return res; }
            if (pt_in(px, py, set_x, g.time_y, 38, 20)) { res.kind = HIT_PICKER_SET; return res; }
            return res;
        }

        res.kind = HIT_BODY;
        return res;
    }
    return res;
}
