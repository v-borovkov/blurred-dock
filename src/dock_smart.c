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
