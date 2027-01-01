# Pretty Suite brand icons

Generated from the shared Pretty Suite brand tile definition by
[`scripts/gen-icons.py`](../scripts/gen-icons.py): a rounded orange gradient tile
(`#E06A3E` → `#C34A26`, matching the light-theme tile in
`shared/prettyui/src/pui.c`) with the app's white bold two-letter glyph from
prettyhub's catalog (`pb` for prettybox, `ph` for prettyhub).

- `icons/<app>.png` — 256×256 RGBA for WSL/Linux desktop entries and docs.
- `icons/<app>.ico` — multi-resolution Windows icon (16, 24, 32, 48, 64, 128,
  256 px) used by Start Menu shortcuts.

All twenty-two apps have both formats (44 files, 22 unique glyphs). Regenerate
with Pillow installed:

```powershell
python scripts/gen-icons.py
# optional: python scripts/gen-icons.py --out icons --font C:\Windows\Fonts\segoeuib.ttf
```

`install.ps1` copies `.ico` files for installed apps into
`<Prefix>\share\pretty-suite\icons` and uses them for shortcuts; `install.sh`
copies `.png` files and uses them in the `pretty-*.desktop` entries it writes.
Both are licensed with the suite under Apache-2.0 (see the root `NOTICE`).
