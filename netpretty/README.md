# netpretty

**A socket table viewer and plain-HTTP header/response inspector.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, built on the shared `prettyui` shell and `prettycore` helpers. The `/proc/net` parser, IPv4/IPv6 address decoding, process mapping, URL parser and nonblocking HTTP client are written from scratch; no `ss`/`netstat`, curl/wget, libcurl, TLS, HTTP or GUI-toolkit library is linked. HTTPS is not supported.

![netpretty Connections view on the fixture socket table](docs/screenshot-connections.png)

<p align="center"><em><code>--proc-root examples/net-sample</code>: decoded TCP/UDP IPv4/IPv6 sockets from a deterministic procfs fixture, with states, PIDs/commands, filter bar, and an Inspector for the selected socket.</em></p>

![netpretty HTTP view showing a 200 response with headers and body](docs/screenshot-http.png)

<p align="center"><em>HTTP view for <code>http://127.0.0.1:18095/index</code>: status pill, raw response headers/body, and an Inspector with method, resolved address, timing and byte counts.</em></p>

## Highlights

- **Connections (`ss`-like).** Reads Linux `<proc-root>/net/{tcp,tcp6,udp,udp6}` (default `/proc`) directly. The kernel hex addresses are decoded to IPv4 and RFC-5952-compressed IPv6 (`[::1]:18443`, `[::]:*`); TCP states map to `LISTEN`, `ESTABLISHED`, `SYN_SENT`, `TIME_WAIT`, `CLOSE_WAIT`, `FIN_WAIT1/2`, `LAST_ACK`, `CLOSING`, etc., and UDP to `UNCONN`/`ESTABLISHED`. Zero ports display as `*`.
- **Process mapping.** Socket inodes are matched to PIDs and command names by scanning `<proc-root>/<pid>/fd` + `comm` (real procfs), or from a fixture file `<proc-root>/pid-inodes` with `pid inode command` lines. Unmapped sockets show `pid=-`. A deterministic fixture lives in [`examples/net-sample/`](examples/net-sample/) (`net/tcp`, `tcp6`, `udp`, `udp6`, `pid-inodes`).
- **Connections UI.** Fixed-column table (PROTO / LOCAL / REMOTE / STATE / PID / PROCESS) sorted by protocol (`tcp`, `tcp6`, `udp`, `udp6`), local address, remote address, PID and inode. Selected-row, hover and zebra styling; state colors (LISTEN accent, ESTABLISHED green, waiting states amber, UNCONN muted). Live case-insensitive substring filter over the formatted line (process, address, port, state, PID, inode, UID); keyboard and click selection; wheel scrolling; Refresh rescan preserving the selected inode when possible. Empty, no-match and scan-error states. Copy copies the selected line.
- **Plain-HTTP inspector.** Input syntax `[GET|HEAD] http://host[:port]/path` (default GET, port 80, path `/`). Host may be a name, IPv4, or bracketed IPv6 literal. Sends `Host`, `User-Agent: netpretty/1.0`, `Accept: */*`, `Connection: close`; resolves via `getaddrinfo` and tries each address. Nonblocking connect/send/read with an overall 5-second timeout; responses are captured raw up to 4 MiB (truncation reported). Status line, headers and body are split at the first blank line; `Content-Type`, resolved address/family and elapsed ms are recorded. The response panel shows status pill, request metadata, headers with accent names, and body lines; Inspector shows request/response details. Copy copies the full raw response (status line + headers + body).
- **Errors and states.** 4xx/5xx and 3xx responses are still successful fetches (shown with red/amber status pills); redirects are not followed; only DNS/connect/timeout/I/O/protocol errors and bad URLs are errors. In-app errors are shown in the card and Inspector without exiting; headless modes exit 1. HTTPS, proxies, cookies, auth, chunk decoding and HTTP/2 are intentionally absent.
- **Headless modes.** `--list-sockets` prints the filtered socket table; `--headers URL` prints status line + headers; `--fetch URL` prints raw body bytes; exit codes 0/1/2.
- **Shared shell.** `pui` supplies the topbar (**Refresh**, **Copy**), status bar, brand tile (`np`), theme toggle (`F2`/`Ctrl+T`) and consistent card/panel styling. No file is written except `--render`'s PNG. No packets are sent by the Connections view; HTTP only sends the documented GET/HEAD request.

## Quick start

This is the `netpretty/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\netpretty
.\build.ps1 -Clean                       # native Windows build -> .\netpretty.exe
.\run.ps1                                # Connections using /proc (native: use fixture below)
.\run.ps1 -ProcRoot examples\net-sample
.\run.ps1 -ProcRoot examples\net-sample -Filter udp
.\run.ps1 -View http
.\run.ps1 -View http -Url "http://127.0.0.1:8080/index"
.\netpretty.exe --list-sockets --proc-root examples\net-sample
.\netpretty.exe --headers "http://127.0.0.1:8080/index"
.\netpretty.exe --fetch "http://127.0.0.1:8080/index"
```

The optional Linux/WSL build:

```bash
cd prettysuite/netpretty
./build.sh
./run.sh                                  # Connections using /proc
./run.sh --proc-root examples/net-sample --filter udp
./run.sh --view http
./netpretty --version
./netpretty --list-sockets --proc-root examples/net-sample
./netpretty --headers 'http://127.0.0.1:8080/index'
./netpretty --fetch 'http://127.0.0.1:8080/index'
```

Use `./netpretty` on Linux/WSL instead of `.\netpretty.exe`. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` forwards arguments. The checked-in fixture works on native Windows for the Connections view; real `/proc` socket data requires Linux/WSL. HTTP works natively and in WSL against any reachable plain-HTTP server (the sample fixture does not include a server; run any local server for demos/tests).

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `netpretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer (including sockets and `getaddrinfo`) and BX the in-process X server. No WSL, X server or sysroot is needed. `/proc` is absent, so pass `--proc-root examples\net-sample` for the socket table on native Windows.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links only `libc.so.6` and `libm.so.6`; `build.sh` / `-Target linux` uses a prepared sysroot. Real `/proc/net` entries and `/proc/<pid>/fd` are available in WSL.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `NETPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`.

## Command line

```text
netpretty [options]                 GUI (starts in Connections; --url selects HTTP)
netpretty --list-sockets [options]  print filtered sockets and exit
netpretty --headers URL             fetch URL and print status line + headers
netpretty --fetch URL               fetch URL and print raw body bytes
```

| Option | Meaning |
| :--- | :--- |
| `--list-sockets` | Headless: scan `<proc-root>/net/{tcp,tcp6,udp,udp6}`, print one formatted line per socket (optionally filtered), exit 0; scan errors exit 1. Cannot combine with `--headers`/`--fetch`, `--url`, `--view`, `--render` |
| `--headers URL` | Headless: fetch URL and write the raw header section (status line + headers + terminating blank line); exit 0 for any HTTP status, exit 1 on DNS/connect/timeout/I/O/protocol errors. Cannot combine with `--fetch`, `--url`, `--view`, `--render`, `--filter` |
| `--fetch URL` | Headless: fetch URL and write only the raw body bytes (no dechunking); same error/exit rules and conflicts |
| `--proc-root DIR` | Procfs root for Connections (default `/proc`); used by GUI and `--list-sockets` |
| `--filter TEXT` | Initial/live Connections filter (max 127 bytes); also filters `--list-sockets`; not allowed with `--headers`/`--fetch` |
| `--view conn\|http` | Initial GUI view (default Connections; `--url` without `--view` selects HTTP) |
| `--url URL` | Initial HTTP input fetched at GUI startup (in-app errors still exit 0 when rendering) |
| `--theme light\|dark` | GUI theme (default `light`) |
| `--width N`, `--height N` | GUI/render size (default 1180×780, minimum 900×600) |
| `--render OUT.png` | Render the current GUI state offscreen and exit |
| `--version`, `--help` | Version / full usage, procfs/HTTP notes and GUI keys |

`--option=value` is accepted for value options. Bad usage (unknown option, bad view/theme/size, missing value, overlong filter/URL, conflicting modes) exits 2. Headless network/scan errors print to stderr and exit 1. GUI HTTP errors are in-app (exit 0 apart from render I/O failure). `--list-sockets` output format is `proto local -> remote state pid=... comm=...` (or `pid=-`), one per line; matches are sorted by protocol/local/remote/PID/inode and filtered case-insensitively.

### Connections reference

- **Proc files:** `<proc-root>/net/tcp`, `tcp6`, `udp`, `udp6`. Header/blank/short/malformed lines are skipped; a missing individual file is skipped, but if none of the four can be opened the scan fails (`cannot read <root>/net/tcp ...`). Real `/proc/net/*` values are decoded directly. Max 16,384 sockets.
- **Address decoding:** IPv4 token `XXXXXXXX:PPPP` → dotted quad; IPv6 token `(8 hex)*4:PPPP` → 16 bytes (little-endian words) formatted with RFC 5952 zero compression; port hex → decimal, 0 shown as `*`. IPv6 endpoints are bracketed: `[::1]:18443`, remote all-zero `[::]:*`.
- **State mapping:** TCP 01 ESTABLISHED, 02 SYN_SENT, 03 SYN_RECV, 04 FIN_WAIT1, 05 FIN_WAIT2, 06 TIME_WAIT, 07 CLOSE, 08 CLOSE_WAIT, 09 LAST_ACK, 0A LISTEN, 0B CLOSING, 0C NEW_SYN_RECV, other UNKNOWN; UDP 07 UNCONN, 01 ESTABLISHED, other UNKNOWN.
- **Process mapping:** if `<proc-root>/pid-inodes` exists, lines `pid inode command` (command may contain spaces; trailing newline trimmed) provide the mapping. Otherwise directories `<proc-root>/<pid>/fd` are scanned with `readlink` for `socket:[inode]`, using `<proc-root>/<pid>/comm` for the command. Unmapped sockets have `pid=-` and no command. Scanning is bounded and permission failures are ignored.
- **Filter:** case-insensitive substring of the formatted line (`proto local -> remote state pid=... comm=...`), so `webapp`, `:5353`, `PID=101`, `LISTEN`, `udp6` all work. Empty filter matches all.
- **Fixture:** [`examples/net-sample/`](examples/net-sample/) contains five deterministic sockets: two TCP IPv4 (LISTEN + ESTABLISHED), one TCP IPv6 LISTEN (`[::1]:18443`), one UDP IPv4 UNCONN (`0.0.0.0:5353`), one UDP IPv6 UNCONN (`[::1]:5353`) with mapped PIDs/commands. The fixture's `pid-inodes` avoids OS-specific symlinks.
- **Limitations:** Linux procfs format only (no BSD/macOS netstat, no eBPF, no packet capture, no `ss` state filters beyond substring, no process/socket ownership resolution for sockets whose inode is unmapped, no unix-domain socket table, no IPv6 special-case IPv4-mapped display, no live streaming/auto-refresh). The GUI rescans only on Refresh/`Ctrl+R`/row Refresh button.

### HTTP reference

- **URL input:** optional `GET ` or `HEAD ` (case-insensitive) followed by `http://` (case-insensitive scheme). `https://` is rejected with a clear error. Authority is `host[:port]` or `[IPv6][:port]`; port 1..65535 (default 80); path defaults to `/`; a `?query` without `/` gets a leading `/`; a `#fragment` is removed; whitespace/user-info/unbracketed IPv6 are rejected. Max input 1023 bytes.
- **Request:** `GET|HEAD <path> HTTP/1.1` with `Host: host[:port]` (port omitted when 80; IPv6 bracketed), `User-Agent: netpretty/1.0`, `Accept: */*`, `Connection: close`. Exactly those headers are sent. One request per Fetch; no cookies/auth/proxy/redirect following.
- **Network behavior:** `getaddrinfo` resolves AF_UNSPEC/SOCK_STREAM; each result is tried in order. Sockets are nonblocking; writable/readable waits use `select` with a 5-second total deadline covering connect, send and receive. Responses are read until EOF or 4 MiB (then marked truncated). Error messages cover bad URLs, DNS failure, connect failure/timeout, send/read failure/timeout, and non-HTTP/malformed status lines. Connection refused and DNS failures are fast in normal use; an unreachable address can take up to the 5-second timeout.
- **Response parsing:** first line must begin `HTTP/` and contain a 3-digit status code; version, code and reason are extracted. Header/body split is the first `\r\n\r\n` or `\n\n`; header section includes the separator; body is raw bytes after it. `Content-Type` is extracted from headers for the Inspector. Body is **not** dechunked and content-encoding is not decoded; a 3xx response is not followed. `--headers` writes the raw header bytes; `--fetch` writes raw body bytes; GUI Copy copies the full raw response.
- **Display:** status pill (2xx green, 3xx amber, 4xx/5xx red), request metadata line, then raw header/body lines in monospace (line clipping with ellipsis; max 20,000 displayed lines; Copy still copies full raw response). Headers use accent names and soft values; body uses soft ink. Response up to 4 MiB is copied in full.
- **Limitations:** plain HTTP/1.x only; no TLS/HTTPS, HTTP/2, chunked decoding, compression decoding, DNS diagnostics view, ping, packet capture, WebSocket, uploads/POST, custom headers, proxies, authentication, cookies or redirect following. No separate DNS view in this version.

## Using the GUI

### Layout

- **Topbar:** **Refresh** (`Ctrl+R`: rescan sockets in Connections; refetch in HTTP), **Copy** (`Ctrl+C`), theme toggle (`F2`/`Ctrl+T`). Title `netpretty — Connections` / `netpretty — HTTP`; chip `proc` or `http`.
- **Toolbar:** **Connections** / **HTTP** chips (also `Ctrl+1`/`Ctrl+2`); view-specific hint.
- **Input row:** in Connections, a filter field with **Clear** and **Refresh**; in HTTP, a URL field with **Clear** and **Fetch**. The field border highlights while focused; placeholder text explains examples. **Clear** empties the field (and error) and focuses it; **Refresh/Fetch** performs the action.
- **Connections main panel:** header (PROTO, LOCAL, REMOTE, STATE, PID / PROCESS) and virtualized rows (24 px) with selection/hover/zebra, state colors, sorted fixture/live data, wheel scrolling and a scrollbar thumb. Empty table, no-match filter and scan-error states have centered messages.
- **HTTP main panel:** status summary card (pill with HTTP version/status/reason, method/elapsed/resolved/byte-count metadata), response lines (16 px) with header/body coloring and scrollbar, or empty/error state (`No response yet`, `Request failed`).
- **Inspector:** Connections shows most recent scan summary (proto root, total/TCP/UDP/listening/shown counts) and selected socket details (local/remote, PID/process, UID/inode), plus hints. HTTP shows request method/URL/host/path, response status/version, resolved address/family, elapsed, header/body/raw byte counts, Content-Type, truncation/display notes, or error details.
- **Empty/error states:** centered messages and explicit Inspector details; history of prior responses is not kept (only the latest).

### Mouse and keyboard

| Input | Action |
| :--- | :--- |
| `Ctrl+1` / `Ctrl+2` or toolbar chips | Switch Connections / HTTP (`Ctrl+2` focuses the URL field) |
| Connections `/` or click filter field | Focus filter; typing filters live (case-insensitive substring) |
| Connections `Left/Right/Home/End/Backspace/Delete` in filter | Edit filter (UTF-8, up to 127 bytes); live re-filter as it changes |
| Connections `Enter`/`Tab` in filter, `Esc` | Leave filter; `Esc` again clears it and refocuses/re-filters if it had text |
| Connections **Clear** / **Refresh** button | Clear filter / rescan socket table |
| Connections `Up/Down`, `PageUp/PageDown`, `Home/End` | Move selection; scroll as needed |
| Connections click row / wheel over panel | Select socket / scroll (selection follows visible window) |
| Connections `Ctrl+R` / Refresh topbar | Rescan; selection preserved by inode when possible |
| Connections `Ctrl+C` / Copy | Copy selected formatted socket line |
| HTTP click field, `Enter`/`/` when unfocused | Focus URL field |
| HTTP typing, Left/Right, Home/End, Backspace/Delete | Edit URL (UTF-8, up to 1023 bytes) |
| HTTP `Enter` in field / Fetch button | Issue the request (GET default; `HEAD ` prefix for headers only) |
| HTTP `Up/Down`, `PageUp/PageDown`, `Home/End` when unfocused | Scroll response lines; wheel also scrolls |
| HTTP `Esc` | Leave field; then clear URL and any error display |
| HTTP **Clear** button | Empty URL and clear error (current response remains visible) |
| HTTP `Ctrl+R` / Refresh topbar | Refetch the current URL |
| HTTP `Ctrl+C` / Copy | Copy raw response (status line + headers + body) |
| `Ctrl+Q` or window close | Quit (nothing written except `--render`) |
| `F2` / `Ctrl+T` / theme button | Toggle light/dark theme |

### Behavior notes and limits

- **Read-only tool.** Connections reads procfs; HTTP only sends its own GET/HEAD request. No files are read except procfs and no files are written except `--render`'s PNG.
- **Snapshot semantics:** the socket table is a point-in-time scan; there is no auto-refresh. HTTP holds only the latest response; prior responses are replaced on each Fetch/Refresh (including errors).
- **Sizes:** socket table capped at 16,384 entries; HTTP response raw cap 4 MiB (truncation flagged); GUI response display capped at 20,000 lines (Copy uses full raw data); filter 127 bytes, URL 1023 bytes; 5-second HTTP overall timeout.
- **Safety:** no shell commands, `ss`/curl subprocesses or network configuration changes. HTTP is plain text only; no TLS validation because TLS is not implemented. Hidden services/redirect chains are not followed.
- **Not included:** DNS lookup/ping diagnostics UI, TLS/HTTPS, HTTP/2, chunked decoding, compression, external proxy support, POST/PUT, custom headers, unix sockets, BSD/macOS proc tables, auto-refresh.

## Building, layout and tests

```text
netpretty/
├── src/
│   ├── net.h/.c     /proc/net parser (IPv4/IPv6 hex decoding, RFC 5952 IPv6
│   │                formatting, TCP/UDP state names, pid-inodes/fd process
│   │                mapping, sorting, filter helper) and plain-HTTP client
│   │                (URL/method parser, nonblocking connect/send/read with
│   │                5 s timeout, raw response capture, status/headers/body
│   │                split, Content-Type, resolved address, truncation)
│   ├── app.h/.c     state, layout, scan/filter/selection, HTTP fetch/response
│   │                lines, clipboard, refresh, input callbacks and CLI
│   └── draw.c       toolbar/chips, input row, Connections table + states,
│                    HTTP status summary/response lines, Inspectors and hints
├── examples/net-sample/  net/tcp, net/tcp6, net/udp, net/udp6, pid-inodes
├── docs/screenshot-connections.png, screenshot-http.png
├── build.ps1, build.sh
├── run.ps1, run.sh
├── README.md, NOTICE, LICENSE
```

```powershell
cd netpretty
.\build.ps1 -Clean                        # native -> netpretty.exe (about 1.12 MB)
.\build.ps1 -Target linux -Clean          # Linux ELF -> netpretty (about 422 KB)
.\build.ps1 -Console                      # native console subsystem for debugging
```

`build.sh` builds Linux by default and accepts `windows` / `--console`; if a native `andoc` is not on `PATH` it invokes `build.ps1` through PowerShell interop. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` runs it directly. Native/Linux builds link net, app, draw, pc and the five shared prettyui units (9 sources).

### Verification performed

The test sources live outside the repo (in the suite's `paint-test/` scratch directory); results:

| Suite | Checks | Result |
| :--- | :---: | :--- |
| Engine C test (gcc, `-Wall -Wextra`) | 42 | Pass |
| Engine under ASan/UBSan + LeakSanitizer | 42 | Pass, no findings/leaks |
| Native Windows engine harness (AndoC, same suite + fixture) | 42 | Pass |
| Synthetic X11 GUI flow (Connections selection/Home/End, live filter fallback, Down filtered, click selection, Refresh by inode, view switch state; HTTP 200 headers/body Copy, HEAD no body, 404 Copy, refused in-app error; Ctrl+Q) against a local Python HTTP server and the fixture | 15 | Pass on dev gcc, built Linux ELF and ASan/UBSan |
| Native CLI/render/window suite (version/help; `--list-sockets` fixture/filters/errors; `--headers`/`--fetch` 200/HEAD/404, refused, HTTPS and malformed URL, usage conflicts/options; renders connections/filtered/error, HTTP empty/success/error, dark, minimum size; native window launch) against a local Python server | 41 | Pass |

The engine suite covers URL/method parsing (ports, IPv6 brackets, query/fragment, whitespace, user-info, missing scheme, HTTPS, oversized URLs) and socket-table parsing against the checked-in fixture (five sockets, IPv4/IPv6 decoding, TCP/UDP state names, process mapping, sorting, formatted lines, filter matches, missing proc root). HTTP network behavior is verified end-to-end via headless CLI and GUI tests against a local `ThreadingHTTPServer` with custom headers, HEAD, 404 and connection-refused cases; real `/proc` socket scanning is used by the WSL CLI `--list-sockets` check. GUI Copy checks read real X11 clipboard contents; renders are pixel-readable and in `docs/`.

### License

Original netpretty code is Apache-2.0 (see [`LICENSE`](LICENSE)); see [`NOTICE`](NOTICE) for stb attribution and the AndoC build credit.
