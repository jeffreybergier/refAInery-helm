#ifndef HELM_MOTION_H
#define HELM_MOTION_H

/* Shared motion policy. Durations are milliseconds, distances logical pixels.
 * The original navigation and feedback artwork uses discrete 60 Hz phases;
 * round those durations to the nearest phase, never count rendered frames. */
#include <math.h>
#include <stdint.h>

enum { RF_MOTION_HZ = 60 };
#define RF_PHASES(ms) (((ms) * RF_MOTION_HZ + 500) / 1000)
static inline unsigned rf_motion_phase(uint32_t elapsed_ms, unsigned limit)
{
  unsigned end_ms = (limit * 1000 + RF_MOTION_HZ - 1) / RF_MOTION_HZ;
  return elapsed_ms >= end_ms ? limit : elapsed_ms * RF_MOTION_HZ / 1000;
}

/* Curves take normalized progress in [0,1]. */
static inline double rf_ease_in_quad(double t) { return t*t; }
static inline double rf_ease_in_cubic(double t) { return t*t*t; }
static inline double rf_ease_out_cubic(double t) { return 1. - rf_ease_in_cubic(1. - t); }
static inline double rf_ease_in_out(double t) { return t*t*(3. - 2.*t); }

/* 1. Scrolling and deceleration. Exponential coast and critically damped
 * return are integrated in listview.c, in seconds and pixels/second. */
#define RF_SCROLL_MAX_DT 0.033
#define RF_SCROLL_SAMPLE_WEIGHT 0.35
#define RF_SCROLL_FRICTION 2.002 /* -1000 * log(0.998) */
#define RF_SCROLL_SPRING 16.0
#define RF_SCROLL_IMPACT_LIMIT 3200.0
#define RF_SCROLL_FLING_MIN 60.0
#define RF_SCROLL_COAST_STOP 6.0
#define RF_SCROLL_SPRING_STOP 8.0
#define RF_SCROLL_SNAP_DISTANCE 0.5
#define RF_SCROLL_CARRY 0.85
#define RF_SCROLL_SPEED_LIMIT 10000.
#define RF_SCROLL_RUBBER_LIMIT 192.
#define RF_SCROLL_RESISTANCE 0.55
static inline double rf_motion_rubber(double distance)
{
  double d=distance*RF_SCROLL_RESISTANCE;
  return d*RF_SCROLL_RUBBER_LIMIT/(RF_SCROLL_RUBBER_LIMIT+d);
}
static inline double rf_motion_unrubber(double distance)
{
  return distance*RF_SCROLL_RUBBER_LIMIT/((RF_SCROLL_RUBBER_LIMIT-distance)*RF_SCROLL_RESISTANCE);
}

/* 2. Standalone fades. Player controls traverse the same smoothstep in
 * either direction, so reversing mid-fade preserves the current opacity.
 * The scrollbar appears immediately and fades linearly, as does the veil
 * drawn over the new theme. */
enum {
  PLAYER_HIDE_MS = 5000, PLAYER_FADE_MS = 200,
  RF_BAR_FADE_MS = 270, RF_BAR_ALPHA = 110,
  RF_THEME_PHASES = RF_PHASES(117)
};
static inline int rf_motion_player_fade(int hidden_ms)
{
  return (int)round(255 * rf_ease_in_out((double)hidden_ms / PLAYER_FADE_MS));
}
static inline int rf_motion_bar_alpha(unsigned elapsed_ms)
{
  return elapsed_ms >= RF_BAR_FADE_MS ? 0 : RF_BAR_ALPHA * (RF_BAR_FADE_MS - elapsed_ms) / RF_BAR_FADE_MS;
}
static inline int rf_motion_theme_alpha(int remaining)
{
  return 255 * remaining / RF_THEME_PHASES;
}

/* 3. Presentations and navigation. The backdrop follows the actual rounded
 * translation, not a separate fade timer. Resizing leaves it stationary. */
enum {
  RF_PRESENT_MS = 340, RF_DISMISS_MS = 340, RF_RESIZE_MS = 340,
  RF_BACKDROP_ALPHA = 136,
  RF_SLIDE_PHASES = RF_PHASES(167), RF_ROOM_PHASES = RF_PHASES(333),
  RF_STRIP_PHASES = RF_PHASES(300), RF_ROW_SINK = 8,
  RF_PUSH_TRAVEL_MS = 230, RF_PUSH_RETURN_MS = 150, RF_PUSH_REBOUND = 14,
  RF_PUSH_MS = RF_PUSH_TRAVEL_MS + RF_PUSH_RETURN_MS, RF_PUSH_PHASES = RF_PHASES(RF_PUSH_MS)
};
static inline double rf_motion_modal_offset(double t, int dismiss)
{
  return dismiss ? rf_ease_in_cubic(t) : 1. - rf_ease_out_cubic(t);
}
static inline double rf_motion_resize(double t) { return rf_ease_out_cubic(t); }
static inline int rf_motion_slide_phases(int room) { return room ? RF_ROOM_PHASES : RF_SLIDE_PHASES; }
static inline double rf_motion_slide(double t) { return rf_ease_in_out(t); }
static inline double rf_motion_strip(double t) { return rf_ease_in_out(t); }

/* Gravity: the strip leads the incoming pane, braking at contact. Only
 * the new pane rebounds. Round absolute positions before taking the gap
 * so the two edges stay flush at contact, even on odd-width displays. */
static inline void rf_motion_push(unsigned ms, int distance, int from, int *shift, int *gap)
{
  double t = fmin(1., (double)ms / RF_PUSH_TRAVEL_MS);
  double p = t*t*(1.8 - .8*t);
  double lead = p + p*p*p*(1. - p);
  double u = fmin(1., fmax(0., ((double)ms - RF_PUSH_TRAVEL_MS) / RF_PUSH_RETURN_MS));
  *shift = (int)round(from * (1. - lead));
  *gap = (int)round(distance * (1. - p) + RF_PUSH_REBOUND * 4.*u*(1. - u)) - *shift;
}

/* Returning to Home zooms back out of the room. */
#define RF_ROOM_ZOOM_GAIN 1.7
static inline int rf_motion_room_veil(double t)
{
  return (int)(255 * (1. - fabs(2.*t - 1.)));
}
static inline int rf_motion_row_exit(double t, long row)
{
  double p = fmin(1., fmax(0., t * 1.5 - row * .04));
  return (int)(rf_ease_in_quad(p) * RF_ROW_SINK);
}

/* 4. Ambient factory. Waking extends the activity window without restarting
 * the global artwork clock. Rates below use artwork seconds. */
enum {
  RF_FACTORY_ACTIVE_MS = 4500, RF_FACTORY_FPS = 24,
  RF_FACTORY_STEP_MS = (1000 + RF_FACTORY_FPS / 2) / RF_FACTORY_FPS
};
static inline uint32_t rf_motion_factory_phase(uint32_t now) { return now / RF_FACTORY_STEP_MS; }
static inline double rf_motion_factory_seconds(uint32_t phase) { return (double)phase / RF_FACTORY_FPS; }
#define RF_PLANT_RATE 1.0
#define RF_HALL_LAMP_RATE 1.0
#define RF_READING_LAMP_RATE 2.0
#define RF_WALL_WHEEL_RATE .45
#define RF_LARGE_WHEEL_RATE (-.6)
#define RF_SMALL_WHEEL_RATE 1.6
#define RF_STEAM_RATE .6
#define RF_SMOKE_RATE .45
#define RF_CONVEYOR_SPEED 22.0
#define RF_ARM_RATE 1.0

/* 5. Interaction feedback. Linear expanding ring, instant hover growth,
 * and one half-sine pulse on the selected desktop room. */
enum {
  RF_RING_PHASES = RF_PHASES(167), RF_RING_ALPHA = 110, RF_RING_GROW = 10,
  RF_ROOM_HOVER_GROW = 8, RF_PULSE_PHASES = RF_PUSH_PHASES
};
static inline int rf_motion_ring_growth(int age)
{
  return (age + 1) * RF_RING_GROW / RF_RING_PHASES;
}
static inline int rf_motion_ring_alpha(int age)
{
  return RF_RING_ALPHA * (RF_RING_PHASES - age) / RF_RING_PHASES;
}
static inline double rf_motion_room_pulse(unsigned age)
{
  return age >= RF_PULSE_PHASES ? 0. : .11 * sin(3.14159265 * age / RF_PULSE_PHASES);
}

#endif
