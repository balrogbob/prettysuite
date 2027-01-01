# prettybox

**A small, pure-C multi-call command-line toolbox for scripting and "pretty-only" installs.** One executable provides 66 Unix-style utility modes — text filters, search/scripting tools (`grep`, `find`, `xargs`), a stream editor (`sed`), pattern-scanning language (`awk`), comparison and disk tools (`cmp`, `diff`, `stat`, `du`, `df`), archive/compression tools (`gzip`, `gunzip`, `zcat`, `tar`, `zip`, `unzip`), encoders/checksums/dumps, path tools, system helpers and file operations — with no GUI, no X11, no shell and no GPL utility dependencies. It is part of [prettysuite](../README.md): every algorithm and applet is implemented from scratch under the Apache License 2.0 (regex/glob matching, line diffing and archive/deflate handling are reused from searchpretty's, diffpretty's and shrinkpretty's original in-repo engines), compiled with AndoC.

```text
$ prettybox --version
prettybox 1.0
$ prettybox seq -w 8 11
08
09
10
11
$ printf 'b,10\na,2\nc,1\n' | prettybox sort -t, -k2,2n
c,1
a,2
b,10
$ printf 'hello' | prettybox base64
aGVsbG8=
$ printf 'hello' | prettybox sha256sum
5891b5b522d5df086d0ff0b110fbd9d21bb4fc7163af34d08286a2e846f6be03  -
$ prettybox --list
[
base32
base64
...
xxd
yes
```

## Highlights

- **One binary, many names.** Invoke an applet as `prettybox wc -l file`, `prettybox --mode wc -l file` (or `-m`), or through an alias/name in `argv[0]`: copying or symlinking `prettybox` to `wc` / `wc.exe` or `prettywc` / `prettywc.exe` runs that mode directly. `--list` prints all applet names, `--help` lists modes, and every mode supports `--help`. Exit codes follow normal Unix conventions (0 success, 1/false/failure, 2 many usage/expression errors, 125–127 `env` command errors, 127 unknown applet).
- **No external tools or libraries at runtime beyond libc/libm** (and AndoC's BP layer for the native Windows `.exe`). The text filters, glob-free field splitting, hashing (MD5, SHA-1, SHA-256, SHA-512), base32/base64 codecs, od/hexdump/xxd formatters, path canonicalizer, expression evaluator and file-copy/delete/link code are original C11; nothing is delegated to `system()`, a shell or GNU libraries for applet behaviour. `grep`/`find` reuse searchpretty's original regex/glob VM (`../searchpretty/src/search.c`), `diff` reuses diffpretty's original line-diff engine (`../diffpretty/src/diff.c`), and `gzip`/`gunzip`/`zcat`/`tar`/`zip`/`unzip` reuse shrinkpretty's original archive and DEFLATE/gzip code (`../shrinkpretty/src/archive.c`, `deflate.c`). `xargs` executes the requested command through `posix_spawnp` (the only applet that runs external commands, besides `env COMMAND`; archive applets never spawn external tools).
- **Complete roadmap v1 applet set, plus `cat`/`xxd` conveniences and a growing v2 subset:**
  - **Text and streams:** `echo`, `printf`, `true`, `false`, `yes`, `seq`, `sleep`, `tee`, `cat`, `wc`, `head`, `tail`, `cut`, `tr`, `sort`, `uniq`, `paste`, `comm`, `join`
  - **Search and scripting (v2):** `grep`, `find`, `xargs`, `sed`, `awk`
  - **Comparison and disk usage (v2):** `cmp`, `diff`, `stat`, `du`, `df`
  - **Archives and compression (v2):** `gzip`, `gunzip`, `zcat`, `tar`, `zip`, `unzip`
  - **Encoding, hashing and binary dumps:** `base64`, `base32`, `md5sum`, `sha1sum`, `sha256sum`, `sha512sum`, `od`, `hexdump`, `xxd`
  - **Expressions and paths:** `test` / `[`, `expr`, `basename`, `dirname`, `realpath`, `readlink`, `pwd`
  - **Environment and system:** `env`, `printenv`, `mktemp`, `uname`, `id`, `whoami`, `date`
  - **File operations:** `chmod`, `chown`, `mkdir`, `rm`, `cp`, `mv`, `ln`
- **Scripting tools (`grep`, `find`, `xargs`).** `grep` supports `-E/-F/-G`, `-i`, `-v`, `-n`, `-c`, `-l`, `-L`, `-q`, `-o`, `-w`, `-x`, `-r`/`-R`, `-h`/`-H`, `-s`, `-m N`, repeated `-e`/`-f`, `--include=GLOB`, `--exclude=GLOB`, multiple files and stdin; it reuses the searchpretty regex engine and reports the leftmost match across patterns. `find` supports paths plus `-name`, `-iname`, `-path`, `-type f|d|l`, `-size`, `-mtime`, `-maxdepth`, `-mindepth`, `-print`, `-print0`, `!`/`-not`, `-a`/`-and`, `-o`/`-or` and parentheses, walking sorted directories without following symlinks. `xargs` supports `-0`, `-n N`, `-I REPL`, `-r`, `-t`, whitespace/quote/backslash item splitting, a built-in default `echo`, command batching, `posix_spawnp` execution and the standard 123/124/125/126/127 exit-status conventions. Their subsets are documented below.
- **File comparison and disk usage (v2).** `cmp` compares bytes with `-l`, `-s` and `-i`/positional skips; `diff` produces normal or unified (`-u`/`-U N`) line output with binary detection, `-q`, `-w`/`-b` whitespace-insensitive comparison and no-final-newline markers, reusing diffpretty's original line-diff engine; `stat` supports `-L`, `-c`/`--printf` with file/format/time directives, mode strings and user/group names; `du` supports `-a`, `-s`, `-h`, `-b` apparent bytes, `-k` blocks, `-c` totals and `-d N` depth limits; `df` reports filesystem size/used/available/use%/mount point via `statvfs`, with `-h`, `-k`, `-P`, multiple paths and a `/proc/self/mounts` lookup for device names on Linux. Subsets (directories for diff, filesystem stats, hard-link dedup) are documented in the mode table and limits.
- **Stream editor (v2).** `sed` supports `s<d>REGEX<d>REPL<d>` with flags `g`, `i`/`I`, `p`; commands `p`, `d`, `q`, `=`; addresses by line number, `$`, `/REGEX/` and inclusive ranges; `!` negation; multiple `-e` scripts, `-f SCRIPTFILE`, `-n`, `-E`/`-r`, `-s` separate-file mode and `-i[SUFFIX]` in-place editing with optional backups. Regex matching reuses searchpretty's engine (ERE-style syntax); replacements support `&`, `\&`, `\\`, `\n`, `\t`, `\r` and escaped delimiters.
- **Pattern-scanning language (v2).** `awk` is an original from-scratch interpreter for the practical AWK subset: `BEGIN`/`END` and pattern/action rules (regex, expression, inclusive range, action-only/default print), fields `$0`/`$n` with assignment rebuilding `$0` and `NF`, user variables and associative arrays (`in`, `for (k in a)`, `delete a[k]`), `NR`/`FNR`/`NF`/`FS`/`OFS`/`ORS`/`RS`/`FILENAME`, arithmetic/string/comparison/logical/concat/ternary/regex-match operators, assignments and `++`/`--`, `print`/`printf` with `sprintf`, `if`/`else`, `while`, `for (;;)`, `break`/`continue`/`next`/`exit`, and builtins `length`/`substr`/`index`/`split`/`sub`/`gsub`/`match`/`sprintf`/`toupper`/`tolower` plus math helpers (`int`/`sqrt`/`exp`/`log`/`sin`/`cos`/`atan2`/`fabs`/`floor`/`ceil`/`rand`/`srand`). `-F`, repeatable `-v var=val`, `-f PROGFILE` and multiple input files are supported; regex matching reuses searchpretty's engine. Subsets: no user-defined functions, `getline`, output redirection/pipes or `system()`, no `delete arr` whole-array form, no multidimensional `a[i,j]` subscript syntax, no `ARGV`/`ARGC`/`ENVIRON`, and `RS` uses its first character only.
- **Archives and compression (v2).** `gzip`/`gunzip`/`zcat` implement gzip compression and decompression (concatenated members, stdin/stdout, in-place `.gz` files with `-k`/`-f`/`-t`, `.tgz` → `.tar` on decompression); `tar` creates/lists/extracts TAR and TAR.GZ archives (`.tar`, `.tar.gz`, `.tgz`); `zip` creates ZIP archives (store/deflate) and `unzip` lists/extracts them with glob member selection and `-d DIR`. All six reuse shrinkpretty's original from-scratch archive/DEFLATE engine and enforce its safe extraction rules (no absolute or `..` paths, symlinks/special entries skipped).
- **Shell composition friendly.** Reads stdin and writes stdout cleanly (binary-safe for filters, codecs, hashes and dumps); pipelines such as `prettybox base32 file | prettybox base32 -d`, `prettybox sort | prettybox uniq -c`, or `prettybox od -An -tx1` work as expected. `yes` exits on a closed pipe; `tee` writes stdin to stdout and multiple files.
- **Safety-minded filesystem tools.** `rm` refuses `/`, `.`, `..` and Windows drive roots, never follows symlinks while deleting, and supports `-f`/`-r`/`-d`/`-v`/`-i`. `cp -r` refuses copying a directory into itself and copies symlinks safely by default inside a tree. `realpath` refuses symlink loops (40-link cap). `mktemp` uses exclusive creation and 0600/0700 permissions with collision retries.
- **Native Windows console build.** `build.ps1` produces a self-contained `prettybox.exe` (console subsystem, BP only — no BX/GUI) using the pinned vendored AndoC. Native paths (`F:/dir/file`, backslash input, forward-slash output) and drive-letter path canonicalization work; `wc`, `cat`, `cp`, `rm`, `ln -s`, `readlink`, `realpath`, hashes, dumps and the text filters were exercised on `F:` paths. A Linux ELF build is also provided for WSL/Linux.

## Quick start

The project is `prettybox/` in prettysuite, next to `../shared/`.

```powershell
cd prettysuite\prettybox
.\build.ps1                      # native Windows console build -> .\prettybox.exe (no WSL needed)
.\run.ps1 --version
.\run.ps1 --list
.\run.ps1 printf "%s=%d\n" answer 42
.\run.ps1 base64 -w0 .\README.md
.\run.ps1 sha256sum .\README.md
```

```bash
cd prettysuite/prettybox
./build.sh                       # Linux ELF -> ./prettybox
./run.sh --version
./run.sh wc -l ../README.md
printf '2\n10\n1\n' | ./run.sh sort -nr
```

Try it as a drop-in alias:

```sh
ln -s ./prettybox ./prettywc     # or copy prettybox.exe to wc.exe / prettywc.exe on Windows
./prettywc -l /etc/hostname
```

Off-screen/automation use needs no build extras: the native executable speaks plain console stdin/stdout/stderr, and the Linux ELF is an ordinary dynamically linked `libc`/`libm` binary.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `prettybox.exe` is a console executable (BP runtime linked from the vendored AndoC; no WSL, no X server, no sysroot needed).
- **Linux/WSL:** x86_64 Linux. The ELF links only `libc.so.6` and `libm.so.6` (built through AndoC + sysroot; `build.sh`/`-Target linux`).
- **AndoC:** vendored at [`../vendor/andoc/`](../vendor/andoc/README.md). Override with `-Andoc` / `ANDOC` / `PRETTYBOX_ANDOC`, or use a native `andoc` on `PATH` for `build.sh` / `-Target linux`. The Linux build finds `.sysroot/` here, `../.sysroot/`, or an explicit `-Sysroot` / `ANDOC_SYSROOT`.
- No fonts, X11, GUI toolkit or third-party runtime libraries are required.

## Dispatch and usage

```text
prettybox APPLET [ARG...]
prettybox --mode APPLET [ARG...]     (or -m)
prettybox --list
prettybox --help [APPLET]
prettybox --version
APPLET [ARG...]                      (when argv[0] is APP or prettyAPP, .exe optional)
```

- `argv[0]` basename matching strips a directory and an optional `.exe` suffix. A name equal to an applet (`wc`, `wc.exe`, `[`) selects that mode; `pretty<name>` (`prettywc`, `prettywc.exe`) also works. The applet receives its normal argument vector, so `$0`-style diagnostics read `wc`/`prettywc` as the applet name.
- Without an alias, the first argument selects the applet (`prettybox wc ...`); `--mode NAME` / `-m NAME` / `--mode=NAME` does the same with an explicit switch.
- `prettybox --list` prints one applet name per line in sorted order; `prettybox --help` lists all modes with summaries; `prettybox APPLET --help` (or `prettybox help APPLET`) prints a mode's usage line. `--version` prints `prettybox 1.0`.
- Unknown applets/aliases exit **127** with `applet not found` on stderr; unknown global options exit **2**; missing `--mode` value exits **2**. Each applet uses conventional status codes (verified against the system reference where applicable; see [Tests performed](#testing-performed)).

### Text and streams

| Mode | Behaviour and options |
| :--- | :--- |
| `echo` | Writes arguments separated by spaces and a newline. `-n` no newline; `-e` interpret backslash escapes (`\a \b \c \e \f \n \r \t \v \\ \0NNN \xHH`), `-E` disable escapes. `--` is an ordinary operand (like `/bin/echo`). |
| `printf` | Repeatedly applies FORMAT until operands are consumed. Supports `%%`, `%s`, `%b` (escape-processed string; `\c` stops output), `%c` (first character of arg), `%d %i %u %o %x %X` (base-0 numeric arguments, 64-bit), `%f %F %e %E %g %G %a %A`, flags `- + space # 0`, width/precision (including `*`). Missing operands use 0/empty; `'X` character constants are accepted for numeric conversions. |
| `true` / `false` | Exit 0 / 1; arguments ignored. |
| `yes` | Repeats `[STRING...]` (default `y`; multiple args joined by spaces) once per line until the write fails/pipe closes. |
| `seq` | `seq LAST`, `seq FIRST LAST`, `seq FIRST INCREMENT LAST` for integers/floats. `-s SEP` (escapes interpreted), `-w` equal-width zero padding, `-f FORMAT` float format. Output always ends with a newline (separator between items, newline terminator). Prints from `FIRST` toward `LAST`; zero increment is an error. |
| `sleep` | Sleeps for each duration argument (multiple summed); suffix `s`/`m`/`h`/`d` or seconds; decimals accepted; uses `nanosleep` handling `EINTR`. |
| `tee` | Copies stdin to stdout and each FILE (`-a` append, `-` means stdout); reports write/open errors and exits 1 if any failed. |
| `cat` | `cat [-nbs] [FILE...]`; binary-safe copy, `-n` number lines (`%6llu<TAB>`), `-b` nonblank numbering, `-s` squeeze repeated blank lines. |
| `wc` | `wc [-lwcLm] [FILE...]`; default lines/words/bytes. `-c` bytes, `-m` UTF-8 characters, `-l` lines, `-w` whitespace-delimited words, `-L` longest line display length (tabs expanded to 8; basic control/multibyte handling). Multiple files show a `total` row. Column widths follow the reference: fixed 7 for multiple stdin fields, single-file width from selected values, multi-file width from total bytes. |
| `head` | `head [-n N] [-c N] [-qv] [FILE...]`; default 10 lines. `-n -N`/`-c -N` output all but the last N lines/bytes; `-n +N`/`+NUM` are accepted as positive counts (reference behaviour); legacy `-NUM`. Multiple files print `==> name <==` headers (suppress with `-q`, force with `-v`). |
| `tail` | `tail [-n N] [-c N] [-qv] [FILE...]`; default last 10 lines. `-n +N`/`-c +N` start at that line/byte (1-based); regular files seek/scan backwards efficiently, stdin/non-regular input buffers. Same headers as `head`. `-f`/`-F` follow mode is intentionally not implemented (use the `logpretty` app). |
| `cut` | `cut -b LIST` bytes, `-c LIST` UTF-8 characters, or `-f LIST` fields (`-d DELIM`, default tab, single byte or empty=NUL; `-s` suppress lines without the delimiter). LIST forms `N`, `N-M`, `N-`, `-M`, comma-separated; `--complement`, `--output-delimiter=STR`. Fields are printed in original order; each output record ends with a newline. |
| `tr` | Byte translation/deletion/squeezing. `SET1 [SET2]`; ranges `a-z`, escapes (`\n \t \ooo ...`), classes `[:alpha:] [:digit:] [:space:] [:upper:] [:lower:] ...`, `[=c=]`, repeats `[c*N]`. Options `-d` delete, `-s` squeeze, `-c`/`-C` complement, `-t` truncate SET1 to SET2 length (default pads SET1 with SET2's last byte). |
| `sort` | `sort [-nrhufbgd...] [-t SEP] [-k KEY]... [-u] [-s] [-o FILE] [-c\|-C] [FILE...]`. Numeric `-n`, general numeric `-g`, human `-h`, reverse `-r`, unique `-u`, fold case `-f`, ignore leading blanks `-b`, stable `-s`, dictionary `-d`, ignore nonprinting `-i`. Up to 8 `-k F[.C][,F[.C]][flags]` keys (field/character offsets, per-key flags n r f b h g d i), `-t CHAR` field separator. Whole-line last-resort comparison unless `-s`; `-u` collapses equal keys; `-c` diagnoses disorder (exit 1), `-C` silent; `-o` reads all inputs before writing so input/output may be the same file. Reads all input lines into memory. `-m`, `-z`, merge, random/version sort, compression are not implemented. |
| `uniq` | `uniq [-cduif] [-s N] [-w N] [INPUT [OUTPUT]]`. `-c` `%7llu` count prefix, `-d` only repeated, `-u` only unique, `-i` ignore case, `-f N` skip fields, `-s N` skip bytes, `-w N` compare at most N bytes (`-w 0` compares zero bytes — all lines equal). Reads stdin/output stdout when omitted/`-`. |
| `paste` | `paste [-d DELIMS] [-s] [FILE...]`. Parallel mode joins corresponding lines with delimiters cycling per output line; exhausted files produce empty fields. `-s` serial mode joins each file's lines with cycling delimiters reset per file; an empty file outputs a newline. Delimiters support `\n \t \r \\ \0` escapes; default tab. Reads stdin for `-`/no files. |
| `comm` | `comm [-123] FILE1 FILE2`; compares sorted files bytewise and emits column1-only, column2-only, common lines, with tabs inserted for non-suppressed columns. `-` selects stdin for one input. |
| `join` | `join [-t C] [-1 F] [-2 F] [-j F] [-a 1\|2] [-v 1\|2] [-i] [-e EMPTY] [-o LIST] FILE1 FILE2`. Default whitespace fields and single-space output; `-t C` exact separator. |Groups equal keys, emits all pairwise combinations; `-a` includes unpaired lines, `-v` only unpaired, `-e` replacement for missing `-o` fields, `-o` list of `0`, `1.F`, `2.F` (comma/space separated). Inputs are checked for sorted key order and rejected with an error message on disorder (before output). Loads both files into memory. |

| `grep` | `grep [-EFGivnclLqowxRrhHs] [-m N] [-e PAT] [-f FILE] [--include=GLOB] [--exclude=GLOB] PAT [FILE...]`. Fixed (`-F`) or regex (`-E`/`-G`/default) matching via the searchpretty engine; `-i` fold case, `-v` invert, `-n` line numbers, `-c` count selected lines, `-l`/`-L` files with/without matches, `-q` quiet, `-o` only matching text, `-w` word boundaries, `-x` whole-line, `-r`/`-R` recursive with sorted walk and basename include/exclude globs, `-h`/`-H` filename prefixes, `-s` suppress messages, `-m N` stop after N selected lines, repeated `-e` patterns and `-f` pattern files. Exit 0 if any line selected, 1 otherwise, 2 on read/usage errors. Subset: no context lines (`-A/-B/-C`), binary-file conventions, `--color`, PCRE, `-z`, or `-P`. |
| `find` | `find [PATH...] [EXPRESSION]`. Predicates `-name`/`-iname` (basename glob), `-path`, `-type f\|d\|l`, `-size [+-]N[cwbkMG]`, `-mtime [+-]N`, `-maxdepth N`, `-mindepth N`; boolean `!`/`-not`, implicit/`-a` AND, `-o` OR, `(`...`)`; actions `-print` (default) and `-print0`. Directories are walked in sorted order without following symlinks. Exit 0 unless traversal/expression errors occur (1). Subset: no `-exec`/`-execdir`, `-delete`, `-printf`, `-newer`, `-user`/`-group`/`-perm`, `-empty`, `-depth`, or `-follow`. |
| `xargs` | `xargs [-0] [-n N] [-I REPL] [-r] [-t] [COMMAND [ARG...]]`. Splits items on whitespace with quotes/backslash escapes, or NUL records with `-0`, or lines with `-I`; default COMMAND is built-in `echo`; `-n` batches N items, `-I` replaces every REPL per line, `-r` skips execution with no input, `-t` traces commands; commands run via `posix_spawnp` and exit codes map to 123 (child 1–125), 124 (child 255), 125 (signal), 126/127 (spawn failure). Subset: no `-L`, `-d`, `-P`, `-a`, `-E`, `-s`, `-x`, or `-p`. |
| `awk` | `awk [-F FS] [-v var=val]... [-f PROGFILE] 'PROGRAM' [FILE...]`. Original interpreter for the practical AWK subset described in Highlights: `BEGIN`/`END`, pattern/action/range rules, `$0/$n` fields, scalar/array variables, arithmetic/string/regex expressions, `if`/`while`/`for`/`for-in`, `break`/`continue`/`next`/`exit`, `print`/`printf`, and common string/math builtins. Regex patterns use searchpretty's engine. Subset limits: no user-defined functions, `getline`, redirection/pipes/`system()`, `delete arr` whole-array form, multidimensional `a[i,j]` syntax, `ARGV`/`ARGC`/`ENVIRON`, `-e` program chunks, multi-character `RS`, or `BEGINFILE`/`ENDFILE`; `-f` reads one or more program files concatenated with newlines. |
| `sed` | `sed [-nEri s] [-e SCRIPT] [-f FILE] [SCRIPT] [FILE...]`. Stream editor with commands `s<d>REGEX<d>REPL<d>[gip]`, `p`, `d`, `q`, `=` and addresses `N`, `$`, `/REGEX/`, inclusive ranges `A,B`, and `!` negation; multiple `-e`/`-f` scripts, `-n` quiet, `-E`/`-r` accepted (regex engine is ERE-style), `-s` separate files (otherwise files form one continuous stream with continuous line numbers), `-i[SUFFIX]` in-place with optional `.bak`-style backup. Replacement supports `&` whole match and `\& \\ \n \t \r` plus escaped delimiter; auto-print preserves a missing final newline. Subset: no capture-group backreferences `\1..\9`, `y/a/i/c/r/w/e`, `{}` blocks, numeric occurrence flags, `-z` or in-place stdin. |
| `cmp` | `cmp [-l] [-s] [-i SKIP] FILE1 FILE2 [SKIP1 [SKIP2]]`. Bytewise comparison; `-l` lists every differing byte (width-aligned byte number, octal values), `-s` is silent, `-i` skips both files and positional skips override per file; reports the first differing byte/line or the shorter file's EOF. Exit 0 same, 1 different, 2 error. Subset: no SI suffixes for skips or `-b`/`-n`. |
| `diff` | `diff [-u\|-U N] [-q] [-w\|-b] FILE1 FILE2`. Normal or unified line output from diffpretty's original line-diff engine with LF-normalized text, binary detection (`Binary files ... differ`), `-q` brief mode, whitespace-insensitive comparison and `\ No newline at end of file` markers. Exit 0 same, 1 different, 2 error. Subset: no directory comparison (`-r`), `-c`, `-i`, side-by-side, color or patch application; use diffpretty for folder comparison. |
| `stat` | `stat [-L] [-c FORMAT] [--printf=FORMAT] FILE...`. `-L` follows symlinks; `-c` uses a format and adds a newline per file without backslash expansion, `--printf` expands backslash escapes and adds no newline. Directives: `%n %N %s %b %B %f %a %A %u %U %g %G %h %F %y %Y %x %X %z %Z %d %D %i` (timestamps use `.000000000` fractional seconds). Default output is a simplified multi-line stat display. Subset: no `-f` filesystem format, `-t` or `--cached`. |
| `du` | `du [-a] [-s] [-h] [-b] [-k] [-c] [-d N] [FILE...]`. Sorted post-order walk of directories without following symlinks; default/`-k` print allocated 1K blocks, `-b` apparent bytes (directory entries contribute 0 as in GNU apparent-size mode), `-h` human-readable sizes, `-a` include files, `-s` summarize each argument, `-c` add a `total` line, `-d N`/`--max-depth=N` limit printed depth. Hard links are counted per path, not once; symlinks contribute their own lstat size in `-b` mode. Exit 1 on traversal errors. |
| `df` | `df [-h] [-k] [-P] [FILE...]`. Reports filesystem size/used/available/use%/mount point using `statvfs`; the mount point is found by walking parents with matching `st_dev`, and on Linux `/proc/self/mounts` supplies the device name (including octal-escape decoding); `-h` prints powers-of-1024 sizes, `-k` 1K blocks (default), `-P` accepted for compatibility. With no FILE reports the current directory's filesystem; multiple paths print one row each. Subset: no default all-filesystem enumeration, `-a`, `-T` type, `-i` inode mode, `-l`, or `--output`. |
| `gzip` | `gzip [-cdfkftqv123456789] [FILE...]`. Compresses with the built-in fixed-Huffman/LZ77 DEFLATE encoder (levels accepted but not varied). With FILEs rewrites `FILE` to `FILE.gz` (removes input unless `-k`); `-d` decompresses `.gz` back to the original name or `.tgz` to `.tar`, removing input unless `-k`; `-c` writes stdout and keeps inputs; `-f` overwrites existing output; `-t` tests an archive without writing; no FILE (or `-`) reads stdin and writes stdout; concatenated gzip members are decompressed. Refuses in-place compression of `.gz`/`.tgz` and unknown decompression suffixes. Subset: no recursive directory traversal, original-name/mtime header fields, `-S`, `-l`, or `-r`. |
| `gunzip`, `zcat` | Aliases of the shared gzip applet: `gunzip` defaults to decompression (`-d`), `zcat` defaults to decompression to stdout (`-dc`). All gzip options above are accepted. |
| `tar` | `tar -c\|-x\|-t [-z] [-v] -f ARCHIVE [-C DIR] [FILE...]`; old-style clusters (`tar czf out.tgz dir`) and long options (`--create`, `--extract`, `--list`, `--gzip`, `--file=`, `--directory=`, `--verbose`) are accepted. `-c` creates `.tar`, `.tar.gz` or `.tgz` from files/directories (directories recurse; `-z` requires a gzip-suffixed name); `-t` lists members (`-v` adds mode/size/time); `-x` extracts below `-C DIR` (default `.`), creating directories as needed. Modes/names/contents round-trip with Python tarfile and GNU tar; symlinks/special entries are skipped. Subset: no bzip2/xz/lzma, append/update/delete, `--exclude`/`--files-from`, stdin/stdout archives (`-f -`), sparse or ACL/xattr metadata. |
| `zip` | `zip [-rq0-9] ARCHIVE.zip FILE...`. Creates ZIP with store/deflate selection, directory recursion (automatic and accepted via `-r`), skipped symlinks/specials and UTF-8 names; `-q` suppresses the summary line, `-0..-9` are accepted with the engine's own method choice. Output validated by Python zipfile; archives up to the shared 512 MB in-memory limit. Subset: no `-u` update, `-d` delete, `-j` junk paths, encryption/passwords or stdin pipe input. |
| `unzip` | `unzip [-l] [-q] [-o] [-d DIR] ARCHIVE.zip [MEMBER...]`. `-l` prints the compact Length/Name table and totals; extraction writes below `DIR` (default `.`), with optional shell-glob member patterns matched against full entry names; `-o` overwrites and is accepted for compatibility, `-q` suppresses progress. Store and deflate entries are supported; unsafe/absolute/`..` paths and non-regular entries are skipped by the engine. Subset: no encrypted archives, `-p` stdout mode, `-j` junk paths, `-f` freshen, or ZIP64-created split archives. |

### Encoding, hashing and binary dumps

| Mode | Behaviour and options |
| :--- | :--- |
| `base64` | RFC 4648 base64 encode/decode. `-d`, `-i` ignore non-alphabet bytes while decoding, `-w COLS`/`--wrap` (default 76, `0` no wrapping/no trailing newline). Encoder wraps immediately at column boundaries; decoder ignores whitespace, validates padding/groups, accepts valid unpadded tails (lengths mod 4 of 2 or 3) and rejects malformed input. |
| `base32` | RFC 4648 base32 with alphabet `A-Z2-7`; `-d`, `-i`, `-w COLS` (default 76). Validates padding positions, unpadded tails of 2/4/5/7 characters, and rejects invalid lengths/characters. Lowercase input accepted while decoding. |
| `md5sum`, `sha1sum`, `sha256sum`, `sha512sum` | Original streaming implementations of MD5 (RFC 1321), SHA-1, SHA-256 and SHA-512 (FIPS 180-4). Default output `<hex>  <file>` (`-b` uses `*` instead of the second space), stdin label `-`; multiple files continue after open/read errors and exit 1. `-c` reads checksum lines (`<hex>  file` or `<hex> *file`), prints `file: OK`/`file: FAILED`, returns 1 on mismatch/read failure/malformed lines; `--quiet` suppresses OK lines; `--status` suppresses output and only sets the exit status. |
| `od` | `od [-A d\|o\|x\|n] [-t TYPE] [-j SKIP] [-N LEN] [-v] [-w[BYTES]] [FILE...]`. Default `-t o2`, 16 bytes per line, 7-digit octal addresses (hex mode uses 6 digits; decimal 7). Types: `c` (character display), `x`, `o`, `u`, `d` with size 1/2/4/8; multiple comma-separated `-t` types allowed (up to 8). Little-endian word values; zero/space padded numeric columns matching the reference; duplicate full blocks collapse to `*` unless `-v`; `-A n` prints no addresses/final offset; final offset reflects skipped bytes and bytes processed. `-j`/`-N` accept size suffixes. Floating/named-character (`a`) formats are not implemented. |
| `hexdump` | `hexdump [-Cxbc] [-n LEN] [-s OFFSET] [-v] [FILE...]`. `-C` canonical hex+ASCII (padded to 16 bytes, offsets 8 hex digits, final offset line); default/`-x` little-endian 16-bit hex words (7-digit offsets, padded columns); `-b` octal bytes; `-c` character display. Duplicate blocks collapse to `*` unless `-v`; `-s`/`-n` skip/limit with size suffixes. Custom `-e`/`-f` formats are not implemented. |
| `xxd` | `xxd [-pru] [-c COLS] [-g BYTES] [-l LEN] [-s OFFSET] [FILE]`. Normal hex dump (offset `%08x: `, two-byte groups separated by spaces, padded hex field, ASCII column; 16 bytes default); `-p` plain contiguous hex (30 bytes/line default); `-r` reverse hex to binary (plain with `-p`, or normal dump format; also accepts GNU/system xxd output); `-u` uppercase hex; `-c`, `-g`, `-l`, `-s` (positive/negative offset; negative seeks from file end). |

### Expressions and paths

| Mode | Behaviour and options |
| :--- | :--- |
| `test` / `[` | POSIX-style conditional evaluation: unary string `-n`, `-z`; file tests `-e -f -d -r -w -x -s -L -h -p -S -b -c -u -g -k -O -G -t FD -a` (exists alias; `-a` also logical AND); binary string `= == != < >`, integers `-eq -ne -lt -le -gt -ge`, files `-nt -ot -ef`; `!`, `-a`, `-o`, parentheses. Missing closing `]` when invoked as `[` exits 2 (and closing `]` is required); integer syntax errors exit 2. Two-argument oddities such as `test x -a` return true like the reference. `-v NAME` checks environment variables (there is no shell variable namespace); `-R` is accepted as false. |
| `expr` | Integer/string expression evaluator: `+ - * / %`, comparisons `= == != < <= > >=` (numeric if both operands are integers, else bytewise string), logical `\|` and `&` (returning operands/0-false/1), parentheses, unary `+/-`, functions `length STR`, `index STR CHARS`, `substr STR POS LEN`. Exit status 0 if the printed result is neither empty nor numeric zero, 1 otherwise, 2 on errors (syntax, non-integer arithmetic, division by zero). Regexp `:` / `match` are not implemented. |
| `basename` | `basename [-az] [-s SUFFIX] NAME...`; strips trailing slashes, returns `/` for root; removes SUFFIX when it leaves a non-empty name; `-a` multiple names, `-s` suffix (implies multiple), `-z` NUL terminators. On Windows both `/` and `\` separators are accepted. |
| `dirname` | `dirname [-z] NAME...`; strips the final component, trailing slashes, returns `.` for no slash and `/` for root; `-z` NUL terminators. Windows backslash accepted. |
| `realpath` | `realpath [-e\|-m] [-q] [-s] FILE...`; resolves every symlink and outputs absolute paths with `.`/`..` normalized. Default requires all but the last component to exist (last may be missing/ENOENT); `-e` requires all; `-m` allows all missing (resolving any existing symlinks); `-s`/`-L` lexical normalization without expanding symlinks (still checks existence per mode); `-q` suppresses error messages. Symlink loops >40 fail with ELOOP. Native Windows drive paths (`F:/...`) and backslash inputs are supported; output uses forward slashes in the input's root style. **Note:** our quiet failure exits 1 (GNU-style); system uutils 0.10 exits 0 with no output for `-q` failures. |
| `readlink` | `readlink [-fnqv] FILE...`; without `-f`, prints a symlink's target (failure on non-symlinks/missing paths, exit 1); `-f/-e/-m` canonicalize using the same modes as `realpath`; `-n` omits the trailing newline; `-q` quiets errors; `-v` reports messages (non-symlink EINVAL). Multiple files allowed. |
| `pwd` | `pwd [-L\|-P]`; default/logical prints `$PWD` only when absolute and the same directory as `.` (device/inode), otherwise `getcwd`; `-P` forces the physical path. |

### Environment and system

| Mode | Behaviour and options |
| :--- | :--- |
| `env` | `env [-i] [-u NAME]... [--null] [NAME=VALUE...] [COMMAND [ARG...]]`. `-i`/`-` clears the environment, `-u` unsets (repeatable), assignments are applied in order, then COMMAND is executed via `execvp` (failing with 127 if not found, 126 on other exec errors). With no command, prints the resulting environment (`-0`/`--null` NUL-separated). |
| `printenv` | `printenv [-0] [NAME...]`; prints all environment entries or each named value; exits 1 if any requested name is absent. `-0`/`--null` NUL-separates. |
| `mktemp` | `mktemp [-d] [-q] [-t\|-p DIR\|--tmpdir[=DIR]] [--suffix=SUF] [TEMPLATE]`. Default template `tmp.XXXXXXXXXX` in `$TMPDIR` or `/tmp`; `-p`/`--tmpdir`/`-t` place a separator-free template in that directory (or `$TMPDIR`//`/tmp`). Requires at least 3 trailing `X` characters; substitutes random alphanumerics, appends suffix, creates files with `O_EXCL` mode 0600 or directories mode 0700, retries collisions up to 1000 times; `-q` suppresses failure messages. `-u` dry-run is intentionally not supported (always creates). |
| `uname` | `uname [-asnrvmo]`; fields from `uname(2)`: `-s` kernel/system name (default), `-n` host, `-r` release, `-v` version, `-m` machine, `-o` OS (`GNU/Linux` on Linux; `Windows` on BP native), `-a` all in that order; `-p`/`-i` report `unknown`. |
| `id` | `id [-a] [-u\|-g\|-G] [-n] [-r] [USER]`; default `uid=U(name) gid=G(name) groups=...`; numeric or named USER; `-u/-g/-G` single IDs/groups; `-n` names instead of numbers; `-r` real IDs; `-a` accepted as default all. Names/real-ID-only without `-u/-g/-G` is an error. Native BP exposes one Windows user/group (uid/gid 1000). |
| `whoami` | Prints the effective user name from `getpwuid(geteuid())`, falling back to `USER`/`USERNAME` and then the numeric uid. |
| `date` | `date [-u] [-d DATE] [-r FILE] [-R] [+FORMAT]`. `-u` UTC; default format `%a %b %e %H:%M:%S %Z %Y`; `%s` and UTC `%Z` are expanded explicitly (avoids libc `%s` local-time pitfalls). `-d` accepts `now`, `today`/`midnight`, `yesterday`, `tomorrow`, `@EPOCH` (fractional tolerated), and ISO-like `YYYY-MM-DD[ T]HH:MM[:SS[.frac]][Z\|±HH[:MM]\|UTC\|GMT]` (local time when no zone unless `-u`); `-r FILE` uses a file's mtime; `-R` emits RFC-email style. Relative phrases (`+1 day`, `next monday`) and setting system time are not implemented. |

### File operations

| Mode | Behaviour and options |
| :--- | :--- |
| `chmod` | `chmod [-Rcvf] MODE FILE...`. Octal modes up to 07777 and symbolic clauses (`[ugoa]*[+ - =][rwxXstugo]*`, comma separated) with copy `u/g/o`, conditional `X`, setuid/setgid/sticky, umask handling for `=` without a class; validates mode before changing anything. `-R` walks directories without following symlinks; `-c` print only changed, `-v` verbose, `-f` quiet errors. |
| `chown` | `chown [-Rvfh] OWNER[:[GROUP]] FILE...`; numeric or name owner/group via `getpwnam`/`getgrnam`; empty owner/group leaves that ID unchanged (empty group after `:` uses the owner's login group). `-R` recursive (lchown on entries, no symlink traversal), `-h`/`--no-dereference` affects command-line symlink. Invalid user/group exits 1. Native BP exposes one user/group; chown may be a successful no-op on Windows paths. |
| `mkdir` | `mkdir [-pv] [-m MODE] DIR...`; creates each directory (mode 0777 & umask), `-p` creates missing parents and ignores existing directories, fails if an existing path is not a directory; `-m` validates MODE and applies it exactly (`chmod`) to the final directory; `-v` reports each created directory. Continues with other operands after errors (exit 1). |
| `rm` | `rm [-frRdiv] FILE...`; `-r/-R` recursive (never follows symlinks; removes directories and contents), `-d` allows `rmdir` of empty directories, `-f` ignores missing files and skips prompts, `-i` prompts on stdin per operand, `-v` reports removals. Refuses `/`, `.`, `..` and Windows drive roots. Continues on errors and exits 1 if any failed. |
| `cp` | `cp [-rRpfvna] [-d/-P\|-L\|-H] [-T] SOURCE... DEST`. Regular file copy streams data; creates new files with source mode (subject to umask), overwrites existing files, `-n` skips existing destinations, `-p` preserves mode and mtime, `-r/-R` recursive directory copy with merge into an existing directory, `-a` = recursive + preserve + copy symlinks, `-P/-d` copy symlinks as symlinks, `-L` dereference all symlinks, `-H` follow command-line symlinks, default follows a command-line symlink in non-recursive copy but preserves symlinks inside recursive trees. Refuses copying a directory into itself and same-file copies; reports unsupported special files; no ownership/ACL/xattr preservation. |
| `mv` | `mv [-fnviT] SOURCE... DEST`. Uses `rename(2)`; on `EXDEV` falls back to recursive copy with preservation + removal; directory destinations receive source basenames; overwrites by default, `-n` no-clobber, `-i` stdin prompt, `-f` suppress prompt (renames still overwrite), `-v` prints `renamed 'src' -> 'dst'`, `-T` treats destination as a normal target. Same-file moves and directory-into-itself are rejected. |
| `ln` | `ln [-sfnvT] TARGET... [LINKNAME\|DIR]`. Default hard links via `link(2)`; `-s` symbolic links via `symlink(2)`; multiple targets require an existing destination directory; one operand creates a link named after the target's basename in the current directory; `-f` removes an existing non-directory destination first; `-n`/`-T` control symlink-to-directory destination handling; `-v` prints `'link' -> 'target'`. Native Windows symlinks/hardlinks use the BP POSIX layer's support. |

## Compatibility notes and limits

- **Roadmap v2 subsets shipped; other v2 modes remain backlog.** `grep`, `find`, `xargs`, `sed`, `awk`, `cmp`, `diff`, `stat`, `du`, `df`, `gzip`/`gunzip`/`zcat`, `tar`, `zip` and `unzip` are present as described above. Still backlog: extended `awk` (user-defined functions, `getline`, redirection/pipes/system, multidim subscripts, ARGV/ENVIRON), `sed` extra commands/options (capture backreferences, `y/a/i/c/r/w/e`, `{}` blocks, numeric occurrence flags, `-z`), `df` extra modes (`-a`, `-T`, `-i`, `-l`, `--output`), `find -exec`/`-delete`, xargs `-L`/`-P`/`-d`, recursive `diff -r`, filesystem-level `stat -f`, `tar` append/update/delete or bzip2/xz, and encryption in ZIP archives. `prettybox` is not a shell; it does not parse shell syntax, expansions or job control.
- **Reference used:** comparisons were made against this environment's coreutils implementation (uutils coreutils 0.10.0, which aims for GNU CLI compatibility), util-linux `xxd 2025-11-26` and `hexdump 2.41.3`, and Python `hashlib`/`base64`/`base32` for independent cryptographic/codec checks. GNU options not listed above are unsupported. One intentional reference divergence: `realpath -q` on failure exits 1 (GNU semantics) while uutils 0.10 exits 0 silently. Exotic edge semantics (for example numeric `sort -n -kF` when field F is absent on one-field lines) may differ from a particular coreutils build; common keyed/numeric sorting and normal inputs match.
- **No cross-app/gui integrations:** no `Open with…`, recent-file config, or GUI shell. Alias wrappers/symlinks are created by the suite root installers (`install.ps1` on Windows, `install.sh` on WSL/Linux) which build a private `aliases` directory plus an `env-pretty` PATH profile; without running them, copy/symlink the binary or invoke `prettybox MODE` directly.
- **Streaming vs memory:** text/codec/hash/dump paths generally stream (16–64 KB buffers); `sort`, `join`, `comm`, `uniq`/`paste` where multi-file separation is needed, `tail` on stdin, and `xxd -r` read whole inputs into memory (no built-in size cap; available RAM bounds them). `head -n -N` retains N lines; `head -c -N` uses an N-byte ring; `head -C`/`tail` regular files seek/scan backwards. Very large `seq` ranges run until done (no artificial count guard); `seq` uses `long double` formatting and precision derived from operand decimals.
- **Encoding/locale assumptions:** `tr` classes, `wc` words/case folding and `sort -f` use ASCII/C-locale byte semantics; `wc -m`, `cut -c`, `tr` operate bytewise (with UTF-8 decoding for `wc -m` and `cut -c` character counting); no collation/locale sorting. `uniq -f/-s/-w` and `sort -k` character offsets are bytes. `wc -L` tab expansion is approximated for non-ASCII/control characters.
- **Hashes:** MD5/SHA-1/SHA-256/SHA-512 are implemented from the specifications and checked against `hashlib` on boundary sizes (0, 55/56/63/64/65, 111/112/113, 127/128/129, 1000, 100000 bytes) and stdin/file modes; no SHA-224/384, BLAKE, HMAC or signing. Check-file parsing accepts `<hex>  file`, `<hex> *file` and tolerant whitespace; BSD-style tags (`MD5 (file) = ...`) and escaped filenames are not supported. `--status` suppresses status output; report summaries on mismatch differ in wording from some coreutils versions while exit codes/output lines match our tests.
- **Dumps:** `od` has no floating-point, named-character (`-a`) or custom `-w` significance beyond line width; partial word/byte formatting follows little-endian reference tests. `hexdump` has no custom `-e`/`-f` formats, `-d`/`-o` formats, or multiple-file format strings. `xxd` has no bits mode (`-b`), C include output (`-i`), EBCDIC, or colored/autoskip options beyond the listed normal/plain/reverse modes; `xxd -r` normal format accepts our dump and system `xxd` dumps.
- **Expressions:** `expr` lacks regexp `:`/`match`; `test` `-v` consults the process environment (not shell variables) and `-R` is a stub; there is no `[[ ... ]]` syntax (not a shell).
- **Path/date:** `realpath`/`readlink` use a 40-symlink loop cap and 8 KiB output buffer; very long paths (>~8 KiB) error with ENAMETOOLONG. Native Windows canonicalization supports `X:/...` and `X:\...` drive roots and returns forward-slash drive paths; `realpath` on `F:/...` verified. `date -d` covers the formats listed above, not general natural-language dates/timezones (e.g., `TZ=...` conversion beyond `-u`, `%N` nanoseconds, `--iso-8601`, `--set`); `%s` and UTC `%Z` are expanded by us.
- **Native Windows emulation:** BP maps the filesystem to `/c/...`/drive paths; POSIX mode bits/ownership are not persisted on NTFS (chmod/chown succeed but WSL-side stat reports drvfs defaults), `getcwd` returns `F:/...`, `uname -s` is `Windows`, and BP exposes a single user/group (uid/gid 1000). Symlinks/hardlinks created through BP appear as Windows reparse points; `F:/` root safety is enforced for `rm`. `env COMMAND` uses BP `execvp` with Windows-style executable paths/PATH (after `env -i`, a PATH must be supplied or use an absolute executable path).
- **File ops details:** `cp` preserves mode/mtime only with `-p`/`-a` (no ownership, ACLs, xattrs, sparse files); directory copy copies symlinks as symlinks inside trees; `mv` cross-filesystem fallback copies then deletes (no rollback on partial failure); `rm` offers no rollback/trash/`--no-preserve-root`; `chmod`/`chown -R` skip symlink entries during traversal; `mkfifo`/special files are not copied. `rm -i` reads responses from stdin; no other applet prompts except `cp`/`mv`/`ln` options shown.
- **Suite installer and aliases:** the repository root ships `install.ps1`/`install.sh`, `uninstall.ps1`/`uninstall.sh` and [`docs/INSTALL.md`](../docs/INSTALL.md). The Windows installer copies built apps into a private prefix, creates one `.cmd` wrapper per prettybox mode, Start Menu shortcuts and `env-pretty.ps1`/`env-pretty.sh` PATH profiles; the Linux/WSL installer copies built ELFs and creates relative mode symlinks. Per-app NEWS/tests directories and OS file-association registration remain backlog.

## Building

### Requirements

- Windows 10/11 x86_64 for the native console build (no WSL, X server or sysroot). For the Linux ELF: x86_64 Linux/WSL.
- AndoC: vendored Windows build at [`../vendor/andoc/`](../vendor/andoc/README.md), or a native `andoc` on `PATH` for `build.sh`/`-Target linux`; override with `-Andoc` or `ANDOC` / `PRETTYBOX_ANDOC`.
- `../searchpretty/src/search.c` and `search.h` must be present at build time (regex/glob matcher used by `grep`/`find` and `unzip` member globs).
- `../diffpretty/src/diff.c` and `diff.h` must be present at build time (line-diff engine used by `diff`).
- `../shrinkpretty/src/archive.c`, `deflate.c`, `archive.h` and `deflate.h` must be present at build time (archive/DEFLATE/gzip engine used by `gzip`/`gunzip`/`zcat`/`tar`/`zip`/`unzip`). All reused sources are Apache-2.0 code in this repository.
- A Linux sysroot only for `-Target linux` / `build.sh` (`.sysroot/`, `../.sysroot/`, `-Sysroot`, `ANDOC_SYSROOT`; `scripts/make-sysroot.sh` can create one in sibling projects).
- No fonts or GUI libraries.

### Build scripts

```powershell
.\prettybox\build.ps1                 # (from repo root) or cd prettybox; .\build.ps1 -> prettybox.exe (console)
.\build.ps1 -Clean                    # remove build/ and old exe first
.\build.ps1 -Target linux             # optional Linux ELF -> prettybox
.\build.ps1 -Andoc C:\tools\andoc.exe -Sysroot C:\tools\sysroot -Target linux
```

`build.ps1` compiles all 18 `prettybox/src/*.c` files plus `../searchpretty/src/search.c`, `../diffpretty/src/diff.c`, `../shrinkpretty/src/archive.c`, `../shrinkpretty/src/deflate.c` and `../shared/prettycore/src/pc.c` in one native invocation: `--target=x86_64-windows-posix -O2 -std=c11 -I src -I ../searchpretty/src -I ../diffpretty/src -I ../shrinkpretty/src -I ../shared/prettycore/src <sources> -o prettybox.exe -lm` (console subsystem, no `-mwindows`, no BX/GUI). The Linux path compiles each unit separately with `--sysroot` and links `crt1.o crti.o <objects> libc.so.6 libm.so.6 crtn.o` using `-nostdlib`.

`build.sh` does the same from WSL/Linux (`./build.sh` -> Linux ELF via native `andoc` if present or PowerShell interop fallback to `build.ps1`; `./build.sh windows` cross-compiles `prettybox.exe`). `run.ps1` runs the native `prettybox.exe` forwarding all arguments (`.\run.ps1 wc -l file`); PowerShell's `$LASTEXITCODE` is returned. `run.sh` execs the Linux binary with all arguments.

Native build compiles **23 sources** (18 prettybox + searchpretty search.c + diffpretty diff.c + shrinkpretty archive.c/deflate.c + pc.c); sizes in the final checkout after adding awk: `prettybox.exe` 905,728 bytes, Linux ELF `prettybox` 664,144 bytes. `build/` intermediates, both binaries and `.sysroot/` are ignored by git.

## Project layout

```text
prettybox/
├── build.ps1 / build.sh         AndoC builds (native Windows console default; Linux ELF optional)
├── run.ps1 / run.sh             launch helpers forwarding arguments
├── src/
│   ├── pb.h                     shared applet table types, helpers, prototypes
│   ├── pb_main.c                multi-call dispatch, aliases, --list/--mode/help, main
│   ├── pb_util.c                xmalloc, stream reads, parsing, names, errors
│   ├── pb_text.c                echo, printf, true/false, yes, seq, sleep, tee, cat, wc
│   ├── pb_text2.c               head, tail, cut, tr
│   ├── pb_sort.c                sort, uniq, paste
│   ├── pb_sys.c                 env, printenv, mktemp, uname, id, whoami, date
│   ├── pb_fsutil.c              test/[, expr, basename, dirname, realpath/readlink/pwd + canonicalizer
│   ├── pb_fs.c                  chmod/chown/mkdir/rm/cp/mv/ln + shared mode parser
│   ├── pb_rel.c                 comm, join
│   ├── pb_codec.c               base64, base32
│   ├── pb_hash.c                MD5/SHA-1/SHA-256/SHA-512 + *sum applets
│   ├── pb_search.c              v2 grep, find and xargs (regex/glob via searchpretty)
│   ├── pb_v2fs.c                v2 cmp, diff, stat and du (line diff via diffpretty)
│   ├── pb_archive.c             v2 gzip/gunzip/zcat, tar, zip and unzip (archive/DEFLATE via shrinkpretty)
│   ├── pb_sed.c                 v2 sed stream editor (regex via searchpretty)
│   ├── pb_awk.c                 v2 awk interpreter (regex via searchpretty)
│   ├── pb_df.c                  v2 df filesystem usage (statvfs)
│   └── pb_dump.c                od, hexdump, xxd
├── LICENSE                      Apache License 2.0 plus AndoC credit
├── NOTICE                       attribution
└── README.md
```

The shared [`../shared/prettycore/src/pc.c`](../shared/prettycore/src/pc.c) provides `PcBuf` dynamic buffers, numeric parsing helpers and monotonic timing used by `pb_sys`/`pb_text`/`pb_codec`/`pb_dump`; no `prettyui` GUI modules, fonts, stb headers or X11 code are linked.

## Testing performed

All tests were run in this session after the final code changes:

- **Linux gcc build:** `prettybox/src` compiles cleanly under `gcc -std=c11 -O2 -Wall -Wextra` (the reused shrinkpretty `archive.c` emits two pre-existing `-Wformat-truncation` notes when linked with glibc's fortified headers; they are harmless path-length diagnostics outside prettybox code). The test suites total **740 checks**: the original 426 (test1: 178, test2: 135, test3: 113), plus **57** grep/find/xargs, **52** cmp/diff/stat/du, **66** archive, **66** sed/df and **73** awk checks — all with **0 failures**:
  - **Suite 1 (178 checks):** dispatch (`--version`, `--list` 66 sorted unique names, unknown rc 127, help, `--mode`, aliases `wc`/`prettywc`, missing `]` error), `echo`/`printf`, `true`/`false`, `yes`, `seq` (integer/decimal/negative/width/separator/format/errors), `sleep`, `tee` binary/files/append, `cat` numbering/squeeze/binary, `wc` files/stdin/multiple/widths, `head`/`tail` all common flags + multi-file headers + binary/large input, `cut` bytes/chars/fields/complement/output-delimiter/no-delimiter, `tr` translation/deletion/squeeze/classes/complement, `sort` all supported flags + keys + field separators + check mode + `-o`, `uniq` incl. field/char/width skipping, `paste` parallel/serial/multi-file/empty, `comm` all column suppressions, `join` matching/unpaired/logical/`-o`/`-e`/unsorted rejection, `base64`/`base32` encode/decode/roundtrips/wrap sizes/garbage/errors, and decode of reference-encoded data.
  - **Suite 2 (135 checks):** all four hash applets vs `hashlib` on boundary sizes, file/stdin/`-b`/`-c`/`--quiet`/`--status`/failure/malformed cases; `od` default/hex/char/unsigned/signed/octal/address radices/`-j`/`-N`/`-v`/odd lengths/duplicate blocks; `hexdump` canonical/word/bytes/limits/skip/duplicates; `xxd` normal/plain/limits/offset/columns/upper/grouping/reverse roundtrips/system-xxd compatibility; `test`/`[` expression matrix incl. file tests, parentheses, precedence and errors; `expr` arithmetic/comparison/boolean/functions/errors; `basename`/`dirname` paths and options; `realpath`/`readlink` modes across existing/missing/dangling/loops/`-q`/`-s`; `pwd` logical/`PWD` validation; `mktemp` file/dir/mode/uniqueness/suffix/X validation; `uname`, `id`, `whoami`; deterministic `date` formats/epoch/ISO/timezone/errors/now/yesterday; `env`/`printenv` controlled-environment and command-exec cases (including 127).
  - **Suite 3 (113 checks):** `chmod` octal/symbolic/clauses/recursive/invalid modes vs reference with tree snapshots; `chown` recursive/current-uid-gid/errors; `mkdir` basic/parents/modes/multiple/error continuation/verbose; `rm` files/empty dirs/recursive/symlinks/-f/-v/error cases and root/dot/`..` refusals (verified only on our binary—no destructive reference calls); `cp` file/new/overwrite/into-dir/multi/`-n`/`-p`/symlink/`-P`/`-r`/`-L`/`-a`/self-copy errors; `mv` rename/overwrite/into-dir/multi/`-n`/dirs/symlinks/errors and cross-device fallback when `/dev/shm` is a separate filesystem; `ln` hard/default-name/into-dir/force/recursive/multi/errors/symlink/dangling/inode equality.
  - **Suite 4 (57 checks):** `grep` exact-output comparisons against GNU grep (literals, `-n`, `-i`, `-v`, `-c`, `-l`, `-L`, `-q`, `-m`, `-o`, `-w`, `-x`, `-F`, `-E`, multiple `-e`, `-f`, stdin, `-h`/`-H`, recursive/`--include`/`--exclude`, error exits); `find` sorted comparisons (`-name`, `-iname`, `-type`, `-maxdepth`, `-mindepth`, `-size`, `-path`, `-o`, `!`, parentheses, `-print`, `-print0`); `xargs` parity (`-n1`/`-n2`, default echo, quotes, `-0`, `-I`, `-r`, child failure, missing command, `-t`).
  - **Suite 5 (52 checks):** `cmp` parity with GNU cmp (same/differ, `-l` width/octal formatting, `-s`, EOF, `-i` and positional skips, missing rc2); `diff` parity with GNU diff (normal change/add/delete/no-newline, unified bodies for change/add/delete/far hunks/merged hunks/`-U 0`/`-U 1`, identical, `-q`, binary, `-w`, missing rc2); `stat` `-c`/`--printf` formats against GNU (regular/empty/directory/symlink, `-L`, `%N` link targets, missing rc1); `du` parity with GNU (`-b -a`, `-b -s`, `-b -c`, `-d 1`, multiple paths, default blocks, `-h`, `-a`, missing rc1).
  - **Suite 6 (66 checks):** `gzip`/`gunzip`/`zcat` round-trips against Python `gzip` (file `-c`, stdin/stdout, in-place compress/decompress, `-k`/`-f`/`-t`, overwrite refusal, corrupt input, `.tgz`→`.tar`, concatenated members, multiple `-c`, missing file); `tar` create/list/extract for `.tar`, `.tar.gz` and old-style/long options, Python tarfile read/write compatibility, GNU-tar-created archives, unicode names and binary content, verbose listing, error cases and traversal-safe extraction; `zip`/`unzip` interoperability with Python `zipfile` (store and deflate, directories, binary/unicode names, `-l`, quiet extraction, member globs, overwrite, own-archive roundtrip, errors, traversal-safe extraction).
  - **Suite 7 (66 checks):** `sed` exact-output/exit comparisons with GNU sed (**58 checks**: first/global/case-insensitive/`-E`/`-r` substitutions, multiple `-e`, `p` flag with/without `-n`, `p`/`d`/`q`/`=` commands, line/regex/range/`$`/negation addresses, ampersand and escape replacements, stdin, multiple files continuous and `-s`, empty file, missing final newline preservation, comments/newlines, `-f` script files, `-i`/`-i.bak` in-place parity, unsupported-feature and error cases); `df` (**8 checks**: numeric 1K columns vs GNU df for `/tmp` and `/dev/shm`, `-h` header/row shape, multiple paths, no-operand current filesystem, missing path error, help and `--list`).
  - **Suite 8 (73 checks):** `awk` exact-output/exit comparisons with GNU awk 5.3.2 (**73 checks**: BEGIN/END, pattern/action/regex/range rules, fields and `$0`/field/NF assignment rebuilding, arithmetic/precedence/inc-dec, concatenation/comparisons/logic/ternary, if/else, while/for/continue/break, associative arrays/in/for-in/delete/length, split default/custom/regex FS, substr/index/toupper/tolower, sub/gsub/ampersand/targets, match/RSTART/RLENGTH, printf/sprintf formats, math builtins, next, exit status + END, multiple files NR/FNR/FILENAME, -v/-F/-f and comments/newlines, plus error cases).
- **ASan/UBSan:** the same **740 checks** (426 original + 57 search + 52 v2fs + 66 archive + 58 sed + 8 df + 73 awk) ran against an `-O1 -g -fsanitize=address,undefined` build (`detect_leaks=0`) with **0 failures and no sanitizer diagnostics**.
- **Native Windows `prettybox.exe` (AndoC 0.1.0, BP console, 905,728 bytes): 357 checks, 0 failures.** The original parity suite contributes **165 checks** (version/list with 66 modes/help/unknown rc 127/applet help; copied-exe aliases `prettywc.exe` and `wc.exe`; stdin parity with the Linux build for `echo`, `printf`, `seq`, `wc`, `head`, `tail`, `cut`, `tr`, `sort`, `uniq`, `paste`, `base64`, `base32`, `od`, `hexdump`, `xxd`, `test`, `expr`, `basename`, `dirname`; native file operations `cat`, `wc`, `head`/`tail` multi-header, hashes incl. `-b`/`-c`/failure/tamper, dumps, file tests, `mkdir -p`, `cp`, `mv`, `ln`, `readlink`, `realpath`, `chmod`, `chown`, `rm`, `mktemp`, `pwd`; deterministic `date`, `uname`, `id`, `whoami`, `env -i` plus running a Windows executable via `env`, `printenv`). Separate native suites add **25** `grep`/`find`/`xargs` checks, **27** `cmp`/`diff`/`stat`/`du` checks, **53** `gzip`/`gunzip`/`zcat`/`tar`/`zip`/`unzip` checks (gzip round-trips, tar/tar.gz creation+listing+extraction, ZIP create/extract with Python stdlib cross-checks, unicode/binary content, glob selection, error cases and unsafe-path skipping), **39** `sed`/`df` checks (GNU-style sed substitutions/addresses/in-place editing on native files, BP `statvfs` df shapes and error paths) and **48** `awk` checks (fields, rules, arithmetic, strings, arrays, builtins, printf, multiple files, field/NF mutation, `-F`/`-v`/`-f`, exit status and errors). All passed.
- **Linux ELF build:** `build.ps1 -Target linux` and `build.sh` both produce `prettybox` (664,144 bytes with the updated AndoC plus archive/sed/df/awk modes); `--version`, `--list`, stdin hashing, `echo`, grep/find/xargs, cmp/diff/stat/du/df, gzip/tar/zip, sed/awk applets and search/v2fs/archive/sed/df/awk tests were verified through the rebuilt ELF and `run.sh`.
- **Scripts:** `run.ps1 --version`/applet invocation and `run.sh` verified; `bash -n` clean for `build.sh`/`run.sh`. Full command reference and compatibility notes are above.

## License & third-party

Copyright 2026 balrogbob. Source, documentation and tests in this project are licensed under the **Apache License, Version 2.0** — see [`LICENSE`](LICENSE) and [`NOTICE`](NOTICE).

- The shared [`../shared/prettycore/src/pc.c`](../shared/prettycore/src/pc.c) and [`pc.h`](../shared/prettycore/src/pc.h) are balrogbob's Apache-2.0 code (growable buffers, parsing, UTF-8, timing) and are linked into prettybox.
- The multi-call dispatcher, every applet, the hash implementations (MD5/SHA-1/SHA-256/SHA-512), base64/base32 codecs, od/hexdump/xxd formatters, path canonicalizer, expression evaluator, file-operation engine, comparison/disk/archive/sed front ends, the awk lexer/parser/AST interpreter and tests are original Apache-2.0 code written for this project. `grep`/`find`/`sed`/`awk` link searchpretty's original Apache-2.0 regex/glob matcher (`../searchpretty/src/search.c`), `diff` links diffpretty's original Apache-2.0 line-diff engine (`../diffpretty/src/diff.c`), and `gzip`/`gunzip`/`zcat`/`tar`/`zip`/`unzip` link shrinkpretty's original Apache-2.0 archive and DEFLATE/gzip engine (`../shrinkpretty/src/archive.c`, `deflate.c`). No GNU coreutils, BusyBox, GNU awk/sed, third-party grep/regex library, diff library, zlib/tar/zip library, OpenSSL or GUI toolkit binaries/libraries are linked or invoked for applet behaviour (`xargs`/`env COMMAND` intentionally spawn the user-requested executable; archive applets never spawn external tools).
- **AndoC** ([github.com/balrogbob/AndoC](https://github.com/balrogbob/AndoC)) is the compiler, assembler and linker; prettysuite vendors a pinned AndoC 0.1.0 Windows build with BP/BX at [`../vendor/andoc/`](../vendor/andoc/README.md). It is distributed under the AndoC License, version 1.0 (source-available; see `vendor/andoc/LICENSE`), not under prettybox's Apache-2.0 license. prettybox is **Compiled with AndoC**, as required by that license's credit condition. The native console executable links the BP runtime; BX (X server) is not used by prettybox.
- No fonts are loaded or distributed. The test reference tools mentioned above (system coreutils/uutils, util-linux xxd/hexdump, Python hashlib/base64) are used only during testing and are not bundled or runtime dependencies.
