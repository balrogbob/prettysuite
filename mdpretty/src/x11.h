/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* x11.h - minimal raw X11 protocol client for mdpretty.
 * Talks directly to the X server over the DISPLAY socket (no libX11).
 * Designed for local WSLg/Xwayland (32-bit TrueColor), with a fallback for
 * other TrueColor visuals.
 */
#ifndef MDPRETTY_X11_H
#define MDPRETTY_X11_H

#include <stdint.h>

typedef struct {
    int type;             /* X11 event code: 2 KeyPress, 3 KeyRelease, 4 ButtonPress,
                             5 ButtonRelease, 6 MotionNotify, 8 LeaveNotify,
                             22 ConfigureNotify, 33 ClientMessage. */
    unsigned int detail;  /* keycode for keys, button number for button events */
    unsigned int state;   /* modifier mask: 1 Shift, 4 Control, 8 Mod1/Alt */
    int x, y;             /* pointer position relative to the window */
    unsigned int keysym;  /* X11 keysym for key events according to Shift state, else 0 */
    int width, height;    /* new client area size (ConfigureNotify) or current size */
} X11Event;

/* Connect, create a resizable window and map it. Returns 0 on success, -1 on failure. */
int x11_open(int width, int height, int min_width, int min_height, const char *title);
void x11_close(void);

int x11_width(void);
int x11_height(void);

/* Wait up to timeout_ms for one application event. Returns 1 when an event was
 * stored, 0 on timeout, -1 on connection loss. Internal protocol replies and
 * harmless events are consumed internally. WM_DELETE_WINDOW arrives as
 * type 33 with detail 1. Expose events set a flag retrievable via x11_take_expose. */
int x11_poll(X11Event *ev, int timeout_ms);

/* Returns 1 once if an Expose needs a repaint, clearing the flag. */
int x11_take_expose(void);

/* Upload an RGBA8 top-down framebuffer (w == x11_width(), h == x11_height()).
 * Converts to the server's image format and sends PutImage in chunks. */
void x11_present(const uint32_t *rgba, int w, int h);

/* Set the window title (UTF-8). */
void x11_set_title(const char *title);

/* Set the cursor shape over the window: 0 = arrow, 1 = hand pointer. */
void x11_set_cursor(int shape);

#endif /* MDPRETTY_X11_H */
