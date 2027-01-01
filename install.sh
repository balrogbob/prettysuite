#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Install the built Pretty Suite Linux/WSL binaries into a private prefix.
set -euo pipefail

usage() {
    cat <<'EOF'
Usage: ./install.sh [OPTIONS]
Install built Pretty Suite Linux/WSL executables, prettybox aliases and docs
into a private prefix. Only copies local files; never downloads or edits shell
startup files or system PATH.

Options:
  --prefix DIR     Installation directory (default: ~/.local/pretty-suite)
  --repo DIR       Repository root containing built <app>/<app> ELF binaries
                   (default: directory containing this script)
  --no-aliases     Do not create prettybox alias symlinks in <prefix>/aliases
  --no-docs        Do not copy README/LICENSE/NOTICE/docs/INSTALL.md
  -h, --help       Show this help

The installer writes env-pretty.sh in the prefix. Source it to put the private
aliases and apps first on PATH:  . "$PREFIX/env-pretty.sh"
Uninstall with ./uninstall.sh --prefix "$PREFIX" (leaves user settings files).
EOF
}

PREFIX="${HOME:-/tmp}/.local/pretty-suite"
REPO="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"
ALIASES=1
DOCS=1
while [ $# -gt 0 ]; do
    case "$1" in
        --prefix) PREFIX="${2:?--prefix requires a directory}"; shift 2 ;;
        --prefix=*) PREFIX="${1#*=}"; shift ;;
        --repo) REPO="${2:?--repo requires a directory}"; shift 2 ;;
        --repo=*) REPO="${1#*=}"; shift ;;
        --no-aliases) ALIASES=0; shift ;;
        --no-docs) DOCS=0; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "install.sh: unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done
if [ ! -d "$REPO" ]; then echo "install.sh: repo directory not found: $REPO" >&2; exit 1; fi
REPO="$(CDPATH= cd -- "$REPO" && pwd)"
PREFIX="$(mkdir -p -- "$PREFIX" && CDPATH= cd -- "$PREFIX" && pwd)"
APPS="bcpretty checksumpretty datepretty diffpretty docpretty dupretty editpretty filepretty hexpretty jsonpretty logpretty mdpretty netpretty paintpretty prettybox prettyhub searchpretty sedpretty shrinkpretty slidepretty tablepretty toppretty"
mkdir -p -- "$PREFIX/bin" "$PREFIX/aliases" "$PREFIX/share/pretty-suite"
MANIFEST="$PREFIX/installed-files.txt"
TMP_MANIFEST="$PREFIX/.installed-files.tmp"
: > "$TMP_MANIFEST"
add_installed() { printf '%s\n' "$1" >> "$TMP_MANIFEST"; }

copied=0
for app in $APPS; do
    src="$REPO/$app/$app"
    if [ ! -f "$src" ]; then
        echo "skip missing built executable: $app/$app (build it first: (cd $app && ./build.sh))" >&2
        continue
    fi
    cp -f -- "$src" "$PREFIX/bin/$app"
    chmod 755 -- "$PREFIX/bin/$app" 2>/dev/null || true
    add_installed "bin/$app"
    copied=$((copied + 1))
done
if [ "$copied" -eq 0 ]; then
    echo "install.sh: no built Pretty Suite executables found under $REPO" >&2
    rm -f -- "$TMP_MANIFEST"
    exit 1
fi
if [ "$DOCS" -eq 1 ]; then
    for name in README.md LICENSE NOTICE; do
        if [ -f "$REPO/$name" ]; then
            cp -f -- "$REPO/$name" "$PREFIX/share/pretty-suite/$name"
            add_installed "share/pretty-suite/$name"
        fi
    done
    if [ -f "$REPO/docs/INSTALL.md" ]; then
        cp -f -- "$REPO/docs/INSTALL.md" "$PREFIX/share/pretty-suite/INSTALL.md"
        add_installed "share/pretty-suite/INSTALL.md"
    fi
fi
if [ "$ALIASES" -eq 1 ]; then
    if [ -x "$PREFIX/bin/prettybox" ]; then
        modes="$("$PREFIX/bin/prettybox" --list)"
        if [ -z "$modes" ]; then echo "install.sh: prettybox --list returned no modes" >&2; exit 1; fi
        while IFS= read -r mode; do
            [ -n "$mode" ] || continue
            case "$mode" in
                *[!A-Za-z0-9_\[\]-]*) echo "skip unusual mode name: $mode" >&2; continue ;;
            esac
            ln -sfn ../bin/prettybox "$PREFIX/aliases/$mode"
            add_installed "aliases/$mode"
        done <<EOF
$modes
EOF
    else
        echo "prettybox was not built; skipping alias symlinks" >&2
    fi
fi
# env-pretty.sh uses an absolute, shell-quoted prefix so it works when sourced.
quoted="$(printf '%q' "$PREFIX")"
cat > "$PREFIX/env-pretty.sh" <<EOF
# Pretty Suite private PATH profile. Source this file: . "$PREFIX/env-pretty.sh"
_pretty_home=$quoted
case ":\$PATH:" in
  *":\$_pretty_home/aliases:"*) ;;
  *) PATH="\$_pretty_home/aliases:\$_pretty_home/bin:\$PATH" ;;
esac
export PATH
unset _pretty_home
EOF
add_installed "env-pretty.sh"
mv -f -- "$TMP_MANIFEST" "$MANIFEST"
echo "Installed $copied Pretty Suite app(s) into $PREFIX"
echo "  apps:    $PREFIX/bin"
echo "  aliases: $PREFIX/aliases (prepend both to PATH with: . \"$PREFIX/env-pretty.sh\")"
echo "  docs:    $PREFIX/share/pretty-suite"
echo "Update by re-running install.sh after rebuilding; uninstall with ./uninstall.sh --prefix \"$PREFIX\"."
