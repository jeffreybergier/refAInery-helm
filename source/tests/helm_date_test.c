#include "helm_date.h"

#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

// @relation(RF-SWT-BUNK-DATE, scope=range_start, role=Test)
static int same(RFCivil a, RFCivil b)
{
  return a.year == b.year && a.month == b.month && a.day == b.day;
}

static void test_validation_and_iso(void)
{
  static const char *const good[] = {"0001-01-01", "1582-10-10", "1900-02-28",
                                     "2000-02-29", "2024-09-03", "9999-12-31"};
  static const char *const bad[] = {NULL, "", "2", "2024-", "2024-09-0", "0000-01-01",
    "10000-01-01", "1900-02-29", "2100-02-29", "2024-13-01", "2024-00-01",
    "2024-02-00", "2024-04-31", "2024-2-09", "2024-02-9", "2024-02-+1",
    " 2024-02-29", "2024-02-29 ", "2024-02-29T00:00:00", "2024/02/29", "2024-02-2x"};
  const RFCivil invalid = {0};
  char out[11];
  for (size_t i = 0; i < sizeof good / sizeof *good; i++) {
    RFCivil d = rf_date_parse(good[i]);
    assert(rf_date_valid(d));
    rf_date_format(d, out);
    assert(!strcmp(out, good[i]));
  }
  for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
    assert(same(rf_date_parse(bad[i]), invalid));
  assert(same(rf_date_parse("2024-09-03"), (RFCivil){2024, 9, 3}));
  assert(rf_date_valid((RFCivil){2000, 2, 29}));
  assert(!rf_date_valid((RFCivil){1900, 2, 29}));
  assert(!rf_date_valid((RFCivil){INT_MAX, 1, 1}));
  assert(!rf_date_valid((RFCivil){2024, 1, INT_MIN}));
  rf_date_format((RFCivil){2024, 2, 30}, out);
  assert(!out[0]);

  assert(rf_date_days_in_month(1900, 2) == 28);
  assert(rf_date_days_in_month(2000, 2) == 29);
  assert(rf_date_days_in_month(2024, 4) == 30);
  assert(rf_date_days_in_month(2024, 12) == 31);
  assert(rf_date_days_in_month(2024, -1) == 0);
  assert(rf_date_days_in_month(2024, 13) == 0);
  assert(rf_date_days_in_month(0, 1) == 0);
  assert(rf_date_compare((RFCivil){2024, 1, 2}, (RFCivil){2024, 1, 2}) == 0);
  assert(rf_date_compare((RFCivil){2024, 1, 2}, (RFCivil){2024, 1, 3}) < 0);
  assert(rf_date_compare((RFCivil){2024, 2, 1}, (RFCivil){2024, 1, 31}) > 0);
  assert(rf_date_compare((RFCivil){2024, 12, 31}, (RFCivil){2025, 1, 1}) < 0);
}

static void test_civil_offsets(void)
{
  const RFCivil invalid = {0}, leap = {2024, 2, 29};
  const RFCivil first = {1, 1, 1}, last = {9999, 12, 31};
  assert(rf_date_weekday(first) == 1);
  assert(rf_date_weekday((RFCivil){2000, 2, 29}) == 2);
  assert(rf_date_weekday((RFCivil){2024, 3, 10}) == 0);
  assert(rf_date_weekday(invalid) == -1);
  assert(same(rf_date_add_days((RFCivil){1900, 2, 28}, 1), (RFCivil){1900, 3, 1}));
  assert(same(rf_date_add_days((RFCivil){2000, 3, 1}, -1), (RFCivil){2000, 2, 29}));
  assert(same(rf_date_add_days((RFCivil){2024, 12, 31}, 1), (RFCivil){2025, 1, 1}));
  assert(same(rf_date_add_days((RFCivil){2025, 1, 1}, -1), (RFCivil){2024, 12, 31}));
  assert(same(rf_date_add_days(first, 3652058), last));
  assert(same(rf_date_add_days(last, -3652058), first));
  assert(same(rf_date_add_days(first, -1), invalid));
  assert(same(rf_date_add_days(last, 1), invalid));
  assert(same(rf_date_add_days(leap, INT_MAX), invalid));
  assert(same(rf_date_add_days(leap, INT_MIN), invalid));
  assert(same(rf_date_add_days(invalid, 1), invalid));

  assert(same(rf_date_add_months((RFCivil){2023, 1, 31}, 1), (RFCivil){2023, 2, 28}));
  assert(same(rf_date_add_months((RFCivil){2024, 1, 31}, 1), leap));
  assert(same(rf_date_add_months((RFCivil){2024, 3, 31}, -1), leap));
  assert(same(rf_date_add_months(leap, 1), (RFCivil){2024, 3, 29}));
  assert(same(rf_date_add_months((RFCivil){2024, 12, 31}, 1), (RFCivil){2025, 1, 31}));
  assert(same(rf_date_add_months((RFCivil){2025, 1, 31}, -1), (RFCivil){2024, 12, 31}));
  assert(same(rf_date_add_months(leap, INT_MAX), invalid));
  assert(same(rf_date_add_months(leap, INT_MIN), invalid));
  assert(same(rf_date_add_months(invalid, 1), invalid));
  assert(same(rf_date_add_years(leap, 1), (RFCivil){2025, 2, 28}));
  assert(same(rf_date_add_years(leap, -1), (RFCivil){2023, 2, 28}));
  assert(same(rf_date_add_years(leap, 4), (RFCivil){2028, 2, 29}));
  assert(same(rf_date_add_years((RFCivil){2024, 3, 1}, 1), (RFCivil){2025, 3, 1}));
  assert(same(rf_date_add_years(leap, INT_MAX), invalid));
  assert(same(rf_date_add_years(leap, INT_MIN), invalid));
  assert(same(rf_date_add_years(invalid, 1), invalid));

  const RFCivil today = {2028, 2, 29};
  assert(same(rf_date_add_months(today, -12), (RFCivil){2027, 2, 28}));
  assert(same(rf_date_add_days(rf_date_add_months(today, 24), 1), (RFCivil){2030, 3, 1}));
}

static void test_zone_independence(void)
{
  static const struct { RFCivil before, after; } transitions[] = {
    {{2024, 3, 9},  {2024, 3, 11}},  /* New York spring */
    {{2024, 11, 2}, {2024, 11, 4}},  /* New York fall */
    {{2024, 3, 30}, {2024, 4, 1}},   /* Berlin spring */
    {{2024, 10, 26},{2024, 10, 28}}, /* Berlin fall */
    {{2011, 12, 29},{2011, 12, 31}}, /* Apia skipped December 30 locally */
  };
  for (size_t i = 0; i < sizeof transitions / sizeof *transitions; i++) {
    assert(same(rf_date_add_days(transitions[i].before, 2), transitions[i].after));
    assert(same(rf_date_add_days(transitions[i].after, -2), transitions[i].before));
  }
  assert(same(rf_date_add_days((RFCivil){2011, 12, 29}, 1), (RFCivil){2011, 12, 30}));
}

static void test_grids(void)
{
  static const struct { RFCivil month, first, last; int monday, count; } cases[] = {
    {{2015, 2, 20}, {2015, 2, 1},  {2015, 2, 28}, 0, 28},
    {{2021, 2, 20}, {2021, 2, 1},  {2021, 2, 28}, 1, 28},
    {{2021, 2, 20}, {2021, 1, 31}, {2021, 3, 6},  0, 35},
    {{2015, 2, 20}, {2015, 1, 26}, {2015, 3, 1},  1, 35},
    {{2020, 8, 20}, {2020, 7, 26}, {2020, 9, 5},  0, 42},
    {{2020, 8, 20}, {2020, 7, 27}, {2020, 9, 6},  1, 42},
    {{2024, 12, 1}, {2024, 12, 1}, {2025, 1, 4},  0, 35},
  };
  const RFCivil untouched = {1999, 1, 1};
  RFCivil out[42];
  for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
    for (int j = 0; j < 42; j++) out[j] = untouched;
    int n = rf_date_grid(cases[i].month, cases[i].monday, out);
    assert(n == cases[i].count);
    assert(same(out[0], cases[i].first));
    assert(same(out[n - 1], cases[i].last));
    int in_month = 0;
    for (int j = 0; j < n; j++) {
      assert(rf_date_weekday(out[j]) == (cases[i].monday + j) % 7);
      if (j) assert(same(out[j], rf_date_add_days(out[j - 1], 1)));
      if (out[j].month == cases[i].month.month) assert(out[j].day == ++in_month);
    }
    assert(in_month == rf_date_days_in_month(cases[i].month.year, cases[i].month.month));
    for (int j = n; j < 42; j++) assert(same(out[j], untouched));
  }
  assert(rf_date_grid((RFCivil){2024, 2, 30}, 0, out) == 0);
  assert(rf_date_grid((RFCivil){1, 1, 1}, 0, out) == 0);
  assert(rf_date_grid((RFCivil){9999, 12, 31}, 1, out) == 0);
  assert(same(out[0], cases[6].first));
  assert(rf_date_grid((RFCivil){2024, 1, 1}, 0, NULL) == 0);
}

static void test_today(void)
{
  time_t before = time(NULL);
  RFCivil got = rf_date_today();
  time_t after = time(NULL);
  struct tm a, b;
  assert(before != (time_t)-1 && after != (time_t)-1);
  assert(localtime_r(&before, &a) && localtime_r(&after, &b));
  assert(rf_date_valid(got));
  assert(same(got, (RFCivil){a.tm_year + 1900, a.tm_mon + 1, a.tm_mday}) ||
         same(got, (RFCivil){b.tm_year + 1900, b.tm_mon + 1, b.tm_mday}));
}

int main(void)
{
  test_validation_and_iso();
  test_civil_offsets();
  test_zone_independence();
  test_grids();
  test_today();
  puts("HELM civil date vectors passed");
  return 0;
}
// @relation(RF-SWT-BUNK-DATE, scope=range_end)
