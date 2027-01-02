/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* calc.h - bcpretty engine: from-scratch expression evaluator (calculator)
 * and curated single-unit conversion/arithmetic (unitspretty slot). */
#ifndef CALC_H
#define CALC_H

#include <stddef.h>

#define CALC_MAX_VARS 64
#define CALC_NAME_MAX 32

typedef struct {
    char name[CALC_NAME_MAX];
    double value;
} CalcVar;

typedef struct {
    double value;
    int assigned;
    char assign_name[CALC_NAME_MAX];
} CalcResult;

void calc_format_number(double v, char *out, size_t cap);
void calc_format_number_precision(double v, int significant, char *out, size_t cap);
int calc_eval(const char *expr, CalcVar *vars, int nvars, double ans, CalcResult *out,
              char *err, size_t errcap);
/* Format an exact-range integer with an optional radix prefix (2:0b, 8:0o,
 * 16:0x; bases 2..36 supported, lowercase digits). Returns 0 or -1. */
int calc_format_radix(double v, int base, char *out, size_t cap);
/* Reverse-polish calculator: whitespace-separated operands/operators using
 * the same literals/operators as calc_eval (e.g. "3 4 + 0x10 <<"). */
int calc_eval_rpn(const char *expr, CalcResult *out, char *err, size_t errcap);
int calc_is_reserved(const char *name);
int calc_find_var(const CalcVar *vars, int nvars, const char *name);

/* Unit dimensions (single dimensions; no compound arithmetic). */
enum {
    UDIM_LEN = 1,
    UDIM_MASS = 2,
    UDIM_TIME = 4,
    UDIM_TEMP = 8,
    UDIM_INFO = 16,
    UDIM_AREA = 32,
    UDIM_VOL = 64,
    UDIM_SPEED = 128,
    UDIM_ANGLE = 256,
    UDIM_PRESS = 512,
    UDIM_ENERGY = 1024,
    UDIM_POWER = 2048,
    UDIM_FORCE = 4096,
    UDIM_FREQ = 8192
};

typedef struct {
    int has_unit;
    int dim;
    char unit[24];
    double value;   /* numeric value in `unit` (or the scalar value) */
    double base;    /* canonical base value (SI base unit, Kelvin for temps; scalar unchanged) */
} UResult;

int units_eval(const char *expr, UResult *out, char *err, size_t errcap);
void units_format_result(const UResult *r, char *out, size_t cap);
const char *units_dim_name(int dim);
const char *units_dim_base(int dim);

#endif /* CALC_H */
