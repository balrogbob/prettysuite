/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* x11.c - minimal raw X11 protocol client for the prettysuite shared
 * prettyui library.
 *
 * Implements the public interface in x11.h by speaking the X11 wire protocol
 * directly over the DISPLAY Unix socket. No libX11, only libc.
 *
 * The code is intentionally single-connection / single-threaded: one static
 * client state, no locking.
 */
#define _POSIX_C_SOURCE 200809L

#include "x11.h"

#include <errno.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#ifndef MSG_NOSIGNAL
#define MSG_NOSIGNAL 0
#endif

/* X11 protocol opcodes (only the ones we use). */
#define OP_CREATE_WINDOW              1
#define OP_CHANGE_WINDOW_ATTRIBUTES   2
#define OP_MAP_WINDOW                 8
#define OP_INTERN_ATOM                16
#define OP_CHANGE_PROPERTY            18
#define OP_DELETE_PROPERTY            19
#define OP_GET_PROPERTY               20
#define OP_SET_SELECTION_OWNER        22
#define OP_GET_SELECTION_OWNER        23
#define OP_CONVERT_SELECTION          24
#define OP_SEND_EVENT                 25
#define OP_OPEN_FONT                  45
#define OP_CREATE_GC                  55
#define OP_PUT_IMAGE                  72
#define OP_CREATE_GLYPH_CURSOR        94
#define OP_GET_KEYBOARD_MAPPING       101

#define EVENT_SELECTION_CLEAR         29
#define EVENT_SELECTION_REQUEST       30
#define EVENT_SELECTION_NOTIFY        31

/* Predefined atoms. */
#define ATOM_ATOM                     4
#define ATOM_INTEGER                  19
#define ATOM_STRING                   31
#define ATOM_WM_NAME                  39
#define ATOM_WM_SIZE_HINTS            41

/* Maximum clipboard bytes served directly through one ChangeProperty request. */
#define CLIPBOARD_TIMEOUT_MS          2500

/* CreateWindow value masks. */
#define CW_BACK_PIXEL                 0x0002u
#define CW_EVENT_MASK                 0x0800u
#define CW_CURSOR                     0x4000u

/* Event masks. */
#define MASK_KEY_PRESS                (1u << 0)
#define MASK_KEY_RELEASE              (1u << 1)
#define MASK_BUTTON_PRESS             (1u << 2)
#define MASK_BUTTON_RELEASE           (1u << 3)
#define MASK_LEAVE_WINDOW             (1u << 5)
#define MASK_POINTER_MOTION           (1u << 6)
#define MASK_EXPOSURE                 (1u << 15)
#define MASK_STRUCTURE_NOTIFY         (1u << 17)
#define MASK_FOCUS_CHANGE             (1u << 21)
#define MASK_PROPERTY_CHANGE          (1u << 22)

#define EVENT_MASK_ALL (MASK_KEY_PRESS | MASK_KEY_RELEASE | MASK_BUTTON_PRESS | \
                        MASK_BUTTON_RELEASE | MASK_LEAVE_WINDOW | MASK_POINTER_MOTION | \
                        MASK_EXPOSURE | MASK_STRUCTURE_NOTIFY | MASK_PROPERTY_CHANGE | \
                        MASK_FOCUS_CHANGE)

#define WINDOW_BACKGROUND 0x00101318u

#define EVENT_QUEUE_CAP 256

/* Cursor font glyph numbers (XC_left_ptr, XC_hand2). */
#define GLYPH_LEFT_PTR 68
#define GLYPH_HAND2    60

enum {
    EVT_IGNORE = 0,
    EVT_APP = 1,
    EVT_DEAD = -1
};

typedef struct {
    int fd;
    int connected;
    int dead;

    /* Server / screen description. */
    uint32_t root;
    uint32_t root_visual;
    uint32_t default_colormap;
    uint32_t white_pixel;
    uint32_t black_pixel;
    unsigned root_depth;
    unsigned root_width;
    unsigned root_height;

    uint32_t rid_base;
    uint32_t rid_mask;
    unsigned max_request_bytes;
    int lsb_first;                  /* 1 if image byte order is LSBFirst */
    unsigned bits_per_pixel;
    unsigned bytes_per_pixel;
    unsigned scanline_pad;          /* bits */

    uint32_t red_mask, green_mask, blue_mask;
    unsigned red_shift, green_shift, blue_shift;
    unsigned red_bits, green_bits, blue_bits;

    unsigned min_keycode, max_keycode;
    int keysyms_per_keycode;
    uint32_t keysym_lower[256];     /* column 0 */
    uint32_t keysym_upper[256];     /* column 1 (shifted) */

    uint32_t atom_wm_protocols;
    uint32_t atom_wm_delete_window;
    uint32_t atom_net_wm_name;
    uint32_t atom_utf8_string;
    uint32_t atom_wm_class;
    uint32_t atom_wm_normal_hints;
    uint32_t atom_clipboard;
    uint32_t atom_targets;
    uint32_t atom_text;
    uint32_t atom_text_plain;
    uint32_t atom_text_plain_utf8;
    uint32_t atom_incr;
    uint32_t atom_timestamp;
    uint32_t atom_sel_prop;

    /* CLIPBOARD selection owned by this client. */
    char *clipboard;
    size_t clipboard_len;
    int clipboard_owned;

    uint32_t window;
    uint32_t gc;
    uint32_t font;
    uint32_t cursor[2];
    int font_opened;
    int cursor_created;
    int current_shape;

    int width;
    int height;
    int expose_flag;

    uint16_t seq;
    unsigned char *stage;
    size_t stage_size;

    unsigned char queue[EVENT_QUEUE_CAP][32];
    unsigned queue_head;
    unsigned queue_tail;
    unsigned queue_count;
} X11State;

static X11State S;
static char g_wm_class[64] = "prettyapp";

void x11_set_wm_class(const char *name)
{
    if (!name || !name[0]) name = "prettyapp";
    size_t n = strlen(name);
    if (n >= sizeof(g_wm_class)) n = sizeof(g_wm_class) - 1u;
    memcpy(g_wm_class, name, n);
    g_wm_class[n] = '\0';
}

/* ------------------------------------------------------------------ */
/* Small byte-order helpers                                            */
/* ------------------------------------------------------------------ */

static uint16_t get16(const unsigned char *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put16(unsigned char *p, uint16_t v)
{
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)((v >> 8) & 0xffu);
}

static void put32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)((v >> 8) & 0xffu);
    p[2] = (unsigned char)((v >> 16) & 0xffu);
    p[3] = (unsigned char)((v >> 24) & 0xffu);
}

static unsigned be16(const unsigned char *p)
{
    return ((unsigned)p[0] << 8) | (unsigned)p[1];
}

/* ------------------------------------------------------------------ */
/* Socket I/O                                                          */
/* ------------------------------------------------------------------ */

static int read_full(int fd, void *buf, size_t len)
{
    unsigned char *p = (unsigned char *)buf;
    size_t got = 0;
    while (got < len) {
        ssize_t n = read(fd, p + got, len - got);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        got += (size_t)n;
    }
    return 0;
}

static int write_full(int fd, const void *buf, size_t len)
{
    const unsigned char *p = (const unsigned char *)buf;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        if (n == 0)
            return -1;
        sent += (size_t)n;
    }
    return 0;
}

static int drain_bytes(int fd, size_t n)
{
    unsigned char tmp[512];
    while (n > 0) {
        size_t chunk = n < sizeof(tmp) ? n : sizeof(tmp);
        if (read_full(fd, tmp, chunk) != 0)
            return -1;
        n -= chunk;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* DISPLAY parsing / connecting                                        */
/* ------------------------------------------------------------------ */

/* Parse [protocol/][host]:display[.screen] and produce the Unix socket path
 * and the display number string used for Xauthority lookups.  Only local
 * displays are supported (TCP transport is intentionally not implemented). */
static int parse_display(const char *disp, char *path, size_t path_size,
                         char *numstr, size_t num_size)
{
    char host[256];
    const char *s = disp;
    const char *colon;
    const char *num_start;
    const char *p;
    long n = 0;
    size_t hlen;
    int local;

    if (!s || !*s)
        s = ":0";

    colon = strrchr(s, ':');
    if (!colon) {
        /* Be lenient and accept a bare display number. */
        for (p = s; *p; p++) {
            if (*p < '0' || *p > '9')
                return -1;
        }
        if (!*s)
            return -1;
        host[0] = '\0';
        num_start = s;
    } else {
        hlen = (size_t)(colon - s);
        if (hlen >= sizeof(host))
            return -1;
        memcpy(host, s, hlen);
        host[hlen] = '\0';
        num_start = colon + 1;
    }

    if (*num_start < '0' || *num_start > '9')
        return -1;
    for (p = num_start; *p >= '0' && *p <= '9'; p++) {
        n = n * 10 + (*p - '0');
        if (n > 1000000)
            return -1;
    }
    if (*p != '\0' && *p != '.')
        return -1;

    /* Strip an optional "protocol/" prefix, e.g. "unix/localhost". */
    {
        char *slash = strchr(host, '/');
        if (slash) {
            const char *hostpart = slash + 1;
            /* protocol/ = host; unix/host = unix + host */
            memmove(host, hostpart, strlen(hostpart) + 1);
        }
    }

    local = (host[0] == '\0') || (strcmp(host, "unix") == 0) ||
            (strcmp(host, "localhost") == 0) ||
            (strcmp(host, "127.0.0.1") == 0) ||
            (strcmp(host, "::1") == 0);
    if (!local)
        return -1;

    if (snprintf(path, path_size, "/tmp/.X11-unix/X%ld", n) >= (int)path_size)
        return -1;
    if (snprintf(numstr, num_size, "%ld", n) >= (int)num_size)
        return -1;
    return 0;
}

static int connect_display(const char *path)
{
    int fd;
    struct sockaddr_un addr;
    size_t plen = strlen(path);

    if (plen + 1 > sizeof(addr.sun_path)) {
        fprintf(stderr, "x11: display socket path too long: %s\n", path);
        return -1;
    }

    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) {
        fprintf(stderr, "x11: socket() failed: %s\n", strerror(errno));
        return -1;
    }

    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, path, plen + 1);

    if (connect(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        fprintf(stderr, "x11: cannot connect to %s: %s\n", path, strerror(errno));
        close(fd);
        return -1;
    }
    return fd;
}

/* ------------------------------------------------------------------ */
/* Xauthority                                                          */
/* ------------------------------------------------------------------ */

static int xa_read_u16(FILE *f, unsigned *out)
{
    unsigned char b[2];
    if (fread(b, 1, 2, f) != 2)
        return 0;
    *out = be16(b);
    return 1;
}

/* Read n bytes; store them only if buf != NULL and they fit. */
static int xa_read_field(FILE *f, unsigned n, unsigned char *buf, size_t buf_size)
{
    unsigned char tmp[256];
    int store = (buf != NULL && (size_t)n <= buf_size);
    unsigned left = n;
    while (left > 0) {
        unsigned chunk = left > sizeof(tmp) ? (unsigned)sizeof(tmp) : left;
        if (fread(tmp, 1, chunk, f) != chunk)
            return 0;
        if (store)
            memcpy(buf + (n - left), tmp, chunk);
        left -= chunk;
    }
    return 1;
}

/* Look up a MIT-MAGIC-COOKIE-1 entry for the given display number.
 * Xauthority is big-endian: family, addr, display, name, data. */
static int load_cookie(const char *numstr, unsigned char *data, size_t *data_len)
{
    const char *path = getenv("XAUTHORITY");
    char pathbuf[4096];
    FILE *f;
    unsigned family, alen, dlen, nlen, datalen;
    unsigned char disp[64];
    unsigned char name[64];

    if (!path || !*path) {
        const char *home = getenv("HOME");
        if (!home || !*home)
            return 0;
        if (snprintf(pathbuf, sizeof(pathbuf), "%s/.Xauthority", home) >=
            (int)sizeof(pathbuf))
            return 0;
        path = pathbuf;
    }

    f = fopen(path, "rb");
    if (!f)
        return 0;

    for (;;) {
        if (!xa_read_u16(f, &family))
            break;
        if (!xa_read_u16(f, &alen))
            break;
        if (!xa_read_field(f, alen, NULL, 0))
            break;
        if (!xa_read_u16(f, &dlen))
            break;
        if (dlen >= sizeof(disp) || !xa_read_field(f, dlen, disp, sizeof(disp)))
            break;
        disp[dlen] = '\0';
        if (!xa_read_u16(f, &nlen))
            break;
        if (nlen >= sizeof(name) || !xa_read_field(f, nlen, name, sizeof(name)))
            break;
        name[nlen] = '\0';
        if (!xa_read_u16(f, &datalen))
            break;

        if ((family == 256 || family == 65535) &&
            strcmp((const char *)disp, numstr) == 0 &&
            nlen == 18 && memcmp(name, "MIT-MAGIC-COOKIE-1", 18) == 0 &&
            datalen > 0 && (size_t)datalen <= *data_len) {
            if (!xa_read_field(f, datalen, data, *data_len))
                break;
            *data_len = datalen;
            fclose(f);
            return 1;
        }
        if (!xa_read_field(f, datalen, NULL, 0))
            break;
    }

    fclose(f);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Connection setup                                                    */
/* ------------------------------------------------------------------ */

#define MAX_REPLY_BYTES (64u * 1024u * 1024u)

static unsigned mask_shift(uint32_t m)
{
    unsigned s = 0;
    if (m == 0)
        return 0;
    while ((m & 1u) == 0) {
        m >>= 1;
        s++;
    }
    return s;
}

static unsigned mask_bits(uint32_t m)
{
    unsigned n = 0;
    while (m != 0) {
        n += (unsigned)(m & 1u);
        m >>= 1;
    }
    return n;
}

/* Parse the successful setup reply (starting at status byte) into S. */
static int parse_setup(const unsigned char *full, size_t len)
{
    uint32_t base, rmask = 0, gmask = 0, bmask = 0;
    unsigned vendor_len, max_units, n_screens, n_formats, byte_order;
    unsigned min_kc, max_kc;
    unsigned f_depth[256], f_bpp[256], f_pad[256];
    unsigned i, d, v, root_depth, ndepths;
    unsigned found_visual = 0, vis_class = 0, bits_rgb = 8;
    unsigned fs = 0, fb = 0, fp = 0;
    unsigned bs, gs, bls, bb, gb, blb;
    size_t off;
    uint32_t root, cmap, white, black, rootvis;
    unsigned sw, sh;

    if (len < 40) {
        fprintf(stderr, "x11: setup reply too short\n");
        return -1;
    }

    base = get32(full + 12);
    max_units = (unsigned)get16(full + 26);
    vendor_len = (unsigned)get16(full + 24);
    n_screens = full[28];
    n_formats = full[29];
    byte_order = full[30];
    min_kc = full[34];
    max_kc = full[35];

    off = 40;
    off += ((size_t)vendor_len + 3u) & ~(size_t)3u;
    if (off + (size_t)n_formats * 8u > len) {
        fprintf(stderr, "x11: malformed setup reply (formats)\n");
        return -1;
    }
    for (i = 0; i < n_formats && i < 256; i++) {
        f_depth[i] = full[off];
        f_bpp[i] = full[off + 1];
        f_pad[i] = full[off + 2];
        off += 8;
    }

    if (n_screens < 1) {
        fprintf(stderr, "x11: X server reports no screens\n");
        return -1;
    }
    if (off + 40 > len) {
        fprintf(stderr, "x11: malformed setup reply (screen)\n");
        return -1;
    }
    root = get32(full + off);
    cmap = get32(full + off + 4);
    white = get32(full + off + 8);
    black = get32(full + off + 12);
    sw = (unsigned)get16(full + off + 20);
    sh = (unsigned)get16(full + off + 22);
    rootvis = get32(full + off + 32);
    root_depth = full[off + 38];
    ndepths = full[off + 39];
    off += 40;

    for (d = 0; d < ndepths; d++) {
        unsigned depth, nvisuals;
        if (off + 8 > len) {
            fprintf(stderr, "x11: malformed setup reply (depths)\n");
            return -1;
        }
        depth = full[off];
        nvisuals = (unsigned)get16(full + off + 2);
        off += 8;
        for (v = 0; v < nvisuals; v++) {
            uint32_t vid;
            if (off + 24 > len) {
                fprintf(stderr, "x11: malformed setup reply (visuals)\n");
                return -1;
            }
            vid = get32(full + off);
            if (depth == root_depth && vid == rootvis) {
                vis_class = full[off + 4];
                bits_rgb = full[off + 5];
                rmask = get32(full + off + 8);
                gmask = get32(full + off + 12);
                bmask = get32(full + off + 16);
                found_visual = 1;
            }
            off += 24;
        }
    }

    if (!found_visual) {
        fprintf(stderr, "x11: cannot find root visual in setup reply\n");
        return -1;
    }
    if (vis_class != 4 && vis_class != 5) {
        fprintf(stderr, "x11: unsupported X visual class %u (TrueColor required)\n",
                vis_class);
        return -1;
    }
    if (rmask == 0 || gmask == 0 || bmask == 0) {
        fprintf(stderr, "x11: unsupported X visual (missing color masks)\n");
        return -1;
    }

    for (i = 0; i < n_formats && i < 256; i++) {
        if (f_depth[i] == root_depth) {
            fs = f_depth[i];
            fb = f_bpp[i];
            fp = f_pad[i];
            break;
        }
    }
    if (fb == 0) {
        fprintf(stderr, "x11: no pixmap format for root depth %u\n", root_depth);
        return -1;
    }
    if (fb < 8 || fb > 32 || (fb % 8) != 0) {
        fprintf(stderr, "x11: unsupported bits-per-pixel %u\n", fb);
        return -1;
    }
    (void)fs;
    if (fp != 8 && fp != 16 && fp != 32)
        fp = 32;

    bs = mask_shift(rmask);
    gs = mask_shift(gmask);
    bls = mask_shift(bmask);
    bb = mask_bits(rmask);
    gb = mask_bits(gmask);
    blb = mask_bits(bmask);
    if (bb == 0 || gb == 0 || blb == 0 ||
        bb > fb || gb > fb || blb > fb ||
        bs + bb > fb || gs + gb > fb || bls + blb > fb) {
        fprintf(stderr, "x11: unsupported TrueColor masks %08x/%08x/%08x for %u bpp\n",
                rmask, gmask, bmask, fb);
        return -1;
    }
    (void)bits_rgb;

    if (max_units == 0) {
        fprintf(stderr, "x11: X server reports zero maximum request length\n");
        return -1;
    }
    if (max_kc < min_kc || max_kc > 255) {
        fprintf(stderr, "x11: invalid keycode range %u..%u\n", min_kc, max_kc);
        return -1;
    }

    S.root = root;
    S.root_visual = rootvis;
    S.default_colormap = cmap;
    S.white_pixel = white;
    S.black_pixel = black;
    S.root_depth = root_depth;
    S.root_width = sw;
    S.root_height = sh;
    S.rid_base = base;
    S.rid_mask = get32(full + 16);
    S.max_request_bytes = max_units * 4u;
    S.lsb_first = (byte_order == 0);
    S.bits_per_pixel = fb;
    S.bytes_per_pixel = fb / 8u;
    S.scanline_pad = fp;
    S.red_mask = rmask;
    S.green_mask = gmask;
    S.blue_mask = bmask;
    S.red_shift = bs;
    S.green_shift = gs;
    S.blue_shift = bls;
    S.red_bits = bb;
    S.green_bits = gb;
    S.blue_bits = blb;
    S.min_keycode = min_kc;
    S.max_keycode = max_kc;

    return 0;
}

/* Read the connection setup response.  Returns:
 *   0  success (S has been populated)
 *   1  server rejected the connection (reason already printed)
 *  -1  I/O or protocol failure
 */
static int do_setup(int fd, const char *auth_name, const unsigned char *auth_data,
                    size_t auth_name_len, size_t auth_data_len)
{
    size_t np = (auth_name_len + 3u) & ~(size_t)3u;
    size_t dp = (auth_data_len + 3u) & ~(size_t)3u;
    size_t total = 12 + np + dp;
    unsigned char *req;
    unsigned char hdr[32];
    unsigned status, reason_len;
    uint32_t extra_len;
    unsigned char *extra = NULL;
    unsigned char *full = NULL;
    size_t full_len;
    int result;

    if (auth_name_len > 65535 || auth_data_len > 65535)
        return -1;

    req = (unsigned char *)calloc(1, total);
    if (!req)
        return -1;
    req[0] = (unsigned char)'l'; /* LSBFirst */
    put16(req + 2, 11);
    put16(req + 4, 0);
    put16(req + 6, (uint16_t)auth_name_len);
    put16(req + 8, (uint16_t)auth_data_len);
    if (auth_name_len)
        memcpy(req + 12, auth_name, auth_name_len);
    if (auth_data_len)
        memcpy(req + 12 + np, auth_data, auth_data_len);

    if (write_full(fd, req, total) != 0) {
        free(req);
        return -1;
    }
    free(req);

    if (read_full(fd, hdr, 8) != 0)
        return -1;
    status = hdr[0];
    reason_len = hdr[1];
    extra_len = (uint32_t)get16(hdr + 6) * 4u;
    if (extra_len > MAX_REPLY_BYTES)
        return -1;

    if (extra_len > 0) {
        extra = (unsigned char *)malloc(extra_len);
        if (!extra) {
            drain_bytes(fd, extra_len);
            return -1;
        }
        if (read_full(fd, extra, extra_len) != 0) {
            free(extra);
            return -1;
        }
    }

    if (status != 1) {
        size_t rl = reason_len;
        if (extra) {
            if (rl > extra_len)
                rl = extra_len;
        } else {
            rl = 0;
        }
        if (status == 0) {
            fprintf(stderr, "x11: X server rejected connection: %.*s\n",
                    (int)rl, extra ? (const char *)extra : "");
        } else if (status == 2) {
            fprintf(stderr, "x11: X server requires authentication: %.*s\n",
                    (int)rl, extra ? (const char *)extra : "");
        } else {
            fprintf(stderr, "x11: unexpected connection setup status %u\n", status);
        }
        free(extra);
        return 1;
    }

    full_len = 8 + (size_t)extra_len;
    full = (unsigned char *)malloc(full_len);
    if (!full) {
        free(extra);
        return -1;
    }
    memcpy(full, hdr, 8);
    if (extra_len)
        memcpy(full + 8, extra, extra_len);
    free(extra);
    extra = NULL;

    result = parse_setup(full, full_len);
    free(full);
    return result;
}

/* ------------------------------------------------------------------ */
/* Request sending / reply waiting                                     */
/* ------------------------------------------------------------------ */

static int send_req(const void *buf, size_t len, uint16_t *seq_out)
{
    if (!S.connected || S.dead)
        return -1;
    S.seq = (uint16_t)(S.seq + 1);
    if (seq_out)
        *seq_out = S.seq;
    if (write_full(S.fd, buf, len) != 0) {
        S.dead = 1;
        return -1;
    }
    return 0;
}

static void queue_push(const unsigned char pkt[32])
{
    if (S.queue_count >= EVENT_QUEUE_CAP)
        return;
    memcpy(S.queue[S.queue_tail], pkt, 32);
    S.queue_tail = (S.queue_tail + 1u) % EVENT_QUEUE_CAP;
    S.queue_count++;
}

static int queue_pop(unsigned char pkt[32])
{
    if (S.queue_count == 0)
        return 0;
    memcpy(pkt, S.queue[S.queue_head], 32);
    S.queue_head = (S.queue_head + 1u) % EVENT_QUEUE_CAP;
    S.queue_count--;
    return 1;
}

/* Wait for the reply with the given sequence number.  Events encountered in
 * the meantime are queued for later delivery, error packets are discarded.
 * Returns 0 on success (and stores a malloc'd copy of the complete reply in
 * *out_buf when out_buf is non-NULL), 1 on a matching protocol error, and -1
 * on I/O failure. */
static int await_reply(uint16_t want_seq, unsigned char **out_buf, size_t *out_len)
{
    for (;;) {
        unsigned char hdr[32];
        unsigned char type;
        uint16_t seq;
        uint32_t extra;

        if (read_full(S.fd, hdr, 32) != 0) {
            S.dead = 1;
            return -1;
        }
        type = hdr[0];
        seq = get16(hdr + 2);

        if (type == 0) {
            if (seq == want_seq)
                return 1;
            continue;
        }
        if (type == 1) {
            extra = get32(hdr + 4) * 4u;
            if (seq != want_seq) {
                if (extra && drain_bytes(S.fd, extra) != 0) {
                    S.dead = 1;
                    return -1;
                }
                continue;
            }
            if (out_buf) {
                unsigned char *buf;
                if (extra > MAX_REPLY_BYTES) {
                    drain_bytes(S.fd, extra);
                    S.dead = 1;
                    return -1;
                }
                buf = (unsigned char *)malloc((size_t)extra + 32u);
                if (!buf) {
                    if (extra && drain_bytes(S.fd, extra) != 0)
                        S.dead = 1;
                    return -1;
                }
                memcpy(buf, hdr, 32);
                if (extra && read_full(S.fd, buf + 32, extra) != 0) {
                    free(buf);
                    S.dead = 1;
                    return -1;
                }
                *out_buf = buf;
                if (out_len)
                    *out_len = (size_t)extra + 32u;
                return 0;
            }
            if (extra && drain_bytes(S.fd, extra) != 0) {
                S.dead = 1;
                return -1;
            }
            return 0;
        }

        /* Any other event type: save it for x11_poll(). */
        queue_push(hdr);
    }
}

static int intern_atom(const char *name, uint32_t *out)
{
    unsigned char req[128];
    size_t n = strlen(name);
    size_t pad = (4u - (n & 3u)) & 3u;
    size_t units;
    uint16_t seq;
    unsigned char *reply = NULL;
    size_t reply_len = 0;
    int r;

    if (n + 8 > sizeof(req))
        return -1;
    units = 2u + (n + 3u) / 4u;
    memset(req, 0, sizeof(req));
    req[0] = OP_INTERN_ATOM;
    req[1] = 0; /* only-if-exists = False, so a reply is guaranteed */
    put16(req + 2, (uint16_t)units);
    put16(req + 4, (uint16_t)n);
    memcpy(req + 8, name, n);
    memset(req + 8 + n, 0, pad);

    if (send_req(req, 8u + n + pad, &seq) != 0)
        return -1;
    r = await_reply(seq, &reply, &reply_len);
    if (r != 0) {
        free(reply);
        return -1;
    }
    if (reply_len < 12) {
        free(reply);
        return -1;
    }
    *out = get32(reply + 8);
    free(reply);
    return 0;
}

/* ------------------------------------------------------------------ */
/* Keyboard mapping                                                    */
/* ------------------------------------------------------------------ */

static int refresh_keymap(void)
{
    unsigned char req[8];
    uint16_t seq;
    unsigned count;
    unsigned char *reply = NULL;
    size_t reply_len = 0;
    unsigned n, k;
    int r;

    if (!S.connected || S.dead)
        return -1;
    if (S.max_keycode < S.min_keycode)
        return 1;
    count = S.max_keycode - S.min_keycode + 1u;

    memset(req, 0, sizeof(req));
    req[0] = OP_GET_KEYBOARD_MAPPING;
    put16(req + 2, 2);
    req[4] = (unsigned char)S.min_keycode;
    req[5] = (unsigned char)count;

    if (send_req(req, sizeof(req), &seq) != 0)
        return -1;
    r = await_reply(seq, &reply, &reply_len);
    if (r != 0) {
        free(reply);
        return r;
    }
    if (reply_len < 32) {
        free(reply);
        return 1;
    }

    n = reply[1];
    S.keysyms_per_keycode = (int)n;
    memset(S.keysym_lower, 0, sizeof(S.keysym_lower));
    memset(S.keysym_upper, 0, sizeof(S.keysym_upper));

    if (n > 0) {
        for (k = 0; k < count; k++) {
            unsigned kc = S.min_keycode + k;
            size_t base_off = 32u + (size_t)k * n * 4u;
            size_t off;
            if (kc > 255)
                break;
            off = base_off;
            if (off + 4u <= reply_len)
                S.keysym_lower[kc] = get32(reply + off);
            if (n > 1) {
                off = base_off + 4u;
                if (off + 4u <= reply_len)
                    S.keysym_upper[kc] = get32(reply + off);
            }
        }
    }
    free(reply);
    return 0;
}

static uint32_t lookup_keysym(unsigned keycode, int shift)
{
    if (keycode > 255)
        return 0;
    if (shift && S.keysym_upper[keycode] != 0)
        return S.keysym_upper[keycode];
    return S.keysym_lower[keycode];
}

/* ------------------------------------------------------------------ */
/* CLIPBOARD selection                                                  */
/* ------------------------------------------------------------------ */

static void handle_selection_request(const unsigned char *pkt);
static long long now_ms(void);

/* ------------------------------------------------------------------ */
/* Window / property helpers                                           */
/* ------------------------------------------------------------------ */

static int change_property8_to(uint32_t window, uint32_t property, uint32_t type,
                               const char *data, size_t len)
{
    unsigned char hdr[24];
    size_t padded = (len + 3u) & ~(size_t)3u;
    size_t bytes = 24u + padded;
    size_t units = 6u + padded / 4u;
    static const unsigned char zeros[4] = { 0, 0, 0, 0 };

    if (units > 65535u || bytes > S.max_request_bytes)
        return -1;
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = OP_CHANGE_PROPERTY;
    hdr[1] = 0; /* Replace */
    put16(hdr + 2, (uint16_t)units);
    put32(hdr + 4, window);
    put32(hdr + 8, property);
    put32(hdr + 12, type);
    hdr[16] = 8;
    put32(hdr + 20, (uint32_t)len);

    if (send_req(hdr, sizeof(hdr), NULL) != 0)
        return -1;
    if (len && write_full(S.fd, data, len) != 0) {
        S.dead = 1;
        return -1;
    }
    if (padded != len && write_full(S.fd, zeros, padded - len) != 0) {
        S.dead = 1;
        return -1;
    }
    return 0;
}

static int change_property32_to(uint32_t window, uint32_t property, uint32_t type,
                                const uint32_t *values, size_t count)
{
    unsigned char hdr[24];
    size_t units = 6u + count;
    size_t i;

    if (units > 65535u || units * 4u > S.max_request_bytes)
        return -1;
    memset(hdr, 0, sizeof(hdr));
    hdr[0] = OP_CHANGE_PROPERTY;
    hdr[1] = 0; /* Replace */
    put16(hdr + 2, (uint16_t)units);
    put32(hdr + 4, window);
    put32(hdr + 8, property);
    put32(hdr + 12, type);
    hdr[16] = 32;
    put32(hdr + 20, (uint32_t)count);

    if (send_req(hdr, sizeof(hdr), NULL) != 0)
        return -1;
    for (i = 0; i < count; i++) {
        unsigned char b[4];
        put32(b, values[i]);
        if (write_full(S.fd, b, 4) != 0) {
            S.dead = 1;
            return -1;
        }
    }
    return 0;
}

static int send_change_property8(uint32_t property, uint32_t type,
                                 const char *data, size_t len)
{
    return change_property8_to(S.window, property, type, data, len);
}

static int send_change_property32(uint32_t property, uint32_t type,
                                  const uint32_t *values, size_t count)
{
    return change_property32_to(S.window, property, type, values, count);
}

static int send_event_to(uint32_t destination, uint32_t mask, const unsigned char event[32])
{
    unsigned char req[44];
    memset(req, 0, sizeof(req));
    req[0] = OP_SEND_EVENT;
    put16(req + 2, 11);
    put32(req + 4, destination);
    put32(req + 8, mask);
    memcpy(req + 12, event, 32);
    return send_req(req, sizeof(req), NULL);
}

static void selection_notify(uint32_t requestor, uint32_t selection, uint32_t target,
                             uint32_t property, uint32_t time)
{
    unsigned char ev[32];
    memset(ev, 0, sizeof(ev));
    ev[0] = EVENT_SELECTION_NOTIFY;
    put32(ev + 4, time);
    put32(ev + 8, requestor);
    put32(ev + 12, selection);
    put32(ev + 16, target);
    put32(ev + 20, property);
    send_event_to(requestor, 0, ev);
}

/* Convert UTF-8 to ISO-8859-1 (unrepresentable characters become '?'). */
static char *utf8_to_latin1(const char *utf8, size_t len, size_t *out_len)
{
    char *out = (char *)malloc(len + 1);
    size_t i = 0, o = 0;
    if (!out)
        return NULL;
    while (i < len) {
        unsigned char c = (unsigned char)utf8[i];
        uint32_t cp;
        size_t n = 1;
        if (c < 0x80) { cp = c; }
        else if ((c & 0xE0) == 0xC0 && i + 1 < len) { cp = ((uint32_t)(c & 0x1F) << 6) | ((unsigned char)utf8[i + 1] & 0x3F); n = 2; }
        else if ((c & 0xF0) == 0xE0 && i + 2 < len) { cp = ((uint32_t)(c & 0x0F) << 12) | (((unsigned char)utf8[i + 1] & 0x3F) << 6) | ((unsigned char)utf8[i + 2] & 0x3F); n = 3; }
        else if ((c & 0xF8) == 0xF0 && i + 3 < len) { cp = 0x100; n = 4; }
        else { cp = 0x100; }
        out[o++] = cp <= 0xFF ? (char)cp : '?';
        i += n;
    }
    out[o] = '\0';
    if (out_len)
        *out_len = o;
    return out;
}

/* Serve one SelectionRequest addressed to our CLIPBOARD ownership. */
static void handle_selection_request(const unsigned char *pkt)
{
    uint32_t time = get32(pkt + 4);
    uint32_t requestor = get32(pkt + 12);
    uint32_t selection = get32(pkt + 16);
    uint32_t target = get32(pkt + 20);
    uint32_t property = get32(pkt + 24);
    uint32_t reply_property = 0;

    if (requestor == 0 || selection != S.atom_clipboard) {
        if (requestor != 0)
            selection_notify(requestor, selection, target, 0, time);
        return;
    }
    if (property == 0)
        property = target;

    if ((target == S.atom_utf8_string || target == S.atom_text_plain_utf8) &&
        S.clipboard != NULL) {
        if (change_property8_to(requestor, property, target, S.clipboard, S.clipboard_len) == 0)
            reply_property = property;
    } else if ((target == ATOM_STRING || target == S.atom_text || target == S.atom_text_plain) &&
               S.clipboard != NULL) {
        size_t llen = 0;
        char *latin = utf8_to_latin1(S.clipboard, S.clipboard_len, &llen);
        if (latin) {
            if (change_property8_to(requestor, property, target, latin, llen) == 0)
                reply_property = property;
            free(latin);
        }
    } else if (target == S.atom_targets) {
        uint32_t values[8];
        size_t n = 0;
        values[n++] = S.atom_targets;
        values[n++] = S.atom_utf8_string;
        values[n++] = S.atom_text_plain_utf8;
        values[n++] = ATOM_STRING;
        values[n++] = S.atom_text;
        values[n++] = S.atom_text_plain;
        values[n++] = S.atom_timestamp;
        if (change_property32_to(requestor, property, ATOM_ATOM, values, n) == 0)
            reply_property = property;
    } else if (target == S.atom_timestamp) {
        uint32_t t = time;
        if (change_property32_to(requestor, property, ATOM_INTEGER, &t, 1) == 0)
            reply_property = property;
    }

    selection_notify(requestor, selection, target, reply_property, time);
}

/* Convert an incoming packet that needs internal handling. Returns 1 when the
 * packet was consumed, 0 when it should be delivered to the application. */
static int handle_internal_event(const unsigned char *pkt)
{
    unsigned type = pkt[0] & 0x7fu;
    switch (type) {
    case 12: /* Expose */
        S.expose_flag = 1;
        return 1;
    case EVENT_SELECTION_CLEAR:
        if (get32(pkt + 12) == S.atom_clipboard)
            S.clipboard_owned = 0;
        return 1;
    case EVENT_SELECTION_REQUEST:
        handle_selection_request(pkt);
        return 1;
    case EVENT_SELECTION_NOTIFY:
        return 1;
    default:
        return 0;
    }
}

/* Poll the socket for packets until deadline. Returns 0 when data is ready
 * (the caller then reads one 32-byte packet), -1 on timeout or socket error. */
static int wait_readable_until(long long deadline)
{
    for (;;) {
        struct pollfd pfd;
        long long rem = deadline - now_ms();
        int wait;
        int pr;
        if (rem <= 0)
            return -1;
        if (rem > 2147483647LL)
            rem = 2147483647LL;
        wait = (int)rem;
        pfd.fd = S.fd;
        pfd.events = POLLIN;
        pfd.revents = 0;
        pr = poll(&pfd, 1, wait);
        if (pr < 0 && errno == EINTR)
            continue;
        if (pr <= 0)
            return -1;
        return 0;
    }
}

static int set_title_pair(const char *title)
{
    size_t len;
    if (!title)
        title = "";
    len = strlen(title);
    if (send_change_property8(ATOM_WM_NAME, ATOM_STRING, title, len) != 0)
        return -1;
    return send_change_property8(S.atom_net_wm_name, S.atom_utf8_string, title, len);
}

static int create_window(int width, int height)
{
    unsigned char req[40];

    memset(req, 0, sizeof(req));
    req[0] = OP_CREATE_WINDOW;
    req[1] = 0; /* depth: CopyFromParent */
    put16(req + 2, 10);
    put32(req + 4, S.window);
    put32(req + 8, S.root);
    put16(req + 12, 0); /* x */
    put16(req + 14, 0); /* y */
    put16(req + 16, (uint16_t)width);
    put16(req + 18, (uint16_t)height);
    put16(req + 20, 0); /* border width */
    put16(req + 22, 0); /* class: CopyFromParent */
    put32(req + 24, 0); /* visual: CopyFromParent */
    put32(req + 28, CW_BACK_PIXEL | CW_EVENT_MASK);
    put32(req + 32, WINDOW_BACKGROUND);
    put32(req + 36, EVENT_MASK_ALL);
    return send_req(req, sizeof(req), NULL);
}

static int create_gc(void)
{
    unsigned char req[16];

    memset(req, 0, sizeof(req));
    req[0] = OP_CREATE_GC;
    put16(req + 2, 4);
    put32(req + 4, S.gc);
    put32(req + 8, S.window);
    put32(req + 12, 0); /* no GC values */
    return send_req(req, sizeof(req), NULL);
}

static int map_window(void)
{
    unsigned char req[8];
    memset(req, 0, sizeof(req));
    req[0] = OP_MAP_WINDOW;
    put16(req + 2, 2);
    put32(req + 4, S.window);
    return send_req(req, sizeof(req), NULL);
}

/* ------------------------------------------------------------------ */
/* Cursors                                                             */
/* ------------------------------------------------------------------ */

static int create_glyph_cursor(uint32_t cid, unsigned glyph)
{
    unsigned char req[32];

    memset(req, 0, sizeof(req));
    req[0] = OP_CREATE_GLYPH_CURSOR;
    put16(req + 2, 8);
    put32(req + 4, cid);
    put32(req + 8, S.font);
    put32(req + 12, S.font);
    put16(req + 16, (uint16_t)glyph);
    put16(req + 18, (uint16_t)glyph);
    put16(req + 20, 0);      /* fore red */
    put16(req + 22, 0);      /* fore green */
    put16(req + 24, 0);      /* fore blue */
    put16(req + 26, 0xffff); /* back red */
    put16(req + 28, 0xffff); /* back green */
    put16(req + 30, 0xffff); /* back blue */
    return send_req(req, sizeof(req), NULL);
}

static void open_cursor_font(void)
{
    static const char font_name[] = "cursor";
    unsigned char req[24];
    size_t n = sizeof(font_name) - 1u;
    size_t units = (12u + n + 3u) / 4u;

    if (!S.font_opened) {
        memset(req, 0, sizeof(req));
        req[0] = OP_OPEN_FONT;
        put16(req + 2, (uint16_t)units);
        put32(req + 4, S.font);
        put16(req + 8, (uint16_t)n);
        memcpy(req + 12, font_name, n);
        if (send_req(req, 12u + n + ((4u - (n & 3u)) & 3u), NULL) != 0)
            return;
        S.font_opened = 1;
    }

    if (!S.cursor_created) {
        int a = create_glyph_cursor(S.cursor[0], GLYPH_LEFT_PTR);
        int b = create_glyph_cursor(S.cursor[1], GLYPH_HAND2);
        if (a == 0 && b == 0)
            S.cursor_created = 1;
    }
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

int x11_open(int width, int height, int min_width, int min_height, const char *title)
{
    const char *disp = getenv("DISPLAY");
    char path[256];
    char numstr[32];
    int fd;
    int r;
    unsigned id;

    if (S.connected)
        x11_close();

    if (parse_display(disp, path, sizeof(path), numstr, sizeof(numstr)) != 0) {
        fprintf(stderr, "x11: unsupported DISPLAY '%s' "
                        "(only local unix displays are supported)\n",
                disp ? disp : "");
        return -1;
    }

    memset(&S, 0, sizeof(S));
    S.fd = -1;
    S.current_shape = -1;

    fd = connect_display(path);
    if (fd < 0)
        return -1;

    r = do_setup(fd, NULL, NULL, 0, 0);
    if (r == 1) {
        unsigned char cookie[4096];
        size_t cookie_len = sizeof(cookie);

        close(fd);
        fd = -1;
        if (load_cookie(numstr, cookie, &cookie_len)) {
            fd = connect_display(path);
            if (fd >= 0) {
                r = do_setup(fd, "MIT-MAGIC-COOKIE-1", cookie, 18, cookie_len);
                if (r == 1)
                    fprintf(stderr, "x11: X server rejected the Xauthority cookie "
                                    "for display :%s\n", numstr);
            } else {
                r = -1;
            }
        } else {
            fprintf(stderr, "x11: no usable MIT-MAGIC-COOKIE-1 entry for display :%s "
                            "in Xauthority\n", numstr);
            r = -1;
        }
    }
    if (r != 0) {
        if (fd >= 0)
            close(fd);
        free(S.stage);
        memset(&S, 0, sizeof(S));
        S.fd = -1;
        S.current_shape = -1;
        return -1;
    }

    S.fd = fd;
    S.connected = 1;
    S.dead = 0;
    S.seq = 0;

    S.stage_size = S.max_request_bytes;
    S.stage = (unsigned char *)malloc(S.stage_size);
    if (!S.stage) {
        fprintf(stderr, "x11: out of memory\n");
        x11_close();
        return -1;
    }

    id = S.rid_base | (1u & S.rid_mask);
    S.window = id;
    S.gc = S.rid_base | (2u & S.rid_mask);
    S.font = S.rid_base | (3u & S.rid_mask);
    S.cursor[0] = S.rid_base | (4u & S.rid_mask);
    S.cursor[1] = S.rid_base | (5u & S.rid_mask);

    if (intern_atom("WM_PROTOCOLS", &S.atom_wm_protocols) != 0 ||
        intern_atom("WM_DELETE_WINDOW", &S.atom_wm_delete_window) != 0 ||
        intern_atom("_NET_WM_NAME", &S.atom_net_wm_name) != 0 ||
        intern_atom("UTF8_STRING", &S.atom_utf8_string) != 0 ||
        intern_atom("WM_CLASS", &S.atom_wm_class) != 0 ||
        intern_atom("WM_NORMAL_HINTS", &S.atom_wm_normal_hints) != 0 ||
        intern_atom("CLIPBOARD", &S.atom_clipboard) != 0 ||
        intern_atom("TARGETS", &S.atom_targets) != 0 ||
        intern_atom("TEXT", &S.atom_text) != 0 ||
        intern_atom("text/plain", &S.atom_text_plain) != 0 ||
        intern_atom("text/plain;charset=utf-8", &S.atom_text_plain_utf8) != 0 ||
        intern_atom("INCR", &S.atom_incr) != 0 ||
        intern_atom("TIMESTAMP", &S.atom_timestamp) != 0 ||
        intern_atom("_PRETTYUI_SEL", &S.atom_sel_prop) != 0) {
        fprintf(stderr, "x11: failed to intern atoms\n");
        x11_close();
        return -1;
    }

    if (width < 1)
        width = 1;
    if (width > 65535)
        width = 65535;
    if (height < 1)
        height = 1;
    if (height > 65535)
        height = 65535;
    if (min_width < 0)
        min_width = 0;
    if (min_width > 65535)
        min_width = 65535;
    if (min_height < 0)
        min_height = 0;
    if (min_height > 65535)
        min_height = 65535;

    if (create_window(width, height) != 0) {
        fprintf(stderr, "x11: CreateWindow failed\n");
        x11_close();
        return -1;
    }
    S.width = width;
    S.height = height;

    if (create_gc() != 0) {
        fprintf(stderr, "x11: CreateGC failed\n");
        x11_close();
        return -1;
    }

    /* WM_PROTOCOLS = { WM_DELETE_WINDOW } */
    {
        uint32_t del = S.atom_wm_delete_window;
        if (send_change_property32(S.atom_wm_protocols, ATOM_ATOM, &del, 1) != 0) {
            fprintf(stderr, "x11: failed to set WM_PROTOCOLS\n");
            x11_close();
            return -1;
        }
    }

    /* WM_CLASS = "<name>\0<name>\0" for the program name set before open. */
    {
        char wm_class[132];
        size_t cl = strlen(g_wm_class);
        memcpy(wm_class, g_wm_class, cl);
        wm_class[cl] = '\0';
        memcpy(wm_class + cl + 1, g_wm_class, cl);
        wm_class[2u * cl + 1u] = '\0';
        if (send_change_property8(S.atom_wm_class, ATOM_STRING, wm_class,
                                  2u * cl + 2u) != 0) {
            fprintf(stderr, "x11: failed to set WM_CLASS\n");
            x11_close();
            return -1;
        }
    }

    if (set_title_pair(title) != 0) {
        fprintf(stderr, "x11: failed to set window title\n");
        x11_close();
        return -1;
    }

    /* WM_NORMAL_HINTS with PMinSize: 18 CARD32 values. */
    {
        uint32_t hints[18];
        memset(hints, 0, sizeof(hints));
        hints[0] = 16u; /* PMinSize */
        hints[5] = (uint32_t)min_width;
        hints[6] = (uint32_t)min_height;
        if (send_change_property32(S.atom_wm_normal_hints, ATOM_WM_SIZE_HINTS,
                                   hints, 18) != 0) {
            fprintf(stderr, "x11: failed to set WM_NORMAL_HINTS\n");
            x11_close();
            return -1;
        }
    }

    if (refresh_keymap() != 0) {
        fprintf(stderr, "x11: failed to get keyboard mapping\n");
        x11_close();
        return -1;
    }

    if (map_window() != 0) {
        fprintf(stderr, "x11: MapWindow failed\n");
        x11_close();
        return -1;
    }

    /* The window has never been painted, so an initial repaint is needed. */
    S.expose_flag = 1;
    return 0;
}

void x11_close(void)
{
    if (S.connected && S.fd >= 0)
        close(S.fd);
    free(S.clipboard);
    S.clipboard = NULL;
    free(S.stage);
    memset(&S, 0, sizeof(S));
    S.fd = -1;
    S.current_shape = -1;
}

int x11_width(void)
{
    return S.width;
}

int x11_height(void)
{
    return S.height;
}

int x11_take_expose(void)
{
    int flag = S.expose_flag;
    S.expose_flag = 0;
    return flag;
}

/* Decode/handle one event packet.  Returns EVT_APP when *ev was filled,
 * EVT_IGNORE for internally handled events, EVT_DEAD on connection loss. */
static int decode_event(const unsigned char *pkt, X11Event *ev)
{
    /* The high bit of the event type byte is the send-event flag (set for
     * events produced by another client's SendEvent, including the usual
     * WM_DELETE_WINDOW ClientMessage).  Mask it off. */
    unsigned type = pkt[0] & 0x7fu;

    if (handle_internal_event(pkt))
        return EVT_IGNORE;

    ev->synthetic = (pkt[0] & 0x80u) ? 1 : 0;
    ev->detail = 0;
    ev->state = 0;
    ev->x = 0;
    ev->y = 0;
    ev->keysym = 0;

    switch (type) {
    case 2: /* KeyPress */
    case 3: /* KeyRelease */
        ev->type = (int)type;
        ev->detail = pkt[1];
        ev->x = (int)(int16_t)get16(pkt + 24);
        ev->y = (int)(int16_t)get16(pkt + 26);
        ev->state = get16(pkt + 28);
        ev->keysym = lookup_keysym(pkt[1], (ev->state & 1u) != 0);
        ev->width = S.width;
        ev->height = S.height;
        return EVT_APP;

    case 4: /* ButtonPress */
    case 5: /* ButtonRelease */
        ev->type = (int)type;
        ev->detail = pkt[1];
        ev->x = (int)(int16_t)get16(pkt + 24);
        ev->y = (int)(int16_t)get16(pkt + 26);
        ev->state = get16(pkt + 28);
        ev->width = S.width;
        ev->height = S.height;
        return EVT_APP;

    case 6: /* MotionNotify */
        ev->type = 6;
        ev->detail = pkt[1] != 0 ? 1u : 0u;
        ev->x = (int)(int16_t)get16(pkt + 24);
        ev->y = (int)(int16_t)get16(pkt + 26);
        ev->state = get16(pkt + 28);
        ev->width = S.width;
        ev->height = S.height;
        return EVT_APP;

    case 8: /* LeaveNotify */
        ev->type = 8;
        ev->detail = pkt[1];
        ev->state = get16(pkt + 28);
        ev->x = S.width;   /* outside the window */
        ev->y = S.height;
        ev->width = S.width;
        ev->height = S.height;
        return EVT_APP;

    case 12: /* Expose */
        S.expose_flag = 1;
        return EVT_IGNORE;

    case 22: /* ConfigureNotify */
    {
        uint32_t event_window = get32(pkt + 4);
        uint32_t window = get32(pkt + 8);
        int nw = (int)get16(pkt + 20);
        int nh = (int)get16(pkt + 22);
        if (event_window == S.window || window == S.window) {
            S.width = nw;
            S.height = nh;
        }
        ev->type = 22;
        ev->width = S.width;
        ev->height = S.height;
        return EVT_APP;
    }

    case 33: /* ClientMessage */
    {
        uint32_t window = get32(pkt + 4);
        uint32_t ctype = get32(pkt + 8);
        uint32_t data0 = get32(pkt + 12);
        if (window == S.window && ctype == S.atom_wm_protocols &&
            data0 == S.atom_wm_delete_window) {
            ev->type = 33;
            ev->detail = 1;
            ev->width = S.width;
            ev->height = S.height;
            return EVT_APP;
        }
        return EVT_IGNORE;
    }

    case 34: /* MappingNotify */
        if (refresh_keymap() < 0)
            return EVT_DEAD;
        return EVT_IGNORE;

    default:
        /* MapNotify, DestroyNotify, UnmapNotify, ReparentNotify,
         * PropertyNotify, FocusIn/Out, VisibilityNotify, KeymapNotify,
         * and anything unknown are ignored. */
        return EVT_IGNORE;
    }
}

static long long now_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (long long)ts.tv_sec * 1000LL + (long long)(ts.tv_nsec / 1000000L);
}

int x11_poll(X11Event *ev, int timeout_ms)
{
    long long deadline = 0;
    int have_deadline = 0;

    if (!S.connected || S.dead || !ev)
        return -1;
    if (timeout_ms >= 0) {
        deadline = now_ms() + (long long)timeout_ms;
        have_deadline = 1;
    }

    for (;;) {
        unsigned char pkt[32];
        int r;

        if (queue_pop(pkt)) {
            r = decode_event(pkt, ev);
            if (r == EVT_APP)
                return 1;
            if (r == EVT_DEAD)
                return -1;
            continue;
        }

        {
            int wait = timeout_ms;
            struct pollfd pfd;
            int pr;
            if (have_deadline) {
                long long rem = deadline - now_ms();
                if (rem < 0)
                    rem = 0;
                if (rem > 2147483647LL)
                    rem = 2147483647LL;
                wait = (int)rem;
            }
            pfd.fd = S.fd;
            pfd.events = POLLIN;
            pfd.revents = 0;
            do {
                pr = poll(&pfd, 1, wait);
            } while (pr < 0 && errno == EINTR);
            if (pr < 0)
                return -1;
            if (pr == 0)
                return 0;
        }

        if (read_full(S.fd, pkt, 32) != 0) {
            S.dead = 1;
            return -1;
        }
        if (pkt[0] == 0) /* protocol error: ignore */
            continue;
        if (pkt[0] == 1) {
            /* Unexpected reply (we normally wait for replies synchronously):
             * consume its additional data so the stream stays in sync. */
            uint32_t extra = get32(pkt + 4) * 4u;
            if (extra && drain_bytes(S.fd, extra) != 0) {
                S.dead = 1;
                return -1;
            }
            continue;
        }
        r = decode_event(pkt, ev);
        if (r == EVT_APP)
            return 1;
        if (r == EVT_DEAD)
            return -1;
    }
}

/* ------------------------------------------------------------------ */
/* Clipboard public API                                                */
/* ------------------------------------------------------------------ */

static int delete_own_property(uint32_t property)
{
    unsigned char req[12];
    memset(req, 0, sizeof(req));
    req[0] = OP_DELETE_PROPERTY;
    put16(req + 2, 3);
    put32(req + 4, S.window);
    put32(req + 8, property);
    return send_req(req, sizeof(req), NULL);
}

static int wait_selection_notify(uint32_t target, uint32_t *out_property, long long deadline)
{
    for (;;) {
        unsigned char pkt[32];
        unsigned type;
        if (S.dead)
            return -1;
        if (wait_readable_until(deadline) != 0)
            return -1;
        if (read_full(S.fd, pkt, 32) != 0) {
            S.dead = 1;
            return -1;
        }
        type = pkt[0] & 0x7fu;
        if (type == 0)
            continue;
        if (type == 1) {
            uint32_t extra = get32(pkt + 4) * 4u;
            if (extra && drain_bytes(S.fd, extra) != 0) {
                S.dead = 1;
                return -1;
            }
            continue;
        }
        if (type == EVENT_SELECTION_NOTIFY) {
            if (get32(pkt + 8) == S.window && get32(pkt + 12) == S.atom_clipboard &&
                get32(pkt + 16) == target) {
                *out_property = get32(pkt + 20);
                return 0;
            }
            continue;
        }
        if (type == EVENT_SELECTION_REQUEST) {
            handle_selection_request(pkt);
            continue;
        }
        if (type == EVENT_SELECTION_CLEAR) {
            if (get32(pkt + 12) == S.atom_clipboard)
                S.clipboard_owned = 0;
            continue;
        }
        if (type == 12) {
            S.expose_flag = 1;
            continue;
        }
        queue_push(pkt);
    }
}

/* Read the whole selection property as bytes. Rejects INCR transfers. */
static int read_selection_property(uint32_t property, char **out, size_t *out_len)
{
    unsigned char req[24];
    uint16_t seq;
    unsigned char *reply = NULL;
    size_t reply_len = 0;
    uint32_t format, ptype, nitems, bytes_after;
    char *data;
    int r;

    memset(req, 0, sizeof(req));
    req[0] = OP_GET_PROPERTY;
    req[1] = 0; /* do not delete yet */
    put16(req + 2, 6);
    put32(req + 4, S.window);
    put32(req + 8, property);
    put32(req + 12, 0); /* AnyPropertyType */
    put32(req + 16, 0); /* long-offset */
    put32(req + 20, MAX_REPLY_BYTES / 4u);
    if (send_req(req, sizeof(req), &seq) != 0)
        return -1;
    r = await_reply(seq, &reply, &reply_len);
    if (r != 0 || reply_len < 32) {
        free(reply);
        delete_own_property(property);
        return -1;
    }
    format = reply[1];
    ptype = get32(reply + 8);
    bytes_after = get32(reply + 12);
    nitems = get32(reply + 16);
    if (ptype == 0 || ptype == S.atom_incr || format != 8 || bytes_after != 0 ||
        nitems > MAX_REPLY_BYTES || 32u + (size_t)nitems > reply_len) {
        free(reply);
        delete_own_property(property);
        return -1;
    }
    data = (char *)malloc((size_t)nitems + 1);
    if (!data) {
        free(reply);
        delete_own_property(property);
        return -1;
    }
    memcpy(data, reply + 32, nitems);
    data[nitems] = '\0';
    free(reply);
    delete_own_property(property);
    *out = data;
    *out_len = (size_t)nitems;
    return 0;
}

int x11_clipboard_set(const char *utf8, size_t len)
{
    unsigned char req[24];
    size_t max_units = 65535u;
    char *copy;

    if (!S.connected || S.dead || !utf8)
        return -1;
    if (S.max_request_bytes / 4u < max_units)
        max_units = S.max_request_bytes / 4u;
    if (max_units < 7u || len > (max_units - 6u) * 4u)
        return -1;
    copy = (char *)malloc(len + 1);
    if (!copy)
        return -1;
    memcpy(copy, utf8, len);
    copy[len] = '\0';

    memset(req, 0, sizeof(req));
    req[0] = OP_SET_SELECTION_OWNER;
    put16(req + 2, 4);
    put32(req + 4, S.window);
    put32(req + 8, S.atom_clipboard);
    put32(req + 12, 0); /* CurrentTime */
    if (send_req(req, 16, NULL) != 0) {
        free(copy);
        return -1;
    }
    free(S.clipboard);
    S.clipboard = copy;
    S.clipboard_len = len;
    /* Clipboard managers (including Xwayland's bridge to the Windows
     * clipboard) may take over the selection right away, so ownership is not
     * verified here; serving SelectionRequest events is what matters. */
    S.clipboard_owned = 1;
    return 0;
}

int x11_clipboard_get(char **out, size_t *out_len)
{
    uint32_t targets[5];
    int t;

    if (out)
        *out = NULL;
    if (out_len)
        *out_len = 0;
    if (!S.connected || S.dead || !out || !out_len)
        return -1;

    targets[0] = S.atom_utf8_string;
    targets[1] = S.atom_text_plain_utf8;
    targets[2] = ATOM_STRING;
    targets[3] = S.atom_text;
    targets[4] = S.atom_text_plain;

    for (t = 0; t < 5; t++) {
        unsigned char req[24];
        uint32_t property = 0;
        long long deadline = now_ms() + CLIPBOARD_TIMEOUT_MS;
        char *data = NULL;
        size_t n = 0;

        delete_own_property(S.atom_sel_prop);
        memset(req, 0, sizeof(req));
        req[0] = OP_CONVERT_SELECTION;
        put16(req + 2, 6);
        put32(req + 4, S.window);
        put32(req + 8, S.atom_clipboard);
        put32(req + 12, targets[t]);
        put32(req + 16, S.atom_sel_prop);
        put32(req + 20, 0); /* CurrentTime */
        if (send_req(req, sizeof(req), NULL) != 0)
            return -1;
        if (wait_selection_notify(targets[t], &property, deadline) != 0)
            return -1;
        if (property == 0)
            continue; /* target not offered, try the next one */
        if (read_selection_property(property, &data, &n) != 0 || !data) {
            free(data);
            continue; /* e.g. an INCR transfer we do not handle; try another target */
        }
        while (n > 0 && data[n - 1] == '\0')
            n--;
        data[n] = '\0';
        *out = data;
        *out_len = n;
        return 0;
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* Presentation                                                        */
/* ------------------------------------------------------------------ */

static uint32_t scale_channel(unsigned c, unsigned bits)
{
    if (bits == 0)
        return 0;
    if (bits >= 8)
        return (uint32_t)c << (bits - 8);
    return (uint32_t)c >> (8 - bits);
}

void x11_present(const uint32_t *rgba, int w, int h)
{
    int cw, ch;
    unsigned pad, unit;
    size_t row_bytes, avail;
    size_t rows_per_chunk;
    int start;
    unsigned bi;

    if (!S.connected || S.dead || !rgba || w <= 0 || h <= 0)
        return;
    if (S.width <= 0 || S.height <= 0 || !S.stage || S.stage_size < 24)
        return;

    cw = w < S.width ? w : S.width;
    ch = h < S.height ? h : S.height;
    if (cw <= 0 || ch <= 0)
        return;

    pad = S.scanline_pad ? S.scanline_pad : 32u;
    if (pad < 8u)
        pad = 32u;
    unit = pad / 8u;
    avail = S.stage_size - 24u;

    row_bytes = (((size_t)cw * S.bits_per_pixel + pad - 1u) / pad) * unit;
    if (row_bytes > avail) {
        size_t max_units = avail / unit;
        size_t max_w = (max_units * pad) / S.bits_per_pixel;
        if (max_w < 1)
            return;
        if ((size_t)cw > max_w)
            cw = (int)max_w;
        row_bytes = (((size_t)cw * S.bits_per_pixel + pad - 1u) / pad) * unit;
        if (row_bytes > avail)
            return;
    }

    rows_per_chunk = avail / row_bytes;
    if (rows_per_chunk > 64u)
        rows_per_chunk = 64u;
    if (rows_per_chunk < 1u)
        rows_per_chunk = 1u;

    bi = S.bytes_per_pixel;
    for (start = 0; start < ch; ) {
        int nrows = (int)rows_per_chunk;
        size_t data_bytes, padded;
        unsigned char hdr[24];
        int yy;
        if (nrows > ch - start)
            nrows = ch - start;
        data_bytes = row_bytes * (size_t)nrows;
        padded = (data_bytes + 3u) & ~(size_t)3u;

        memset(S.stage, 0, padded);
        for (yy = 0; yy < nrows; yy++) {
            const uint8_t *src = (const uint8_t *)(rgba +
                (size_t)(start + yy) * (size_t)w);
            unsigned char *dst = S.stage + (size_t)yy * row_bytes;
            int xx;
            for (xx = 0; xx < cw; xx++) {
                unsigned r = src[(size_t)xx * 4u + 0u];
                unsigned g = src[(size_t)xx * 4u + 1u];
                unsigned b = src[(size_t)xx * 4u + 2u];
                uint32_t pix =
                    (scale_channel(r, S.red_bits) << S.red_shift) |
                    (scale_channel(g, S.green_bits) << S.green_shift) |
                    (scale_channel(b, S.blue_bits) << S.blue_shift);
                unsigned char *dp = dst + (size_t)xx * bi;
                unsigned k;
                if (S.lsb_first) {
                    for (k = 0; k < bi; k++)
                        dp[k] = (unsigned char)(pix >> (8u * k));
                } else {
                    for (k = 0; k < bi; k++)
                        dp[k] = (unsigned char)(pix >> (8u * (bi - 1u - k)));
                }
            }
        }

        memset(hdr, 0, sizeof(hdr));
        hdr[0] = OP_PUT_IMAGE;
        hdr[1] = 2; /* ZPixmap */
        put16(hdr + 2, (uint16_t)(6u + (uint32_t)(padded / 4u)));
        put32(hdr + 4, S.window);
        put32(hdr + 8, S.gc);
        put16(hdr + 12, (uint16_t)cw);
        put16(hdr + 14, (uint16_t)nrows);
        put16(hdr + 16, 0); /* dst-x */
        put16(hdr + 18, (uint16_t)start); /* dst-y */
        hdr[20] = 0; /* left-pad */
        hdr[21] = (unsigned char)S.root_depth;

        if (send_req(hdr, sizeof(hdr), NULL) != 0)
            return;
        if (write_full(S.fd, S.stage, padded) != 0) {
            S.dead = 1;
            return;
        }
        start += nrows;
    }
}

void x11_set_title(const char *title)
{
    if (!S.connected || S.dead)
        return;
    set_title_pair(title);
}

void x11_set_cursor(int shape)
{
    unsigned char req[16];

    if (!S.connected || S.dead)
        return;
    if (shape != 0 && shape != 1)
        shape = 0;

    if (!S.cursor_created)
        open_cursor_font();
    if (S.current_shape == shape)
        return;

    memset(req, 0, sizeof(req));
    req[0] = OP_CHANGE_WINDOW_ATTRIBUTES;
    put16(req + 2, 4);
    put32(req + 4, S.window);
    put32(req + 8, CW_CURSOR);
    put32(req + 12, S.cursor[shape]);

    if (send_req(req, sizeof(req), NULL) == 0)
        S.current_shape = shape;
}
