/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* xlsx.h - OOXML .xlsx workbook import/export for tablepretty's spreadsheet. */
#ifndef TP_XLSX_H
#define TP_XLSX_H

#include <stddef.h>
#include <stdint.h>

#include "sheet.h"

/* Import xl/workbook.xml + worksheets/sharedStrings/styles from an .xlsx ZIP
 * into a fresh ShDoc (sheet names, values, formulas, formats, widths/heights,
 * active sheet). Limits: 12 sheets, 4096 rows x 64 columns, 2 MiB per XML
 * part. On error d is left untouched. */
int tp_xlsx_import(ShDoc *d, const char *path, char *err, size_t errcap);

/* Export the workbook as a minimal OOXML .xlsx package (workbook + worksheet
 * parts, inline strings, formulas with cached values, four cell formats,
 * column widths/row heights). Writes atomically to path. */
int tp_xlsx_export(const ShDoc *d, const char *path, char *err, size_t errcap);

/* Same export into a malloc'd ZIP buffer (for tests/tools); caller frees. */
int tp_xlsx_write_blob(const ShDoc *d, uint8_t **out, size_t *out_len, char *err,
                       size_t errcap);

#endif /* TP_XLSX_H */
