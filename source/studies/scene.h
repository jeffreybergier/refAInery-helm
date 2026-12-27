// Painter's order: shell, back wall equipment, furnishings, foreground.
typedef struct {
    double x, y;
} Point;
static double pitch, clock_s;
static Point project(double x, double y, double z) {
    return (Point){x - .69 * y, pitch * x + .40 * y - z};
}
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
static void box(double x, double y, double z, double w, double d, double h, Color k) {
    Point a = project(x, y, z + h), b = project(x + w, y, z + h), f = project(x + w, y + d, z + h),
          g = project(x, y + d, z + h), base = project(x + w, y + d, z);
    face(b, f, base, project(x + w, y, z), mix(k, 0x122234, .35));
    face(g, f, base, project(x, y + d, z), mix(k, 0x122234, .17));
    face(a, b, f, g, k);
}
static void rod(Point a, Point b, double w, Color k) { line(a.x, a.y, b.x, b.y, w, k); }
static void wheel(Point a, double r, double angle) {
    cairo_save(c);
    cairo_translate(c, a.x, a.y);
    cairo_scale(c, .92, 1);
    dot(0, 0, r + 2, p.metal);
    dot(0, 0, r, p.deep);
    cairo_rotate(c, angle);
    for (int i = 0; i < 8; i++) {
        line(0, 0, r - 1, 0, r * .12, p.metal);
        cairo_rotate(c, .785398);
    }
    dot(0, 0, r * .27, p.trim);
    cairo_restore(c);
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
static void plant(int x, int y) {
    box(x, y, 0, 14, 14, 16, p.trim);
    Point a = project(x + 7, y + 7, 15);
    for (int j = -2; j <= 2; j++)
        line(a.x, a.y, a.x + 6 * j + sin(clock_s + j), a.y - 26 + abs(j) * 7, 6,
             j % 2 ? 0x468b72 : 0x80b58c);
}
static void shell(int room) {
    for (int i = 8; i > 0; i--) {
        paint(p.deep, .018);
        cairo_save(c);
        cairo_translate(c, 90, 31 + pitch * 120);
        cairo_scale(c, 1, .23);
        cairo_arc(c, 0, 0, 115 + i * 7, 0, 6.29);
        cairo_restore(c);
        cairo_fill(c);
    }
    box(0, 0, -9, 260, 100, 9, p.deck);
    for (int i = 1; i < 13; i++)
        rod(project(i * 20, 0, 0), project(i * 20, 100, 0), .6, mix(p.deck, p.deep, .22));
    for (int i = 1; i < 5; i++)
        rod(project(0, i * 20, 0), project(260, i * 20, 0), .6, mix(p.deck, p.deep, .22));
    box(0, 0, 0, 260, 5, 69, p.wall);
    box(0, 0, 0, 5, 100, 69, p.wall);
    for (int i = 0; i < 5; i++) {
        int x = 12 + i * 50;
        box(x, 5, 18, 41, 2, 41, p.deep);
        box(x + 2, 7, 20, 37, 1, 37, p.glass);
        if (style != 4) {
            box(x + 19, 8, 20, 2, 1, 37, p.wall);
            box(x + 2, 8, 39, 37, 1, 2, p.wall);
        }
    }
    if (style == 4) {
        for (int j = 0; j < 3; j++)
            box(14 + j * 85, 6, 64, 66, 5, 2, 0xffffff);
        box(0, 0, 69, 5, 100, 2, p.glass);
    } else {
        for (int i = 0; i < 2; i++) {
            Point a = project(8, 95, 56 + i * 8), b = project(8, 9, 56 + i * 8),
                  d = project(254, 9, 56 + i * 8);
            rod(a, b, 4, p.trim);
            rod(b, d, 4, p.trim);
        }
        wheel(project(6, 53, 33), 18, clock_s * .45 + room);
    }
    box(0, 99, -4, 260, 1, 2, p.trim);
}
static void hall(void) {
    box(145, 12, 0, 93, 17, 28, p.metal);
    box(142, 10, 28, 99, 21, 4, p.trim);
    for (int i = 0; i < 4; i++)
        box(157 + i * 19, 16, 32, 10, 8, 9, p.deep);
    plant(24, 26);
    for (int i = 0; i < 3; i++) {
        int x = 60 + 61 * i;
        for (int j = 0; j < 2; j++)
            box(x, 35 + j * 43, 0, 41, 12, 14, p.metal);
        box(x + 15, 55, 0, 10, 12, 24, p.deep);
        box(x - 5, 45, 24, 51, 28, 4, p.trim);
        for (int j = 0; j < 2; j++) {
            Point a = project(x + 8 + 24 * j, 59, 29);
            cairo_save(c);
            cairo_translate(c, a.x, a.y);
            cairo_scale(c, 1, .48);
            dot(0, 0, 7, 0xfff6de);
            dot(0, 0, 4, p.deck);
            cairo_restore(c);
        }
        Point b = project(x + 20, 58, 78);
        line(b.x, b.y - 22, b.x, b.y, 1.6, p.deep);
        dot(b.x, b.y, 9, p.metal);
        line(b.x - 9, b.y + 4, b.x + 9, b.y + 4, 4, p.lamp);
        glow(b, 29 + 3 * sin(clock_s + i));
    }
    plant(234, 73);
}
static void floor_room(void) {
    if (style == 4) {
        for (int i = 0; i < 3; i++) {
            int x = 22 + 84 * i;
            box(x, 14, 0, 56, 38, 55, p.wall);
            box(x + 4, 52, 18, 48, 1, 29, p.deep);
            box(x + 10, 53, 23, 36, 1, 19, p.glass);
            box(x + 5, 53, 49, 18, 1, 2, p.accent);
        }
    } else {
        for (int i = 0; i < 2; i++) {
            int x = 27 + 40 * i;
            box(x, 18, 0, 29, 28, 49, p.metal);
            for (int j = 0; j < 3; j++)
                box(x - 1, 17, 9 + 17 * j, 31, 30, 3, p.trim);
            box(x + 6, 23, 49, 15, 15, 27, p.deep);
            box(x + 4, 21, 74, 19, 19, 4, p.trim);
            for (int j = 0; j < 5; j++) {
                double u = fmod(clock_s * .45 + j * .2 + i * .13, 1);
                Point a = project(x + 13 + u * 15, 29, 80 + 32 * u);
                paint(p.ink, .15 * (1 - u));
                cairo_arc(c, a.x, a.y, 4 + 9 * u, 0, 6.29);
                cairo_fill(c);
            }
        }
        wheel(project(198, 14, 39), 31, -clock_s * .6);
        wheel(project(238, 14, 24), 11, clock_s * 1.6);
    }
    box(20, 64, 0, 221, 25, 13, p.deep);
    box(20, 64, 13, 221, 25, 3, p.metal);
    for (int j = 0; j < 17; j++) {
        Point a = project(26 + 13 * j, 90, 7);
        dot(a.x, a.y, 3.5, p.trim);
    }
    for (int j = 0; j < 4; j++) {
        double x = 26 + fmod(clock_s * 22 + j * 51, 204);
        box(x, 69, 16, 16, 15, 13, p.trim);
        box(x + 6, 69, 29, 4, 15, 1, p.lamp);
    }
    Point a = project(134, 56, 12), b = project(113, 56, 55),
          d = project(150 + 19 * sin(clock_s), 64, 49 + 9 * cos(clock_s));
    rod(a, b, 14, p.trim);
    rod(b, d, 10, p.trim);
    dot(b.x, b.y, 9, p.deep);
    dot(b.x, b.y, 5, p.metal);
    line(d.x, d.y, d.x, d.y + 10, 5, p.deep);
    glow(d, 16);
}
static void rec(void) {
    for (int i = 0; i < 2; i++) {
        int x = 20 + i * 36;
        box(x, 14, 0, 30, 29, 56, i ? p.metal : p.trim);
        box(x + 3, 43, 26, 24, 1, 24, p.deep);
        box(x, 43, 20, 30, 10, 5, p.wall);
        for (int j = 0; j < 4; j++)
            box(x + 6 + j * 5, 44, 34 + 4 * sin(clock_s * 3 + j), 3, 1, 4, p.lamp);
    }
    box(161, 19, 0, 82, 32, 13, p.metal);
    box(161, 16, 10, 82, 9, 22, p.metal);
    for (int j = 0; j < 2; j++)
        box(164 + j * 39, 26, 13, 36, 23, 5, p.trim);
    plant(122, 16);
    for (int i = 0; i < 4; i++)
        box(107 + i % 2 * 75, 52 + i / 2 * 27, 0, 7, 7, 22, p.deep);
    box(100, 46, 22, 96, 44, 8, p.trim);
    box(105, 51, 30, 86, 34, 1, 0x257d70);
    for (int i = 0; i < 7; i++) {
        Point a = project(129 + i * 7, 62 + i % 3 * 7, 33);
        dot(a.x, a.y, 2.7, i % 2 ? p.lamp : 0xfffaff);
    }
    rod(project(106, 82, 33), project(184, 78, 33), 1.7, 0xffd49c);
    plant(234, 72);
}
