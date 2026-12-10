/*
 * Raincheck — a hand-drawn weather app for Pebble, in Fahrenheit.
 *
 * Four pages, UP / DOWN to move between them, SELECT to refresh:
 *   Now          a big drawn icon, the temperature, high and low, how it feels, wind and humidity,
 *                and when rain is next on its way
 *   Rain         the next 12 hours of rain chances as bars, with the first wet hour picked out
 *   Temperature  the next 24 hours as a drawn curve, with the warmest and coldest points marked
 *   This week    7 days: icon, chance of rain, and a coloured bar from the low to the high
 *
 * The forecast comes from Open-Meteo through the phone (src/pkjs/index.js), in °F, mph and inches (or °C, km/h and
 * mm, chosen in the settings), and is kept
 * on the watch so Raincheck opens instantly. Every drawing is made with the watch's own graphics, no images.
 *
 * Copyright (C) 2026 supchris86. GPL-3.0-or-later (see LICENSE).
 */
#include <pebble.h>

#define HOURS 24
#define DAYS 7
#define PAGES 4
#define RAIN_BARS 12
#define REFRESH_MS (30 * 60 * 1000)

// ---------------------------------------------------------------------------------------------------------------
// The forecast
// ---------------------------------------------------------------------------------------------------------------

typedef struct {
  uint8_t version;
  uint8_t valid;
  char city[24];
  int16_t temp, feels, hi, lo;
  uint8_t code, is_day, wind, humidity;
  uint8_t metric;     // 1: °C, km/h, mm (settings); 0: °F, mph, inches
  uint8_t clock;      // 0: follow the watch, 1: 12-hour, 2: 24-hour (settings)
  uint32_t updated;
  uint8_t hour0, wday0;
  int16_t h_temp[HOURS];
  uint8_t h_prob[HOURS], h_rain[HOURS], h_code[HOURS], h_day[HOURS];
  uint8_t d_code[DAYS], d_prob[DAYS];
  int16_t d_hi[DAYS], d_lo[DAYS];
} Weather;

#define WEATHER_VERSION 2
#define KEY_WEATHER_A 1   // a persist value holds at most 256 bytes: the forecast is kept in two halves
#define KEY_WEATHER_B 2

static Weather s_w;
static Window *s_window;
static Layer *s_layer;
static int s_page;
static bool s_updating;
static char s_error[32];
static AppTimer *s_refresh_timer, *s_updating_timer;
static GPath *s_bolt;

static void save_weather(void) {
  const uint8_t *p = (const uint8_t *)&s_w;
  int half = sizeof(Weather) / 2;
  persist_write_data(KEY_WEATHER_A, p, half);
  persist_write_data(KEY_WEATHER_B, p + half, sizeof(Weather) - half);
}

static void __attribute__((unused)) load_weather(void) {
  Weather w;
  uint8_t *p = (uint8_t *)&w;
  int half = sizeof(Weather) / 2;
  if (persist_read_data(KEY_WEATHER_A, p, half) == half &&
      persist_read_data(KEY_WEATHER_B, p + half, sizeof(Weather) - half) == (int)sizeof(Weather) - half &&
      w.version == WEATHER_VERSION) {
    s_w = w;
  }
}

// Hours since the forecast was fetched, so a kept forecast still starts at the current hour.
static int hour_offset(void) {
  if (!s_w.updated) return 0;
  int h = (int)((time(NULL) - (time_t)s_w.updated) / 3600);
  if (h < 0) h = 0;
  if (h > HOURS - RAIN_BARS) h = HOURS - RAIN_BARS;
  return h;
}

// ---------------------------------------------------------------------------------------------------------------
// Weather codes (WMO, as Open-Meteo gives them)
// ---------------------------------------------------------------------------------------------------------------

typedef enum { SKY_CLEAR, SKY_PARTLY, SKY_CLOUD, SKY_FOG, SKY_DRIZZLE, SKY_RAIN, SKY_SNOW, SKY_STORM } Sky;

static Sky sky_of(int code) {
  if (code <= 1) return SKY_CLEAR;
  if (code == 2) return SKY_PARTLY;
  if (code == 3) return SKY_CLOUD;
  if (code == 45 || code == 48) return SKY_FOG;
  if (code >= 51 && code <= 57) return SKY_DRIZZLE;
  if ((code >= 61 && code <= 67) || (code >= 80 && code <= 82)) return SKY_RAIN;
  if ((code >= 71 && code <= 77) || code == 85 || code == 86) return SKY_SNOW;
  if (code >= 95) return SKY_STORM;
  return SKY_CLOUD;
}

static const char *describe(int code) {
  switch (code) {
    case 0: return "Clear";
    case 1: return "Mostly clear";
    case 2: return "Partly cloudy";
    case 3: return "Overcast";
    case 45: case 48: return "Fog";
    case 51: case 53: case 55: return "Drizzle";
    case 56: case 57: return "Freezing drizzle";
    case 61: case 63: return "Rain";
    case 65: return "Heavy rain";
    case 66: case 67: return "Freezing rain";
    case 71: case 73: case 77: return "Snow";
    case 75: return "Heavy snow";
    case 80: case 81: return "Showers";
    case 82: return "Heavy showers";
    case 85: case 86: return "Snow showers";
    case 95: return "Thunderstorms";
    case 96: case 99: return "Storms, hail";
    default: return "Cloudy";
  }
}

static bool is_snow(int code) { return sky_of(code) == SKY_SNOW; }
static bool is_wet(int i) {                     // hour i: a real chance of rain or snow
  return s_w.h_prob[i] >= 50 || s_w.h_rain[i] >= (s_w.metric ? 5 : 2);
}

// ---------------------------------------------------------------------------------------------------------------
// Colours (Pebble Time and later) with black-and-white stand-ins
// ---------------------------------------------------------------------------------------------------------------

#define C(color, bw) PBL_IF_COLOR_ELSE(color, bw)

static GColor sky_background(void) {
#ifdef PBL_COLOR
  if (!s_w.valid) return GColorPictonBlue;
  if (!s_w.is_day) return GColorOxfordBlue;
  switch (sky_of(s_w.code)) {
    case SKY_CLEAR: case SKY_PARTLY: return GColorPictonBlue;
    case SKY_CLOUD: case SKY_FOG: return GColorCadetBlue;
    case SKY_SNOW: return GColorCadetBlue;
    default: return GColorCobaltBlue;
  }
#else
  return GColorBlack;
#endif
}

// Colour of a temperature in °F, from freezing blue to hot red.
static GColor __attribute__((unused)) temp_color(int f) {
#ifdef PBL_COLOR
  if (f < 20) return GColorVividCerulean;
  if (f < 35) return GColorPictonBlue;
  if (f < 50) return GColorMediumAquamarine;
  if (f < 62) return GColorMintGreen;
  if (f < 72) return GColorPastelYellow;
  if (f < 82) return GColorChromeYellow;
  if (f < 92) return GColorOrange;
  return GColorRed;
#else
  return GColorWhite;
#endif
}

// ---------------------------------------------------------------------------------------------------------------
// Hand-drawn icons
// ---------------------------------------------------------------------------------------------------------------

static void fill_circle(GContext *ctx, GPoint c, int r, GColor color) {
  graphics_context_set_fill_color(ctx, color);
  graphics_fill_circle(ctx, c, r);
}

static void draw_sun(GContext *ctx, GPoint c, int r) {
  GColor sun = C(GColorIcterine, GColorWhite);
  graphics_context_set_stroke_color(ctx, sun);
  graphics_context_set_stroke_width(ctx, r >= 14 ? 3 : 1);
  for (int i = 0; i < 8; i++) {
    int32_t a = TRIG_MAX_ANGLE * i / 8 + TRIG_MAX_ANGLE / 32;
    int inner = r * 62 / 100, outer = r * (i % 2 ? 88 : 100) / 100;   // long and short rays, like a sketch
    GPoint p1 = GPoint(c.x + sin_lookup(a) * inner / TRIG_MAX_RATIO, c.y - cos_lookup(a) * inner / TRIG_MAX_RATIO);
    GPoint p2 = GPoint(c.x + sin_lookup(a) * outer / TRIG_MAX_RATIO, c.y - cos_lookup(a) * outer / TRIG_MAX_RATIO);
    graphics_draw_line(ctx, p1, p2);
  }
  fill_circle(ctx, c, r * 46 / 100, sun);
#ifdef PBL_COLOR
  fill_circle(ctx, GPoint(c.x - r / 8, c.y - r / 8), r * 22 / 100, GColorPastelYellow);   // a bit of shine
#endif
}

static void draw_moon(GContext *ctx, GPoint c, int r, GColor bg) {
  fill_circle(ctx, c, r * 48 / 100, C(GColorPastelYellow, GColorWhite));
  fill_circle(ctx, GPoint(c.x + r * 26 / 100, c.y - r * 18 / 100), r * 40 / 100, bg);
}

// A puffy cloud: three bumps on a flat base, outlined so it stands out against the sky or the sun.
static void draw_cloud(GContext *ctx, GPoint c, int r, GColor fill, GColor edge) {
  GPoint big = GPoint(c.x - r / 12, c.y - r * 22 / 100), left = GPoint(c.x - r * 50 / 100, c.y + r * 4 / 100),
         right = GPoint(c.x + r * 48 / 100, c.y + r * 8 / 100);
  int rb = r * 44 / 100, rl = r * 30 / 100, rr = r * 27 / 100;
  GRect base = GRect(c.x - r * 50 / 100, c.y + r * 4 / 100, r, r * 30 / 100);
  int e = r >= 14 ? 2 : 1;
  for (int pass = 0; pass < 2; pass++) {
    GColor col = pass ? fill : edge;
    int g = pass ? 0 : e;
    fill_circle(ctx, big, rb + g, col);
    fill_circle(ctx, left, rl + g, col);
    fill_circle(ctx, right, rr + g, col);
    graphics_context_set_fill_color(ctx, col);
    graphics_fill_rect(ctx, grect_inset(base, GEdgeInsets(-g)), r / 6, GCornersAll);
  }
}

static void draw_drops(GContext *ctx, GPoint c, int r, bool dots, bool snow) {
  GColor drop = C(snow ? GColorWhite : GColorVividCerulean, GColorWhite);
  graphics_context_set_stroke_color(ctx, drop);
  graphics_context_set_stroke_width(ctx, r >= 14 ? 2 : 1);
  for (int i = 0; i < 3; i++) {
    int x = c.x - r * 36 / 100 + i * r * 36 / 100, y = c.y + r * 46 / 100 + (i % 2) * r / 10;
    if (snow) {
      int s = r >= 14 ? r / 7 : 2;
      graphics_draw_line(ctx, GPoint(x - s, y), GPoint(x + s, y));
      graphics_draw_line(ctx, GPoint(x, y - s), GPoint(x, y + s));
      graphics_draw_line(ctx, GPoint(x - s * 2 / 3, y - s * 2 / 3), GPoint(x + s * 2 / 3, y + s * 2 / 3));
      graphics_draw_line(ctx, GPoint(x - s * 2 / 3, y + s * 2 / 3), GPoint(x + s * 2 / 3, y - s * 2 / 3));
    } else if (dots) {
      fill_circle(ctx, GPoint(x, y + r / 8), r >= 14 ? 2 : 1, drop);
    } else {
      graphics_draw_line(ctx, GPoint(x + r / 10, y), GPoint(x - r / 10, y + r * 30 / 100));
    }
  }
}

static void draw_bolt(GContext *ctx, GPoint c, int r) {
  GPoint pts[] = {
    { c.x + r * 8 / 100, c.y + r * 20 / 100 }, { c.x - r * 18 / 100, c.y + r * 62 / 100 },
    { c.x + 0, c.y + r * 60 / 100 }, { c.x - r * 10 / 100, c.y + r * 98 / 100 },
    { c.x + r * 26 / 100, c.y + r * 48 / 100 }, { c.x + r * 6 / 100, c.y + r * 50 / 100 },
    { c.x + r * 22 / 100, c.y + r * 20 / 100 }
  };
  GPathInfo info = { .num_points = ARRAY_LENGTH(pts), .points = pts };
  if (s_bolt) gpath_destroy(s_bolt);
  s_bolt = gpath_create(&info);
  graphics_context_set_fill_color(ctx, C(GColorYellow, GColorWhite));
  gpath_draw_filled(ctx, s_bolt);
}

static void draw_fog(GContext *ctx, GPoint c, int r) {
  graphics_context_set_stroke_color(ctx, C(GColorLightGray, GColorWhite));
  graphics_context_set_stroke_width(ctx, r >= 14 ? 3 : 1);
  for (int i = 0; i < 3; i++) {
    int y = c.y + r * 36 / 100 + i * r * 22 / 100, x0 = c.x - r * 70 / 100 + (i % 2) * r / 6;
    graphics_draw_line(ctx, GPoint(x0, y), GPoint(x0 + r * 120 / 100, y));
  }
}

/** The icon for a weather code, centred on c, about 2r across, on a background of colour bg. */
static void draw_icon(GContext *ctx, int code, bool day, GPoint c, int r, GColor bg) {
  Sky sky = sky_of(code);
  GColor edge = C(GColorDarkGray, GColorBlack);
  GColor white = GColorWhite;
  switch (sky) {
    case SKY_CLEAR:
      if (day) draw_sun(ctx, c, r); else draw_moon(ctx, c, r * 3 / 2, bg);
      return;
    case SKY_PARTLY:
      if (day) draw_sun(ctx, GPoint(c.x - r * 30 / 100, c.y - r * 30 / 100), r * 80 / 100);
      else draw_moon(ctx, GPoint(c.x - r * 30 / 100, c.y - r * 34 / 100), r * 120 / 100, bg);
      draw_cloud(ctx, GPoint(c.x + r * 14 / 100, c.y + r * 16 / 100), r * 85 / 100, white, C(bg, GColorBlack));
      return;
    case SKY_CLOUD:
      draw_cloud(ctx, GPoint(c.x + r / 4, c.y - r / 5), r * 70 / 100, C(GColorLightGray, white), C(bg, GColorBlack));
      draw_cloud(ctx, GPoint(c.x - r / 8, c.y + r / 8), r * 85 / 100, white, C(bg, GColorBlack));
      return;
    case SKY_FOG:
      draw_cloud(ctx, GPoint(c.x, c.y - r / 5), r * 85 / 100, C(GColorLightGray, white), C(bg, GColorBlack));
      draw_fog(ctx, c, r);
      return;
    case SKY_DRIZZLE:
    case SKY_RAIN:
    case SKY_SNOW:
      draw_cloud(ctx, GPoint(c.x, c.y - r / 4), r * 90 / 100, C(sky == SKY_SNOW ? white : GColorLightGray, white), edge);
      draw_drops(ctx, GPoint(c.x, c.y - r / 8), r, sky == SKY_DRIZZLE, sky == SKY_SNOW);
      return;
    case SKY_STORM:
      draw_cloud(ctx, GPoint(c.x, c.y - r / 4), r * 90 / 100, C(GColorDarkGray, white), C(GColorBlack, GColorBlack));
      draw_bolt(ctx, GPoint(c.x, c.y - r / 4), r);
      return;
  }
}

// ---------------------------------------------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------------------------------------------

static GFont font(const char *key) { return fonts_get_system_font(key); }

static void text(GContext *ctx, const char *s, const char *font_key, GRect box, GTextAlignment align, GColor color) {
  graphics_context_set_text_color(ctx, color);
  graphics_draw_text(ctx, s, font(font_key), box, GTextOverflowModeTrailingEllipsis, align, NULL);
}

static int text_width(const char *s, const char *font_key) {
  return graphics_text_layout_get_content_size(s, font(font_key), GRect(0, 0, 400, 60),
                                               GTextOverflowModeTrailingEllipsis, GTextAlignmentLeft).w;
}

// "4 PM" or "16:00", following the watch's clock setting.
static void hour_name(int h, char *buf, int n, bool short_form) {
  h = ((h % 24) + 24) % 24;
  bool h24 = s_w.clock == 2 || (s_w.clock == 0 && clock_is_24h_style());
  if (h24) {
    snprintf(buf, n, short_form ? "%d" : "%d:00", h);
  } else {
    int h12 = h % 12 ? h % 12 : 12;
    snprintf(buf, n, short_form ? "%d%s" : "%d %s", h12, short_form ? (h < 12 ? "a" : "p") : (h < 12 ? "AM" : "PM"));
  }
}

// A degree sign drawn as a small ring (the big number font has no symbols).
static void degree(GContext *ctx, GPoint at, int r, GColor color) {
  graphics_context_set_stroke_color(ctx, color);
  graphics_context_set_stroke_width(ctx, r >= 4 ? 2 : 1);
  graphics_draw_circle(ctx, at, r);
}

// What's next: "Rain at 4 PM", "Rain now", "Snow at 9 AM" or "No rain for 24 h".
static void rain_summary(char *buf, int n, int *hour_index) {
  int start = hour_offset();
  *hour_index = -1;
  for (int i = start; i < HOURS; i++) {
    if (is_wet(i)) { *hour_index = i; break; }
  }
  if (*hour_index < 0) {
    snprintf(buf, n, "No rain for %d h", HOURS - start);
    return;
  }
  const char *what = is_snow(s_w.h_code[*hour_index]) ? "Snow" : "Rain";
  if (*hour_index == start) { snprintf(buf, n, "%s now", what); return; }
  char h[8];
  hour_name(s_w.hour0 + *hour_index, h, sizeof(h), false);
  snprintf(buf, n, "%s at %s", what, h);
}

// ---------------------------------------------------------------------------------------------------------------
// Pages
// ---------------------------------------------------------------------------------------------------------------

// The part of the screen that is safe to draw text in (round screens lose their corners).
static GRect content(GRect b) {
#ifdef PBL_ROUND
  int inset = b.size.w / 7;
  return grect_inset(b, GEdgeInsets(b.size.w / 18, inset, b.size.w / 9, inset));
#else
  return GRect(b.origin.x + 2, b.origin.y, b.size.w - 10, b.size.h);   // room for the page dots on the right
#endif
}

static int at(GRect c, int per_mille) { return c.origin.y + c.size.h * per_mille / 1000; }

static void draw_now(GContext *ctx, GRect b) {
  GColor bg = sky_background();
  graphics_context_set_fill_color(ctx, bg);
  graphics_fill_rect(ctx, b, 0, GCornerNone);
  GRect c = content(b);
  GColor fg = GColorWhite;
  bool big = c.size.h >= 190;
  if (!s_w.valid) {
    text(ctx, "Raincheck", FONT_KEY_GOTHIC_28_BOLD, GRect(c.origin.x, at(c, 250), c.size.w, 34), GTextAlignmentCenter, fg);
    text(ctx, s_error[0] ? s_error : "Getting the forecast…", FONT_KEY_GOTHIC_18, GRect(c.origin.x, at(c, 470),
         c.size.w, 50), GTextAlignmentCenter, fg);
    draw_icon(ctx, 2, true, GPoint(b.size.w / 2, at(c, 760)), 18, bg);
    return;
  }
  text(ctx, s_w.city[0] ? s_w.city : "Here", big ? FONT_KEY_GOTHIC_24_BOLD : FONT_KEY_GOTHIC_18_BOLD,
       GRect(c.origin.x, c.origin.y - 2, c.size.w, 28), GTextAlignmentCenter, fg);

  // Icon on the left, the temperature on the right.
  int icon_r = big ? 34 : 22;
  int row_y = at(c, big ? 300 : 290);
  int mid = b.size.w / 2;
  draw_icon(ctx, s_w.code, s_w.is_day, GPoint(mid - icon_r - 6, row_y), icon_r, bg);
  char t[8];
  snprintf(t, sizeof(t), "%d", s_w.temp);
  const char *num_font = FONT_KEY_LECO_42_NUMBERS;
  int tw = text_width(t, num_font);
  int tx = mid + 2;
  text(ctx, t, num_font, GRect(tx, row_y - 27, tw + 4, 50), GTextAlignmentLeft, fg);
  degree(ctx, GPoint(tx + tw + 7, row_y - 17), 4, fg);

  text(ctx, describe(s_w.code), big ? FONT_KEY_GOTHIC_28_BOLD : FONT_KEY_GOTHIC_24_BOLD,
       GRect(c.origin.x, at(c, big ? 470 : 440), c.size.w, 32), GTextAlignmentCenter, fg);
  char line[40];
  snprintf(line, sizeof(line), "%d° / %d°   Feels %d°", s_w.hi, s_w.lo, s_w.feels);
  text(ctx, line, FONT_KEY_GOTHIC_18, GRect(c.origin.x, at(c, big ? 600 : 590), c.size.w, 22), GTextAlignmentCenter, fg);
  const char *speed = s_w.metric ? "km/h" : "mph";
  snprintf(line, sizeof(line), c.size.w >= 160 ? "Wind %d %s   Humidity %d%%" : "Wind %d %s  Hum. %d%%",
           s_w.wind, speed, s_w.humidity);
  text(ctx, line, FONT_KEY_GOTHIC_14, GRect(c.origin.x, at(c, big ? 700 : 705), c.size.w, 18), GTextAlignmentCenter, fg);

  // The pill: when rain is next.
  char pill[28];
  int idx;
  if (s_updating) snprintf(pill, sizeof(pill), "Updating…");
  else rain_summary(pill, sizeof(pill), &idx);
  int pw = text_width(pill, FONT_KEY_GOTHIC_18_BOLD) + 24, ph = 24;
  GRect pr = GRect(mid - pw / 2, at(c, big ? 840 : 830), pw, ph);
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, pr, ph / 2, GCornersAll);
#ifndef PBL_COLOR
  graphics_context_set_stroke_color(ctx, GColorWhite);
  graphics_draw_round_rect(ctx, pr, ph / 2);
#endif
  text(ctx, pill, FONT_KEY_GOTHIC_18_BOLD, GRect(pr.origin.x, pr.origin.y - 1, pw, ph), GTextAlignmentCenter, GColorWhite);
}

static void dotted_line(GContext *ctx, int x0, int x1, int y, GColor color) {
  graphics_context_set_stroke_color(ctx, color);
  for (int x = x0; x < x1; x += 4) graphics_draw_pixel(ctx, GPoint(x, y));
}

static void draw_rain(GContext *ctx, GRect b) {
  GColor bg = C(GColorOxfordBlue, GColorBlack);
  graphics_context_set_fill_color(ctx, bg);
  graphics_fill_rect(ctx, b, 0, GCornerNone);
  GRect c = content(b);
  int start = hour_offset(), idx;
  char title[28], sub[40];
  rain_summary(title, sizeof(title), &idx);
  if (idx >= 0) {
    int amt = s_w.h_rain[idx];                  // hundredths of an inch, or tenths of a mm
    if (s_w.metric) snprintf(sub, sizeof(sub), "%d%% chance, %d.%d mm", s_w.h_prob[idx], amt / 10, amt % 10);
    else snprintf(sub, sizeof(sub), "%d%% chance, %d.%02d in", s_w.h_prob[idx], amt / 100, amt % 100);
  } else {
    int most = 0;
    for (int i = start; i < HOURS; i++) if (s_w.h_prob[i] > most) most = s_w.h_prob[i];
    snprintf(sub, sizeof(sub), "Highest chance %d%%", most);
  }
  bool big = c.size.h >= 190;
  text(ctx, title, big ? FONT_KEY_GOTHIC_28_BOLD : FONT_KEY_GOTHIC_24_BOLD, GRect(c.origin.x, c.origin.y - 4,
       c.size.w, 30), GTextAlignmentCenter, GColorWhite);
  text(ctx, sub, FONT_KEY_GOTHIC_18, GRect(c.origin.x, c.origin.y + (big ? 26 : 22), c.size.w, 22),
       GTextAlignmentCenter, C(GColorPictonBlue, GColorWhite));

  // Bars: the chance of rain for each of the next 12 hours.
  int top = c.origin.y + (big ? 66 : 56), bottom = c.origin.y + c.size.h - 20;
  int x0 = c.origin.x + PBL_IF_ROUND_ELSE(12, 6), x1 = c.origin.x + c.size.w - PBL_IF_ROUND_ELSE(10, 4);
  int h = bottom - top;
  dotted_line(ctx, x0, x1, top, C(GColorPictonBlue, GColorWhite));
  dotted_line(ctx, x0, x1, top + h / 2, C(GColorCobaltBlue, GColorWhite));
  text(ctx, "100%", FONT_KEY_GOTHIC_14, GRect(x0, top - 15, 40, 16), GTextAlignmentLeft, C(GColorPictonBlue, GColorWhite));
  int n = RAIN_BARS, slot = (x1 - x0) / n, bw = slot * 2 / 3;
  if (bw < 3) bw = 3;
  for (int k = 0; k < n && start + k < HOURS; k++) {
    int i = start + k;
    int bh = h * s_w.h_prob[i] / 100;
    if (bh < 3) bh = 3;
    GRect bar = GRect(x0 + k * slot + (slot - bw) / 2, bottom - bh, bw, bh);
#ifdef PBL_COLOR
    GColor col = i == idx ? GColorVividCerulean : s_w.h_prob[i] >= 50 ? GColorPictonBlue :
                 s_w.h_prob[i] >= 20 ? GColorCadetBlue : GColorCobaltBlue;
    graphics_context_set_fill_color(ctx, col);
    graphics_fill_rect(ctx, bar, 2, GCornersTop);
#else
    graphics_context_set_fill_color(ctx, GColorWhite);
    graphics_fill_rect(ctx, bar, 1, GCornersTop);
    if (i != idx && bar.size.h > 4) {                // other hours outlined, the rainy one solid
      graphics_context_set_fill_color(ctx, GColorBlack);
      graphics_fill_rect(ctx, grect_inset(bar, GEdgeInsets(1, 1, 0, 1)), 0, GCornerNone);
      for (int y = bar.origin.y + 2; y < bottom; y += 2)
        graphics_draw_line(ctx, GPoint(bar.origin.x + 1, y), GPoint(bar.origin.x + bar.size.w - 2, y));
    }
#endif
  }
  graphics_context_set_stroke_color(ctx, C(GColorPictonBlue, GColorWhite));
  graphics_draw_line(ctx, GPoint(x0, bottom), GPoint(x1, bottom));
  // Hour labels: Now, then every 3 hours.
  for (int k = 0; k < n; k += 3) {
    char lbl[8];
    if (k == 0) snprintf(lbl, sizeof(lbl), "Now");
    else hour_name(s_w.hour0 + start + k, lbl, sizeof(lbl), true);
    text(ctx, lbl, FONT_KEY_GOTHIC_14, GRect(x0 + k * slot + slot / 2 - 20, bottom, 40, 16), GTextAlignmentCenter,
         C(GColorLightGray, GColorWhite));
  }
}

static void draw_temperature(GContext *ctx, GRect b) {
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, b, 0, GCornerNone);
  GRect c = content(b);
  bool big = c.size.h >= 190;
  int start = hour_offset();
  int n = HOURS - start;
  int lo = 999, hi = -999, ilo = start, ihi = start;
  for (int i = start; i < HOURS; i++) {
    if (s_w.h_temp[i] < lo) { lo = s_w.h_temp[i]; ilo = i; }
    if (s_w.h_temp[i] > hi) { hi = s_w.h_temp[i]; ihi = i; }
  }
  text(ctx, "Temperature", big ? FONT_KEY_GOTHIC_28_BOLD : FONT_KEY_GOTHIC_24_BOLD,
       GRect(c.origin.x, c.origin.y - 4, c.size.w, 30), GTextAlignmentCenter, GColorWhite);
  char sub[32];
  snprintf(sub, sizeof(sub), "Next %d h: %d° to %d°", n, lo, hi);
  text(ctx, sub, FONT_KEY_GOTHIC_18, GRect(c.origin.x, c.origin.y + (big ? 26 : 22), c.size.w, 22),
       GTextAlignmentCenter, C(GColorMelon, GColorWhite));

  int x0 = c.origin.x + PBL_IF_ROUND_ELSE(12, 4), x1 = c.origin.x + c.size.w - PBL_IF_ROUND_ELSE(10, 4);
  int icons_y = c.origin.y + (big ? 72 : 60);
  int top = icons_y + (big ? 34 : 26), bottom = c.origin.y + c.size.h - 20;
  // A little icon every 6 hours.
  for (int k = 0; k < 4; k++) {
    int i = start + k * n / 4 + n / 8;
    if (i >= HOURS) break;
    int x = x0 + (x1 - x0) * (2 * k + 1) / 8;
    draw_icon(ctx, s_w.h_code[i], s_w.h_day[i], GPoint(x, icons_y), big ? 11 : 8, GColorBlack);
  }
  // The curve, filled underneath.
  int span = hi - lo < 6 ? 6 : hi - lo;
  int pad = 14;                                 // room above the warmest point for its label
  GPoint pts[HOURS];
  for (int k = 0; k < n; k++) {
    int i = start + k;
    pts[k].x = x0 + (x1 - x0) * k / (n - 1);
    pts[k].y = bottom - (bottom - top - pad) * (s_w.h_temp[i] - lo) / span;
  }
#ifdef PBL_COLOR
  graphics_context_set_stroke_color(ctx, GColorBulgarianRose);
  graphics_context_set_stroke_width(ctx, 1);
  for (int x = x0; x <= x1; x++) {
    int k = (x - x0) * (n - 1) / (x1 - x0);
    if (k >= n - 1) k = n - 2;
    int dx = pts[k + 1].x - pts[k].x;
    int y = dx ? pts[k].y + (pts[k + 1].y - pts[k].y) * (x - pts[k].x) / dx : pts[k].y;
    graphics_draw_line(ctx, GPoint(x, y), GPoint(x, bottom));
  }
#else
  graphics_context_set_stroke_color(ctx, GColorWhite);
  for (int x = x0; x <= x1; x += 2) {
    int k = (x - x0) * (n - 1) / (x1 - x0);
    if (k >= n - 1) k = n - 2;
    int dx = pts[k + 1].x - pts[k].x;
    int y = dx ? pts[k].y + (pts[k + 1].y - pts[k].y) * (x - pts[k].x) / dx : pts[k].y;
    for (int yy = y + 2 + (x / 2) % 2; yy < bottom; yy += 2) graphics_draw_pixel(ctx, GPoint(x, yy));
  }
#endif
  graphics_context_set_stroke_color(ctx, C(GColorMelon, GColorWhite));
  graphics_context_set_stroke_width(ctx, 3);
  for (int k = 0; k + 1 < n; k++) graphics_draw_line(ctx, pts[k], pts[k + 1]);
  graphics_context_set_stroke_width(ctx, 1);
  // Warmest and coldest points.
  int marks[2] = { ihi - start, ilo - start };
  for (int m = 0; m < 2; m++) {
    GPoint p = pts[marks[m]];
    fill_circle(ctx, p, 4, GColorWhite);
    fill_circle(ctx, p, 2, C(GColorBulgarianRose, GColorBlack));
    char v[12];
    snprintf(v, sizeof(v), "%d°", m == 0 ? hi : lo);
    int lx = p.x - 18;
    if (lx < x0) lx = x0;
    if (lx > x1 - 36) lx = x1 - 36;
    text(ctx, v, FONT_KEY_GOTHIC_18_BOLD, GRect(lx, p.y - 22, 36, 20), GTextAlignmentCenter, GColorWhite);
  }
  graphics_context_set_stroke_color(ctx, C(GColorMelon, GColorWhite));
  graphics_draw_line(ctx, GPoint(x0, bottom), GPoint(x1, bottom));
  for (int k = 0; k < 4; k++) {
    char lbl[8];
    hour_name(s_w.hour0 + start + k * n / 4, lbl, sizeof(lbl), true);
    int x = x0 + (x1 - x0) * k / 4;
    text(ctx, lbl, FONT_KEY_GOTHIC_14, GRect(x - 4, bottom, 36, 16), GTextAlignmentLeft, C(GColorMelon, GColorWhite));
  }
}

static void draw_week(GContext *ctx, GRect b) {
  graphics_context_set_fill_color(ctx, GColorBlack);
  graphics_fill_rect(ctx, b, 0, GCornerNone);
  GRect c = content(b);
  bool big = c.size.h >= 190;
  text(ctx, "This week", big ? FONT_KEY_GOTHIC_28_BOLD : FONT_KEY_GOTHIC_24_BOLD,
       GRect(c.origin.x, c.origin.y - 4, c.size.w, 30), GTextAlignmentCenter, GColorWhite);
  int top = c.origin.y + (big ? 34 : 28);
  int row_h = big ? 26 : 20;
  int rows = (c.origin.y + c.size.h - top) / row_h;
  if (rows > DAYS) rows = DAYS;
#ifdef PBL_ROUND
  if (rows > 5) rows = 5;                       // the curve of the screen cuts the rows near the top and bottom
#endif
  int week_lo = 999, week_hi = -999;
  for (int d = 0; d < DAYS; d++) {
    if (s_w.d_lo[d] < week_lo) week_lo = s_w.d_lo[d];
    if (s_w.d_hi[d] > week_hi) week_hi = s_w.d_hi[d];
  }
  int span = week_hi - week_lo < 1 ? 1 : week_hi - week_lo;
  static const char *names[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
  bool wide = c.size.w >= 160;
  const char *f = big ? FONT_KEY_GOTHIC_18_BOLD : FONT_KEY_GOTHIC_14_BOLD;
  for (int d = 0; d < rows; d++) {
    GRect row = GRect(c.origin.x, top + d * row_h, c.size.w, row_h - 2);
    int cy = row.origin.y + (row_h - 2) / 2;
#ifdef PBL_COLOR
    if (d % 2 == 0) {
      graphics_context_set_fill_color(ctx, GColorDarkGray);
      graphics_fill_rect(ctx, row, 4, GCornersAll);
    }
    GColor rowbg = d % 2 == 0 ? GColorDarkGray : GColorBlack;
#else
    if (d > 0) dotted_line(ctx, row.origin.x + 2, row.origin.x + row.size.w - 2, row.origin.y - 1, GColorWhite);
    GColor rowbg = GColorBlack;
#endif
    GColor fg = GColorWhite;
    int ty = cy - (big ? 12 : 10);
    // Columns, left to right: day, icon, chance of rain (wide screens), low, range bar, high.
    bool roomy = c.size.w >= 200;                // room to spell out "Today"
    int name_w = roomy ? 50 : wide ? 34 : 28, ir = big ? 9 : 7, prob_w = wide ? 36 : 0, num_w = big ? 27 : 24;
    const char *name = d == 0 ? (roomy ? "Today" : "Tdy") : names[(s_w.wday0 + d) % 7];
    text(ctx, name, f, GRect(row.origin.x + 4, ty, name_w, 22), GTextAlignmentLeft,
         d == 0 ? C(GColorIcterine, fg) : fg);
    int x = row.origin.x + 4 + name_w + ir;
    draw_icon(ctx, s_w.d_code[d], true, GPoint(x, cy), ir, rowbg);
    x += ir + 3;
    char v[12];
    if (prob_w) {
      if (s_w.d_prob[d] >= 20) {
        snprintf(v, sizeof(v), "%d%%", s_w.d_prob[d]);
        text(ctx, v, f, GRect(x, ty, prob_w, 22), GTextAlignmentLeft, C(GColorPictonBlue, fg));
      }
      x += prob_w;
    }
    int right = row.origin.x + row.size.w - 3;
    snprintf(v, sizeof(v), "%d°", s_w.d_lo[d]);
    text(ctx, v, f, GRect(x, ty, num_w, 22), GTextAlignmentRight, fg);
    snprintf(v, sizeof(v), "%d°", s_w.d_hi[d]);
    text(ctx, v, f, GRect(right - num_w, ty, num_w, 22), GTextAlignmentRight, fg);
    // The range bar: where this day's low and high sit in the week.
    int bx0 = x + num_w + 5, bx1 = right - num_w - 3;
    int by = cy - 2;
    if (bx1 - bx0 > 10) {
      graphics_context_set_fill_color(ctx, C(GColorBlack, GColorBlack));
      graphics_fill_rect(ctx, GRect(bx0, by, bx1 - bx0, 5), 2, GCornersAll);
#ifndef PBL_COLOR
      graphics_context_set_stroke_color(ctx, GColorWhite);
      dotted_line(ctx, bx0, bx1, by + 2, GColorWhite);
#endif
      int a = bx0 + (bx1 - bx0) * (s_w.d_lo[d] - week_lo) / span;
      int z = bx0 + (bx1 - bx0) * (s_w.d_hi[d] - week_lo) / span;
      if (z - a < 5) z = a + 5;
#ifdef PBL_COLOR
      int segs = 6;
      for (int sg = 0; sg < segs; sg++) {
        int sa = a + (z - a) * sg / segs, sz = a + (z - a) * (sg + 1) / segs;
        int f_at = s_w.d_lo[d] + (s_w.d_hi[d] - s_w.d_lo[d]) * (2 * sg + 1) / (2 * segs);
        graphics_context_set_fill_color(ctx, temp_color(s_w.metric ? f_at * 9 / 5 + 32 : f_at));
        graphics_fill_rect(ctx, GRect(sa, by, sz - sa + 1, 5), sg == 0 || sg == segs - 1 ? 2 : 0,
                           sg == 0 ? GCornersLeft : sg == segs - 1 ? GCornersRight : GCornerNone);
      }
#else
      graphics_context_set_fill_color(ctx, GColorWhite);
      graphics_fill_rect(ctx, GRect(a, by, z - a, 5), 2, GCornersAll);
#endif
    }
  }
}

static void draw_dots(GContext *ctx, GRect b) {
  for (int i = 0; i < PAGES; i++) {
#ifdef PBL_ROUND
    GPoint p = GPoint(b.size.w / 2 - (PAGES - 1) * 5 + i * 10, b.size.h - 9);
#else
    GPoint p = GPoint(b.size.w - 5, b.size.h / 2 - (PAGES - 1) * 5 + i * 10);
#endif
    graphics_context_set_fill_color(ctx, GColorWhite);
    graphics_context_set_stroke_color(ctx, GColorWhite);
    if (i == s_page) graphics_fill_circle(ctx, p, 3);
    else graphics_draw_circle(ctx, p, 2);
  }
}

static void update_proc(Layer *layer, GContext *ctx) {
  GRect b = layer_get_bounds(layer);
  graphics_context_set_antialiased(ctx, true);
  if (!s_w.valid && s_page != 0) s_page = 0;
  switch (s_page) {
    case 0: draw_now(ctx, b); break;
    case 1: draw_rain(ctx, b); break;
    case 2: draw_temperature(ctx, b); break;
    default: draw_week(ctx, b); break;
  }
  if (s_w.valid) draw_dots(ctx, b);
}

static void redraw(void) {
  if (s_layer) layer_mark_dirty(s_layer);
}

// ---------------------------------------------------------------------------------------------------------------
// Talking to the phone
// ---------------------------------------------------------------------------------------------------------------

static void updating_done(void *data) {
  s_updating_timer = NULL;
  s_updating = false;
  redraw();
}

static void __attribute__((unused)) request_refresh(void) {
  DictionaryIterator *out;
  if (app_message_outbox_begin(&out) != APP_MSG_OK) return;
  dict_write_uint8(out, MESSAGE_KEY_CMD, 1);
  app_message_outbox_send();
  s_updating = true;
  if (s_updating_timer) app_timer_cancel(s_updating_timer);
  s_updating_timer = app_timer_register(20000, updating_done, NULL);
  redraw();
}

static void refresh_tick(void *data) {
#ifndef RAINCHECK_DEMO
  request_refresh();
#endif
  s_refresh_timer = app_timer_register(REFRESH_MS, refresh_tick, NULL);
}

static int32_t int_of(DictionaryIterator *iter, uint32_t key, int32_t fallback) {
  Tuple *t = dict_find(iter, key);
  return t ? t->value->int32 : fallback;
}

static void copy_bytes(DictionaryIterator *iter, uint32_t key, uint8_t *dst, int n) {
  Tuple *t = dict_find(iter, key);
  memset(dst, 0, n);
  if (t) memcpy(dst, (const uint8_t *)t->value, t->length < n ? t->length : n);
}

static void copy_int16s(DictionaryIterator *iter, uint32_t key, int16_t *dst, int n) {
  Tuple *t = dict_find(iter, key);
  memset(dst, 0, n * sizeof(int16_t));
  if (!t) return;
  const uint8_t *data = (const uint8_t *)t->value;
  for (int i = 0; i < n && 2 * i + 1 < t->length; i++) dst[i] = (int16_t)(data[2 * i] | (data[2 * i + 1] << 8));
}

static void inbox_received(DictionaryIterator *iter, void *context) {
#ifdef RAINCHECK_DEMO
  return;                                       // screenshots: keep the made-up forecast
#endif
  Tuple *err = dict_find(iter, MESSAGE_KEY_ERR);
  if (err) {
    snprintf(s_error, sizeof(s_error), "%s", err->value->cstring);
    s_updating = false;
    redraw();
    return;
  }
  if (!dict_find(iter, MESSAGE_KEY_TEMP)) return;
  Weather w;
  memset(&w, 0, sizeof(w));
  w.version = WEATHER_VERSION;
  w.valid = 1;
  Tuple *city = dict_find(iter, MESSAGE_KEY_CITY);
  if (city) snprintf(w.city, sizeof(w.city), "%s", city->value->cstring);
  w.temp = int_of(iter, MESSAGE_KEY_TEMP, 0);
  w.feels = int_of(iter, MESSAGE_KEY_FEELS, w.temp);
  w.code = int_of(iter, MESSAGE_KEY_CODE, 3);
  w.is_day = int_of(iter, MESSAGE_KEY_IS_DAY, 1);
  w.hi = int_of(iter, MESSAGE_KEY_HI, w.temp);
  w.lo = int_of(iter, MESSAGE_KEY_LO, w.temp);
  w.wind = int_of(iter, MESSAGE_KEY_WIND, 0);
  w.humidity = int_of(iter, MESSAGE_KEY_HUMIDITY, 0);
  w.metric = int_of(iter, MESSAGE_KEY_METRIC, 0);
  w.clock = int_of(iter, MESSAGE_KEY_CLOCK, 0);
  w.updated = int_of(iter, MESSAGE_KEY_UPDATED, time(NULL));
  w.hour0 = int_of(iter, MESSAGE_KEY_HOUR0, 0);
  w.wday0 = int_of(iter, MESSAGE_KEY_WDAY0, 0);
  copy_int16s(iter, MESSAGE_KEY_H_TEMP, w.h_temp, HOURS);
  copy_bytes(iter, MESSAGE_KEY_H_PROB, w.h_prob, HOURS);
  copy_bytes(iter, MESSAGE_KEY_H_RAIN, w.h_rain, HOURS);
  copy_bytes(iter, MESSAGE_KEY_H_CODE, w.h_code, HOURS);
  copy_bytes(iter, MESSAGE_KEY_H_DAY, w.h_day, HOURS);
  copy_bytes(iter, MESSAGE_KEY_D_CODE, w.d_code, DAYS);
  copy_bytes(iter, MESSAGE_KEY_D_PROB, w.d_prob, DAYS);
  copy_int16s(iter, MESSAGE_KEY_D_HI, w.d_hi, DAYS);
  copy_int16s(iter, MESSAGE_KEY_D_LO, w.d_lo, DAYS);
  s_w = w;
  s_error[0] = '\0';
  s_updating = false;
  save_weather();
  redraw();
}

// ---------------------------------------------------------------------------------------------------------------
// Buttons and app
// ---------------------------------------------------------------------------------------------------------------

static void up_click(ClickRecognizerRef r, void *ctx) {
  if (!s_w.valid) return;
  s_page = (s_page + PAGES - 1) % PAGES;
  redraw();
}
static void down_click(ClickRecognizerRef r, void *ctx) {
  if (!s_w.valid) return;
  s_page = (s_page + 1) % PAGES;
  redraw();
}
static void select_click(ClickRecognizerRef r, void *ctx) {
#ifndef RAINCHECK_DEMO
  request_refresh();
#endif
}

static void click_config(void *ctx) {
  window_single_click_subscribe(BUTTON_ID_UP, up_click);
  window_single_click_subscribe(BUTTON_ID_DOWN, down_click);
  window_single_click_subscribe(BUTTON_ID_SELECT, select_click);
}

#ifdef RAINCHECK_DEMO
// Store screenshots: a made-up December afternoon, one page every 8 s (the CI workflow shoots 4 s into each).
static void load_demo(void) {
  static const int16_t temps[HOURS] = { 52, 53, 52, 50, 48, 46, 45, 44, 43, 42, 41, 40,
                                        39, 38, 38, 37, 37, 38, 40, 43, 46, 49, 51, 52 };
  static const uint8_t probs[HOURS] = { 10, 15, 35, 70, 85, 60, 40, 20, 10, 5, 5, 5,
                                        5, 5, 10, 10, 15, 20, 20, 15, 10, 5, 5, 5 };
  static const uint8_t rain[HOURS] = { 0, 0, 1, 4, 9, 3, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
  static const uint8_t codes[HOURS] = { 2, 2, 3, 61, 63, 61, 3, 3, 2, 1, 0, 0, 0, 0, 1, 1, 2, 2, 2, 2, 1, 1, 1, 2 };
  static const uint8_t days[HOURS] = { 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1 };
  static const uint8_t d_code[DAYS] = { 61, 0, 2, 71, 3, 95, 1 };
  static const uint8_t d_prob[DAYS] = { 85, 5, 15, 70, 30, 60, 10 };
  static const int16_t d_hi[DAYS] = { 54, 58, 49, 36, 41, 50, 55 };
  static const int16_t d_lo[DAYS] = { 37, 39, 33, 24, 28, 38, 40 };
  memset(&s_w, 0, sizeof(s_w));
  s_w.version = WEATHER_VERSION;
  s_w.valid = 1;
  snprintf(s_w.city, sizeof(s_w.city), "Kansas City");
  s_w.temp = 52; s_w.feels = 48; s_w.code = 2; s_w.is_day = 1; s_w.hi = 54; s_w.lo = 37;
  s_w.wind = 9; s_w.humidity = 64;
  s_w.updated = time(NULL);
  s_w.hour0 = 13; s_w.wday0 = 4;
  memcpy(s_w.h_temp, temps, sizeof(temps));
  memcpy(s_w.h_prob, probs, sizeof(probs));
  memcpy(s_w.h_rain, rain, sizeof(rain));
  memcpy(s_w.h_code, codes, sizeof(codes));
  memcpy(s_w.h_day, days, sizeof(days));
  memcpy(s_w.d_code, d_code, sizeof(d_code));
  memcpy(s_w.d_prob, d_prob, sizeof(d_prob));
  memcpy(s_w.d_hi, d_hi, sizeof(d_hi));
  memcpy(s_w.d_lo, d_lo, sizeof(d_lo));
}

static int s_demo_step;
static void demo_tick(void *data) {
  // Now, Rain, Temperature, This week, then Now again on a stormy night.
  s_demo_step++;
  if (s_demo_step < PAGES) s_page = s_demo_step;
  else if (s_demo_step == PAGES) { s_page = 0; s_w.code = 95; s_w.is_day = 0; s_w.temp = 47; s_w.feels = 44; }
  else if (s_demo_step == PAGES + 1) { s_w.code = 73; s_w.is_day = 1; s_w.temp = 29; s_w.feels = 21; }
  redraw();
  if (s_demo_step < PAGES + 1) app_timer_register(8000, demo_tick, NULL);
}
#endif

static void window_load(Window *window) {
  Layer *root = window_get_root_layer(window);
  s_layer = layer_create(layer_get_bounds(root));
  layer_set_update_proc(s_layer, update_proc);
  layer_add_child(root, s_layer);
}

static void window_unload(Window *window) {
  layer_destroy(s_layer);
  s_layer = NULL;
}

static void init(void) {
#ifdef RAINCHECK_DEMO
  load_demo();
#else
  load_weather();
#endif
  s_window = window_create();
  window_set_click_config_provider(s_window, click_config);
  window_set_window_handlers(s_window, (WindowHandlers){ .load = window_load, .unload = window_unload });
  window_stack_push(s_window, true);
  app_message_register_inbox_received(inbox_received);
  app_message_open(1024, 64);
  // The phone fetches a fresh forecast as soon as it starts; ask again every 30 minutes while Raincheck is open.
  s_refresh_timer = app_timer_register(REFRESH_MS, refresh_tick, NULL);
#ifdef RAINCHECK_DEMO
  app_timer_register(8000, demo_tick, NULL);
#endif
}

static void deinit(void) {
  if (s_bolt) gpath_destroy(s_bolt);
  window_destroy(s_window);
}

int main(void) {
  init();
  app_event_loop();
  deinit();
}
