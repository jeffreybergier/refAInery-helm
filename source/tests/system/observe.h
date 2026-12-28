/* Only included by the opt-in WASM system test build. No input or app setters. */
#include <emscripten.h>

EM_JS(void, rf_observe_begin, (int frame, int width, int height, int leaf, int photo), {
  Module.probe.begin(frame, width, height, leaf, photo);
});
EM_JS(void, rf_observe_pane, (int screen, int x, int width, int top, int height, double pos, int bar), {
  Module.probe.pane(screen, x, width, top, height, pos, bar);
});
EM_JS(void, rf_observe_overlay, (), { Module.probe.overlay(); });
EM_JS(void, rf_observe_metrics, (int prepare, int draw, int misses, double work), {
  Module.probe.metrics(prepare,draw,misses,work);
});
EM_JS(void, rf_observe_present, (int moving), { Module.probe.present(moving); });
EM_JS(void, observe_control, (const char *title, int id, int x, int y, int w, int h, int disabled, int selected), {
  Module.probe.control(title ? UTF8ToString(title) : "", id, x, y, w, h, disabled, selected);
});
EM_JS(void, observe_text, (const char *text, int x, int y, int w, int h, int size, int pixels), {
  Module.probe.text(UTF8ToString(text), x, y, w, h, size, pixels);
});

void rf_observe_control(RFControl c, int dx)
{
  observe_control(c.title, c.id, c.frame.x + dx, c.frame.y, c.frame.w, c.frame.h, c.disabled, c.selected);
}
void rf_observe_text(const char *text, SDL_Rect r, int size, int pixels)
{
  observe_text(text, r.x, r.y, r.w, r.h, size, pixels);
}
