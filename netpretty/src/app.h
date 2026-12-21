/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* app.h - netpretty state, layout, Connections/HTTP views and CLI. */
#ifndef NET_APP_H
#define NET_APP_H

#include "net.h"
#include "pui.h"

#define NETP_FILTER_MAX 128
#define NETP_URL_MAX 1024
#define NETP_HTTP_MAX_LINES 20000

enum { NET_VIEW_CONN = 0, NET_VIEW_HTTP = 1 };

typedef struct {
    PuiRect card;
    PuiRect r_conn, r_http;
    PuiRect input_rect, r_clear, r_action;
    PuiRect main_panel, insp_panel;
    PuiRect conn_header, conn_body;
    PuiRect http_summary, http_body;
    PuiRect vscroll_track, vscroll_thumb;
    float col_proto_x, col_proto_w;
    float col_local_x, col_local_w;
    float col_remote_x, col_remote_w;
    float col_state_x, col_state_w;
    float col_proc_x, col_proc_w;
    float row_h;
    int vis_rows;
} NetLayout;

typedef struct {
    int view;
    char proc_root[1024];
    NetSocketList socks;
    int *filt;
    int nfilt;
    int conn_sel;
    int conn_scroll;
    int has_scan_err;
    char scan_err[240];
    char filter[NETP_FILTER_MAX];
    size_t filter_cursor;
    int filter_focus;
    char http_input[NETP_URL_MAX];
    size_t http_cursor;
    int http_focus;
    NetHttpResponse resp;
    int have_resp;
    int http_err;
    char http_error[300];
    int http_scroll;
    int *http_off;
    int *http_len;
    int nhttp_lines;
    int http_header_lines;
    int http_lines_capped;
    int dark;
    NetLayout L;
} NetApp;

enum { NET_BTN_REFRESH = 1, NET_BTN_COPY = 2 };

void np_layout(NetApp *s, PuiApp *ui);
void np_draw(NetApp *s, PuiApp *ui);
void np_update_labels(NetApp *s, PuiApp *ui);
void np_update_status_right(NetApp *s, PuiApp *ui);
void np_status(PuiApp *ui, double seconds, const char *fmt, ...);

#endif /* NET_APP_H */
