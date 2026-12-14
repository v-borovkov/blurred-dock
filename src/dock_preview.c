#include "dock.h"
#include <gio/gunixsocketaddress.h>
#include <string.h>

static char *send_wayfire_ipc_request(const char *json_req)
{
    const char *sock_path = g_getenv("WAYFIRE_SOCKET");
    if (!sock_path || *sock_path == '\0' || !json_req)
        return NULL;

    g_autoptr(GSocketClient) client = g_socket_client_new();
    g_autoptr(GSocketAddress) addr = g_unix_socket_address_new(sock_path);
    g_autoptr(GSocketConnection) conn = g_socket_client_connect(client, G_SOCKET_CONNECTABLE(addr), NULL, NULL);
    if (!conn)
        return NULL;

    GOutputStream *out = g_io_stream_get_output_stream(G_IO_STREAM(conn));
    GInputStream *in = g_io_stream_get_input_stream(G_IO_STREAM(conn));

    guint32 len = GUINT32_TO_LE((guint32)strlen(json_req));
    if (!g_output_stream_write_all(out, &len, 4, NULL, NULL, NULL) ||
        !g_output_stream_write_all(out, json_req, strlen(json_req), NULL, NULL, NULL))
    {
        return NULL;
    }

    guint32 resp_len_le = 0;
    if (!g_input_stream_read_all(in, &resp_len_le, 4, NULL, NULL, NULL))
        return NULL;

    guint32 resp_len = GUINT32_FROM_LE(resp_len_le);
    if (resp_len == 0 || resp_len > 2 * 1024 * 1024)
        return NULL;

    char *buf = g_malloc0(resp_len + 1);
    if (!g_input_stream_read_all(in, buf, resp_len, NULL, NULL, NULL))
    {
        g_free(buf);
        return NULL;
    }
    return buf;
}

static gboolean extract_json_int64(const char *obj, const char *key, gint64 *out_val)
{
    g_autofree char *needle = g_strdup_printf("\"%s\"", key);
    const char *p = strstr(obj, needle);
    if (!p)
        return FALSE;
    p = strchr(p + strlen(needle), ':');
    if (!p)
        return FALSE;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    *out_val = g_ascii_strtoll(p, NULL, 10);
    return TRUE;
}

static gboolean extract_json_bool(const char *obj, const char *key, gboolean def_val)
{
    g_autofree char *needle = g_strdup_printf("\"%s\"", key);
    const char *p = strstr(obj, needle);
    if (!p)
        return def_val;
    p = strchr(p + strlen(needle), ':');
    if (!p)
        return def_val;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (g_str_has_prefix(p, "true")) return TRUE;
    if (g_str_has_prefix(p, "false")) return FALSE;
    return def_val;
}

static gint64 find_view_id_in_json(const char *json, const char *app_id, const char *title, int win_idx)
{
    if (!json)
        return -1;

    const char *cursor = json;
    GArray *ids = g_array_new(FALSE, FALSE, sizeof(gint64));
    int title_match_idx = -1;

    while ((cursor = strstr(cursor, "\"app-id\"")) != NULL)
    {
        const char *obj_start = cursor;
        int depth = 0;
        while (obj_start > json)
        {
            if (*obj_start == '}') depth++;
            else if (*obj_start == '{')
            {
                if (depth == 0) break;
                depth--;
            }
            obj_start--;
        }

        const char *obj_end = obj_start;
        depth = 0;
        while (*obj_end)
        {
            if (*obj_end == '{') depth++;
            else if (*obj_end == '}')
            {
                depth--;
                if (depth == 0) break;
            }
            obj_end++;
        }
        if (*obj_end != '}')
            break;

        g_autofree char *view_obj = g_strndup(obj_start, (gsize)(obj_end - obj_start + 1));
        cursor = obj_end + 1;

        const char *aid_p = strstr(view_obj, "\"app-id\"");
        if (!aid_p) continue;
        aid_p = strchr(aid_p + 8, '"');
        if (!aid_p) continue;
        aid_p++;
        const char *aid_end = strchr(aid_p, '"');
        if (!aid_end) continue;
        g_autofree char *v_aid = g_strndup(aid_p, (gsize)(aid_end - aid_p));

        if (!app_id_matches(app_id, v_aid))
            continue;

        gboolean mapped = extract_json_bool(view_obj, "mapped", TRUE);
        if (!mapped)
            continue;

        gint64 vid = -1;
        if (!extract_json_int64(view_obj, "id", &vid) || vid < 0)
            continue;

        if (title && *title != '\0' && strstr(view_obj, title) != NULL && title_match_idx < 0)
            title_match_idx = (int)ids->len;

        g_array_append_val(ids, vid);
    }

    gint64 chosen = -1;
    if (ids->len > 0)
    {
        if (win_idx >= 0 && (guint)win_idx < ids->len)
            chosen = g_array_index(ids, gint64, (guint)win_idx);
        else if (title_match_idx >= 0)
            chosen = g_array_index(ids, gint64, (guint)title_match_idx);
        else
            chosen = g_array_index(ids, gint64, 0);
    }

    g_array_free(ids, TRUE);
    return chosen;
}

/* Captures an unoccluded offscreen GdkPixbuf of a Wayfire view via blurred-decor's blurred/capture-view IPC */

GdkPixbuf *capture_wayfire_window_thumbnail(const char *app_id, const char *title, int win_idx, int target_w, int target_h)
{
if (!app_id || target_w <= 0 || target_h <= 0)
return NULL;
g_autofree char *views_json = send_wayfire_ipc_request("{\"method\":\"window-rules/list-views\"}");
if (!views_json)
return NULL;
gint64 vid = find_view_id_in_json(views_json, app_id, title, win_idx);
if (vid < 0)
return NULL;
g_autofree char *cap_req = g_strdup_printf(
"{\"method\":\"blurred/capture-view\",\"data\":{\"view_id\":%" G_GINT64_FORMAT ",\"width\":%d,\"height\":%d}}",
vid, target_w, target_h);
g_autofree char *cap_resp = send_wayfire_ipc_request(cap_req);
if (!cap_resp || strstr(cap_resp, "\"ok\"") == NULL)
    {
        if (!g_find_program_in_path("grim"))
            return NULL;
        g_autofree char *needle = g_strdup_printf("\"id\":%" G_GINT64_FORMAT, vid);
        const char *vp = strstr(views_json, needle);
        const char *gp = vp ? strstr(vp, "\"geometry\"") : NULL;
        gint64 gx = 0, gy = 0, gw = 0, gh = 0;
        if (gp && extract_json_int64(gp, "x", &gx) && extract_json_int64(gp, "y", &gy) &&
            extract_json_int64(gp, "width", &gw) && extract_json_int64(gp, "height", &gh) && gw > 10 && gh > 10)
        {
            g_autofree char *reg = g_strdup_printf("%" G_GINT64_FORMAT ",%" G_GINT64_FORMAT " %" G_GINT64_FORMAT "x%" G_GINT64_FORMAT, gx, gy, gw, gh);
            const char * const argv[] = {"grim", "-t", "jpeg", "-q", "80", "-g", reg, "-", NULL};
            g_autoptr(GBytes) bytes = NULL;
            GSubprocess *proc = g_subprocess_newv(argv, G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE, NULL);
            if (proc && g_subprocess_communicate(proc, NULL, NULL, &bytes, NULL, NULL) && bytes)
            {
                g_object_unref(proc);
                gsize blen = 0;
                const void *bdata = g_bytes_get_data(bytes, &blen);
                if (bdata && blen > 0)
                {
                    g_autoptr(GInputStream) st = g_memory_input_stream_new_from_data(bdata, (gssize)blen, NULL);
                    g_autoptr(GdkPixbuf) raw = gdk_pixbuf_new_from_stream(st, NULL, NULL);
                    if (raw)
                        return gdk_pixbuf_scale_simple(raw, target_w, target_h, GDK_INTERP_BILINEAR);
                }
            }
            else if (proc)
            {
                g_object_unref(proc);
            }
        }
        return NULL;
    }
    g_autofree char *png_path = g_strdup_printf("/tmp/blurred-thumb-%" G_GINT64_FORMAT ".png", vid);
if (!g_file_test(png_path, G_FILE_TEST_EXISTS))
return NULL;
GdkPixbuf *pb = gdk_pixbuf_new_from_file_at_scale(png_path, target_w, target_h, FALSE, NULL);
unlink(png_path);
return pb;
}
