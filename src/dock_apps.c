#include "dock.h"
#include <string.h>

static char *get_dock_config_path(void)
{
    char *dir = g_build_filename(g_get_user_config_dir(), "blurred_dock", NULL);
    g_mkdir_with_parents(dir, 0755);
    char *path = g_build_filename(dir, "dock.ini", NULL);
    g_free(dir);
    return path;
}

void save_dock_settings(DockState *state)
{
    if (!state)
        return;

    GKeyFile *kf = g_key_file_new();
    g_key_file_set_integer(kf, "General", "edge", (int)state->edge);
    g_key_file_set_boolean(kf, "General", "autohide", state->autohide);
    g_key_file_set_integer(kf, "General", "icon_size", state->icon_size);

    guint count = g_list_length(state->pinned_app_ids);
    if (count > 0)
    {
        const char **arr = g_new0(const char *, count + 1);
        guint idx = 0;
        for (GList *l = state->pinned_app_ids; l != NULL; l = l->next)
        {
            arr[idx++] = (const char *)l->data;
        }
        g_key_file_set_string_list(kf, "Dock", "pinned_apps", arr, count);
        g_free(arr);
    }

    guint fav_count = g_list_length(state->favorite_app_ids);
    if (fav_count > 0)
    {
        const char **farr = g_new0(const char *, fav_count + 1);
        guint fidx = 0;
        for (GList *l = state->favorite_app_ids; l != NULL; l = l->next)
        {
            farr[fidx++] = (const char *)l->data;
        }
        g_key_file_set_string_list(kf, "Launcher", "favorite_apps", farr, fav_count);
        g_free(farr);
    }

    char *path = get_dock_config_path();
    g_key_file_save_to_file(kf, path, NULL);
    g_free(path);
    g_key_file_free(kf);
}

void load_dock_settings(DockState *state)
{
    if (state->pinned_app_ids)
    {
        g_list_free_full(state->pinned_app_ids, g_free);
        state->pinned_app_ids = NULL;
    }
    if (state->favorite_app_ids)
    {
        g_list_free_full(state->favorite_app_ids, g_free);
        state->favorite_app_ids = NULL;
    }
    state->edge = DOCK_EDGE_BOTTOM;
    state->autohide = FALSE;
    state->icon_size = 44;

    char *path = get_dock_config_path();
    GKeyFile *kf = g_key_file_new();

    if (g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, NULL))
    {
        if (g_key_file_has_key(kf, "General", "edge", NULL))
        {
            int e = g_key_file_get_integer(kf, "General", "edge", NULL);
            state->edge = (DockEdge)CLAMP(e, DOCK_EDGE_BOTTOM, DOCK_EDGE_TOP);
        }
        if (g_key_file_has_key(kf, "General", "autohide", NULL))
        {
            state->autohide = g_key_file_get_boolean(kf, "General", "autohide", NULL);
        }
        if (g_key_file_has_key(kf, "General", "icon_size", NULL))
        {
            int sz = g_key_file_get_integer(kf, "General", "icon_size", NULL);
            state->icon_size = CLAMP(sz, 32, 64);
        }

        gsize len = 0;
        char **pins = g_key_file_get_string_list(kf, "Dock", "pinned_apps", &len, NULL);
        if (pins)
        {
            for (gsize i = 0; i < len; i++)
            {
                if (pins[i] && *pins[i] != '\0')
                {
                    state->pinned_app_ids = g_list_append(state->pinned_app_ids, g_strdup(pins[i]));
                }
            }
            g_strfreev(pins);
        }

        gsize flen = 0;
        char **favs = g_key_file_get_string_list(kf, "Launcher", "favorite_apps", &flen, NULL);
        if (favs)
        {
            for (gsize i = 0; i < flen; i++)
            {
                if (favs[i] && *favs[i] != '\0' && !is_app_favorite(state, favs[i]))
                {
                    state->favorite_app_ids = g_list_append(state->favorite_app_ids, g_strdup(favs[i]));
                }
            }
            g_strfreev(favs);
        }
    }
    else
    {
        const char *defaults[] = {
            "blurred_files.desktop",
            "foot.desktop",
            "org.mozilla.firefox.desktop",
            NULL};
        for (int i = 0; defaults[i] != NULL; i++)
        {
            GDesktopAppInfo *info = g_desktop_app_info_new(defaults[i]);
            if (info)
            {
                state->pinned_app_ids = g_list_append(state->pinned_app_ids, g_strdup(defaults[i]));
                g_object_unref(info);
            }
        }
        save_dock_settings(state);
    }

    g_key_file_free(kf);
    g_free(path);
}

gboolean is_app_pinned(DockState *state, const char *app_id)
{
    if (!app_id)
        return FALSE;
    for (GList *l = state->pinned_app_ids; l != NULL; l = l->next)
    {
        if (app_id_matches((const char *)l->data, app_id))
            return TRUE;
    }
    return FALSE;
}

void pin_app_to_dock(DockState *state, const char *app_id)
{
    if (!app_id || is_app_pinned(state, app_id))
        return;

    /* Normalize to canonical .desktop ID if available */
    GDesktopAppInfo *dai = resolve_desktop_app_info(app_id);
    const char *canonical = dai ? g_app_info_get_id(G_APP_INFO(dai)) : app_id;

    state->pinned_app_ids = g_list_append(state->pinned_app_ids, g_strdup(canonical));
    if (dai)
        g_object_unref(dai);

    save_dock_settings(state);
    rebuild_dock_items(state);
}

void unpin_app_from_dock(DockState *state, const char *app_id)
{
    if (!app_id)
        return;
    for (GList *l = state->pinned_app_ids; l != NULL; l = l->next)
    {
        if (app_id_matches((const char *)l->data, app_id))
        {
            g_free(l->data);
            state->pinned_app_ids = g_list_delete_link(state->pinned_app_ids, l);
            save_dock_settings(state);
            rebuild_dock_items(state);
            return;
        }
    }
}

void swap_pinned_apps(DockState *state, const char *app_id_a, const char *app_id_b)
{
    if (!app_id_a || !app_id_b || g_ascii_strcasecmp(app_id_a, app_id_b) == 0)
        return;

    GList *node_a = NULL;
    GList *node_b = NULL;

    for (GList *l = state->pinned_app_ids; l != NULL; l = l->next)
    {
        if (app_id_matches((const char *)l->data, app_id_a))
            node_a = l;
        if (app_id_matches((const char *)l->data, app_id_b))
            node_b = l;
    }

    if (node_a && node_b && node_a != node_b)
    {
        gpointer tmp = node_a->data;
        node_a->data = node_b->data;
        node_b->data = tmp;
        save_dock_settings(state);
        rebuild_dock_items(state);
    }
}
void move_pinned_app_before_or_after(DockState *state, const char *src_app_id, const char *target_app_id, gboolean place_after)
{
    if (!state || !src_app_id || !target_app_id || app_id_matches(src_app_id, target_app_id))
        return;

    GList *src_node = NULL;
    GList *dst_node = NULL;

    for (GList *l = state->pinned_app_ids; l != NULL; l = l->next)
    {
        if (app_id_matches((const char *)l->data, src_app_id))
            src_node = l;
        if (app_id_matches((const char *)l->data, target_app_id))
            dst_node = l;
    }

    if (!src_node || !dst_node || src_node == dst_node)
        return;

    char *moved_id = (char *)src_node->data;
    state->pinned_app_ids = g_list_delete_link(state->pinned_app_ids, src_node);

    /* Re-locate dst_node after removing src_node */
    dst_node = NULL;
    for (GList *l = state->pinned_app_ids; l != NULL; l = l->next)
    {
        if (app_id_matches((const char *)l->data, target_app_id))
        {
            dst_node = l;
            break;
        }
    }

    if (!dst_node)
    {
        state->pinned_app_ids = g_list_append(state->pinned_app_ids, moved_id);
    }
    else if (place_after)
    {
        GList *after_node = dst_node->next;
        state->pinned_app_ids = g_list_insert_before(state->pinned_app_ids, after_node, moved_id);
    }
    else
    {
        state->pinned_app_ids = g_list_insert_before(state->pinned_app_ids, dst_node, moved_id);
    }

    save_dock_settings(state);
}
void pin_app_before_or_after(DockState *state, const char *src_app_id, const char *target_app_id, gboolean place_after)
{
    if (!state || !src_app_id)
        return;

    if (is_app_pinned(state, src_app_id))
    {
        if (target_app_id)
            move_pinned_app_before_or_after(state, src_app_id, target_app_id, place_after);
        return;
    }

    GDesktopAppInfo *dai = resolve_desktop_app_info(src_app_id);
    const char *canonical = dai ? g_app_info_get_id(G_APP_INFO(dai)) : src_app_id;
    char *new_id = g_strdup(canonical);
    if (dai)
        g_object_unref(dai);

    GList *dst_node = NULL;
    if (target_app_id)
    {
        for (GList *l = state->pinned_app_ids; l != NULL; l = l->next)
        {
            if (app_id_matches((const char *)l->data, target_app_id))
            {
                dst_node = l;
                break;
            }
        }
    }

    if (!dst_node)
    {
        state->pinned_app_ids = g_list_append(state->pinned_app_ids, new_id);
    }
    else if (place_after)
    {
        state->pinned_app_ids = g_list_insert_before(state->pinned_app_ids, dst_node->next, new_id);
    }
    else
    {
        state->pinned_app_ids = g_list_insert_before(state->pinned_app_ids, dst_node, new_id);
    }

    save_dock_settings(state);
}
GDesktopAppInfo *resolve_desktop_app_info(const char *app_id_or_wmclass)
{
    static gboolean in_resolve = FALSE;
    static GHashTable *resolve_cache = NULL;

    if (!app_id_or_wmclass || *app_id_or_wmclass == '\0')
        return NULL;

    if (!resolve_cache)
        resolve_cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

    gpointer cached = NULL;
    if (g_hash_table_lookup_extended(resolve_cache, app_id_or_wmclass, NULL, &cached)) {
        return cached ? g_object_ref(G_DESKTOP_APP_INFO(cached)) : NULL;
    }

    if (g_str_has_suffix(app_id_or_wmclass, ".desktop"))
    {
        GDesktopAppInfo *direct = g_desktop_app_info_new(app_id_or_wmclass);
        if (direct)
            return direct;
    }

    char *with_suffix = g_strdup_printf("%s.desktop", app_id_or_wmclass);
    GDesktopAppInfo *suffixed = g_desktop_app_info_new(with_suffix);
    g_free(with_suffix);
    if (suffixed)
        return suffixed;

    if (in_resolve)
        return NULL;

    in_resolve = TRUE;
    GList *all = g_app_info_get_all();
    GDesktopAppInfo *matched = NULL;
    for (GList *l = all; l != NULL; l = l->next)
    {
        if (!G_IS_DESKTOP_APP_INFO(l->data))
            continue;
        GDesktopAppInfo *dai = G_DESKTOP_APP_INFO(l->data);
        const char *wm_class = g_desktop_app_info_get_startup_wm_class(dai);
        const char *id = g_app_info_get_id(G_APP_INFO(dai));
        const char *exe = g_app_info_get_executable(G_APP_INFO(dai));
        const char *disp = g_app_info_get_display_name(G_APP_INFO(dai));

        if ((wm_class && app_id_matches(wm_class, app_id_or_wmclass)) ||
            (id && app_id_matches(id, app_id_or_wmclass)) ||
            (exe && app_id_matches(exe, app_id_or_wmclass)) ||
            (disp && app_id_matches(disp, app_id_or_wmclass)))
        {
            matched = g_object_ref(dai);
            break;
        }
    }
    g_list_free_full(all, g_object_unref);
    in_resolve = FALSE;
    g_hash_table_insert(resolve_cache, g_strdup(app_id_or_wmclass), matched ? g_object_ref(matched) : NULL);
    return matched;
}

static void notify_wayfire_app_launching(void)
{
    char *dir = g_build_filename(g_get_user_config_dir(), "blurred", NULL);
    g_mkdir_with_parents(dir, 0755);
    char *flag = g_build_filename(dir, "launching", NULL);
    g_file_set_contents(flag, "1", 1, NULL);
    g_free(flag);
    g_free(dir);
}

void launch_app_new_instance(const char *app_id)
{
    if (!app_id)
        return;

    GDesktopAppInfo *dai = resolve_desktop_app_info(app_id);
    if (dai)
    {
        GError *err = NULL;
        notify_wayfire_app_launching();
        if (!g_app_info_launch(G_APP_INFO(dai), NULL, NULL, &err))
        {
            if (err)
            {
                g_warning("Failed to launch %s: %s", app_id, err->message);
                g_error_free(err);
            }
        }
        g_object_unref(dai);
        return;
    }

    const char *argv[] = {app_id, NULL};
    g_spawn_async(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
}
gboolean is_app_favorite(DockState *state, const char *app_id)
{
    if (!state || !app_id)
        return FALSE;
    for (GList *l = state->favorite_app_ids; l != NULL; l = l->next)
    {
        if (app_id_matches((const char *)l->data, app_id))
            return TRUE;
    }
    return FALSE;
}

void add_app_to_favorites(DockState *state, const char *app_id)
{
    if (!state || !app_id || is_app_favorite(state, app_id))
        return;

    GDesktopAppInfo *dai = resolve_desktop_app_info(app_id);
    const char *canonical = dai ? g_app_info_get_id(G_APP_INFO(dai)) : app_id;

    state->favorite_app_ids = g_list_append(state->favorite_app_ids, g_strdup(canonical));
    if (dai)
        g_object_unref(dai);

    save_dock_settings(state);
}

void remove_app_from_favorites(DockState *state, const char *app_id)
{
    if (!state || !app_id)
        return;
    for (GList *l = state->favorite_app_ids; l != NULL; l = l->next)
    {
        if (app_id_matches((const char *)l->data, app_id))
        {
            g_free(l->data);
            state->favorite_app_ids = g_list_delete_link(state->favorite_app_ids, l);
            save_dock_settings(state);
            return;
        }
    }
}

void swap_favorite_apps(DockState *state, const char *app_id_a, const char *app_id_b)
{
    if (!state || !app_id_a || !app_id_b || app_id_matches(app_id_a, app_id_b))
        return;

    GList *node_a = NULL;
    GList *node_b = NULL;
    for (GList *l = state->favorite_app_ids; l != NULL; l = l->next)
    {
        if (app_id_matches((const char *)l->data, app_id_a))
            node_a = l;
        if (app_id_matches((const char *)l->data, app_id_b))
            node_b = l;
    }

    if (node_a && node_b && node_a != node_b)
    {
        gpointer tmp = node_a->data;
        node_a->data = node_b->data;
        node_b->data = tmp;
        save_dock_settings(state);
    }
}

void move_favorite_app_before_or_after(DockState *state, const char *src_app_id, const char *target_app_id, gboolean place_after)
{
    if (!state || !src_app_id || !target_app_id || app_id_matches(src_app_id, target_app_id))
        return;

    GList *src_node = NULL;
    GList *dst_node = NULL;
    for (GList *l = state->favorite_app_ids; l != NULL; l = l->next)
    {
        if (app_id_matches((const char *)l->data, src_app_id))
            src_node = l;
        if (app_id_matches((const char *)l->data, target_app_id))
            dst_node = l;
    }

    if (!src_node || !dst_node || src_node == dst_node)
        return;

    char *moved_id = (char *)src_node->data;
    state->favorite_app_ids = g_list_delete_link(state->favorite_app_ids, src_node);

    dst_node = NULL;
    for (GList *l = state->favorite_app_ids; l != NULL; l = l->next)
    {
        if (app_id_matches((const char *)l->data, target_app_id))
        {
            dst_node = l;
            break;
        }
    }

    if (!dst_node)
        state->favorite_app_ids = g_list_append(state->favorite_app_ids, moved_id);
    else if (place_after)
        state->favorite_app_ids = g_list_insert_before(state->favorite_app_ids, dst_node->next, moved_id);
    else
        state->favorite_app_ids = g_list_insert_before(state->favorite_app_ids, dst_node, moved_id);

    save_dock_settings(state);
}
