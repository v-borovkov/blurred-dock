#include "dock.h"
#include <math.h>

struct _DockSpringBin {
    GtkWidget parent_instance;
    GtkWidget *child;
    double scale;
    double lift_x;
    double lift_y;
    double open_factor;
    gboolean is_vertical;
};

struct _DockSpringBinClass {
    GtkWidgetClass parent_class;
};

G_DEFINE_TYPE(DockSpringBin, dock_spring_bin, GTK_TYPE_WIDGET)

static void dock_spring_bin_measure(GtkWidget *widget, GtkOrientation orientation, int for_size,
                                    int *minimum, int *natural, int *min_base, int *nat_base)
{
    DockSpringBin *self = DOCK_SPRING_BIN(widget);
    if (self->child && gtk_widget_get_visible(self->child)) {
        gtk_widget_measure(self->child, orientation, for_size, minimum, natural, min_base, nat_base);
        GtkOrientation axis = self->is_vertical ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL;
        if (orientation == axis && self->open_factor < 0.999) {
            double f = CLAMP(self->open_factor, 0.0, 1.0);
            *minimum = (int)llround((double)(*minimum) * f);
            *natural = (int)llround((double)(*natural) * f);
        }
    } else {
        *minimum = *natural = 0;
        if (min_base) *min_base = -1;
        if (nat_base) *nat_base = -1;
    }
}

static void dock_spring_bin_size_allocate(GtkWidget *widget, int width, int height, int baseline)
{
    DockSpringBin *self = DOCK_SPRING_BIN(widget);
    if (self->child && gtk_widget_get_visible(self->child)) {
        gtk_widget_allocate(self->child, MAX(0, width), MAX(0, height), baseline, NULL);
    }
}

static void dock_spring_bin_snapshot(GtkWidget *widget, GtkSnapshot *snapshot)
{
    DockSpringBin *self = DOCK_SPRING_BIN(widget);
    if (!self->child || !gtk_widget_get_visible(self->child))
        return;

    int w = gtk_widget_get_width(widget);
    int h = gtk_widget_get_height(widget);

    if (fabs(self->scale - 1.0) < 0.0005 && fabs(self->lift_x) < 0.01 && fabs(self->lift_y) < 0.01) {
        gtk_widget_snapshot_child(widget, self->child, snapshot);
        return;
    }

    float cx = (float)w * 0.5f;
    float cy = (float)h * 0.5f;
    GskTransform *t = NULL;
    t = gsk_transform_translate(t, &GRAPHENE_POINT_INIT(cx + (float)self->lift_x, cy + (float)self->lift_y));
    t = gsk_transform_scale(t, (float)self->scale, (float)self->scale);
    t = gsk_transform_translate(t, &GRAPHENE_POINT_INIT(-cx, -cy));

    gtk_snapshot_save(snapshot);
    gtk_snapshot_transform(snapshot, t);
    gsk_transform_unref(t);
    gtk_widget_snapshot_child(widget, self->child, snapshot);
    gtk_snapshot_restore(snapshot);
}

static void dock_spring_bin_dispose(GObject *obj)
{
    DockSpringBin *self = DOCK_SPRING_BIN(obj);
    g_clear_pointer(&self->child, gtk_widget_unparent);
    G_OBJECT_CLASS(dock_spring_bin_parent_class)->dispose(obj);
}

static void dock_spring_bin_class_init(DockSpringBinClass *klass)
{
    GObjectClass *oc = G_OBJECT_CLASS(klass);
    GtkWidgetClass *wc = GTK_WIDGET_CLASS(klass);
    oc->dispose = dock_spring_bin_dispose;
    wc->measure = dock_spring_bin_measure;
    wc->size_allocate = dock_spring_bin_size_allocate;
    wc->snapshot = dock_spring_bin_snapshot;
}

static void dock_spring_bin_init(DockSpringBin *self)
{
    self->scale = 1.0;
    self->lift_x = 0.0;
    self->lift_y = 0.0;
    self->open_factor = 1.0;
    self->is_vertical = FALSE;
    gtk_widget_set_overflow(GTK_WIDGET(self), GTK_OVERFLOW_VISIBLE);
}

void dock_spring_bin_set_axis(GtkWidget *bin, gboolean is_vertical)
{
    if (DOCK_IS_SPRING_BIN(bin))
        DOCK_SPRING_BIN(bin)->is_vertical = is_vertical;
}

GtkWidget *dock_spring_bin_new(GtkWidget *child)
{
    DockSpringBin *self = g_object_new(DOCK_TYPE_SPRING_BIN, NULL);
    if (child) {
        self->child = child;
        gtk_widget_set_parent(child, GTK_WIDGET(self));
    }
    return GTK_WIDGET(self);
}

typedef struct { double pos, vel, target; } Spring1D;
typedef struct { Spring1D scale, lift, open; DockSpringBin *icon_bin; double cached_center; gboolean has_center; gboolean closing; } SlotSpringState;

static SlotSpringState *ensure_slot_spring(GtkWidget *w)
{
    SlotSpringState *ss = g_object_get_data(G_OBJECT(w), "spring-state");
    if (!ss) {
        ss = g_new0(SlotSpringState, 1);
        ss->scale.pos = ss->scale.target = 1.0;
        ss->open.pos = ss->open.target = 1.0;
        g_object_set_data_full(G_OBJECT(w), "spring-state", ss, g_free);
    }
    return ss;
}

static gboolean step_critically_damped(Spring1D *s, double omega, double dt)
{
    double x0 = s->pos - s->target, v0 = s->vel;
    if (fabs(x0) < 0.0004 && fabs(v0) < 0.0004) {
        s->pos = s->target;
        s->vel = 0.0;
        return FALSE;
    }
    double e = exp(-omega * dt);
    double c2 = v0 + omega * x0;
    s->pos = s->target + (x0 + c2 * dt) * e;
    s->vel = (v0 - omega * c2 * dt) * e;
    return TRUE;
}

static DockSpringBin *find_inner_spring_bin(GtkWidget *w)
{
    if (!w) return NULL;
    for (GtkWidget *c = gtk_widget_get_first_child(w); c != NULL; c = gtk_widget_get_next_sibling(c)) {
        if (DOCK_IS_SPRING_BIN(c)) return DOCK_SPRING_BIN(c);
        DockSpringBin *sub = find_inner_spring_bin(c);
        if (sub) return sub;
    }
    return NULL;
}

static gboolean dock_spring_tick_cb(GtkWidget *widget, GdkFrameClock *clock, gpointer user_data)
{
    (void)widget;
    DockState *state = (DockState *)user_data;
    if (!state || !state->items_box || !GTK_IS_BOX(state->items_box)) {
        if (state) { state->spring_tick_id = 0; state->spring_last_time_us = 0; }
        return G_SOURCE_REMOVE;
    }

    gint64 now_us = gdk_frame_clock_get_frame_time(clock);
    double dt = 1.0 / 144.0;
    if (state->spring_last_time_us > 0 && now_us > state->spring_last_time_us)
        dt = CLAMP((double)(now_us - state->spring_last_time_us) / 1000000.0, 0.001, 0.050);
    state->spring_last_time_us = now_us;

    gboolean is_vert = (state->edge == DOCK_EDGE_LEFT || state->edge == DOCK_EDGE_RIGHT);
    double dir = (state->edge == DOCK_EDGE_BOTTOM || state->edge == DOCK_EDGE_RIGHT) ? -1.0 : 1.0;
    double sigma = (double)(state->icon_size + 24) * 1.45;
    double two_sig2 = 2.0 * sigma * sigma;
    gboolean any_active = FALSE, any_layout = FALSE;

    for (GtkWidget *c = gtk_widget_get_first_child(state->items_box); c != NULL; ) {
        GtkWidget *next = gtk_widget_get_next_sibling(c);
        if (GTK_IS_SEPARATOR(c)) { c = next; continue; }

        SlotSpringState *ss = ensure_slot_spring(c);
        if (state->spring_hover_active && !ss->closing) {
            if (!ss->has_center) {
                graphene_rect_t b;
                if (gtk_widget_compute_bounds(c, state->items_box, &b)) {
                    ss->cached_center = is_vert ? (b.origin.y + b.size.height * 0.5) : (b.origin.x + b.size.width * 0.5);
                    ss->has_center = TRUE;
                }
            }
            if (ss->has_center) {
                double cur = is_vert ? state->spring_pointer_y : state->spring_pointer_x;
                double d = fabs(cur - ss->cached_center);
                if (d < sigma * 2.2) {
                    double f = exp(-(d * d) / two_sig2);
                    ss->scale.target = 1.0 + 0.34 * f;
                    ss->lift.target = 9.0 * f * dir;
                } else {
                    ss->scale.target = 1.0;
                    ss->lift.target = 0.0;
                }
            }
        } else {
            ss->scale.target = ss->closing ? 0.45 : 1.0;
            ss->lift.target = 0.0;
        }

        gboolean sm = step_critically_damped(&ss->scale, 42.0, dt);
        gboolean lm = step_critically_damped(&ss->lift, 42.0, dt);
        gboolean om = step_critically_damped(&ss->open, 32.0, dt);
        if (sm || lm || om) any_active = TRUE;

        if (!ss->icon_bin)
            ss->icon_bin = find_inner_spring_bin(c);
        DockSpringBin *icon_bin = ss->icon_bin;
        if (icon_bin && (fabs(icon_bin->scale - ss->scale.pos) >= 0.004 || fabs(icon_bin->lift_y - ss->lift.pos) >= 0.15 || fabs(icon_bin->lift_x - ss->lift.pos) >= 0.15)) {
            icon_bin->scale = ss->scale.pos;
            icon_bin->lift_x = is_vert ? ss->lift.pos : 0.0;
            icon_bin->lift_y = is_vert ? 0.0 : ss->lift.pos;
            gtk_widget_queue_draw(GTK_WIDGET(icon_bin));
        }

        if (!ss->closing && (om || ss->open.pos < 0.999)) {
            double t = CLAMP(ss->open.pos, 0.0, 1.0);
            gboolean has_next = (gtk_widget_get_next_sibling(c) != NULL);
            int gap = has_next ? -(int)llround(8.0 * (1.0 - t)) : 0;
            gtk_widget_set_opacity(c, t);
            if (DOCK_IS_SPRING_BIN(c)) {
                DOCK_SPRING_BIN(c)->open_factor = t;
                DOCK_SPRING_BIN(c)->is_vertical = is_vert;
                DOCK_SPRING_BIN(c)->scale = 0.45 + 0.55 * t;
                gtk_widget_queue_resize(c);
            }
            if (is_vert) gtk_widget_set_margin_bottom(c, gap);
            else gtk_widget_set_margin_end(c, gap);
            any_layout = TRUE;
        }
        if (ss->closing) {
            double t = CLAMP(ss->open.pos, 0.0, 1.0);
            if (!om && t <= 0.005) {
                gtk_box_remove(GTK_BOX(state->items_box), c);
                any_layout = TRUE;
            } else {
                gboolean has_next = (gtk_widget_get_next_sibling(c) != NULL);
                int gap = has_next ? -(int)llround(8.0 * (1.0 - t)) : 0;
                gtk_widget_set_opacity(c, t);
                if (DOCK_IS_SPRING_BIN(c)) {
                    DOCK_SPRING_BIN(c)->open_factor = t;
                    DOCK_SPRING_BIN(c)->is_vertical = is_vert;
                    DOCK_SPRING_BIN(c)->scale = 0.45 + 0.55 * t;
                    gtk_widget_queue_resize(c);
                }
                if (is_vert) gtk_widget_set_margin_bottom(c, gap);
                else gtk_widget_set_margin_end(c, gap);
                any_layout = TRUE;
            }
        }
        c = next;
    }

    if (any_layout && state->window && GTK_IS_WINDOW(state->window) && state->dock_pill_overlay) {
        int mw = 0, nw = 0, mh = 0, nh = 0;
        gtk_widget_measure(state->dock_pill_overlay, GTK_ORIENTATION_HORIZONTAL, -1, &mw, &nw, NULL, NULL);
        gtk_widget_measure(state->dock_pill_overlay, GTK_ORIENTATION_VERTICAL, -1, &mh, &nh, NULL, NULL);
        gtk_widget_set_size_request(state->window, MAX(1, nw), MAX(1, nh));
        gtk_window_set_default_size(GTK_WINDOW(state->window), MAX(1, nw), MAX(1, nh));
        gtk_widget_queue_resize(state->window);
    }
    if (any_layout && state->dock_bg_canvas)
        gtk_widget_queue_draw(state->dock_bg_canvas);

    if (!any_active) {
        state->spring_tick_id = 0;
        state->spring_last_time_us = 0;
        return G_SOURCE_REMOVE;
    }
    return G_SOURCE_CONTINUE;
}

void dock_spring_ensure_tick(DockState *state)
{
    if (!state || !state->items_box || !GTK_IS_WIDGET(state->items_box)) return;
    if (state->spring_tick_id == 0) {
        state->spring_last_time_us = 0;
        state->spring_tick_id = gtk_widget_add_tick_callback(state->items_box, dock_spring_tick_cb, state, NULL);
    }
}

void dock_spring_set_pointer(DockState *state, gboolean active, double x, double y)
{
    if (state && active && !state->spring_hover_active && state->items_box) {
        for (GtkWidget *w = gtk_widget_get_first_child(state->items_box); w; w = gtk_widget_get_next_sibling(w)) {
            SlotSpringState *ss = g_object_get_data(G_OBJECT(w), "spring-state");
            if (ss) ss->has_center = FALSE;
        }
    }
    if (!state) return;
    state->spring_hover_active = active;
    state->spring_pointer_x = x;
    state->spring_pointer_y = y;
    dock_spring_ensure_tick(state);
}

void dock_spring_begin_slot_open(DockState *state, GtkWidget *slot_widget)
{
    if (!state || !slot_widget) return;
    if (!state->items_box || !gtk_widget_get_frame_clock(state->items_box))
        return;
    SlotSpringState *ss = ensure_slot_spring(slot_widget);
    ss->closing = FALSE;
    ss->open.pos = 0.0;
    ss->open.vel = 0.0;
    ss->open.target = 1.0;
    gtk_widget_set_opacity(slot_widget, 0.0);
    if (DOCK_IS_SPRING_BIN(slot_widget)) {
        DOCK_SPRING_BIN(slot_widget)->is_vertical = (state->edge == DOCK_EDGE_LEFT || state->edge == DOCK_EDGE_RIGHT);
        DOCK_SPRING_BIN(slot_widget)->open_factor = 0.0;
        DOCK_SPRING_BIN(slot_widget)->scale = 0.45;
    }
    dock_spring_ensure_tick(state);
}

void dock_spring_begin_slot_close(DockState *state, GtkWidget *slot_widget)
{
    if (!state || !slot_widget) return;
    g_object_set_data(G_OBJECT(slot_widget), "dock-closing", GINT_TO_POINTER(1));
    if (!state->items_box || !gtk_widget_get_frame_clock(state->items_box)) {
        if (state->items_box && GTK_IS_BOX(state->items_box))
            gtk_box_remove(GTK_BOX(state->items_box), slot_widget);
        return;
    }
    SlotSpringState *ss = ensure_slot_spring(slot_widget);
    if (!ss->closing) {
        ss->closing = TRUE;
        ss->open.pos = 1.0;
        ss->open.vel = 0.0;
        ss->open.target = 0.0;
        gtk_widget_set_overflow(slot_widget, GTK_OVERFLOW_HIDDEN);
        if (DOCK_IS_SPRING_BIN(slot_widget)) {
            DOCK_SPRING_BIN(slot_widget)->is_vertical = (state->edge == DOCK_EDGE_LEFT || state->edge == DOCK_EDGE_RIGHT);
            DOCK_SPRING_BIN(slot_widget)->open_factor = 1.0;
        }
    }
    dock_spring_ensure_tick(state);
}

void dock_spring_cancel_slot_close(GtkWidget *slot_widget)
{
    if (!slot_widget) return;
    g_object_set_data(G_OBJECT(slot_widget), "dock-closing", NULL);
    SlotSpringState *ss = g_object_get_data(G_OBJECT(slot_widget), "spring-state");
    if (ss && ss->closing) {
        ss->closing = FALSE;
        ss->open.pos = ss->open.target = 1.0;
        ss->open.vel = 0.0;
        gtk_widget_set_margin_end(slot_widget, 0);
        gtk_widget_set_margin_bottom(slot_widget, 0);
        gtk_widget_set_opacity(slot_widget, 1.0);
        if (DOCK_IS_SPRING_BIN(slot_widget)) {
            DOCK_SPRING_BIN(slot_widget)->open_factor = 1.0;
            DOCK_SPRING_BIN(slot_widget)->scale = 1.0;
            gtk_widget_queue_resize(slot_widget);
        }
    }
}
