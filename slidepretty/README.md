# slidepretty

**A small Markdown-slide presentation editor, 16:9 presenter and HTML/PowerPoint exporter.** It is part of [prettysuite](../README.md): pure C11 on the shared `prettyui`/`prettycore` stack, reusable mdpretty Markdown parsing/layout, docpretty's original Markdown-to-HTML converter and shrinkpretty's reusable in-memory ZIP/DEFLATE writer for `.pptx` packaging. No presentation/office suite, GUI toolkit, Markdown library, HTML library or ZIP library is linked.

![slidepretty editing a sample deck: slide list, 16:9 slide canvas, current-slide Markdown source and Inspector](docs/screenshot-slidepretty.png)

<p align="center"><em>Editing view: slide list with Add/Delete/Up/Down, a 16:9 slide rendered by mdpretty's layout engine, the current slide's Markdown source with line numbers/caret/selection, and an Inspector with deck/slide stats, overflow warnings, shortcuts and format notes.</em></p>

![slidepretty presentation mode showing the same slide large](docs/screenshot-slidepretty-present.png)

<p align="center"><em>Presentation mode (F5): the selected slide fills the content area; arrows, space, PageUp/PageDown, Home/End and clicks on the left/right half navigate; Esc returns to editing. PUI's topbar/status chrome stays visible; the exported HTML deck supports browser fullscreen.</em></p>

## Highlights

- **Markdown-slide deck model.** A deck is plain Markdown split into slides by lines containing only `---` (spaces/tabs and CRLF tolerated). The first non-empty line of each slide gives its list title (heading/list/quote markers stripped, simple emphasis markers removed, code fences shown as "Code block"), falling back to "Slide N". Deck/format engine supports split, join, set/add/delete/move slides, 500-slide and 2 MiB limits, title extraction, and a standalone presentation HTML export.
- **Slide list and slide operations.** Sidebar rows show slide number and title; click to select. **Add** inserts an empty slide after the current one (Ctrl+Enter), **Delete** removes the current slide (Ctrl+Shift+D; the only slide cannot be deleted), **Up**/**Down** reorder (Ctrl+Up/Down), and Ctrl+PageUp/PageDown select the previous/next slide. The list scrolls with the wheel and keeps the selection visible. Adding, deleting and reordering mark the deck dirty; deck serialization is compared against the saved baseline so the title `*` and dirty guards reflect the real state.
- **16:9 slide canvas using mdpretty.** The current slide is parsed with `md_parse` and laid out with `layout_build` from [`../mdpretty/src/`](../mdpretty/src/), so slides support headings, paragraphs, **bold**, *italic*, ~~strike~~, `inline code`, links, images (relative to the deck file), bullet/ordered/task lists, blockquotes, fenced code blocks, pipe tables with alignment and horizontal rules. The canvas has basic theme decorations (accent pill and soft corner circles), a paper card with shadow, and clips content to the slide; when the layout is taller than the 16:9 rectangle the header and Inspector show an **overflow** warning.
- **Current-slide Markdown editor.** Reuses docpretty's document engine for the slide source: UTF-8-aware editing, line numbers, cursor, horizontal follow, mouse click/drag selection, Shift+arrow/Home/End selection, Ctrl+A, clipboard cut/copy/paste, Tab = two spaces, Enter, Backspace/Delete, Ctrl+Home/End, Ctrl+Left/Right word movement, PageUp/PageDown, and coalesced snapshot undo/redo (Ctrl+Z; Ctrl+Y / Ctrl+Shift+Z) for the current slide. Changing slides syncs the editor back into the deck; undo history is per slide and resets on a slide switch.
- **Presentation mode.** F5 toggles; the slide is fitted to 16:9 in the content area. Navigation: Right/Down/Space/PageDown next, Left/Up/PageUp previous, Home/End first/last, Esc exits. Clicking the left or right half of the slide navigates; wheel over the presentation also navigates. Save/Open/Export/Quit shortcuts still work. PUI chrome remains; the exported HTML deck provides browser fullscreen.
- **Standalone HTML export.** **Export** / Ctrl+E prompts for an output path (`.html` next to the current deck, or `slides.html`) and writes one 16:9 `<section>` per slide using docpretty's Markdown-to-HTML fragments. The page includes all CSS inline, an arrow/space/PageUp/PageDown/Home/End keyboard handler, prev/next buttons, a slide counter, a **Fullscreen** button/F key, a fit-to-viewport transform, and print styles that show every slide. Headless `--html FILE` prints the same deck to stdout.
- **PowerPoint `.pptx` export (v2).** In the Export prompt, a path ending in `.pptx` (or headless `--pptx FILE`) writes a real Office Open XML PresentationML package via shrinkpretty's `archive_zip_pack`: `[Content_Types].xml`, root/document relationships, `ppt/presentation.xml` with 16:9 `sldSz` (12192000×6858000) and slide-id list, `ppt/theme/theme1.xml`, slide master, blank slide layout, per-slide `slideN.xml` + rels, core/app properties and a deterministic manifest. Each slide becomes two text boxes: a **Title** box (first-line title from the deck, large bold Georgia, 32/28/24pt by length) and a **Content** box (remaining Markdown blocks; first heading/paragraph used as title is omitted). Body content maps to DrawingML paragraphs/runs: headings (26/24/22/20pt bold), paragraphs, bold/italic/strike/inline-code runs (Consolas for code), link text + URL suffix in accent color/underline, nested bullet/ordered/task list markers with indentation and checked/unchecked boxes, italic blockquotes with a quote glyph, shaded code blocks as per-line Consolas 14pt paragraphs, horizontal-rule glyph lines, and table rows as pipe-separated bold-header text lines. Images export as italic `[image: alt]` placeholders (not embedded). XML text/attributes are escaped (Unicode and `<>&` round-trip); ZIP content is deterministic byte-for-byte. `deck_export_pptx` exposes the writer; the package opens in PowerPoint-compatible readers (verified with python-pptx). Import of existing `.pptx` decks remains backlog.
- **Files and guards.** Open via the shared file picker (`.md`, `.markdown`, `.txt`, `.slides`; starts next to the current deck); Save with Ctrl+S (prompt for a path when untitled); Save As via Ctrl+Shift+S prompt; New Ctrl+N; Export Ctrl+E. Writes use `pc_write_file_atomic`. Open/Close/Quit/New while dirty confirm with a "Discard" danger action; cancelling keeps the deck. Read/write/export failures show in the status bar; an unreadable initial input leaves an empty Untitled deck with the error status.
- **Inspector and shared shell.** Topbar **Open**, **Save** (primary), **Export**; brand `sp`, chip `sl`, theme toggle F2/Ctrl+T. Inspector shows deck path/state/counts, current slide title/word/byte counts, fit/overflow state, editing vs presentation mode, theme and shortcut + deck-format reference. The editor pane header shows line count; the canvas header shows `slide / total` (plus `overflow` when clipping).

## Quick start

```powershell
cd prettysuite\slidepretty
.\build.ps1 -Clean                         # native Windows -> .\slidepretty.exe
.\run.ps1 -File examples\sample.md
.\run.ps1 -Present -File examples\sample.md
.\run.ps1 -Theme dark -File examples\sample.md
.\slidepretty.exe --html examples\sample.md > slides.html
.\slidepretty.exe --present --render shot.png examples\sample.md
```

Linux/WSL:

```bash
cd prettysuite/slidepretty
./build.sh
./run.sh examples/sample.md
./run.sh --present examples/sample.md
./slidepretty --html examples/sample.md > slides.html
./slidepretty --present --render shot.png examples/sample.md
```

`examples/sample.md` demonstrates four slides: title slide, bullets/quote, a relative image, and a table + fenced code block. Slides are separated by `---` lines.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64; self-contained apart from Windows system DLLs (BP/BX linked into `slidepretty.exe`). No WSL or external X server. `-Console` builds a debug console variant.
- **Linux/WSL:** x86_64 with X11/WSLg for the GUI; ELF links `libc.so.6`/`libm.so.6` via the prepared sysroot. Builds reuse `../mdpretty/src/md.c`, `layout.c` and `../docpretty/src/doc.c`; those source trees must be present at build time.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` (Linux) or Segoe UI/Consolas/Georgia then Arial/Courier/Times (Windows).
- **AndoC:** pinned at [`../vendor/andoc/`](../vendor/andoc/README.md). Override with `-Andoc` or `SLIDEPRETTY_ANDOC` / `PRETTY_ANDOC` / `ANDOC`; Linux target needs `../.sysroot/` or `-Sysroot`.

## Command line

```text
slidepretty [options] [FILE]      GUI; FILE is an optional Markdown-slide deck
slidepretty --html FILE           headless Markdown-slide deck -> complete HTML on stdout
slidepretty --pptx FILE           headless Markdown-slide deck -> binary .pptx on stdout
```

| Option | Meaning |
| :--- | :--- |
| `--present` | start in presentation mode |
| `--theme light\|dark` | GUI theme (default light) |
| `--width N`, `--height N` | window/render size (default 1280×860, minimum 1024×700) |
| `--render OUT.png` | render the current GUI/presentation state offscreen and exit |
| `--html FILE` | headless: read FILE (max 2 MiB), print presentation HTML; cannot be combined with an input file, `--render`, `--present` or `--pptx` |
| `--pptx FILE` | headless: read FILE (max 2 MiB), print a binary PowerPoint `.pptx` PresentationML package to stdout; same conflicts as `--html` |
| `--version`, `--help` | version / usage, deck format, shortcuts and v1 limits |

`--option=value` is accepted for value options. Usage errors (unknown options, missing values, bad theme, out-of-range size, multiple inputs, `--html`/`--pptx` with input/`--render`/`--present`/each other) exit 2; headless read/split/export errors exit 1. GUI read failures are shown in the status bar and still allow interaction/rendering; `--render` returns 0 unless the PNG cannot be written.

### Deck format and behavior

- **Separator:** a line containing only `---` after trimming spaces/tabs and a trailing CR. `---` inside a slide cannot be a horizontal rule; use `***` or `___` for a rule inside a slide. Slides may be empty; an input with only separators yields corresponding empty slides.
- **Slide content:** Markdown handled by mdpretty's parser/layout: ATX headings, paragraphs, soft/hard breaks, emphasis/strong/strike, inline/fenced/indented code, quotes, bullet/ordered/task lists, tables with alignment, links/autolinks, images, horizontal rules and optional front-matter metadata. Relative image paths resolve from the deck file's directory in preview and stay relative in exported HTML (relative to wherever the HTML is opened).
- **Save format:** slides are joined with a `---` line; a newline is ensured before separators and after non-empty slides lacking one. Opening a deck normalizes CRLF in lines and uses that joined text as the saved baseline; saving writes the canonical joined text atomically.
- **Titles:** only used for the slide list/Inspector; they do not change slide content. The first non-empty line is used; marker stripping is deliberately simple (no full Markdown inline renderer).
- **Not in this v1/v2-export:** `.pptx` import (PPTX export is implemented as title/content text slides with the Markdown formatting subset above; tables become pipe-text rows and images become alt-text placeholders, not embedded pictures), direct slide-object manipulation/dragging, arbitrary shapes beyond the built-in accent decorations, transition/animation authoring, speaker notes, slide templates/themes beyond the app light/dark theme, per-slide undo history across slide switches, deck-level undo for add/delete/move, and OS-level borderless fullscreen inside the GUI (use the exported HTML deck's fullscreen, or F5's content-area presentation). These remain roadmap items.

## Layout and building

```text
slidepretty/
├── src/
│   ├── deck.h/.c    Markdown-slide splitter/joiner, slide array with add/
│   │                delete/move/set, title extraction, HTML/CSS/JS
│   │                presentation export using docpretty fragments
│   ├── pptx.c       Markdown AST -> PresentationML .pptx package (theme,
│   │                master/layout, per-slide Title/Content text boxes + runs,
│   │                ZIP via shrinkpretty archive_zip_pack)
│   ├── app.h/.c     state, layout, PUI callbacks, slide list/operations,
│   │                current-slide Doc editor, presentation navigation,
│   │                slide add/delete/move, file open/save/save-as/export,
│   │                dirty guards, headless --html/--pptx and GUI CLI
│   └── draw.c       slide sidebar + Add/Delete/Up/Down buttons, 16:9 slide
│                    canvas (mdpretty display-list ops + accent shapes),
│                    current-slide editor, Inspector, presentation view
├── examples/sample.md
├── docs/screenshot-slidepretty.png, screenshot-slidepretty-present.png
├── build.ps1, build.sh, run.ps1, run.sh
├── README.md, NOTICE, LICENSE
```

The native build compiles 15 sources: `deck`, `pptx`, `app`, `draw`, docpretty's `doc`, mdpretty's `md`/`layout`, shrinkpretty's `archive`/`deflate`, `pc`, and the five shared prettyui units (`font`, `gfx`, `x11`, `pui`, `pui_modal`). `layout.c` supplies stb_image for preview images; `pui.c` supplies stb_image_write; `pptx.c` is slidepretty's original PresentationML writer reusing shrinkpretty's Apache-2.0 ZIP/DEFLATE code. `build.sh` links the same units for Linux and can invoke `build.ps1` through PowerShell when no native `andoc` is on PATH.

### Verification performed

Test sources live outside the repo in the suite's `paint-test/` scratch directory:

| Suite | Checks | Result |
| :--- | :---: | :--- |
| Deck engine C test (gcc `-Wall -Wextra`; split/join roundtrip, empty/separator/CRLF/padded separator cases, title extraction, set/add/delete/move bounds, 500-slide limit, reusable docpretty fragment, HTML export title/sections/fragments/escaping/counter/script/print styles) | 51 | Pass |
| Engine under ASan/UBSan + LeakSanitizer | 51 | Pass, no findings/leaks |
| Native Windows engine harness (AndoC, same deck test) | 51 | Pass |
| Synthetic X11 GUI flow on WSLg (initial copy; sidebar click slide 3/1; Ctrl+PageDown; F5 presentation Right then exit; Ctrl+Up reorder + Ctrl+S verified on disk; Ctrl+Enter add slide with dirty `*`, save and file check; Ctrl+Shift+D delete and file check; Ctrl+E HTML export to derived path with section count; Ctrl+Shift+S prompt cancel; Ctrl+O picker cancel; Ctrl+N dirty guard cancel; save after cancel; Ctrl+Q) | 15 | Pass on dev gcc, built Linux ELF and ASan/UBSan |
| Native CLI/render/window suite (version/help; headless --html 4-slide sample including title/heading/image/counter/script; missing file exit 1; usage/conflict/exit-2 cases; edit/presentation/dark/minimum/empty/missing-input/image-slide/README renders; edit and presentation window launches) | 24 | Pass (re-run after PPTX build) |
| PPTX export suite on Linux ELF (custom 4-slide deck: ZIP magic/CRC/20 parts, every XML/rels well-formed, content types for presentation/master/layout/theme/each slide, rels targets, presentation 16:9 size and slide ids, core/app props, deterministic bytes; slide1 title/content split, Unicode, bold/italic/strike/Consolas/link-color runs; slide2 bullet/nested/task/ordered markers; slide3 quote/code/table lines and Consolas 14pt/shading-free code runs; slide4 XML-special title escape/round-trip; empty deck one valid slide; missing input/exit codes/conflicts/help; HTML regression) | 60 | Pass |
| PPTX exporter under gcc ASan/UBSan (custom deck; generated ZIP CRC and all XML parts re-parsed) | 1 run | Pass, no sanitizer findings |
| Native Windows PPTX suite using python-pptx (copied `slidepretty.exe --pptx`: binary stdout, ZIP CRC, byte-identical to Linux ELF output; python-pptx opens 4 slides at 12192000×6858000, Title+Content shapes each slide, core title/author, titles including `<>&`, bold/italic/Consolas runs and link URL text, Unicode, bullet/nested/task/ordered markers, quote/code/table text, deterministic output, empty deck one slide, missing/missing-value/extra/conflict exit codes, help, HTML regression) | 23 | Pass |
| Native GUI `--render` regression (markdown/image slides through native CLI suite) | 24-suite | Pass (see native CLI row) |

The deck engine test also verifies docpretty's reusable `doc_markdown_to_html_fragment` (without HTML wrapper). The GUI driver reads the actual X11 clipboard and verifies saved Markdown and exported HTML on disk; renders are pixel-readable in `docs/`. Sizes with the current PPTX-export build: native `slidepretty.exe` 1,624,064 bytes (~1.62 MB), Linux ELF 799,632 bytes (~800 KB) — includes mdpretty's parser/layout, docpretty's converter, shrinkpretty's ZIP/DEFLATE writer and the PresentationML exporter.

### License

Original slidepretty code is Apache-2.0 (see [`LICENSE`](LICENSE)); it reuses mdpretty's, docpretty's and shrinkpretty's Apache-2.0 code. See [`NOTICE`](NOTICE) for stb attribution and reused-engine notes.
