# shrinkpretty examples

- `sample.zip` and `sample.tar.gz` contain the same small demo tree, built
  with shrinkpretty itself. They are useful for trying the viewer headless:

  ```bash
  ./shrinkpretty --list examples/sample.zip
  ./shrinkpretty --extract examples/sample.zip /tmp/sample
  ./shrinkpretty examples/sample.tar.gz
  ./shrinkpretty --render preview.png --select src/deflate.c examples/sample.zip
  ```

  Contents: `README.txt`, `hello.txt`, `notes/todo.md`, `src/deflate.c`,
  `src/archive.c`, `assets/preview.png` (an editpretty screenshot),
  `café-notes.txt`, and an empty folder.

- `source/` holds a few tiny files you can use to try the creation flow:
  launch shrinkpretty with no archive, press `Ctrl+N` (or **New**), mark
  entries in the picker, press **Next**, and choose an output name ending in
  `.zip`, `.tar`, `.tar.gz` or `.tgz`.

  ```bash
  cd examples/source
  ../../shrinkpretty --create ../my-first.zip folder notes hello.txt
  ```
