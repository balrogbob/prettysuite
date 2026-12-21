/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* paintapp.h - shared state and UI declarations for paintpretty. */
#ifndef PAINT_APP_H
#define PAINT_APP_H

#include "paintdoc.h"
#include "pui.h"

#include <stddef.h>
#include <stdint.h>

#define PP_TOOL_COUNT 12
#define PP_PALETTE_COUNT 12

enum {
    PP_TOOL_PENCIL = 0, PP_TOOL_BRUSH, PP_TOOL_ERASER, PP_TOOL_FILL, PP_TOOL_PICK,
    PP_TOOL_LINE, PP_TOOL_RECT, PP_TOOL_ELLIPSE, PP_TOOL_TEXT, PP_TOOL_SELECT,
    PP_TOOL_MOVE, PP_TOOL_CROP
};

enum {
    PP_DRAG_NONE = 0, PP_DRAG_BRUSH, PP_DRAG_SHAPE, PP_DRAG_SELECT, PP_DRAG_MOVE,
    PP_DRAG_CROP, PP_DRAG_PAN
};

enum { PP_PEND_NONE = 0, PP_PEND_NEW, PP_PEND_OPEN, PP_PEND_QUIT };
enum { PP_BTN_NEW = 1, PP_BTN_OPEN = 2, PP_BTN_SAVE = 3 };

typedef struct App {
    PaintDoc doc;
    PdocHistory hist;
    char path[2048];
    int dirty;

    int tool;
    uint32_t fg, bg;
    int brush_size;
    int shape_fill;
    int flatten;
    int onion;
    int has_selection;
    int sel_x, sel_y, sel_w, sel_h;

    float zoom, pan_x, pan_y;
    int mouse_img_x, mouse_img_y;

    int drag;
    int drag_start_x, drag_start_y, drag_cur_x, drag_cur_y;
    float pan_start_sx, pan_start_sy, pan_orig_x, pan_orig_y;
    uint8_t *drag_backup;
    int backup_w, backup_h;
    uint8_t *move_buf;
    int move_w, move_h, move_orig_x, move_orig_y;
    int crop_x0, crop_y0, crop_x1, crop_y1;
    uint8_t *clip_px;
    int clip_w, clip_h;

    int playing, play_frame;
    double play_last_ms, play_accum_ms;
    int frame_scroll;

    int pending_action;
    int color_target_fg;
    int text_x, text_y;
    int delay_frame;

    /* layout (window coordinates) */
    PuiRect card;
    float toolbar_h, body_top, body_bottom;
    float size_label_x, size_val_x, frames_label_x;
    PuiRect r_fg, r_bg, r_swap, r_pal[PP_PALETTE_COUNT];
    PuiRect r_size_minus, r_size_plus, r_fill, r_flatten, r_undo, r_redo;
    PuiRect r_fit, r_100, r_zoom_out, r_zoom_in, r_fliph, r_flipv, r_rot90, r_resize;
    PuiRect r_tools[PP_TOOL_COUNT];
    float rail_x, rail_y, rail_w, rail_h;
    PuiRect vp;
    float strip_y, strip_h;
    PuiRect r_fr_add, r_fr_dup, r_fr_del, r_fr_delay;
    PuiRect r_fr_left, r_fr_right;
    PuiRect r_fr_prev, r_fr_next, r_fr_play, r_fr_onion;
    float frame_area_x, frame_area_y, frame_cell_w, frame_thumb_h;
    int frame_max_vis;
} App;

extern const char *const pp_tool_names[PP_TOOL_COUNT];
extern const char pp_tool_keys[PP_TOOL_COUNT];
extern const uint32_t pp_palette[PP_PALETTE_COUNT];

void pp_layout(App *s, PuiApp *ui);
void pp_ensure_frame_visible(App *s, PuiApp *ui);
void pp_draw(App *s, PuiApp *ui);
void pp_view_origin(App *s, PuiApp *ui, float *ox, float *oy);
float pp_fit_zoom(App *s, PuiApp *ui, int allow_upscale);
int pp_screen_to_img(App *s, PuiApp *ui, int sx, int sy, int *ix, int *iy);

void pp_mark_modified(App *s, PuiApp *ui);
void pp_update_labels(App *s, PuiApp *ui);
void pp_update_status_right(App *s, PuiApp *ui);
void pp_show_error(PuiApp *ui, const char *title, const char *msg);
void pp_set_status(PuiApp *ui, double seconds, const char *fmt, ...);

#endif /* PAINT_APP_H */
