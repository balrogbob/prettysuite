/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - shared state and declarations for dupretty. */
#ifndef DU_APP_H
#define DU_APP_H

#include "du.h"
#include "pui.h"

#include <stddef.h>
#include <stdint.h>

#define DU_TM_MAX 120
#define DU_SUN_MAX 48
#define DU_SUN_OUTER_MAX 384
#define DU_SUN_RING_GAP 4.0f
#define DU_LIST_ROW_H 34.0f
#define DU_OTHER_NODE (-1)
#define DU_HOVER_NONE (-3)

enum { DU_VIEW_TREEMAP = 0, DU_VIEW_SUNBURST = 1, DU_VIEW_LARGEST = 2 };
enum { DU_BTN_FOLDER = 1, DU_BTN_RESCAN = 2 };

typedef struct {
    int node;            /* directory/file node, or DU_OTHER_NODE for grouped remainder */
    int count;           /* 1 for a node, number of items for the grouped remainder */
    uint64_t size;
    float x, y, w, h;
} DuTmBlock;

typedef struct {
    int node;            /* child node or DU_OTHER_NODE for grouped remainder */
    int count;
    int parent_slot;     /* outer arcs: owning inner slot; inner arcs: -1 */
    uint64_t size;
    float a0, a1;        /* angles in [0, 2*pi), 0 at top, clockwise */
} DuArc;

typedef struct {
    PuiRect card;
    PuiRect r_tm, r_sun, r_largest, r_up, r_delete;
    PuiRect path_rect, view_panel, insp_panel, view_inner;
    float list_x, list_y, list_w, list_h;
    int list_rows;
} DuLayout;

typedef struct App {
    DuScan scan;
    int tree_ready;
    char root[DU_PATH_MAX];
    char cur_rel[DU_PATH_MAX];
    char sel_rel[DU_PATH_MAX];
    char note[256];
    int view;
    int cur_node, sel_node;
    int scroll;
    int dark;
    int del_node;
    double last_click_ms;
    int last_click_node;

    DuLayout L;
    DuTmBlock tm[DU_TM_MAX + 1];
    int ntm;
    DuArc sun_inner[DU_SUN_MAX + 1];
    int nsun_inner;
    DuArc sun_outer[DU_SUN_OUTER_MAX];
    int nsun_outer;
    float sun_cx, sun_cy, sun_r0, sun_r1, sun_r2;
} App;

void du_app_layout(App *s, PuiApp *ui);
void du_app_draw(App *s, PuiApp *ui);
void du_update_labels(App *s, PuiApp *ui);
void du_update_status_right(App *s, PuiApp *ui);
void du_show_error(PuiApp *ui, const char *title, const char *msg);
void du_set_status(PuiApp *ui, double seconds, const char *fmt, ...);

int du_treemap_hit(App *s, int x, int y); /* block index or -1 */
int du_sunburst_hit(App *s, int x, int y); /* inner slot index or -1 */

#endif /* DU_APP_H */
