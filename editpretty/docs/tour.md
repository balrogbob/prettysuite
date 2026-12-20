# editpretty

**A calm little code editor with syntax highlighting, a Markdown preview and a built-in AndoC compile button.** It began as a copy of the `mdpretty` viewer and grew an editor around it.

> Write a C file, press **F9**, and read the compiler's answer right under your code — no terminal tab required.

## Made for small C projects

editpretty edits text directly in its own buffer, saves with `Ctrl+S`, and calls **AndoC** to compile the open `.c` file. Errors are coloured in the build panel, marked with a red dot in the gutter, and the cursor jumps to the first one.

- **Syntax highlighting** for C, C++, Python, JavaScript, TypeScript, Rust, Go, Java, C#, shell, JSON, HTML, CSS, Markdown, YAML and SQL
- **Editing that feels familiar** — selection, auto-indent, brace-aware newlines, block indent and dedent, undo/redo, and smart Home
- **A system clipboard that reaches Windows** — copy in a Windows app and paste into editpretty, or copy from editpretty and paste anywhere on the host
- **A build panel** that shows the exact commands, compiler output and how long the build took
- **Markdown preview** for `.md` files, powered by the same layout engine as mdpretty

```c
#include <stdio.h>

static int square(int n)
{
    return n * n;
}

int main(void)
{
    for (int i = 1; i <= 5; i++) {
        printf("%d squared is %d\n", i, square(i));
    }
    return 0;
}
```

## Compiling the open file

Press **F9** (or click **Compile**). editpretty saves the file first, then runs AndoC twice: once to compile the source to a temporary object, and once to link it with the Linux CRT, `libc` and `libm`.

| Result | What you see |
| :--- | :--- |
| Success | A green **SUCCESS** pill, elapsed time, and a hint showing the binary path |
| Compile or link error | A red **FAILED** pill, the compiler output and a jump to the first error line |
| Not a `.c` file | An amber **INFO** panel explaining that AndoC builds C sources |
| AndoC unavailable | A clear message with the expected lookup locations |

> **Output location:** the executable is written next to the source file, with the `.c` suffix removed. `hello.c` becomes `hello`.

## Keyboard shortcuts

| Keys | Action |
| :--- | :--- |
| `Ctrl+O` | Open the file picker |
| `Ctrl+S` / `Ctrl+Shift+S` | Save / Save as |
| `Ctrl+N` | New untitled file |
| `F9` or `Ctrl+B` | Save and compile the open C file |
| `F8` | Toggle the build output panel |
| `F6` or `Ctrl+E` | Switch between Markdown source and preview |
| `Ctrl+Z` / `Ctrl+Shift+Z` | Undo / redo |
| `Ctrl+C` / `Ctrl+X` / `Ctrl+V` | Copy, cut and paste through the clipboard shared with Windows |
| `Ctrl+=` / `Ctrl+-` | Larger or smaller editor font (or preview zoom) |
| `Ctrl+Q` | Quit, asking to save unsaved work |

---

*Everything is drawn by the same software renderer as mdpretty: pure C, raw X11, no toolkit.*
