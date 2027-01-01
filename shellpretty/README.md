# shellpretty (early headless implementation)

Windowless Unix-style shell for AI-agent sandboxes and scripted use, implementing the core of GitHub issue #5. It never delegates to PowerShell, cmd.exe or file associations: it interprets its own bash-like subset, executes native executables resolved on `PATH` (`.exe` added), falls back to `prettybox` applets, and runs `#!/bin/sh`, `#!/bin/bash`, `#!/usr/bin/env bash` and `*.sh` files itself.

Build: `.\build.ps1 -Clean` (native Windows, AndoC BP console executable `shellpretty.exe`) or `./build.sh` (Linux/WSL, gcc/libc). There is no GUI and no `--console` distinction: both builds are windowless.

Usage: `shellpretty -c 'COMMANDS' [NAME [ARGS...]]`, `shellpretty FILE [ARGS...]`, `shellpretty -s [ARGS...]`, `--help`, `--version`.

**Status: early/incomplete (round 49 scaffold with working core).** Implemented: whole-script lexer/parser with line-numbered errors before execution; lists, pipelines, `&&`/`||`, `!`, subshells, groups, `if/elif/else/fi`, `for ... in`, `while`/`until`, `case`, functions/return, `[[ ]]` (==/!=/numeric/unary), quotes and backslashes, variables and parameter expansion (`:-`, `#`/`##`, `%`/`%%`, `/`, `//`, `:off:len`), `$?/$#/$@/$*/$0/$1..`, `$()`/backticks/`$((integer arithmetic))`, globs, redirections (`> >> < 2> 2>> 2>&1 >&2 &> <<< <<`), `/dev/null` emulated with pipes, builtins (`echo -n/-e`, `printf`, `cd`, `pwd`, `test`/`[`, `read -r`, `export`, `unset`, `set -e -u -x -o pipefail`, `shift`, `exit`, `eval`, `source`/`.`, `command -v`, `type`, `trap ... EXIT`, `break`, `continue`, `return`, `local`, `:`/`true`/`false`), native PATH/.exe resolution, prettybox applet fallback, in-process shell script files.

Known incomplete/pitfalls verified against the issue #5 list: `for` loop with pipeline/`tail` produced wrong last item in the first test; `printf | while read` produced no output; arithmetic `while [ ... ]; do n=$((n+1)); done` hangs (parameter/arithmetic offset bug under investigation); heredoc script-file test not yet reached/passed; hook/more advanced forms (arrays must error, `for ((;;))`, `select`, process substitution, `[[ < ]]`, trap details, CRLF specifics, byte-exact native stdio/path handling) need further implementation and tests. Issue #5 remains OPEN. Do not treat this scaffold as the finished issue deliverable.

Tests live outside the repo in `F:\paint-test\shellpretty_issue_test.py` (core checks derived from the issue); only a subset currently passes.
