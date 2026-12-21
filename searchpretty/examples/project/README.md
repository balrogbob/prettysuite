# Sample project

A tiny tree for trying `searchpretty`:

```powershell
.\run.ps1                       # queries "parse" in *.c;*.h
.\run.ps1 -Query parse_number -Files "*.c;*.h"
.\run.ps1 -Mode regex -Query "parse_[a-z]+"
.\run.ps1 -Query Search -Mode text -Files "*.md"
```

Try selecting results with the mouse or arrow keys; the preview shows the
surrounding lines, and Enter (or the Open button) opens the match in
`editpretty` at that line.
