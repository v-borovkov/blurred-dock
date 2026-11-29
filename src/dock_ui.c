#include "dock.h"
#include <gtk4-layer-shell.h>
#include <string.h>

typedef struct
{
    DockState *state;
    char *app_id;
    GtkWidget *slot_btn;
} DockSlotData;

static void free_dock_slot_data(gpointer data, GClosure *closure)
{
    (void)closure;
    DockSlotData *dsd = (DockSlotData *)data;
    g_free(dsd->app_id);
    g_free(dsd);
}

/* --- Smooth Auto-Hide Slide Animation --- */
static GtkLayerShellEdge to_layer_edge(DockEdge edge)
{
    switch (edge)
    {
    case DOCK_EDGE_LEFT:
        return GTK_LAYER_SHELL_EDGE_LEFT;
    case DOCK_EDGE_RIGHT:
        return GTK_LAYER_SHELL_EDGE_RIGHT;
    case DOCK_EDGE_TOP:
        return GTK_LAYER_SHELL_EDGE_TOP;
    case DOCK_EDGE_BOTTOM:
    default:
        return GTK_LAYER_SHELL_EDGE_BOTTOM;
    }
}

static gboolean animate_dock_margin_cb(gpointer user_data)
{
    DockState *state = (DockState *)user_data;
    int hidden_margin = -(state->icon_size + 24); /* Leaves 4px edge trigger lip visible */
    int target = (state->autohide && state->is_hidden && !state->pointer_inside && !state->popover_open && !state->launcher_visible)
                     ? hidden_margin
                     : 10;

    if (state->current_margin == target)
    {
        state->anim_timer_id = 0;
        return G_SOURCE_REMOVE;
    }

    int step = (target > state->current_margin) ? 10 : -10;
    if (ABS(target - state->current_margin) <= 10)
        state->current_margin = target;
    else
        state->current_margin += step;

    if ((GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default()) && gtk_layer_is_supported()) && gtk_layer_is_layer_window(GTK_WINDOW(state->window)))
        gtk_layer_set_margin(GTK_WINDOW(state->window), to_layer_edge(state->edge), state->current_margin);
    gtk_widget_queue_resize(state->window);
    return G_SOURCE_CONTINUE;
}

static void trigger_dock_slide(DockState *state)
{
    if (state->anim_timer_id == 0)
    {
        state->anim_timer_id = g_timeout_add(16, animate_dock_margin_cb, state);
    }
}

static gboolean delayed_autohide_cb(gpointer user_data)
{
    DockState *state = (DockState *)user_data;
    state->hide_timer_id = 0;
    if (state->autohide && !state->pointer_inside && !state->popover_open && !state->launcher_visible)
    {
        state->is_hidden = TRUE;
        trigger_dock_slide(state);
    }
    return G_SOURCE_REMOVE;
}

static void on_dock_pointer_enter(GtkEventControllerMotion *ctrl, double x, double y, gpointer user_data)
{
    (void)ctrl;
    (void)x;
    (void)y;
    DockState *state = (DockState *)user_data;
    state->pointer_inside = TRUE;
    if (state->hide_timer_id != 0)
    {
        g_source_remove(state->hide_timer_id);
        state->hide_timer_id = 0;
    }
    state->is_hidden = FALSE;
    trigger_dock_slide(state);
}

static void on_dock_pointer_leave(GtkEventControllerMotion *ctrl, gpointer user_data)
{
    (void)ctrl;
    DockState *state = (DockState *)user_data;
    state->pointer_inside = FALSE;
    if (state->autohide && state->hide_timer_id == 0)
    {
        state->hide_timer_id = g_timeout_add(450, delayed_autohide_cb, state);
    }
}

/* --- App Launch Bounce Tracking --- */
typedef struct
{
    DockState *state;
    char *app_id;
    guint initial_count;
    guint timeout_id;
} LaunchingAppEntry;

static void free_launching_entry(LaunchingAppEntry *entry)
{
    if (!entry)
        return;
    if (entry->timeout_id != 0)
        g_source_remove(entry->timeout_id);
    g_free(entry->app_id);
    g_free(entry);
}

static void refresh_bouncing_slot_classes(DockState *state)
{
    if (!state || !state->items_box || !GTK_IS_BOX(state->items_box))
        return;
    for (GtkWidget *c = gtk_widget_get_first_child(state->items_box);
         c != NULL;
         c = gtk_widget_get_next_sibling(c))
    {
        GtkWidget *btn = GTK_IS_REVEALER(c) ? gtk_revealer_get_child(GTK_REVEALER(c)) : c;
        if (!btn)
            continue;
        const char *slot_id = g_object_get_data(G_OBJECT(btn), "slot-app-id");
        if (!slot_id)
            continue;
        if (is_app_launching(state, slot_id))
            gtk_widget_add_css_class(btn, "dock-icon-bouncing");
        else
            gtk_widget_remove_css_class(btn, "dock-icon-bouncing");
    }
}

static gboolean launching_entry_timeout_cb(gpointer user_data)
{
    LaunchingAppEntry *entry = (LaunchingAppEntry *)user_data;
    DockState *state = entry->state;
    entry->timeout_id = 0;
    state->launching_apps = g_list_remove(state->launching_apps, entry);
    free_launching_entry(entry);
    refresh_bouncing_slot_classes(state);
    return G_SOURCE_REMOVE;
}

static void sync_launching_apps(DockState *state)
{
    if (!state || !state->launching_apps)
        return;
    gboolean changed = FALSE;
    GList *l = state->launching_apps;
    while (l != NULL)
    {
        GList *next = l->next;
        LaunchingAppEntry *entry = (LaunchingAppEntry *)l->data;
        GList *wins = get_toplevels_for_app(state, entry->app_id);
        guint count = g_list_length(wins);
        g_list_free(wins);

        if (count > entry->initial_count)
        {
            state->launching_apps = g_list_delete_link(state->launching_apps, l);
            free_launching_entry(entry);
            changed = TRUE;
        }
        l = next;
    }
    if (changed)
    {
        refresh_bouncing_slot_classes(state);
    }
}

gboolean is_app_launching(DockState *state, const char *app_id)
{
    if (!state || !app_id)
        return FALSE;
    for (GList *l = state->launching_apps; l != NULL; l = l->next)
    {
        LaunchingAppEntry *entry = (LaunchingAppEntry *)l->data;
        if (app_id_matches(entry->app_id, app_id))
            return TRUE;
    }
    return FALSE;
}

void start_app_launch_bounce(DockState *state, const char *app_id)
{
    if (!state || !app_id || *app_id == '\0')
        return;

    GList *wins = get_toplevels_for_app(state, app_id);
    guint current_count = g_list_length(wins);
    g_list_free(wins);

    for (GList *l = state->launching_apps; l != NULL; l = l->next)
    {
        LaunchingAppEntry *entry = (LaunchingAppEntry *)l->data;
        if (app_id_matches(entry->app_id, app_id))
        {
            entry->initial_count = current_count;
            if (entry->timeout_id != 0)
                g_source_remove(entry->timeout_id);
            entry->timeout_id = g_timeout_add(8000, launching_entry_timeout_cb, entry);
            refresh_bouncing_slot_classes(state);
            return;
        }
    }

    LaunchingAppEntry *entry = g_new0(LaunchingAppEntry, 1);
    entry->state = state;
    entry->app_id = g_strdup(app_id);
    entry->initial_count = current_count;
    entry->timeout_id = g_timeout_add(8000, launching_entry_timeout_cb, entry);
    state->launching_apps = g_list_append(state->launching_apps, entry);

    if (state->autohide && state->is_hidden)
    {
        state->is_hidden = FALSE;
        trigger_dock_slide(state);
        if (state->hide_timer_id != 0)
            g_source_remove(state->hide_timer_id);
        state->hide_timer_id = g_timeout_add(1600, delayed_autohide_cb, state);
    }

    refresh_bouncing_slot_classes(state);
}

static void hide_dock_button_tooltip(GtkWidget *btn);
static void close_active_window_preview(void);

/* --- Multi-Window Picker Popover (When 2+ Windows of Same App Are Open) --- */
typedef struct
{
    DockState *state;
    ToplevelWindow *tw;
    GtkWidget *popover;
} WindowPickData;

static void on_popover_closed(GtkPopover *popover, gpointer user_data)
{
    DockState *state = (DockState *)user_data;
    state->popover_open = FALSE;
    gtk_widget_unparent(GTK_WIDGET(popover));
    if (state->autohide && !state->pointer_inside)
    {
        state->is_hidden = TRUE;
        trigger_dock_slide(state);
    }
}

static GtkPositionType popover_pos_for_dock_edge(DockEdge edge)
{
    switch (edge)
    {
    case DOCK_EDGE_LEFT:
        return GTK_POS_RIGHT;
    case DOCK_EDGE_RIGHT:
        return GTK_POS_LEFT;
    case DOCK_EDGE_TOP:
        return GTK_POS_BOTTOM;
    case DOCK_EDGE_BOTTOM:
    default:
        return GTK_POS_TOP;
    }
}

/* --- Left-Click & Middle-Click Behavior on Dock Icons --- */
static void on_dock_slot_left_clicked(GtkButton *btn, gpointer user_data)
{
    hide_dock_button_tooltip(GTK_WIDGET(btn));
    DockSlotData *dsd = (DockSlotData *)user_data;
    GList *windows = get_toplevels_for_app(dsd->state, dsd->app_id);
    guint count = g_list_length(windows);

    if (count == 0)
    {
        if (!is_app_launching(dsd->state, dsd->app_id))
        {
            start_app_launch_bounce(dsd->state, dsd->app_id);
            launch_app_new_instance(dsd->app_id);
        }
    }
    else if (count == 1)
    {
        ToplevelWindow *tw = (ToplevelWindow *)windows->data;
        if (tw->activated && !tw->minimized)
        {
            minimize_toplevel_window(tw);
        }
        else
        {
            activate_toplevel_window(dsd->state, tw);
        }
    }
    else
    {
        /* Cycle focus across open windows or open frosted preview popover without white menu interference */
        ToplevelWindow *next_tw = NULL;
        for (GList *l = windows; l != NULL; l = l->next)
        {
            ToplevelWindow *tw = (ToplevelWindow *)l->data;
            if (tw->activated && l->next)
            {
                next_tw = (ToplevelWindow *)l->next->data;
                break;
            }
        }
        if (!next_tw)
            next_tw = (ToplevelWindow *)windows->data;
        close_active_window_preview();
        activate_toplevel_window(dsd->state, next_tw);
    }

    g_list_free(windows);
}

static void on_dock_slot_middle_pressed(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data)
{
    (void)gesture;
    (void)n_press;
    (void)x;
    (void)y;
    DockSlotData *dsd = (DockSlotData *)user_data;
    start_app_launch_bounce(dsd->state, dsd->app_id);
    launch_app_new_instance(dsd->app_id);
}

/* --- Right-Click Context Menu (New Window, Pin/Unpin, Dock Edge, Auto-Hide) --- */
static void create_dock_layer_window(GtkApplication *app, DockState *state);

static void on_ctx_new_win(GtkButton *btn, gpointer user_data)
{
    GtkWidget *pop = gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_POPOVER);
    if (pop)
        gtk_popover_popdown(GTK_POPOVER(pop));
    DockSlotData *dsd = (DockSlotData *)user_data;
    start_app_launch_bounce(dsd->state, dsd->app_id);
    launch_app_new_instance(dsd->app_id);
}

static void on_ctx_pin_toggle(GtkButton *btn, gpointer user_data)
{
    GtkWidget *pop = gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_POPOVER);
    if (pop)
        gtk_popover_popdown(GTK_POPOVER(pop));
    DockSlotData *dsd = (DockSlotData *)user_data;
    if (is_app_pinned(dsd->state, dsd->app_id))
        unpin_app_from_dock(dsd->state, dsd->app_id);
    else
        pin_app_to_dock(dsd->state, dsd->app_id);
}



static void on_ctx_toggle_autohide(GtkButton *btn, gpointer user_data)
{
    GtkWidget *pop = gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_POPOVER);
    if (pop)
        gtk_popover_popdown(GTK_POPOVER(pop));
    DockState *state = ((DockSlotData *)user_data)->state;
    state->autohide = !state->autohide;
    save_dock_settings(state);
    state->is_hidden = state->autohide;
    trigger_dock_slide(state);
}

static void on_ctx_close_windows(GtkButton *btn, gpointer user_data)
{
    GtkWidget *pop = gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_POPOVER);
    if (pop)
        gtk_popover_popdown(GTK_POPOVER(pop));
    DockSlotData *dsd = (DockSlotData *)user_data;
    if (!dsd || !dsd->state)
        return;
    GList *wins = get_toplevels_for_app(dsd->state, dsd->app_id);
    for (GList *l = wins; l != NULL; l = l->next)
    {
        close_toplevel_window((ToplevelWindow *)l->data);
    }
    g_list_free(wins);
    if (dsd->state->wl_display)
        wl_display_flush(dsd->state->wl_display);
}

static void on_dock_slot_rclick(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data)
{
    (void)gesture;
    (void)n_press;
    (void)x;
    (void)y;
    DockSlotData *dsd = (DockSlotData *)user_data;
    hide_dock_button_tooltip(dsd->slot_btn);
    DockState *state = dsd->state;
    state->popover_open = TRUE;
    GtkWidget *popover = gtk_popover_new();
    gtk_widget_set_parent(popover, dsd->slot_btn);
    gtk_popover_set_position(GTK_POPOVER(popover), popover_pos_for_dock_edge(state->edge));
    gtk_widget_add_css_class(popover, "dock-popover");
    g_signal_connect(popover, "closed", G_CALLBACK(on_popover_closed), state);
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(box, "dock-menu-box");
    GtkWidget *b_new = gtk_button_new_with_label("New Window");
    gtk_widget_add_css_class(b_new, "dock-menu-btn");
    g_signal_connect(b_new, "clicked", G_CALLBACK(on_ctx_new_win), dsd);
    gtk_box_append(GTK_BOX(box), b_new);
    const char *pin_lbl = is_app_pinned(state, dsd->app_id) ? "Unpin from Dock" : "Pin to Dock";
    GtkWidget *b_pin = gtk_button_new_with_label(pin_lbl);
    gtk_widget_add_css_class(b_pin, "dock-menu-btn");
    g_signal_connect(b_pin, "clicked", G_CALLBACK(on_ctx_pin_toggle), dsd);
    gtk_box_append(GTK_BOX(box), b_pin);

    gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
    GtkWidget *b_hide = gtk_button_new_with_label(
        state->autohide ? "Disable Auto-Hide" : "Enable Auto-Hide");
    gtk_widget_add_css_class(b_hide, "dock-menu-btn");
    g_signal_connect(b_hide, "clicked", G_CALLBACK(on_ctx_toggle_autohide), dsd);
    gtk_box_append(GTK_BOX(box), b_hide);

    GList *running_wins = get_toplevels_for_app(state, dsd->app_id);
    guint run_cnt = g_list_length(running_wins);
    g_list_free(running_wins);
    if (run_cnt > 0)
    {
        gtk_box_append(GTK_BOX(box), gtk_separator_new(GTK_ORIENTATION_HORIZONTAL));
        char *close_lbl = (run_cnt > 1)
                              ? g_strdup_printf("Close All Windows (%u)", run_cnt)
                              : g_strdup("Close Window");
        GtkWidget *b_close = gtk_button_new_with_label(close_lbl);
        g_free(close_lbl);
        gtk_widget_add_css_class(b_close, "dock-menu-btn");
        gtk_widget_add_css_class(b_close, "danger");
        g_signal_connect(b_close, "clicked", G_CALLBACK(on_ctx_close_windows), dsd);
        gtk_box_append(GTK_BOX(box), b_close);
    }

    gtk_popover_set_child(GTK_POPOVER(popover), box);
    gtk_popover_popup(GTK_POPOVER(popover));
}
/* --- Smooth Visual Drag-and-Drop Live Reordering --- */
static char *active_drag_app_id = NULL;

static gboolean clear_shift_anim_cb(gpointer user_data)
{
    GtkWidget *w = GTK_WIDGET(user_data);
    if (GTK_IS_WIDGET(w))
    {
        gtk_widget_remove_css_class(w, "dock-shift-from-prev");
        gtk_widget_remove_css_class(w, "dock-shift-from-next");
    }
    g_object_unref(w);
    return G_SOURCE_REMOVE;
}

static void animate_slot_shift(GtkWidget *w, gboolean from_prev)
{
    if (!w || !GTK_IS_WIDGET(w))
        return;
    gtk_widget_remove_css_class(w, "dock-shift-from-prev");
    gtk_widget_remove_css_class(w, "dock-shift-from-next");
    gtk_widget_add_css_class(w, from_prev ? "dock-shift-from-prev" : "dock-shift-from-next");
    g_timeout_add(20, clear_shift_anim_cb, g_object_ref(w));
}

static GtkWidget *find_slot_widget_for_app(DockState *state, const char *app_id)
{
    if (!state || !state->items_box || !app_id)
        return NULL;
    for (GtkWidget *c = gtk_widget_get_first_child(state->items_box);
         c != NULL;
         c = gtk_widget_get_next_sibling(c))
    {
        GtkWidget *btn = GTK_IS_REVEALER(c) ? gtk_revealer_get_child(GTK_REVEALER(c)) : c;
        if (!btn)
            continue;
        const char *slot_id = g_object_get_data(G_OBJECT(btn), "slot-app-id");
        if (slot_id && app_id_matches(slot_id, app_id))
            return c;
    }
    return NULL;
}

static GdkContentProvider *on_slot_drag_prepare(GtkDragSource *source, double x, double y, gpointer user_data)
{
    (void)source;
    (void)x;
    (void)y;
    DockSlotData *dsd = (DockSlotData *)user_data;
    if (!dsd || !dsd->app_id)
        return NULL;
    return gdk_content_provider_new_typed(G_TYPE_STRING, dsd->app_id);
}

static void on_slot_drag_begin(GtkDragSource *source, GdkDrag *drag, gpointer user_data)
{
    (void)drag;
    DockSlotData *dsd = (DockSlotData *)user_data;
    hide_dock_button_tooltip(dsd->slot_btn);

    g_free(active_drag_app_id);
    active_drag_app_id = g_strdup(dsd->app_id);

    gtk_widget_add_css_class(dsd->slot_btn, "dock-dragging-source");

    /* Render high-DPI ghost icon matching the app's icon */
    GtkIconTheme *theme = gtk_icon_theme_get_for_display(gdk_display_get_default());
    GDesktopAppInfo *dai = resolve_desktop_app_info(dsd->app_id);
    GIcon *gicon = dai ? g_app_info_get_icon(G_APP_INFO(dai)) : NULL;
    int scale = gtk_widget_get_scale_factor(dsd->slot_btn);
    int px = dsd->state->icon_size + 4;

    GtkIconPaintable *paintable = NULL;
    if (gicon)
    {
        paintable = gtk_icon_theme_lookup_by_gicon(theme, gicon, px, scale, GTK_TEXT_DIR_NONE, 0);
    }
    if (!paintable)
    {
        paintable = gtk_icon_theme_lookup_icon(theme, "application-x-executable", NULL, px, scale, GTK_TEXT_DIR_NONE, 0);
    }
    if (paintable)
    {
        gtk_drag_source_set_icon(source, GDK_PAINTABLE(paintable), px / 2, px / 2);
        g_object_unref(paintable);
    }
    if (dai)
        g_object_unref(dai);
}

static gboolean deferred_drag_end_rebuild_cb(gpointer user_data)
{
    DockState *state = (DockState *)user_data;
    if (state && state->items_box && GTK_IS_BOX(state->items_box))
    {
        rebuild_dock_items(state);
    }
    return G_SOURCE_REMOVE;
}

static void on_slot_drag_end(GtkDragSource *source, GdkDrag *drag, gboolean delete_data, gpointer user_data)
{
    (void)source;
    (void)drag;
    (void)delete_data;
    DockSlotData *dsd = (DockSlotData *)user_data;

    if (dsd->slot_btn && GTK_IS_WIDGET(dsd->slot_btn))
    {
        gtk_widget_remove_css_class(dsd->slot_btn, "dock-dragging-source");
    }
    g_clear_pointer(&active_drag_app_id, g_free);
    g_idle_add(deferred_drag_end_rebuild_cb, dsd->state);
}
static GdkDragAction on_slot_drop_motion(GtkDropTarget *target, double x, double y, gpointer user_data)
{
    (void)target;
    DockSlotData *dest = (DockSlotData *)user_data;

    if (!active_drag_app_id || !is_app_pinned(dest->state, dest->app_id))
        return 0;

    if (app_id_matches(active_drag_app_id, dest->app_id))
        return GDK_ACTION_MOVE;

    gboolean is_vertical = (dest->state->edge == DOCK_EDGE_LEFT || dest->state->edge == DOCK_EDGE_RIGHT);
    int w = gtk_widget_get_width(dest->slot_btn);
    int h = gtk_widget_get_height(dest->slot_btn);
    gboolean place_after = is_vertical ? (y > h * 0.5) : (x > w * 0.5);

    GtkWidget *src_btn = find_slot_widget_for_app(dest->state, active_drag_app_id);
    if (!src_btn)
        return GDK_ACTION_MOVE;

    gboolean was_pinned = is_app_pinned(dest->state, active_drag_app_id);

    /* Check if src_btn is already in the exact desired position */
    GtkWidget *prev_sib = gtk_widget_get_prev_sibling(dest->slot_btn);
    GtkWidget *next_sib = gtk_widget_get_next_sibling(dest->slot_btn);
    if (was_pinned && ((!place_after && prev_sib == src_btn) || (place_after && next_sib == src_btn)))
    {
        return GDK_ACTION_MOVE;
    }

    /* Auto-pin if dragged from unpinned zone, or reorder within pinned zone */
    if (!was_pinned)
    {
        pin_app_before_or_after(dest->state, active_drag_app_id, dest->app_id, place_after);
    }
    else
    {
        move_pinned_app_before_or_after(dest->state, active_drag_app_id, dest->app_id, place_after);
    }

    if (place_after)
    {
        gtk_box_reorder_child_after(GTK_BOX(dest->state->items_box), src_btn, dest->slot_btn);
        animate_slot_shift(dest->slot_btn, FALSE);
    }
    else
    {
        GtkWidget *before_dest = gtk_widget_get_prev_sibling(dest->slot_btn);
        gtk_box_reorder_child_after(GTK_BOX(dest->state->items_box), src_btn, before_dest);
        animate_slot_shift(dest->slot_btn, TRUE);
    }

    /* If that was the last unpinned running app, remove the trailing pinned/unpinned separator */
    if (!was_pinned)
    {
        GtkWidget *last = gtk_widget_get_last_child(dest->state->items_box);
        if (last && GTK_IS_SEPARATOR(last))
        {
            gtk_box_remove(GTK_BOX(dest->state->items_box), last);
        }
    }

    return GDK_ACTION_MOVE;
}

static gboolean on_slot_drop(GtkDropTarget *target, const GValue *value, double x, double y, gpointer user_data)
{
    (void)target;
    (void)value;
    (void)x;
    (void)y;
    DockSlotData *dest = (DockSlotData *)user_data;
    save_dock_settings(dest->state);
    return TRUE;
}
/* --- Unclipped Floating Dock Tooltip & Window Thumbnail Preview Popovers --- */
static GtkWidget *active_preview_popover = NULL;
static GtkWidget *active_preview_anchor = NULL;
static guint preview_show_timer_id = 0;
static guint preview_hide_timer_id = 0;
static gboolean pointer_inside_preview = FALSE;

typedef struct {
    DockState *state;
    GtkWidget *btn;
    char *app_id;
} HoverPreviewReq;

static void free_hover_preview_req(HoverPreviewReq *req)
{
    if (!req) return;
    g_free(req->app_id);
    g_free(req);
}

static void close_active_window_preview(void)
{
    if (preview_show_timer_id != 0)
    {
        g_source_remove(preview_show_timer_id);
        preview_show_timer_id = 0;
    }
    if (preview_hide_timer_id != 0)
    {
        g_source_remove(preview_hide_timer_id);
        preview_hide_timer_id = 0;
    }
    pointer_inside_preview = FALSE;
    if (active_preview_popover && GTK_IS_POPOVER(active_preview_popover))
    {
        GtkWidget *pop = active_preview_popover;
        active_preview_popover = NULL;
        active_preview_anchor = NULL;
        gtk_popover_popdown(GTK_POPOVER(pop));
        gtk_widget_unparent(pop);
    }
    active_preview_popover = NULL;
    active_preview_anchor = NULL;
}

static void hide_dock_button_tooltip(GtkWidget *btn)
{
    if (!btn || !GTK_IS_WIDGET(btn))
        return;
    GtkWidget *pop = g_object_get_data(G_OBJECT(btn), "hover-tooltip-pop");
    if (pop && GTK_IS_POPOVER(pop))
    {
        gtk_popover_popdown(GTK_POPOVER(pop));
        gtk_widget_unparent(pop);
    }
    g_object_set_data(G_OBJECT(btn), "hover-tooltip-pop", NULL);
    if (active_preview_anchor == btn)
        close_active_window_preview();
}

static gboolean delayed_hide_preview_cb(gpointer user_data)
{
    (void)user_data;
    preview_hide_timer_id = 0;
    if (!pointer_inside_preview)
        close_active_window_preview();
    return G_SOURCE_REMOVE;
}

static void schedule_hide_window_preview(void)
{
    if (preview_hide_timer_id != 0)
        g_source_remove(preview_hide_timer_id);
    preview_hide_timer_id = g_timeout_add(220, delayed_hide_preview_cb, NULL);
}

static void on_preview_popover_enter(GtkEventControllerMotion *c, double x, double y, gpointer u)
{
    (void)c; (void)x; (void)y; (void)u;
    pointer_inside_preview = TRUE;
    if (preview_hide_timer_id != 0)
    {
        g_source_remove(preview_hide_timer_id);
        preview_hide_timer_id = 0;
    }
}

static void on_preview_popover_leave(GtkEventControllerMotion *c, gpointer u)
{
    (void)c; (void)u;
    pointer_inside_preview = FALSE;
    schedule_hide_window_preview();
}

static void on_draw_window_thumb_bg(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer user_data)
{
    (void)area;
    gboolean is_active = GPOINTER_TO_INT(user_data) != 0;
    const BlurredSharedTheme *bt = blurred_theme_get();
    double r = 10.0;

    cairo_set_antialias(cr, CAIRO_ANTIALIAS_BEST);

    /* Rounded mini-window frame */
    cairo_new_sub_path(cr);
    cairo_arc(cr, width - r, r, r, -G_PI_2, 0);
    cairo_arc(cr, width - r, height - r, r, 0, G_PI_2);
    cairo_arc(cr, r, height - r, r, G_PI_2, G_PI);
    cairo_arc(cr, r, r, r, G_PI, 3 * G_PI_2);
    cairo_close_path(cr);

    cairo_pattern_t *bg = cairo_pattern_create_linear(0, 0, width, height);
    if (bt->is_light)
    {
        cairo_pattern_add_color_stop_rgba(bg, 0.0, 0.96, 0.98, 1.0, 0.95);
        cairo_pattern_add_color_stop_rgba(bg, 1.0, 0.86, 0.90, 0.96, 0.95);
    }
    else
    {
        cairo_pattern_add_color_stop_rgba(bg, 0.0, 0.16, 0.19, 0.26, 0.95);
        cairo_pattern_add_color_stop_rgba(bg, 1.0, 0.10, 0.12, 0.18, 0.95);
    }
    cairo_set_source(cr, bg);
    cairo_fill_preserve(cr);
    cairo_pattern_destroy(bg);

    /* Subtle accent wash if active */
    if (is_active)
    {
        cairo_set_source_rgba(cr, bt->accent_mid.red, bt->accent_mid.green, bt->accent_mid.blue, 0.14);
        cairo_fill_preserve(cr);
    }

    cairo_set_source_rgba(cr,
                          is_active ? bt->accent_mid.red : 1.0,
                          is_active ? bt->accent_mid.green : 1.0,
                          is_active ? bt->accent_mid.blue : 1.0,
                          is_active ? 0.65 : 0.14);
    cairo_set_line_width(cr, 1.0);
    cairo_stroke(cr);

    /* Mini titlebar & traffic-light dots */
    cairo_set_source_rgba(cr, 0.94, 0.65, 0.16, 0.85);
    cairo_arc(cr, 12.0, 11.0, 2.5, 0, 2 * G_PI);
    cairo_fill(cr);
    cairo_set_source_rgba(cr, 0.18, 0.80, 0.44, 0.85);
    cairo_arc(cr, 20.0, 11.0, 2.5, 0, 2 * G_PI);
    cairo_fill(cr);
    cairo_set_source_rgba(cr, 1.0, 0.37, 0.34, 0.85);
    cairo_arc(cr, 28.0, 11.0, 2.5, 0, 2 * G_PI);
    cairo_fill(cr);

    /* Decorative miniature content lines */
    double line_alpha = bt->is_light ? 0.12 : 0.10;
    cairo_set_source_rgba(cr, bt->is_light ? 0.1 : 1.0, bt->is_light ? 0.12 : 1.0, bt->is_light ? 0.18 : 1.0, line_alpha);
    cairo_rectangle(cr, 14.0, 24.0, width * 0.42, 4.0);
    cairo_rectangle(cr, 14.0, 34.0, width * 0.72, 4.0);
    cairo_rectangle(cr, 14.0, height - 16.0, width * 0.55, 4.0);
    cairo_fill(cr);
}

static void on_preview_card_clicked(GtkGestureClick *g, int n_press, double x, double y, gpointer user_data)
{
    (void)g; (void)n_press; (void)x; (void)y;
    WindowPickData *wpd = (WindowPickData *)user_data;
    if (!wpd) return;
    DockState *st = wpd->state;
    ToplevelWindow *tw = wpd->tw;
    close_active_window_preview();
    activate_toplevel_window(st, tw);
}

static void on_preview_card_close_clicked(GtkButton *btn, gpointer user_data)
{
    (void)btn;
    WindowPickData *wpd = (WindowPickData *)user_data;
    if (!wpd) return;
    DockState *st = wpd->state;
    ToplevelWindow *tw = wpd->tw;
    close_active_window_preview();
    close_toplevel_window(tw);
    if (st && st->wl_display)
        wl_display_flush(st->wl_display);
}

static GtkWidget *build_window_preview_popover(DockState *state, GtkWidget *anchor_btn, const char *app_id, GList *windows)
{
    GtkWidget *pop = gtk_popover_new();
    gtk_widget_set_parent(pop, anchor_btn);
    gtk_popover_set_autohide(GTK_POPOVER(pop), FALSE);
    gtk_popover_set_has_arrow(GTK_POPOVER(pop), FALSE);
    gtk_popover_set_position(GTK_POPOVER(pop), popover_pos_for_dock_edge(state->edge));
    gtk_widget_add_css_class(pop, "dock-preview-popover");

    GtkEventController *mc = gtk_event_controller_motion_new();
    g_signal_connect(mc, "enter", G_CALLBACK(on_preview_popover_enter), NULL);
    g_signal_connect(mc, "leave", G_CALLBACK(on_preview_popover_leave), NULL);
    gtk_widget_add_controller(pop, mc);

    GtkWidget *cards_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);

    GDesktopAppInfo *dai = resolve_desktop_app_info(app_id);
    GIcon *gicon = dai ? g_app_info_get_icon(G_APP_INFO(dai)) : NULL;

    int win_idx = 0;
    for (GList *l = windows; l != NULL; l = l->next, win_idx++)
    {
        ToplevelWindow *tw = (ToplevelWindow *)l->data;
        const char *title = (tw->title && *tw->title != '\0') ? tw->title : app_id;

        GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
        gtk_widget_add_css_class(card, "dock-preview-card");
        if (tw->activated)
            gtk_widget_add_css_class(card, "active-win");
        gtk_widget_set_size_request(card, 196, -1);
        gtk_widget_set_cursor_from_name(card, "pointer");

        /* Header row: live window title + close button */

GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
GtkWidget *tlbl = gtk_label_new(title);
gtk_widget_add_css_class(tlbl, "dock-preview-title");
gtk_widget_set_hexpand(tlbl, TRUE);
gtk_widget_set_halign(tlbl, GTK_ALIGN_START);
gtk_label_set_ellipsize(GTK_LABEL(tlbl), PANGO_ELLIPSIZE_END);
gtk_label_set_max_width_chars(GTK_LABEL(tlbl), 20);
GtkWidget *cls_btn = gtk_button_new_from_icon_name("window-close-symbolic");
gtk_widget_add_css_class(cls_btn, "dock-preview-close");
gtk_widget_set_size_request(cls_btn, 20, 20);
WindowPickData *wpd_close = g_new0(WindowPickData, 1);
wpd_close->state = state;
wpd_close->tw = tw;
g_signal_connect_data(cls_btn, "clicked", G_CALLBACK(on_preview_card_close_clicked),
wpd_close, (GClosureNotify)g_free, 0);
gtk_box_append(GTK_BOX(hdr), tlbl);
gtk_box_append(GTK_BOX(hdr), cls_btn);
/* Live Window Thumbnail (via Wayfire IPC + grim) with frosted mockup fallback */
GtkWidget *thumb_ov = gtk_overlay_new();
gtk_widget_set_size_request(thumb_ov, 192, 108);
gtk_widget_set_overflow(thumb_ov, GTK_OVERFLOW_HIDDEN);

GdkPixbuf *live_pb = tw->minimized ? NULL : capture_wayfire_window_thumbnail(app_id, title, win_idx, 192, 108);
if (live_pb)
{
    int pw = gdk_pixbuf_get_width(live_pb);
    int ph = gdk_pixbuf_get_height(live_pb);
    int stride = gdk_pixbuf_get_rowstride(live_pb);
    gboolean has_alpha = gdk_pixbuf_get_has_alpha(live_pb);
    GBytes *pbytes = gdk_pixbuf_read_pixel_bytes(live_pb);
    GdkTexture *tex = gdk_memory_texture_new(
        pw, ph,
        has_alpha ? GDK_MEMORY_R8G8B8A8 : GDK_MEMORY_R8G8B8,
        pbytes, (gsize)stride);
    g_bytes_unref(pbytes);
    GtkWidget *pic = gtk_picture_new_for_paintable(GDK_PAINTABLE(tex));
    gtk_picture_set_content_fit(GTK_PICTURE(pic), GTK_CONTENT_FIT_COVER);
    gtk_widget_set_size_request(pic, 192, 108);
    gtk_overlay_set_child(GTK_OVERLAY(thumb_ov), pic);
    g_object_unref(tex);
    g_object_unref(live_pb);

    GtkWidget *badge_ico = gicon ? gtk_image_new_from_gicon(gicon)
                                 : gtk_image_new_from_icon_name("application-x-executable");
    gtk_image_set_pixel_size(GTK_IMAGE(badge_ico), 20);
    gtk_widget_set_halign(badge_ico, GTK_ALIGN_END);
    gtk_widget_set_valign(badge_ico, GTK_ALIGN_END);
    gtk_widget_set_margin_end(badge_ico, 6);
    gtk_widget_set_margin_bottom(badge_ico, 6);
    gtk_overlay_add_overlay(GTK_OVERLAY(thumb_ov), badge_ico);
}
else
{
    GtkWidget *canvas = gtk_drawing_area_new();
    gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(canvas), 192);
    gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(canvas), 108);
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(canvas), on_draw_window_thumb_bg,
                                   GINT_TO_POINTER(tw->activated ? 1 : 0), NULL);
    gtk_overlay_set_child(GTK_OVERLAY(thumb_ov), canvas);

    GtkWidget *ico = gicon ? gtk_image_new_from_gicon(gicon)
                           : gtk_image_new_from_icon_name("application-x-executable");
    gtk_image_set_pixel_size(GTK_IMAGE(ico), 38);
    gtk_widget_set_halign(ico, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(ico, GTK_ALIGN_CENTER);
    gtk_overlay_add_overlay(GTK_OVERLAY(thumb_ov), ico);
}
if (tw->minimized)
{
GtkWidget *min_lbl = gtk_label_new("Minimized");
gtk_widget_add_css_class(min_lbl, "dock-tooltip-label");
gtk_widget_set_halign(min_lbl, GTK_ALIGN_END);
gtk_widget_set_valign(min_lbl, GTK_ALIGN_END);
gtk_widget_set_margin_end(min_lbl, 6);
gtk_widget_set_margin_bottom(min_lbl, 4);
gtk_overlay_add_overlay(GTK_OVERLAY(thumb_ov), min_lbl);
}
WindowPickData *wpd_click = g_new0(WindowPickData, 1);
wpd_click->state = state;
wpd_click->tw = tw;
GtkGesture *click = gtk_gesture_click_new();
gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), GDK_BUTTON_PRIMARY);
g_signal_connect_data(click, "pressed", G_CALLBACK(on_preview_card_clicked),
wpd_click, (GClosureNotify)g_free, 0);
gtk_widget_add_controller(thumb_ov, GTK_EVENT_CONTROLLER(click));
gtk_box_append(GTK_BOX(card), hdr);
gtk_box_append(GTK_BOX(card), thumb_ov);
gtk_box_append(GTK_BOX(cards_row), card);
}
if (dai)
g_object_unref(dai);
gtk_popover_set_child(GTK_POPOVER(pop), cards_row);
return pop;
}
static gboolean show_delayed_preview_cb(gpointer user_data)
{
HoverPreviewReq *req = (HoverPreviewReq *)user_data;
preview_show_timer_id = 0;
if (!req || !req->state || !req->btn || !GTK_IS_WIDGET(req->btn) ||
req->state->popover_open || req->state->launcher_visible || active_drag_app_id != NULL)
{
free_hover_preview_req(req);
return G_SOURCE_REMOVE;
}
GList *wins = get_toplevels_for_app(req->state, req->app_id);
if (!wins)
{
free_hover_preview_req(req);
return G_SOURCE_REMOVE;
}
hide_dock_button_tooltip(req->btn);
close_active_window_preview();
GtkWidget *pop = build_window_preview_popover(req->state, req->btn, req->app_id, wins);
active_preview_popover = pop;
active_preview_anchor = req->btn;
gtk_popover_popup(GTK_POPOVER(pop));
g_list_free(wins);
free_hover_preview_req(req);
return G_SOURCE_REMOVE;
}
static void on_dock_btn_tooltip_enter(GtkEventControllerMotion *ctrl, double x, double y, gpointer user_data)
{
(void)x;
(void)y;
DockState *state = (DockState *)user_data;
GtkWidget *btn = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(ctrl));
if (!btn || !state || state->popover_open || state->launcher_visible || active_drag_app_id != NULL)
return;
const char *slot_app_id = g_object_get_data(G_OBJECT(btn), "slot-app-id");
if (slot_app_id)
{
GList *wins = get_toplevels_for_app(state, slot_app_id);
guint wcount = g_list_length(wins);
g_list_free(wins);
if (wcount > 0)
{
if (preview_hide_timer_id != 0)
{
g_source_remove(preview_hide_timer_id);
preview_hide_timer_id = 0;
}
if (active_preview_anchor == btn && active_preview_popover)
return;
if (preview_show_timer_id != 0)
{
g_source_remove(preview_show_timer_id);
preview_show_timer_id = 0;
}
HoverPreviewReq *req = g_new0(HoverPreviewReq, 1);
req->state = state;
req->btn = btn;
req->app_id = g_strdup(slot_app_id);
preview_show_timer_id = g_timeout_add(240, show_delayed_preview_cb, req);
return;
}
}
close_active_window_preview();
const char *text = g_object_get_data(G_OBJECT(btn), "hover-tooltip-text");
if (!text || *text == '\0')
return;
hide_dock_button_tooltip(btn);
GtkWidget *pop = gtk_popover_new();
gtk_widget_set_parent(pop, btn);
gtk_popover_set_autohide(GTK_POPOVER(pop), FALSE);
gtk_popover_set_has_arrow(GTK_POPOVER(pop), FALSE);
gtk_popover_set_position(GTK_POPOVER(pop), popover_pos_for_dock_edge(state->edge));
gtk_widget_set_can_target(pop, FALSE);
gtk_widget_add_css_class(pop, "dock-tooltip-popover");
GtkWidget *lbl = gtk_label_new(text);
gtk_widget_add_css_class(lbl, "dock-tooltip-label");
gtk_popover_set_child(GTK_POPOVER(pop), lbl);
g_object_set_data(G_OBJECT(btn), "hover-tooltip-pop", pop);
gtk_popover_popup(GTK_POPOVER(pop));
}
static void on_dock_btn_tooltip_leave(GtkEventControllerMotion *ctrl, gpointer user_data)
{
(void)user_data;
GtkWidget *btn = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(ctrl));
if (preview_show_timer_id != 0)
{
g_source_remove(preview_show_timer_id);
preview_show_timer_id = 0;
}
GtkWidget *pop = btn ? g_object_get_data(G_OBJECT(btn), "hover-tooltip-pop") : NULL;
if (pop && GTK_IS_POPOVER(pop))
{
gtk_popover_popdown(GTK_POPOVER(pop));
gtk_widget_unparent(pop);
g_object_set_data(G_OBJECT(btn), "hover-tooltip-pop", NULL);
}
if (active_preview_anchor == btn)
schedule_hide_window_preview();
}
static void attach_dock_button_tooltip(GtkWidget *btn, DockState *state, const char *text)
{
g_object_set_data_full(G_OBJECT(btn), "hover-tooltip-text", g_strdup(text), g_free);
GtkEventController *mc = gtk_event_controller_motion_new();
g_signal_connect(mc, "enter", G_CALLBACK(on_dock_btn_tooltip_enter), state);
g_signal_connect(mc, "leave", G_CALLBACK(on_dock_btn_tooltip_leave), state);
gtk_widget_add_controller(btn, mc);
}
/* --- Dock Slot Builder (Icon + Running Dots) --- */
static GtkWidget *create_dock_slot_widget(DockState *state, const char *app_id)
{
    GtkWidget *btn = gtk_button_new();
    gtk_widget_add_css_class(btn, "dock-icon-btn");
    gtk_widget_set_cursor_from_name(btn, "pointer");
    g_object_set_data_full(G_OBJECT(btn), "slot-app-id", g_strdup(app_id), g_free);

    if (active_drag_app_id && app_id_matches(active_drag_app_id, app_id))
    {
        gtk_widget_add_css_class(btn, "dock-dragging-source");
    }
    if (is_app_launching(state, app_id))
    {
        gtk_widget_add_css_class(btn, "dock-icon-bouncing");
    }

    GDesktopAppInfo *dai = resolve_desktop_app_info(app_id);
    const char *disp_name = dai ? g_app_info_get_display_name(G_APP_INFO(dai)) : app_id;
    attach_dock_button_tooltip(btn, state, disp_name);

    gboolean is_vertical = (state->edge == DOCK_EDGE_LEFT || state->edge == DOCK_EDGE_RIGHT);
    GtkWidget *slot_box = gtk_box_new(
        is_vertical ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_halign(slot_box, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(slot_box, GTK_ALIGN_CENTER);

    GIcon *gicon = dai ? g_app_info_get_icon(G_APP_INFO(dai)) : NULL;
    GtkWidget *icon = gicon
                          ? gtk_image_new_from_gicon(gicon)
                          : gtk_image_new_from_icon_name("application-x-executable");
    gtk_image_set_pixel_size(GTK_IMAGE(icon), state->icon_size);
    gtk_widget_add_css_class(icon, "dock-app-icon");

    /* Running-App Indicator Dots (1 to 3 dots) */
    GList *running = get_toplevels_for_app(state, app_id);
    guint run_count = g_list_length(running);
    gboolean any_focused = FALSE;
    for (GList *l = running; l != NULL; l = l->next)
    {
        if (((ToplevelWindow *)l->data)->activated)
            any_focused = TRUE;
    }
    g_list_free(running);

    GtkWidget *dots_box = gtk_box_new(
        is_vertical ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL, 3);
    gtk_widget_set_halign(dots_box, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(dots_box, GTK_ALIGN_CENTER);
    gtk_widget_set_size_request(dots_box, is_vertical ? 6 : -1, is_vertical ? -1 : 6);

    guint dots_to_draw = MIN(run_count, 3u);
    for (guint i = 0; i < dots_to_draw; i++)
    {
        GtkWidget *dot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(dot, "dock-running-dot");
        if (any_focused)
            gtk_widget_add_css_class(dot, "focused");
        gtk_widget_set_size_request(dot, 5, 5);
        gtk_box_append(GTK_BOX(dots_box), dot);
    }

    if (state->edge == DOCK_EDGE_LEFT || state->edge == DOCK_EDGE_TOP)
    {
        gtk_box_append(GTK_BOX(slot_box), dots_box);
        gtk_box_append(GTK_BOX(slot_box), icon);
    }
    else
    {
        gtk_box_append(GTK_BOX(slot_box), icon);
        gtk_box_append(GTK_BOX(slot_box), dots_box);
    }

    gtk_button_set_child(GTK_BUTTON(btn), slot_box);

    DockSlotData *dsd = g_new0(DockSlotData, 1);
    dsd->state = state;
    dsd->app_id = g_strdup(app_id);
    dsd->slot_btn = btn;

    GtkGesture *mclick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(mclick), GDK_BUTTON_MIDDLE);
    g_signal_connect(mclick, "pressed", G_CALLBACK(on_dock_slot_middle_pressed), dsd);
    gtk_widget_add_controller(btn, GTK_EVENT_CONTROLLER(mclick));

    GtkGesture *rclick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rclick), GDK_BUTTON_SECONDARY);
    g_signal_connect(rclick, "pressed", G_CALLBACK(on_dock_slot_rclick), dsd);
    gtk_widget_add_controller(btn, GTK_EVENT_CONTROLLER(rclick));

    GtkDragSource *drag_src = gtk_drag_source_new();
    gtk_drag_source_set_actions(drag_src, GDK_ACTION_MOVE);
    g_signal_connect(drag_src, "prepare", G_CALLBACK(on_slot_drag_prepare), dsd);
    g_signal_connect(drag_src, "drag-begin", G_CALLBACK(on_slot_drag_begin), dsd);
    g_signal_connect(drag_src, "drag-end", G_CALLBACK(on_slot_drag_end), dsd);
    gtk_widget_add_controller(btn, GTK_EVENT_CONTROLLER(drag_src));

    GtkDropTarget *drop_tgt = gtk_drop_target_new(G_TYPE_STRING, GDK_ACTION_MOVE);
    g_signal_connect(drop_tgt, "motion", G_CALLBACK(on_slot_drop_motion), dsd);
    g_signal_connect(drop_tgt, "drop", G_CALLBACK(on_slot_drop), dsd);
    gtk_widget_add_controller(btn, GTK_EVENT_CONTROLLER(drop_tgt));

    g_signal_connect_data(btn, "clicked", G_CALLBACK(on_dock_slot_left_clicked),
                          dsd, free_dock_slot_data, 0);

    if (dai)
        g_object_unref(dai);
    return btn;
}
static void on_launcher_btn_clicked(GtkButton *btn, gpointer user_data)
{
    (void)btn;
    toggle_launcher_overlay((DockState *)user_data);
}
static gboolean reveal_new_slot_cb(gpointer user_data)
{
    GtkWidget *rev = GTK_WIDGET(user_data);
    if (GTK_IS_REVEALER(rev))
        gtk_revealer_set_reveal_child(GTK_REVEALER(rev), TRUE);
    g_object_unref(rev);
    return G_SOURCE_REMOVE;
}

static void sync_dock_input_region(DockState *state)
{
    if (!state || !state->window || !state->dock_pill_overlay)
        return;
    GtkNative *native = gtk_widget_get_native(state->window);
    GdkSurface *surf = native ? gtk_native_get_surface(native) : NULL;
    if (!surf)
        return;

    graphene_rect_t bounds;
    if (gtk_widget_compute_bounds(state->dock_pill_overlay, state->window, &bounds))
    {
        cairo_rectangle_int_t rect = {
            (int)bounds.origin.x,
            (int)bounds.origin.y,
            MAX(1, (int)bounds.size.width),
            MAX(1, (int)bounds.size.height),
        };
        cairo_region_t *reg = cairo_region_create_rectangle(&rect);
        gdk_surface_set_input_region(surf, reg);
        cairo_region_destroy(reg);
    }
}
static void sync_dock_input_region(DockState *state);
static guint dock_shrink_timer_id = 0;

static void on_items_box_destroyed_cancel_shrink(GtkWidget *w, gpointer user_data)
{
    (void)w;
    (void)user_data;
    if (dock_shrink_timer_id != 0)
    {
        g_source_remove(dock_shrink_timer_id);
        dock_shrink_timer_id = 0;
    }
}

static gboolean animate_dock_shrink_step_cb(gpointer user_data)
{
    DockState *state = (DockState *)user_data;
    if (!state || !state->items_box || !GTK_IS_BOX(state->items_box))
    {
        dock_shrink_timer_id = 0;
        return G_SOURCE_REMOVE;
    }

    gboolean is_vertical = (state->edge == DOCK_EDGE_LEFT || state->edge == DOCK_EDGE_RIGHT);
    gboolean any_still_closing = FALSE;
    gboolean removed_any = FALSE;

    GtkWidget *c = gtk_widget_get_first_child(state->items_box);
    while (c != NULL)
    {
        GtkWidget *next = gtk_widget_get_next_sibling(c);
        if (g_object_get_data(G_OBJECT(c), "dock-closing"))
        {
            int step = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(c), "dock-close-step")) + 1;
            const int total_steps = 12; /* ~192ms at 60fps */
            if (step >= total_steps)
            {
                gtk_box_remove(GTK_BOX(state->items_box), c);
                removed_any = TRUE;
            }
            else
            {
                g_object_set_data(G_OBJECT(c), "dock-close-step", GINT_TO_POINTER(step));
                double t_norm = (double)step / (double)total_steps;
                double ease = 1.0 - (1.0 - t_norm) * (1.0 - t_norm);
                int start_span = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(c), "dock-close-span"));
                if (start_span <= 0)
                    start_span = is_vertical ? gtk_widget_get_height(c) : gtk_widget_get_width(c);
                if (start_span <= 0)
                    start_span = state->icon_size + 16;
                g_object_set_data(G_OBJECT(c), "dock-close-span", GINT_TO_POINTER(start_span));

                int cur_span = MAX(1, (int)((double)start_span * (1.0 - ease)));
                gtk_widget_set_opacity(c, MAX(0.0, 1.0 - ease));
                if (is_vertical)
                    gtk_widget_set_size_request(c, -1, cur_span);
                else
                    gtk_widget_set_size_request(c, cur_span, -1);
                any_still_closing = TRUE;
            }
        }
        c = next;
    }

    if (state->window && GTK_IS_WIDGET(state->window))
    {
        gtk_widget_queue_resize(state->window);
        gtk_widget_queue_draw(state->window);
    }
    if (state->dock_bg_canvas && GTK_IS_WIDGET(state->dock_bg_canvas))
        gtk_widget_queue_draw(state->dock_bg_canvas);

    if (any_still_closing)
        return G_SOURCE_CONTINUE;

    dock_shrink_timer_id = 0;
    if (removed_any && state->window && GTK_IS_WINDOW(state->window))
    {
        gtk_widget_set_visible(state->window, FALSE);
        gtk_widget_set_visible(state->window, TRUE);
        sync_dock_input_region(state);
    }
    return G_SOURCE_REMOVE;
}

static GtkWidget *wrap_slot_in_revealer(DockState *state, GtkWidget *child, const char *key, gboolean animate_in)
{
    gboolean is_vertical = (state->edge == DOCK_EDGE_LEFT || state->edge == DOCK_EDGE_RIGHT);
    GtkWidget *rev = gtk_revealer_new();
    gtk_revealer_set_transition_type(
        GTK_REVEALER(rev),
        is_vertical ? GTK_REVEALER_TRANSITION_TYPE_SLIDE_DOWN : GTK_REVEALER_TRANSITION_TYPE_SLIDE_RIGHT);
    gtk_revealer_set_transition_duration(GTK_REVEALER(rev), 220);
    gtk_revealer_set_child(GTK_REVEALER(rev), child);
    g_object_set_data_full(G_OBJECT(rev), "dock-slot-key", g_strdup(key), g_free);

    if (animate_in)
    {
        gtk_revealer_set_reveal_child(GTK_REVEALER(rev), FALSE);
        g_idle_add(reveal_new_slot_cb, g_object_ref(rev));
    }
    else
    {
        gtk_revealer_set_reveal_child(GTK_REVEALER(rev), TRUE);
    }
    return rev;
}

static void update_slot_running_dots(DockState *state, GtkWidget *btn, const char *app_id)
{
    if (!btn || !GTK_IS_BUTTON(btn))
        return;
    GtkWidget *slot_box = gtk_button_get_child(GTK_BUTTON(btn));
    if (!slot_box || !GTK_IS_BOX(slot_box))
        return;

    GtkWidget *dots_box = NULL;
    for (GtkWidget *c = gtk_widget_get_first_child(slot_box); c != NULL; c = gtk_widget_get_next_sibling(c))
    {
        if (GTK_IS_BOX(c))
        {
            dots_box = c;
            break;
        }
    }
    if (!dots_box)
        return;

    GtkWidget *dc;
    while ((dc = gtk_widget_get_first_child(dots_box)) != NULL)
        gtk_box_remove(GTK_BOX(dots_box), dc);

    GList *running = get_toplevels_for_app(state, app_id);
    guint run_count = g_list_length(running);
    gboolean any_focused = FALSE;
    for (GList *l = running; l != NULL; l = l->next)
    {
        if (((ToplevelWindow *)l->data)->activated)
            any_focused = TRUE;
    }
    g_list_free(running);

    guint dots_to_draw = MIN(run_count, 3u);
    for (guint i = 0; i < dots_to_draw; i++)
    {
        GtkWidget *dot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(dot, "dock-running-dot");
        if (any_focused)
            gtk_widget_add_css_class(dot, "focused");
        gtk_widget_set_size_request(dot, 5, 5);
        gtk_box_append(GTK_BOX(dots_box), dot);
    }
}

void rebuild_dock_items(DockState *state)
{
    if (!state || !state->items_box || !GTK_IS_BOX(state->items_box))
        return;

    sync_launching_apps(state);

    gboolean is_vertical = (state->edge == DOCK_EDGE_LEFT || state->edge == DOCK_EDGE_RIGHT);
    GtkOrientation sep_orient = is_vertical ? GTK_ORIENTATION_HORIZONTAL : GTK_ORIENTATION_VERTICAL;

    GtkWidget *first = gtk_widget_get_first_child(state->items_box);
    const char *first_key = first ? g_object_get_data(G_OBJECT(first), "dock-slot-key") : NULL;
    gboolean initial_build = (g_strcmp0(first_key, "__launcher__") != 0);

    if (initial_build)
    {
        g_signal_handlers_disconnect_by_func(state->items_box, G_CALLBACK(on_items_box_destroyed_cancel_shrink), NULL);
        g_signal_connect(state->items_box, "destroy", G_CALLBACK(on_items_box_destroyed_cancel_shrink), NULL);
        GtkWidget *old_c;
        while ((old_c = gtk_widget_get_first_child(state->items_box)) != NULL)
            gtk_box_remove(GTK_BOX(state->items_box), old_c);

        GtkWidget *launcher_btn = gtk_button_new();
        gtk_widget_add_css_class(launcher_btn, "dock-icon-btn");
        gtk_widget_add_css_class(launcher_btn, "dock-launcher-btn");
        attach_dock_button_tooltip(launcher_btn, state, "Applications");
        GtkWidget *l_icon = gtk_image_new_from_icon_name("view-app-grid-symbolic");
        gtk_image_set_pixel_size(GTK_IMAGE(l_icon), state->icon_size - 6);
        gtk_button_set_child(GTK_BUTTON(launcher_btn), l_icon);
        g_signal_connect(launcher_btn, "clicked", G_CALLBACK(on_launcher_btn_clicked), state);
        g_object_set_data_full(G_OBJECT(launcher_btn), "dock-slot-key", g_strdup("__launcher__"), g_free);
        gtk_box_append(GTK_BOX(state->items_box), launcher_btn);

        GtkWidget *main_sep = gtk_separator_new(sep_orient);
        g_object_set_data_full(G_OBJECT(main_sep), "dock-slot-key", g_strdup("__main_sep__"), g_free);
        gtk_box_append(GTK_BOX(state->items_box), main_sep);
    }

    GPtrArray *desired_keys = g_ptr_array_new_with_free_func(g_free);
    GPtrArray *desired_ids = g_ptr_array_new_with_free_func(g_free);

    for (GList *l = state->pinned_app_ids; l != NULL; l = l->next)
    {
        const char *app_id = (const char *)l->data;
        g_ptr_array_add(desired_keys, g_strdup_printf("pin:%s", app_id));
        g_ptr_array_add(desired_ids, g_strdup(app_id));
    }

    GList *added_unpinned = NULL;
    gboolean has_unpinned_sep = FALSE;
    for (GList *l = state->toplevels; l != NULL; l = l->next)
    {
        ToplevelWindow *tw = (ToplevelWindow *)l->data;
        if (!tw->app_id || *tw->app_id == 0)
            continue;
        if (g_strcmp0(tw->app_id, "blurred-desktop") == 0 ||
            g_strcmp0(tw->app_id, "blurred-dock") == 0 ||
            g_strcmp0(tw->app_id, "blurred-launcher") == 0)
            continue;
        if (is_app_pinned(state, tw->app_id))
            continue;

        gboolean already = FALSE;
        for (GList *u = added_unpinned; u != NULL; u = u->next)
        {
            if (app_id_matches((const char *)u->data, tw->app_id))
            {
                already = TRUE;
                break;
            }
        }
        if (!already)
        {
            if (!has_unpinned_sep && state->pinned_app_ids != NULL)
            {
                has_unpinned_sep = TRUE;
                g_ptr_array_add(desired_keys, g_strdup("__unpinned_sep__"));
                g_ptr_array_add(desired_ids, g_strdup(""));
            }
            added_unpinned = g_list_prepend(added_unpinned, tw->app_id);
            g_ptr_array_add(desired_keys, g_strdup_printf("run:%s", tw->app_id));
            g_ptr_array_add(desired_ids, g_strdup(tw->app_id));
        }
    }
    g_list_free(added_unpinned);

    GtkWidget *c = gtk_widget_get_first_child(state->items_box);
    while (c != NULL)
    {
        GtkWidget *next = gtk_widget_get_next_sibling(c);
        const char *k = g_object_get_data(G_OBJECT(c), "dock-slot-key");
        if (k && g_strcmp0(k, "__launcher__") != 0 && g_strcmp0(k, "__main_sep__") != 0)
        {
            gboolean found = FALSE;
            for (guint i = 0; i < desired_keys->len; i++)
            {
                if (g_strcmp0(k, (const char *)g_ptr_array_index(desired_keys, i)) == 0)
                {
                    found = TRUE;
                    break;
                }
            }
            if (!found)
            {
                if (GTK_IS_REVEALER(c) && !initial_build)
                {
                    if (!g_object_get_data(G_OBJECT(c), "dock-closing"))
                    {
                        int span = is_vertical ? gtk_widget_get_height(c) : gtk_widget_get_width(c);
                        g_object_set_data(G_OBJECT(c), "dock-closing", GINT_TO_POINTER(1));
                        g_object_set_data(G_OBJECT(c), "dock-close-step", GINT_TO_POINTER(0));
                        g_object_set_data(G_OBJECT(c), "dock-close-span", GINT_TO_POINTER(span));
                        gtk_widget_set_overflow(c, GTK_OVERFLOW_HIDDEN);
                    }
                    if (dock_shrink_timer_id == 0)
                        dock_shrink_timer_id = g_timeout_add(16, animate_dock_shrink_step_cb, state);
                }
                else
                {
                    gtk_box_remove(GTK_BOX(state->items_box), c);
                }
            }
        }
        c = next;
    }

    GtkWidget *anchor = gtk_widget_get_first_child(state->items_box);
    if (anchor)
        anchor = gtk_widget_get_next_sibling(anchor);

    for (guint i = 0; i < desired_keys->len; i++)
    {
        const char *k = (const char *)g_ptr_array_index(desired_keys, i);
        const char *app_id = (const char *)g_ptr_array_index(desired_ids, i);

        GtkWidget *existing = NULL;
        for (GtkWidget *scan = gtk_widget_get_first_child(state->items_box);
             scan != NULL;
             scan = gtk_widget_get_next_sibling(scan))
        {
            const char *sk = g_object_get_data(G_OBJECT(scan), "dock-slot-key");
            if (sk && g_strcmp0(sk, k) == 0)
            {
                existing = scan;
                break;
            }
        }

        if (existing)
        {
            if (GTK_IS_REVEALER(existing))
            {
                if (g_object_get_data(G_OBJECT(existing), "dock-closing"))
                {
                    g_object_set_data(G_OBJECT(existing), "dock-closing", NULL);
                    gtk_widget_set_size_request(existing, -1, -1);
                    gtk_widget_set_opacity(existing, 1.0);
                }
                gtk_revealer_set_reveal_child(GTK_REVEALER(existing), TRUE);
                GtkWidget *btn = gtk_revealer_get_child(GTK_REVEALER(existing));
                update_slot_running_dots(state, btn, app_id);
            }
            if (anchor && existing != anchor)
                gtk_box_reorder_child_after(GTK_BOX(state->items_box), existing, anchor);
            anchor = existing;
        }
        else
        {
            GtkWidget *new_widget = NULL;
            if (g_strcmp0(k, "__unpinned_sep__") == 0)
            {
                new_widget = wrap_slot_in_revealer(state, gtk_separator_new(sep_orient), k, !initial_build);
            }
            else
            {
                GtkWidget *btn = create_dock_slot_widget(state, app_id);
                new_widget = wrap_slot_in_revealer(state, btn, k, !initial_build);
            }
            gtk_box_insert_child_after(GTK_BOX(state->items_box), new_widget, anchor);
anchor = new_widget;
}
}
g_ptr_array_free(desired_keys, TRUE);
g_ptr_array_free(desired_ids, TRUE);
if (state->window && GTK_IS_WIDGET(state->window))
gtk_widget_queue_resize(state->window);
if (state->dock_bg_canvas && GTK_IS_WIDGET(state->dock_bg_canvas))
gtk_widget_queue_draw(state->dock_bg_canvas);
}
void apply_dock_edge_and_layout(DockState *state)
{
    GtkWindow *win = GTK_WINDOW(state->window);

    if ((GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default()) && gtk_layer_is_supported()) && gtk_layer_is_layer_window(win))
    {
        gtk_layer_set_anchor(win, GTK_LAYER_SHELL_EDGE_BOTTOM, state->edge == DOCK_EDGE_BOTTOM);
        gtk_layer_set_anchor(win, GTK_LAYER_SHELL_EDGE_LEFT, state->edge == DOCK_EDGE_LEFT);
        gtk_layer_set_anchor(win, GTK_LAYER_SHELL_EDGE_RIGHT, state->edge == DOCK_EDGE_RIGHT);
        gtk_layer_set_anchor(win, GTK_LAYER_SHELL_EDGE_TOP, state->edge == DOCK_EDGE_TOP);

        gtk_layer_set_margin(win, GTK_LAYER_SHELL_EDGE_BOTTOM, 0);
        gtk_layer_set_margin(win, GTK_LAYER_SHELL_EDGE_LEFT, 0);
        gtk_layer_set_margin(win, GTK_LAYER_SHELL_EDGE_RIGHT, 0);
        gtk_layer_set_margin(win, GTK_LAYER_SHELL_EDGE_TOP, 0);

        state->current_margin = 10;
        gtk_layer_set_margin(win, to_layer_edge(state->edge), state->current_margin);
    }

    gtk_widget_remove_css_class(state->window, "edge-bottom");
    gtk_widget_remove_css_class(state->window, "edge-left");
    gtk_widget_remove_css_class(state->window, "edge-right");
    gtk_widget_remove_css_class(state->window, "edge-top");

    gboolean is_vertical = (state->edge == DOCK_EDGE_LEFT || state->edge == DOCK_EDGE_RIGHT);
    gtk_orientable_set_orientation(GTK_ORIENTABLE(state->items_box),
                                   is_vertical ? GTK_ORIENTATION_VERTICAL : GTK_ORIENTATION_HORIZONTAL);

    switch (state->edge)
    {
    case DOCK_EDGE_LEFT:
        gtk_widget_add_css_class(state->window, "edge-left");
        break;
    case DOCK_EDGE_RIGHT:
        gtk_widget_add_css_class(state->window, "edge-right");
        break;
    case DOCK_EDGE_TOP:
        gtk_widget_add_css_class(state->window, "edge-top");
        break;
    case DOCK_EDGE_BOTTOM:
    default:
        gtk_widget_add_css_class(state->window, "edge-bottom");
        break;
    }

    gtk_widget_queue_resize(state->window);
}
static void create_dock_layer_window(GtkApplication *app, DockState *state)
{
    GtkWidget *window = gtk_application_window_new(app);
    gtk_window_set_title(GTK_WINDOW(window), "Blurred Dock");
    gtk_window_set_decorated(GTK_WINDOW(window), FALSE);
    gtk_window_set_resizable(GTK_WINDOW(window), TRUE);
    gtk_widget_add_css_class(window, "blurred-dock-window");
    state->window = window;
    if ((GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default()) && gtk_layer_is_supported()))
    {
        gtk_layer_init_for_window(GTK_WINDOW(window));
        gtk_layer_set_layer(GTK_WINDOW(window), GTK_LAYER_SHELL_LAYER_TOP);
        gtk_layer_set_namespace(GTK_WINDOW(window), "blurred-dock");
        gtk_layer_set_exclusive_zone(GTK_WINDOW(window), 0);
        gtk_layer_set_keyboard_mode(GTK_WINDOW(window), GTK_LAYER_SHELL_KEYBOARD_MODE_NONE);
    }
    GtkEventController *hover_ctrl = gtk_event_controller_motion_new();
    g_signal_connect(hover_ctrl, "enter", G_CALLBACK(on_dock_pointer_enter), state);
    g_signal_connect(hover_ctrl, "leave", G_CALLBACK(on_dock_pointer_leave), state);
    gtk_widget_add_controller(window, hover_ctrl);
    GtkWidget *overlay = gtk_overlay_new();
    gtk_widget_set_halign(overlay, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(overlay, GTK_ALIGN_CENTER);
    state->dock_pill_overlay = overlay;
    GtkWidget *items_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    g_signal_connect(items_box, "destroy", G_CALLBACK(on_items_box_destroyed_cancel_shrink), NULL);
    gtk_widget_add_css_class(items_box, "dock-items-container");
    gtk_overlay_set_child(GTK_OVERLAY(overlay), items_box);
    state->items_box = items_box;
    GtkWidget *bg_canvas = gtk_drawing_area_new();
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(bg_canvas), on_draw_dock_squircle, NULL, NULL);
    blurred_theme_register_canvas(bg_canvas);
    gtk_widget_set_can_target(bg_canvas, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(overlay), bg_canvas);
    gtk_widget_insert_before(bg_canvas, overlay, items_box);
    state->dock_bg_canvas = bg_canvas;
    gtk_window_set_child(GTK_WINDOW(window), overlay);
    apply_dock_edge_and_layout(state);
    rebuild_dock_items(state);
    gtk_window_present(GTK_WINDOW(window));
}
static guint dock_ini_reload_timer_id = 0;

static gboolean apply_reloaded_dock_ini_cb(gpointer user_data)
{
    dock_ini_reload_timer_id = 0;
    DockState *state = (DockState *)user_data;
    if (!state)
        return G_SOURCE_REMOVE;

    DockEdge prev_edge = state->edge;
    int prev_size = state->icon_size;
    gboolean prev_hide = state->autohide;

    load_dock_settings(state);

    if (state->edge != prev_edge || state->icon_size != prev_size)
    {
        GApplication *gapp = g_application_get_default();
        if (gapp && GTK_IS_APPLICATION(gapp) && state->window && GTK_IS_WINDOW(state->window))
        {
            GtkWidget *old_win = state->window;
            create_dock_layer_window(GTK_APPLICATION(gapp), state);
            gtk_window_destroy(GTK_WINDOW(old_win));
        }
        else
        {
            if (state->edge != prev_edge)
                apply_dock_edge_and_layout(state);
            rebuild_dock_items(state);
        }
    }

    if (state->autohide != prev_hide)
    {
        state->is_hidden = state->autohide;
        trigger_dock_slide(state);
    }
    return G_SOURCE_REMOVE;
}

static void on_dock_ini_changed(GFileMonitor *monitor,
                                GFile *file,
                                GFile *other_file,
                                GFileMonitorEvent event_type,
                                gpointer user_data)
{
    (void)monitor;
    (void)file;
    (void)other_file;
    if (event_type != G_FILE_MONITOR_EVENT_CHANGED &&
        event_type != G_FILE_MONITOR_EVENT_CREATED &&
        event_type != G_FILE_MONITOR_EVENT_CHANGES_DONE_HINT)
        return;

    if (dock_ini_reload_timer_id != 0)
        g_source_remove(dock_ini_reload_timer_id);
    dock_ini_reload_timer_id = g_timeout_add(60, apply_reloaded_dock_ini_cb, user_data);
}

void activate_dock(GtkApplication *app, gpointer user_data)
{
    (void)user_data;
    GtkCssProvider *provider = gtk_css_provider_new();
    if (g_file_test("src/dock.css", G_FILE_TEST_EXISTS))
        gtk_css_provider_load_from_path(provider, "src/dock.css");
    else if (g_file_test("dock.css", G_FILE_TEST_EXISTS))
        gtk_css_provider_load_from_path(provider, "dock.css");
    else
        gtk_css_provider_load_from_path(provider, DATADIR "/dock.css");
    gtk_style_context_add_provider_for_display(
        gdk_display_get_default(),
        GTK_STYLE_PROVIDER(provider),
        GTK_STYLE_PROVIDER_PRIORITY_USER);
    DockState *state = g_new0(DockState, 1);
    g_object_set_data(G_OBJECT(app), "dock-state", state);
    load_dock_settings(state);
    init_foreign_toplevel_manager(state);
    GtkIconTheme *icon_theme = gtk_icon_theme_get_for_display(gdk_display_get_default());
    gtk_icon_theme_add_search_path(icon_theme, "/usr/local/share/icons");
    char *local_icons = g_build_filename(g_get_user_data_dir(), "icons", NULL);
    gtk_icon_theme_add_search_path(icon_theme, local_icons);
    g_free(local_icons);
    create_dock_layer_window(app, state);

    char *dock_dir = g_build_filename(g_get_user_config_dir(), "blurred_dock", NULL);
    g_mkdir_with_parents(dock_dir, 0755);
    char *dock_ini = g_build_filename(dock_dir, "dock.ini", NULL);
    GFile *ini_file = g_file_new_for_path(dock_ini);
    GFileMonitor *mon = g_file_monitor_file(ini_file, G_FILE_MONITOR_NONE, NULL, NULL);
    if (mon)
    {
        g_signal_connect(mon, "changed", G_CALLBACK(on_dock_ini_changed), state);
        g_object_set_data_full(G_OBJECT(app), "dock-ini-monitor", mon, g_object_unref);
    }
    g_object_unref(ini_file);
    g_free(dock_ini);
    g_free(dock_dir);

    if (state->autohide)
    {
        state->hide_timer_id = g_timeout_add(800, delayed_autohide_cb, state);
    }
}