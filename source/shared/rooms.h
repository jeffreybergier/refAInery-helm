// Painter's order: shell, back wall equipment, furnishings, foreground.
typedef struct {
    double x, y;
} Point;
static double pitch, clock_s;
static Point project(double x, double y, double z) {
    return (Point){x - .69 * y, pitch * x + .40 * y - z};
}
static void face(Point a, Point b, Point d, Point e, Color k);
static void glow(Point a, double r);
static void oval(Point a, double rx, double ry, Color k, double opacity);
static void box(double x, double y, double z, double w, double d, double h, Color k) {
    Point a = project(x, y, z + h), b = project(x + w, y, z + h), f = project(x + w, y + d, z + h),
          g = project(x, y + d, z + h), base = project(x + w, y + d, z);
    face(b, f, base, project(x + w, y, z), mix(k, 0x122234, .35));
    face(g, f, base, project(x, y + d, z), mix(k, 0x122234, .17));
    face(a, b, f, g, k);
}
static void rod(Point a, Point b, double w, Color k) { line(a.x, a.y, b.x, b.y, w, k); }
static void wheel(Point a, double r, double angle) {
    oval(a, .92 * (r + 2), r + 2, p.metal, 1);
    oval(a, .92 * r, r, p.deep, 1);
    for (int i = 0; i < 8; i++, angle += .785398)
        line(a.x, a.y, a.x + .92 * (r - 1) * cos(angle), a.y + (r - 1) * sin(angle),
             r * .12, p.metal);
    dot(a.x, a.y, r * .27, p.trim);
}
static void plant(int x, int y) {
    box(x, y, 0, 14, 14, 16, p.trim);
    Point a = project(x + 7, y + 7, 15);
    for (int j = -2; j <= 2; j++)
        line(a.x, a.y, a.x + 6 * j + sin(clock_s * RF_PLANT_RATE + j), a.y - 26 + abs(j) * 7, 6,
             j % 2 ? 0x468b72 : 0x80b58c);
}
static void shell(int room) {
    for (int i = 8; i > 0; i--) {
        double r = 115 + i * 7;
        oval((Point){90, 31 + pitch * 120}, r, r * .23, p.deep, .018);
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
        if (!cleanroom) {
            box(x + 19, 8, 20, 2, 1, 37, p.wall);
            box(x + 2, 8, 39, 37, 1, 2, p.wall);
        }
    }
    if (cleanroom) {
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
        wheel(project(6, 53, 33), 18, clock_s * RF_WALL_WHEEL_RATE + room);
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
            oval(a, 7, 3.36, 0xfff6de, 1);
            oval(a, 4, 1.92, p.deck, 1);
        }
        Point b = project(x + 20, 58, 78);
        line(b.x, b.y - 22, b.x, b.y, 1.6, p.deep);
        dot(b.x, b.y, 9, p.metal);
        line(b.x - 9, b.y + 4, b.x + 9, b.y + 4, 4, p.lamp);
        glow(b, 29 + 3 * sin(clock_s * RF_HALL_LAMP_RATE + i));
    }
    plant(234, 73);
}
// @relation(RF-SW-REC-011, scope=range_start, role=Implementation)
static void recreation_room(void) {
    Color cloth = cleanroom ? 0x4388dc : 0x429a97;
    Color paper = 0xfff4d9, wood = cleanroom ? 0xa7c8ed : 0xbb6b50;
    Color spines[] = {p.trim, cloth, p.lamp, p.metal, 0xe78b61, 0x8cb890};
    // Bookshelves against the rear windows.
    box(176, 9, 0, 74, 17, 64, p.deep);
    box(176, 8, 60, 74, 21, 5, wood);
    for (int i=2; i>=0; i--) {
        int z=3+20*i;
        box(176, 26, z-3, 74, 3, 3, wood);
        for (int j=0; j<10; j++)
            box(182+6*j, 26, z, 5, 2, 11+(i+3*j)%6, spines[(j+2*i)%6]);
    }
    // Reading lamp and a three-cushion sofa on a woven rug.
    box(24, 26, 0, 14, 14, 4, p.deep);
    rod(project(31, 33, 4), project(31, 33, 71), 4, p.metal);
    Point lamp=project(31, 33, 71);
    face(project(21, 33, 83), project(41, 33, 83), project(49, 33, 62), project(13, 33, 62), p.lamp);
    glow(lamp, 31+2*sin(clock_s * RF_READING_LAMP_RATE));
    box(41, 40, 0, 150, 55, 1, mix(cloth, p.deep, .5));
    box(48, 44, 1, 136, 46, 1, mix(cloth, p.deck, .6));
    box(51, 17, 2, 108, 38, 13, p.deep);
    for (int i=0; i<3; i++) {
        int x=53+35*i;
        box(x, 16, 12, 34, 13, 32, cloth);
        box(x, 29, 14, 34, 28, 10, mix(cloth, 0xffffff, .2));
    }
    box(42, 15, 6, 12, 42, 26, cloth);
    box(157, 15, 6, 12, 42, 26, cloth);
    box(62, 30, 24, 20, 8, 15, p.trim);
    // A folded newspaper and steaming coffee on the low table.
    box(86, 65, 2, 70, 21, 12, p.deep);
    box(73, 58, 14, 96, 34, 5, wood);
    box(81, 62, 19, 54, 26, 2, paper);
    box(84, 65, 21, 48, 5, 1, p.deep);
    for (int i=0; i<3; i++)
        for (int j=0; j<3; j++) box(84+17*i, 73+5*j, 21, 13, 2, 1, p.metal);
    box(146, 68, 19, 12, 12, 13, p.lamp);
    box(148, 70, 32, 8, 8, 1, p.deep);
    for (int i=0; i<4; i++) {
        double u=fmod(clock_s * RF_STEAM_RATE + i*.25,1);
        oval(project(152+3*sin(6*u), 74, 36+22*u), 2+3*u, 4, paper, .56*(1-u));
    }
    plant(226, 66);
}
// @relation(RF-SW-REC-011, scope=range_end)
static void floor_room(void) {
    if (cleanroom) {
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
                double u = fmod(clock_s * RF_SMOKE_RATE + j * .2 + i * .13, 1);
                Point a = project(x + 13 + u * 15, 29, 80 + 32 * u);
                oval(a, 4 + 9 * u, 4 + 9 * u, p.ink, .15 * (1 - u));
            }
        }
        wheel(project(198, 14, 39), 31, clock_s * RF_LARGE_WHEEL_RATE);
        wheel(project(238, 14, 24), 11, clock_s * RF_SMALL_WHEEL_RATE);
    }
    box(20, 64, 0, 221, 25, 13, p.deep);
    box(20, 64, 13, 221, 25, 3, p.metal);
    for (int j = 0; j < 17; j++) {
        Point a = project(26 + 13 * j, 90, 7);
        dot(a.x, a.y, 3.5, p.trim);
    }
    for (int j = 0; j < 4; j++) {
        double x = 26 + fmod(clock_s * RF_CONVEYOR_SPEED + j * 51, 204);
        box(x, 69, 16, 16, 15, 13, p.trim);
        box(x + 6, 69, 29, 4, 15, 1, p.lamp);
    }
    double arm = clock_s * RF_ARM_RATE;
    Point a = project(134, 56, 12), b = project(113, 56, 55),
          d = project(150 + 19 * sin(arm), 64, 49 + 9 * cos(arm));
    rod(a, b, 14, p.trim);
    rod(b, d, 10, p.trim);
    dot(b.x, b.y, 9, p.deep);
    dot(b.x, b.y, 5, p.metal);
    line(d.x, d.y, d.x, d.y + 10, 5, p.deep);
    glow(d, 16);
}
