#ifndef RF_HELM_DATE_H
#define RF_HELM_DATE_H

#include <stdbool.h>
#include <time.h>

#include "../deps/c-dt/dt_core.h"
#include "../deps/c-dt/dt_util.h"

// @relation(RF-SW-BUNK-DATE, scope=range_start, role=Implementation)
/* Proleptic Gregorian, 0001-01-01 through 9999-12-31. A zero date is invalid. */
typedef struct { int year, month, day; } RFCivil;

static inline int rf_date_days_in_month(int year, int month)
{
  return year >= 1 && year <= 9999 ? dt_days_in_month(year, month) : 0;
}

static inline bool rf_date_valid(RFCivil d)
{
  return d.day >= 1 && d.day <= rf_date_days_in_month(d.year, d.month);
}

/* Lexicographic field order; this does not validate the dates. */
static inline int rf_date_compare(RFCivil a, RFCivil b)
{
  if (a.year != b.year) return a.year < b.year ? -1 : 1;
  if (a.month != b.month) return a.month < b.month ? -1 : 1;
  return (a.day > b.day) - (a.day < b.day);
}

static inline int rf_date_weekday(RFCivil d)
{
  return rf_date_valid(d) ? (int)dt_dow(dt_from_ymd(d.year, d.month, d.day)) % 7 : -1;
}

static inline RFCivil rf_date_from_serial(dt_t serial)
{
  RFCivil d;
  dt_to_ymd(serial, &d.year, &d.month, &d.day);
  return d;
}

/* Signed distance between two valid civil dates, independent of DST. */
static inline int rf_date_distance(RFCivil from, RFCivil to)
{
  return dt_from_ymd(to.year, to.month, to.day) - dt_from_ymd(from.year, from.month, from.day);
}

static inline RFCivil rf_date_add_days(RFCivil d, int days)
{
  if (!rf_date_valid(d)) return (RFCivil){0};
  dt_t serial = dt_from_ymd(d.year, d.month, d.day);
  if (days < dt_from_ymd(1, 1, 1) - serial || days > dt_from_ymd(9999, 12, 31) - serial)
    return (RFCivil){0};
  return rf_date_from_serial(serial + days);
}

static inline RFCivil rf_date_clamp_day(RFCivil d)
{
  int last = rf_date_days_in_month(d.year, d.month);
  if (d.day > last) d.day = last;
  return d;
}

static inline RFCivil rf_date_add_months(RFCivil d, int months)
{
  if (!rf_date_valid(d)) return (RFCivil){0};
  int index = 12 * (d.year - 1) + d.month - 1;
  if (months < -index || months > 12 * 9999 - 1 - index) return (RFCivil){0};
  index += months;
  return rf_date_clamp_day((RFCivil){index / 12 + 1, index % 12 + 1, d.day});
}

static inline RFCivil rf_date_add_years(RFCivil d, int years)
{
  if (!rf_date_valid(d) || years < 1 - d.year || years > 9999 - d.year) return (RFCivil){0};
  d.year += years;
  return rf_date_clamp_day(d);
}

/* Zero on error (including unrepresentable adjacent dates); no writes on error. */
static inline int rf_date_grid(RFCivil d, int monday, RFCivil out[42])
{
  if (!out || !rf_date_valid(d)) return 0;
  dt_t first = dt_from_ymd(d.year, d.month, 1);
  int leading = (dt_dow(first) + 7 - (monday != 0)) % 7;
  int count = ((leading + rf_date_days_in_month(d.year, d.month) + 6) / 7) * 7;
  dt_t start = first - leading;
  if (start < dt_from_ymd(1, 1, 1) || start + count - 1 > dt_from_ymd(9999, 12, 31))
    return 0;
  for (int i = 0; i < count; i++) out[i] = rf_date_from_serial(start + i);
  return count;
}

static inline RFCivil rf_date_parse(const char *iso)
{
  if (!iso) return (RFCivil){0};
  int fields[3] = {0};
  int field = 0;
  for (int i = 0; i < 10; i++) {
    char c = iso[i];
    if (i == 4 || i == 7) {
      if (c != '-') return (RFCivil){0};
      field++;
    } else {
      if (c < '0' || c > '9') return (RFCivil){0};
      fields[field] = fields[field] * 10 + c - '0';
    }
  }
  RFCivil d = {fields[0], fields[1], fields[2]};
  return !iso[10] && rf_date_valid(d) ? d : (RFCivil){0};
}

static inline void rf_date_write_digits(char *out, int width, int value)
{
  while (width > 0) {
    out[--width] = (char)('0' + value % 10);
    value /= 10;
  }
}

static inline void rf_date_format(RFCivil d, char out[11])
{
  if (!out) return;
  if (!rf_date_valid(d)) {
    out[0] = '\0';
    return;
  }
  rf_date_write_digits(out, 4, d.year);
  rf_date_write_digits(out + 5, 2, d.month);
  rf_date_write_digits(out + 8, 2, d.day);
  out[4] = out[7] = '-';
  out[10] = '\0';
}

/* Only this adapter depends on the clock or local time zone. */
static inline RFCivil rf_date_today(void)
{
  time_t now = time(NULL);
  struct tm local;
  if (now == (time_t)-1 || !localtime_r(&now, &local) ||
      local.tm_year < 1 - 1900 || local.tm_year > 9999 - 1900)
    return (RFCivil){0};
  RFCivil d = {local.tm_year + 1900, local.tm_mon + 1, local.tm_mday};
  return rf_date_valid(d) ? d : (RFCivil){0};
}
// @relation(RF-SW-BUNK-DATE, scope=range_end)

#endif
