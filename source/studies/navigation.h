#include <stdbool.h>
#include <math.h>

typedef struct {
    int room, style;
    bool enter;
    double zoom;
} View;
static double level(int style, int i) { return style == 3 ? 234 + 162 * i : 179 + 205 * i; }
static void tap(View *v, double x, double y) {
    if (x < 0 || x >= 400 || y < 0 || y >= 800)
        return;
    if (y >= 748) {
        v->style = (v->style + (x < 200 ? 4 : 1)) % 5;
        return;
    }
    if (v->enter || v->zoom > 0) {
        if (y < 84 && x < 120)
            v->enter = false;
        return;
    }
    int start = v->style == 3 ? 153 : 107, step = v->style == 3 ? 162 : 205;
    if (y >= start && y < start + 3 * step) {
        v->room = (int)(y - start) / step;
        v->enter = true;
    }
}
static void advance(View *v, double dt) {
    v->zoom = fmin(1, fmax(0, v->zoom + (v->enter ? dt : -dt) / .52));
}
