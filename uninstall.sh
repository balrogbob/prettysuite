#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Remove files installed by install.sh; never delete user settings/documents.
set -euo pipefail

usage() {
    cat <<'EOF'
Usage: ./uninstall.sh [--prefix DIR] [--dry-run]
Remove only files listed in <prefix>/installed-files.txt (plus prettybox alias
symlinks). Non-installer files such as settings, recent lists or documents are
left untouched. Empty installer directories are removed when possible.
EOF
}

PREFIX="${HOME:-/tmp}/.local/pretty-suite"
DRY=0
while [ $# -gt 0 ]; do
    case "$1" in
        --prefix) PREFIX="${2:?--prefix requires a directory}"; shift 2 ;;
        --prefix=*) PREFIX="${1#*=}"; shift ;;
        --dry-run) DRY=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "uninstall.sh: unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done
if [ ! -d "$PREFIX" ]; then echo "uninstall.sh: prefix not found: $PREFIX" >&2; exit 1; fi
PREFIX="$(CDPATH= cd -- "$PREFIX" && pwd | sed 's:/*$::')"
[ -n "$PREFIX" ] || { echo "uninstall.sh: refusing to use filesystem root as prefix" >&2; exit 1; }
MANIFEST="$PREFIX/installed-files.txt"
if [ ! -f "$MANIFEST" ]; then
    echo "uninstall.sh: no installer manifest at $MANIFEST; refusing to guess which files to remove" >&2
    exit 1
fi
removed=0
# Remove WSL/Linux desktop entries written by install.sh (only paths it listed,
# and only .desktop files). Unrelated desktop entries in the same directory are
# never touched.
DESKTOP_LIST="$PREFIX/desktop-entries.txt"
if [ -f "$DESKTOP_LIST" ]; then
    while IFS= read -r entry || [ -n "$entry" ]; do
        [ -n "$entry" ] || continue
        case "$entry" in
            *.desktop) ;;
            *) echo "skip non-desktop entry: $entry" >&2; continue ;;
        esac
        if [ -e "$entry" ] || [ -L "$entry" ]; then
            if [ "$DRY" -eq 1 ]; then
                echo "would remove desktop entry: $entry"
            else
                rm -f -- "$entry"
                removed=$((removed + 1))
            fi
        fi
    done < "$DESKTOP_LIST"
fi
while IFS= read -r rel || [ -n "$rel" ]; do
    [ -n "$rel" ] || continue
    case "$rel" in /*|*..*) echo "skip unsafe manifest entry: $rel" >&2; continue ;; esac
    full="$PREFIX/$rel"
    if [ -e "$full" ] || [ -L "$full" ]; then
        if [ "$DRY" -eq 1 ]; then
            echo "would remove: $full"
        else
            rm -f -- "$full"
            removed=$((removed + 1))
        fi
    fi
done < "$MANIFEST"
if [ "$DRY" -eq 1 ]; then echo "Dry run complete; no files were removed."; exit 0; fi
rm -f -- "$MANIFEST"
# rmdir only removes empty directories and never touches non-empty user data.
rmdir -- "$PREFIX/aliases" "$PREFIX/bin" 2>/dev/null || true
rmdir -- "$PREFIX/share/pretty-suite/icons" "$PREFIX/share/pretty-suite" "$PREFIX/share" 2>/dev/null || true
if rmdir -- "$PREFIX" 2>/dev/null; then :; else
    echo "Kept $PREFIX because it contains non-installer files (settings/documents preserved)."
fi
echo "Uninstalled Pretty Suite files from $PREFIX ($removed file(s) removed)."
