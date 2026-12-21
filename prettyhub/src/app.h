/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - prettyhub state, layout, filtering, launching and CLI. */
#ifndef HUB_APP_H
#define HUB_APP_H

#include "hub.h"
#include "pui.h"

#define HUB_FILTER_MAX 128
#define HUB_PATH_MAX 1024
#define HUB_RECENT_MAX 8
#define HUB_MAX_APPS 32

typedef struct {
    PuiRect card;
    PuiRect input_rect, r_clear;
    PuiRect main_panel, insp_panel;
    PuiRect list_header, list_body;
    PuiRect vscroll_track, vscroll_thumb;
    float row_h;
    int vis_rows;
} HubLayout;

typedef struct {
    char suite_root[HUB_PATH_MAX];
    char binaries[HUB_MAX_APPS][HUB_PATH_MAX];
    int ready[HUB_MAX_APPS];
    char filter[HUB_FILTER_MAX];
    size_t filter_cursor;
    int filter_focus;
    int *filt;
    int nfilt;
    int sel;
    int scroll;
    char file[HUB_PATH_MAX];
    char recents[HUB_RECENT_MAX][HUB_PATH_MAX];
    int nrecents;
    int dark;
    HubLayout L;
} HubState;

enum { HUB_BTN_OPEN_FILE = 1, HUB_BTN_LAUNCH = 2, HUB_BTN_COPY = 3 };

void hub_layout(HubState *s, PuiApp *ui);
void hub_draw(HubState *s, PuiApp *ui);
void hub_update_labels(HubState *s, PuiApp *ui);
void hub_update_status_right(HubState *s, PuiApp *ui);
void hub_status(PuiApp *ui, double seconds, const char *fmt, ...);

#endif /* HUB_APP_H */
