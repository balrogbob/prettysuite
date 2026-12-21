# prettycore

`shared/prettycore/src/pc.h` and `pc.c` provide small, toolkit-free helpers used
by prettysuite apps and by `prettyui` itself:

- `PcBuf`: growable NUL-terminated byte/string buffer (`pc_buf_*`).
- String helpers: `pc_strdup`, `pc_strndup`, case-insensitive compare / suffix /
  contains, lower/upper.
- Paths: basename, dirname, join, absolute-path check, root check, slashes
  normalization (including Windows drive paths under AndoC's posix target),
  home/config/data directories.
- Files: exists/is-file/is-dir, size/mtime, `pc_mkdir_p`, read with a byte cap,
  write and atomic write, remove/rename.
- Formatting: human byte sizes, grouped counts, local timestamps, durations,
  monotonic milliseconds, strict integer/double parsing.
- UTF-8: decode/encode, codepoint count, truncation that does not split a
  sequence.

Build the single unit `pc.c` with `-I shared/prettycore/src`. It depends only on
libc/libm. `prettyui` uses it; apps that use `pui.c`/`pui_modal.c` must compile
`pc.c` too (paintpretty, filepretty, diffpretty, hexpretty, searchpretty,
dupretty, tablepretty, checksumpretty, logpretty, toppretty, sedpretty,
jsonpretty, datepretty, bcpretty, netpretty, prettyhub, docpretty and
slidepretty are the GUI apps that do; the CLI `prettybox` links `pc.c` for
buffers, parsing, UTF-8 and timing without any `prettyui` modules).
