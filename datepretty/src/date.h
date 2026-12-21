/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* date.h - datepretty engine: civil date/time math, ISO weeks, fixed-offset
 * instants and a small date-expression evaluator. */
#ifndef DATE_DATE_H
#define DATE_DATE_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int y, m, d;
} CivilDate;

typedef struct {
    int h, mi, s;
} CivilTime;

int date_is_leap(int y);
int date_dim(int y, int m);
int date_valid(int y, int m, int d);
int64_t date_days_from_civil(int y, int m, int d);
void date_civil_from_days(int64_t z, int *y, int *m, int *d);
int date_weekday(int y, int m, int d); /* 0 = Monday .. 6 = Sunday */
int date_day_of_year(int y, int m, int d);
int date_iso_week(int y, int m, int d, int *iso_year);
int date_quarter(int m);
int date_parse(const char *s, CivilDate *out);
int time_parse(const char *s, CivilTime *out);
void date_format(const CivilDate *d, char *out, size_t cap);
void date_format_time(const CivilTime *t, char *out, size_t cap);
void date_format_offset(int offset_min, char *out, size_t cap);
void date_format_instant(int64_t sec, int offset_min, char *out, size_t cap);
void date_format_duration(int64_t diff_sec, char *out, size_t cap);

int date_instant_from_civil(int y, int m, int d, int hh, int mi, int ss,
                            int offset_min, int64_t *out_sec);
void date_civil_from_instant(int64_t sec, int offset_min, int *y, int *m, int *d,
                             int *hh, int *mi, int *ss);

enum { DATE_RES_INSTANT = 0, DATE_RES_DIFF = 1 };

typedef struct {
    int kind;
    int64_t sec;        /* INSTANT: UTC seconds since 1970-01-01 */
    int offset_min;     /* INSTANT: display offset */
    int64_t diff_sec;   /* DIFF: signed seconds (left - right for '-', right - left for 'to') */
} DateResult;

/* Evaluates:
 *   now | today | YYYY-MM-DD [HH:MM[:SS]][Z|UTC|+HH:MM|-HH:MM]
 *   ... (+|- N unit [N unit ...])...
 *   ... to ATOM        (difference: ATOM - current)
 *   ... - ATOM         (difference: current - ATOM)
 * Units (case-insensitive): s/sec/second(s), min/minute(s), h/hr/hour(s),
 * d/day(s), w/week(s), mo/month(s), y/year(s). Naive date/times are UTC;
 * offsets are fixed (no DST/IANA zones). Calendar months/years clamp the day.
 */
int date_eval(const char *expr, int64_t now_utc, DateResult *out,
              char *err, size_t errcap);

#endif /* DATE_DATE_H */
