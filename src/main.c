#include "notes.h"
#include "render.h"
#include "wlr-layer-shell-unstable-v1-client-protocol.h"

#include <cairo/cairo.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

typedef struct {
    struct wl_surface *surface;
    struct zwlr_layer_surface_v1 *layer_surface;
    bool pinned_layer;
    bool mapped;
    bool configured;
    int width, height;
    bool dirty;
} LayerView;

typedef struct ShmFrame ShmFrame;
struct ShmFrame {
    void *data;
    size_t size;
    struct wl_buffer *buffer;
    ShmFrame *prev;
    ShmFrame *next;
    ShmFrame **head;
};

typedef struct {
    struct wl_display *display;
    struct wl_registry *registry;
    struct wl_compositor *compositor;
    struct wl_shm *shm;
    struct wl_seat *seat;
    struct wl_pointer *pointer;
    struct wl_keyboard *keyboard;
    struct zwlr_layer_shell_v1 *layer_shell;

    struct xkb_context *xkb_ctx;
    struct xkb_keymap *xkb_keymap;
    struct xkb_state *xkb_state;

    LayerView desktop;
    LayerView overlay;
    ShmFrame *frames;
    NoteStore store;

    /* Pointer interaction state */
    LayerView *hover_view;
    int ptr_x, ptr_y;
    int drag_mode; /* 0=none, 1=move, 2=resize */
    int drag_note_idx;
    int drag_start_px, drag_start_py;
    int drag_orig_x, drag_orig_y, drag_orig_w, drag_orig_h;

    int ipc_fd;
    char sock_path[108];
    bool running;
    bool save_pending;
    int64_t save_deadline_ms;
    int64_t last_tick_ms;
} App;

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

static void get_socket_path(char *buf, size_t sz) {
    const char *rt = getenv("XDG_RUNTIME_DIR");
    if (!rt || !rt[0]) rt = "/tmp";
    snprintf(buf, sz, "%s/stickyd.sock", rt);
}

/* ---------- Ephemeral SHM buffer (munmap'd immediately on wl_buffer.release) ---------- */

static void shm_frame_destroy(ShmFrame *f) {
    if (f->prev) f->prev->next = f->next;
    else if (f->head && *f->head == f) *f->head = f->next;
    if (f->next) f->next->prev = f->prev;
    if (f->buffer) wl_buffer_destroy(f->buffer);
    if (f->data) munmap(f->data, f->size);
    free(f);
}

static void shm_buffer_release(void *user, struct wl_buffer *buf) {
    (void)buf;
    shm_frame_destroy((ShmFrame *)user);
}

static const struct wl_buffer_listener shm_buffer_listener = {
    .release = shm_buffer_release
};

static int create_shm_fd(size_t size) {
    int fd = memfd_create("stickyd-shm", MFD_CLOEXEC);
    if (fd < 0) return -1;
    if (ftruncate(fd, (off_t)size) < 0) { close(fd); return -1; }
    return fd;
}

/* ---------- Layer surface lifecycle ---------- */

static void update_input_region(App *app, LayerView *v) {
    if (!v->surface) return;
    struct wl_region *reg = wl_compositor_create_region(app->compositor);
    if (app->store.visible) {
        for (int i = 0; i < app->store.count; i++) {
            const Note *n = &app->store.items[i];
            if (n->pinned != v->pinned_layer) continue;
            wl_region_add(reg, n->x, n->y, note_effective_w(n), note_effective_h(n));
        }
    }
    wl_surface_set_input_region(v->surface, reg);
    wl_region_destroy(reg);
}

static void draw_view(App *app, LayerView *v) {
    if (!v->mapped || !v->configured || v->width <= 0 || v->height <= 0) return;

    int stride = v->width * 4;
    size_t size = (size_t)stride * (size_t)v->height;
    int fd = create_shm_fd(size);
    if (fd < 0) return;

    void *data = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (data == MAP_FAILED) { close(fd); return; }

    struct wl_shm_pool *pool = wl_shm_create_pool(app->shm, fd, (int)size);
    struct wl_buffer *buf = wl_shm_pool_create_buffer(pool, 0, v->width, v->height, stride, WL_SHM_FORMAT_ARGB8888);
    wl_shm_pool_destroy(pool);
    close(fd);

    ShmFrame *frame = calloc(1, sizeof(*frame));
    if (!frame) {
        wl_buffer_destroy(buf);
        munmap(data, size);
        return;
    }
    frame->data = data;
    frame->size = size;
    frame->buffer = buf;
    frame->head = &app->frames;
    frame->next = app->frames;
    if (app->frames) app->frames->prev = frame;
    app->frames = frame;
    wl_buffer_add_listener(buf, &shm_buffer_listener, frame);

    cairo_surface_t *cs = cairo_image_surface_create_for_data(data, CAIRO_FORMAT_ARGB32, v->width, v->height, stride);
    cairo_t *cr = cairo_create(cs);
    render_layer(cr, &app->store, v->pinned_layer, now_ms());
    cairo_destroy(cr);
    cairo_surface_destroy(cs);

    update_input_region(app, v);
    wl_surface_attach(v->surface, buf, 0, 0);
    wl_surface_damage_buffer(v->surface, 0, 0, v->width, v->height);
    wl_surface_commit(v->surface);
    v->dirty = false;
}

static void layer_configure(void *data, struct zwlr_layer_surface_v1 *ls, uint32_t serial, uint32_t w, uint32_t h) {
    App *app = data;
    LayerView *v = (ls == app->overlay.layer_surface) ? &app->overlay : &app->desktop;
    zwlr_layer_surface_v1_ack_configure(ls, serial);
    v->width = (int)w;
    v->height = (int)h;
    v->configured = true;
    v->dirty = true;
    draw_view(app, v);
}

static void layer_closed(void *data, struct zwlr_layer_surface_v1 *ls) {
    App *app = data;
    LayerView *v = (ls == app->overlay.layer_surface) ? &app->overlay : &app->desktop;
    v->mapped = false;
    v->configured = false;
}

static const struct zwlr_layer_surface_v1_listener layer_listener = {
    .configure = layer_configure,
    .closed = layer_closed
};

static void unmap_view(App *app, LayerView *v) {
    if (!v->mapped) return;
    if (app->hover_view == v) app->hover_view = NULL;
    if (v->layer_surface) { zwlr_layer_surface_v1_destroy(v->layer_surface); v->layer_surface = NULL; }
    if (v->surface) { wl_surface_destroy(v->surface); v->surface = NULL; }
    v->mapped = false;
    v->configured = false;
    v->dirty = false;
}

static void map_view(App *app, LayerView *v) {
    if (v->mapped || !app->compositor || !app->layer_shell) return;
    v->surface = wl_compositor_create_surface(app->compositor);
    uint32_t layer = v->pinned_layer ? ZWLR_LAYER_SHELL_V1_LAYER_OVERLAY : ZWLR_LAYER_SHELL_V1_LAYER_BOTTOM;
    const char *ns = v->pinned_layer ? "stickyd-overlay" : "stickyd-desktop";
    v->layer_surface = zwlr_layer_shell_v1_get_layer_surface(app->layer_shell, v->surface, NULL, layer, ns);
    zwlr_layer_surface_v1_set_anchor(v->layer_surface,
        ZWLR_LAYER_SURFACE_V1_ANCHOR_TOP | ZWLR_LAYER_SURFACE_V1_ANCHOR_BOTTOM |
        ZWLR_LAYER_SURFACE_V1_ANCHOR_LEFT | ZWLR_LAYER_SURFACE_V1_ANCHOR_RIGHT);
    zwlr_layer_surface_v1_set_exclusive_zone(v->layer_surface, -1);
    zwlr_layer_surface_v1_set_keyboard_interactivity(v->layer_surface, ZWLR_LAYER_SURFACE_V1_KEYBOARD_INTERACTIVITY_ON_DEMAND);
    zwlr_layer_surface_v1_add_listener(v->layer_surface, &layer_listener, app);
    wl_surface_commit(v->surface);
    v->mapped = true;
    v->configured = false;
}

static void sync_views(App *app, bool redraw_all) {
    bool want_desktop = app->store.visible && store_count_layer(&app->store, false) > 0;
    bool want_overlay = app->store.visible && store_count_layer(&app->store, true) > 0;

    if (want_desktop) {
        if (!app->desktop.mapped) map_view(app, &app->desktop);
        else if (redraw_all) app->desktop.dirty = true;
    } else {
        unmap_view(app, &app->desktop);
    }

    if (want_overlay) {
        if (!app->overlay.mapped) map_view(app, &app->overlay);
        else if (redraw_all) app->overlay.dirty = true;
    } else {
        unmap_view(app, &app->overlay);
    }

    if (app->desktop.dirty) draw_view(app, &app->desktop);
    if (app->overlay.dirty) draw_view(app, &app->overlay);
}

static void schedule_save(App *app) {
    app->save_pending = true;
    app->save_deadline_ms = now_ms() + 400;
}

/* ---------- Pointer & Keyboard input ---------- */

static void pointer_enter(void *data, struct wl_pointer *p, uint32_t serial, struct wl_surface *surf,
                          wl_fixed_t sx, wl_fixed_t sy) {
    (void)p; (void)serial;
    App *app = data;
    app->ptr_x = wl_fixed_to_int(sx);
    app->ptr_y = wl_fixed_to_int(sy);
    if (surf == app->desktop.surface) app->hover_view = &app->desktop;
    else if (surf == app->overlay.surface) app->hover_view = &app->overlay;
    else app->hover_view = NULL;
}

static void pointer_leave(void *data, struct wl_pointer *p, uint32_t serial, struct wl_surface *surf) {
    (void)p; (void)serial; (void)surf;
    App *app = data;
    if (app->drag_mode == 0) app->hover_view = NULL;
}

static void pointer_motion(void *data, struct wl_pointer *p, uint32_t time_ms, wl_fixed_t sx, wl_fixed_t sy) {
    (void)p; (void)time_ms;
    App *app = data;
    app->ptr_x = wl_fixed_to_int(sx);
    app->ptr_y = wl_fixed_to_int(sy);

    if (app->drag_mode != 0 && app->drag_note_idx >= 0 && app->drag_note_idx < app->store.count && app->hover_view) {
        Note *n = &app->store.items[app->drag_note_idx];
        int dx = app->ptr_x - app->drag_start_px;
        int dy = app->ptr_y - app->drag_start_py;
        if (app->drag_mode == 1) {
            int max_x = app->hover_view->width - note_effective_w(n);
            int max_y = app->hover_view->height - note_effective_h(n);
            if (max_x < 0) max_x = 0;
            if (max_y < 28) max_y = 28;
            int nx = app->drag_orig_x + dx;
            int ny = app->drag_orig_y + dy;
            if (nx < 0) nx = 0;
            if (nx > max_x) nx = max_x;
            if (ny < 28) ny = 28;
            if (ny > max_y) ny = max_y;
            n->x = nx;
            n->y = ny;
        } else if (app->drag_mode == 2) {
            int nw = app->drag_orig_w + dx;
            int nh = app->drag_orig_h + dy;
            if (nw < 210) nw = 210;
            if (nw > 600) nw = 600;
            if (nh < 150) nh = 150;
            if (nh > 540) nh = 540;
            n->w = nw;
            n->h = nh;
        }
        app->hover_view->dirty = true;
        draw_view(app, app->hover_view);
    }
}

static void pointer_button(void *data, struct wl_pointer *p, uint32_t serial, uint32_t time_ms,
                           uint32_t button, uint32_t state) {
    (void)p; (void)serial; (void)time_ms;
    App *app = data;
    if (button != BTN_LEFT) return;

    if (state == WL_POINTER_BUTTON_STATE_RELEASED) {
        if (app->drag_mode != 0) {
            app->drag_mode = 0;
            app->drag_note_idx = -1;
            schedule_save(app);
        }
        return;
    }

    if (!app->hover_view) return;
    int64_t now = now_ms();
    HitResult hit = hit_test_layer(&app->store, app->hover_view->pinned_layer, app->ptr_x, app->ptr_y, now);
    if (hit.kind == HIT_NONE || hit.note_idx < 0) {
        if (app->store.focused_idx != -1) {
            app->store.focused_idx = -1;
            sync_views(app, true);
        }
        return;
    }

    /* Bring clicked note to front for clean overlapping */
    store_bring_to_front(&app->store, hit.note_idx);
    int idx = app->store.count - 1;
    Note *n = &app->store.items[idx];

    switch (hit.kind) {
        case HIT_HEADER_DRAG:
            app->drag_mode = 1;
            app->drag_note_idx = idx;
            app->drag_start_px = app->ptr_x;
            app->drag_start_py = app->ptr_y;
            app->drag_orig_x = n->x;
            app->drag_orig_y = n->y;
            app->store.focused_idx = -1;
            break;
        case HIT_RESIZE:
            app->drag_mode = 2;
            app->drag_note_idx = idx;
            app->drag_start_px = app->ptr_x;
            app->drag_start_py = app->ptr_y;
            app->drag_orig_w = n->w;
            app->drag_orig_h = n->h;
            break;
        case HIT_SWATCH:
            n->paper = (PaperKind)((n->paper + 1) % PAPER_COUNT);
            schedule_save(app);
            break;
        case HIT_SNOOZE:
            note_snooze(n, 15);
            store_tick_deadlines(&app->store);
            schedule_save(app);
            break;
        case HIT_PIN:
            n->pinned = !n->pinned;
            schedule_save(app);
            break;
        case HIT_ADD:
            app->store.focused_idx = store_add_note(&app->store, "");
            schedule_save(app);
            break;
        case HIT_DELETE:
            store_delete_note(&app->store, idx);
            schedule_save(app);
            break;
        case HIT_BODY:
            app->store.focused_idx = idx;
            break;
        case HIT_DEADLINE_BTN:
            if (n->picker.open) n->picker.open = false;
            else picker_open(n, now);
            app->store.focused_idx = -1;
            break;
        case HIT_PICKER_PRESET_30M:
            n->deadline_at_ms = now + 30 * 60000;
            n->last_ping_stage = 0; n->last_overdue_ping_ms = 0;
            n->picker.open = false;
            store_tick_deadlines(&app->store);
            schedule_save(app);
            break;
        case HIT_PICKER_PRESET_2H:
            n->deadline_at_ms = now + 120 * 60000;
            n->last_ping_stage = 0; n->last_overdue_ping_ms = 0;
            n->picker.open = false;
            store_tick_deadlines(&app->store);
            schedule_save(app);
            break;
        case HIT_PICKER_PRESET_TMRW: {
            time_t sec = (time_t)(now / 1000);
            struct tm lt; localtime_r(&sec, &lt);
            lt.tm_mday += 1; lt.tm_hour = 9; lt.tm_min = 0; lt.tm_sec = 0; lt.tm_isdst = -1;
            n->deadline_at_ms = (int64_t)mktime(&lt) * 1000;
            n->last_ping_stage = 0; n->last_overdue_ping_ms = 0;
            n->picker.open = false;
            store_tick_deadlines(&app->store);
            schedule_save(app);
            break;
        }
        case HIT_PICKER_PRESET_CLEAR:
            n->deadline_at_ms = 0;
            n->last_ping_stage = 0; n->last_overdue_ping_ms = 0;
            n->picker.open = false;
            schedule_save(app);
            break;
        case HIT_PICKER_PREV_MON:
            picker_shift_month(&n->picker, -1);
            break;
        case HIT_PICKER_NEXT_MON:
            picker_shift_month(&n->picker, 1);
            break;
        case HIT_PICKER_DAY: {
            CalCell cells[42];
            build_calendar_cells(n->picker.view_year, n->picker.view_month, now, cells);
            if (hit.day_cell_idx >= 0 && hit.day_cell_idx < 42) {
                CalCell c = cells[hit.day_cell_idx];
                n->picker.sel_year = c.year;
                n->picker.sel_month = c.month;
                n->picker.sel_day = c.day;
                n->picker.view_year = c.year;
                n->picker.view_month = c.month;
            }
            break;
        }
        case HIT_PICKER_HOUR_MINUS:
            n->picker.sel_hour = (n->picker.sel_hour + 23) % 24;
            break;
        case HIT_PICKER_HOUR_PLUS:
            n->picker.sel_hour = (n->picker.sel_hour + 1) % 24;
            break;
        case HIT_PICKER_MIN_MINUS:
            n->picker.sel_minute = (n->picker.sel_minute + 55) % 60;
            break;
        case HIT_PICKER_MIN_PLUS:
            n->picker.sel_minute = (n->picker.sel_minute + 5) % 60;
            break;
        case HIT_PICKER_CANCEL:
            n->picker.open = false;
            break;
        case HIT_PICKER_SET:
            n->deadline_at_ms = picker_commit_ms(&n->picker);
            n->last_ping_stage = 0; n->last_overdue_ping_ms = 0;
            n->picker.open = false;
            store_tick_deadlines(&app->store);
            schedule_save(app);
            break;
        default:
            break;
    }

    sync_views(app, true);
}

static void pointer_axis(void *data, struct wl_pointer *p, uint32_t t, uint32_t a, wl_fixed_t v) {
    (void)data; (void)p; (void)t; (void)a; (void)v;
}
static void pointer_frame(void *data, struct wl_pointer *p) { (void)data; (void)p; }
static void pointer_axis_source(void *data, struct wl_pointer *p, uint32_t s) { (void)data; (void)p; (void)s; }
static void pointer_axis_stop(void *data, struct wl_pointer *p, uint32_t t, uint32_t a) { (void)data; (void)p; (void)t; (void)a; }
static void pointer_axis_discrete(void *data, struct wl_pointer *p, uint32_t a, int32_t d) { (void)data; (void)p; (void)a; (void)d; }

static const struct wl_pointer_listener pointer_listener = {
    .enter = pointer_enter,
    .leave = pointer_leave,
    .motion = pointer_motion,
    .button = pointer_button,
    .axis = pointer_axis,
    .frame = pointer_frame,
    .axis_source = pointer_axis_source,
    .axis_stop = pointer_axis_stop,
    .axis_discrete = pointer_axis_discrete
};

static void kb_keymap(void *data, struct wl_keyboard *kb, uint32_t format, int32_t fd, uint32_t size) {
    (void)kb;
    App *app = data;
    if (format != WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1) { close(fd); return; }
    char *map = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    if (map == MAP_FAILED) { close(fd); return; }
    if (app->xkb_state) xkb_state_unref(app->xkb_state);
    if (app->xkb_keymap) xkb_keymap_unref(app->xkb_keymap);
    app->xkb_keymap = xkb_keymap_new_from_string(app->xkb_ctx, map, XKB_KEYMAP_FORMAT_TEXT_V1, XKB_KEYMAP_COMPILE_NO_FLAGS);
    munmap(map, size);
    close(fd);
    if (app->xkb_keymap) app->xkb_state = xkb_state_new(app->xkb_keymap);
}

static void kb_enter(void *data, struct wl_keyboard *kb, uint32_t s, struct wl_surface *surf, struct wl_array *keys) {
    (void)data; (void)kb; (void)s; (void)surf; (void)keys;
}

static void kb_leave(void *data, struct wl_keyboard *kb, uint32_t s, struct wl_surface *surf) {
    (void)kb; (void)s; (void)surf;
    App *app = data;
    if (app->store.focused_idx != -1) {
        app->store.focused_idx = -1;
        sync_views(app, true);
    }
}

static void paste_clipboard(Note *n) {
    FILE *p = popen("wl-paste --no-newline 2>/dev/null", "r");
    if (!p) return;
    char buf[1024];
    size_t rd;
    while ((rd = fread(buf, 1, sizeof(buf), p)) > 0) {
        note_append_utf8(n, buf, rd);
    }
    pclose(p);
}

static void kb_key(void *data, struct wl_keyboard *kb, uint32_t serial, uint32_t time_ms, uint32_t key, uint32_t state) {
    (void)kb; (void)serial; (void)time_ms;
    App *app = data;
    if (state != WL_KEYBOARD_KEY_STATE_PRESSED || !app->xkb_state) return;
    if (app->store.focused_idx < 0 || app->store.focused_idx >= app->store.count) return;

    Note *n = &app->store.items[app->store.focused_idx];
    xkb_keycode_t kc = key + 8;
    xkb_keysym_t sym = xkb_state_key_get_one_sym(app->xkb_state, kc);
    bool ctrl = xkb_state_mod_name_is_active(app->xkb_state, XKB_MOD_NAME_CTRL, XKB_STATE_MODS_EFFECTIVE) > 0;

    if (sym == XKB_KEY_Escape) {
        app->store.focused_idx = -1;
        sync_views(app, true);
        return;
    }
    if (sym == XKB_KEY_BackSpace) {
        note_backspace(n);
    } else if (sym == XKB_KEY_Return || sym == XKB_KEY_KP_Enter) {
        note_append_utf8(n, "\n", 1);
    } else if (ctrl && (sym == XKB_KEY_v || sym == XKB_KEY_V)) {
        paste_clipboard(n);
    } else if (!ctrl) {
        char utf8[32];
        int len = xkb_state_key_get_utf8(app->xkb_state, kc, utf8, sizeof(utf8));
        if (len > 0 && (unsigned char)utf8[0] >= 0x20) {
            note_append_utf8(n, utf8, (size_t)len);
        } else {
            return;
        }
    } else {
        return;
    }
    schedule_save(app);
    sync_views(app, true);
}

static void kb_modifiers(void *data, struct wl_keyboard *kb, uint32_t s, uint32_t dep, uint32_t lat, uint32_t lock, uint32_t grp) {
    (void)kb; (void)s;
    App *app = data;
    if (app->xkb_state) xkb_state_update_mask(app->xkb_state, dep, lat, lock, 0, 0, grp);
}
static void kb_repeat_info(void *data, struct wl_keyboard *kb, int32_t r, int32_t d) { (void)data; (void)kb; (void)r; (void)d; }

static const struct wl_keyboard_listener keyboard_listener = {
    .keymap = kb_keymap,
    .enter = kb_enter,
    .leave = kb_leave,
    .key = kb_key,
    .modifiers = kb_modifiers,
    .repeat_info = kb_repeat_info
};

static void seat_capabilities(void *data, struct wl_seat *seat, uint32_t caps) {
    App *app = data;
    if ((caps & WL_SEAT_CAPABILITY_POINTER) && !app->pointer) {
        app->pointer = wl_seat_get_pointer(seat);
        wl_pointer_add_listener(app->pointer, &pointer_listener, app);
    } else if (!(caps & WL_SEAT_CAPABILITY_POINTER) && app->pointer) {
        wl_pointer_release(app->pointer);
        app->pointer = NULL;
    }
    if ((caps & WL_SEAT_CAPABILITY_KEYBOARD) && !app->keyboard) {
        app->keyboard = wl_seat_get_keyboard(seat);
        wl_keyboard_add_listener(app->keyboard, &keyboard_listener, app);
    } else if (!(caps & WL_SEAT_CAPABILITY_KEYBOARD) && app->keyboard) {
        wl_keyboard_release(app->keyboard);
        app->keyboard = NULL;
    }
}
static void seat_name(void *data, struct wl_seat *seat, const char *name) { (void)data; (void)seat; (void)name; }

static const struct wl_seat_listener seat_listener = {
    .capabilities = seat_capabilities,
    .name = seat_name
};

static void registry_global(void *data, struct wl_registry *reg, uint32_t name, const char *iface, uint32_t ver) {
    App *app = data;
    if (strcmp(iface, wl_compositor_interface.name) == 0) {
        app->compositor = wl_registry_bind(reg, name, &wl_compositor_interface, ver < 4 ? ver : 4);
    } else if (strcmp(iface, wl_shm_interface.name) == 0) {
        app->shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
    } else if (strcmp(iface, wl_seat_interface.name) == 0) {
        app->seat = wl_registry_bind(reg, name, &wl_seat_interface, ver < 5 ? ver : 5);
        wl_seat_add_listener(app->seat, &seat_listener, app);
    } else if (strcmp(iface, zwlr_layer_shell_v1_interface.name) == 0) {
        app->layer_shell = wl_registry_bind(reg, name, &zwlr_layer_shell_v1_interface, ver < 4 ? ver : 4);
    }
}
static void registry_global_remove(void *data, struct wl_registry *reg, uint32_t name) { (void)data; (void)reg; (void)name; }

static const struct wl_registry_listener registry_listener = {
    .global = registry_global,
    .global_remove = registry_global_remove
};

/* ---------- Unix Socket IPC ---------- */

static int ipc_listen(const char *sock_path) {
    unlink(sock_path);
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0) return -1;
    struct sockaddr_un addr = {0};
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock_path);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(fd, 8) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static void handle_ipc_client(App *app, int cfd) {
    char cmd[256] = {0};
    ssize_t n = read(cfd, cmd, sizeof(cmd) - 1);
    if (n <= 0) { close(cfd); return; }
    while (n > 0 && (cmd[n - 1] == '\n' || cmd[n - 1] == '\r')) cmd[--n] = '\0';

    char reply[256] = "ok\n";
    if (strcmp(cmd, "toggle") == 0) {
        if (!app->store.visible) {
            if (app->store.count == 0) store_add_note(&app->store, "");
            app->store.visible = true;
        } else {
            app->store.visible = false;
            app->store.focused_idx = -1;
        }
        store_save(&app->store);
        sync_views(app, true);
        snprintf(reply, sizeof(reply), "%s\n", app->store.visible ? "shown" : "hidden");
    } else if (strcmp(cmd, "add") == 0) {
        app->store.focused_idx = store_add_note(&app->store, "");
        store_save(&app->store);
        sync_views(app, true);
    } else if (strcmp(cmd, "reload") == 0) {
        store_free(&app->store);
        app->store.focused_idx = -1;
        store_load(&app->store);
        store_tick_deadlines(&app->store);
        sync_views(app, true);
    } else if (strcmp(cmd, "status") == 0) {
        int pinned = store_count_layer(&app->store, true);
        int urgent = 0;
        int64_t now = now_ms();
        for (int i = 0; i < app->store.count; i++) {
            UrgencyLevel u = note_urgency(&app->store.items[i], now);
            if (u == URGENCY_WARNING || u == URGENCY_OVERDUE) urgent++;
        }
        snprintf(reply, sizeof(reply), "{\"visible\":%s,\"count\":%d,\"pinned\":%d,\"urgent\":%d}\n",
                 app->store.visible ? "true" : "false", app->store.count, pinned, urgent);
    } else if (strncmp(cmd, "pin ", 4) == 0) {
        int idx = 0, val = 0;
        if (sscanf(cmd + 4, "%d %d", &idx, &val) == 2 && idx >= 0 && idx < app->store.count) {
            app->store.items[idx].pinned = (val != 0);
            store_save(&app->store);
            sync_views(app, true);
        }
    } else if (strncmp(cmd, "deadline_min ", 13) == 0) {
        int idx = 0, mins = 0;
        if (sscanf(cmd + 13, "%d %d", &idx, &mins) == 2 && idx >= 0 && idx < app->store.count) {
            app->store.items[idx].deadline_at_ms = mins > 0 ? (now_ms() + (int64_t)mins * 60000) : 0;
            app->store.items[idx].last_ping_stage = 0;
            app->store.items[idx].last_overdue_ping_ms = 0;
            store_tick_deadlines(&app->store);
            store_save(&app->store);
            sync_views(app, true);
        }
    } else if (strcmp(cmd, "quit") == 0) {
        app->running = false;
    }

    (void)!write(cfd, reply, strlen(reply));
    close(cfd);
}

static int run_ipc_client(const char *cmd) {
    char sock_path[108];
    get_socket_path(sock_path, sizeof(sock_path));
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return 1;
    struct sockaddr_un addr = {0};
    addr.sun_family = AF_UNIX;
    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", sock_path);
    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        fprintf(stderr, "stickyd is not running (%s)\n", strerror(errno));
        close(fd);
        return 1;
    }
    (void)!write(fd, cmd, strlen(cmd));
    (void)!write(fd, "\n", 1);
    char buf[256];
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        fputs(buf, stdout);
    }
    close(fd);
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1) {
        if (strcmp(argv[1], "--toggle") == 0) return run_ipc_client("toggle");
        if (strcmp(argv[1], "--add") == 0) return run_ipc_client("add");
        if (strcmp(argv[1], "--status") == 0) return run_ipc_client("status");
        if (strcmp(argv[1], "--reload") == 0) return run_ipc_client("reload");
        if (strcmp(argv[1], "--quit") == 0) return run_ipc_client("quit");
        if (strcmp(argv[1], "--pin") == 0 && argc >= 4) {
            char buf[64]; snprintf(buf, sizeof(buf), "pin %s %s", argv[2], argv[3]);
            return run_ipc_client(buf);
        }
        if (strcmp(argv[1], "--deadline-min") == 0 && argc >= 4) {
            char buf[64]; snprintf(buf, sizeof(buf), "deadline_min %s %s", argv[2], argv[3]);
            return run_ipc_client(buf);
        }
        fprintf(stderr, "Usage: stickyd [--toggle|--add|--status|--reload|--quit]\n");
        return 1;
    }

    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGCHLD, SIG_IGN);

    App app = {0};
    app.desktop.pinned_layer = false;
    app.overlay.pinned_layer = true;
    app.drag_note_idx = -1;
    app.running = true;

    const char *home = getenv("HOME");
    char state_path[512];
    snprintf(state_path, sizeof(state_path), "%s/.local/state/omarchy/sticky-notes.json", home ? home : "/tmp");
    store_init(&app.store, state_path);
    store_load(&app.store);

    app.xkb_ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    app.display = wl_display_connect(NULL);
    if (!app.display) {
        fprintf(stderr, "stickyd: cannot connect to Wayland display\n");
        store_free(&app.store);
        return 1;
    }

    app.registry = wl_display_get_registry(app.display);
    wl_registry_add_listener(app.registry, &registry_listener, &app);
    wl_display_roundtrip(app.display);

    if (!app.compositor || !app.shm || !app.layer_shell) {
        fprintf(stderr, "stickyd: missing Wayland globals (compositor/shm/wlr-layer-shell)\n");
        return 1;
    }

    get_socket_path(app.sock_path, sizeof(app.sock_path));
    app.ipc_fd = ipc_listen(app.sock_path);

    if (store_tick_deadlines(&app.store)) store_save(&app.store);
    app.last_tick_ms = now_ms();
    sync_views(&app, true);

    int wl_fd = wl_display_get_fd(app.display);
    while (app.running && !g_stop) {
        while (wl_display_prepare_read(app.display) != 0) {
            wl_display_dispatch_pending(app.display);
        }
        if (wl_display_flush(app.display) < 0 && errno != EAGAIN) {
            wl_display_cancel_read(app.display);
            break;
        }

        int timeout_ms = 30000;
        int64_t now = now_ms();
        if (app.save_pending) {
            int64_t rem = app.save_deadline_ms - now;
            timeout_ms = rem > 0 ? (int)rem : 0;
        }

        struct pollfd fds[2] = {
            { .fd = wl_fd, .events = POLLIN },
            { .fd = app.ipc_fd, .events = POLLIN }
        };
        int pr = poll(fds, app.ipc_fd >= 0 ? 2 : 1, timeout_ms);
        if (pr < 0) {
            wl_display_cancel_read(app.display);
            if (errno == EINTR) continue;
            break;
        }
        if (fds[0].revents & POLLIN) {
            if (wl_display_read_events(app.display) < 0) break;
            wl_display_dispatch_pending(app.display);
        } else {
            wl_display_cancel_read(app.display);
        }

        if (app.ipc_fd >= 0 && (fds[1].revents & POLLIN)) {
            int cfd;
            while ((cfd = accept4(app.ipc_fd, NULL, NULL, SOCK_CLOEXEC)) >= 0) {
                handle_ipc_client(&app, cfd);
            }
        }

        now = now_ms();
        if (app.save_pending && now >= app.save_deadline_ms) {
            store_save(&app.store);
            app.save_pending = false;
        }
        if (now - app.last_tick_ms >= 30000) {
            app.last_tick_ms = now;
            if (store_tick_deadlines(&app.store)) {
                store_save(&app.store);
                sync_views(&app, true);
            } else if (app.store.visible) {
                /* Refresh countdown labels cleanly */
                sync_views(&app, true);
            }
        }
    }

    if (app.save_pending) store_save(&app.store);
    unmap_view(&app, &app.desktop);
    unmap_view(&app, &app.overlay);
    while (app.frames) shm_frame_destroy(app.frames);
    if (app.ipc_fd >= 0) { close(app.ipc_fd); unlink(app.sock_path); }
    if (app.pointer) wl_pointer_release(app.pointer);
    if (app.keyboard) wl_keyboard_release(app.keyboard);
    if (app.seat) wl_seat_release(app.seat);
    if (app.layer_shell) zwlr_layer_shell_v1_destroy(app.layer_shell);
    if (app.shm) wl_shm_destroy(app.shm);
    if (app.compositor) wl_compositor_destroy(app.compositor);
    if (app.registry) wl_registry_destroy(app.registry);
    if (app.xkb_state) xkb_state_unref(app.xkb_state);
    if (app.xkb_keymap) xkb_keymap_unref(app.xkb_keymap);
    if (app.xkb_ctx) xkb_context_unref(app.xkb_ctx);
    if (app.display) wl_display_disconnect(app.display);
    store_free(&app.store);
    return 0;
}
