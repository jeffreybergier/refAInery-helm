#include <cairo.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

typedef uint32_t Color;
typedef struct {
    const char *name;
    Color bg, ink, accent, deck, wall, deep, metal, trim, glass, lamp;
} Palette;
static const Palette styles[] = {{"Copper & linen", 0xfff4df, 0x40281e, 0xa5441f, 0xeab988,
                                  0xc17a55, 0x463436, 0x468489, 0xf59954, 0xffdc98, 0xffed9d},
                                 {"Glasshouse", 0xe3f1e7, 0x143c36, 0x126654, 0xb6d3bd, 0x8fbeb3,
                                  0x164c47, 0x317970, 0xd9a45e, 0xe2fff1, 0xffebac},
                                 {"Drafting table", 0x143463, 0xf2fbff, 0x8ce3ff, 0x1a4576,
                                  0x275084, 0x102f55, 0x458bc3, 0x75d6ff, 0x23629a, 0xffdc77},
                                 {"After hours", 0x19192c, 0xfff6ea, 0xffa378, 0x635578, 0x554469,
                                  0x22213d, 0x5483a0, 0xeb8067, 0xffb576, 0xffdb89},
                                 {"Cleanroom", 0xffffff, 0x142a41, 0x005fe1, 0xe8f1fc, 0xfaffff,
                                  0x466187, 0x91b8ee, 0x459aff, 0xb7efff, 0xffffff}};
static int style;
static Palette p;
static cairo_t *c;
static Color mix(Color a, Color b, double t) {
    Color out = 0;
    for (int i = 0; i < 24; i += 8)
        out |= (Color)(((a >> i) & 255) * (1 - t) + ((b >> i) & 255) * t + .5) << i;
    return out;
}
static void paint(Color k, double alpha) {
    cairo_set_source_rgba(c, (k >> 16) / 255., ((k >> 8) & 255) / 255., (k & 255) / 255., alpha);
}
static void line(double x, double y, double u, double v, double width, Color k) {
    paint(k, 1);
    cairo_set_line_width(c, width);
    cairo_move_to(c, x, y);
    cairo_line_to(c, u, v);
    cairo_stroke(c);
}
static void dot(double x, double y, double r, Color k) {
    paint(k, 1);
    cairo_arc(c, x, y, r, 0, 6.29);
    cairo_fill(c);
}
static void type(double x, double y, double size, Color k, const char *text, bool bold, int align) {
    const char *font = style == 2                ? "Adwaita Mono"
                       : style == 0 && size > 20 ? "DejaVu Serif"
                                                 : "Adwaita Sans";
    cairo_select_font_face(c, font, CAIRO_FONT_SLANT_NORMAL,
                           bold ? CAIRO_FONT_WEIGHT_BOLD : CAIRO_FONT_WEIGHT_NORMAL);
    cairo_set_font_size(c, size);
    cairo_text_extents_t ext;
    cairo_text_extents(c, text, &ext);
    paint(k, 1);
    cairo_move_to(c, x - align * ext.x_advance / 2, y);
    cairo_show_text(c, text);
}
#include "scene.h"
static const char *names[] = {"MESS", "FLOOR", "REC"};
static const char *titles[] = {"Mess hall", "Factory floor", "Rec room"};
static const char *counts[] = {"3 unread", "2 active", "6 saved"};
static void arrow(int x, int y, int dir) {
    line(x - dir * 4, y - 6, x + dir * 2, y, 2, p.accent);
    line(x + dir * 2, y, x - dir * 4, y + 6, 2, p.accent);
}
static void tower(void) {
    Color beam = mix(p.bg, p.metal, .44);
    for (int j = 0; j < 3; j++) {
        int x = 125 + j * 112;
        line(x, 196, x, 633, 5, beam);
        for (int y = 201; y < 624; y += 18)
            line(x - 2, y, x + 2, y, 1, p.metal);
    }
    for (int i = 0; i < 2; i++)
        line(369 + 14 * i, 177, 369 + 14 * i, 632, 2, beam);
    for (int j = 0; j < 3; j++) {
        double y = level(style, j);
        line(122, y + 13, 371, y + 13, 6, beam);
        line(123, y + 10, 371, y + 10, 1, p.trim);
    }
    double lift = 386 - 162 * sin(clock_s * .7);
    line(376, lift - 9, 376, lift + 9, 16, p.trim);
    line(376, lift - 4, 376, lift + 2, 10, p.deep);
    glow((Point){376, lift - 12}, 17);
    for (int i = 0; i < 36; i++) {
        double u = fmod(i * .27 + clock_s * .035, 1);
        dot(100 + (i * 97) % 275, 655 - u * 540, .6 + i % 3 * .35,
            mix(p.bg, p.lamp, .45 * sin(u * 3.14)));
    }
}
static void home(double t, int room) {
    if (style == 3)
        tower();
    if (style == 2)
        for (int i = 0; i < 40; i++) {
            Color grid = mix(p.bg, p.accent, .09);
            line(0, i * 20, 400, i * 20, .65, grid);
            line(i * 20, 0, i * 20, 748, .65, grid);
        }
    type(24, 31, 12, p.accent, "refAInery   /   LAB", true, 0);
    type(23, 76, 36, p.ink, "Foundry", true, 0);
    dot(313, 62, 4, style == 2 ? p.lamp : 0x38ad87);
    type(376, 67, 13, p.ink, "Online", false, 2);
    for (int i = 0; i < 3; i++) {
        double y = level(style, i);
        if (t > 0 && room != i)
            y += (i < room ? -1 : 1) * t * 320;
        cairo_save(c);
        cairo_translate(c, 200, y);
        bool flip = style == 1 ? i % 2 == 0 : style == 4;
        pitch = (double[]){.13, .09, 0, .17, .08}[style];
        double scale = style == 1 ? .82 : style == 2 ? .87 : .98;
        if (style == 1)
            cairo_translate(c, flip ? 38 : -38, 6);
        if (style == 3) {
            scale = .70;
            cairo_translate(c, 37, 0);
        }
        cairo_scale(c, flip ? -scale : scale, scale);
        cairo_translate(c, -96, -2);
        shell(i);
        if (i == 0)
            hall();
        else if (i == 1)
            floor_room();
        else
            rec();
        cairo_restore(c);
        if (style == 3) {
            type(21, y - 4, 19, p.ink, names[i], true, 0);
            type(21, y + 17, 13, p.accent, counts[i], false, 0);
            continue;
        }
        if (style == 1) {
            int edge = flip ? 24 : 376, align = flip ? 0 : 2;
            type(edge, y - 49, 12, p.accent, names[i], true, align);
            type(edge, y + 77, 22, p.ink, titles[i], true, align);
            type(edge, y + 99, 14, p.accent, counts[i], false, align);
            continue;
        }
        if (style == 2) {
            char n[12];
            snprintf(n, sizeof n, "A.0%d", i + 1);
            type(26, y - 42, 12, p.lamp, n, true, 0);
        }
        type(25, y + 103, style == 0 ? 22 : 20, p.ink, titles[i], true, 0);
        type(348, y + 102, 14, p.accent, counts[i], true, 2);
        arrow(372, y + 97, 1);
    }
}
static const struct {
    const char *name, *initials, *preview, *time;
    bool agent;
} chats[] = {
    {"Scout", NULL, "The west line is ready for review.", "10:42", true},
    {"Mina Park", "MP", "See you at the lift in ten?", "10:26", false},
    {"Kai Chen", "KC", "I left the keys at the desk.", "09:51", false},
    {"Jun Ito", "JI", "The new gauges look great.", "09:12", false},
    {"Relay", NULL, "All quiet on the night shift.", "08:34", true},
    {"Rae Kim", "RK", "Noodles tomorrow?", "Mon", false},
    {"Forge", NULL, "Build passed. I attached the log.", "Mon", true},
    {"Lou Davis", "LD", "You: I'll bring the spare parts.", "Sun", false},
    {"Piper", NULL, "Your weekly report is ready.", "Fri", true},
};

static double chat_center(int i, double t) {
    return 137 + 71 * i + (1 - t) * (42 + 10 * i);
}

static void conversations(double t) {
    Color muted = mix(p.ink, p.bg, .27), rule = mix(p.ink, p.bg, .13);
    arrow(24, 29, -1);
    type(40, 34, 15, p.accent, "Foundry", true, 0);
    type(378, 34, 14, p.accent, counts[0], true, 2);
    type(21, 80, 30, p.ink, "Conversations", true, 0);
    type(378, 78, 12, muted, "MESS", true, 2);
    line(22, 100, 378, 100, 1, rule);
    for (int i = 0; i < (int)(sizeof chats / sizeof chats[0]); i++) {
        double y = chat_center(i, t);
        bool unread = i < 3;
        if (chats[i].agent) {
            dot(42, y, 20, mix(p.bg, p.accent, .13));
            line(42, y - 10, 42, y - 5, 2, p.accent);
            dot(42, y - 10, 2, p.accent);
            line(37, y + 1, 47, y + 1, 13, p.accent);
            dot(38, y + 1, 2, p.bg);
            dot(46, y + 1, 2, p.bg);
        } else {
            dot(42, y, 20, mix(p.bg, i % 2 ? p.metal : 0x57ae95, .26));
            type(42, y + 5, 14, p.ink, chats[i].initials, true, 1);
        }
        if (unread) {
            dot(57, y + 14, 7, p.bg);
            dot(57, y + 14, 4.5, p.accent);
        }
        type(76, y - 4, 17, p.ink, chats[i].name, unread, 0);
        if (chats[i].agent) {
            cairo_text_extents_t name;
            cairo_text_extents(c, chats[i].name, &name);
            type(84 + name.x_advance, y - 5, 11, p.accent, "AGENT", true, 0);
        }
        type(378, y - 5, 13, unread ? p.accent : muted, chats[i].time, unread, 2);
        type(76, y + 17, 15, muted, chats[i].preview, false, 0);
        if (style == 4 && i < 8)
            line(76, y + 35, 378, y + 35, .8, rule);
    }
}

static void detail(int room, double t) {
    if (room == 0 && style >= 3) {
        conversations(t);
        return;
    }
    static const char *rows[][6] = {
        {"Shift handover", "Mina Park", "Tool library", "Jun Ito", "Night crew", "Lunch club"},
        {"Cooling loop", "Packaging line", "Intake valve", "Boiler feed", "Pump service",
         "Safety relay"},
        {"Radio hour", "Table league", "Film night", "Studio tour", "Arcade night", "Book club"}};
    static const char *sub[][6] = {
        {"Mina: The west line is ready.", "See you at the lift in ten?",
         "Kai: I left the keys at the desk.", "The new gauges look great.",
         "Lou: All quiet on this side.", "Rae: Noodles tomorrow?"},
        {"Running diagnostics", "Calibrating sensors", "Waiting for inspection", "Cycle complete",
         "Service complete", "Test passed"},
        {"Music  /  48 min", "Schedule  /  Week 3", "Cinema  /  Friday", "Video  /  12 min",
         "Games  /  Thursday", "Reading  /  Chapter 9"}};
    static const char *times[] = {"10:42", "10:26", "09:51", "09:12", "Mon", "Sun"};
    Color muted = mix(p.ink, p.bg, .29), rule = mix(p.ink, p.bg, .16);
    arrow(27, 35, -1);
    type(43, 40, 15, p.accent, "Foundry", true, 0);
    type(377, 40, 14, p.accent, counts[room], true, 2);
    type(23, 104, style == 2 ? 30 : 37, p.ink, room == 0 ? "Conversations" : titles[room], true, 0);
    type(25, 136, 13, muted, names[room], true, 0);
    line(88, 131, 376, 131, 1, rule);
    for (int i = 0; i < 6; i++) {
        double y = 197 + i * 95 + (1 - t) * (50 + 15 * i);
        bool active = i < (room == 0 ? 3 : room == 1 ? 2 : 0);
        int x = style == 4 ? 36 : style == 0 ? 50 : 84;
        const char *label = rows[room][i];
        if (style == 0) {
            if (active)
                dot(29, y + 1, 4, p.accent);
        } else if (style == 4) {
            if (active)
                line(23, y - 16, 23, y + 17, 3, p.accent);
        } else if (style == 2) {
            char key[8];
            snprintf(key, sizeof key, "[%02d]", i + 1);
            type(25, y + 4, 14, active ? p.lamp : muted, key, false, 0);
        } else {
            Color shade = mix(p.bg, i % 2 ? p.trim : p.metal, .32);
            dot(45, y, 22, shade);
            char initial[] = {label[0], 0};
            type(45, y + 6, 17, p.ink, initial, true, 1);
            if (active) {
                dot(60, y + 15, 7, p.bg);
                dot(60, y + 15, 5, p.accent);
            }
        }
        type(x, y - 5, 18, p.ink, label, active || style == 1, 0);
        type(x, y + 19, style == 2 ? 13 : 15, muted, sub[room][i], false, 0);
        type(376, y - 5, 13, active ? p.accent : muted, times[i], active, 2);
        if (i < 5 && style != 1 && style != 3)
            line(x, y + 48, 376, y + 48, .8, rule);
    }
}
static void draw(View v) {
    style = v.style;
    p = styles[style];
    paint(p.bg, 1);
    cairo_paint(c);
    cairo_set_line_cap(c, CAIRO_LINE_CAP_ROUND);
    double t = v.zoom * v.zoom * (3 - 2 * v.zoom);
    if (t < 1) {
        cairo_save(c);
        double y = level(style, v.room);
        cairo_translate(c, 200, y + (375 - y) * t);
        cairo_scale(c, 1 + 3 * t * t, 1 + 3 * t * t);
        cairo_translate(c, -200, -y);
        home(t, v.room);
        cairo_restore(c);
    }
    if (t > 0) {
        double a = fmin(1, fmax(0, (t - .24) / .65));
        paint(p.bg, a);
        cairo_paint(c);
        if (a > 0) {
            if (a < 1)
                cairo_push_group(c);
            detail(v.room, t);
            if (a < 1) {
                cairo_pop_group_to_source(c);
                cairo_paint_with_alpha(c, a);
            }
        }
    }
    paint(p.bg, 1);
    cairo_rectangle(c, 0, 748, 400, 52);
    cairo_fill(c);
    line(24, 748, 376, 748, 1, mix(p.bg, p.ink, .18));
    arrow(27, 774, -1);
    arrow(373, 774, 1);
    char title[80];
    snprintf(title, sizeof title, "0%d   /   %s", style + 1, p.name);
    type(200, 779, 15, p.accent, title, true, 1);
}
