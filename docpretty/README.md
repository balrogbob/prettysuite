# docpretty

**A small split-view Markdown word processor for the prettysuite family**: edit a document as plain Markdown on the left while the right pane renders it with the same parser/layout engine as [mdpretty](../mdpretty/README.md), then save Markdown, export a standalone HTML page, or export a Word `.docx` (Office Open XML) document; Word `.docx` files can also be imported and converted back to editable Markdown. It is pure C11, built on `prettyui` + `prettycore`, and reuses mdpretty's original `md.c`/`layout.c` plus shrinkpretty's original ZIP/DEFLATE reader-writer for `.docx` packaging directly (no office suite, GUI toolkit, Markdown library, HTML library or ZIP/DEFLATE library is linked).

![docpretty with a sample document in the source pane, rendered preview and Inspector](docs/screenshot-docpretty.png)

<p align="center"><em>The light theme: Markdown source with line numbers and selection/cursor support, mdpretty-rendered preview (headings, emphasis, inline code, links, lists, nested numbering, quote, fenced code, table, image), and an Inspector with document stats, outline and shortcut reference.</em></p>

![docpretty in the dark theme](docs/screenshot-docpretty-dark.png)

<p align="center"><em>Dark theme.</em></p>

## Highlights

- **Editable Markdown document buffer.** Type directly in the source pane: UTF-8-aware left/right movement and backspace/delete, Up/Down with goal column, Home/End, Ctrl+Home/End, Ctrl+Left/Right word movement, PageUp/PageDown, Tab inserts two spaces, Enter splits the line, click places the caret, mouse drag and Shift+movement select, Ctrl+A selects all, Ctrl+C/X/V copy/cut/paste through the shared X11 clipboard, and Esc clears the selection. The editor tracks a cursor column/line in the status bar and shows line numbers, selection highlight and a caret; horizontal scrolling follows the caret for long lines (the source pane does not soft-wrap in this version).
- **Undo/redo.** Snapshot-based history for typing, newline, backspace/delete, paste, cut and selection replacement: up to **200 snapshots / 16 MiB**, with consecutive character typing coalesced into one undo step and newline/delete/navigation breaking the group. Ctrl+Z undo; Ctrl+Y or Ctrl+Shift+Z redo; new edits clear the redo stack.
- **Rendered preview using mdpretty's engine.** The source is parsed with `md_parse` and laid out with `layout_build` from [`../mdpretty/src/`](../mdpretty/src/), so docpretty supports the same Markdown surface: ATX headings, paragraphs, **bold**, *italic*, ~~strikethrough~~, `inline code`, links, images (relative to the document's directory; decoded via stb_image), bullet/ordered/task lists, blockquotes, fenced code blocks with language labels, pipe tables with alignment, horizontal rules and front-matter metadata (`DOCUMENT · N MIN READ · N WORDS`). The preview re-lays out when the text or pane width changes and is mouse-wheel scrollable; a preview scrollbar appears when the document overflows. Empty and error states show a centered message.
- **Inspector.** Document path (or Untitled), saved/unsaved state, line/word/byte counts, cursor line/column, live **OUTLINE** from heading entries (up to 10 shown), a compact **MARKDOWN** syntax cheatsheet, and **EDITOR & SHORTCUTS** reference. Long paths use tail truncation. Word counts come from mdpretty's body-text counter.
- **Files.** Open via the shared file picker (**Open** / Ctrl+O; `.md`, `.markdown`, `.txt` and `.docx` filter; starts next to the current document), save Markdown with **Save** / Ctrl+S (prompting for a path when untitled), **Save As** via Ctrl+Shift+S (prompt), **New** via Ctrl+N, and **Export** via Ctrl+E (prompt with a derived `.html` path next to the document, or `untitled.html`; enter a path ending in `.docx` to export Word instead). Opening a `.docx` converts it to an **unsaved Markdown buffer** (the originating Word file is never overwritten; Ctrl+S prompts for a Markdown path). Writes use `pc_write_file_atomic` (sibling temp + rename). Documents are limited to 2 MiB; embedded NUL bytes are treated as spaces. Read errors and save/export failures are reported in the status bar; an unreadable initial file leaves an empty Untitled document with the error status.
- **Unsaved-change guard.** Closing the window, Ctrl+Q, Ctrl+O picking another file, or Ctrl+N while dirty opens a confirmation ("Discard" is the danger action); cancelling keeps the document. Saving marks the buffer clean and clears the `*` in the title. A browser-style `*` also appears in the window/topbar title while unsaved.
- **HTML export.** Generates a complete standalone HTML5 document with `<style>`, `<title>` (front-matter title, else the filename hint), headings, paragraphs, emphasis/strong/delete, inline/block code with language class, blockquotes, ordered/unordered/task lists, tables with alignment attributes, links, images (relative URLs preserved), `<hr>`, and escaped text/attributes. The AST walker is also exposed as a reusable Markdown-to-HTML fragment converter (`doc_markdown_to_html_fragment`) used by slidepretty's presentation export. Headless `--html FILE` prints the same export to stdout and exits nonzero on read/export error.
- **DOCX export (v2).** Generates a WordprocessingML `.docx` package (Office Open XML, ZIP-compressed with shrinkpretty's `archive_zip_pack`). The Markdown AST maps to native Word styles and structures: front-matter/filename title in `docProps/core.xml`, `Heading1`–`Heading6` heading styles with outline levels, Normal paragraphs, bold/italic/strike/inline code runs (Consolas with shading), real external hyperlink relationships, code blocks as per-line shaded Consolas paragraphs, bullet/decimal/nested/task lists via `word/numbering.xml` (per-list numbering ids, `startOverride`, task `[x]`/`[ ]` prefixes), Quote paragraphs with a left accent border, HorizontalRule paragraphs with a bottom border, and real Word tables with header-row repeats, borders, cell shading and left/center/right alignment. Images are rendered as italic alt-text placeholders (not embedded). The package includes `[Content_Types].xml`, root and document relationships, styles, numbering, core/app properties and a deterministic `docProps/pretty-manifest.txt`; ZIP metadata/content is deterministic byte-for-byte. In the GUI, Ctrl+E and a path ending in `.docx` writes the package atomically; headless `--docx FILE` prints the binary `.docx` to stdout and exits nonzero on read/export error. The writer is API-exposed as `doc_export_docx`.
- **DOCX import (v2).** Reads a `.docx` package in memory (ZIP central-directory index via shrinkpretty's `archive_open`/`archive_read_entry`, no extraction to disk or macros executed), parses `word/document.xml`, optional `word/_rels/document.xml.rels` and optional `word/numbering.xml` with an original bounded XML DOM parser (namespaces/local names, entities/numeric characters, CDATA, comments; 3M-node cap), and converts WordprocessingML back to Markdown: `Heading1`–`Heading6`/`Title` to ATX headings; paragraphs with bold (`**`), italic (`*`), combined (`***`), strike (`~~`) and inline code (`` ` ``) runs using a stateful segment emitter so adjacent/nested runs produce clean non-piled-up markers; `Hyperlink` relationships to `[text](url)`; `tab`/`br`/`cr`/no-break hyphen handling; code-block styles (`CodeBlock`, `Code`, `SourceCode`, `HTMLPreformatted`, etc.) grouped into fenced blocks; numbered/bullet lists via direct `w:numPr` plus parsed `numbering.xml` abstract-level formats/start overrides or built-in `ListBullet`/`ListNumber` style names, including nested levels, per-list numbering counters, ordered start values and `[x]`/`[ ]` task detection; `Quote`/`IntenseQuote`/`BlockText` to blockquotes; `HorizontalRule` to `---`; tables from `w:tbl` into pipe tables using the first row as header, paragraph alignment (`w:jc`) into left/center/right separators, multi-paragraph cells joined with `<br>`, and pipes/newlines escaped; field results and insertions (`w:ins`, `sdt`, `fldSimple`) included while deletions (`w:del`) are skipped. Unsupported Word constructs (images/drawings, embedded objects, footnotes, comments, equations, custom fields) are ignored or reduced to their text; images are not extracted. Headless `--import-docx FILE` prints the converted Markdown to stdout; GUI Ctrl+O with a `.docx` file imports into an unsaved Markdown buffer. API-exposed as `doc_import_docx`.
- **Shared shell.** Topbar **Open** (Ctrl+O), **Save** (Ctrl+S, primary) and **Export** (Ctrl+E), brand glyph `dp`, chip `md`, theme toggle (F2/Ctrl+T), status bar left messages and right cursor/saved state. PUI provides the file picker, prompt and confirmation modals plus the clipboard API.

## Quick start

```powershell
cd prettysuite\docpretty
.\build.ps1 -Clean                       # native Windows -> .\docpretty.exe
.\run.ps1 -File examples\sample.md
.\run.ps1 -Theme dark -File examples\sample.md
.\docpretty.exe --html examples\sample.md > out.html
.\docpretty.exe --render shot.png examples\sample.md
```

Linux/WSL:

```bash
cd prettysuite/docpretty
./build.sh
./run.sh examples/sample.md
./run.sh --theme dark examples/sample.md
./docpretty --html examples/sample.md > out.html
./docpretty --render shot.png examples/sample.md
```

`examples/sample.md` demonstrates headings, emphasis/inline code/links, bullet and nested ordered lists, a blockquote, a fenced C block, an aligned table, an image (relative to the examples directory) and a horizontal rule.

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64; self-contained apart from Windows system DLLs. BP/BX are linked into `docpretty.exe`; no WSL or X server. `build.ps1` also supports `-Console` for debugging.
- **Linux/WSL:** x86_64 with X11/WSLg for the GUI; the ELF links `libc.so.6`/`libm.so.6` via the prepared sysroot. Native and Linux builds reuse `../mdpretty/src/md.c` and `layout.c` and need the `mdpretty/src` directory present at build time.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` (Linux) or Segoe UI/Consolas/Georgia then Arial/Courier/Times (Windows).
- **AndoC:** pinned at [`../vendor/andoc/`](../vendor/andoc/README.md). Override with `-Andoc` or `DOCPRETTY_ANDOC` / `PRETTY_ANDOC` / `ANDOC`; `-Target linux` needs `../.sysroot/` or `-Sysroot`.

## Command line

```text
docpretty [options] [FILE]      GUI; FILE is an optional Markdown document
docpretty --html FILE           headless Markdown -> complete HTML on stdout
docpretty --docx FILE           headless Markdown -> binary .docx on stdout
docpretty --import-docx FILE    headless .docx -> Markdown on stdout
```

| Option | Meaning |
| :--- | :--- |
| `--theme light\|dark` | GUI theme (default light) |
| `--width N`, `--height N` | window/render size (default 1240×800, minimum 980×640) |
| `--render OUT.png` | render the current GUI state offscreen and exit |
| `--html FILE` | headless: read FILE (max 2 MiB), print exported HTML to stdout; cannot be combined with an input file, `--render` or `--docx` |
| `--docx FILE` | headless: read FILE (max 2 MiB), print a binary `.docx` WordprocessingML ZIP package to stdout; cannot be combined with an input file, `--render` or `--html` |
| `--import-docx FILE` | headless: read a `.docx` package and print converted Markdown to stdout; cannot be combined with an input file, `--render`, `--html` or `--docx` |
| `--version`, `--help` | version / usage, editor keys, Markdown subset and limits |

`--option=value` is accepted for value options. Usage errors (unknown options, missing values, bad theme, out-of-range size, multiple input files, `--html`/`--docx`/`--import-docx` combined with each other, an input or `--render`) exit 2. Headless read/export/import errors exit 1. GUI read failures are shown in the status bar and still allow interaction/rendering; `--render` itself returns 0 unless the PNG cannot be written. In GUI mode a FILE that does not exist starts an empty Untitled document with the error in the status bar. Binary `.docx` stdout is intended to be redirected to a file (or produced through Ctrl+E in the GUI); on Windows PowerShell, use `cmd /c "docpretty --docx in.md > out.docx"` if the host shell would otherwise text-reencode redirected output.

### Markdown subset and document behavior

- **Parsed/rendered:** headings `#`..`######`, paragraphs, soft/hard breaks, emphasis/strong/strikethrough, inline code, fenced and indented code, blockquotes, bullet/ordered/task lists (nested), pipe tables with alignments, links/autolinks, images, horizontal rules, and front matter metadata. File-relative image paths are resolved against the document's directory when previewing.
- **Source editing:** the editor never wraps; long lines scroll horizontally with the caret. Tabs are drawn as characters in source text but Tab inserts two spaces. Selection ranges are byte ranges stored by the engine; drawing uses measured UTF-8 prefixes. `Esc` clears a selection; it does not discard changes. Undo history is in memory and is not persisted; loading/new resets it.
- **Document path:** Save-S-as and Export prompts accept absolute or relative paths (relative paths resolve from the process working directory); paths are stored with `/` separators and parent-dir components resolved. Export never changes the current document path or its saved state. HTML image `src` values are not rewritten, so relative image URLs are relative to wherever the HTML file is opened/exported.
- **Not in this version:** WYSIWYG rich-text formatting (docpretty edits Markdown source with a rendered preview), full-fidelity round-tripping of arbitrary Word layout/theme fields, ODT, PDF/print, find/replace, spell-check, footnote/comment editing, citations, embedded images in HTML/DOCX import/export (DOCX uses alt-text placeholders and import ignores drawings), images in imported tables, DOCX macro/VBA execution or encrypted packages, soft-wrap in source, multiple tabs/windows, source syntax highlighting beyond monospace, table WYSIWYG cell editing, and collaborative/cloud features. These remain roadmap items. Markdown writing/preview can also be done in editpretty + mdpretty; docpretty adds a document-style split workspace, undo/redo, outline, atomic Markdown save, standalone HTML export and Word `.docx` import/export. Markdown writing/preview can also be done in editpretty + mdpretty; docpretty adds a document-style split workspace, undo/redo, outline, atomic Markdown save and standalone HTML export.

## Layout and building

```text
docpretty/
├── src/
│   ├── doc.h/.c     document engine: editable UTF-8 text buffer, selection,
│   │                cursor/word/line movement, snapshot undo/redo (200/16 MiB),
│   │                dirty-vs-saved tracking, stats, Markdown->HTML export
│   ├── docx.c       Markdown AST -> Office Open XML WordprocessingML package
│   │                (document/styles/numbering/rels/core/app parts, ZIP via
│   │                shrinkpretty's archive_zip_pack)
│   ├── docx_import.c  bounded XML DOM parser + WordprocessingML -> Markdown
│   │                (reads DOCX parts via shrinkpretty's archive reader)
│   ├── app.h/.c     state, layout, PUI callbacks (keys/mouse/wheel/close),
│   │                clipboard copy/cut/paste, file open/save/save-as/export,
│   │                DOCX import on open, dirty guard, headless --html/--docx/--import-docx
│   └── draw.c       source pane (line numbers, selection, caret, scrollbar),
│                    preview display-list renderer, Inspector (stats/outline/
│                    markdown help/shortcuts)
├── examples/sample.md
├── docs/screenshot-docpretty.png, screenshot-docpretty-dark.png
├── build.ps1, build.sh, run.ps1, run.sh
├── README.md, NOTICE, LICENSE
```

The native build compiles 15 sources: `doc`, `docx`, `docx_import`, `app`, `draw`, mdpretty's `md` and `layout`, shrinkpretty's `archive`/`deflate`, `pc`, and the five shared prettyui units (`font`, `gfx`, `x11`, `pui`, `pui_modal`). `layout.c` carries stb_image's implementation for preview images; `docx.c`/`docx_import.c` are docpretty's original OOXML writer/reader and XML parser, reusing only shrinkpretty's Apache-2.0 ZIP/DEFLATE code and archive index reader, so no office suite or ZIP library is linked. `build.sh` links the same units for Linux and can invoke `build.ps1` through PowerShell when no native `andoc` is on PATH.

### Verification performed

Test sources are outside the repo in the suite's `paint-test/` scratch directory:

| Suite | Checks | Result |
| :--- | :---: | :--- |
| Document engine C test (gcc `-Wall -Wextra`; init/clean state, editing/UTF-8, coalesced undo/redo, selection/copy/cut/replace, movement/cursor/line-col, 200-snapshot cap, HTML export escaping/title/headings/emphasis/code/lists/quotes/fences/tables/images/links/hr/wrapper) | 78 | Pass |
| Engine under ASan/UBSan + LeakSanitizer | 78 | Pass, no findings/leaks |
| Native Windows engine harness (AndoC, same document test) | 78 | Pass |
| DOCX export suite on Linux ELF (Python `zipfile` CRC/parts/XML well-formedness; headings/styles, inline bold/italic/strike/code/link rels, nested emphasis, Unicode, code blocks, bullet/decimal/nested/task lists + `startOverride=5`, quotes/hr/table header/alignment/cells, image alt-text, rels/content-types/core props, deterministic bytes, empty input, missing/conflict exit codes, `--help`, `--html` regression) | 58 | Pass |
| DOCX writer under gcc ASan/UBSan (sample 5,722 bytes byte-identical to optimized output; empty-input package; zero diagnostics/leaks via `detect_leaks=0`) | 2 runs | Pass, no findings |
| Native Windows DOCX suite (`docpretty.exe --docx` binary stdout captured; ZIP CRC, python-docx opening/paragraphs/styles/table/core title/UTF-8, deterministic bytes, byte-identical to Linux ELF output, empty input, missing/conflict/no-arg/help cases, `--html` regression) | 18 | Pass |
| DOCX import suite on Linux ELF (`--import-docx` of our own exported sample: headings H1–H6, bold/italic/both/strike/code/link rels, clean stateful nested emphasis without marker pileup, Unicode, hard break, bullets/nested/tasks/ordered counters/startOverride=5, quote, fenced code grouping, alignment/table cells, hr, image placeholder; round-trip `import→export→import` stability; imported Markdown rendered through HTML export; python-docx generated fixture with Heading 1/Quote/ListBullet/ListNumber/table/Unicode; empty package; missing/non-ZIP/partless/malformed XML/malformed rels/no-body errors; missing-value and all conflict exit-2 cases; `--help`; determinism) | 48 | Pass |
| DOCX importer under gcc ASan/UBSan (sample, python-docx fixture, malformed XML, missing-part error paths) | 4 runs | Pass, no sanitizer findings |
| Native Windows DOCX import suite (`docpretty.exe --import-docx`: output byte-identical to ELF for our sample and python-docx fixture, headings/emphasis/tasks/nested lists/startOverride/table/Unicode/code, determinism, empty package, missing/partless/malformed XML/no-body/malformed rels/non-ZIP errors, conflict/usage exit 2, help) | 24 | Pass |
| Native GUI render probe of imported DOCX (`--render` of the sample `.docx` through a copied native binary) | 1 PNG | Pass (194,594-byte preview PNG) |
| Synthetic X11 GUI flow on WSLg (Shift+End selection + clipboard copy; type/undo/redo + Ctrl+S verifying disk contents; Ctrl+E HTML export to derived path; Ctrl+Shift+S prompt cancel; dirty `*` title; Ctrl+N dirty confirm cancel; save after cancelled new; Ctrl+Q; untitled Ctrl+S prompt saves `untitled.md`; Ctrl+O picker cancel; clean Ctrl+Q) | 11 | Pass on dev gcc, built Linux ELF and ASan/UBSan (html-export flow before DOCX addition) |
| Native CLI/render/window suite (version/help; headless --html sample output including heading/strong/table/image/fenced-code; missing file exit 1; usage/conflict/exit-2 cases; light/dark/minimum/empty/missing-input/large-README renders; window launch) | 20 | Pass (re-run after DOCX build) |

The engine test verifies HTML output contains a complete wrapper, escaped text, heading, strong/em, inline code escaping, unordered/ordered lists, blockquote, language-tagged fenced code, table alignment, image/link tags and `<hr>`. The DOCX suite checks the package in-process and with the workspace's bundled `python-docx`: the native and Linux exports open with 29 paragraphs, one 3×3 table and one section, and are byte-identical. The import suite verifies both directions and fixture interoperability: our exported sample re-imports to 48-check Markdown whose `import→export→import` cycle is byte-stable and which renders through the HTML exporter; a separately generated python-docx document (Heading 1, bold/italic runs, Quote, ListBullet/ListNumber, table, Unicode) imports identically on Linux ELF and native Windows. Native and ELF DOCX import outputs are byte-identical. The GUI driver reads the actual X11 clipboard and verifies saved Markdown and exported HTML on disk; renders are pixel-readable in `docs/`. Sizes with the current build: native `docpretty.exe` 1,632,768 bytes (~1.63 MB), Linux ELF 815,624 bytes (~816 KB) — includes mdpretty's parser/layout/image code and the ZIP/DEFLATE reader/writer for DOCX import/export.

### License

Original docpretty code is Apache-2.0 (see [`LICENSE`](LICENSE)); it reuses mdpretty's Apache-2.0 `md.c`/`layout.c` and shrinkpretty's Apache-2.0 `archive.c`/`deflate.c` ZIP/DEFLATE reader-writer for `.docx` import/export. See [`NOTICE`](NOTICE) for stb attribution and the reused-engine note.
