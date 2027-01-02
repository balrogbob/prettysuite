#!/usr/bin/env bash
# SPDX-License-Identifier: Apache-2.0
# Build a Debian amd64 package from already-built Linux ELF binaries.
set -euo pipefail

usage() {
    cat <<'EOF'
Usage: scripts/build-deb.sh [--version VERSION] [--out DIR] [--repo DIR]

Builds pretty-suite_<VERSION>_amd64.deb containing all 23 applications, the
prettybox alias symlinks, 21 GUI desktop entries and the generated PNG icons.
The per-app Linux executables must already exist (scripts/build-linux-native.sh).

Options:
  --version VERSION  Debian package version (default: 1.0.0)
  --out DIR          Output directory (default: <repo>/dist/deb)
  --repo DIR         Repository root (default: parent of this script's directory)
  -h, --help         Show this help
EOF
}

SCRIPT_REPO="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
REPO="$SCRIPT_REPO"
VERSION="1.0.0"
OUT=""
while [ $# -gt 0 ]; do
    case "$1" in
        --version) VERSION="${2:?--version requires a value}"; shift 2 ;;
        --version=*) VERSION="${1#*=}"; shift ;;
        --out) OUT="${2:?--out requires a directory}"; shift 2 ;;
        --out=*) OUT="${1#*=}"; shift ;;
        --repo) REPO="${2:?--repo requires a directory}"; shift 2 ;;
        --repo=*) REPO="${1#*=}"; shift ;;
        -h|--help) usage; exit 0 ;;
        *) echo "build-deb.sh: unknown option: $1" >&2; usage >&2; exit 2 ;;
    esac
done
REPO="$(cd "$REPO" && pwd)"
VERSION="${VERSION#v}"
if ! printf '%s' "$VERSION" | grep -Eq '^[0-9][A-Za-z0-9.+:~_-]*$'; then
    echo "build-deb.sh: invalid Debian version: $VERSION" >&2
    exit 2
fi
[ -n "$OUT" ] || OUT="$REPO/dist/deb"
OUT="$(mkdir -p "$OUT" && cd "$OUT" && pwd)"
command -v dpkg-deb >/dev/null 2>&1 || { echo "build-deb.sh: dpkg-deb is required" >&2; exit 1; }

APPS="bcpretty checksumpretty datepretty diffpretty docpretty dupretty editpretty filepretty hexpretty jsonpretty logpretty mdpretty netpretty paintpretty prettybox prettyhub searchpretty sedpretty shrinkpretty slidepretty tablepretty toppretty shellpretty"
GUI_APPS="mdpretty editpretty shrinkpretty paintpretty filepretty diffpretty hexpretty searchpretty dupretty tablepretty checksumpretty logpretty toppretty sedpretty jsonpretty datepretty bcpretty netpretty docpretty slidepretty prettyhub"

STAGE="$(mktemp -d "${TMPDIR:-/tmp}/pretty-suite-deb.XXXXXX")"
trap 'rm -rf "$STAGE"' EXIT
PKG="$STAGE/pretty-suite_${VERSION}_amd64"
mkdir -p "$PKG/DEBIAN" "$PKG/usr/bin" "$PKG/usr/lib/pretty-suite/aliases" \
    "$PKG/usr/share/icons/hicolor/256x256/apps" "$PKG/usr/share/applications" \
    "$PKG/usr/share/doc/pretty-suite/apps"

for app in $APPS; do
    bin="$REPO/$app/$app"
    if [ ! -x "$bin" ] || [ -d "$bin" ]; then
        echo "build-deb.sh: missing Linux executable $app/$app (run scripts/build-linux-native.sh)" >&2
        exit 1
    fi
    install -m 0755 "$bin" "$PKG/usr/bin/$app"
done

# Prettybox mode aliases live in a private libexec directory so the package
# never shadows coreutils on PATH. Add that directory to PATH to use them.
idx=0
while IFS= read -r mode; do
    mode="${mode//$'\r'/}"
    [ -n "$mode" ] || continue
    ln -s ../../../bin/prettybox "$PKG/usr/lib/pretty-suite/aliases/$mode"
    idx=$((idx + 1))
done < <("$REPO/prettybox/prettybox" --list)
if [ "$idx" -eq 0 ]; then
    echo "build-deb.sh: prettybox --list returned no modes" >&2
    exit 1
fi

desktop_meta() {
    case "$1" in
        mdpretty) printf '%s\t%s\t%s\n' "mdpretty" "Markdown viewer with themes, TOC, images and syntax-highlighted code." 1 ;;
        editpretty) printf '%s\t%s\t%s\n' "editpretty" "Small code editor with syntax highlighting, undo, AndoC compile and Markdown preview." 1 ;;
        shrinkpretty) printf '%s\t%s\t%s\n' "shrinkpretty" "Browse, extract and create ZIP/TAR/GZ archives with preview." 1 ;;
        paintpretty) printf '%s\t%s\t%s\n' "paintpretty" "Paint program with tools, undo, PNG/GIF export and animated GIF support." 1 ;;
        filepretty) printf '%s\t%s\t%s\n' "filepretty" "Two-pane file manager: browse, preview, copy, move, rename and delete." 0 ;;
        diffpretty) printf '%s\t%s\t%s\n' "diffpretty" "Side-by-side or unified file diff and folder comparison with merge." 0 ;;
        hexpretty) printf '%s\t%s\t%s\n' "hexpretty" "Hex/ASCII viewer and editor with editing, search, annotations and patching." 1 ;;
        searchpretty) printf '%s\t%s\t%s\n' "searchpretty" "Text, glob and regex search with size/date filters and preview." 0 ;;
        dupretty) printf '%s\t%s\t%s\n' "dupretty" "Disk-usage treemap, sunburst, largest files and safe delete." 0 ;;
        tablepretty) printf '%s\t%s\t%s\n' "tablepretty" "CSV/TSV tables plus editable spreadsheet workbook with formulas and .xlsx import/export." 1 ;;
        checksumpretty) printf '%s\t%s\t%s\n' "checksumpretty" "MD5/SHA hashing for files and folders with manifest verify/write." 1 ;;
        logpretty) printf '%s\t%s\t%s\n' "logpretty" "Live log tail/filter with severity colors, follow and Inspector." 1 ;;
        toppretty) printf '%s\t%s\t%s\n' "toppretty" "Process/system overview with CPU/memory sorting, tree and signals." 0 ;;
        sedpretty) printf '%s\t%s\t%s\n' "sedpretty" "Dry-run find/replace and bulk rename with preview, apply and undo." 1 ;;
        jsonpretty) printf '%s\t%s\t%s\n' "jsonpretty" "JSON viewer, formatter, path query and structural diff." 1 ;;
        datepretty) printf '%s\t%s\t%s\n' "datepretty" "Calendar, date expression calculator and stopwatch." 0 ;;
        bcpretty) printf '%s\t%s\t%s\n' "bcpretty" "Expression calculator with units conversion, variables and history." 0 ;;
        netpretty) printf '%s\t%s\t%s\n' "netpretty" "Socket table viewer and plain-HTTP header/response inspector." 0 ;;
        docpretty) printf '%s\t%s\t%s\n' "docpretty" "Split Markdown document editor, rendered preview and HTML export." 1 ;;
        slidepretty) printf '%s\t%s\t%s\n' "slidepretty" "Markdown-slide editor, 16:9 presenter and HTML deck export." 1 ;;
        prettyhub) printf '%s\t%s\t%s\n' "prettyhub" "Pretty Suite app launcher and dashboard." 0 ;;
        *) printf '%s\t%s\t%s\n' "$1" "Pretty Suite application." 0 ;;
    esac
}

for app in $GUI_APPS; do
    meta="$(desktop_meta "$app")"
    IFS=$'\t' read -r dname dcomment dfilearg <<EOF
$meta
EOF
    icon="$REPO/icons/$app.png"
    if [ -f "$icon" ]; then
        install -m 0644 "$icon" "$PKG/usr/share/icons/hicolor/256x256/apps/pretty-suite-$app.png"
    fi
    exec_line="/usr/bin/$app"
    [ "$dfilearg" = "1" ] && exec_line="$exec_line %f"
    cat > "$PKG/usr/share/applications/pretty-$app.desktop" <<EOF
[Desktop Entry]
Type=Application
Version=1.0
Name=$dname
Comment=$dcomment
Exec=$exec_line
TryExec=/usr/bin/$app
Icon=pretty-suite-$app
Terminal=false
Categories=Utility;
StartupNotify=true
EOF
    chmod 0644 "$PKG/usr/share/applications/pretty-$app.desktop"
done

install -m 0644 "$REPO/README.md" "$PKG/usr/share/doc/pretty-suite/README.md"
install -m 0644 "$REPO/ROADMAP.md" "$PKG/usr/share/doc/pretty-suite/ROADMAP.md"
install -m 0644 "$REPO/docs/RELEASE.md" "$PKG/usr/share/doc/pretty-suite/RELEASE.md"
if [ -f "$REPO/docs/INSTALL.md" ]; then
    install -m 0644 "$REPO/docs/INSTALL.md" "$PKG/usr/share/doc/pretty-suite/INSTALL.md"
fi
install -m 0644 "$REPO/LICENSE" "$PKG/usr/share/doc/pretty-suite/copyright"
{
    printf '\n----------------------------------------------------------------------\n'
    printf 'Third-party notices (see /usr/share/doc/pretty-suite/NOTICE)\n\n'
    cat "$REPO/NOTICE"
} >> "$PKG/usr/share/doc/pretty-suite/copyright"
cp "$REPO/NOTICE" "$PKG/usr/share/doc/pretty-suite/NOTICE"
for app in $APPS; do
    if [ -f "$REPO/$app/README.md" ]; then
        mkdir -p "$PKG/usr/share/doc/pretty-suite/apps/$app"
        install -m 0644 "$REPO/$app/README.md" "$PKG/usr/share/doc/pretty-suite/apps/$app/README.md"
    fi
done

INSTALLED_KB="$(du -sk "$PKG" | cut -f1)"
cat > "$PKG/DEBIAN/control" <<EOF
Package: pretty-suite
Version: $VERSION
Architecture: amd64
Maintainer: Pretty Suite maintainers <balrogbob@users.noreply.github.com>
Installed-Size: $INSTALLED_KB
Depends: libc6 (>= 2.34)
Recommends: fonts-dejavu-core
Section: utils
Priority: optional
Homepage: https://github.com/balrogbob/prettysuite
Description: small, fast, pure-C desktop apps and a multi-call CLI toolbox
 Pretty Suite bundles 21 desktop applications with prettybox (a BusyBox-style
 multi-call toolbox with $idx modes) and shellpretty, a windowless shell for
 scripting and AI-agent workflows. GUI applications use a built-in software
 renderer over X11 (Windows uses the bundled BP/BX runtime); no GTK, Qt or
 third-party GUI toolkit is required.
 .
 Contents: bcpretty, checksumpretty, datepretty, diffpretty, docpretty,
 dupretty, editpretty, filepretty, hexpretty, jsonpretty, logpretty,
 mdpretty, netpretty, paintpretty, prettybox, prettyhub, searchpretty,
 sedpretty, shrinkpretty, slidepretty, tablepretty, toppretty, shellpretty.
EOF
chmod 0644 "$PKG/DEBIAN/control"
find "$PKG" -type d -exec chmod 0755 {} +

DEB="$OUT/pretty-suite_${VERSION}_amd64.deb"
dpkg-deb --build --root-owner-group "$PKG" "$DEB" >/dev/null
echo "built $DEB ($(stat -c%s "$DEB") bytes; $idx prettybox alias symlinks)"
