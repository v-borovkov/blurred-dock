#include "dock.h"
#include <math.h>

static void cairo_squircle_path(cairo_t *cr, double x, double y, double w, double h, double rx, double ry, double n)
{
    if (rx > w / 2.0)
        rx = w / 2.0;
    if (ry > h / 2.0)
        ry = h / 2.0;

    const int steps = 200;
    const double exp_val = 2.0 / n;

    double cx_tr = x + w - rx, cy_tr = y + ry;
    double cx_br = x + w - rx, cy_br = y + h - ry;
    double cx_bl = x + rx, cy_bl = y + h - ry;
    double cx_tl = x + rx, cy_tl = y + ry;

    cairo_new_sub_path(cr);

    for (int i = 0; i <= steps; i++)
    {
        double t = -G_PI_2 + (G_PI_2 * i) / steps;
        double cos_t = cos(t), sin_t = sin(t);
        double px = cx_tr + rx * copysign(pow(fabs(cos_t), exp_val), cos_t);
        double py = cy_tr + ry * copysign(pow(fabs(sin_t), exp_val), sin_t);
        if (i == 0)
            cairo_move_to(cr, px, py);
        else
            cairo_line_to(cr, px, py);
    }

    for (int i = 0; i <= steps; i++)
    {
        double t = (G_PI_2 * i) / steps;
        double cos_t = cos(t), sin_t = sin(t);
        double px = cx_br + rx * copysign(pow(fabs(cos_t), exp_val), cos_t);
        double py = cy_br + ry * copysign(pow(fabs(sin_t), exp_val), sin_t);
        cairo_line_to(cr, px, py);
    }

    for (int i = 0; i <= steps; i++)
    {
        double t = G_PI_2 + (G_PI_2 * i) / steps;
        double cos_t = cos(t), sin_t = sin(t);
        double px = cx_bl + rx * copysign(pow(fabs(cos_t), exp_val), cos_t);
        double py = cy_bl + ry * copysign(pow(fabs(sin_t), exp_val), sin_t);
        cairo_line_to(cr, px, py);
    }

    for (int i = 0; i <= steps; i++)
    {
        double t = G_PI + (G_PI_2 * i) / steps;
        double cos_t = cos(t), sin_t = sin(t);
        double px = cx_tl + rx * copysign(pow(fabs(cos_t), exp_val), cos_t);
        double py = cy_tl + ry * copysign(pow(fabs(sin_t), exp_val), sin_t);
        cairo_line_to(cr, px, py);
    }

    cairo_close_path(cr);
}

void on_draw_dock_squircle(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data)
{
    (void)area;
    (void)data;
    if (width <= 0 || height <= 0)
        return;

    double pad = 2.0;
    double x = pad;
    double y = pad;
    double w = (double)width - pad * 2.0;
    double h = (double)height - pad * 2.0;
    if (w <= 0 || h <= 0)
        return;

    /* Asymmetric superellipse radii matching Blurred-files (longer radius along long axis) */
    double n = 3.8;
    double rx, ry;
    if (w >= h)
    {
        rx = MIN(w * 0.24, h * 0.72);
        ry = h * 0.44;
    }
    else
    {
        rx = w * 0.44;
        ry = MIN(h * 0.24, w * 0.72);
    }

    cairo_set_antialias(cr, CAIRO_ANTIALIAS_BEST);

    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_restore(cr);

    cairo_save(cr);
    cairo_squircle_path(cr, x + 1.0, y + 1.0, w - 2.0, h - 2.0, rx, ry, n);
    cairo_clip(cr);

    /* Exact 3-stop translucent slate-charcoal gradient from Blurred-files sidebar */
    cairo_pattern_t *sb_grad = cairo_pattern_create_linear(x, y, x + w, y + h);
    cairo_pattern_add_color_stop_rgba(sb_grad, 0.00, 44.0 / 255.0, 50.0 / 255.0, 64.0 / 255.0, 0.50);
    cairo_pattern_add_color_stop_rgba(sb_grad, 0.50, 28.0 / 255.0, 32.0 / 255.0, 42.0 / 255.0, 0.48);
    cairo_pattern_add_color_stop_rgba(sb_grad, 1.00, 16.0 / 255.0, 19.0 / 255.0, 26.0 / 255.0, 0.52);
    cairo_set_source(cr, sb_grad);
    cairo_paint(cr);
    cairo_pattern_destroy(sb_grad);

    /* Inner white specular glass bevel */
    cairo_squircle_path(cr, x + 1.2, y + 1.2, w - 2.4, h - 2.4, rx, ry, n);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.24);
    cairo_set_line_width(cr, 1.4);
    cairo_stroke(cr);

    cairo_restore(cr);

    /* Exact 2px warm orange gradient border from Blurred-files */
    cairo_save(cr);
    cairo_squircle_path(cr, x + 1.0, y + 1.0, w - 2.0, h - 2.0, rx, ry, n);

    cairo_pattern_t *rim_grad = cairo_pattern_create_linear(x, y, x + w, y + h);
    cairo_pattern_add_color_stop_rgba(rim_grad, 0.0, 1.00, 0.72, 0.34, 0.92);
    cairo_pattern_add_color_stop_rgba(rim_grad, 0.5, 1.00, 0.42, 0.00, 0.95);
    cairo_pattern_add_color_stop_rgba(rim_grad, 1.0, 0.82, 0.25, 0.00, 0.90);

    cairo_set_source(cr, rim_grad);
    cairo_set_line_width(cr, 2.0);
    cairo_stroke(cr);

    cairo_pattern_destroy(rim_grad);
    cairo_restore(cr);
}

void on_draw_launcher_squircle(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer data)
{
    (void)area;
    (void)data;
    if (width <= 0 || height <= 0)
        return;

    double pad = 2.0;
    double x = pad;
    double y = pad;
    double w = (double)width - pad * 2.0;
    double h = (double)height - pad * 2.0;
    if (w <= 0 || h <= 0)
        return;

    /* Exact Blurred-files superellipse proportions */
    double n = 3.8;
    double rx = w * 0.41;
    double ry = 88.0;

    cairo_set_antialias(cr, CAIRO_ANTIALIAS_BEST);

    cairo_save(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
    cairo_paint(cr);
    cairo_restore(cr);

    cairo_save(cr);
    cairo_squircle_path(cr, x + 1.0, y + 1.0, w - 2.0, h - 2.0, rx, ry, n);
    cairo_clip(cr);

    /* Exact 3-stop translucent slate-charcoal gradient from Blurred-files */
    cairo_pattern_t *sb_grad = cairo_pattern_create_linear(x, y, x + w, y + h);
    cairo_pattern_add_color_stop_rgba(sb_grad, 0.00, 44.0 / 255.0, 50.0 / 255.0, 64.0 / 255.0, 0.48);
    cairo_pattern_add_color_stop_rgba(sb_grad, 0.50, 28.0 / 255.0, 32.0 / 255.0, 42.0 / 255.0, 0.45);
    cairo_pattern_add_color_stop_rgba(sb_grad, 1.00, 16.0 / 255.0, 19.0 / 255.0, 26.0 / 255.0, 0.50);
    cairo_set_source(cr, sb_grad);
    cairo_paint(cr);
    cairo_pattern_destroy(sb_grad);

    /* Inner white specular glass bevel */
    cairo_squircle_path(cr, x + 1.2, y + 1.2, w - 2.4, h - 2.4, rx, ry, n);
    cairo_set_source_rgba(cr, 1.0, 1.0, 1.0, 0.24);
    cairo_set_line_width(cr, 1.4);
    cairo_stroke(cr);

    cairo_restore(cr);

    /* Exact 2px warm orange gradient border (#FFB857 -> #FF6B00 -> #D14000) */
    cairo_save(cr);
    cairo_squircle_path(cr, x + 1.0, y + 1.0, w - 2.0, h - 2.0, rx, ry, n);

    cairo_pattern_t *rim_grad = cairo_pattern_create_linear(x, y, x + w, y + h);
    cairo_pattern_add_color_stop_rgba(rim_grad, 0.0, 1.00, 0.72, 0.34, 0.92);
    cairo_pattern_add_color_stop_rgba(rim_grad, 0.5, 1.00, 0.42, 0.00, 0.95);
    cairo_pattern_add_color_stop_rgba(rim_grad, 1.0, 0.82, 0.25, 0.00, 0.90);

    cairo_set_source(cr, rim_grad);
    cairo_set_line_width(cr, 2.0);
    cairo_stroke(cr);

    cairo_pattern_destroy(rim_grad);
    cairo_restore(cr);
}