# slidepretty

**A small Markdown-slide presentation editor, 16:9 presenter and HTML/PowerPoint/PNG exporter.** It is part of [prettysuite](../README.md): pure C11 on the shared `prettyui`/`prettycore` stack, reusable mdpretty Markdown parsing/layout, docpretty's original Markdown-to-HTML converter and shrinkpretty's reusable in-memory ZIP/DEFLATE reader/writer for `.pptx` packaging and import. No presentation/office suite, GUI toolkit, Markdown library, HTML library or ZIP library is linked.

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
- **PowerPoint `.pptx` export (v2).** In the Export prompt, a path ending in `.pptx` (or headless `--pptx FILE`) writes a real Office Open XML PresentationML package via shrinkpretty's `archive_zip_pack`: `[Content_Types].xml`, root/document relationships, `ppt/presentation.xml` with 16:9 `sldSz` (12192000×6858000) and slide-id list, `ppt/theme/theme1.xml`, slide master, blank slide layout, per-slide `slideN.xml` + rels, core/app properties and a deterministic manifest. Each slide becomes two text boxes: a **Title** box (first-line title from the deck, large bold Georgia, 32/28/24pt by length) and a **Content** box (remaining Markdown blocks; first heading/paragraph used as title is omitted). Body content maps to DrawingML paragraphs/runs: headings (26/24/22/20pt bold), paragraphs, bold/italic/strike/inline-code runs (Consolas for code), link text + URL suffix in accent color/underline, nested bullet/ordered/task list markers with indentation and checked/unchecked boxes, italic blockquotes with a quote glyph, shaded code blocks as per-line Consolas 14pt paragraphs, horizontal-rule glyph lines, and table rows as pipe-separated bold-header text lines. Decodable local raster images (PNG, JPEG, GIF, BMP, TGA, PSD, HDR, PIC, PNM; `file://` and percent-encoded paths supported) are embedded as normalized RGBA PNG media parts `ppt/media/imageN.png` (deduplicated by image URL), with PNG declared in `[Content_Types].xml`, per-slide image relationships `rId2…` targeting `../media/imageN.png`, and real DrawingML `<p:pic>` shapes (`a:blip r:embed`, `a:xfrm` placement in a lower picture strip, `cNvPr descr` alt text). Embedded images are omitted from the body text; content text shrinks to leave the picture strip. Remote/data URLs, missing files and undecodable images remain italic `[image: alt]` placeholder text with no media part. XML text/attributes are escaped (Unicode and `<>&` round-trip); ZIP content is deterministic byte-for-byte. `deck_export_pptx_ex` accepts the base directory for relative image resolution (`deck_export_pptx` uses `.`); the package opens in PowerPoint-compatible readers (verified with python-pptx, which sees real PICTURE shapes and retrievable PNG blobs). Tables are still exported as pipe-separated bold-header text rows rather than native DrawingML tables.
- **PowerPoint `.pptx` import (v2).** Headless `--import-pptx FILE` prints a Markdown-slide deck; GUI Ctrl+O accepts `.pptx` in the file picker and loads it as an **unsaved** Markdown deck (the title is untitled/dirty, Ctrl+S prompts for a `.md` path). The importer opens the ZIP with shrinkpretty's `archive_open`/`archive_read_entry` (no extraction, macros or external relationships followed), parses package XML with an original bounded DOM parser, resolves `ppt/presentation.xml` `<p:sldIdLst>` slide order through `ppt/_rels/presentation.xml.rels`, and reads each slide part. For each slide it finds the title shape (title/center-title placeholder `p:ph type="title|ctrTitle"` or a shape named `Title`), emits `# Title`, then recovers body text from Content placeholders, other placeholders and text boxes: paragraphs; bold (`b`), italic (`i`), strike and `Consolas` code runs re-emitted as Markdown markers; quote glyph paragraphs as blockquotes; Consolas 14pt paragraphs grouped into fenced code blocks preserving indentation; literal bullet/ordered/task markers (`•`, `1.`, `☑`/`☐`) back to nested Markdown lists/tasks; horizontal-rule glyphs; large bold heading runs to ATX headings; pipe/Consecutive pipe-separated paragraphs (`"  |  "` cells) are reconstructed as Markdown pipe tables: multi-row tables get a header row, delimiter row and body rows; single bold-header rows become header-only tables. Embedded pictures (`p:pic` with `a:blip r:embed`) are resolved through the slide’s own relationships part (`ppt/slides/_rels/slideN.xml.rels`), decoded from the package media with stb_image and written beside the input PPTX as normalized RGBA PNGs named `<pptx-stem>-imageN.png` (deduplicated per media part; existing files overwritten); the Markdown links them as `![alt](<pptx-stem>-imageN.png)` in slide order using the shape’s `descr`/`name` alt text. Unsupported or undecodable pictures remain `[image: alt]` placeholders. Imported decks from GUI Ctrl+O remember the source directory as their image base until saved. XML entities and Unicode are decoded/escaped. This round-trips decks exported by `--pptx` including embedded pictures and pipe tables, and imports generic python-pptx picture shapes (title/content placeholders, nested paragraph levels, text boxes, blank layout and `add_picture` shapes). External hyperlinks are preserved as visible text (URL in parentheses for exported links), not converted to link relationships; charts/SmartArt/animations and native PowerPoint table shapes are not imported. `deck_import_pptx` exposes the importer. Malformed package XML (including malformed attribute values/names or truncated start tags in presentation, relationships, master or slide parts) is rejected cleanly: each element name is freed exactly once, so damaged packages return exit 4 with a parser-detail message instead of crashing, and no Markdown or image directory is produced.
- **Slide image export (`--export-images`, v2).** `slidepretty --export-images DIR FILE` (alias `--images DIR FILE`) renders every slide of `FILE` to **1280×720 RGBA PNG** images in `DIR`: `slide-01.png`, `slide-02.png`, … Zero-padded numbering is deterministic; missing output directories are created recursively and existing files are overwritten. Input can be a `.pptx` package (imported to Markdown then rendered), or a Markdown/plain-text slide deck (`.md`, `.markdown`, `.txt`, `.text`, `.log`, `.slides`, or other text-like file). Rendering is fully offscreen with no window/X server: each slide is parsed/layout-built at 1280px with mdpretty's layout engine and drawn on a clean 16:9 canvas (theme card background, soft corner accent circles, full layout ops including headings, emphasis, code panels, tables, quotes and relative images resolved from the input file's directory). `--theme dark` produces dark slide images. The command prints `exported N slide images (1280x720 PNG) to DIR` and creates/keeps no output directory when the input is rejected. Invalid/damaged/encrypted/unsupported inputs fail before any image is written, with the clear exit codes and messages below.
- **Files and guards.** Open via the shared file picker (`.md`, `.markdown`, `.txt`, `.slides`, plus `.pptx` for import; starts next to the current deck); Save with Ctrl+S (prompt for a path when untitled); Save As via Ctrl+Shift+S prompt; New Ctrl+N; Export Ctrl+E. Writes use `pc_write_file_atomic`. Open/Close/Quit/New while dirty confirm with a "Discard" danger action; cancelling keeps the deck. Read/write/export failures show in the status bar; an unreadable initial input leaves an empty Untitled deck with the error status.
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
slidepretty --import-pptx FILE    headless .pptx -> imported Markdown-slide deck on stdout
slidepretty --export-images DIR FILE  export every slide as 1280x720 PNG in DIR
```

| Option | Meaning |
| :--- | :--- |
| `--present` | start in presentation mode |
| `--theme light\|dark` | GUI theme (default light) |
| `--width N`, `--height N` | window/render size (default 1280×860, minimum 1024×700) |
| `--render OUT.png` | render the current GUI/presentation state offscreen and exit |
| `--html FILE` | headless: read FILE (max 2 MiB), print presentation HTML; cannot be combined with an input file, `--render`, `--present` or `--pptx` |
| `--pptx FILE` | headless: read FILE (max 2 MiB), print a binary PowerPoint `.pptx` PresentationML package to stdout; same conflicts as `--html` |
| `--import-pptx FILE` | headless: read a `.pptx` PowerPoint package and print the imported Markdown-slide deck to stdout (exit codes 1/3/4/5 for I/O/unsupported/damaged/encrypted); conflicts with other headless modes, an input file, `--render`, `--present` and `--export-images` |
| `--export-images DIR FILE` (alias `--images`) | headless: export every slide of FILE (`.pptx` or Markdown/plain-text deck) as 1280×720 RGBA PNGs `DIR/slide-01.png`, `slide-02.png`, …; `--theme dark` selects dark images; requires input FILE and conflicts with `--html`/`--pptx`/`--import-pptx`/`--render`/`--present` |
| `--version`, `--help` | version / usage, deck format, shortcuts, limits and error codes |

`--option=value` is accepted for value options. Usage errors (unknown options, missing values, bad theme, out-of-range size, multiple inputs, `--export-images` without input or output directory, headless modes combined with each other/input/`--render`/`--present`) exit 2. Headless read/split/export/write errors exit 1. Inputs for `--import-pptx` and `--export-images` get distinct clear failure classes — messages go to stderr as `slidepretty: PPTX import failed (exit N): …` or `slidepretty: slide image export failed (exit N): …` and no output/PNG directory is left behind:
- **exit 3 — unsupported format:** non-`.pptx` passed to `--import-pptx`; PDF (non-encrypted), HTML/RTF, DOCX/XLSX/ODT/legacy Office/PPTX-as-deck/archives/image formats/unrecognized binary passed to `--export-images`; messages name the input and state the accepted inputs (`.pptx` for import; `.pptx` or Markdown/plain-text deck for images).
- **exit 4 — damaged or corrupt input:** `.pptx` that is not a ZIP, lacks `ppt/presentation.xml` or slide parts, has malformed presentation/relationships/slide XML, or contains no slides; Markdown/text deck with binary/NUL data; messages say `damaged or unreadable .pptx` with the underlying parser detail or `damaged or unreadable text deck`.
- **exit 5 — password-protected or encrypted input:** encrypted `.pptx` ZIP entries (reported by the archive reader), PDFs carrying `/Encrypt`, or OLE compound Office containers (`D0 CF 11 E0 A1 B1 1A E1`, e.g. legacy/encrypted `.doc`/`.ppt`); messages say password-protected/encrypted and that the file is not supported. GUI read failures are shown in the status bar and still allow interaction/rendering; `--render` returns 0 unless the PNG cannot be written.

### Deck format and behavior

- **Separator:** a line containing only `---` after trimming spaces/tabs and a trailing CR. `---` inside a slide cannot be a horizontal rule; use `***` or `___` for a rule inside a slide. Slides may be empty; an input with only separators yields corresponding empty slides.
- **Slide content:** Markdown handled by mdpretty's parser/layout: ATX headings, paragraphs, soft/hard breaks, emphasis/strong/strike, inline/fenced/indented code, quotes, bullet/ordered/task lists, tables with alignment, links/autolinks, images, horizontal rules and optional front-matter metadata. Relative image paths resolve from the deck file's directory in preview and stay relative in exported HTML (relative to wherever the HTML is opened).
- **Save format:** slides are joined with a `---` line; a newline is ensured before separators and after non-empty slides lacking one. Opening a deck normalizes CRLF in lines and uses that joined text as the saved baseline; saving writes the canonical joined text atomically.
- **Titles:** only used for the slide list/Inspector; they do not change slide content. The first non-empty line is used; marker stripping is deliberately simple (no full Markdown inline renderer).
- **Not in this version:** direct slide-object manipulation/dragging, arbitrary/movable shapes beyond the built-in accent decorations, drawing native PowerPoint tables or charts as native PowerPoint objects (PPTX tables are exported as pipe-separated text rows and reconstructed on import by the heuristic above, while embedded images are real PICTURE shapes/media parts; PPTX import ignores charts/SmartArt/animations/native `a:tbl` table frames and external hyperlink targets), transition/animation authoring, speaker notes, editable slide templates/themes beyond the app light/dark theme and exported PPTX theme, per-slide undo history across slide switches, deck-level undo for add/delete/move, and OS-level borderless fullscreen inside the GUI (use the exported HTML deck's fullscreen, or F5's content-area presentation). These remain roadmap items.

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
│   ├── pptx_import.c  ZIP + PresentationML XML -> Markdown-slide deck
│   │                (sldId order/rels, placeholders/text boxes, runs -> bold/
│   │                italic/strike/code, lists/tasks/quotes/code blocks/tables)
│   ├── app.h/.c     state, layout, PUI callbacks, slide list/operations,
│   │                current-slide Doc editor, presentation navigation,
│   │                slide add/delete/move, file open/save/save-as/export,
│   │                dirty guards, headless --html/--pptx/--import-pptx/
│   │                --export-images, input classification and GUI CLI
│   └── draw.c       slide sidebar + Add/Delete/Up/Down buttons, 16:9 slide
│                    canvas (mdpretty display-list ops + accent shapes),
│                    current-slide editor, Inspector, presentation view,
│                    headless clean-canvas PNG slide export
├── examples/sample.md
├── docs/screenshot-slidepretty.png, screenshot-slidepretty-present.png
├── build.ps1, build.sh, run.ps1, run.sh
├── README.md, NOTICE, LICENSE
```

The native build compiles 16 sources: `deck`, `pptx`, `pptx_import`, `app`, `draw`, docpretty's `doc`, mdpretty's `md`/`layout`, shrinkpretty's `archive`/`deflate`, `pc`, and the five shared prettyui units (`font`, `gfx`, `x11`, `pui`, `pui_modal`). `layout.c` supplies stb_image for preview images; `pui.c` supplies stb_image_write for `--render` and slide PNG export; `pptx.c`/`pptx_import.c` are slidepretty's original PresentationML writer/importer reusing shrinkpretty's Apache-2.0 ZIP/DEFLATE code. `build.sh` links the same units for Linux and can invoke `build.ps1` through PowerShell when no native `andoc` is on PATH.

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
| PPTX import suite on Linux ELF (our exported rich 4-slide PPTX round-trip: titles, inline bold/italic/strike/Consolas/link URL text, Unicode, bullets/nested/tasks/ordered, quote, fenced code preserving indentation, table header bold/text rows, XML-special heading; re-export → second-generation import retains structure; generic python-pptx fixture: title/content placeholders, nested levels, bold/italic runs, escaped literal Markdown chars, custom text boxes, blank-layout text box and 4-slide order; missing input exit 1, non-ZIP/missing presentation/malformed XML/empty slide list/missing slide part/zero-slide deck exit 4 with specific messages, encrypted PPTX and OLE compound exit 5, non-PPTX import exit 3, usage/conflicts exit 2, help) | 33 | Pass |
| PPTX importer under gcc ASan/UBSan + LeakSanitizer (our export, generic python-pptx, non-ZIP, malformed XML, encrypted flags, missing slide part, no slides; failure cases return cleanly) | 7 runs | Pass, no findings/leaks |
| Issue #4 malformed-XML regression on Linux ELF (attribute value without closing quote in slide XML, truncated presentation XML attribute, XML attribute lacking `=`, malformed relationships attribute, malformed tag name; each through `--import-pptx` and `--export-images`: exit 4 damaged with parser-detail message, no stdout, no output directory, no crash; valid PPTX import/export regression) | 10 | Pass |
| Issue #4 malformed-XML regression on native Windows (copied `slidepretty.exe`: the same five damaged packages through `--import-pptx` and `--export-images` return clean exit 4 with messages and no output instead of `0xC0000374` heap corruption; valid import and export still pass) | 17 | Pass |
| Issue #4 importer under gcc ASan/UBSan + LeakSanitizer (5 malformed fixtures + 2 valid imports; plus 150 deterministic damaged-PPTX fuzz variants mutating presentation, slide, relationships and master XML) | 7 runs + 150 variants | Pass, no sanitizer findings/leaks, no crashes/hangs |
| Round 43 image/table round-trip suite on Linux ELF (`pptx_roundtrip_test.py`: example deck relative sunset image embedded as one PNG media part preserving source dimensions, PNG default content type, slide3 `<p:pic>`/`descr`/`r:embed`, per-slide image relationship, all XML well-formed, import recovers `![Sunset example](...)`/extracted PNG/table/code/list, PPTX input exports four slide PNGs; multi-image fixture: three picture placements with two deduplicated PNG media parts 60×40 and 80×50, order/alt text/rIds, missing image placeholder with no media; import recovers three links/dedup/extracted PNGs, multi-row and header-only pipe tables, missing placeholder; second-generation export/import keeps tables/images; generic python-pptx `add_picture` fixture extracted and linked) | 37 | Pass |
| Round 43 exporter/importer under gcc ASan/UBSan + LeakSanitizer (multi-image deck export: generated PPTX CRC/media/XML re-parsed; imports of ELF image/table PPTX, example picture PPTX, generic picture fixture, text fixture and malformed XML error) | 2 exports + 5 imports | Pass, no sanitizer findings/leaks |
| Round 43 native Windows suite using python-pptx/Pillow (copied executable: multi-image export byte-identical to ELF; python-pptx opens 3 slides with three real PICTURE shapes, PNG blobs 60×40/80×50, alt text and rId2-4; missing image no picture; native import of ELF image/table PPTX and generic picture fixture byte-identical Markdown to ELF, extracted RGBA PNG dimensions/dedup/links/pipe tables/placeholder; example deck embeds relative image matching ELF reference with valid PNG/alt; unresolved image stays placeholder text without picture) | 21 | Pass |
| Slide image export suite on Linux ELF (4-slide Markdown deck → `slide-01..04.png`, exact names, PNG signature/chunk CRC/IHDR 1280×720 8-bit RGBA opaque, distinct rendered bytes per slide, light background, `--theme dark` dark background distinct, `.pptx` input import+images for generic and rich custom decks, relative-image example deck, nested output dirs created, single empty slide message, existing dir reuse; missing file exit 1, non-ZIP/missing presentation/bad XML/missing slide/no-slides PPTX exit 4, encrypted PPTX exit 5, OLE legacy/encrypted exit 5, plain PDF/HTML/DOCX/unknown binary exit 3, binary/NUL Markdown exit 4, all with specific stderr and no output dir; blocked output path exit 1; missing/empty dir/conflict/extra input usage exit 2; help) | 43 | Pass |
| Native Windows suite for PPTX import + slide image export (copied `slidepretty.exe`: imported rich/generic PPTX outputs byte-identical to ELF Markdown, recovered titles/tasks/code/XML chars/placeholder styles; image export from Markdown and PPTX: 4 distinct non-trivial PNGs decoded by Pillow as 1280×720 RGBA, light/dark backgrounds; error exits 1/3/4/5 with messages and no output dir for missing/damaged/encrypted/PDF/DOCX/binary inputs; usage/conflict/help) | 28 | Pass |

The deck engine test also verifies docpretty's reusable `doc_markdown_to_html_fragment` (without HTML wrapper). The GUI driver reads the actual X11 clipboard and verifies saved Markdown and exported HTML on disk; renders are pixel-readable in `docs/`. Round 43 re-ran the existing suites: PPTX export 60 Linux + 23 native, PPTX import 33, slide image export 43, issue4 10 Linux + 17 native, native features 28 and deck engine 51 — all pass. Sizes with the current round-43 build: native `slidepretty.exe` 1,688,064 bytes (~1.69 MB), Linux ELF 878,464 bytes (~878 KB) — includes mdpretty's parser/layout, docpretty's converter, shrinkpretty's ZIP/DEFLATE reader/writer, the PresentationML exporter/importer (with stb_image/stb_image_write image embedding/extraction) and offscreen PNG slide export.

### License

Original slidepretty code is Apache-2.0 (see [`LICENSE`](LICENSE)); it reuses mdpretty's, docpretty's and shrinkpretty's Apache-2.0 code. See [`NOTICE`](NOTICE) for stb attribution and reused-engine notes.
