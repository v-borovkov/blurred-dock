#include "dock.h"
#include <string.h>

static guint rebuild_debounce_id = 0;

static gboolean debounced_rebuild_cb(gpointer user_data)
{
    (void)user_data;
    rebuild_debounce_id = 0;
    GApplication *gapp = g_application_get_default();
    if (!gapp)
        return G_SOURCE_REMOVE;
    DockState *state = (DockState *)g_object_get_data(G_OBJECT(gapp), "dock-state");
    if (state)
    {
        rebuild_dock_items(state);
    }
    return G_SOURCE_REMOVE;
}

static void schedule_dock_rebuild(void)
{
    if (rebuild_debounce_id != 0)
    {
        g_source_remove(rebuild_debounce_id);
    }
    rebuild_debounce_id = g_timeout_add(40, debounced_rebuild_cb, NULL);
}

ToplevelWindow *toplevel_window_ref(ToplevelWindow *tw)
{
    if (tw) g_atomic_int_inc(&tw->ref_count);
    return tw;
}

void toplevel_window_unref(ToplevelWindow *tw)
{
    if (!tw) return;
    if (g_atomic_int_dec_and_test(&tw->ref_count)) {
        g_free(tw->app_id);
        g_free(tw->title);
        g_free(tw);
    }
}

static void handle_toplevel_title(void *data,
                                  struct zwlr_foreign_toplevel_handle_v1 *handle,
                                  const char *title)
{
    (void)handle;
    ToplevelWindow *tw = (ToplevelWindow *)data;
    g_free(tw->title);
    tw->title = g_strdup(title);
}

static void handle_toplevel_app_id(void *data,
                                   struct zwlr_foreign_toplevel_handle_v1 *handle,
                                   const char *app_id)
{
    (void)handle;
    ToplevelWindow *tw = (ToplevelWindow *)data;
    g_free(tw->app_id);
    tw->app_id = g_strdup(app_id);
}

static void handle_toplevel_output_enter(void *data,
                                         struct zwlr_foreign_toplevel_handle_v1 *handle,
                                         struct wl_output *output)
{
    (void)data;
    (void)handle;
    (void)output;
}

static void handle_toplevel_output_leave(void *data,
                                         struct zwlr_foreign_toplevel_handle_v1 *handle,
                                         struct wl_output *output)
{
    (void)data;
    (void)handle;
    (void)output;
}

static void handle_toplevel_state(void *data,
                                  struct zwlr_foreign_toplevel_handle_v1 *handle,
                                  struct wl_array *state_arr)
{
    (void)handle;
    ToplevelWindow *tw = (ToplevelWindow *)data;
    tw->activated = FALSE;
    tw->minimized = FALSE;
    tw->maximized = FALSE;

    uint32_t *entry;
    wl_array_for_each(entry, state_arr)
    {
        if (*entry == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_ACTIVATED)
            tw->activated = TRUE;
        else if (*entry == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MINIMIZED)
            tw->minimized = TRUE;
        else if (*entry == ZWLR_FOREIGN_TOPLEVEL_HANDLE_V1_STATE_MAXIMIZED)
            tw->maximized = TRUE;
    }
}

static void handle_toplevel_done(void *data, struct zwlr_foreign_toplevel_handle_v1 *handle)
{
    (void)data;
    (void)handle;
    schedule_dock_rebuild();
}

static void handle_toplevel_closed(void *data, struct zwlr_foreign_toplevel_handle_v1 *handle)
{
    (void)handle;
    ToplevelWindow *tw = (ToplevelWindow *)data;
    tw->closed = TRUE;
    if (tw->handle) {
        zwlr_foreign_toplevel_handle_v1_destroy(tw->handle);
        tw->handle = NULL;
    }
    GApplication *gapp = g_application_get_default();
    if (gapp) {
        DockState *state = (DockState *)g_object_get_data(G_OBJECT(gapp), "dock-state");
        if (state) {
            state->toplevels = g_list_remove(state->toplevels, tw);
            schedule_dock_rebuild();
        }
    }
    toplevel_window_unref(tw);
}

static void handle_toplevel_parent(void *data,
                                   struct zwlr_foreign_toplevel_handle_v1 *handle,
                                   struct zwlr_foreign_toplevel_handle_v1 *parent)
{
    (void)data;
    (void)handle;
    (void)parent;
}

static const struct zwlr_foreign_toplevel_handle_v1_listener toplevel_handle_listener = {
    .title = handle_toplevel_title,
    .app_id = handle_toplevel_app_id,
    .output_enter = handle_toplevel_output_enter,
    .output_leave = handle_toplevel_output_leave,
    .state = handle_toplevel_state,
    .done = handle_toplevel_done,
    .closed = handle_toplevel_closed,
    .parent = handle_toplevel_parent,
};

static void manager_handle_toplevel(void *data,
                                    struct zwlr_foreign_toplevel_manager_v1 *manager,
                                    struct zwlr_foreign_toplevel_handle_v1 *handle)
{
    (void)manager;
    DockState *state = (DockState *)data;
    ToplevelWindow *tw = g_new0(ToplevelWindow, 1);
    tw->ref_count = 1;
    tw->handle = handle;
    state->toplevels = g_list_append(state->toplevels, tw);

    zwlr_foreign_toplevel_handle_v1_add_listener(handle, &toplevel_handle_listener, tw);
}

static void manager_handle_finished(void *data,
                                    struct zwlr_foreign_toplevel_manager_v1 *manager)
{
    (void)data;
    zwlr_foreign_toplevel_manager_v1_destroy(manager);
}

static const struct zwlr_foreign_toplevel_manager_v1_listener toplevel_manager_listener = {
    .toplevel = manager_handle_toplevel,
    .finished = manager_handle_finished,
};

static void registry_handle_global(void *data,
                                   struct wl_registry *registry,
                                   uint32_t name,
                                   const char *interface,
                                   uint32_t version)
{
    DockState *state = (DockState *)data;
    if (g_strcmp0(interface, zwlr_foreign_toplevel_manager_v1_interface.name) == 0)
    {
        uint32_t bind_ver = MIN(version, 3u);
        state->toplevel_manager = wl_registry_bind(
            registry, name, &zwlr_foreign_toplevel_manager_v1_interface, bind_ver);
        zwlr_foreign_toplevel_manager_v1_add_listener(
            state->toplevel_manager, &toplevel_manager_listener, state);
    }
    else if (g_strcmp0(interface, wl_seat_interface.name) == 0 && !state->wl_seat)
    {
        state->wl_seat = wl_registry_bind(registry, name, &wl_seat_interface, 1);
    }
}

static void registry_handle_global_remove(void *data,
                                          struct wl_registry *registry,
                                          uint32_t name)
{
    (void)data;
    (void)registry;
    (void)name;
}

static const struct wl_registry_listener registry_listener = {
    .global = registry_handle_global,
    .global_remove = registry_handle_global_remove,
};

void init_foreign_toplevel_manager(DockState *state)
{
    GdkDisplay *gdk_disp = gdk_display_get_default();
    if (!GDK_IS_WAYLAND_DISPLAY(gdk_disp))
        return;

    state->wl_display = gdk_wayland_display_get_wl_display(gdk_disp);
    state->wl_registry = wl_display_get_registry(state->wl_display);
    wl_registry_add_listener(state->wl_registry, &registry_listener, state);
    wl_display_roundtrip(state->wl_display);
}

static char *normalize_id_token(const char *raw)
{
    char *s = g_str_has_suffix(raw, ".desktop")
                  ? g_strndup(raw, strlen(raw) - 8)
                  : g_strdup(raw);
    const char *base = strrchr(s, '.') ? strrchr(s, '.') + 1 : s;

    char *clean = g_ascii_strdown(base, -1);
    const char *suffixes[] = {"-stable", "-bin", "-wayland", "-gtk", NULL};
    for (int i = 0; suffixes[i] != NULL; i++)
    {
        if (g_str_has_suffix(clean, suffixes[i]))
        {
            clean[strlen(clean) - strlen(suffixes[i])] = '\0';
            break;
        }
    }

    GString *out = g_string_new(NULL);
    for (const char *p = clean; *p != '\0'; p++)
    {
        if (*p != '_' && *p != '-')
        {
            g_string_append_c(out, *p);
        }
    }
    g_free(clean);
    g_free(s);
    return g_string_free(out, FALSE);
}

gboolean app_id_matches(const char *slot_app_id, const char *toplevel_app_id)
{
    if (!slot_app_id || !toplevel_app_id)
        return FALSE;

    if (g_strcmp0(toplevel_app_id, "blurred-desktop") == 0 ||
        g_strcmp0(toplevel_app_id, "blurred-dock") == 0 ||
        g_strcmp0(toplevel_app_id, "blurred-launcher") == 0)
    {
        return FALSE;
    }

    if (g_ascii_strcasecmp(slot_app_id, toplevel_app_id) == 0)
        return TRUE;

    char *t1 = normalize_id_token(slot_app_id);
    char *t2 = normalize_id_token(toplevel_app_id);
    gboolean tok_match = (*t1 != '\0' && g_strcmp0(t1, t2) == 0);
    g_free(t1);
    g_free(t2);
    if (tok_match)
        return TRUE;

    /* Canonical .desktop resolution (handles vivaldi-bin -> vivaldi-stable.desktop, etc.) */
    GDesktopAppInfo *d1 = resolve_desktop_app_info(slot_app_id);
    GDesktopAppInfo *d2 = resolve_desktop_app_info(toplevel_app_id);
    gboolean desk_match = FALSE;
    if (d1 && d2)
    {
        const char *id1 = g_app_info_get_id(G_APP_INFO(d1));
        const char *id2 = g_app_info_get_id(G_APP_INFO(d2));
        desk_match = (id1 && id2 && g_ascii_strcasecmp(id1, id2) == 0);
    }
    if (d1)
        g_object_unref(d1);
    if (d2)
        g_object_unref(d2);

    return desk_match;
}

GList *get_toplevels_for_app(DockState *state, const char *app_id)
{
    GList *matches = NULL;
    for (GList *l = state->toplevels; l != NULL; l = l->next)
    {
        ToplevelWindow *tw = (ToplevelWindow *)l->data;
        if (app_id_matches(app_id, tw->app_id))
        {
            matches = g_list_append(matches, tw);
        }
    }
    return matches;
}

void activate_toplevel_window(DockState *state, ToplevelWindow *tw)
{
    if (!state || !tw || tw->closed || !tw->handle || !state->wl_seat)
        return;
    if (tw->minimized)
    {
        zwlr_foreign_toplevel_handle_v1_unset_minimized(tw->handle);
    }
    zwlr_foreign_toplevel_handle_v1_activate(tw->handle, state->wl_seat);
    wl_display_flush(state->wl_display);
}

void minimize_toplevel_window(ToplevelWindow *tw)
{
    if (!tw || tw->closed || !tw->handle)
        return;
    zwlr_foreign_toplevel_handle_v1_set_minimized(tw->handle);
}

void close_toplevel_window(ToplevelWindow *tw)
{
    if (!tw || tw->closed || !tw->handle)
        return;
    zwlr_foreign_toplevel_handle_v1_close(tw->handle);
}