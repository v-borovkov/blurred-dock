#include "dock.h"
#include <math.h>
#include <ctype.h>
#include <string.h>

typedef struct {
    const char *p;
    gboolean has_op;
    gboolean error;
} SmartMathParser;

static void skip_ws(SmartMathParser *mp)
{
    while (*mp->p && g_ascii_isspace(*mp->p))
        mp->p++;
}

static double parse_expr(SmartMathParser *mp);

static double parse_primary(SmartMathParser *mp)
{
    skip_ws(mp);
    if (*mp->p == '(')
    {
        mp->p++;
        double v = parse_expr(mp);
        skip_ws(mp);
        if (*mp->p == ')')
            mp->p++;
        else
            mp->error = TRUE;
        return v;
    }

    if (g_ascii_isalpha(*mp->p) || strncmp(mp->p, "√", 3) == 0)
    {
        if (strncmp(mp->p, "√", 3) == 0)
        {
            mp->p += 3;
            mp->has_op = TRUE;
            double v = parse_primary(mp);
            if (v < 0.0) { mp->error = TRUE; return 0.0; }
            return sqrt(v);
        }
        const char *start = mp->p;
        while (g_ascii_isalnum(*mp->p) || *mp->p == '_')
            mp->p++;
        size_t len = (size_t)(mp->p - start);
        if (len == 2 && g_ascii_strncasecmp(start, "pi", 2) == 0)
            return G_PI;
        if (len == 1 && (*start == 'e' || *start == 'E'))
            return G_E;

        skip_ws(mp);
        if (*mp->p != '(')
        {
            mp->error = TRUE;
            return 0.0;
        }
        mp->p++;
        double arg = parse_expr(mp);
        skip_ws(mp);
        if (*mp->p == ')')
            mp->p++;
        else
        {
            mp->error = TRUE;
            return 0.0;
        }
        mp->has_op = TRUE;
        if (len == 4 && g_ascii_strncasecmp(start, "sqrt", 4) == 0)
        {
            if (arg < 0.0) { mp->error = TRUE; return 0.0; }
            return sqrt(arg);
        }
        if (len == 3 && g_ascii_strncasecmp(start, "sin", 3) == 0)
            return sin(arg * G_PI / 180.0);
        if (len == 3 && g_ascii_strncasecmp(start, "cos", 3) == 0)
            return cos(arg * G_PI / 180.0);
        if (len == 3 && g_ascii_strncasecmp(start, "tan", 3) == 0)
            return tan(arg * G_PI / 180.0);
        if (len == 2 && g_ascii_strncasecmp(start, "ln", 2) == 0)
        {
            if (arg <= 0.0) { mp->error = TRUE; return 0.0; }
            return log(arg);
        }
        if (len == 3 && g_ascii_strncasecmp(start, "log", 3) == 0)
        {
            if (arg <= 0.0) { mp->error = TRUE; return 0.0; }
            return log10(arg);
        }
        mp->error = TRUE;
        return 0.0;
    }

    if (g_ascii_isdigit(*mp->p) || *mp->p == '.')
    {
        char *endp = NULL;
        double v = g_ascii_strtod(mp->p, &endp);
        if (endp == mp->p)
        {
            mp->error = TRUE;
            return 0.0;
        }
        mp->p = endp;
        return v;
    }

    mp->error = TRUE;
    return 0.0;
}

static double parse_unary(SmartMathParser *mp)
{
    skip_ws(mp);
    if (*mp->p == '+')
    {
        mp->p++;
        return parse_unary(mp);
    }
    if (*mp->p == '-')
    {
        mp->p++;
        return -parse_unary(mp);
    }
    return parse_primary(mp);
}

static double parse_power(SmartMathParser *mp)
{
    double left = parse_unary(mp);
    skip_ws(mp);
    if (*mp->p == '^')
    {
        mp->p++;
        mp->has_op = TRUE;
        double right = parse_power(mp);
        return pow(left, right);
    }
    return left;
}

static double parse_term(SmartMathParser *mp)
{
    double left = parse_power(mp);
    while (!mp->error)
    {
        skip_ws(mp);
        if (*mp->p == '*')
        {
            mp->p++;
            mp->has_op = TRUE;
            left *= parse_power(mp);
        }
        else if (strncmp(mp->p, "×", 2) == 0)
        {
            mp->p += 2;
            mp->has_op = TRUE;
            left *= parse_power(mp);
        }
        else if (*mp->p == '/')
        {
            mp->p++;
            mp->has_op = TRUE;
            double r = parse_power(mp);
            if (fabs(r) < 1e-15) { mp->error = TRUE; return 0.0; }
            left /= r;
        }
        else if (strncmp(mp->p, "÷", 2) == 0)
        {
            mp->p += 2;
            mp->has_op = TRUE;
            double r = parse_power(mp);
            if (fabs(r) < 1e-15) { mp->error = TRUE; return 0.0; }
            left /= r;
        }
        else if (*mp->p == '%')
        {
            mp->p++;
            mp->has_op = TRUE;
            double r = parse_power(mp);
            if (fabs(r) < 1e-15) { mp->error = TRUE; return 0.0; }
            left = fmod(left, r);
        }
        else
            break;
    }
    return left;
}

static double parse_expr(SmartMathParser *mp)
{
    double left = parse_term(mp);
    while (!mp->error)
    {
        skip_ws(mp);
        if (*mp->p == '+')
        {
            mp->p++;
            mp->has_op = TRUE;
            left += parse_term(mp);
        }
        else if (*mp->p == '-')
        {
            mp->p++;
            mp->has_op = TRUE;
            left -= parse_term(mp);
        }
        else
            break;
    }
    return left;
}

gboolean launcher_eval_math(const char *query, char *out_buf, size_t out_len)
{
    if (!query || !out_buf || out_len == 0)
        return FALSE;

    SmartMathParser mp = {query, FALSE, FALSE};
    double val = parse_expr(&mp);
    skip_ws(&mp);
    if (mp.error || *mp.p != '\0' || !mp.has_op || !isfinite(val))
        return FALSE;

    if (fabs(val - round(val)) < 1e-11 && fabs(val) < 1e14)
        g_snprintf(out_buf, out_len, "%.0f", round(val));
    else
        g_snprintf(out_buf, out_len, "%.10g", val);
    return TRUE;
}

static int levenshtein_bounded(const char *s1, int len1, const char *s2, int len2)
{
    if (abs(len1 - len2) > 3)
        return 99;
    if (len1 > 32) len1 = 32;
    if (len2 > 32) len2 = 32;

    int prev[33], curr[33];
    for (int j = 0; j <= len2; j++)
        prev[j] = j;

    for (int i = 1; i <= len1; i++)
    {
        curr[0] = i;
        for (int j = 1; j <= len2; j++)
        {
            int cost = (g_ascii_tolower(s1[i - 1]) == g_ascii_tolower(s2[j - 1])) ? 0 : 1;
            int del = prev[j] + 1;
            int ins = curr[j - 1] + 1;
            int sub = prev[j - 1] + cost;
            int m = (del < ins) ? del : ins;
            curr[j] = (sub < m) ? sub : m;
        }
        memcpy(prev, curr, sizeof(int) * (size_t)(len2 + 1));
    }
    return prev[len2];
}

static gboolean is_stop_word(const char *w)
{
    static const char * const stops[] = {
        "where", "is", "are", "installed", "located", "path", "of", "to", "the",
        "a", "an", "my", "me", "find", "show", "open", "launch", "start",
        "last", "latest", "recent", "file", "files", "folder", "from", "with", NULL
    };
    for (int i = 0; stops[i] != NULL; i++)
    {
        if (strcmp(w, stops[i]) == 0)
            return TRUE;
    }
    return FALSE;
}

/* Extracts core keywords from conversational sentences (e.g. "where is blurred calculator installed?" -> "blurred calculator") */
char *launcher_extract_keywords(const char *query)
{
    if (!query || *query == '\0')
        return g_strdup("");

    g_autofree char *low = g_utf8_strdown(query, -1);
    g_strdelimit(low, "-_.,?!:;\"'()", ' ');
    g_auto(GStrv) words = g_strsplit(low, " ", 24);
    GString *out = g_string_new("");

    for (int i = 0; words[i] != NULL; i++)
    {
        if (*words[i] == '\0' || is_stop_word(words[i]))
            continue;
        if (out->len > 0)
            g_string_append_c(out, ' ');
        g_string_append(out, words[i]);
    }
    if (out->len == 0)
    {
        g_string_free(out, TRUE);
        g_autofree char *fallback = g_strstrip(g_strdup(low));
        return g_strdup(fallback);
    }
    return g_string_free(out, FALSE);
}

int launcher_fuzzy_score(const char *query, const char *candidate)
{
    if (!query || *query == '\0')
        return 1;
    if (!candidate || *candidate == '\0')
        return 0;

    g_autofree char *q_kw = launcher_extract_keywords(query);
    g_autofree char *c_raw = g_utf8_strdown(candidate, -1);
    g_autofree char *c = g_strdelimit(g_strdup(c_raw), "-_.", ' ');
    g_strstrip(c);

    if (*q_kw == '\0')
        return 1;

    if (strcmp(q_kw, c) == 0)
        return 1000;
    if (g_str_has_prefix(c, q_kw))
        return 880;

    const char *sub = strstr(c, q_kw);
    if (sub)
        return (sub == c || *(sub - 1) == ' ') ? 800 : 720;

    /* Ordered subsequence match (only for short 1-token lazy abbreviations like "blfl") */
    if (strchr(q_kw, ' ') == NULL && strlen(q_kw) <= 8)
    {
        const char *qp = q_kw;
        const char *cp = c;
        int word_hits = 0;
        while (*qp && *cp)
        {
            if (*qp == *cp)
            {
                if (cp == c || *(cp - 1) == ' ')
                    word_hits++;
                qp++;
            }
            cp++;
        }
        if (*qp == '\0')
            return 560 + word_hits * 35;
    }

    /* Multi-token typo tolerance */
    g_auto(GStrv) q_words = g_strsplit(q_kw, " ", 8);
    g_auto(GStrv) c_words = g_strsplit(c, " ", 16);
    int total_score = 0;
    int q_count = 0;

    for (int qi = 0; q_words[qi] != NULL; qi++)
    {
        const char *qw = q_words[qi];
        int qlen = (int)strlen(qw);
        if (qlen == 0)
            continue;
        q_count++;

        int best_word_score = 0;
        int max_typos = (qlen >= 6) ? 2 : ((qlen >= 3) ? 1 : 0);

        for (int ci = 0; c_words[ci] != NULL; ci++)
        {
            const char *cw = c_words[ci];
            int wlen = (int)strlen(cw);
            if (wlen == 0)
                continue;

            if (strcmp(qw, cw) == 0)
                best_word_score = MAX(best_word_score, 320);
            else if (g_str_has_prefix(cw, qw))
                best_word_score = MAX(best_word_score, 260);
            else if (max_typos > 0)
            {

int dist = levenshtein_bounded(qw, qlen, cw, wlen);
if (dist <= max_typos)
best_word_score = MAX(best_word_score, 220 - dist * 55);
}
}
if (best_word_score == 0)
return 0;
total_score += best_word_score;
}
return (q_count > 0) ? (300 + total_score / q_count) : 0;
}
/* Resolves "where is  installed?" to binary + desktop paths */
GPtrArray *launcher_find_install_locations(const char *query)
{
if (!query)
return NULL;
g_autofree char *low = g_utf8_strdown(query, -1);
if (strstr(low, "where ") == NULL && strstr(low, "installed") == NULL && strstr(low, "which ") == NULL)
return NULL;
g_autofree char *kw = launcher_extract_keywords(query);
if (!kw || strlen(kw) < 2)
return NULL;
GPtrArray *results = g_ptr_array_new_with_free_func(g_free);
/* Try hyphenated, underscored, and spaceless binary names */
g_autofree char *bin_dash  = g_strdelimit(g_strdup(kw), " ", '-');
g_autofree char *bin_under = g_strdelimit(g_strdup(kw), " ", '_');
g_auto(GStrv) parts = g_strsplit(kw, " ", 8);
g_autofree char *bin_flat  = g_strjoinv("", parts);
const char *candidates[] = {bin_under, bin_dash, bin_flat, NULL};
for (int i = 0; candidates[i] != NULL; i++)
{
char *found = g_find_program_in_path(candidates[i]);
if (!found)
{
char *p1 = g_build_filename("/usr/local/bin", candidates[i], NULL);
if (g_file_test(p1, G_FILE_TEST_IS_EXECUTABLE))
found = p1;
else
g_free(p1);
}
if (found)
{
gboolean dup = FALSE;
for (guint j = 0; j < results->len; j++)
{
if (strcmp(g_ptr_array_index(results, j), found) == 0)
dup = TRUE;
}
if (!dup)
g_ptr_array_add(results, found);
else
g_free(found);
}
}
/* Also check matching .desktop entries */
GList *apps = g_app_info_get_all();
for (GList *l = apps; l != NULL; l = l->next)
{
GDesktopAppInfo *dai = G_DESKTOP_APP_INFO(l->data);
const char *name = g_app_info_get_display_name(G_APP_INFO(dai));
if (name && launcher_fuzzy_score(kw, name) >= 500)
{
const char *fname = g_desktop_app_info_get_filename(dai);
if (fname)
g_ptr_array_add(results, g_strdup(fname));
}
}
g_list_free_full(apps, g_object_unref);
if (results->len == 0)
{
g_ptr_array_free(results, TRUE);
return NULL;
}
return results;
}
static gint compare_recent_items(gconstpointer a, gconstpointer b)
{
GtkRecentInfo *ra = *(GtkRecentInfo **)a;
GtkRecentInfo *rb = *(GtkRecentInfo **)b;
GDateTime *ta = gtk_recent_info_get_modified(ra);
GDateTime *tb = gtk_recent_info_get_modified(rb);
if (!ta || !tb)
return 0;
return g_date_time_compare(tb, ta);
}
/* Resolves "open last libre office file" / "recent pdf" from GtkRecentManager */
GPtrArray *launcher_find_recent_files(const char *query)
{
if (!query)
return NULL;
g_autofree char *low = g_utf8_strdown(query, -1);
gboolean is_recent_intent = (strstr(low, "last ") != NULL || strstr(low, "latest ") != NULL ||
strstr(low, "recent ") != NULL ||
(strstr(low, "open ") != NULL && strstr(low, "file") != NULL));
if (!is_recent_intent)
return NULL;
g_autofree char *kw = launcher_extract_keywords(query);
g_auto(GStrv) kw_parts = g_strsplit(kw, " ", 8);
g_autofree char *kw_joined = g_strjoinv("", kw_parts);
GtkRecentManager *rm = gtk_recent_manager_get_default();
if (!rm)
return NULL;
GList *items = gtk_recent_manager_get_items(rm);
GPtrArray *matched = g_ptr_array_new_with_free_func((GDestroyNotify)gtk_recent_info_unref);
for (GList *l = items; l != NULL; l = l->next)
{
GtkRecentInfo *ri = (GtkRecentInfo *)l->data;
if (!gtk_recent_info_is_local(ri))
{
gtk_recent_info_unref(ri);
continue;
}
const char *uri = gtk_recent_info_get_uri(ri);
g_autofree char *path = uri ? g_filename_from_uri(uri, NULL, NULL) : NULL;
if (!path || !g_file_test(path, G_FILE_TEST_EXISTS))
{
gtk_recent_info_unref(ri);
continue;
}
gboolean ok = (*kw_joined == '\0');
if (!ok)
{
g_autofree char *path_low = g_utf8_strdown(path, -1);
if (strstr(path_low, kw_joined) != NULL)
ok = TRUE;
/* Check registering applications (e.g. "libreoffice", "soffice", "blurred_editor") */
if (!ok)
{
gsize n_apps = 0;
g_auto(GStrv) reg_apps = gtk_recent_info_get_applications(ri, &n_apps);
for (gsize ai = 0; reg_apps && reg_apps[ai] != NULL; ai++)
{
g_autofree char *alow = g_utf8_strdown(reg_apps[ai], -1);
if (strstr(alow, kw_joined) != NULL ||
(strstr(kw_joined, "libreoffice") != NULL &&
(strstr(alow, "libreoffice") != NULL || strstr(alow, "soffice") != NULL)))
{
ok = TRUE;
break;
}
}
}
/* Check Office extensions if user asked for libreoffice / office */
if (!ok && (strstr(kw_joined, "libreoffice") != NULL || strstr(kw_joined, "office") != NULL))
{
if (g_str_has_suffix(path_low, ".odt") || g_str_has_suffix(path_low, ".ods") ||
g_str_has_suffix(path_low, ".odp") || g_str_has_suffix(path_low, ".doc") ||
g_str_has_suffix(path_low, ".docx") || g_str_has_suffix(path_low, ".xls") ||
g_str_has_suffix(path_low, ".xlsx") || g_str_has_suffix(path_low, ".ppt") ||
g_str_has_suffix(path_low, ".pptx"))
ok = TRUE;
}
}
if (ok)
g_ptr_array_add(matched, ri);
else
gtk_recent_info_unref(ri);
}
g_list_free(items);
g_ptr_array_sort(matched, compare_recent_items);
GPtrArray *paths = g_ptr_array_new_with_free_func(g_free);
for (guint i = 0; i < matched->len && i < 6; i++)
{
GtkRecentInfo *ri = g_ptr_array_index(matched, i);
char *p = g_filename_from_uri(gtk_recent_info_get_uri(ri), NULL, NULL);
if (p)
g_ptr_array_add(paths, p);
}
g_ptr_array_free(matched, TRUE);
if (paths->len == 0)
{
g_ptr_array_free(paths, TRUE);
return NULL;
}
return paths;
}
/* Parses natural-language queries like "find me a screenshot from yesterday" into a find argv */
char **launcher_build_nl_find_argv(const char *query, const char *home_dir)
{
if (!query || !home_dir)
return NULL;
g_autofree char *q = g_utf8_strdown(query, -1);
g_strstrip(q);
gboolean has_screenshot = (strstr(q, "screenshot") != NULL);
gboolean has_image      = (strstr(q, "image") != NULL || strstr(q, "photo") != NULL || strstr(q, "picture") != NULL);
gboolean has_pdf        = (strstr(q, "pdf") != NULL);
gboolean has_video      = (strstr(q, "video") != NULL || strstr(q, "recording") != NULL);
gboolean has_doc        = (strstr(q, "document") != NULL || strstr(q, "note") != NULL || strstr(q, "text") != NULL);
gboolean has_code       = (strstr(q, "code") != NULL || strstr(q, "script") != NULL);
gboolean has_today      = (strstr(q, "today") != NULL);
gboolean has_yesterday  = (strstr(q, "yesterday") != NULL);
gboolean has_week       = (strstr(q, "week") != NULL || strstr(q, "recent") != NULL || strstr(q, "latest") != NULL);
gboolean has_intent = (strstr(q, "find ") != NULL || strstr(q, "show ") != NULL ||
strstr(q, "search ") != NULL || strstr(q, "from ") != NULL ||
has_screenshot || has_today || has_yesterday || has_week);
if (!has_intent)
return NULL;
gboolean any_filter = (has_screenshot || has_image || has_pdf || has_video || has_doc || has_code ||
has_today || has_yesterday || has_week);
if (!any_filter)
return NULL;
GPtrArray *args = g_ptr_array_new_with_free_func(g_free);
g_ptr_array_add(args, g_strdup("find"));
g_ptr_array_add(args, g_strdup(home_dir));
g_ptr_array_add(args, g_strdup("-maxdepth"));
g_ptr_array_add(args, g_strdup("4"));
g_ptr_array_add(args, g_strdup("-not"));
g_ptr_array_add(args, g_strdup("-path"));
g_ptr_array_add(args, g_strdup("/.*"));
g_ptr_array_add(args, g_strdup("-type"));
g_ptr_array_add(args, g_strdup("f"));
if (has_today)
{
g_ptr_array_add(args, g_strdup("-mmin"));
g_ptr_array_add(args, g_strdup("-1440"));
}
else if (has_yesterday)
{
g_ptr_array_add(args, g_strdup("-mmin"));
g_ptr_array_add(args, g_strdup("-2880"));
}
else if (has_week)
{
g_ptr_array_add(args, g_strdup("-mtime"));
g_ptr_array_add(args, g_strdup("-7"));
}
if (has_screenshot)
{
g_ptr_array_add(args, g_strdup("("));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("screenshot"));
g_ptr_array_add(args, g_strdup("-o"));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("grim"));
g_ptr_array_add(args, g_strdup("-o"));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.png"));
g_ptr_array_add(args, g_strdup(")"));
}
else if (has_image)
{
g_ptr_array_add(args, g_strdup("("));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.png"));
g_ptr_array_add(args, g_strdup("-o"));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.jpg"));
g_ptr_array_add(args, g_strdup("-o"));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.jpeg"));
g_ptr_array_add(args, g_strdup("-o"));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.webp"));
g_ptr_array_add(args, g_strdup(")"));
}
else if (has_pdf)
{
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.pdf"));
}
else if (has_video)
{
g_ptr_array_add(args, g_strdup("("));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.mp4"));
g_ptr_array_add(args, g_strdup("-o"));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.mkv"));
g_ptr_array_add(args, g_strdup("-o"));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.webm"));
g_ptr_array_add(args, g_strdup(")"));
}
else if (has_doc)
{
g_ptr_array_add(args, g_strdup("("));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.pdf"));
g_ptr_array_add(args, g_strdup("-o"));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.md"));
g_ptr_array_add(args, g_strdup("-o"));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.txt"));
g_ptr_array_add(args, g_strdup(")"));
}
else if (has_code)
{
g_ptr_array_add(args, g_strdup("("));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.c"));
g_ptr_array_add(args, g_strdup("-o"));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.h"));
g_ptr_array_add(args, g_strdup("-o"));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.py"));
g_ptr_array_add(args, g_strdup("-o"));
g_ptr_array_add(args, g_strdup("-iname"));
g_ptr_array_add(args, g_strdup("*.sh"));
g_ptr_array_add(args, g_strdup(")"));
}
g_ptr_array_add(args, NULL);
return (char **)g_ptr_array_free(args, FALSE);
}

static const char *detect_terminal_bin(void)
{
    const char * const terms[] = {"foot", "kitty", "alacritty", "wezterm", "gnome-terminal", "konsole", "xterm", NULL};
    for (int i = 0; terms[i] != NULL; i++)
    {
        if (g_find_program_in_path(terms[i]))
            return terms[i];
    }
    return "foot";
}

static char *build_pkg_command(const char *op, const char *pkg_or_null)
{
    gboolean has_zypper = (g_find_program_in_path("zypper") != NULL);
    gboolean has_dnf    = (g_find_program_in_path("dnf") != NULL);
    gboolean has_apt    = (g_find_program_in_path("apt") != NULL);
    gboolean has_pacman = (g_find_program_in_path("pacman") != NULL);

    if (strcmp(op, "update") == 0)
    {
        if (has_zypper) return g_strdup("sudo zypper dup");
        if (has_dnf)    return g_strdup("sudo dnf upgrade");
        if (has_apt)    return g_strdup("sudo apt update && sudo apt upgrade");
        if (has_pacman) return g_strdup("sudo pacman -Syu");
        return g_strdup("sudo zypper dup");
    }
    if (strcmp(op, "remove") == 0 && pkg_or_null)
    {
        if (has_zypper) return g_strdup_printf("sudo zypper remove %s", pkg_or_null);
        if (has_dnf)    return g_strdup_printf("sudo dnf remove %s", pkg_or_null);
        if (has_apt)    return g_strdup_printf("sudo apt remove %s", pkg_or_null);
        if (has_pacman) return g_strdup_printf("sudo pacman -Rns %s", pkg_or_null);
        return g_strdup_printf("sudo zypper remove %s", pkg_or_null);
    }
    if (pkg_or_null)
    {
        if (has_zypper) return g_strdup_printf("sudo zypper install %s", pkg_or_null);
        if (has_dnf)    return g_strdup_printf("sudo dnf install %s", pkg_or_null);
        if (has_apt)    return g_strdup_printf("sudo apt install %s", pkg_or_null);
        if (has_pacman) return g_strdup_printf("sudo pacman -S %s", pkg_or_null);
        return g_strdup_printf("sudo zypper install %s", pkg_or_null);
    }
    return NULL;
}

static char *resolve_owning_package_for_app_query(const char *raw_target)
{
    if (!raw_target || *raw_target == '\0')
        return NULL;

    GList *apps = g_app_info_get_all();
    GAppInfo *best_ai = NULL;
    int best_score = 0;

    for (GList *l = apps; l != NULL; l = l->next)
    {
        GAppInfo *ai = G_APP_INFO(l->data);
        const char *name = g_app_info_get_display_name(ai);
        int sc = name ? launcher_fuzzy_score(raw_target, name) : 0;
        if (sc > best_score)
        {
            best_score = sc;
            best_ai = ai;
        }
    }

    char *resolved_pkg = NULL;
    if (best_ai && best_score >= 450)
    {
        /* 1. Detect Flatpak apps so we never suggest removing the "flatpak" runtime! */
        const char *cmdline = g_app_info_get_commandline(best_ai);
        g_autofree char *x_flatpak = G_IS_DESKTOP_APP_INFO(best_ai)
            ? g_desktop_app_info_get_string(G_DESKTOP_APP_INFO(best_ai), "X-Flatpak")
            : NULL;
        if (x_flatpak && *x_flatpak)
        {
            g_list_free_full(apps, g_object_unref);
            return g_strdup_printf("flatpak:%s", g_strstrip(x_flatpak));
        }
        if (cmdline && strstr(cmdline, "flatpak") != NULL && strstr(cmdline, "run ") != NULL)
        {
            const char *rp = strstr(cmdline, "run ") + 4;
            while (*rp == ' ' || *rp == '-')
            {
                while (*rp && *rp != ' ') rp++;
                while (*rp == ' ') rp++;
            }
            GString *fid = g_string_new("");
            while (*rp && (g_ascii_isalnum(*rp) || *rp == '.' || *rp == '-' || *rp == '_'))
            {
                g_string_append_c(fid, *rp);
                rp++;
            }
            if (fid->len > 0)
            {
                g_list_free_full(apps, g_object_unref);
                g_autofree char *id_str = g_string_free(fid, FALSE);
                return g_strdup_printf("flatpak:%s", id_str);
            }
            g_string_free(fid, TRUE);
        }

        const char *exe = g_app_info_get_executable(best_ai);
        g_autofree char *bin_path = exe ? g_find_program_in_path(exe) : NULL;
        if (bin_path)
        {
            g_autofree char *out = NULL;
            if (g_find_program_in_path("rpm"))
            {
                const char * const argv[] = {"rpm", "-qf", "--qf", "%{NAME}", bin_path, NULL};
                if (g_spawn_sync(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL,
                                 NULL, NULL, &out, NULL, NULL, NULL) && out && *out && !strstr(out, "not owned"))
                {
                    resolved_pkg = g_strstrip(g_steal_pointer(&out));
                }
            }
            else if (g_find_program_in_path("dpkg"))
            {
                const char * const argv[] = {"dpkg", "-S", bin_path, NULL};
                if (g_spawn_sync(NULL, (char **)argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL,
                                 NULL, NULL, &out, NULL, NULL, NULL) && out)
                {
                    char *colon = strchr(out, ':');
                    if (colon) *colon = '\0';
                    resolved_pkg = g_strstrip(g_steal_pointer(&out));
                }
            }
            if (!resolved_pkg && exe)
                resolved_pkg = g_path_get_basename(exe);
        }
    }

    g_list_free_full(apps, g_object_unref);
    return resolved_pkg;
}

static char *extract_package_target(const char *q_low, gboolean *out_is_remove)
{
    if (out_is_remove) *out_is_remove = FALSE;
    const char *p = NULL;
    if ((p = strstr(q_low, "install ")) != NULL && strstr(q_low, "installed") == NULL && strstr(q_low, "uninstall") == NULL)
        p += 8;
    else if ((p = strstr(q_low, "uninstall ")) != NULL)
    {
        if (out_is_remove) *out_is_remove = TRUE;
        p += 10;
    }
    else if ((p = strstr(q_low, "remove ")) != NULL)
    {
        if (out_is_remove) *out_is_remove = TRUE;
        p += 7;
    }
    else if ((p = strstr(q_low, "delete ")) != NULL)
    {
        if (out_is_remove) *out_is_remove = TRUE;
        p += 7;
    }
    else
        return NULL;

    while (*p == ' ') p++;
    if (g_str_has_prefix(p, "a package ")) p += 10;
    else if (g_str_has_prefix(p, "the package ")) p += 12;
    else if (g_str_has_prefix(p, "package ")) p += 8;
    else if (g_str_has_prefix(p, "the app ")) p += 8;
    else if (g_str_has_prefix(p, "app ")) p += 4;
    while (*p == ' ') p++;

    g_autofree char *raw = g_strstrip(g_strdup(p));
    if (*raw == '\0')
        return NULL;

    /* For uninstall/remove, first resolve fuzzy app names ("calender" -> "Calendar" -> "gnome-calendar") */
    if (out_is_remove && *out_is_remove)
    {
        char *owned = resolve_owning_package_for_app_query(raw);
        if (owned)
            return owned;
    }

    GString *pkg = g_string_new("");
    for (const char *s = raw; *s && (g_ascii_isalnum(*s) || *s == '-' || *s == '_' || *s == '.' || *s == '+'); s++)
        g_string_append_c(pkg, *s);

    if (pkg->len == 0)
    {
        g_string_free(pkg, TRUE);
        return NULL;
    }
    return g_string_free(pkg, FALSE);
}

void launcher_action_free(gpointer data)
{
    LauncherAction *act = (LauncherAction *)data;
    if (!act)
        return;
    g_free(act->title);
    g_free(act->subtitle);
    g_free(act->icon_name);
    g_strfreev(act->argv);
    g_free(act);
}

static LauncherAction *make_action(const char *title, const char *subtitle, const char *icon_name, const char * const *argv)
{
    LauncherAction *act = g_new0(LauncherAction, 1);
    act->title = g_strdup(title);
    act->subtitle = g_strdup(subtitle);
    act->icon_name = g_strdup(icon_name);
    act->argv = g_strdupv((char **)argv);
    return act;
}

/* Maps hardware/troubleshooting/settings queries ("microphone", "micro not working", "display", "blur", etc.) to deep-linked actions */
GPtrArray *launcher_find_smart_actions(const char *query)
{
    if (!query || *query == '\0')
        return NULL;

    g_autofree char *q = g_utf8_strdown(query, -1);
    g_strstrip(q);
    if (strlen(q) < 3)
        return NULL;

    GPtrArray *list = g_ptr_array_new_with_free_func(launcher_action_free);

    /* Microphone / Audio troubleshooting & settings */
    if (strstr(q, "micro") != NULL || strstr(q, "mic ") != NULL || strcmp(q, "mic") == 0 ||
        strstr(q, "audio") != NULL || strstr(q, "sound") != NULL || strstr(q, "volume") != NULL ||
        strstr(q, "speaker") != NULL || strstr(q, "headphone") != NULL)
    {
        if (g_find_program_in_path("pavucontrol"))
        {
            const char * const a1[] = {"pavucontrol", "-t", "4", NULL};
            g_ptr_array_add(list, make_action(
                "Microphone & Input Devices (Audio Mixer)",
                "Check input level, port & mute state in PipeWire / PulseAudio",
                "audio-input-microphone-symbolic", a1));
        }
        if (g_find_program_in_path("wpctl"))
        {
            const char * const a2[] = {"wpctl", "set-mute", "@DEFAULT_AUDIO_SOURCE@", "0", NULL};
            g_ptr_array_add(list, make_action(
                "Unmute Default Microphone",
                "Run wpctl set-mute @DEFAULT_AUDIO_SOURCE@ 0",
                "microphone-sensitivity-high-symbolic", a2));
        }
        const char * const a0[] = {"blurred_settings", "--page", "sound", NULL};
        g_ptr_array_add(list, make_action(
            "Sound & Microphone Settings",
            "Select input mic, adjust gain & unmute in Blurred Control Center",
            "audio-input-microphone-symbolic", a0));
    }

    /* Display / Resolution / Refresh Rate */
    if (strstr(q, "display") != NULL || strstr(q, "monitor") != NULL || strstr(q, "resolution") != NULL ||
        strstr(q, "refresh") != NULL || strstr(q, "screen") != NULL || strstr(q, "scale") != NULL)
    {
        const char * const a[] = {"blurred_settings", "--page", "displays", NULL};
        g_ptr_array_add(list, make_action(
            "Display & Monitor Settings",
            "Adjust resolution, refresh rate, scale & layout",
            "video-display-symbolic", a));
    }

    /* Wallpaper */
    if (strstr(q, "wallpaper") != NULL || strstr(q, "background") != NULL)
    {
        const char * const a[] = {"blurred_settings", "--page", "wallpaper", NULL};
        g_ptr_array_add(list, make_action(
            "Wallpaper Settings",
            "Change desktop background in Blurred Control Center",
            "preferences-desktop-wallpaper-symbolic", a));
    }

    /* Icons & Cursors */
    if (strstr(q, "icon") != NULL || strstr(q, "cursor") != NULL)
    {
        const char * const a[] = {"blurred_settings", "--page", "icons", NULL};
        g_ptr_array_add(list, make_action(
            "Cursors & Icon Theme Settings",
            "Switch system icon and cursor themes",
            "preferences-desktop-theme-symbolic", a));
    }

    /* Blur / Glass / Theme / Squircle */
    if (strstr(q, "blur") != NULL || strstr(q, "glass") != NULL || strstr(q, "opacity") != NULL ||
        strstr(q, "squircle") != NULL || strstr(q, "shadow") != NULL || strstr(q, "accent") != NULL)
    {
        const char * const a1[] = {"blurred_settings", "--page", "blur", NULL};
        const char * const a2[] = {"blurred_settings", "--page", "appearance", NULL};
        g_ptr_array_add(list, make_action(
            "Blur & Wayfire Glass Settings",
            "Tune Kawase blur iterations & translucency",
            "preferences-system-symbolic", a1));
        g_ptr_array_add(list, make_action(
            "Appearance & Superellipse Geometry",
            "Customize accent gradient, light/dark mode & corner curvature",
            "preferences-desktop-appearance-symbolic", a2));
    }

    /* Dock & Panel */
    if (strstr(q, "dock") != NULL && strstr(q, "where") == NULL && strstr(q, "installed") == NULL)
    {
        const char * const a[] = {"blurred_settings", "--page", "dock", NULL};
        g_ptr_array_add(list, make_action(
            "Dock Settings",
            "Configure dock edge position, icon size & auto-hide",
            "view-app-grid-symbolic", a));
    }
    if (strstr(q, "panel") != NULL || strstr(q, "wifi") != NULL || strstr(q, "network") != NULL || strstr(q, "bluetooth") != NULL)
    {
        const char * const a[] = {"blurred_settings", "--page", "panel", NULL};
        g_ptr_array_add(list, make_action(
            "Panel & System Tray Settings",
            "Configure top bar widgets & network/audio applets",
            "preferences-system-network-symbolic", a));
    }

    if (strstr(q, "about") != NULL || strstr(q, "system") != NULL || strstr(q, "specs") != NULL ||
        strstr(q, "fastfetch") != NULL || strstr(q, "neofetch") != NULL || strstr(q, "hardware") != NULL ||
        strstr(q, "kernel") != NULL || strstr(q, "cpu") != NULL || strstr(q, "gpu") != NULL)
    {
        const char * const a[] = {"blurred_settings", "--page", "system", NULL};
        g_ptr_array_add(list, make_action(
            "About & System Information",
            "View OS, kernel, CPU, GPU, memory & uptime specs",
            "computer-symbolic", a));
    }

    /* Package Install / Remove / System Update */
    gboolean is_rm_pkg = FALSE;
    g_autofree char *pkg_name = extract_package_target(q, &is_rm_pkg);
    if (pkg_name)
    {
        const char *term = detect_terminal_bin();
        gboolean is_fp = g_str_has_prefix(pkg_name, "flatpak:");
        const char *clean_target = is_fp ? (pkg_name + 8) : pkg_name;
        g_autofree char *cmd = is_fp
            ? g_strdup_printf("flatpak uninstall %s", clean_target)
            : build_pkg_command(is_rm_pkg ? "remove" : "install", clean_target);
        g_autofree char *sh_line = g_strdup_printf("%s; echo; read -p 'Press Enter to close...' _", cmd);
        g_autofree char *title = g_strdup_printf("%s %s \"%s\"",
                                               is_rm_pkg ? "Remove" : "Install",
                                               is_fp ? "Flatpak" : "Package",
                                               clean_target);
        g_autofree char *sub = g_strdup_printf("Run %s in %s", cmd, term);
        const char * const a[] = {term, "-e", "sh", "-c", sh_line, NULL};
        g_ptr_array_add(list, make_action(title, sub, "system-software-install-symbolic", a));
    }
    else if (strstr(q, "update system") != NULL || strstr(q, "upgrade system") != NULL ||
             strstr(q, "upgrade packages") != NULL || strstr(q, "update packages") != NULL)
    {
        const char *term = detect_terminal_bin();
        g_autofree char *cmd = build_pkg_command("update", NULL);
        g_autofree char *sh_line = g_strdup_printf("%s; echo; read -p 'Press Enter to close...' _", cmd);
        g_autofree char *sub = g_strdup_printf("Run %s in %s", cmd, term);
        const char * const a[] = {term, "-e", "sh", "-c", sh_line, NULL};
        g_ptr_array_add(list, make_action("Update System Packages", sub, "software-update-available-symbolic", a));
    }

    /* Screenshot capture */
    if (strstr(q, "take a screenshot") != NULL || strstr(q, "take screenshot") != NULL ||
        strstr(q, "capture screen") != NULL || strcmp(q, "screenshot") == 0)
    {
        const char * const a[] = {
            "sh", "-c",
            "mkdir -p ~/Pictures && F=~/Pictures/screenshot-$(date +%Y%m%d-%H%M%S).png && grim \"$F\" && blurred_viewer \"$F\"",
            NULL
        };
        g_ptr_array_add(list, make_action(
            "Take Fullscreen Screenshot",
            "Save PNG to ~/Pictures and open in Blurred Viewer",
            "camera-photo-symbolic", a));
    }

    /* Task Manager / Slow PC / RAM & CPU Usage */
    if (strstr(q, "task manager") != NULL || strstr(q, "kill process") != NULL ||
        strstr(q, "slow pc") != NULL || strstr(q, "ram usage") != NULL || strstr(q, "cpu usage") != NULL)
    {
        const char * const a[] = {"blurred_monitor", NULL};
        g_ptr_array_add(list, make_action(
            "Open Blurred System Monitor",
            "Inspect live CPU, memory, network & running processes",
            "utilities-system-monitor-symbolic", a));
    }

    /* Dark / Light Theme Quick Switch */
    if (strstr(q, "dark mode") != NULL || strstr(q, "light mode") != NULL || strstr(q, "switch theme") != NULL)
    {
        const char * const a[] = {"blurred_settings", "--page", "appearance", NULL};
        g_ptr_array_add(list, make_action(
            "Switch Dark / Light Appearance",
            "Open Appearance & Theme controls in Blurred Control Center",
            "preferences-desktop-appearance-symbolic", a));
    }

    /* Quick Folder Shortcuts */
    if (strstr(q, "downloads") != NULL || strstr(q, "documents") != NULL ||
        strstr(q, "pictures") != NULL || strstr(q, "home folder") != NULL)
    {
        const char *home = g_get_home_dir();
        g_autofree char *target_dir = NULL;
        const char *label = "Open Home Folder";
        if (strstr(q, "downloads") != NULL)
        {
            const char *d = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
            target_dir = d ? g_strdup(d) : g_build_filename(home, "Downloads", NULL);
            label = "Open Downloads Folder";
        }
        else if (strstr(q, "documents") != NULL)
        {
            const char *d = g_get_user_special_dir(G_USER_DIRECTORY_DOCUMENTS);
            target_dir = d ? g_strdup(d) : g_build_filename(home, "Documents", NULL);
            label = "Open Documents Folder";
        }
        else if (strstr(q, "pictures") != NULL)
        {
            const char *d = g_get_user_special_dir(G_USER_DIRECTORY_PICTURES);
            target_dir = d ? g_strdup(d) : g_build_filename(home, "Pictures", NULL);
            label = "Open Pictures Folder";
        }
        else if (home)
        {
            target_dir = g_strdup(home);
        }
        if (target_dir)
        {
            const char * const a[] = {"blurred_files", target_dir, NULL};
            g_ptr_array_add(list, make_action(label, target_dir, "folder-symbolic", a));
        }
    }

    /* Power & Session Shortcuts */
    if (strstr(q, "lock screen") != NULL || strstr(q, "lock pc") != NULL)
    {
        const char * const a[] = {"loginctl", "lock-session", NULL};
        g_ptr_array_add(list, make_action("Lock Screen", "Lock current Wayland session", "system-lock-screen-symbolic", a));
    }
    if (strstr(q, "sleep") != NULL || strstr(q, "suspend") != NULL)
    {
        const char * const a[] = {"systemctl", "suspend", NULL};
        g_ptr_array_add(list, make_action("Suspend / Sleep", "Put computer into low-power sleep", "weather-clear-night-symbolic", a));
    }
    if (strstr(q, "restart") != NULL || strstr(q, "reboot") != NULL)
    {
        const char * const a[] = {"systemctl", "reboot", NULL};
        g_ptr_array_add(list, make_action("Restart Computer", "Reboot system via systemd", "system-reboot-symbolic", a));
    }
    if (strstr(q, "shutdown") != NULL || strstr(q, "power off") != NULL || strstr(q, "turn off") != NULL)
    {
        const char * const a[] = {"systemctl", "poweroff", NULL};
        g_ptr_array_add(list, make_action("Power Off Computer", "Shut down system via systemd", "system-shutdown-symbolic", a));
    }

    if (list->len == 0)
    {
        g_ptr_array_free(list, TRUE);
        return NULL;
    }
    return list;
}
