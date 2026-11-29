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

/* Returns > 0 if query fuzzy/typo-matches candidate (higher = better match), 0 = no match */
int launcher_fuzzy_score(const char *query, const char *candidate)
{
    if (!query || *query == '\0')
        return 1;
    if (!candidate || *candidate == '\0')
        return 0;

    g_autofree char *q_raw = g_utf8_strdown(query, -1);
    g_autofree char *c_raw = g_utf8_strdown(candidate, -1);

    /* Normalize '-', '_', '.' to spaces so "blurred dock" == "blurred-dock" */
    g_autofree char *q = g_strdelimit(g_strdup(q_raw), "-_.", ' ');
    g_autofree char *c = g_strdelimit(g_strdup(c_raw), "-_.", ' ');
    g_strstrip(q);
    g_strstrip(c);
    if (*q == '\0')
        return 1;

    /* 1. Exact or prefix match */
    if (strcmp(q, c) == 0)
        return 1000;
    if (g_str_has_prefix(c, q))
        return 880;

    /* 2. Substring match */
    const char *sub = strstr(c, q);
    if (sub)
        return (sub == c || *(sub - 1) == ' ') ? 800 : 720;

    /* 3. Lazy ordered subsequence match (e.g. "blfl" -> "blurred files") */
    const char *qp = q;
    const char *cp = c;
    int word_hits = 0;
    while (*qp && *cp)
    {
        if (*qp == ' ')
        {
            qp++;
            continue;
        }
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

    /* 4. Multi-token typo tolerance: every word in query ("blured", "dock") must fuzzy-match a word in candidate */
    g_auto(GStrv) q_words = g_strsplit(q, " ", 8);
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
            {
                best_word_score = MAX(best_word_score, 320);
            }
            else if (g_str_has_prefix(cw, qw))
            {
                best_word_score = MAX(best_word_score, 260);
            }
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
    g_ptr_array_add(args, g_strdup("*/.*"));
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
        g_ptr_array_add(args, g_strdup("*screenshot*"));
        g_ptr_array_add(args, g_strdup("-o"));
        g_ptr_array_add(args, g_strdup("-iname"));
        g_ptr_array_add(args, g_strdup("*grim*"));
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
