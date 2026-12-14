#ifndef DOCK_H
#define DOCK_H

#include <gtk/gtk.h>
#include <gio/gio.h>
#include "blurred_theme.h"
#include <gio/gdesktopappinfo.h>
#include <gdk/wayland/gdkwayland.h>
#include "wlr-foreign-toplevel-management-unstable-v1-client-protocol.h"

#ifndef DATADIR
#define DATADIR "/usr/local/share/blurred_dock"
#endif

typedef enum
{
    DOCK_EDGE_BOTTOM = 0,
    DOCK_EDGE_LEFT,
    DOCK_EDGE_RIGHT,
    DOCK_EDGE_TOP
} DockEdge;

typedef struct
{
    struct zwlr_foreign_toplevel_handle_v1 *handle;
    char *app_id;
    char *title;
    gboolean activated;
    gboolean minimized;
    gboolean maximized;
    gboolean closed;
    gint ref_count;
} ToplevelWindow;

typedef struct
{
    GtkWidget *window;
    GtkWidget *root_box;
    GtkWidget *dock_pill_overlay;
    GtkWidget *dock_bg_canvas;
    GtkWidget *items_box;
    GtkWidget *launcher_btn;

    /* App Grid Launcher Overlay (2-in-1 + Math + File Search) */
    GtkWidget *launcher_window;
    GtkWidget *launcher_flowbox;
    GtkWidget *launcher_search;
    GtkWidget *launcher_fav_section;
    GtkWidget *launcher_fav_box;
    GtkWidget *launcher_actions_box;
    GtkWidget *launcher_math_btn;
    GtkWidget *launcher_math_label;
    GtkWidget *launcher_files_box;
    GtkWidget *launcher_files_list;
    GCancellable *launcher_file_cancel;
    char *launcher_math_result;
    gboolean launcher_visible;

    /* Persistent Settings (~/.config/blurred_dock/dock.ini) */
    DockEdge edge;
    gboolean autohide;
    int icon_size;
    GList *pinned_app_ids; /* List of char* (.desktop IDs) */
    GList *favorite_app_ids; /* List of char* (.desktop IDs) */

    /* Auto-hide state */
    gboolean is_hidden;
    gboolean pointer_inside;
    gboolean popover_open;
    guint hide_timer_id;
    guint anim_timer_id;
    int current_margin;
    guint spring_tick_id;
    gint64 spring_last_time_us;
    gboolean spring_hover_active;
    double spring_pointer_x;
    double spring_pointer_y;

    /* Wayland Foreign Toplevel Protocol */
    struct wl_display *wl_display;
    struct wl_registry *wl_registry;
    struct zwlr_foreign_toplevel_manager_v1 *toplevel_manager;
    struct wl_seat *wl_seat;
    GList *toplevels;
    GList *launching_apps; /* List of ToplevelWindow* */
} DockState;

/* dock_spring.c */
#define DOCK_TYPE_SPRING_BIN (dock_spring_bin_get_type())
G_DECLARE_FINAL_TYPE(DockSpringBin, dock_spring_bin, DOCK, SPRING_BIN, GtkWidget)
GtkWidget *dock_spring_bin_new(GtkWidget *child);
void dock_spring_bin_set_axis(GtkWidget *bin, gboolean is_vertical);
void dock_spring_ensure_tick(DockState *state);
void dock_spring_set_pointer(DockState *state, gboolean active, double x, double y);
void dock_spring_begin_slot_open(DockState *state, GtkWidget *slot_widget);
void dock_spring_begin_slot_close(DockState *state, GtkWidget *slot_widget);
void dock_spring_cancel_slot_close(GtkWidget *slot_widget);

/* dock_squircle.c */
void on_draw_dock_squircle(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data);
void on_draw_launcher_squircle(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data);

/* dock_apps.c */
void move_pinned_app_before_or_after(DockState *state, const char *src_app_id, const char *target_app_id, gboolean place_after);
void pin_app_before_or_after(DockState *state, const char *src_app_id, const char *target_app_id, gboolean place_after);
void load_dock_settings(DockState *state);
void save_dock_settings(DockState *state);
gboolean is_app_pinned(DockState *state, const char *app_id);
void pin_app_to_dock(DockState *state, const char *app_id);
void unpin_app_from_dock(DockState *state, const char *app_id);
void swap_pinned_apps(DockState *state, const char *app_id_a, const char *app_id_b);
gboolean is_app_favorite(DockState *state, const char *app_id);
void add_app_to_favorites(DockState *state, const char *app_id);
void remove_app_from_favorites(DockState *state, const char *app_id);
void swap_favorite_apps(DockState *state, const char *app_id_a, const char *app_id_b);
void move_favorite_app_before_or_after(DockState *state, const char *src_app_id, const char *target_app_id, gboolean place_after);
GDesktopAppInfo *resolve_desktop_app_info(const char *app_id_or_wmclass);
void launch_app_new_instance(const char *app_id);

/* dock_toplevels.c */
gboolean app_id_matches(const char *slot_app_id, const char *toplevel_app_id);
void init_foreign_toplevel_manager(DockState *state);
GList *get_toplevels_for_app(DockState *state, const char *app_id);
void activate_toplevel_window(DockState *state, ToplevelWindow *tw);
void minimize_toplevel_window(ToplevelWindow *tw);
ToplevelWindow *toplevel_window_ref(ToplevelWindow *tw);
void toplevel_window_unref(ToplevelWindow *tw);
void close_toplevel_window(ToplevelWindow *tw);

typedef struct
{
    char *title;
    char *subtitle;
    char *icon_name;
    char **argv;
} LauncherAction;

/* dock_smart.c */
gboolean launcher_eval_math(const char *query, char *out_buf, size_t out_len);
int launcher_fuzzy_score(const char *query, const char *candidate);
char *launcher_extract_keywords(const char *query);
GPtrArray *launcher_find_install_locations(const char *query);
GPtrArray *launcher_find_recent_files(const char *query);
char **launcher_build_nl_find_argv(const char *query, const char *home_dir);
void launcher_action_free(gpointer data);
GPtrArray *launcher_find_smart_actions(const char *query);

/* dock_launcher.c */
void build_launcher_overlay(DockState *state);
void toggle_launcher_overlay(DockState *state);
void hide_launcher_overlay(DockState *state);

/* dock_preview.c */
GdkPixbuf *capture_wayfire_window_thumbnail(const char *app_id, const char *title, int win_idx, int target_w, int target_h);

/* dock_ui.c */
void start_app_launch_bounce(DockState *state, const char *app_id);
gboolean is_app_launching(DockState *state, const char *app_id);
void apply_dock_edge_and_layout(DockState *state);
void rebuild_dock_items(DockState *state);
void start_app_launch_bounce(DockState *state, const char *app_id);
gboolean is_app_launching(DockState *state, const char *app_id);
void activate_dock(GtkApplication *app, gpointer user_data);

#endif /* DOCK_H */