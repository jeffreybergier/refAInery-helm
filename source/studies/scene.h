#define RF_DESIGN_STUDIES
#include "../shared/rooms.h"

static void face(Point a, Point b, Point d, Point e, Color k) {
    cairo_move_to(c, a.x, a.y);
    cairo_line_to(c, b.x, b.y);
    cairo_line_to(c, d.x, d.y);
    cairo_line_to(c, e.x, e.y);
    cairo_close_path(c);
    paint(k, 1);
    if (style == 2) {
        cairo_fill_preserve(c);
        paint(p.accent, .36);
        cairo_set_line_width(c, .6);
        cairo_stroke(c);
    } else
        cairo_fill(c);
}
static void glow(Point a, double r) {
    cairo_pattern_t *g = cairo_pattern_create_radial(a.x, a.y, 0, a.x, a.y, r);
    Color k = p.lamp;
    for (int i = 0; i < 2; i++)
        cairo_pattern_add_color_stop_rgba(g, i, (k >> 16) / 255., ((k >> 8) & 255) / 255.,
                                          (k & 255) / 255., i ? 0 : .65);
    cairo_set_source(c, g);
    cairo_paint(c);
    cairo_pattern_destroy(g);
}
static void oval(Point a, double rx, double ry, Color k, double opacity) {
    paint(k, opacity);
    cairo_save(c);
    cairo_translate(c, a.x, a.y);
    cairo_scale(c, rx, ry);
    cairo_arc(c, 0, 0, 1, 0, 6.29);
    cairo_restore(c);
    cairo_fill(c);
}
