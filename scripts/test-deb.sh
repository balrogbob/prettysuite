#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Smoke-check a built pretty-suite Debian package without root.
set -euo pipefail
if [ $# -ne 1 ]; then
    echo "usage: scripts/test-deb.sh path/to/pretty-suite_<version>_amd64.deb" >&2
    exit 2
fi
DEB="$(cd "$(dirname "$1")" && pwd)/$(basename "$1")"
APPS="bcpretty checksumpretty datepretty diffpretty docpretty dupretty editpretty filepretty hexpretty jsonpretty logpretty mdpretty netpretty paintpretty prettybox prettyhub searchpretty sedpretty shellpretty shrinkpretty slidepretty tablepretty toppretty"
GUI_APPS="mdpretty editpretty shrinkpretty paintpretty filepretty diffpretty hexpretty searchpretty dupretty tablepretty checksumpretty logpretty toppretty sedpretty jsonpretty datepretty bcpretty netpretty docpretty slidepretty prettyhub"

INFO="$(dpkg-deb --info "$DEB")"
printf '%s\n' "$INFO" | grep -q '^ Package: pretty-suite$'
printf '%s\n' "$INFO" | grep -q '^ Architecture: amd64$'
printf '%s\n' "$INFO" | grep -q '^ Depends: libc6'

ROOT="$(mktemp -d "${TMPDIR:-/tmp}/pretty-suite-deb-check.XXXXXX")"
trap 'rm -rf "$ROOT"' EXIT
dpkg-deb -x "$DEB" "$ROOT"
for app in $APPS; do
    bin="$ROOT/usr/bin/$app"
    [ -x "$bin" ] || { echo "test-deb: missing executable /usr/bin/$app" >&2; exit 1; }
    mode="$(stat -c '%a' "$bin")"
    [ "$mode" = "755" ] || { echo "test-deb: /usr/bin/$app mode $mode, expected 755" >&2; exit 1; }
    out="$("$bin" --version 2>&1)"
    rc=$?
    # A few container-only legacy utilities print their package version; all
    # 23 should report rc0 and contain 1.0 (or prettysuite metadata).
    if [ "$rc" -ne 0 ] || ! printf '%s' "$out" | grep -q '1\.0'; then
        echo "test-deb: /usr/bin/$app --version failed: rc=$rc out=$out" >&2
        exit 1
    fi
done
desktop_count="$(find "$ROOT/usr/share/applications" -maxdepth 1 -name 'pretty-*.desktop' -type f | wc -l)"
[ "$desktop_count" -eq 21 ] || { echo "test-deb: desktop entries $desktop_count, expected 21" >&2; exit 1; }
icon_count="$(find "$ROOT/usr/share/icons/hicolor/256x256/apps" -maxdepth 1 -name 'pretty-suite-*.png' -type f | wc -l)"
[ "$icon_count" -eq 21 ] || { echo "test-deb: icons $icon_count, expected 21" >&2; exit 1; }
alias_count="$(find "$ROOT/usr/lib/pretty-suite/aliases" -maxdepth 1 -type l | wc -l)"
modes="$("$ROOT/usr/bin/prettybox" --list | sed '/^[[:space:]]*$/d' | wc -l)"
[ "$alias_count" -eq "$modes" ] || { echo "test-deb: aliases $alias_count, expected $modes" >&2; exit 1; }
[ -f "$ROOT/usr/share/doc/pretty-suite/copyright" ]
[ -f "$ROOT/usr/share/doc/pretty-suite/apps/shellpretty/README.md" ]
[ -f "$ROOT/usr/share/doc/pretty-suite/apps/mdpretty/README.md" ]
for app in $GUI_APPS; do
    entry="$ROOT/usr/share/applications/pretty-$app.desktop"
    [ -f "$entry" ] || { echo "test-deb: missing desktop entry $app" >&2; exit 1; }
    grep -q "^Exec=/usr/bin/$app" "$entry" || { echo "test-deb: bad Exec for $app" >&2; exit 1; }
    grep -q "^Icon=pretty-suite-$app$" "$entry" || { echo "test-deb: bad Icon for $app" >&2; exit 1; }
    [ -f "$ROOT/usr/share/icons/hicolor/256x256/apps/pretty-suite-$app.png" ] || { echo "test-deb: missing icon $app" >&2; exit 1; }
done
echo "DEB CHECK OK: 23 apps, 21 desktop entries, 21 icons, $alias_count alias symlinks, $(stat -c%s "$DEB") bytes"
