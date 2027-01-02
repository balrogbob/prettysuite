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


## Shared recents and settings (Round 258)

`pc.h` now includes an original, dependency-free persistence layer for the
Pretty Suite XDG directories:

- **`PcRecentList`** (`PC_RECENT_MAX` 32): `pc_recent_init/free/load/save/add/remove/clear`.
  Files live at `<pc_data_dir()>/<app>/recent.txt` (`~/.local/share/prettysuite/<app>/` or
  `$XDG_DATA_HOME/prettysuite/<app>/`), newest first. Paths are preserved byte-for-byte
  through percent encoding of `%`, LF and CR (so embedded newlines and `%2F` round-trip);
  duplicates move to the front, capacity trims the oldest, `clear` writes an empty list.
  Missing files load as an empty list. Malformed escapes/NUL/invalid app names fail
  without clobbering the caller's existing in-memory list.
- **`PcSettings`** (`PC_SETTINGS_MAX` 128): `pc_settings_init/free/load/save/set/get`.
  Files live at `<pc_config_dir()>/<app>/settings.conf` (`~/.config/prettysuite/<app>/` or
  `$XDG_CONFIG_HOME/prettysuite/<app>/`) as percent-encoded `key=value` lines. Keys are
  restricted to `[A-Za-z0-9_.-]+`; values may be empty or contain newlines, CR, `%`, `=`
  and arbitrary text. `set` updates memory only (snapshots are independent); `save`
  writes atomically via a sibling temporary and rename. Malformed files report an error
  and leave the caller's previous settings untouched.
- App names are validated (`[A-Za-z0-9_.-]+`, not `.`/`..`) so settings/recents cannot
  escape their prettysuite directory. Both writers create parent directories on demand.
  No network, telemetry, registry or host database is used.
- Verification: `tests/c/pc_prefs_test.c` is compiled through the vendored AndoC BP
  toolchain on Windows and gcc on Linux by `tests/test_pc_prefs.py`. The harness passes
  **114 assertions**: missing files, newest-first insertion/dedupe/remove, 32-entry
  eviction, newline/CR/% path round-trips, clear/reload, independent settings snapshots,
  empty/special values, overwrite/save/reload, invalid names/keys, and malformed
  recent/settings files with unchanged in-memory state. All 23 native apps rebuilt with
  the extended `pc.c`; Linux rebuild is checked in CI.
