# mdpretty

**A calm, typographic Markdown viewer written in pure C.** No toolkit, no browser engine, no runtime — just a small software renderer, a hand-written Markdown parser, and the X11 wire protocol.

[See what it renders](#what-it-renders) · [Keyboard shortcuts](#keyboard-shortcuts) · [Design notes](#design-notes)

![mdpretty cover illustration: warm paper, a terracotta sun and a dark code card](cover.png)

## Why another Markdown viewer?

Most Markdown tools either live inside a browser or pull in a small universe of dependencies. `mdpretty` takes the other road: it opens a `.md` file in a resizable window and draws every pixel itself.

> The whole viewer is one native binary. Text is rasterized from TrueType outlines with `stb_truetype`, images are decoded with `stb_image`, and the interface is painted into an RGBA buffer before being sent to the display.
>
> There is no GTK, Qt, SDL, Cairo or Pango underneath — only libc and a little math.

It is a small program, but it sweats the details:

- **Typography first** — a measured reading column, generous spacing, serif display headings, optical margins and a real table of contents on wide windows.
- **Code that reads well** — fenced blocks get a dark panel, a language label and syntax highlighting for C-like languages, Python, shell, JSON, HTML, CSS, SQL, YAML and Markdown.
- **Both moods** — a warm paper theme for daylight and a deep slate theme for late nights. Press `T` to switch.
- **Yours to resize** — the card reflows as you drag the window edge; the sidebar folds away on narrow windows and the layout is rebuilt on the fly.

## What it renders

### Text and inline styles

Markdown should feel like text, not markup. This paragraph mixes **bold**, *italic*, ***bold italic***, ~~struck-through~~ words, `inline code`, a [link to the design notes](#design-notes) and a bit of `snake_case_that_stays_intact`. There is even a hard line break at the end of this line  
so the sentence continues right here.

Entities work too: &ldquo;quoted&rdquo; text, 5 &lt; 7 &amp;&amp; 7 &gt; 5, a non-breaking space, and a snowman ☃ who wandered in from DejaVu Sans.

### Lists, lists, lists

1. **Parsing** — block structure first, inline structure second.
2. **Layout** — a single pass turns the AST into lines and drawing operations.
   - Words wrap at spaces; long code spans split gracefully.
   - Headings record their position for the sidebar.
3. **Painting** — shapes are antialiased with signed distance fields and glyphs are cached per size.

- [x] Warm light theme
- [x] Dark theme
- [x] Smooth wheel scrolling
- [ ] Exporting to PDF *(not really the point)*

> **A note on nesting**
>
> Blockquotes can hold paragraphs, lists and even other quotes:
>
> > Simple things should be simple. A quote inside a quote gets its own tinted panel and accent bar.
>
> And then the outer quote carries on.

### Tables

| Feature | Light | Dark | Notes |
| :--- | :---: | :---: | ---: |
| Headings, lists, quotes | Yes | Yes | all six heading levels |
| Fenced code + highlighting | Yes | Yes | 10 language families |
| Tables with alignment | Yes | Yes | GFM pipe tables |
| Local images (PNG, JPEG) | Yes | Yes | decoded with `stb_image` |
| Remote images | — | — | shown as a labelled placeholder |

### Code with a little colour

```c
/* A tiny word-count helper, in the spirit of the viewer. */
#include <ctype.h>
#include <stddef.h>

size_t count_words(const char *text)
{
    size_t words = 0;
    int in_word = 0;

    for (const char *p = text; *p; ++p) {
        if (isspace((unsigned char)*p)) {
            in_word = 0;
        } else if (!in_word) {
            in_word = 1;
            words++;
        }
    }
    return words;
}
```

```python
from dataclasses import dataclass

@dataclass
class Heading:
    level: int
    title: str
    y: float = 0.0

def slugify(title: str) -> str:
    """Turn a heading into a GitHub-style anchor."""
    kept = (c.lower() if c.isalnum() else "-" for c in title.strip())
    slug = "".join(kept)
    while "--" in slug:
        slug = slug.replace("--", "-")
    return slug.strip("-") or "section"
```

```bash
# Build with AndoC and open the demo document inside WSL.
./build.sh
./mdpretty docs/demo.md

# Render a PNG offscreen, no display required.
./mdpretty --render docs/shot.png --width 1180 --height 820 docs/demo.md
```

## Keyboard shortcuts

| Key | What it does |
| :--- | :--- |
| `Ctrl+O` | Open the built-in file picker |
| `Ctrl+R` or `F5` | Reload the current file from disk |
| `T` | Toggle the light and dark themes |
| `Ctrl +` / `Ctrl -` | Zoom in and out; `Ctrl 0` resets |
| `↑` `↓` or `J` `K` | Scroll a little; wheel scrolling eases smoothly |
| `Space` / `Page Down` | Move one screen down (`Shift+Space` goes back) |
| `G` / `Home` `End` | Jump to the top or the bottom |
| `Q` or `Ctrl+Q` | Quit |

Inside the file picker, use the arrow keys to choose a folder or file, `Enter` to open it, `Backspace` to go up a folder, and `Esc` to close.

## Design notes

The project is split into a few quiet, single-purpose modules:

- **`md.c`** parses CommonMark-style blocks and GitHub-flavoured extras into an arena-allocated tree.
- **`font.c`** wraps `stb_truetype` with a glyph cache, fallback fonts and UTF-8 helpers.
- **`gfx.c`** is a small RGBA canvas: rounded rectangles, soft shadows, gradients, lines, images and text blending.
- **`layout.c`** turns the AST into a display list of rectangles, images and text runs — including highlighted code and auto-sized tables.
- **`x11.c`** speaks the X11 protocol over the display socket, so no `libX11` is linked.
- **`app.c`** owns the window chrome, scrolling physics, sidebar, file picker and event loop.

The build itself is deliberately boring:

```bash
# The build in one line (see build.ps1 / build.sh for the real thing)
andoc -O2 -std=c11 -I src --sysroot .sysroot -c src/app.c -o build/app.o
```

### Small details worth noticing

1. The reading progress bar lives along the bottom edge of the top bar.
2. Clicking a heading in **On this page** glides to that section; clicking an in-document link does the same.
3. Code blocks keep their own dark palette even in the light theme, like a little terminal window tucked into a page.
4. The window can be resized down to a narrow column; margins tighten and the sidebar disappears.
5. Pressing `Ctrl+O` opens a picker that only shows folders and Markdown-ish files.

## Getting started

The build uses [AndoC](https://github.com/balrogbob/AndoC) — a single-binary C11 compiler, assembler and linker — inside Ubuntu WSL. Fonts come from the Ubuntu and DejaVu packages already present on most desktops.

```bash
# From PowerShell: compile src/*.c with AndoC and link ./mdpretty
./build.ps1

# From PowerShell: launch it in WSLg
./run.ps1 -File docs/demo.md

# Or run the Linux binary directly inside WSL
./run.sh docs/demo.md
```

> **Requirements:** a 64-bit x86_64 Linux environment with an X11 display (WSLg works out of the box), `Ubuntu-R.ttf` and `DejaVu` fonts under `/usr/share/fonts/truetype`, and the AndoC compiler. On Windows, download AndoC and the build script takes care of the rest — the compiler itself is not stored in this repository.

## Colophon

`mdpretty` is written in C11 and is compiled here with AndoC. Fonts are rendered from TrueType outlines with the public-domain `stb_truetype`; image decoding and PNG writing use `stb_image` and `stb_image_write`.

---

*Thanks for reading. Open a file of your own and make it pretty.*
