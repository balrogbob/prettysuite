# prettysuite shared libraries

First-party pure-C libraries shared by every prettysuite app. They are compiled
directly into each app by AndoC (no runtime `.so`/`.dll`); source stays in one
place so fixes and conventions propagate to every program.

```text
shared/
├── prettycore/     non-UI helpers: buffers, strings, paths, files, formatting, UTF-8
└── prettyui/       drawing, fonts, raw X11, themes, app shell, modals
    ├── src/        font.*, gfx.*, x11.*, theme.h, pui.*, pui_modal.*
    └── third_party/ stb_truetype.h, stb_image.h, stb_image_write.h + LICENSE
```

Both libraries are original Apache-2.0 code except `prettyui/third_party/` (stb,
public domain / MIT). Build with:

```text
-I shared/prettyui/src -I shared/prettyui/third_party -I shared/prettycore/src
```

and compile the needed `shared/prettyui/src/*.c` and `shared/prettycore/src/pc.c`
units alongside the app sources.

- [prettycore](prettycore/README.md)
- [prettyui](prettyui/README.md)
