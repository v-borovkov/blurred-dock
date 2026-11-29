#include "dock.h"
#include <gtk4-layer-shell.h>
#include <string.h>

typedef struct
{
    DockState *state;
    char *app_id;
} LauncherItemData;

typedef struct
{
    DockState *state;
    char *file_path;
} LauncherFileData;

static void free_launcher_item_data(gpointer data, GClosure *closure)
{
    (void)closure;
    LauncherItemData *lid = (LauncherItemData *)data;
    g_free(lid->app_id);
    g_free(lid);
}

static void free_launcher_file_data(gpointer data, GClosure *closure)
{
    (void)closure;
    LauncherFileData *lfd = (LauncherFileData *)data;
    g_free(lfd->file_path);
    g_free(lfd);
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
gtk_adjustment_set_value(vadj, 0.0);
}
}
void hide_launcher_overlay(DockState *state)
{
if (!state || !state->launcher_window)
return;
if (state->launcher_file_cancel)
{
g_cancellable_cancel(state->launcher_file_cancel);
g_clear_object(&state->launcher_file_cancel);
}
state->launcher_visible = FALSE;
gtk_widget_set_visible(state->launcher_window, FALSE);
}
static void free_launcher_action_closure(gpointer data, GClosure *closure)
{
    (void)closure;
    launcher_action_free(data);
}

static void on_launcher_action_clicked(GtkButton *btn, gpointer user_data)
{
    (void)btn;
    LauncherAction *act = (LauncherAction *)user_data;
    DockState *state = g_object_get_data(G_OBJECT(btn), "dock-state");
    if (act && act->argv)
        g_spawn_async(NULL, act->argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
    if (state)
        hide_launcher_overlay(state);
}

static void update_launcher_smart_actions(DockState *state, const char *query)
{
    if (!state || !state->launcher_actions_box)
        return;

    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(state->launcher_actions_box)) != NULL)
        gtk_box_remove(GTK_BOX(state->launcher_actions_box), child);

    GPtrArray *acts = launcher_find_smart_actions(query);
    if (!acts || acts->len == 0)
    {
        if (acts) g_ptr_array_free(acts, TRUE);
        gtk_widget_set_visible(state->launcher_actions_box, FALSE);
        return;
    }

    for (guint i = 0; i < acts->len; i++)
    {
        LauncherAction *src = g_ptr_array_index(acts, i);
        LauncherAction *copy = g_new0(LauncherAction, 1);
        copy->title = g_strdup(src->title);
        copy->subtitle = g_strdup(src->subtitle);
        copy->icon_name = g_strdup(src->icon_name);
        copy->argv = g_strdupv(src->argv);

        GtkWidget *btn = gtk_button_new();
        gtk_widget_add_css_class(btn, "launcher-math-card");
        gtk_widget_set_cursor_from_name(btn, "pointer");
        g_object_set_data(G_OBJECT(btn), "dock-state", state);

        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
        GtkWidget *ico = gtk_image_new_from_icon_name(copy->icon_name ? copy->icon_name : "preferences-system-symbolic");
        gtk_image_set_pixel_size(GTK_IMAGE(ico), 22);

        GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
        gtk_widget_set_hexpand(vbox, TRUE);
        GtkWidget *t = gtk_label_new(copy->title);
        gtk_widget_set_halign(t, GTK_ALIGN_START);
        gtk_widget_add_css_class(t, "launcher-app-label");
        GtkWidget *s = gtk_label_new(copy->subtitle);
        gtk_widget_set_halign(s, GTK_ALIGN_START);
        gtk_widget_add_css_class(s, "launcher-math-hint");
        gtk_box_append(GTK_BOX(vbox), t);
        gtk_box_append(GTK_BOX(vbox), s);

        GtkWidget *go = gtk_label_new("Open ->");
        gtk_widget_add_css_class(go, "launcher-math-hint");

        gtk_box_append(GTK_BOX(row), ico);
        gtk_box_append(GTK_BOX(row), vbox);
        gtk_box_append(GTK_BOX(row), go);
        gtk_button_set_child(GTK_BUTTON(btn), row);

        g_signal_connect_data(btn, "clicked", G_CALLBACK(on_launcher_action_clicked),
                              copy, free_launcher_action_closure, 0);
        gtk_box_append(GTK_BOX(state->launcher_actions_box), btn);
    }

    g_ptr_array_free(acts, TRUE);
    gtk_widget_set_visible(state->launcher_actions_box, TRUE);
}

static void on_launcher_math_clicked(GtkButton *btn, gpointer user_data)
{
(void)btn;
DockState *state = (DockState *)user_data;
if (!state || !state->launcher_math_result)
return;
GdkClipboard *cb = gdk_display_get_clipboard(gdk_display_get_default());
if (cb)
gdk_clipboard_set_text(cb, state->launcher_math_result);
if (state->launcher_math_label)
{
char *msg = g_strdup_printf("= %s   (Copied to clipboard!)", state->launcher_math_result);
gtk_label_set_text(GTK_LABEL(state->launcher_math_label), msg);
g_free(msg);
}
}
static void on_launcher_file_clicked(GtkButton *btn, gpointer user_data)
{
(void)btn;
LauncherFileData *lfd = (LauncherFileData *)user_data;
if (!lfd || !lfd->file_path)
return;
char *uri = g_filename_to_uri(lfd->file_path, NULL, NULL);
if (uri)
{
g_app_info_launch_default_for_uri(uri, NULL, NULL);
g_free(uri);
}
hide_launcher_overlay(lfd->state);
}
static void on_launcher_file_rclick(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data)
{
(void)gesture;
(void)n_press;
(void)x;
(void)y;
LauncherFileData *lfd = (LauncherFileData *)user_data;
if (!lfd || !lfd->file_path)
return;
char *dir = g_path_get_dirname(lfd->file_path);
if (dir)
{
const char * const argv[] = {"blurred_files", dir, NULL};
if (!g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL))
{
char *uri = g_filename_to_uri(dir, NULL, NULL);
if (uri)
{
g_app_info_launch_default_for_uri(uri, NULL, NULL);
g_free(uri);
}
}
g_free(dir);
}
hide_launcher_overlay(lfd->state);
}
static void clear_file_results(DockState *state)
{
if (!state || !state->launcher_files_list)
return;
GtkWidget *child;
while ((child = gtk_widget_get_first_child(state->launcher_files_list)) != NULL)
gtk_box_remove(GTK_BOX(state->launcher_files_list), child);
if (state->launcher_files_box)
gtk_widget_set_visible(state->launcher_files_box, FALSE);
}
static void on_grep_files_finished(GObject *source, GAsyncResult *res, gpointer user_data)
{
    DockState *state = (DockState *)user_data;
    g_autofree char *stdout_buf = NULL;
    g_autoptr(GError) err = NULL;

    if (!g_subprocess_communicate_utf8_finish(G_SUBPROCESS(source), res, &stdout_buf, NULL, &err))
        return;

    if (!state || !state->launcher_visible || !state->launcher_files_list)
        return;

    clear_file_results(state);
    if (!stdout_buf || !*stdout_buf)
        return;

    g_auto(GStrv) lines = g_strsplit(stdout_buf, "\n", 24);
    int added = 0;

    for (int i = 0; lines[i] != NULL && added < 6; i++)
    {
        const char *line = lines[i];
        if (*line == '\0')
            continue;

        /* Format: /path/to/file:line_num:matched_text */
        const char *c1 = strchr(line, ':');
        if (!c1)
            continue;
        const char *c2 = strchr(c1 + 1, ':');
        if (!c2)
            continue;

        g_autofree char *path = g_strndup(line, (gsize)(c1 - line));
        if (!g_file_test(path, G_FILE_TEST_IS_REGULAR))
            continue;

        g_autofree char *line_num = g_strndup(c1 + 1, (gsize)(c2 - (c1 + 1)));
        g_autofree char *snippet = g_strstrip(g_strdup(c2 + 1));
        g_autofree char *base = g_path_get_basename(path);
        g_autofree char *title = g_strdup_printf("%s:%s", base, line_num);

        GtkWidget *btn = gtk_button_new();
        gtk_widget_add_css_class(btn, "launcher-file-btn");
        gtk_widget_set_cursor_from_name(btn, "pointer");

        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        GtkWidget *ico = gtk_image_new_from_icon_name("edit-find-symbolic");
        gtk_image_set_pixel_size(GTK_IMAGE(ico), 18);

        GtkWidget *name_lbl = gtk_label_new(title);
        gtk_label_set_ellipsize(GTK_LABEL(name_lbl), PANGO_ELLIPSIZE_MIDDLE);
        gtk_label_set_max_width_chars(GTK_LABEL(name_lbl), 26);

        GtkWidget *snip_lbl = gtk_label_new(snippet);
        gtk_widget_add_css_class(snip_lbl, "launcher-file-path");
        gtk_widget_set_hexpand(snip_lbl, TRUE);
        gtk_widget_set_halign(snip_lbl, GTK_ALIGN_END);
        gtk_label_set_ellipsize(GTK_LABEL(snip_lbl), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(snip_lbl), 42);

        gtk_box_append(GTK_BOX(row), ico);
        gtk_box_append(GTK_BOX(row), name_lbl);
        gtk_box_append(GTK_BOX(row), snip_lbl);
        gtk_button_set_child(GTK_BUTTON(btn), row);

        LauncherFileData *lfd = g_new0(LauncherFileData, 1);
        lfd->state = state;
        lfd->file_path = g_strdup(path);

        GtkGesture *rclick = gtk_gesture_click_new();
        gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rclick), GDK_BUTTON_SECONDARY);
        g_signal_connect(rclick, "pressed", G_CALLBACK(on_launcher_file_rclick), lfd);
        gtk_widget_add_controller(btn, GTK_EVENT_CONTROLLER(rclick));

        g_signal_connect_data(btn, "clicked", G_CALLBACK(on_launcher_file_clicked),
                              lfd, free_launcher_file_data, 0);

        gtk_box_append(GTK_BOX(state->launcher_files_list), btn);
        added++;
    }

    if (added > 0 && state->launcher_files_box)
        gtk_widget_set_visible(state->launcher_files_box, TRUE);
}

static void on_find_files_finished(GObject *source, GAsyncResult *res, gpointer user_data)
{
DockState *state = (DockState *)user_data;
g_autofree char *stdout_buf = NULL;
g_autoptr(GError) err = NULL;
if (!g_subprocess_communicate_utf8_finish(G_SUBPROCESS(source), res, &stdout_buf, NULL, &err))
return;
if (!state || !state->launcher_visible || !state->launcher_files_list)
return;
clear_file_results(state);
if (!stdout_buf || !*stdout_buf)
return;
const char *home = g_get_home_dir();
size_t home_len = home ? strlen(home) : 0;
const char *cur_q = state->launcher_search ? gtk_editable_get_text(GTK_EDITABLE(state->launcher_search)) : "";
g_auto(GStrv) lines = g_strsplit(stdout_buf, "\n", 400);

typedef struct { const char *path; int score; } ScoredFile;
GArray *f_arr = g_array_new(FALSE, FALSE, sizeof(ScoredFile));
for (int i = 0; lines[i] != NULL; i++)
{
    const char *p = lines[i];
    if (*p == '\0')
        continue;
    g_autofree char *b = g_path_get_basename(p);
    g_auto(GStrv) is_nl = launcher_build_nl_find_argv(cur_q, home);
    int sc = 0;
    if (is_nl)
    {
        g_autoptr(GFile) gf = g_file_new_for_path(p);
        g_autoptr(GFileInfo) fi = g_file_query_info(gf, G_FILE_ATTRIBUTE_TIME_MODIFIED, G_FILE_QUERY_INFO_NONE, NULL, NULL);
        guint64 mt = fi ? g_file_info_get_attribute_uint64(fi, G_FILE_ATTRIBUTE_TIME_MODIFIED) : 0;
        sc = (int)(mt % 1000000000ULL) + 1;
    }
    else
    {
        sc = launcher_fuzzy_score(cur_q, b);
    }
    if (sc > 0)
    {
        ScoredFile sf = {p, sc};
        g_array_append_val(f_arr, sf);
    }
}
for (guint a = 0; a < f_arr->len; a++)
{
    for (guint b = a + 1; b < f_arr->len; b++)
    {
        if (g_array_index(f_arr, ScoredFile, b).score > g_array_index(f_arr, ScoredFile, a).score)
        {
            ScoredFile tmp = g_array_index(f_arr, ScoredFile, a);
            g_array_index(f_arr, ScoredFile, a) = g_array_index(f_arr, ScoredFile, b);
            g_array_index(f_arr, ScoredFile, b) = tmp;
        }
    }
}

int added = 0;
for (guint i = 0; i < f_arr->len && added < 6; i++)
{
    const char *path = g_array_index(f_arr, ScoredFile, i).path;
    if (!g_file_test(path, G_FILE_TEST_EXISTS))
        continue;
    g_autofree char *base = g_path_get_basename(path);
g_autofree char *dir = g_path_get_dirname(path);
g_autofree char *disp_dir = NULL;
if (home && home_len > 0 && g_str_has_prefix(dir, home))
disp_dir = g_strdup_printf("~%s", dir + home_len);
else
disp_dir = g_strdup(dir);
GtkWidget *btn = gtk_button_new();
gtk_widget_add_css_class(btn, "launcher-file-btn");
gtk_widget_set_cursor_from_name(btn, "pointer");
GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
gboolean is_dir = g_file_test(path, G_FILE_TEST_IS_DIR);
GtkWidget *ico = gtk_image_new_from_icon_name(is_dir ? "folder-symbolic" : "text-x-generic-symbolic");
gtk_image_set_pixel_size(GTK_IMAGE(ico), 18);
GtkWidget *name_lbl = gtk_label_new(base);
gtk_label_set_ellipsize(GTK_LABEL(name_lbl), PANGO_ELLIPSIZE_MIDDLE);
gtk_label_set_max_width_chars(GTK_LABEL(name_lbl), 28);
GtkWidget *path_lbl = gtk_label_new(disp_dir);
gtk_widget_add_css_class(path_lbl, "launcher-file-path");
gtk_widget_set_hexpand(path_lbl, TRUE);
gtk_widget_set_halign(path_lbl, GTK_ALIGN_END);
gtk_label_set_ellipsize(GTK_LABEL(path_lbl), PANGO_ELLIPSIZE_START);
gtk_label_set_max_width_chars(GTK_LABEL(path_lbl), 34);
gtk_box_append(GTK_BOX(row), ico);
gtk_box_append(GTK_BOX(row), name_lbl);
gtk_box_append(GTK_BOX(row), path_lbl);
gtk_button_set_child(GTK_BUTTON(btn), row);
LauncherFileData *lfd = g_new0(LauncherFileData, 1);
lfd->state = state;
lfd->file_path = g_strdup(path);
GtkGesture *rclick = gtk_gesture_click_new();
gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rclick), GDK_BUTTON_SECONDARY);
g_signal_connect(rclick, "pressed", G_CALLBACK(on_launcher_file_rclick), lfd);
gtk_widget_add_controller(btn, GTK_EVENT_CONTROLLER(rclick));
g_signal_connect_data(btn, "clicked", G_CALLBACK(on_launcher_file_clicked),
lfd, free_launcher_file_data, 0);
gtk_box_append(GTK_BOX(state->launcher_files_list), btn);
added++;
}
g_array_free(f_arr, TRUE);
if (added > 0 && state->launcher_files_box)
gtk_widget_set_visible(state->launcher_files_box, TRUE);
}
static void append_launcher_file_row(DockState *state, const char *path, const char *custom_subtitle)
{
    const char *home = g_get_home_dir();
    size_t home_len = home ? strlen(home) : 0;
    g_autofree char *base = g_path_get_basename(path);
    g_autofree char *dir = g_path_get_dirname(path);
    g_autofree char *disp_dir = NULL;
    if (custom_subtitle)
        disp_dir = g_strdup(custom_subtitle);
    else if (home && home_len > 0 && g_str_has_prefix(dir, home))
        disp_dir = g_strdup_printf("~%s", dir + home_len);
    else
        disp_dir = g_strdup(dir);

    GtkWidget *btn = gtk_button_new();
    gtk_widget_add_css_class(btn, "launcher-file-btn");
    gtk_widget_set_cursor_from_name(btn, "pointer");

    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    gboolean is_dir = g_file_test(path, G_FILE_TEST_IS_DIR);
    GtkWidget *ico = gtk_image_new_from_icon_name(is_dir ? "folder-symbolic" : "text-x-generic-symbolic");
    gtk_image_set_pixel_size(GTK_IMAGE(ico), 18);

    GtkWidget *name_lbl = gtk_label_new(base);
    gtk_label_set_ellipsize(GTK_LABEL(name_lbl), PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(name_lbl), 28);

    GtkWidget *path_lbl = gtk_label_new(disp_dir);
    gtk_widget_add_css_class(path_lbl, "launcher-file-path");
    gtk_widget_set_hexpand(path_lbl, TRUE);
    gtk_widget_set_halign(path_lbl, GTK_ALIGN_END);
    gtk_label_set_ellipsize(GTK_LABEL(path_lbl), PANGO_ELLIPSIZE_START);
    gtk_label_set_max_width_chars(GTK_LABEL(path_lbl), 38);

    gtk_box_append(GTK_BOX(row), ico);
    gtk_box_append(GTK_BOX(row), name_lbl);
    gtk_box_append(GTK_BOX(row), path_lbl);
    gtk_button_set_child(GTK_BUTTON(btn), row);

    LauncherFileData *lfd = g_new0(LauncherFileData, 1);
    lfd->state = state;
    lfd->file_path = g_strdup(path);

    GtkGesture *rclick = gtk_gesture_click_new();
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rclick), GDK_BUTTON_SECONDARY);
    g_signal_connect(rclick, "pressed", G_CALLBACK(on_launcher_file_rclick), lfd);
    gtk_widget_add_controller(btn, GTK_EVENT_CONTROLLER(rclick));

    g_signal_connect_data(btn, "clicked", G_CALLBACK(on_launcher_file_clicked),
                          lfd, free_launcher_file_data, 0);

    gtk_box_append(GTK_BOX(state->launcher_files_list), btn);
}

static void start_async_file_search(DockState *state, const char *query)
{
if (state->launcher_file_cancel)
{
g_cancellable_cancel(state->launcher_file_cancel);
g_clear_object(&state->launcher_file_cancel);
}
if (!query || g_utf8_strlen(query, -1) < 2)
{
clear_file_results(state);
return;
}
const char *home = g_get_home_dir();
if (!home)
return;
g_autofree char *clean_q = g_strstrip(g_strdup(query));

/* Support "?pattern" or "grep pattern" for fast full-text file content search */
const char *grep_term = NULL;
if (clean_q[0] == '?')
    grep_term = clean_q + 1;
else if (g_str_has_prefix(clean_q, "grep "))
    grep_term = clean_q + 5;

if (grep_term)
{
    while (*grep_term == ' ')
        grep_term++;
    if (strlen(grep_term) < 2)
    {
        clear_file_results(state);
        return;
    }
    const char * const g_argv[] = {
        "grep", "-rnI", "-m", "1",
        "--exclude-dir=.*",
        "--exclude-dir=build",
        "--exclude-dir=node_modules",
        "--", grep_term, home,
        NULL
    };
    g_autoptr(GError) g_err = NULL;
    GSubprocess *g_proc = g_subprocess_newv(g_argv, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, &g_err);
    if (!g_proc)
        return;
    state->launcher_file_cancel = g_cancellable_new();
    g_subprocess_communicate_utf8_async(g_proc, NULL, state->launcher_file_cancel, on_grep_files_finished, state);
    g_object_unref(g_proc);
    return;
}
/* 1. "Where is <app> installed?" -> show executable & .desktop install paths immediately */
g_autoptr(GPtrArray) inst_paths = launcher_find_install_locations(clean_q);
if (inst_paths && inst_paths->len > 0)
{
    clear_file_results(state);
    for (guint i = 0; i < inst_paths->len && i < 6; i++)
    {
        const char *ip = g_ptr_array_index(inst_paths, i);
        append_launcher_file_row(state, ip, ip);
    }
    if (state->launcher_files_box)
        gtk_widget_set_visible(state->launcher_files_box, TRUE);
    return;
}

/* 2. "Open last libre office file" / "recent pdf" -> GtkRecentManager history */
g_autoptr(GPtrArray) rec_paths = launcher_find_recent_files(clean_q);
if (rec_paths && rec_paths->len > 0)
{
    clear_file_results(state);
    for (guint i = 0; i < rec_paths->len && i < 6; i++)
        append_launcher_file_row(state, g_ptr_array_index(rec_paths, i), NULL);
    if (state->launcher_files_box)
        gtk_widget_set_visible(state->launcher_files_box, TRUE);
    return;
}

/* 3. Natural-language file intent ("find me a screenshot from yesterday", "pdfs today", etc.) */
g_auto(GStrv) nl_argv = launcher_build_nl_find_argv(clean_q, home);
if (nl_argv)
{
    g_autoptr(GError) nl_err = NULL;
    GSubprocess *nl_proc = g_subprocess_newv((const char * const *)nl_argv,
                                             G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE,
                                             &nl_err);
    if (nl_proc)
    {
        state->launcher_file_cancel = g_cancellable_new();
        g_subprocess_communicate_utf8_async(nl_proc, NULL, state->launcher_file_cancel, on_find_files_finished, state);
        g_object_unref(nl_proc);
    }
    return;
}

g_autofree char *kw_q = launcher_extract_keywords(clean_q);
char pfx[3] = {0};
int pi = 0;
for (const char *s = kw_q; *s && pi < 2; s++)
{
    if (g_ascii_isalnum(*s))
        pfx[pi++] = *s;
}
g_autofree char *pattern = (pi > 0) ? g_strdup_printf("*%s*", pfx) : g_strdup("*");
const char * const argv[] = {
"find", home,
"-maxdepth", "4",
"-not", "-path", "*/.*",
"-iname", pattern,
NULL
};
g_autoptr(GError) err = NULL;
GSubprocess *proc = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, &err);
if (!proc)
return;
state->launcher_file_cancel = g_cancellable_new();
g_subprocess_communicate_utf8_async(proc, NULL, state->launcher_file_cancel, on_find_files_finished, state);
g_object_unref(proc);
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
static void rebuild_launcher_favorites(DockState *state);
static void on_launcher_app_rclick(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data);

static char *active_fav_drag_id = NULL;

static gboolean clear_fav_shift_cb(gpointer user_data)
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

static void animate_fav_card_shift(GtkWidget *w, gboolean from_prev)
{
    if (!w || !GTK_IS_WIDGET(w))
        return;
    gtk_widget_remove_css_class(w, "dock-shift-from-prev");
    gtk_widget_remove_css_class(w, "dock-shift-from-next");
    gtk_widget_add_css_class(w, from_prev ? "dock-shift-from-prev" : "dock-shift-from-next");
    g_timeout_add(20, clear_fav_shift_cb, g_object_ref(w));
}

static GtkWidget *find_fav_card_widget(DockState *state, const char *app_id)
{
    if (!state || !state->launcher_fav_box || !app_id)
        return NULL;
    for (GtkWidget *c = gtk_widget_get_first_child(state->launcher_fav_box);
         c != NULL;
         c = gtk_widget_get_next_sibling(c))
    {
        const char *cid = g_object_get_data(G_OBJECT(c), "fav-app-id");
        if (cid && app_id_matches(cid, app_id))
            return c;
    }
    return NULL;
}

static void on_launcher_fav_menu_clicked(GtkButton *btn, gpointer user_data)
{
    LauncherItemData *lid = (LauncherItemData *)user_data;
    GtkWidget *popover = gtk_widget_get_ancestor(GTK_WIDGET(btn), GTK_TYPE_POPOVER);
    if (popover)
        gtk_popover_popdown(GTK_POPOVER(popover));

    if (is_app_favorite(lid->state, lid->app_id))
        remove_app_from_favorites(lid->state, lid->app_id);
    else
        add_app_to_favorites(lid->state, lid->app_id);

    rebuild_launcher_favorites(lid->state);
}

static GdkContentProvider *on_launcher_drag_prepare(GtkDragSource *src, double x, double y, gpointer user_data)
{
    (void)src; (void)x; (void)y;
    LauncherItemData *lid = (LauncherItemData *)user_data;
    if (!lid || !lid->app_id)
        return NULL;
    return gdk_content_provider_new_typed(G_TYPE_STRING, lid->app_id);
}

static void on_launcher_drag_begin(GtkDragSource *source, GdkDrag *drag, gpointer user_data)
{
    (void)drag;
    LauncherItemData *lid = (LauncherItemData *)user_data;
    if (!lid || !lid->app_id)
        return;

    g_free(active_fav_drag_id);
    active_fav_drag_id = g_strdup(lid->app_id);

    GtkWidget *btn = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(source));
    if (btn)
        gtk_widget_add_css_class(btn, "dock-dragging-source");

    GtkIconTheme *theme = gtk_icon_theme_get_for_display(gdk_display_get_default());
    GDesktopAppInfo *dai = resolve_desktop_app_info(lid->app_id);
    GIcon *gicon = dai ? g_app_info_get_icon(G_APP_INFO(dai)) : NULL;
    int scale = btn ? gtk_widget_get_scale_factor(btn) : 1;
    int px = 48;

    GtkIconPaintable *paintable = NULL;
    if (gicon)
        paintable = gtk_icon_theme_lookup_by_gicon(theme, gicon, px, scale, GTK_TEXT_DIR_NONE, 0);
    if (!paintable)
        paintable = gtk_icon_theme_lookup_icon(theme, "application-x-executable", NULL, px, scale, GTK_TEXT_DIR_NONE, 0);
    if (paintable)
    {
        gtk_drag_source_set_icon(source, GDK_PAINTABLE(paintable), px / 2, px / 2);
        g_object_unref(paintable);
    }
    if (dai)
        g_object_unref(dai);
}

static gboolean deferred_fav_drag_end_cb(gpointer user_data)
{
    DockState *state = (DockState *)user_data;
    if (state && state->launcher_fav_box && GTK_IS_BOX(state->launcher_fav_box))
        rebuild_launcher_favorites(state);
    return G_SOURCE_REMOVE;
}

static void on_launcher_drag_end(GtkDragSource *source, GdkDrag *drag, gboolean delete_data, gpointer user_data)
{
    (void)drag; (void)delete_data;
    LauncherItemData *lid = (LauncherItemData *)user_data;
    GtkWidget *btn = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(source));
    if (btn && GTK_IS_WIDGET(btn))
        gtk_widget_remove_css_class(btn, "dock-dragging-source");
    g_clear_pointer(&active_fav_drag_id, g_free);
    if (lid && lid->state)
        g_idle_add(deferred_fav_drag_end_cb, lid->state);
}

static gboolean on_fav_shelf_drop(GtkDropTarget *dt, const GValue *val, double x, double y, gpointer user_data)
{
    (void)dt; (void)x; (void)y;
    DockState *state = (DockState *)user_data;
    if (!G_VALUE_HOLDS_STRING(val))
        return FALSE;
    const char *src_id = g_value_get_string(val);
    if (!src_id || *src_id == '\0')
        return FALSE;

    if (!is_app_favorite(state, src_id))
    {
        add_app_to_favorites(state, src_id);
        rebuild_launcher_favorites(state);
    }
    return TRUE;
}

static GdkDragAction on_fav_shelf_enter(GtkDropTarget *dt, double x, double y, gpointer user_data)
{
    (void)dt; (void)x; (void)y;
    GtkWidget *shelf = GTK_WIDGET(user_data);
    gtk_widget_add_css_class(shelf, "drop-hover");
    return GDK_ACTION_MOVE;
}

static void on_fav_shelf_leave(GtkDropTarget *dt, gpointer user_data)
{
    (void)dt;
    GtkWidget *shelf = GTK_WIDGET(user_data);
    gtk_widget_remove_css_class(shelf, "drop-hover");
}

static GdkDragAction on_fav_card_motion(GtkDropTarget *dt, double x, double y, gpointer user_data)
{
    (void)y;
    LauncherItemData *dest = (LauncherItemData *)user_data;
    if (!dest || !active_fav_drag_id)
        return 0;

    if (app_id_matches(active_fav_drag_id, dest->app_id))
        return GDK_ACTION_MOVE;

    GtkWidget *dest_btn = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(dt));
    int w = dest_btn ? gtk_widget_get_width(dest_btn) : 108;
    gboolean place_after = (x >= (double)w * 0.5);

    GtkWidget *src_btn = find_fav_card_widget(dest->state, active_fav_drag_id);
    if (!src_btn)
        return GDK_ACTION_MOVE;

    GtkWidget *prev_sib = gtk_widget_get_prev_sibling(dest_btn);
    GtkWidget *next_sib = gtk_widget_get_next_sibling(dest_btn);
    if ((!place_after && prev_sib == src_btn) || (place_after && next_sib == src_btn))
        return GDK_ACTION_MOVE;

    move_favorite_app_before_or_after(dest->state, active_fav_drag_id, dest->app_id, place_after);

    if (place_after)
    {
        gtk_box_reorder_child_after(GTK_BOX(dest->state->launcher_fav_box), src_btn, dest_btn);
        animate_fav_card_shift(dest_btn, FALSE);
    }
    else
    {
        GtkWidget *before_dest = gtk_widget_get_prev_sibling(dest_btn);
        gtk_box_reorder_child_after(GTK_BOX(dest->state->launcher_fav_box), src_btn, before_dest);
        animate_fav_card_shift(dest_btn, TRUE);
    }

    return GDK_ACTION_MOVE;
}

static gboolean on_fav_card_drop(GtkDropTarget *dt, const GValue *val, double x, double y, gpointer user_data)
{
    (void)dt; (void)x; (void)y;
    LauncherItemData *dest = (LauncherItemData *)user_data;
    if (!dest || !G_VALUE_HOLDS_STRING(val))
        return FALSE;
    const char *src_id = g_value_get_string(val);
    if (!src_id || *src_id == '\0')
        return FALSE;

    if (!is_app_favorite(dest->state, src_id))
    {
        add_app_to_favorites(dest->state, src_id);
        move_favorite_app_before_or_after(dest->state, src_id, dest->app_id, FALSE);
        rebuild_launcher_favorites(dest->state);
    }
    else
    {
        save_dock_settings(dest->state);
    }
    return TRUE;
}

static GtkWidget *create_launcher_app_card(DockState *state, GAppInfo *ai, gboolean is_fav_card)
{
    const char *name = g_app_info_get_display_name(ai);
    const char *id = g_app_info_get_id(ai);

    GtkWidget *btn = gtk_button_new();
    gtk_widget_add_css_class(btn, "launcher-app-btn");
    gtk_widget_set_size_request(btn, is_fav_card ? 108 : 118, is_fav_card ? 94 : 108);
    gtk_widget_set_valign(btn, GTK_ALIGN_START);

    if (is_fav_card)
    {
        g_object_set_data_full(G_OBJECT(btn), "fav-app-id", g_strdup(id), g_free);
        if (active_fav_drag_id && app_id_matches(active_fav_drag_id, id))
            gtk_widget_add_css_class(btn, "dock-dragging-source");
    }

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, is_fav_card ? 6 : 8);
    gtk_widget_set_halign(vbox, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(vbox, GTK_ALIGN_CENTER);

    GIcon *gicon = g_app_info_get_icon(ai);
    GtkWidget *icon = gicon
                          ? gtk_image_new_from_gicon(gicon)
                          : gtk_image_new_from_icon_name("application-x-executable");
    gtk_image_set_pixel_size(GTK_IMAGE(icon), is_fav_card ? 40 : 48);

    GtkWidget *lbl = gtk_label_new(name);
    gtk_widget_add_css_class(lbl, "launcher-app-label");
    gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_END);
    gtk_label_set_max_width_chars(GTK_LABEL(lbl), 12);

    gtk_box_append(GTK_BOX(vbox), icon);
    gtk_box_append(GTK_BOX(vbox), lbl);
    gtk_button_set_child(GTK_BUTTON(btn), vbox);

    LauncherItemData *lid = g_new0(LauncherItemData, 1);
    lid->state = state;
    lid->app_id = g_strdup(id);

    GtkDragSource *dsrc = gtk_drag_source_new();
    gtk_drag_source_set_actions(dsrc, GDK_ACTION_COPY | GDK_ACTION_MOVE);
    g_signal_connect(dsrc, "prepare", G_CALLBACK(on_launcher_drag_prepare), lid);
    g_signal_connect(dsrc, "drag-begin", G_CALLBACK(on_launcher_drag_begin), lid);
    g_signal_connect(dsrc, "drag-end", G_CALLBACK(on_launcher_drag_end), lid);
    gtk_widget_add_controller(btn, GTK_EVENT_CONTROLLER(dsrc));

    if (is_fav_card)
    {

GtkDropTarget *cdrop = gtk_drop_target_new(G_TYPE_STRING, GDK_ACTION_COPY | GDK_ACTION_MOVE);
g_signal_connect(cdrop, "motion", G_CALLBACK(on_fav_card_motion), lid);
g_signal_connect(cdrop, "drop", G_CALLBACK(on_fav_card_drop), lid);
gtk_widget_add_controller(btn, GTK_EVENT_CONTROLLER(cdrop));
}
GtkGesture *rclick = gtk_gesture_click_new();
gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(rclick), GDK_BUTTON_SECONDARY);
g_signal_connect(rclick, "pressed", G_CALLBACK(on_launcher_app_rclick), lid);
gtk_widget_add_controller(btn, GTK_EVENT_CONTROLLER(rclick));
g_signal_connect_data(btn, "clicked", G_CALLBACK(on_launcher_app_clicked),
lid, free_launcher_item_data, 0);
return btn;
}
static void rebuild_launcher_favorites(DockState *state)
{
if (!state || !state->launcher_fav_box)
return;
GtkWidget *child;
while ((child = gtk_widget_get_first_child(state->launcher_fav_box)) != NULL)
gtk_box_remove(GTK_BOX(state->launcher_fav_box), child);
guint count = 0;
for (GList *l = state->favorite_app_ids; l != NULL; l = l->next)
{
const char *fav_id = (const char *)l->data;
GDesktopAppInfo *dai = resolve_desktop_app_info(fav_id);
if (!dai)
continue;
GtkWidget *card = create_launcher_app_card(state, G_APP_INFO(dai), TRUE);
gtk_box_append(GTK_BOX(state->launcher_fav_box), card);
g_object_unref(dai);
count++;
}
if (count == 0)
{
GtkWidget *hint = gtk_label_new("Favorites  •  Drag apps here or right-click -> Add to Favorites");
gtk_widget_add_css_class(hint, "launcher-favorites-empty");
gtk_widget_set_hexpand(hint, TRUE);
gtk_widget_set_halign(hint, GTK_ALIGN_CENTER);
gtk_box_append(GTK_BOX(state->launcher_fav_box), hint);
}
}
static void on_launcher_app_rclick(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user_data);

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
const char *fav_lbl = is_app_favorite(lid->state, lid->app_id) ? "Remove from Favorites" : "Add to Favorites";
GtkWidget *fav_btn = gtk_button_new_with_label(fav_lbl);
gtk_widget_add_css_class(fav_btn, "dock-menu-btn");
g_signal_connect(fav_btn, "clicked", G_CALLBACK(on_launcher_fav_menu_clicked), lid);

gtk_box_append(GTK_BOX(box), fav_btn);
gtk_box_append(GTK_BOX(box), pin_btn);
gtk_popover_set_child(GTK_POPOVER(popover), box);
gtk_popover_popup(GTK_POPOVER(popover));
}
typedef struct {
    GAppInfo *ai;
    int score;
} ScoredApp;

static gint compare_scored_apps(gconstpointer a, gconstpointer b)
{
    const ScoredApp *sa = (const ScoredApp *)a;
    const ScoredApp *sb = (const ScoredApp *)b;
    if (sa->score != sb->score)
        return (sb->score - sa->score);
    const char *na = g_app_info_get_display_name(sa->ai);
    const char *nb = g_app_info_get_display_name(sb->ai);
    return g_utf8_collate(na ? na : "", nb ? nb : "");
}

static void populate_launcher_grid(DockState *state, const char *filter_query)
{
GtkWidget *child;
while ((child = gtk_widget_get_first_child(state->launcher_flowbox)) != NULL)
{
gtk_flow_box_remove(GTK_FLOW_BOX(state->launcher_flowbox), child);
}
update_launcher_smart_actions(state, filter_query);
/* 1. Check inline math evaluation */
char math_buf[64];
gboolean is_math = launcher_eval_math(filter_query, math_buf, sizeof(math_buf));
g_free(state->launcher_math_result);
state->launcher_math_result = is_math ? g_strdup(math_buf) : NULL;
if (state->launcher_math_btn)
{
gtk_widget_set_visible(state->launcher_math_btn, is_math);
if (is_math && state->launcher_math_label)
{
char *mlbl = g_strdup_printf("= %s", math_buf);
gtk_label_set_text(GTK_LABEL(state->launcher_math_label), mlbl);
g_free(mlbl);
}
}
/* 2. Filter & relevance-rank installed applications (lazy subsequence + typo-tolerant) */
gboolean has_query = (filter_query && *filter_query != '\0');
if (state->launcher_fav_section)
    gtk_widget_set_visible(state->launcher_fav_section, !has_query);
GList *apps = g_app_info_get_all();
GArray *scored = g_array_new(FALSE, FALSE, sizeof(ScoredApp));
for (GList *l = apps; l != NULL; l = l->next)
{
GAppInfo *ai = G_APP_INFO(l->data);
if (!g_app_info_should_show(ai))
continue;
const char *name = g_app_info_get_display_name(ai);
const char *id = g_app_info_get_id(ai);
if (!name || !id)
continue;
int score = 1;
if (has_query)
{
int s_name = launcher_fuzzy_score(filter_query, name);
const char *desc = g_app_info_get_description(ai);
int s_desc = desc ? (launcher_fuzzy_score(filter_query, desc) / 2) : 0;
score = MAX(s_name, s_desc);
if (score <= 0)
continue;
}
ScoredApp sa = {ai, score};
g_array_append_val(scored, sa);
}
g_array_sort(scored, compare_scored_apps);
for (guint idx = 0; idx < scored->len; idx++)
{
GAppInfo *ai = g_array_index(scored, ScoredApp, idx).ai;
GtkWidget *btn = create_launcher_app_card(state, ai, FALSE);
gtk_flow_box_append(GTK_FLOW_BOX(state->launcher_flowbox), btn);
}
g_array_free(scored, TRUE);
g_list_free_full(apps, g_object_unref);
reset_launcher_scroll_to_top(state);
/* 3. Kick off asynchronous system file search when not pure math */
if (!is_math)
start_async_file_search(state, filter_query);
else
clear_file_results(state);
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
if (state->launcher_actions_box && gtk_widget_get_visible(state->launcher_actions_box))
{
    GtkWidget *first_act = gtk_widget_get_first_child(state->launcher_actions_box);
    if (first_act && GTK_IS_BUTTON(first_act))
    {
        gtk_widget_activate(first_act);
        return;
    }
}
if (state->launcher_math_result && state->launcher_math_btn)
{
gtk_widget_activate(state->launcher_math_btn);
return;
}
GtkFlowBoxChild *first = gtk_flow_box_get_child_at_index(GTK_FLOW_BOX(state->launcher_flowbox), 0);
if (first)
{
GtkWidget *btn = gtk_flow_box_child_get_child(first);
if (btn && GTK_IS_BUTTON(btn))
{
gtk_widget_activate(btn);
return;
}
}
if (state->launcher_files_list)
{
GtkWidget *first_file = gtk_widget_get_first_child(state->launcher_files_list);
if (first_file && GTK_IS_BUTTON(first_file))
gtk_widget_activate(first_file);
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
gtk_widget_set_size_request(card_overlay, 860, 600);
gtk_widget_set_halign(card_overlay, GTK_ALIGN_CENTER);
gtk_widget_set_valign(card_overlay, GTK_ALIGN_CENTER);
GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
gtk_widget_add_css_class(card, "launcher-squircle-card");
gtk_overlay_set_child(GTK_OVERLAY(card_overlay), card);
GtkWidget *bg_canvas = gtk_drawing_area_new();
gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(bg_canvas), on_draw_launcher_squircle, NULL, NULL);
blurred_theme_register_canvas(bg_canvas);
gtk_widget_set_can_target(bg_canvas, FALSE);
gtk_overlay_add_overlay(GTK_OVERLAY(card_overlay), bg_canvas);
gtk_widget_insert_before(bg_canvas, card_overlay, card);
/* Wider Smart Search Bar (Apps, Files & Math) */
GtkWidget *search = gtk_search_entry_new();
gtk_widget_add_css_class(search, "launcher-search-entry");
gtk_widget_set_size_request(search, 640, 42);
gtk_widget_set_halign(search, GTK_ALIGN_CENTER);
gtk_search_entry_set_placeholder_text(GTK_SEARCH_ENTRY(search), "Search apps, files, ?grep content, or math...");
state->launcher_search = search;
g_signal_connect(search, "search-changed", G_CALLBACK(on_launcher_search_changed), state);
g_signal_connect(search, "activate", G_CALLBACK(on_launcher_search_activate), state);
/* Inline Calculator Result Pill (Hidden unless valid math expression is entered) */
GtkWidget *math_btn = gtk_button_new();
gtk_widget_add_css_class(math_btn, "launcher-math-card");
gtk_widget_set_size_request(math_btn, 640, -1);
gtk_widget_set_halign(math_btn, GTK_ALIGN_CENTER);
gtk_widget_set_visible(math_btn, FALSE);
gtk_widget_set_cursor_from_name(math_btn, "pointer");
GtkWidget *math_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
GtkWidget *math_ico = gtk_image_new_from_icon_name("accessories-calculator-symbolic");
gtk_image_set_pixel_size(GTK_IMAGE(math_ico), 22);
GtkWidget *math_val = gtk_label_new("= 0");
gtk_widget_add_css_class(math_val, "launcher-math-value");
gtk_widget_set_hexpand(math_val, TRUE);
gtk_widget_set_halign(math_val, GTK_ALIGN_START);
GtkWidget *math_hint = gtk_label_new("Click or press Enter to copy");
gtk_widget_add_css_class(math_hint, "launcher-math-hint");
gtk_box_append(GTK_BOX(math_row), math_ico);
gtk_box_append(GTK_BOX(math_row), math_val);
gtk_box_append(GTK_BOX(math_row), math_hint);
gtk_button_set_child(GTK_BUTTON(math_btn), math_row);
g_signal_connect(math_btn, "clicked", G_CALLBACK(on_launcher_math_clicked), state);
state->launcher_math_btn = math_btn;
state->launcher_math_label = math_val;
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
/* System File Search Results Box (Hidden until query matches files in $HOME) */
GtkWidget *files_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
gtk_widget_set_size_request(files_box, 640, -1);
gtk_widget_set_halign(files_box, GTK_ALIGN_CENTER);
gtk_widget_set_visible(files_box, FALSE);
GtkWidget *files_hdr = gtk_label_new("FILES  (Click to open  •  Right-click to reveal folder)");
gtk_widget_set_halign(files_hdr, GTK_ALIGN_START);
gtk_widget_add_css_class(files_hdr, "launcher-section-title");
GtkWidget *files_list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
gtk_box_append(GTK_BOX(files_box), files_hdr);
gtk_box_append(GTK_BOX(files_box), files_list);
state->launcher_files_box = files_box;
state->launcher_files_list = files_list;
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
GtkWidget *actions_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
gtk_widget_set_size_request(actions_box, 640, -1);
gtk_widget_set_halign(actions_box, GTK_ALIGN_CENTER);
gtk_widget_set_visible(actions_box, FALSE);
state->launcher_actions_box = actions_box;
GtkWidget *fav_section = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
gtk_widget_set_halign(fav_section, GTK_ALIGN_FILL);

GtkWidget *fav_shelf = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
gtk_widget_add_css_class(fav_shelf, "launcher-favorites-shelf");
gtk_widget_set_halign(fav_shelf, GTK_ALIGN_CENTER);

GtkDropTarget *shelf_drop = gtk_drop_target_new(G_TYPE_STRING, GDK_ACTION_COPY | GDK_ACTION_MOVE);
g_signal_connect(shelf_drop, "drop", G_CALLBACK(on_fav_shelf_drop), state);

g_signal_connect(shelf_drop, "enter", G_CALLBACK(on_fav_shelf_enter), fav_shelf);
g_signal_connect(shelf_drop, "leave", G_CALLBACK(on_fav_shelf_leave), fav_shelf);
gtk_widget_add_controller(fav_shelf, GTK_EVENT_CONTROLLER(shelf_drop));
GtkWidget *fav_sep = gtk_separator_new(GTK_ORIENTATION_HORIZONTAL);
gtk_widget_add_css_class(fav_sep, "launcher-favorites-sep");
gtk_box_append(GTK_BOX(fav_section), fav_shelf);
gtk_box_append(GTK_BOX(fav_section), fav_sep);
state->launcher_fav_section = fav_section;
state->launcher_fav_box = fav_shelf;
rebuild_launcher_favorites(state);
gtk_box_append(GTK_BOX(card), search);
gtk_box_append(GTK_BOX(card), actions_box);
gtk_box_append(GTK_BOX(card), math_btn);
gtk_box_append(GTK_BOX(card), fav_section);
gtk_box_append(GTK_BOX(card), fade_wrap);
gtk_box_append(GTK_BOX(card), files_box);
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
rebuild_launcher_favorites(state);
        populate_launcher_grid(state, NULL);
reset_launcher_scroll_to_top(state);
gtk_window_present(GTK_WINDOW(state->launcher_window));
gtk_widget_grab_focus(state->launcher_search);
}
}
