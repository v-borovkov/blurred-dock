#include "../src/dock.h"
#include <glib/gstdio.h>
#include <string.h>

static char *temp_config_dir = NULL;

static void setup_isolated_config(void)
{
    if (!temp_config_dir)
    {
        temp_config_dir = g_dir_make_tmp("blurred-dock-test-XXXXXX", NULL);
        g_assert_nonnull(temp_config_dir);
        g_setenv("XDG_CONFIG_HOME", temp_config_dir, TRUE);
        g_reload_user_special_dirs_cache();
    }

    char *cfg_file = g_build_filename(g_get_user_config_dir(), "blurred_dock", "dock.ini", NULL);
    g_unlink(cfg_file);
    g_free(cfg_file);
}

static void teardown_isolated_config(void)
{
    if (temp_config_dir)
    {
        char *cfg_file = g_build_filename(g_get_user_config_dir(), "blurred_dock", "dock.ini", NULL);
        g_unlink(cfg_file);
        g_free(cfg_file);
    }
}

static DockState *create_test_state(void)
{
    DockState *state = g_new0(DockState, 1);
    state->edge = DOCK_EDGE_BOTTOM;
    state->autohide = FALSE;
    state->icon_size = 44;

    state->window = gtk_window_new();
    state->items_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    state->dock_bg_canvas = gtk_drawing_area_new();
    gtk_window_set_child(GTK_WINDOW(state->window), state->items_box);
    return state;
}

static void free_test_state(DockState *state)
{
    if (!state)
        return;
    if (state->launcher_window && GTK_IS_WINDOW(state->launcher_window))
    {
        gtk_window_destroy(GTK_WINDOW(state->launcher_window));
    }
    if (state->window && GTK_IS_WINDOW(state->window))
    {
        gtk_window_destroy(GTK_WINDOW(state->window));
    }
    g_list_free_full(state->pinned_app_ids, g_free);
    g_list_free_full(state->favorite_app_ids, g_free);
    for (GList *l = state->toplevels; l != NULL; l = l->next)
    {
        ToplevelWindow *tw = (ToplevelWindow *)l->data;
        g_free(tw->app_id);
        g_free(tw->title);
        g_free(tw);
    }
    g_list_free(state->toplevels);
    g_free(state);
}

/* Test 1: Pinning, Unpinning & Duplicate Prevention */
static void test_pin_unpin_and_dedup(void)
{
    setup_isolated_config();
    DockState *state = create_test_state();

    pin_app_to_dock(state, "foot.desktop");
    pin_app_to_dock(state, "firefox.desktop");
    pin_app_to_dock(state, "foot.desktop"); /* Duplicate should be ignored */

    g_assert_cmpuint(g_list_length(state->pinned_app_ids), ==, 2);
    g_assert_true(is_app_pinned(state, "foot.desktop"));
    g_assert_true(is_app_pinned(state, "foot"));
    g_assert_true(is_app_pinned(state, "firefox.desktop"));

    unpin_app_from_dock(state, "foot");
    g_assert_cmpuint(g_list_length(state->pinned_app_ids), ==, 1);
    g_assert_false(is_app_pinned(state, "foot.desktop"));

    free_test_state(state);
    teardown_isolated_config();
}

/* Test 2: Drag-and-Drop Position Swapping */
static void test_swap_pinned_positions(void)
{
    setup_isolated_config();
    DockState *state = create_test_state();

    pin_app_to_dock(state, "app-one.desktop");
    pin_app_to_dock(state, "app-two.desktop");
    pin_app_to_dock(state, "app-three.desktop");

    swap_pinned_apps(state, "app-one.desktop", "app-three.desktop");

    g_assert_cmpstr((const char *)g_list_nth_data(state->pinned_app_ids, 0), ==, "app-three.desktop");
    g_assert_cmpstr((const char *)g_list_nth_data(state->pinned_app_ids, 1), ==, "app-two.desktop");
    g_assert_cmpstr((const char *)g_list_nth_data(state->pinned_app_ids, 2), ==, "app-one.desktop");

    /* Swapping unknown or identical IDs must be a safe no-op */
    swap_pinned_apps(state, "app-two.desktop", "app-two.desktop");
    swap_pinned_apps(state, "app-two.desktop", "nonexistent.desktop");
    g_assert_cmpstr((const char *)g_list_nth_data(state->pinned_app_ids, 1), ==, "app-two.desktop");

    free_test_state(state);
    teardown_isolated_config();
}

/* Test 3: Persistent INI Settings Save & Reload */
static void test_settings_persistence(void)
{
    setup_isolated_config();
    DockState *s1 = create_test_state();

    s1->edge = DOCK_EDGE_LEFT;
    s1->autohide = TRUE;
    s1->icon_size = 52;
    pin_app_to_dock(s1, "blurred_files.desktop");
    pin_app_to_dock(s1, "foot.desktop");
    save_dock_settings(s1);
    free_test_state(s1);

    DockState *s2 = create_test_state();
    load_dock_settings(s2);

    g_assert_cmpint(s2->edge, ==, DOCK_EDGE_LEFT);
    g_assert_true(s2->autohide);
    g_assert_cmpint(s2->icon_size, ==, 52);
    g_assert_cmpuint(g_list_length(s2->pinned_app_ids), ==, 2);
    g_assert_true(is_app_pinned(s2, "blurred_files.desktop"));
    g_assert_true(is_app_pinned(s2, "foot.desktop"));

    free_test_state(s2);
    teardown_isolated_config();
}

/* Test 4: Malformed Config Bounds Clamping */
static void test_edge_and_icon_clamping(void)
{
    setup_isolated_config();

    char *dir = g_build_filename(g_get_user_config_dir(), "blurred_dock", NULL);
    g_mkdir_with_parents(dir, 0755);
    char *ini = g_build_filename(dir, "dock.ini", NULL);

    const char *bad_ini = "[General]\nedge=99\nicon_size=4\n";
    g_assert_true(g_file_set_contents(ini, bad_ini, -1, NULL));

    DockState *state = create_test_state();
    load_dock_settings(state);

    g_assert_cmpint(state->edge, ==, DOCK_EDGE_TOP);
    g_assert_cmpint(state->icon_size, ==, 32);

    g_free(ini);
    g_free(dir);
    free_test_state(state);
    teardown_isolated_config();
}

/* Test 5: Wayland App-ID Normalization & Internal Surface Filtering */
static void test_app_id_matching(void)
{
    g_assert_true(app_id_matches("blurred_files.desktop", "com.github.blurredfiles"));
    g_assert_true(app_id_matches("vivaldi-stable.desktop", "vivaldi-bin"));
    g_assert_true(app_id_matches("org.mozilla.firefox.desktop", "firefox"));
    g_assert_true(app_id_matches("foot.desktop", "foot"));

    g_assert_false(app_id_matches("foot.desktop", "firefox"));
    g_assert_false(app_id_matches("blurred-dock", "blurred-dock"));
    g_assert_false(app_id_matches("blurred-desktop", "blurred-desktop"));
    g_assert_false(app_id_matches("blurred-launcher", "blurred-launcher"));
}

/* Test 6: Multi-Instance Toplevel Grouping */
static void test_multi_instance_grouping(void)
{
    DockState *state = create_test_state();

    for (int i = 0; i < 3; i++)
    {
        ToplevelWindow *tw = g_new0(ToplevelWindow, 1);
        tw->app_id = g_strdup("foot");
        tw->title = g_strdup_printf("Terminal %d", i + 1);
        tw->activated = (i == 1);
        state->toplevels = g_list_append(state->toplevels, tw);
    }

    ToplevelWindow *other = g_new0(ToplevelWindow, 1);
    other->app_id = g_strdup("com.github.blurredfiles");
    other->title = g_strdup("Blurred Files");
    state->toplevels = g_list_append(state->toplevels, other);

    GList *foot_wins = get_toplevels_for_app(state, "foot.desktop");
    g_assert_cmpuint(g_list_length(foot_wins), ==, 3);
    g_list_free(foot_wins);

    GList *bf_wins = get_toplevels_for_app(state, "blurred_files.desktop");
    g_assert_cmpuint(g_list_length(bf_wins), ==, 1);
    g_list_free(bf_wins);

    free_test_state(state);
}

/* Test 7: Dock UI Item Rebuild & Unpinned Deduplication */
static void test_dock_ui_rebuild(void)
{
    setup_isolated_config();
    DockState *state = create_test_state();

    pin_app_to_dock(state, "foot.desktop");

    /* Two running foot windows + two running unpinned vivaldi-bin windows */
    for (int i = 0; i < 2; i++)
    {
        ToplevelWindow *tw = g_new0(ToplevelWindow, 1);
        tw->app_id = g_strdup("foot");
        tw->title = g_strdup("foot");
        state->toplevels = g_list_append(state->toplevels, tw);
    }
    for (int i = 0; i < 2; i++)
    {
        ToplevelWindow *tw = g_new0(ToplevelWindow, 1);
        tw->app_id = g_strdup("vivaldi-bin");
        tw->title = g_strdup("Vivaldi");
        state->toplevels = g_list_append(state->toplevels, tw);
    }

    rebuild_dock_items(state);

    /* Expected children in items_box:
     * 1: Applications launcher button
     * 2: Launcher separator
     * 3: Pinned foot slot (deduplicated)
     * 4: Pinned vs. unpinned separator
     * 5: Unpinned vivaldi-bin slot (deduplicated)
     */
    guint child_count = 0;
    for (GtkWidget *c = gtk_widget_get_first_child(state->items_box);
         c != NULL;
         c = gtk_widget_get_next_sibling(c))
    {
        child_count++;
    }
    g_assert_cmpuint(child_count, ==, 5);

    free_test_state(state);
    teardown_isolated_config();
}

/* Test 8: 4-Edge Orientation & CSS Class Switching */
static void test_edge_orientation_switching(void)
{
    DockState *state = create_test_state();

    state->edge = DOCK_EDGE_LEFT;
    apply_dock_edge_and_layout(state);
    g_assert_cmpint(gtk_orientable_get_orientation(GTK_ORIENTABLE(state->items_box)), ==, GTK_ORIENTATION_VERTICAL);
    g_assert_true(gtk_widget_has_css_class(state->window, "edge-left"));

    state->edge = DOCK_EDGE_TOP;
    apply_dock_edge_and_layout(state);
    g_assert_cmpint(gtk_orientable_get_orientation(GTK_ORIENTABLE(state->items_box)), ==, GTK_ORIENTATION_HORIZONTAL);
    g_assert_true(gtk_widget_has_css_class(state->window, "edge-top"));
    g_assert_false(gtk_widget_has_css_class(state->window, "edge-left"));

    free_test_state(state);
}

/* Test 9: 2-in-1 Launcher Overlay Construction & Search Filtering */
static void test_launcher_overlay_and_search(void)
{
    DockState *state = create_test_state();

    build_launcher_overlay(state);
    g_assert_nonnull(state->launcher_window);
    g_assert_nonnull(state->launcher_search);
    g_assert_nonnull(state->launcher_flowbox);

    gtk_editable_set_text(GTK_EDITABLE(state->launcher_search), "zzzz_nonexistent_app_query");
    g_assert_null(gtk_widget_get_first_child(state->launcher_flowbox));

    hide_launcher_overlay(state);
    g_assert_false(state->launcher_visible);

    free_test_state(state);
}

/* Test 10: Cairo Asymmetric Squircle Rendering (Dock & Launcher) */
static void test_cairo_squircle_rendering(void)
{

    GtkWidget *dummy_area = gtk_drawing_area_new();
    /* Horizontal dock pill */
    cairo_surface_t *surf_h = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 420, 74);
    cairo_t *cr_h = cairo_create(surf_h);
    on_draw_dock_squircle(GTK_DRAWING_AREA(dummy_area), cr_h, 420, 74, NULL);
    g_assert_cmpint(cairo_status(cr_h), ==, CAIRO_STATUS_SUCCESS);
    cairo_destroy(cr_h);
    cairo_surface_destroy(surf_h);
    /* Vertical dock pill */
    cairo_surface_t *surf_v = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 74, 420);
    cairo_t *cr_v = cairo_create(surf_v);
    on_draw_dock_squircle(GTK_DRAWING_AREA(dummy_area), cr_v, 74, 420, NULL);
    g_assert_cmpint(cairo_status(cr_v), ==, CAIRO_STATUS_SUCCESS);
    cairo_destroy(cr_v);
    cairo_surface_destroy(surf_v);
    /* Launcher superellipse card */
    cairo_surface_t *surf_l = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 820, 560);
    cairo_t *cr_l = cairo_create(surf_l);
    on_draw_launcher_squircle(GTK_DRAWING_AREA(dummy_area), cr_l, 820, 560, NULL);
    g_assert_cmpint(cairo_status(cr_l), ==, CAIRO_STATUS_SUCCESS);
    cairo_destroy(cr_l);
    cairo_surface_destroy(surf_l);
    g_object_ref_sink(dummy_area);
    g_object_unref(dummy_area);
}
/* Test 11: Live Directional Reordering (move_pinned_app_before_or_after) */
static void test_move_pinned_before_or_after(void)
{
    setup_isolated_config();
    DockState *state = create_test_state();
    pin_app_to_dock(state, "alpha.desktop");
    pin_app_to_dock(state, "beta.desktop");
    pin_app_to_dock(state, "gamma.desktop");
    /* Move gamma BEFORE alpha -> [gamma, alpha, beta] */
    move_pinned_app_before_or_after(state, "gamma.desktop", "alpha.desktop", FALSE);
    g_assert_cmpstr((const char *)g_list_nth_data(state->pinned_app_ids, 0), ==, "gamma.desktop");
    g_assert_cmpstr((const char *)g_list_nth_data(state->pinned_app_ids, 1), ==, "alpha.desktop");
    g_assert_cmpstr((const char *)g_list_nth_data(state->pinned_app_ids, 2), ==, "beta.desktop");
    /* Move gamma AFTER beta -> [alpha, beta, gamma] */
    move_pinned_app_before_or_after(state, "gamma.desktop", "beta.desktop", TRUE);
    g_assert_cmpstr((const char *)g_list_nth_data(state->pinned_app_ids, 0), ==, "alpha.desktop");
    g_assert_cmpstr((const char *)g_list_nth_data(state->pinned_app_ids, 1), ==, "beta.desktop");
    g_assert_cmpstr((const char *)g_list_nth_data(state->pinned_app_ids, 2), ==, "gamma.desktop");
    /* Self-move must be a safe no-op */
    move_pinned_app_before_or_after(state, "beta.desktop", "beta.desktop", TRUE);
    g_assert_cmpstr((const char *)g_list_nth_data(state->pinned_app_ids, 1), ==, "beta.desktop");
    free_test_state(state);
    teardown_isolated_config();
}
/* Test 12: Auto-Pinning Unpinned App into Specific Pinned Slot */
static void test_pin_before_or_after_auto_pin(void)
{
    setup_isolated_config();
    DockState *state = create_test_state();
    pin_app_to_dock(state, "first.desktop");
    pin_app_to_dock(state, "third.desktop");
    /* Dragging unpinned "second" after "first" -> [first, second, third] */
    pin_app_before_or_after(state, "second", "first.desktop", TRUE);
    g_assert_cmpuint(g_list_length(state->pinned_app_ids), ==, 3);
    g_assert_cmpstr((const char *)g_list_nth_data(state->pinned_app_ids, 0), ==, "first.desktop");
    g_assert_cmpstr((const char *)g_list_nth_data(state->pinned_app_ids, 1), ==, "second");
    g_assert_cmpstr((const char *)g_list_nth_data(state->pinned_app_ids, 2), ==, "third.desktop");
    free_test_state(state);
    teardown_isolated_config();
}
/* Test 13: Pinned vs. Unpinned Separator Lifecycle */
static void test_separator_lifecycle(void)
{
    setup_isolated_config();
    DockState *state = create_test_state();
    pin_app_to_dock(state, "foot.desktop");
    ToplevelWindow *tw = g_new0(ToplevelWindow, 1);
    tw->app_id = g_strdup("vivaldi-bin");
    tw->title = g_strdup("Vivaldi");
    state->toplevels = g_list_append(state->toplevels, tw);
    rebuild_dock_items(state);
    /* With unpinned vivaldi-bin running: 5 children (Launcher, Sep, Foot, Sep, Vivaldi) */
    guint count_with_unpinned = 0;
    for (GtkWidget *c = gtk_widget_get_first_child(state->items_box);
         c != NULL;
         c = gtk_widget_get_next_sibling(c))
    {
        count_with_unpinned++;
    }
    g_assert_cmpuint(count_with_unpinned, ==, 5);
    /* Once vivaldi-bin is pinned into the dock, the second separator slides shut -> 4 active children */
    pin_app_before_or_after(state, "vivaldi-bin", "foot.desktop", TRUE);
    rebuild_dock_items(state);
    guint count_active_after_pin = 0;
    for (GtkWidget *c = gtk_widget_get_first_child(state->items_box);
         c != NULL;
         c = gtk_widget_get_next_sibling(c))
    {
        if (!g_object_get_data(G_OBJECT(c), "dock-closing"))
            count_active_after_pin++;
    }
    g_assert_cmpuint(count_active_after_pin, ==, 4);

    /* Wait 250ms for the shrink animation timer to reap closing revealers */
    gint64 deadline = g_get_monotonic_time() + 250 * G_TIME_SPAN_MILLISECOND;
    while (g_get_monotonic_time() < deadline)
        g_main_context_iteration(NULL, FALSE);

    guint count_after_pin = 0;
    for (GtkWidget *c = gtk_widget_get_first_child(state->items_box);
         c != NULL;
         c = gtk_widget_get_next_sibling(c))
    {
        count_after_pin++;
    }
    g_assert_cmpuint(count_after_pin, ==, 4);
    free_test_state(state);
    teardown_isolated_config();
}
/* Test 14: Launcher Scroll Reset & Single-Row Card Alignment */
static void test_launcher_scroll_reset_and_alignment(void)
{
    DockState *state = create_test_state();
    build_launcher_overlay(state);
    g_assert_cmpint(gtk_widget_get_valign(state->launcher_flowbox), ==, GTK_ALIGN_START);
    /* Open launcher, simulate scroll offset, hide, and re-open */
    toggle_launcher_overlay(state);
    g_assert_true(state->launcher_visible);
    GtkWidget *sw = gtk_widget_get_ancestor(state->launcher_flowbox, GTK_TYPE_SCROLLED_WINDOW);
    g_assert_nonnull(sw);
    GtkAdjustment *vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(sw));
    gtk_adjustment_set_upper(vadj, 1000.0);
    gtk_adjustment_set_page_size(vadj, 300.0);
    gtk_adjustment_set_value(vadj, 250.0);
    hide_launcher_overlay(state);
    toggle_launcher_overlay(state);
    g_assert_cmpfloat(gtk_adjustment_get_value(vadj), ==, 0.0);
    hide_launcher_overlay(state);
    free_test_state(state);
}
/* Test 15: Smart Launcher Math, Fuzzy/Typo Ranking & Stop-Word Extraction */
static void test_smart_launcher_math_and_fuzzy(void)
{
    char buf[64];
    g_assert_true(launcher_eval_math("1920 / 16 * 9", buf, sizeof(buf)));
    g_assert_cmpstr(buf, ==, "1080");

    g_assert_true(launcher_eval_math("sqrt(256) + 12", buf, sizeof(buf)));
    g_assert_cmpstr(buf, ==, "28");

    g_assert_false(launcher_eval_math("1920 / 0", buf, sizeof(buf)));
    g_assert_false(launcher_eval_math("blurred files", buf, sizeof(buf)));

    /* Multi-word typo & dash/space normalization */
    g_assert_cmpint(launcher_fuzzy_score("blured dock", "blurred-dock"), >, 300);

g_assert_cmpint(launcher_fuzzy_score("blfl", "Blurred Files"), >, 500);
g_assert_cmpint(launcher_fuzzy_score("calclator", "Blurred Calculator"), >, 300);
g_assert_cmpint(launcher_fuzzy_score("zzzzzz", "Blurred Files"), ==, 0);
/* Stop-word extraction on conversational queries */
g_autofree char *kw1 = launcher_extract_keywords("where is blurred calculator installed?");
g_assert_cmpstr(kw1, ==, "blurred calculator");
g_autofree char *kw2 = launcher_extract_keywords("open last libre office file");
g_assert_cmpstr(kw2, ==, "libre office");
}
/* Test 16: Smart Launcher Intent Combinations (Packages, Hardware, System, NL Files) */
static void test_smart_launcher_combinations(void)
{
const char *action_queries[] = {
"install a package htop",
"remove package htop",
        "remove calender",
"update system",
"micro not working",
"microphone settings",
"system info",
"fastfetch",
"take a screenshot",
"task manager",
"dark mode",
"open downloads",
"lock screen",
"suspend"
};
for (size_t i = 0; i < G_N_ELEMENTS(action_queries); i++)
{
GPtrArray *acts = launcher_find_smart_actions(action_queries[i]);
g_assert_nonnull(acts);
g_assert_cmpuint(acts->len, >=, 1);
LauncherAction *first = g_ptr_array_index(acts, 0);
g_assert_nonnull(first->title);
g_assert_nonnull(first->argv);
g_ptr_array_free(acts, TRUE);
}
/* Natural-language file search parser combinations */
g_auto(GStrv) nl1 = launcher_build_nl_find_argv("find me a screenshot from yesterday", "/tmp");
g_assert_nonnull(nl1);
g_auto(GStrv) nl2 = launcher_build_nl_find_argv("pdfs today", "/tmp");
g_assert_nonnull(nl2);
g_assert_null(launcher_build_nl_find_argv("calculator", "/tmp"));
}
/* Test 17: Launcher Favorites Add, Deduplication, Swap, Remove & Persistence */
static void test_launcher_favorites(void)
{
    setup_isolated_config();
    DockState *s1 = create_test_state();

    add_app_to_favorites(s1, "blurred_files.desktop");
    add_app_to_favorites(s1, "blurred_editor.desktop");
    add_app_to_favorites(s1, "blurred_files.desktop");

    g_assert_cmpuint(g_list_length(s1->favorite_app_ids), ==, 2);
    g_assert_true(is_app_favorite(s1, "blurred_files.desktop"));
    g_assert_true(is_app_favorite(s1, "blurred_editor.desktop"));

    move_favorite_app_before_or_after(s1, "blurred_editor.desktop", "blurred_files.desktop", FALSE);
    g_assert_cmpstr((const char *)g_list_nth_data(s1->favorite_app_ids, 0), ==, "blurred_editor.desktop");
    g_assert_cmpstr((const char *)g_list_nth_data(s1->favorite_app_ids, 1), ==, "blurred_files.desktop");
    free_test_state(s1);

    DockState *s2 = create_test_state();
    load_dock_settings(s2);
    g_assert_cmpuint(g_list_length(s2->favorite_app_ids), ==, 2);
    g_assert_cmpstr((const char *)g_list_nth_data(s2->favorite_app_ids, 0), ==, "blurred_editor.desktop");

    remove_app_from_favorites(s2, "blurred_editor.desktop");
    g_assert_cmpuint(g_list_length(s2->favorite_app_ids), ==, 1);
    g_assert_false(is_app_favorite(s2, "blurred_editor.desktop"));

    free_test_state(s2);
    teardown_isolated_config();
}


static void test_spring_bin_and_toplevel_refcount(void)
{
    GtkWidget *lbl = gtk_label_new("Test");
    GtkWidget *bin = dock_spring_bin_new(lbl);
    g_assert_nonnull(bin);
    g_assert_true(DOCK_IS_SPRING_BIN(bin));
    dock_spring_bin_set_axis(bin, TRUE);
    dock_spring_bin_set_axis(bin, FALSE);
    g_object_ref_sink(bin);
    g_object_unref(bin);

    ToplevelWindow *tw = g_new0(ToplevelWindow, 1);
    tw->ref_count = 1;
    tw->app_id = g_strdup("org.test.app");
    tw->title = g_strdup("Test Window");
    g_assert_true(toplevel_window_ref(tw) == tw);
    toplevel_window_unref(tw);
    toplevel_window_unref(tw);
}

int main(int argc, char **argv)
{
    temp_config_dir = g_dir_make_tmp("blurred-dock-test-XXXXXX", NULL);
    g_assert_nonnull(temp_config_dir);
    g_setenv("XDG_CONFIG_HOME", temp_config_dir, TRUE);
    g_setenv("GSK_RENDERER", "cairo", TRUE);
    g_setenv("GTK_A11Y", "none", TRUE);
    gtk_test_init(&argc, &argv, NULL);
    g_test_add_func("/dock/apps/pin_unpin_and_dedup", test_pin_unpin_and_dedup);
    g_test_add_func("/dock/apps/swap_positions", test_swap_pinned_positions);
    g_test_add_func("/dock/apps/settings_persistence", test_settings_persistence);
    g_test_add_func("/dock/apps/edge_and_icon_clamping", test_edge_and_icon_clamping);
    g_test_add_func("/dock/toplevels/id_matching", test_app_id_matching);
    g_test_add_func("/dock/toplevels/multi_instance_grouping", test_multi_instance_grouping);
    g_test_add_func("/dock/ui/rebuild_items", test_dock_ui_rebuild);
    g_test_add_func("/dock/ui/orientation_switching", test_edge_orientation_switching);
    g_test_add_func("/dock/launcher/overlay_build_and_filter", test_launcher_overlay_and_search);
    g_test_add_func("/dock/squircle/cairo_render", test_cairo_squircle_rendering);
    g_test_add_func("/dock/apps/move_pinned_before_or_after", test_move_pinned_before_or_after);
    g_test_add_func("/dock/apps/pin_before_or_after_auto_pin", test_pin_before_or_after_auto_pin);
    g_test_add_func("/dock/ui/separator_lifecycle", test_separator_lifecycle);
    g_test_add_func("/dock/launcher/scroll_reset_and_single_row_valign", test_launcher_scroll_reset_and_alignment);
    g_test_add_func("/dock/launcher/smart_math_and_fuzzy", test_smart_launcher_math_and_fuzzy);
    g_test_add_func("/dock/launcher/smart_intent_combinations", test_smart_launcher_combinations);
    g_test_add_func("/dock/launcher/favorites_crud_and_swap", test_launcher_favorites);
    g_test_add_func("/dock/spring/bin_and_toplevel_refcount", test_spring_bin_and_toplevel_refcount);
    int status = g_test_run();
    if (temp_config_dir)
    {
        char *cfg_sub = g_build_filename(temp_config_dir, "blurred_dock", NULL);
        g_rmdir(cfg_sub);
        g_rmdir(temp_config_dir);
        g_free(cfg_sub);
        g_free(temp_config_dir);
        temp_config_dir = NULL;
    }
    return status;
}