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
- **DOCX import (v2).** Reads a `.docx` package in memory (ZIP central-directory index via shrinkpretty's `archive_open`/`archive_read_entry`, no extraction to disk or macros executed), parses `word/document.xml`, optional `word/_rels/document.xml.rels` and optional `word/numbering.xml` with an original bounded XML DOM parser (namespaces/local names, entities/numeric characters, CDATA, comments; 3M-node cap), and converts WordprocessingML back to Markdown: `Heading1`–`Heading6`/`Title` to ATX headings; paragraphs with bold (`**`), italic (`*`), combined (`***`), strike (`~~`) and inline code (`` ` ``) runs using a stateful segment emitter so adjacent/nested runs produce clean non-piled-up markers; `Hyperlink` relationships to `[text](url)`; `tab`/`br`/`cr`/no-break hyphen handling; code-block styles (`CodeBlock`, `Code`, `SourceCode`, `HTMLPreformatted`, etc.) grouped into fenced blocks; numbered/bullet lists via direct `w:numPr` plus parsed `numbering.xml` abstract-level formats/start overrides or built-in `ListBullet`/`ListNumber` style names, including nested levels, per-list numbering counters, ordered start values and `[x]`/`[ ]` task detection; `Quote`/`IntenseQuote`/`BlockText` to blockquotes; `HorizontalRule` to `---`; tables from `w:tbl` into pipe tables using the first row as header, paragraph alignment (`w:jc`) into left/center/right separators, multi-paragraph cells joined with `<br>`, and pipes/newlines escaped; field results and insertions (`w:ins`, `sdt`, `fldSimple`) included while deletions (`w:del`) are skipped. Footnotes: optional `word/footnotes.xml` is read when present; in-body `w:footnoteReference`/`w:endnoteReference` marks become `[^id]` markers in place, and used definitions are appended at the end as `[^id]: text` (multi-paragraph notes joined with spaces, inline emphasis preserved). Separator/continuation notes and unreferenced notes are skipped; a reference with no matching definition stays as a marker and is counted in the export report. Unsupported Word constructs (images/drawings, embedded objects, comments, equations, custom fields) are ignored or reduced to their text; images are not extracted by `--import-docx`. Headless `--import-docx FILE` prints the converted Markdown to stdout; GUI Ctrl+O with a `.docx` file imports into an unsaved Markdown buffer. API-exposed as `doc_import_docx`.
- **Markdown export (`--export-md`, v2).** Converts a supported input file into a new Markdown file and appends a brief **Original document layout and resources** report: `docpretty --export-md INPUT [OUTPUT.md]` (alias `--to-md`). If OUTPUT is omitted, the name is derived next to INPUT: `.docx`/raster/text extensions are replaced with `.md`; existing `.md`/`.markdown` inputs export as `<stem>.export.md` so the source is never overwritten. Supported inputs and behavior:
  - **Word `.docx`**: uses the same WordprocessingML importer plus resource extraction. Embedded images (`word/media/*`, resolved through the document relationships) are decoded with stb_image and normalized to **RGBA PNG** files saved **beside the output Markdown** as `<output-stem>-imageN.png` (deduplicated when the same image is reused) and linked in place as `![alt](asset.png)`. Unsupported embedded formats (for example EMF/WMF) remain alt-text placeholders and are listed in the report. The appended report records source format; section count, page size in twips (with US Letter/A4 note), top/right/bottom/left margins, header/footer/gutter sizes and header/footer reference counts from `sectPr`/`pgSz`/`pgMar`; content structure (heading count by H1–H6, paragraph count, list/task items, tables with row×column dimensions, code blocks, blockquote paragraphs, horizontal rules, hyperlink count); paragraph/character styles used; fonts declared or referenced across document/styles/numbering/font-table/theme XML; and each embedded image (`file` — width×height px, RGBA PNG, source media path and decoded channel count, or a skip note). When footnotes are present, the report also states the number of references rendered as `[^n]`, definitions appended to the end of the Markdown, and any reference lacking a definition in `word/footnotes.xml`.
  - **Raster image files** (anything stb_image decodes, e.g. PNG, JPEG, GIF, BMP, TGA, PSD, HDR, PIC, PNM; also recognized by magic when the extension is unknown): decoded and re-encoded as `<output-stem>-image1.png` (RGBA, transparency preserved) beside the Markdown, with a title/alt heading and linked image; the report gives original format/bytes, pixel dimensions, channel count and exported PNG resource. PDF/vector/EMF/TIFF/OCR of scans are not decoded.
  - **Markdown and plain text** (`.md`, `.markdown`, `.txt`, `.text`, `.log`, or any unrecognized text-like file without NUL/control binary data): the original text is preserved as the Markdown body (local/remote image links are left unchanged), then a report is appended with source format/bytes/lines, word count, heading/list/table/code-block/blockquote/rule counts, linked-images/hyperlinks count, and notes that fonts/styles are not embedded in plain text.
  - **Unsupported, damaged and password-protected input — clear exit codes and messages.** Failures print `prettydoc: Markdown export failed (exit N): <specific explanation>` to stderr and leave no Markdown output behind:
    - **exit 3 — unsupported format**: PDF (non-encrypted), HTML/RTF, ODT/ODS/ODP, legacy/other Office containers (`.doc`, `.xls`, `.ppt`, `.pptx`, `.xlsx`, etc.), archive containers (ZIP/TAR/GZ/7z/RAR), unsupported image variants (WebP/TIFF/SVG/EMF/WMF/ICO/AVIF/HEIC/JXL), or unrecognized binary data. Messages name the input and detected format; PDFs get a PDF-specific message, image variants list the supported raster formats.
    - **exit 4 — damaged or corrupt input**: a `.docx` that is not a readable Word package (bad ZIP, missing `word/document.xml`, malformed document/relationships/numbering XML, missing body), a supported raster image extension/magic whose pixels cannot be decoded, or a Markdown/text file containing binary/NUL data. Messages say `damaged or unreadable .docx`, `damaged or unreadable raster image`, or `damaged or unreadable text input` with the underlying parser detail.
    - **exit 5 — password-protected or encrypted input**: encrypted `.docx` packages (ZIP encryption flags reported by the archive reader), PDFs carrying `/Encrypt`, or legacy/encrypted OLE compound Office documents (`D0 CF 11 E0 A1 B1 1A E1`). Messages explicitly say password-protected/encrypted and advise decrypting/removing the password first. An OLE compound file is classified by signature **before** extension dispatch, so a password-protected `.docx` that Word saved as an OLE compound document (`D0 CF 11 E0 …`) also exits 5 with the password-protected/legacy message rather than being reported as damaged.
    - **exit 1 — I/O failure**: missing/unreadable input path or failure creating/writing the output Markdown or PNG asset. **exit 2 — usage error**: missing value, extra positional argument, or conflict with other headless modes/`--render`.
  - Output/asset writes are atomic (`pc_write_file_atomic`), the output directory is created if needed (with a clear error if it cannot be created/written), and successful exports report `wrote OUTPUT` on stdout. `--export-md` is headless-only and cannot be combined with `--html`, `--docx`, `--import-docx`, `--render` or a positional input; extra positional arguments/conflicts exit 2. The layout/resources report is never included by `--import-docx` (which remains the pure DOCX→Markdown converter).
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
docpretty --export-md IN [OUT]  export .docx/image/Markdown/text to a .md file (PNG assets beside)
```

| Option | Meaning |
| :--- | :--- |
| `--theme light\|dark` | GUI theme (default light) |
| `--width N`, `--height N` | window/render size (default 1240×800, minimum 980×640) |
| `--render OUT.png` | render the current GUI state offscreen and exit |
| `--html FILE` | headless: read FILE (max 2 MiB), print exported HTML to stdout; cannot be combined with an input file, `--render` or `--docx` |
| `--docx FILE` | headless: read FILE (max 2 MiB), print a binary `.docx` WordprocessingML ZIP package to stdout; cannot be combined with an input file, `--render` or `--html` |
| `--import-docx FILE` | headless: read a `.docx` package and print converted Markdown to stdout; cannot be combined with an input file, `--render`, `--html` or `--docx` |
| `--export-md IN [OUT]` | headless Markdown export to a file (`--to-md` alias): `.docx` (embedded images extracted as PNG beside OUT), decodable raster images (converted to PNG beside OUT), or Markdown/plain text; appends a layout/resources report. OUT defaults beside IN (extension replaced, `.export.md` for existing Markdown); cannot be combined with other headless modes, a positional input or `--render` |
| `--version`, `--help` | version / usage, editor keys, Markdown subset and limits |

`--option=value` is accepted for value options. Usage errors (unknown options, missing values, bad theme, out-of-range size, multiple input files, `--html`/`--docx`/`--import-docx`/`--export-md` combined with each other, an input or `--render`, extra positional after `--export-md OUT`) exit 2. Headless read/export/import errors exit 1; `--export-md` additionally uses exit 3 unsupported format, 4 damaged/corrupt input and 5 password-protected/encrypted input. GUI read failures are shown in the status bar and still allow interaction/rendering; `--render` itself returns 0 unless the PNG cannot be written. In GUI mode a FILE that does not exist starts an empty Untitled document with the error in the status bar. Binary `.docx` stdout is intended to be redirected to a file (or produced through Ctrl+E in the GUI); on Windows PowerShell, use `cmd /c "docpretty --docx in.md > out.docx"` if the host shell would otherwise text-reencode redirected output. `--export-md` writes real files (no shell redirection needed) and prints `wrote OUTPUT` on success; embedded image assets use the output filename stem as prefix (`report-image1.png`, ...).

### Scripting from PowerShell (headless waiting and exit codes)

The default native Windows build of `docpretty.exe` uses the GUI subsystem (`-mwindows`) so the desktop app starts without a console window. Windows PowerShell starts GUI-subsystem programs asynchronously: `& .\docpretty.exe --export-md in.docx out.md` can return before the file exists, and `$LASTEXITCODE` may be empty. For reliable scripts use one of these:

1. **Console-subsystem build:** `.\build.ps1 -Console -Clean` builds the same `docpretty.exe` as a console program. PowerShell then waits for completion and sets `$LASTEXITCODE` to `0`/`1`/`2`/`3`/`4`/`5`.
2. **Run through cmd.exe:** `cmd /c "F:\mdpretty\docpretty\docpretty.exe --export-md in.docx out.md"; $LASTEXITCODE` waits and returns the process exit code.
3. **Start-Process with `-Wait` and `-PassThru`:**
   ```powershell
   $p = Start-Process -FilePath .\docpretty.exe -ArgumentList '--export-md','in.docx','out.md' -Wait -PassThru -NoNewWindow
   $p.ExitCode
   ```
The Linux ELF, WSL and `cmd.exe` invocation styles wait normally and report the exit codes above. The native verification harness copies `docpretty.exe` into a work directory and launches it with awaited pipes (the same technique works from Python `subprocess.run`).

### Markdown subset and document behavior

- **Parsed/rendered:** headings `#`..`######`, paragraphs, soft/hard breaks, emphasis/strong/strikethrough, inline code, fenced and indented code, blockquotes, bullet/ordered/task lists (nested), pipe tables with alignments, links/autolinks, images, horizontal rules, and front matter metadata. File-relative image paths are resolved against the document's directory when previewing.
- **Source editing:** the editor never wraps; long lines scroll horizontally with the caret. Tabs are drawn as characters in source text but Tab inserts two spaces. Selection ranges are byte ranges stored by the engine; drawing uses measured UTF-8 prefixes. `Esc` clears a selection; it does not discard changes. Undo history is in memory and is not persisted; loading/new resets it.
- **Document path:** Save-S-as and Export prompts accept absolute or relative paths (relative paths resolve from the process working directory); paths are stored with `/` separators and parent-dir components resolved. Export never changes the current document path or its saved state. HTML image `src` values are not rewritten, so relative image URLs are relative to wherever the HTML file is opened/exported.
- **Not in this version:** WYSIWYG rich-text formatting (docpretty edits Markdown source with a rendered preview), full-fidelity round-tripping of arbitrary Word layout/theme fields, ODT/PDF/HTML/PPTX/XLSX/RTF semantic Markdown converters (unsupported formats exit 3 with a clear message; damaged inputs exit 4; password-protected/encrypted inputs exit 5; `.docx`, Markdown/plain text and stb_image-decodable raster images are converted semantically), OCR of scanned images/PDFs, DOM/XML drawing conversion for EMF/WMF/vector images, extraction of embedded font binaries (the export report lists declared/referenced font names only), embedded-image embedding in normal HTML export/`--docx` export (DOCX export uses alt-text placeholders; `--export-md` extracts DOCX images as PNG), DOCX macro/VBA execution or encrypted packages, find/replace, spell-check, footnote/comment editing, citations, soft-wrap in source, multiple tabs/windows, source syntax highlighting beyond monospace, table WYSIWYG cell editing, and collaborative/cloud features. These remain roadmap items. Markdown writing/preview can also be done in editpretty + mdpretty; docpretty adds a document-style split workspace, undo/redo, outline, atomic Markdown save, standalone HTML export, Word `.docx` import/export, and CLI Markdown export with layout/resources reporting and PNG image extraction.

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
│   │                (reads DOCX parts via shrinkpretty's archive reader and
│   │                extracts embedded images as PNG when requested)
│   ├── md_export.c  --export-md dispatcher: DOCX/image/Markdown/plain-text to
│   │                Markdown, stb_image PNG conversion, appended layout/resources report
│   ├── app.h/.c     state, layout, PUI callbacks (keys/mouse/wheel/close),
│   │                clipboard copy/cut/paste, file open/save/save-as/export,
│   │                DOCX import on open, dirty guard, headless --html/--docx/--import-docx/--export-md
│   └── draw.c       source pane (line numbers, selection, caret, scrollbar),
│                    preview display-list renderer, Inspector (stats/outline/
│                    markdown help/shortcuts)
├── examples/sample.md
├── docs/screenshot-docpretty.png, screenshot-docpretty-dark.png
├── build.ps1, build.sh, run.ps1, run.sh
├── README.md, NOTICE, LICENSE
```

The native build compiles 16 sources: `doc`, `docx`, `docx_import`, `md_export`, `app`, `draw`, mdpretty's `md` and `layout`, shrinkpretty's `archive`/`deflate`, `pc`, and the five shared prettyui units (`font`, `gfx`, `x11`, `pui`, `pui_modal`). `layout.c` carries stb_image's implementation for preview/export decoding and `pui.c` carries stb_image_write's PNG encoder; `docx.c`/`docx_import.c` are docpretty's original OOXML writer/reader and XML parser, `md_export.c` is the original Markdown-export/report layer, reusing only shrinkpretty's Apache-2.0 ZIP/DEFLATE code, mdpretty's parser and the public-domain/MIT stb image headers, so no office suite or ZIP library is linked. `build.sh` links the same units for Linux and can invoke `build.ps1` through PowerShell when no native `andoc` is on PATH.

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
| Markdown export suite on Linux ELF (`--export-md` DOCX with embedded PNG+JPEG+reused image: PNG assets saved beside output with deterministic names, reuse deduplicated, links in original order, extracted PNGs validated for RGBA dimensions 60×40 and re-encoded JPEG 80×50, report page/sections/margins/styles/fonts/content counts/table dims/image source+channels; no-image DOCX single file; standalone PNG/JPEG → Markdown+PNG report; Markdown passthrough with structure/link/image stats; plain-text passthrough/report; default `.md`→`.export.md`, `.txt`/`.docx`→`.md` naming; `--to-md=` alias; nested output directory/assets; clear error-code matrix — exit 1 missing input, exit 3 unrecognized binary/PDF/PPTX/WebP, exit 4 corrupt DOCX/missing Word part/damaged PNG/damaged text with binary, exit 5 encrypted DOCX/encrypted PDF/OLE compound file, all with specific messages and no output written; missing-value/extra-positional/conflicts exit 2; help; existing `--import-docx` unchanged) | 51 | Pass |
| Markdown export and image extraction under gcc ASan/UBSan (DOCX with embedded PNG/JPEG, standalone JPEG, Markdown/text, plain DOCX; output compared to optimized report) | 4 runs | Pass, no sanitizer findings |
| Native Windows Markdown export suite (copied `docpretty.exe --export-md`: DOCX image extraction/PNG dimensions/links/report; Markdown+PNG byte-identical to ELF reference; JPEG input; Markdown `.export.md` default/report; plain text; missing input exit 1; unsupported binary/PDF exit 3; damaged DOCX/PNG exit 4; encrypted DOCX/PDF exit 5 with clear messages and no outputs; missing-value/extra positional exit 2; help) | 23 | Pass |
| Issue #3 regression suite on Linux ELF (malformed `word/document.xml` with unclosed attribute value or unescaped `<` in text -> exit 4 `damaged or unreadable .docx` with parser detail, no crash, no output file; `--import-docx` rejects the same cleanly; footnote fixture: `[^1]`/`[^2]` markers in place, `[^1]:` definition preserving escaped literal `**` and bold formatting, multi-paragraph `[^2]:` joined, separator/unused footnotes omitted, missing `[^9]` definition noted in report, blank line before definitions; `--export-md` report states 3 references/2 definitions/1 missing; OLE compound document named `.docx` -> exit 5 password-protected/legacy message and no output; normal DOCX export regression) | 15 | Pass |
| Issue #3 regression suite on native Windows (copied `docpretty.exe`: malformed XML variants return clean exit 4 rather than heap-corruption crash `0xC0000374`, parser details/no output; `--import-docx` clean failure; imported footnotes/markers/definitions/missing-definition blank line; exported footnote document Markdown byte-identical to ELF reference and report line correct; OLE `.docx` exit 5 message/no output; normal export still succeeds) | 13 | Pass |
| Issue #3 importer/exporter under gcc ASan/UBSan + LeakSanitizer (malformed attribute/unclosed XML, OLE `.docx`, footnote DOCX, embedded-image DOCX, plain DOCX export; plus 120 deterministic damaged-DOCX variants fuzzed) | 6 runs + 120 variants | Pass, no sanitizer findings/leaks, no crashes or hangs |
| Synthetic X11 GUI flow on WSLg (Shift+End selection + clipboard copy; type/undo/redo + Ctrl+S verifying disk contents; Ctrl+E HTML export to derived path; Ctrl+Shift+S prompt cancel; dirty `*` title; Ctrl+N dirty confirm cancel; save after cancelled new; Ctrl+Q; untitled Ctrl+S prompt saves `untitled.md`; Ctrl+O picker cancel; clean Ctrl+Q) | 11 | Pass on dev gcc, built Linux ELF and ASan/UBSan (html-export flow before DOCX addition) |
| Native CLI/render/window suite (version/help; headless --html sample output including heading/strong/table/image/fenced-code; missing file exit 1; usage/conflict/exit-2 cases; light/dark/minimum/empty/missing-input/large-README renders; window launch) | 20 | Pass (re-run after DOCX build) |

The engine test verifies HTML output contains a complete wrapper, escaped text, heading, strong/em, inline code escaping, unordered/ordered lists, blockquote, language-tagged fenced code, table alignment, image/link tags and `<hr>`. The DOCX suite checks the package in-process and with the workspace's bundled `python-docx`: the native and Linux exports open with 29 paragraphs, one 3×3 table and one section, and are byte-identical. The import suite verifies both directions and fixture interoperability: our exported sample re-imports to 48-check Markdown whose `import→export→import` cycle is byte-stable and which renders through the HTML exporter; a separately generated python-docx document (Heading 1, bold/italic runs, Quote, ListBullet/ListNumber, table, Unicode) imports identically on Linux ELF and native Windows. Native and ELF DOCX import outputs are byte-identical. The GUI driver reads the actual X11 clipboard and verifies saved Markdown and exported HTML on disk; renders are pixel-readable in `docs/`. Sizes with the current build: native `docpretty.exe` 1,674,240 bytes (~1.67 MB), Linux ELF 866,848 bytes (~867 KB) — includes mdpretty's parser/layout/image code, the ZIP/DEFLATE reader/writer for DOCX import/export, the footnote reader/writer and the Markdown-export/PNG-extraction layer.

### License

Original docpretty code is Apache-2.0 (see [`LICENSE`](LICENSE)); it reuses mdpretty's Apache-2.0 `md.c`/`layout.c` and shrinkpretty's Apache-2.0 `archive.c`/`deflate.c` ZIP/DEFLATE reader-writer for `.docx` import/export. See [`NOTICE`](NOTICE) for stb attribution and the reused-engine note.
