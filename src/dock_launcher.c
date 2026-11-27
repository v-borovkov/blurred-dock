#include "dock.h"
#include <gtk4-layer-shell.h>
#include <string.h>

typedef struct
{
    DockState *state;
    char *app_id;
} LauncherItemData;

static void free_launcher_item_data(gpointer data, GClosure *closure)
{
    (void)closure;
    LauncherItemData *lid = (LauncherItemData *)data;
    g_free(lid->app_id);
    g_free(lid);
}

/* --- Alpha-Mask Container for Smooth Top & Bottom Scroll Edge Fading --- */
typedef struct
{
    GtkWidget parent_instance;
    gboolean fade_top;
    gboolean fade_bottom;
} LauncherFadeBox;

typedef struct
{
    GtkWidgetClass parent_class;
} LauncherFadeBoxClass;

G_DEFINE_TYPE(LauncherFadeBox, launcher_fade_box, GTK_TYPE_WIDGET)

static void launcher_fade_box_snapshot(GtkWidget *widget, GtkSnapshot *snapshot)
{
    LauncherFadeBox *self = (LauncherFadeBox *)widget;
    GtkWidget *child = gtk_widget_get_first_child(widget);
    if (!child)
        return;

    int w = gtk_widget_get_width(widget);
    int h = gtk_widget_get_height(widget);

    if ((!self->fade_top && !self->fade_bottom) || w <= 0 || h <= 60)
    {
        gtk_widget_snapshot_child(widget, child, snapshot);
        return;
    }

    const float fade_px = 28.0f;
    graphene_rect_t bounds = GRAPHENE_RECT_INIT(0.0f, 0.0f, (float)w, (float)h);

    gtk_snapshot_push_mask(snapshot, GSK_MASK_MODE_ALPHA);

    GskColorStop stops[4];
    int n_stops = 0;

    if (self->fade_top)
    {
        stops[n_stops++] = (GskColorStop){0.0f, {1.0f, 1.0f, 1.0f, 0.0f}};
        stops[n_stops++] = (GskColorStop){MIN(0.45f, fade_px / (float)h), {1.0f, 1.0f, 1.0f, 1.0f}};
    }
    else
    {
        stops[n_stops++] = (GskColorStop){0.0f, {1.0f, 1.0f, 1.0f, 1.0f}};
    }

    if (self->fade_bottom)
    {
        stops[n_stops++] = (GskColorStop){MAX(0.55f, 1.0f - (fade_px / (float)h)), {1.0f, 1.0f, 1.0f, 1.0f}};
        stops[n_stops++] = (GskColorStop){1.0f, {1.0f, 1.0f, 1.0f, 0.0f}};
    }
    else
    {
        stops[n_stops++] = (GskColorStop){1.0f, {1.0f, 1.0f, 1.0f, 1.0f}};
    }

    gtk_snapshot_append_linear_gradient(snapshot,
                                        &bounds,
                                        &GRAPHENE_POINT_INIT(0.0f, 0.0f),
                                        &GRAPHENE_POINT_INIT(0.0f, (float)h),
                                        stops,
                                        n_stops);
    gtk_snapshot_pop(snapshot);

    gtk_widget_snapshot_child(widget, child, snapshot);
    gtk_snapshot_pop(snapshot);
}

static void launcher_fade_box_dispose(GObject *object)
{
    GtkWidget *child = gtk_widget_get_first_child(GTK_WIDGET(object));
    if (child)
        gtk_widget_unparent(child);
    G_OBJECT_CLASS(launcher_fade_box_parent_class)->dispose(object);
}

static void launcher_fade_box_class_init(LauncherFadeBoxClass *klass)
{
    G_OBJECT_CLASS(klass)->dispose = launcher_fade_box_dispose;
    GtkWidgetClass *wclass = GTK_WIDGET_CLASS(klass);
    wclass->snapshot = launcher_fade_box_snapshot;
    gtk_widget_class_set_layout_manager_type(wclass, GTK_TYPE_BIN_LAYOUT);
}

static void launcher_fade_box_init(LauncherFadeBox *self)
{
    self->fade_top = FALSE;
    self->fade_bottom = FALSE;
}

static void on_launcher_vadj_updated(GtkAdjustment *vadj, gpointer user_data)
{
    LauncherFadeBox *self = (LauncherFadeBox *)user_data;
    double val = gtk_adjustment_get_value(vadj);
    double upper = gtk_adjustment_get_upper(vadj);
    double page = gtk_adjustment_get_page_size(vadj);

    gboolean new_top = (val > 2.0);
    gboolean new_bottom = (upper - page - val > 2.0);

    if (self->fade_top != new_top || self->fade_bottom != new_bottom)
    {
        self->fade_top = new_top;
        self->fade_bottom = new_bottom;
        gtk_widget_queue_draw(GTK_WIDGET(self));
    }
}

static void reset_launcher_scroll_to_top(DockState *state)
{
    if (!state || !state->launcher_flowbox)
        return;
    GtkWidget *sw = gtk_widget_get_ancestor(state->launcher_flowbox, GTK_TYPE_SCROLLED_WINDOW);
    if (sw)
    {
        GtkAdjustment *vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(sw));
        if (vadj)
        {
            gtk_adjustment_set_value(vadj, 0.0);
        }
    }
}

void hide_launcher_overlay(DockState *state)
{
    if (!state || !state->launcher_window)
        return;
    state->launcher_visible = FALSE;
    gtk_widget_set_visible(state->launcher_window, FALSE);
}

static void on_launcher_app_clicked(GtkButton *btn, gpointer user_data)
{
    (void)btn;
    LauncherItemData *lid = (LauncherItemData *)user_data;
    start_app_launch_bounce(lid->state, lid->app_id);
    launch_app_new_instance(lid->app_id);
    hide_launcher_overlay(lid->state);
}

static void on_launcher_pin_clicked(GtkButton *btn, gpointer user_data)
{
    LauncherItemData *lid = (LauncherItemData *)user_data;
    GtkWidget *popover = gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_POPOVER);
    if (popover)
        gtk_popover_popdown(GTK_POPOVER(popover));

    if (is_app_pinned(lid->state, lid->app_id))
        unpin_app_from_dock(lid->state, lid->app_id);
    else
        pin_app_to_dock(lid->state, lid->app_id);
}

static void on_launcher_app_rclick(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data)
{
    (void)n_press;
    LauncherItemData *lid = (LauncherItemData *)user_data;
    GtkWidget *card_btn = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));

    GtkWidget *popover = gtk_popover_new();
    gtk_widget_set_parent(popover, card_btn);
    g_signal_connect(popover, "closed", G_CALLBACK(gtk_widget_unparent), NULL);
    gtk_widget_add_css_class(popover, "dock-popover");

    GdkRectangle rect = {(int)x, (int)y, 1, 1};
    gtk_popover_set_pointing_to(GTK_POPOVER(popover), &rect);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_add_css_class(box, "dock-menu-box");

    const char *lbl = is_app_pinned(lid->state, lid->app_id) ? "Unpin from Dock" : "Pin to Dock";
    GtkWidget *pin_btn = gtk_button_new_with_label(lbl);
    gtk_widget_add_css_class(pin_btn, "dock-menu-btn");
    g_signal_connect(pin_btn, "clicked", G_CALLBACK(on_launcher_pin_clicked), lid);

    gtk_box_append(GTK_BOX(box), pin_btn);
    gtk_popover_set_child(GTK_POPOVER(popover), box);
    gtk_popover_popup(GTK_POPOVER(popover));
}

static gint compare_app_infos(gconstpointer a, gconstpointer b)
{
    const char *na = g_app_info_get_display_name(G_APP_INFO(a));
    const char *nb = g_app_info_get_display_name(G_APP_INFO(b));
    return g_utf8_collate(na ? na : "", nb ? nb : "");
}

static void populate_launcher_grid(DockState *state, const char *filter_query)
{
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(state->launcher_flowbox)) != NULL)
    {
        gtk_flow_box_remove(GTK_FLOW_BOX(state->launcher_flowbox), child);
    }

    char *q_lower = (filter_query && *filter_query != '\0') ? g_utf8_strdown(filter_query, -1) : NULL;

    GList *apps = g_app_info_get_all();
    apps = g_list_sort(apps, compare_app_infos);

    for (GList *l = apps; l != NULL; l = l->next)
    {
        GAppInfo *ai = G_APP_INFO(l->data);
        if (!g_app_info_should_show(ai))
            continue;

        const char *name = g_app_info_get_display_name(ai);
        const char *id = g_app_info_get_id(ai);
        if (!name || !id)
            continue;

        if (q_lower)
        {
            char *n_lower = g_utf8_strdown(name, -1);
            gboolean match = (strstr(n_lower, q_lower) != NULL);
            g_free(n_lower);
            if (!match)
                continue;
        }

        GtkWidget *btn = gtk_button_new();
        gtk_widget_add_css_class(btn, "launcher-app-btn");
        gtk_widget_set_size_request(btn, 118, 108);
        gtk_widget_set_valign(btn, GTK_ALIGN_START);

        GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
        gtk_widget_set_halign(vbox, GTK_ALIGN_CENTER);
        gtk_widget_set_valign(vbox, GTK_ALIGN_CENTER);

        GIcon *gicon = g_app_info_get_icon(ai);
        GtkWidget *icon = gicon
                              ? gtk_image_new_from_gicon(gicon)
                              : gtk_image_new_from_icon_name("application-x-executable");
        gtk_image_set_pixel_size(GTK_IMAGE(icon), 48);

        GtkWidget *lbl = gtk_label_new(name);
        gtk_widget_add_css_class(lbl, "launcher-app-label");
        gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(lbl), 13);

        gtk_box_append(GTK_BOX(vbox), icon);
        gtk_box_append(GTK_BOX(vbox), lbl);
        gtk_button_set_child(GTK_BUTTON(btn), vbox);

        LauncherItemData *lid = g_new0(LauncherItemData, 1);
        lid->state = state;
        lid->app_id = g_strdup(id);

        GtkGesture *rclick = gtk_gesture_click_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rclick), GDK_BUTTON_SECONDARY);
        g_signal_connect(rclick, "pressed", G_CALLBACK(on_launcher_app_rclick), lid);
        gtk_widget_add_controller(btn, GTK_EVENT_CONTROLLER(rclick));

        g_signal_connect_data(btn, "clicked", G_CALLBACK(on_launcher_app_clicked),
                              lid, free_launcher_item_data, 0);

        gtk_flow_box_append(GTK_FLOW_BOX(state->launcher_flowbox), btn);
    }

    g_free(q_lower);
    g_list_free_full(apps, g_object_unref);
    reset_launcher_scroll_to_top(state);
}

static void on_launcher_search_changed(GtkSearchEntry *entry, gpointer user_data)
{
    DockState *state = (DockState *)user_data;
    populate_launcher_grid(state, gtk_editable_get_text(GTK_EDITABLE(entry)));
}

static void on_launcher_search_activate(GtkSearchEntry *entry, gpointer user_data)
{
    (void)entry;
    DockState *state = (DockState *)user_data;
    GtkFlowBoxChild *first = gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(state->launcher_flowbox), 0);
    if (first)
    {
        GtkWidget *btn = gtk_flow_box_child_get_child(first);
        if (btn && GTK_IS_BUTTON(btn))
        {
            gtk_widget_activate(btn);
        }
    }
}
static gboolean on_launcher_key_pressed(GtkEventControllerKey *ctrl,
                                        guint keyval,
                                        guint keycode,
                                        GdkModifierType mods,
                                        gpointer user_data)
{
    (void)ctrl;
    (void)keycode;
    (void)mods;
    DockState *state = (DockState *)user_data;
    if (keyval == GDK_KEY_Escape)
    {
        hide_launcher_overlay(state);
        return TRUE;
    }
    return FALSE;
}
static void on_launcher_backdrop_clicked(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data)
{
    (void)n_press;
    DockState *state = (DockState *)user_data;
    GtkWidget *root = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    GtkWidget *picked = gtk_widget_pick(root, x, y, GTK_PICK_DEFAULT);
    if (!picked || gtk_widget_get_ancestor(picked, GTK_TYPE_OVERLAY) == NULL)
    {
        hide_launcher_overlay(state);
    }
}
/* --- Session Action Callbacks (Log Out, Restart, Power Off) --- */
static void on_session_logout_clicked(GtkButton *btn, gpointer user_data)
{
    (void)btn;
    hide_launcher_overlay((DockState *)user_data);
    const char *sid = g_getenv("XDG_SESSION_ID");
    if (sid && *sid != '\0')
    {
        const char *argv[] = {"loginctl", "terminate-session", sid, NULL};
        g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
    }
    else
    {
        const char *argv[] = {"pkill", "-TERM", "-x", "wayfire", NULL};
        g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
    }
}
static void on_session_restart_clicked(GtkButton *btn, gpointer user_data)
{
    (void)btn;
    hide_launcher_overlay((DockState *)user_data);
    const char *argv[] = {"systemctl", "reboot", NULL};
    g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
}
static void on_session_poweroff_clicked(GtkButton *btn, gpointer user_data)
{
    (void)btn;
    hide_launcher_overlay((DockState *)user_data);
    const char *argv[] = {"systemctl", "poweroff", NULL};
    g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
}
static GtkWidget *make_session_card_btn(const char *icon_name,
                                        const char *label_text,
                                        gboolean is_danger,
                                        GCallback cb,
                                        DockState *state)
{
    GtkWidget *btn = gtk_button_new();
    gtk_widget_add_css_class(btn, "launcher-app-btn");
    gtk_widget_add_css_class(btn, "launcher-session-btn");
    if (is_danger)
        gtk_widget_add_css_class(btn, "danger");
    gtk_widget_set_size_request(btn, 92, 54);
    gtk_widget_set_cursor_from_name(btn, "pointer");
    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    gtk_widget_set_halign(vbox, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(vbox, GTK_ALIGN_CENTER);
    GtkWidget *icon = gtk_image_new_from_icon_name(icon_name);
    gtk_image_set_pixel_size(GTK_IMAGE(icon), 20);
    GtkWidget *lbl = gtk_label_new(label_text);
    gtk_widget_add_css_class(lbl, "launcher-session-label");
    gtk_box_append(GTK_BOX(vbox), icon);
    gtk_box_append(GTK_BOX(vbox), lbl);
    gtk_button_set_child(GTK_BUTTON(btn), vbox);
    g_signal_connect(btn, "clicked", cb, state);
    return btn;
}
void build_launcher_overlay(DockState *state)
{
    GtkWidget *win = gtk_window_new();
    gtk_window_set_title(GTK_WINDOW(win), "Blurred Launcher");
    gtk_window_set_decorated(GTK_WINDOW(win), FALSE);
    gtk_widget_add_css_class(win, "launcher-backdrop-window");
    state->launcher_window = win;
    if ((GDK_IS_WAYLAND_DISPLAY(gdk_display_get_default()) && gtk_layer_is_supported()))
    {
        gtk_layer_init_for_window(GTK_WINDOW(win));
        gtk_layer_set_layer(GTK_WINDOW(win), GTK_LAYER_SHELL_LAYER_OVERLAY);
        gtk_layer_set_namespace(GTK_WINDOW(win), "blurred-launcher");
        gtk_layer_set_anchor(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_TOP, TRUE);
        gtk_layer_set_anchor(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_BOTTOM, TRUE);
        gtk_layer_set_anchor(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_LEFT, TRUE);
        gtk_layer_set_anchor(GTK_WINDOW(win), GTK_LAYER_SHELL_EDGE_RIGHT, TRUE);
        gtk_layer_set_keyboard_mode(GTK_WINDOW(win), GTK_LAYER_SHELL_KEYBOARD_MODE_EXCLUSIVE);
    }
    GtkEventController *key_ctrl = gtk_event_controller_key_new();
    g_signal_connect(key_ctrl, "key-pressed", G_CALLBACK(on_launcher_key_pressed), state);
    gtk_widget_add_controller(win, key_ctrl);
    GtkWidget *backdrop = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_halign(backdrop, GTK_ALIGN_FILL);
    gtk_widget_set_valign(backdrop, GTK_ALIGN_FILL);
    GtkGesture *bg_click = gtk_gesture_click_new();
    g_signal_connect(bg_click, "pressed", G_CALLBACK(on_launcher_backdrop_clicked), state);
    gtk_widget_add_controller(backdrop, GTK_EVENT_CONTROLLER(bg_click));
    GtkWidget *card_overlay = gtk_overlay_new();
    gtk_widget_set_size_request(card_overlay, 820, 560);
    gtk_widget_set_halign(card_overlay, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(card_overlay, GTK_ALIGN_CENTER);
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_add_css_class(card, "launcher-squircle-card");
    gtk_overlay_set_child(GTK_OVERLAY(card_overlay), card);
    GtkWidget *bg_canvas = gtk_drawing_area_new();
    gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(bg_canvas), on_draw_launcher_squircle, NULL, NULL);
    blurred_theme_register_canvas(bg_canvas);
    gtk_widget_set_can_target(bg_canvas, FALSE);
    gtk_overlay_add_overlay(GTK_OVERLAY(card_overlay), bg_canvas);
    gtk_widget_insert_before(bg_canvas, card_overlay, card);
    GtkWidget *search = gtk_search_entry_new();
    gtk_widget_add_css_class(search, "launcher-search-entry");
    gtk_widget_set_size_request(search, 340, 38);
    gtk_widget_set_halign(search, GTK_ALIGN_CENTER);
    state->launcher_search = search;
    g_signal_connect(search, "search-changed", G_CALLBACK(on_launcher_search_changed), state);
    g_signal_connect(search, "activate", G_CALLBACK(on_launcher_search_activate), state);
    GtkWidget *sw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_widget_set_vexpand(sw, TRUE);
    GtkWidget *flow = gtk_flow_box_new();
    gtk_widget_set_valign(flow, GTK_ALIGN_START);
    gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(flow), TRUE);
    gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(flow), 4);
    gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(flow), 6);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow), 12);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow), 12);
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
    state->launcher_flowbox = flow;
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sw), flow);
    /* Smooth Top & Bottom Alpha-Fade Mask Wrapper around App Grid */
    GtkWidget *fade_wrap = g_object_new(launcher_fade_box_get_type(), NULL);
    gtk_widget_set_vexpand(fade_wrap, TRUE);
    gtk_widget_set_hexpand(fade_wrap, TRUE);
    gtk_widget_set_parent(sw, fade_wrap);
    GtkAdjustment *vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(sw));
    g_signal_connect(vadj, "value-changed", G_CALLBACK(on_launcher_vadj_updated), fade_wrap);
    g_signal_connect(vadj, "changed", G_CALLBACK(on_launcher_vadj_updated), fade_wrap);
    /* Centered Half-Sized Frosted Session Action Cards at Bottom */
    GtkWidget *session_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_halign(session_row, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(session_row, 2);
    gtk_box_append(GTK_BOX(session_row),
                   make_session_card_btn("system-log-out-symbolic", "Log Out", FALSE,
                                         G_CALLBACK(on_session_logout_clicked), state));
    gtk_box_append(GTK_BOX(session_row),
                   make_session_card_btn("system-reboot-symbolic", "Restart", FALSE,
                                         G_CALLBACK(on_session_restart_clicked), state));
    gtk_box_append(GTK_BOX(session_row),
                   make_session_card_btn("system-shutdown-symbolic", "Power Off", TRUE,
                                         G_CALLBACK(on_session_poweroff_clicked), state));
    gtk_box_append(GTK_BOX(card), search);
    gtk_box_append(GTK_BOX(card), fade_wrap);
    gtk_box_append(GTK_BOX(card), session_row);
    gtk_box_append(GTK_BOX(backdrop), card_overlay);
    gtk_window_set_child(GTK_WINDOW(win), backdrop);
}
void toggle_launcher_overlay(DockState *state)
{
    if (!state->launcher_window)
    {
        build_launcher_overlay(state);
    }
    if (state->launcher_visible)
    {
        hide_launcher_overlay(state);
    }
    else
    {
        state->launcher_visible = TRUE;
        gtk_editable_set_text(GTK_EDITABLE(state->launcher_search), "");
        populate_launcher_grid(state, NULL);
        reset_launcher_scroll_to_top(state);
        gtk_window_present(GTK_WINDOW(state->launcher_window));
        gtk_widget_grab_focus(state->launcher_search);
    }
}