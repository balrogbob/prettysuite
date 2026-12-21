/* SPDX-License-Identifier: Apache-2.0 */
/* Copyright 2026 balrogbob */
/* net.h - netpretty engine: /proc/net socket table + process mapping and a
 * plain-HTTP client (URL parser, nonblocking connect/timeout, raw response). */
#ifndef NET_NET_H
#define NET_NET_H

#include <stddef.h>

#define NET_ADDR_MAX 64
#define NET_COMM_MAX 32
#define NET_MAX_SOCKETS 16384
#define NET_HTTP_MAX_RAW (4u * 1024u * 1024u)

typedef struct {
    char proto[8];
    char local[NET_ADDR_MAX];
    char remote[NET_ADDR_MAX];
    char state[20];
    int uid;
    unsigned long inode;
    int pid;                    /* -1 when unknown */
    char comm[NET_COMM_MAX];
} NetSocket;

typedef struct {
    NetSocket *v;
    int n, cap;
} NetSocketList;

void net_socket_list_init(NetSocketList *l);
void net_socket_list_free(NetSocketList *l);
int net_scan_sockets(const char *proc_root, NetSocketList *out, char *err, size_t errcap);
void net_socket_format(const NetSocket *s, char *out, size_t cap);
int net_socket_matches(const NetSocket *s, const char *needle);

typedef struct {
    char url[1024];
    char method[8];
    char host[256];
    int port;
    char path[1024];
    int status_code;
    char status_text[160];
    char http_version[16];
    char *raw;                  /* full raw response (NUL-terminated) */
    size_t raw_len;
    size_t header_len;          /* status line + headers incl. separator, or raw_len */
    size_t body_len;
    char content_type[128];
    char resolved[96];
    int resolved_family;        /* 4 or 6 */
    double elapsed_ms;
    int truncated;
} NetHttpResponse;

void net_http_response_init(NetHttpResponse *r);
void net_http_response_free(NetHttpResponse *r);

/* Parse "GET URL", "HEAD URL" or "URL" (plain http:// only). */
int net_http_parse_url(const char *input, char *method, size_t mcap, char *host, size_t hcap,
                       int *port, char *path, size_t pcap, char *err, size_t errcap);

/* Network/read/parse errors return -1; any HTTP response returns 0 (including
 * 3xx/4xx/5xx). out->raw contains the full response; body is raw+header_len. */
int net_http_fetch(const char *input, NetHttpResponse *out, char *err, size_t errcap);

#endif /* NET_NET_H */
