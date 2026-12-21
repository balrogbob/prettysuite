/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* date.c - datepretty engine: civil calendar math, ISO weeks, fixed-offset
 * instants and the date expression evaluator. */
#define _GNU_SOURCE
#include "date.h"

#include <ctype.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

int date_is_leap(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

int date_dim(int y, int m)
{
    static const int dim[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (m < 1 || m > 12) return 0;
    if (m == 2 && date_is_leap(y)) return 29;
    return dim[m - 1];
}

int date_valid(int y, int m, int d)
{
    if (y < 1 || y > 9999) return 0;
    if (m < 1 || m > 12) return 0;
    return d >= 1 && d <= date_dim(y, m);
}

int64_t date_days_from_civil(int y, int m, int d)
{
    int64_t yy = y;
    yy -= (m <= 2) ? 1 : 0;
    int64_t era = (yy >= 0 ? yy : yy - 399) / 400;
    unsigned yoe = (unsigned)(yy - era * 400);
    unsigned mp = (unsigned)(m + (m > 2 ? -3 : 9));
    unsigned doy = (153u * mp + 2u) / 5u + (unsigned)d - 1u;
    unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

void date_civil_from_days(int64_t z, int *y, int *m, int *d)
{
    z += 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460u + doe / 36524u - doe / 146096u) / 365u;
    int yy = (int)(yoe + era * 400);
    unsigned doy = doe - (365u * yoe + yoe / 4u - yoe / 100u);
    unsigned mp = (5u * doy + 2u) / 153u;
    unsigned dd = doy - (153u * mp + 2u) / 5u + 1u;
    unsigned mm = mp + (mp < 10u ? 3u : (unsigned)-9);
    yy += (mm <= 2u) ? 1 : 0;
    if (y) *y = yy;
    if (m) *m = (int)mm;
    if (d) *d = (int)dd;
}

int date_weekday(int y, int m, int d)
{
    int64_t days = date_days_from_civil(y, m, d);
    int64_t w = (days + 3) % 7;
    if (w < 0) w += 7;
    return (int)w;
}

int date_day_of_year(int y, int m, int d)
{
    return (int)(date_days_from_civil(y, m, d) - date_days_from_civil(y, 1, 1)) + 1;
}

int date_iso_week(int y, int m, int d, int *iso_year)
{
    int wd = date_weekday(y, m, d);
    int64_t thursday = date_days_from_civil(y, m, d) + (3 - wd);
    int ty, tm, td;
    date_civil_from_days(thursday, &ty, &tm, &td);
    int64_t jan1 = date_days_from_civil(ty, 1, 1);
    int week = (int)((thursday - jan1) / 7) + 1;
    if (iso_year) *iso_year = ty;
    return week;
}

int date_quarter(int m)
{
    if (m < 1) m = 1;
    if (m > 12) m = 12;
    return (m - 1) / 3 + 1;
}

int date_parse(const char *s, CivilDate *out)
{
    if (!s || strlen(s) != 10) return -1;
    for (int i = 0; i < 10; i++) {
        if (i == 4 || i == 7) {
            if (s[i] != '-') return -1;
        } else if (!isdigit((unsigned char)s[i])) return -1;
    }
    int y = (s[0] - '0') * 1000 + (s[1] - '0') * 100 + (s[2] - '0') * 10 + (s[3] - '0');
    int m = (s[5] - '0') * 10 + (s[6] - '0');
    int d = (s[8] - '0') * 10 + (s[9] - '0');
    if (!date_valid(y, m, d)) return -1;
    if (out) { out->y = y; out->m = m; out->d = d; }
    return 0;
}

int time_parse(const char *s, CivilTime *out)
{
    if (!s) return -1;
    size_t n = strlen(s);
    if (n != 5 && n != 8) return -1;
    for (size_t i = 0; i < n; i++) {
        if (i == 2 || (n == 8 && i == 5)) {
            if (s[i] != ':') return -1;
        } else if (!isdigit((unsigned char)s[i])) return -1;
    }
    int h = (s[0] - '0') * 10 + (s[1] - '0');
    int mi = (s[3] - '0') * 10 + (s[4] - '0');
    int ss = n == 8 ? (s[6] - '0') * 10 + (s[7] - '0') : 0;
    if (h > 23 || mi > 59 || ss > 59) return -1;
    if (out) { out->h = h; out->mi = mi; out->s = ss; }
    return 0;
}

void date_format(const CivilDate *d, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!d) { snprintf(out, cap, "?"); return; }
    snprintf(out, cap, "%04d-%02d-%02d", d->y, d->m, d->d);
}

void date_format_time(const CivilTime *t, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (!t) { snprintf(out, cap, "?"); return; }
    snprintf(out, cap, "%02d:%02d:%02d", t->h, t->mi, t->s);
}

void date_format_offset(int offset_min, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    if (offset_min == 0) { snprintf(out, cap, "UTC"); return; }
    int sign = offset_min < 0 ? -1 : 1;
    int a = offset_min < 0 ? -offset_min : offset_min;
    snprintf(out, cap, "%c%02d:%02d", sign < 0 ? '-' : '+', a / 60, a % 60);
}

static int64_t fdiv64(int64_t a, int64_t b)
{
    int64_t q = a / b;
    int64_t r = a % b;
    if (r < 0) q--;
    return q;
}

int date_instant_from_civil(int y, int m, int d, int hh, int mi, int ss,
                            int offset_min, int64_t *out_sec)
{
    if (!date_valid(y, m, d) || hh < 0 || hh > 23 || mi < 0 || mi > 59 ||
        ss < 0 || ss > 59 || offset_min < -1439 || offset_min > 1439)
        return -1;
    int64_t sec = date_days_from_civil(y, m, d) * 86400 + hh * 3600 + mi * 60 + ss -
                  (int64_t)offset_min * 60;
    if (out_sec) *out_sec = sec;
    return 0;
}

void date_civil_from_instant(int64_t sec, int offset_min, int *y, int *m, int *d,
                             int *hh, int *mi, int *ss)
{
    int64_t local = sec + (int64_t)offset_min * 60;
    int64_t days = fdiv64(local, 86400);
    int64_t rem = local - days * 86400;
    date_civil_from_days(days, y, m, d);
    if (hh) *hh = (int)(rem / 3600);
    if (mi) *mi = (int)((rem % 3600) / 60);
    if (ss) *ss = (int)(rem % 60);
}

void date_format_instant(int64_t sec, int offset_min, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    int y, m, d, hh, mi, ss;
    date_civil_from_instant(sec, offset_min, &y, &m, &d, &hh, &mi, &ss);
    char off[16];
    date_format_offset(offset_min, off, sizeof(off));
    snprintf(out, cap, "%04d-%02d-%02d %02d:%02d:%02d %s", y, m, d, hh, mi, ss, off);
}

void date_format_duration(int64_t diff_sec, char *out, size_t cap)
{
    if (!out || cap == 0) return;
    int neg = diff_sec < 0;
    uint64_t mag = neg ? (uint64_t)(-(diff_sec + 1)) + 1u : (uint64_t)diff_sec;
    uint64_t days = mag / 86400u;
    uint64_t rem = mag % 86400u;
    snprintf(out, cap, "%c%" PRIu64 "d %02u:%02u:%02u", neg ? '-' : '+', days,
             (unsigned)(rem / 3600u), (unsigned)((rem % 3600u) / 60u), (unsigned)(rem % 60u));
}

/* ------------------------------------------------------------------ */
/* Expression parser                                                   */
/* ------------------------------------------------------------------ */

typedef struct {
    const char *s;
    size_t len, pos;
    int64_t now;
    char *err;
    size_t errcap;
    int failed;
} DP;

static void derr(DP *p, const char *fmt, ...)
{
    if (p->failed) return;
    p->failed = 1;
    if (!p->err || p->errcap == 0) return;
    char msg[240];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof(msg), fmt, ap);
    va_end(ap);
    snprintf(p->err, p->errcap, "%s", msg);
}

static void dskip(DP *p)
{
    while (p->pos < p->len && isspace((unsigned char)p->s[p->pos])) p->pos++;
}

static int kw_check(const DP *p, const char *kw)
{
    size_t n = strlen(kw);
    if (p->pos + n > p->len) return 0;
    if (strncasecmp(p->s + p->pos, kw, n) != 0) return 0;
    if (p->pos + n < p->len) {
        unsigned char c = (unsigned char)p->s[p->pos + n];
        if (isalnum(c) || c == '_') return 0;
    }
    return 1;
}

static int kw_consume(DP *p, const char *kw)
{
    if (!kw_check(p, kw)) return 0;
    p->pos += strlen(kw);
    return 1;
}

static int digits_at(const DP *p, size_t pos, int count, int *val)
{
    if (pos + (size_t)count > p->len) return 0;
    int v = 0;
    for (int i = 0; i < count; i++) {
        unsigned char c = (unsigned char)p->s[pos + (size_t)i];
        if (!isdigit(c)) return 0;
        v = v * 10 + (c - '0');
    }
    if (val) *val = v;
    return 1;
}

static int looks_date(const DP *p)
{
    if (p->pos + 10 > p->len) return 0;
    const char *s = p->s + p->pos;
    for (int i = 0; i < 10; i++) {
        if (i == 4 || i == 7) {
            if (s[i] != '-') return 0;
        } else if (!isdigit((unsigned char)s[i])) return 0;
    }
    return 1;
}

static int time_looks_at(const DP *p, size_t pos)
{
    if (pos + 5 > p->len) return 0;
    return isdigit((unsigned char)p->s[pos]) && isdigit((unsigned char)p->s[pos + 1]) &&
           p->s[pos + 2] == ':' && isdigit((unsigned char)p->s[pos + 3]) &&
           isdigit((unsigned char)p->s[pos + 4]);
}

/* Parse HH:MM[:SS] at current position; does not skip whitespace. */
static int parse_time_here(DP *p, CivilTime *t)
{
    int h, mi, ss = 0;
    if (!time_looks_at(p, p->pos)) { derr(p, "expected time HH:MM[:SS]"); return -1; }
    digits_at(p, p->pos, 2, &h);
    digits_at(p, p->pos + 3, 2, &mi);
    p->pos += 5;
    if (p->pos < p->len && p->s[p->pos] == ':') {
        if (!digits_at(p, p->pos + 1, 2, &ss)) {
            derr(p, "expected two digits for seconds");
            return -1;
        }
        p->pos += 3;
    }
    if (h > 23 || mi > 59 || ss > 59) {
        derr(p, "time out of range (00:00:00..23:59:59)");
        return -1;
    }
    t->h = h; t->mi = mi; t->s = ss;
    return 0;
}

/* Parse [+-]HH:MM at current position, or return -1 without moving on failure. */
static int parse_offset_here(DP *p, int *out_min)
{
    size_t save = p->pos;
    if (p->pos >= p->len || (p->s[p->pos] != '+' && p->s[p->pos] != '-')) return -1;
    int sign = p->s[p->pos] == '-' ? -1 : 1;
    int h = 0, m = 0;
    if (!digits_at(p, p->pos + 1, 2, &h) || p->pos + 3 >= p->len ||
        p->s[p->pos + 3] != ':' || !digits_at(p, p->pos + 4, 2, &m)) {
        p->pos = save;
        return -1;
    }
    if (h > 23 || m > 59) {
        derr(p, "invalid UTC offset (expected -23:59..+23:59)");
        return -1;
    }
    p->pos += 6;
    *out_min = sign * (h * 60 + m);
    return 0;
}

static int parse_zone(DP *p, int *offset)
{
    *offset = 0;
    if (p->pos < p->len) {
        char c = p->s[p->pos];
        if (c == 'Z' || c == 'z') {
            p->pos++;
            return 0;
        }
        if (kw_check(p, "UTC")) {
            kw_consume(p, "UTC");
            return 0;
        }
        if (c == '+' || c == '-') {
            int off = 0;
            if (parse_offset_here(p, &off) == 0) {
                *offset = off;
                return 0;
            }
            if (p->failed) return -1;
        }
    }
    size_t save = p->pos;
    dskip(p);
    if (kw_check(p, "UTC")) {
        kw_consume(p, "UTC");
        return 0;
    }
    if (p->pos < p->len && (p->s[p->pos] == 'Z' || p->s[p->pos] == 'z')) {
        if (p->pos + 1 >= p->len || !isalnum((unsigned char)p->s[p->pos + 1])) {
            p->pos++;
            return 0;
        }
    }
    p->pos = save;
    return 0;
}

static int parse_atom(DP *p, int64_t *sec, int *offset)
{
    dskip(p);
    if (p->pos >= p->len) { derr(p, "expected a date, now or today"); return -1; }
    if (kw_check(p, "now")) {
        kw_consume(p, "now");
        *sec = p->now;
        *offset = 0;
        return 0;
    }
    if (kw_check(p, "today")) {
        kw_consume(p, "today");
        int y, m, d;
        date_civil_from_instant(p->now, 0, &y, &m, &d, NULL, NULL, NULL);
        *sec = date_days_from_civil(y, m, d) * 86400;
        *offset = 0;
        return 0;
    }
    if (!looks_date(p)) {
        derr(p, "expected YYYY-MM-DD, now or today");
        return -1;
    }
    int y = 0, m = 0, d = 0;
    digits_at(p, p->pos, 4, &y);
    digits_at(p, p->pos + 5, 2, &m);
    digits_at(p, p->pos + 8, 2, &d);
    p->pos += 10;
    if (!date_valid(y, m, d)) { derr(p, "invalid date (expected YYYY-MM-DD, year 1..9999)"); return -1; }
    CivilTime t = { 0, 0, 0 };
    if (p->pos < p->len && (p->s[p->pos] == 'T' || p->s[p->pos] == 't')) {
        p->pos++;
        if (parse_time_here(p, &t) != 0) return -1;
    } else {
        size_t save = p->pos;
        dskip(p);
        if (time_looks_at(p, p->pos)) {
            if (parse_time_here(p, &t) != 0) return -1;
        } else {
            p->pos = save;
        }
    }
    int off = 0;
    if (parse_zone(p, &off) != 0) return -1;
    if (date_instant_from_civil(y, m, d, t.h, t.mi, t.s, off, sec) != 0) {
        derr(p, "invalid date/time");
        return -1;
    }
    *offset = off;
    return 0;
}

static int looks_like_atom(DP *p)
{
    dskip(p);
    if (kw_check(p, "now") || kw_check(p, "today")) return 1;
    return looks_date(p);
}

static int add_months(DP *p, int64_t *sec, int offset, int64_t months)
{
    if (months > 120000 || months < -120000) {
        derr(p, "calendar offset too large");
        return -1;
    }
    int y, m, d, hh, mi, ss;
    date_civil_from_instant(*sec, offset, &y, &m, &d, &hh, &mi, &ss);
    int64_t total = (int64_t)y * 12 + (m - 1) + months;
    int64_t ny = fdiv64(total, 12);
    int nm = (int)(total - ny * 12) + 1;
    if (ny < 1 || ny > 9999) { derr(p, "result is outside years 1..9999"); return -1; }
    int nd = d;
    int dim = date_dim((int)ny, nm);
    if (nd > dim) nd = dim;
    int64_t newsec = date_days_from_civil((int)ny, nm, nd) * 86400 + hh * 3600 + mi * 60 + ss -
                     (int64_t)offset * 60;
    *sec = newsec;
    return 0;
}

enum { U_SEC = 0, U_MIN, U_HOUR, U_DAY, U_WEEK, U_MONTH, U_YEAR };

static int parse_unit(const char *s, size_t n)
{
    char buf[24];
    if (n >= sizeof(buf)) return -1;
    for (size_t i = 0; i < n; i++) buf[i] = (char)tolower((unsigned char)s[i]);
    buf[n] = '\0';
    if (!strcmp(buf, "s") || !strcmp(buf, "sec") || !strcmp(buf, "secs") ||
        !strcmp(buf, "second") || !strcmp(buf, "seconds")) return U_SEC;
    if (!strcmp(buf, "min") || !strcmp(buf, "mins") || !strcmp(buf, "minute") ||
        !strcmp(buf, "minutes")) return U_MIN;
    if (!strcmp(buf, "h") || !strcmp(buf, "hr") || !strcmp(buf, "hrs") ||
        !strcmp(buf, "hour") || !strcmp(buf, "hours")) return U_HOUR;
    if (!strcmp(buf, "d") || !strcmp(buf, "day") || !strcmp(buf, "days")) return U_DAY;
    if (!strcmp(buf, "w") || !strcmp(buf, "wk") || !strcmp(buf, "wks") ||
        !strcmp(buf, "week") || !strcmp(buf, "weeks")) return U_WEEK;
    if (!strcmp(buf, "mo") || !strcmp(buf, "mon") || !strcmp(buf, "month") ||
        !strcmp(buf, "months")) return U_MONTH;
    if (!strcmp(buf, "y") || !strcmp(buf, "yr") || !strcmp(buf, "yrs") ||
        !strcmp(buf, "year") || !strcmp(buf, "years")) return U_YEAR;
    return -1;
}

static int apply_unit(DP *p, int64_t *sec, int offset, int64_t amt, int unit)
{
    switch (unit) {
    case U_SEC: break;
    case U_MIN: amt *= 60; break;
    case U_HOUR: amt *= 3600; break;
    case U_DAY: amt *= 86400; break;
    case U_WEEK: amt *= 604800; break;
    case U_MONTH: return add_months(p, sec, offset, amt);
    case U_YEAR:
        if (amt > 10000 || amt < -10000) { derr(p, "calendar offset too large"); return -1; }
        return add_months(p, sec, offset, amt * 12);
    default: break;
    }
    if (amt > INT64_MAX / 2 || amt < -(INT64_MAX / 2)) {
        derr(p, "duration too large");
        return -1;
    }
    if ((amt > 0 && *sec > INT64_MAX - amt) || (amt < 0 && *sec < INT64_MIN - amt)) {
        derr(p, "result out of range");
        return -1;
    }
    *sec += amt;
    int y, m, d;
    date_civil_from_instant(*sec, offset, &y, &m, &d, NULL, NULL, NULL);
    if (y < 1 || y > 9999) { derr(p, "result is outside years 1..9999"); return -1; }
    return 0;
}

static int parse_durations(DP *p, int sign, int64_t *sec, int offset)
{
    int terms = 0;
    for (;;) {
        dskip(p);
        if (p->pos >= p->len || !isdigit((unsigned char)p->s[p->pos])) break;
        int64_t amt = 0;
        while (p->pos < p->len && isdigit((unsigned char)p->s[p->pos])) {
            int d = p->s[p->pos] - '0';
            if (amt > (INT64_MAX - d) / 10) { derr(p, "number too large"); return -1; }
            amt = amt * 10 + d;
            p->pos++;
        }
        dskip(p);
        size_t us = p->pos;
        while (p->pos < p->len && isalpha((unsigned char)p->s[p->pos])) p->pos++;
        if (p->pos == us) { derr(p, "expected a unit (s, min, h, d, w, mo, y) after number"); return -1; }
        int unit = parse_unit(p->s + us, p->pos - us);
        if (unit < 0) { derr(p, "unknown unit '%.*s'", (int)(p->pos - us), p->s + us); return -1; }
        int64_t signed_amt = sign < 0 ? -amt : amt;
        if (apply_unit(p, sec, offset, signed_amt, unit) != 0) return -1;
        dskip(p);
        terms++;
    }
    if (terms == 0) { derr(p, "expected a number and unit after '+' or '-'"); return -1; }
    return 0;
}

int date_eval(const char *expr, int64_t now_utc, DateResult *out, char *err, size_t errcap)
{
    if (out) memset(out, 0, sizeof(*out));
    if (!expr) { if (err && errcap) snprintf(err, errcap, "no expression"); return -1; }
    DP p;
    memset(&p, 0, sizeof(p));
    p.s = expr;
    p.len = strlen(expr);
    p.now = now_utc;
    p.err = err;
    p.errcap = errcap;
    if (err && errcap) err[0] = '\0';
    dskip(&p);
    if (p.pos >= p.len) { derr(&p, "empty expression"); return -1; }
    int64_t sec = 0;
    int offset = 0;
    if (parse_atom(&p, &sec, &offset) != 0) return -1;
    for (;;) {
        dskip(&p);
        if (p.pos >= p.len) break;
        if (kw_check(&p, "to")) {
            kw_consume(&p, "to");
            int64_t sec2 = 0;
            int off2 = 0;
            if (parse_atom(&p, &sec2, &off2) != 0) return -1;
            dskip(&p);
            if (p.pos < p.len) { derr(&p, "unexpected text after 'to' difference"); return -1; }
            if (out) {
                out->kind = DATE_RES_DIFF;
                out->diff_sec = sec2 - sec;
            }
            return 0;
        }
        char c = p.s[p.pos];
        if (c == '+' || c == '-') {
            p.pos++;
            int sign = c == '+' ? 1 : -1;
            if (c == '-' && looks_like_atom(&p)) {
                int64_t sec2 = 0;
                int off2 = 0;
                if (parse_atom(&p, &sec2, &off2) != 0) return -1;
                dskip(&p);
                if (p.pos < p.len) { derr(&p, "unexpected text after difference"); return -1; }
                if (out) {
                    out->kind = DATE_RES_DIFF;
                    out->diff_sec = sec - sec2;
                }
                return 0;
            }
            if (parse_durations(&p, sign, &sec, offset) != 0) return -1;
            continue;
        }
        derr(&p, "unexpected text near '%.12s'", p.s + p.pos);
        return -1;
    }
    if (out) {
        out->kind = DATE_RES_INSTANT;
        out->sec = sec;
        out->offset_min = offset;
        out->diff_sec = 0;
    }
    return 0;
}
