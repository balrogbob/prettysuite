# bcpretty

**An expression calculator and unit converter — one small app covering the `bcpretty`/`unitspretty` roadmap slot.** It is part of [prettysuite](../README.md): pure C11, no GUI toolkit, no `libX11`, built on the shared `prettyui` shell and `prettycore` helpers. The expression parser/evaluator, unit table/conversion engine and UI are written from scratch; no calculator, expression-parser or units library is linked. There are no separate `bc`/`units`/`unitspretty` binaries.

![bcpretty Calculator view evaluating 2^10 + sqrt(9)](docs/screenshot-calculator.png)

<p align="center"><em>Calculator: <code>2^10 + sqrt(9)</code> → <code>1027</code>, with a result card, selectable history and an Inspector listing variables, operators, constants, functions and hints.</em></p>

![bcpretty Units view converting 10 km to mi](docs/screenshot-units.png)

<p align="center"><em>Units: <code>10 km to mi</code> → <code>6.21371192237 mi</code>, with dimension/base details, history and the complete unit-dimension reference in the Inspector.</em></p>

## Highlights

- **Calculator expression language.** Decimal/scientific numbers (`.5`, `5.`, `1.5e3`), `+ - * / % ^`, unary `+`/`-`, parentheses. `^` is right-associative and binds tighter than unary minus (`-2^2 = -4`, `2^3^2 = 512`, `2^-1 = 0.5`). Constants `pi`, `e`, `tau`, `phi`; `ans` holds the previous result (0 initially/reset). Functions: `sqrt cbrt abs fabs ln log log2 exp sin cos tan asin acos atan sinh cosh tanh asinh acosh atanh floor ceil round trunc sign deg rad` (one argument; trig uses radians, `deg`/`rad` convert), and `atan2(y,x) pow(x,y) min(a,b) max(a,b) hypot(a,b)` (two arguments). Domain errors (sqrt/log/asin/acos/acosh/atanh), division/modulo by zero, unknown names, wrong arity, bad syntax and non-finite results are reported with descriptive messages.
- **Variables and assignments.** `name = expression` defines or overwrites a variable in the Variables Inspector; names start with a letter or `_`, continue with letters/digits/`_`, are case-sensitive and at most 31 characters. Reserved names (constants, `ans`, functions) cannot be assigned. `ans` updates on every successful result (including assignments). Up to 64 variables; clear them with Reset (`Ctrl+L`) or by closing the app.
- **History.** Up to 20 expressions per view, newest first, with the expression and result shown in rows; click or keyboard-select rows, Enter loads the selected expression into the field, Up/Down in the field load older/newer expressions, and the wheel scrolls (selection stays visible). Errors never add history and keep existing rows usable; editing or selecting clears the error display.
- **Units mode (the `unitspretty` side).** A curated, from-scratch unit table with 14 dimensions: length, mass, time, temperature, information, area, volume, speed, angle, pressure, energy, power, force and frequency. Conversions use `to` (`10 km to mi`, `32 F to C`, `36 km/h to m/s`, `1 GiB to MiB`); arithmetic supports same-dimension `+`/`-` (result displayed in the left operand's unit) and scalar `*`/`/` (`10 km * 2`, `10 km / 2`), plus scalar-only arithmetic. Temperatures are affine and conversion-only; compound units are limited to built-in speed units (`m/s`, `km/h`, `mi/h`, `ft/s`, `kn`).
- **Inspector.** Calculator: selected expression/result/assignment details, live variable list, function/constant/operator reference and hints. Units: expression/result, dimension, canonical SI base value, display unit, full unit-dimension list and hints. Empty and error states are explicit.
- **Clipboard and reset.** `Ctrl+C` / Copy copies the selected numeric result (Calculator) or converted result line incl. unit (Units). `Ctrl+L` / Reset clears the active view's history and input; in Calculator it also clears variables and `ans`. Nothing is persisted.
- **Headless CLI.** `--eval EXPR` (Calculator) and `--convert EXPR` (Units) print one result line and exit 0, or print an error on stderr and exit 1. GUI options `--view calc|units`, `--expr EXPR`, `--theme`, `--width`, `--height`, `--render` mirror the other prettysuite apps.

## Quick start

This is the `bcpretty/` project in prettysuite, next to `../shared/` and `../vendor/andoc/`.

```powershell
cd prettysuite\bcpretty
.\build.ps1 -Clean                       # native Windows build -> .\bcpretty.exe
.\run.ps1                                # Calculator at an empty field
.\run.ps1 -Expr "2^10 + sqrt(9)"
.\run.ps1 -View units -Expr "10 km to mi"
.\bcpretty.exe --eval "x = 3 * 7"
.\bcpretty.exe --eval "sqrt(2) + pi"
.\bcpretty.exe --convert "32 F to C"
.\bcpretty.exe --convert "1 GiB to MiB"
.\bcpretty.exe --view units --expr "1 km + 500 m to m" --render units.png
```

The optional Linux/WSL build:

```bash
cd prettysuite/bcpretty
./build.sh
./run.sh                                  # Calculator at an empty field
./run.sh --expr '2^10 + sqrt(9)'
./run.sh --view units --expr '10 km to mi'
./bcpretty --eval '2^10 + sqrt(9)'
./bcpretty --eval 'x = 3 * 7'
./bcpretty --convert '32 F to C'
./bcpretty --convert '5 ft + 3 in'
```

Use `./bcpretty` on Linux/WSL instead of `.\bcpretty.exe`. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` forwards arguments (use `--expr='...'` for expressions with spaces in `run.sh` where needed).

### Runtime requirements

- **Native Windows:** Windows 10/11 x86_64. `bcpretty.exe` is self-contained apart from Windows system DLLs; BP provides the POSIX layer and BX the in-process X server. No WSL, X server or sysroot is needed.
- **Linux/WSL:** x86_64 Linux with X11/WSLg for an interactive window. The ELF links only `libc.so.6` and `libm.so.6`; `build.sh` / `-Target linux` uses a prepared sysroot.
- **Fonts:** Ubuntu and DejaVu under `/usr/share/fonts/truetype/` on Linux, or Segoe UI/Consolas/Georgia (then Arial/Courier/Times) from `%SystemRoot%\Fonts` on Windows.
- **AndoC:** the pinned Windows package is vendored at [`../vendor/andoc/`](../vendor/andoc/README.md), so no download is needed. `build.ps1` searches `..\vendor\andoc\andoc.exe`, legacy local placements, then `PATH`; override with `-Andoc` or `PRETTY_ANDOC` / `ANDOC` / `BCPRETTY_ANDOC`. `-Target linux` also needs `../.sysroot/` or `-Sysroot <dir>`.

## Command line

```text
bcpretty [options]                      GUI (starts in Calculator)
bcpretty --eval EXPR                    evaluate a Calculator expression; print one line
bcpretty --convert EXPR                 evaluate a Units expression; print one line
```

| Option | Meaning |
| :--- | :--- |
| `--eval EXPR` | Headless Calculator: variables start empty, `ans = 0`; prints the formatted numeric result (assignment prints its value); errors exit 1 with a message on stderr. Cannot combine with `--convert`, `--expr`, `--view` or `--render` |
| `--convert EXPR` | Headless Units: prints the formatted result line (with unit when present); errors exit 1. Same conflict rules |
| `--view calc\|units` | Initial GUI view (default `calc`) |
| `--expr EXPR` | Initial GUI expression for the active view, evaluated at startup; in-app errors show in the card/Inspector and exit 0; max 255 bytes |
| `--theme light\|dark` | GUI start theme (default `light`) |
| `--width N`, `--height N` | GUI/render size (default 1100×760, minimum 900×600) |
| `--render OUT.png` | Render the current GUI state offscreen and exit |
| `--version`, `--help` | Version / full usage, expression and unit reference, GUI keys |

`--option=value` is accepted for value options. Unexpected positional arguments, unknown options, bad values, missing values, overlong `--expr` and conflicting actions exit 2. Headless evaluation errors exit 1; the GUI shows in-app errors and exits 0 (except render I/O failures). `--render` writes only the PNG; no input files are read or written. `--theme`, `--width` and `--height` are accepted but ignored by `--eval`/`--convert`.

## Calculator reference

```text
expression := term (('+' | '-') term)*
term       := unary (('*' | '/' | '%') unary)*
unary      := ('+' | '-') unary | power
power      := primary ('^' unary)?            right-associative
primary    := number | '(' expression ')' | IDENT | IDENT '(' args ')'
assignment := IDENT '=' expression            one assignment per input
```

- **Numbers:** decimal digits with optional fraction and exponent (`1`, `.5`, `5.`, `1e3`, `1.5e-2`). No hex/binary/octal, underscores, `inf`/`nan` literals, complex numbers, fractions or bitwise operators.
- **Formatting:** results use 12 significant digits (`%.12g`), normalized `-0` to `0`; negative exponents print like `1e-05`, large values like `1e+20`. `0.1 + 0.2` displays `0.3`. Copy copies this formatted numeric string.
- **Functions:** see the list in Highlights; all use C math semantics. `sin/cos/tan` take radians; `asin/acos/atan/atan2` return radians; `deg(x)` = x·180/π, `rad(x)` = x·π/180. `log` is base 10, `ln` natural, `log2` base 2. `%` is `fmod` (sign of the dividend); `^` uses `pow`.
- **Constants:** `pi` (3.141592653589793…), `e`, `tau` (2π), `phi` ((1+√5)/2). `ans` is the previous result (0 before the first result or after Reset); it is not editable in the Variables list.
- **Variables:** assignment names are case-sensitive; `x` and `X` are different. Assignments update the Variables Inspector immediately on success. Failed assignments do not change variables, `ans` or history. If 64 variables are already defined, assigning a new name reports `too many variables (max 64)`.
- **Errors:** descriptive messages such as `unknown variable 'q'`, `unknown function 'foo()'`, `sqrt() expects 1 argument, got 2`, `sqrt() of a negative number`, `ln() of a non-positive number`, `asin() argument outside [-1, 1]`, `division by zero`, `modulo by zero`, `result is not finite`, `number is out of range`, `cannot assign to reserved name 'pi'`, `unexpected trailing text near '...'`.
- **Scope:** one expression/assignment per evaluation; no statements separated by `;`, no user-defined functions, no arrays/lists, no memory registers beyond named variables, no exact rational/BigInt arithmetic.

## Units reference

```text
expr     := term (('+' | '-') term)*
term     := factor (('*' | '/') factor)*
factor   := ['+'|'-']... number [unit]        // unary signs allowed
expr     := ... ('to' unit)?                  // optional final conversion
```

- **Quantities** are a number followed by a unit (`10 km`, `32 F`, `-40 C`, `36 km/h`). Use a space between number and unit and before `to`; unit names are case-sensitive (`B` byte vs `b` bit, `m` meter vs `M` absent). A number without a unit is a scalar.
- **Conversions:** `quantity to UNIT` requires compatible dimensions; `10 km to mi`, `1 GiB to MiB`, `36 km/h to m/s`, `32 F to C`. `to` appears at most once at the end. Output displays the numeric value (12 significant digits) and canonical unit symbol.
- **Arithmetic:** `+`/`-` between quantities of the same dimension, with the result displayed in the left operand's unit (`5 ft + 3 in` → `5.25 ft`; `1 h + 30 min` → `1.5 h`); `to` after arithmetic converts the result (`1 km + 500 m to m` → `1500 m`). Scalar `*`/`/` scales a quantity (`10 km * 2` → `20 km`, `2 * 10 km`, `10 km / 2`), and scalar-only arithmetic works (`2 * 3` → `6`). Multiplying/dividing two quantities, dividing by a quantity, mixing scalars and quantities with `+`/`-`, and temperature arithmetic are errors; use conversion for temperatures (`32 F + 1 F` is an error).
- **Dimensions and units (aliases in parentheses):**
  - length (base `m`): `m` (meter/metre…), `mm`, `cm`, `km`, `in` (inch…), `ft` (foot/feet), `yd`, `mi`, `nmi`;
  - mass (base `kg`): `mg`, `g`, `kg`, `t` (tonne), `oz`, `lb` (lbs/pound…), `st` (stone);
  - time (base `s`): `ms`, `s` (sec/second…), `min`, `h` (hr/hour…), `d` (day), `week`, `month`/`mo` (= 30.4375 days), `year`/`yr` (= 365.25 days);
  - temperature (base `K`): `C` (celsius/degC), `F` (fahrenheit/degF), `K` (kelvin), `R` (rankine) — affine conversion only;
  - information (base byte): `bit`/`b` (= 1/8 B), `B`, `KB` (1000), `MB`, `GB`, `TB`, `KiB` (1024), `MiB`, `GiB`, `TiB`;
  - area (base `m2`): `m2`/`sqm`, `cm2`, `km2`, `ha`, `acre`, `sqft`/`ft2`, `sqmi`/`mi2`, `sqyd`/`yd2`;
  - volume (base `m3`): `m3`, `L` (liter/litre/l), `mL` (ml), `gal`, `qt`, `pt`, `cup`, `floz`;
  - speed (base `m/s`): `m/s` (mps), `km/h` (kph), `mi/h` (mph), `ft/s`, `kn` (knot);
  - angle (base `rad`): `rad`, `deg` (degree), `grad`, `turn`;
  - pressure (base `Pa`): `Pa`, `kPa`, `MPa`, `bar`, `mbar`, `atm`, `psi`, `mmHg`, `torr`;
  - energy (base `J`): `J`, `kJ`, `MJ`, `cal`, `kcal`, `Wh`, `kWh`, `BTU`;
  - power (base `W`): `W`, `kW`, `MW`, `GW`, `hp`;
  - force (base `N`): `N`, `kN`, `lbf`, `kgf`;
  - frequency (base `Hz`): `Hz`, `kHz`, `MHz`, `GHz`.
- **Temperature math:** base is Kelvin: `C` = v·1 + 273.15, `F` = v·(5/9) + 255.3722222222222, `K` = v, `R` = v·(5/9). `32 F to C` = `0 C`, `-40 C to F` = `-40 F`, `100 C to K` = `373.15 K`. Negative temperature readings and unary signs on quantity literals are accepted; arithmetic involving temperatures is rejected.
- **Errors:** unknown unit, missing number/unit/target, incompatible dimensions in conversion or `+`/`-`, combining plain numbers with quantities, compound quantity `*`/`/`, temperature arithmetic, dividing by zero, non-finite numbers, trailing text and unsupported characters/parentheses. There are no compound-unit expressions beyond built-in speed symbols, no parentheses in Units mode, and no unit prefixes generated automatically (e.g. `1000 m` stays `1000 m`, not `1 km`).

## Using the GUI

### Layout

- **Topbar:** **Reset** (`Ctrl+L`) clears the active view's history/input and in Calculator variables/`ans`; **Copy** (`Ctrl+C`); theme toggle (`F2`/`Ctrl+T`). Title shows `bcpretty — Calculator` or `bcpretty — Units`; the chip shows `calc` or `units`.
- **Toolbar:** **Calculator** / **Units** chips (also keys `1`/`2` / `Ctrl+1`/`Ctrl+2`); hint line.
- **Expression row:** field (monospace, focused at startup; click or switch views to focus), **Clear** (empties only the field and focuses it), **Evaluate** (evaluates the field). Placeholder text differs by view.
- **Result card:** `RESULT` label; error title/message; or selected history entry's expression, large primary result, and supporting lines (assignment/`ans`, variable/history counts; Units dimension/base and history count). Empty views show a title and examples.
- **History:** `HISTORY n of 20` header, selectable rows (expression left, result right), hover/selected/zebra styling, wheel scrolling and a scrollbar thumb when overflowing.
- **Inspector:** selected entry details; Calculator variables list and function/constant reference; Units dimension/base and full unit table; view-specific hints.
- **Empty/error states:** `No result yet` / `No conversion yet` with examples; errors show `Expression error` / `Conversion error` in the card and ERROR/INPUT in the Inspector while history remains visible and selectable.

### Mouse and keyboard

| Input | Action |
| :--- | :--- |
| `1` / `2` (not editing), `Ctrl+1` / `Ctrl+2`, toolbar chip | Switch Calculator / Units; clears the input/error and focuses the field |
| `Enter` (field) or **Evaluate** | Evaluate current view; success appends selected history (newest first), updates `ans`/variables or Units result |
| `Esc` (field) / `Esc` (not field) | Leave the field / clear the field and error |
| Left/Right, Home/End, Backspace/Delete, printable UTF-8 while focused | Edit the expression (up to 255 bytes) |
| Up/Down in focused field | Load older/newer history expression into the field and stay focused |
| **Clear** | Empty the field and focus it (history untouched) |
| Click history row or `Up`/`Down`/`PageUp`/`PageDown`/`Home`/`End` when not editing | Select a history row; clears an active error display |
| `Enter` (not editing) on a selected history row | Load that expression into the field and focus it |
| Wheel over the main panel | Scroll history and move selection to remain visible |
| `Ctrl+L` or **Reset** | Reset the active view: clear history/input; Calculator also clears variables and `ans` |
| `Ctrl+C` or **Copy** | Copy selected numeric result (Calculator) or converted result line (Units) |
| `Ctrl+Q` or window close | Quit (nothing is written except `--render`) |
| `F2` / `Ctrl+T` / theme button | Toggle light/dark theme |

### Behavior notes and limits

- **In-memory only:** histories, variables and `ans` are not saved; there is no config, expression file or export besides clipboard/`--render`. Reset is immediate (no confirmation) because nothing is written.
- **History:** 20 entries per view; the oldest drops when full. Selection is per view and persists across view switches; view switches clear the current input/error (Calculator variables persist until Reset). **Clear** is field-only; **Reset** is the full per-view reset.
- **Calculator:** one expression/assignment per input; 64 variables; no statement lists, user functions, arrays, exact rationals or bitwise/complex arithmetic. `ans` updates on every successful result including assignments. Function/constant/variable names are case-sensitive (except nothing; all lowercase built-ins).
- **Units:** curated single-dimension unit set; conversions and same-dimension `+`/`-`; scalar scaling; temperatures conversion-only; no compound unit algebra, auto-prefix selection, currency or live exchange rates. Month/year conversion factors are fixed averages (30.4375 days / 365.25 days), not calendar arithmetic. Speeds are provided as built-in single units.
- **Precision:** IEEE double math with 12-significant-digit display; not arbitrary precision. Errors are shown in-app with history kept; only `--eval`/`--convert` exit 1.

## Building, layout and tests

```text
bcpretty/
├── src/
│   ├── calc.h/.c    from-scratch Calculator expression parser/evaluator
│   │                (recursive descent; precedence/right-assoc power;
│   │                unary/parentheses; functions/constants/assignment;
│   │                finite/domain/arity errors; 12g formatting), and the
│   │                curated unit table + Units parser/evaluator
│   │                (dimensions, aliases, affine temperatures, conversions,
│   │                same-dimension +/-, scalar scaling, errors)
│   ├── app.h/.c     state, layout, per-view input/history, evaluation,
│   │                variables/ans, reset/copy, click/wheel/key handling,
│   │                headless --eval/--convert and GUI CLI
│   └── draw.c       toolbar/chips, expression row, result card, history,
│                    Calculator Variables + reference Inspector, Units
│                    reference Inspector, empty/error states
├── examples/calculations.txt
├── docs/screenshot-calculator.png, screenshot-units.png
├── build.ps1, build.sh
├── run.ps1, run.sh
├── README.md, NOTICE, LICENSE
```

```powershell
cd bcpretty
.\build.ps1 -Clean                        # native -> bcpretty.exe (about 1.09 MB)
.\build.ps1 -Target linux -Clean          # Linux ELF -> bcpretty (about 474 KB)
.\build.ps1 -Console                      # native console subsystem for debugging
```

`build.sh` builds Linux by default and accepts `windows` / `--console`; if a native `andoc` is not on `PATH` it invokes `build.ps1` through PowerShell interop. `run.ps1 -Wsl` launches the Linux ELF through WSLg; `run.sh` runs it directly. Native/Linux builds link calc, app, draw, pc and the five shared prettyui units (9 sources).

### Verification performed

The test sources live outside the repo (in the suite's `paint-test/` scratch directory); results:

| Suite | Checks | Result |
| :--- | :---: | :--- |
| Engine C test (gcc, `-Wall -Wextra`) | 231 | Pass |
| Engine under ASan/UBSan + LeakSanitizer | 231 | Pass, no findings/leaks |
| Native Windows engine harness (AndoC, same suite) | 231 | Pass |
| Synthetic X11 GUI flow (Calculator typing/Enter, Evaluate button, precedence/power/sqrt, assignments/`ans`, decimal formatting, constants, division-by-zero error, history click/Down/Home, Enter-load/re-evaluate; Units km→mi, F→C, same-dimension add, compound speed, binary units, incompatible-unit error, history click/Down, reset; view switch state persistence; Calculator reset clearing variables/ans; Ctrl+Q) | 26 | Pass on dev gcc, built Linux ELF and ASan/UBSan |
| Native CLI/render/window suite (version/help; `--eval` precedence/parentheses/unary/power/modulo/formatting/constants/deg/assignment/headless ans; `--convert` length/temperature/negative temperature/add/speed/info/energy/scalar; errors: division, sqrt domain, unknown variable, empty, incompatible addition, unknown unit, temperature arithmetic, empty convert; usage conflicts and bad options/values/argument; renders calc result, units result, conversion error, calc error, empty calc, empty units, dark assignment, minimum size; native window launch) | 51 | Pass |

The engine suite covers number formatting (`0`, `-0`, fractions, exponents, `inf`/`nan` formatting), precedence/associativity/parentheses, literal forms, all one- and two-argument functions, constants, variables/assignments/`ans`, variable lookup/reserved names, 40+ error cases, the unit table across all 14 dimensions (length, mass, time, temperature, info, area, volume, speed, angle, pressure, energy, power, force, frequency), temperature affine conversions at freezing/boiling/-40/absolute zero, arithmetic/scalar behavior, result fields/dim helpers and 25+ unit error cases. GUI copy checks read real X11 clipboard contents; renders are pixel-readable and in `docs/`.

### License

Original bcpretty code is Apache-2.0 (see [`LICENSE`](LICENSE)); see [`NOTICE`](NOTICE) for stb attribution and the AndoC build credit.


### Bitwise operators, radix literals/output and RPN mode (Round 245)

Calculator expressions now support exact integer bit operations and explicit bases:

- Literals: `0x`/`0X` hexadecimal, `0b`/`0B` binary and `0o`/`0O` octal; decimal/scientific literals remain unchanged. Results can be printed in bases 2..36 with `bcpretty --eval EXPR --base N` (also `--base=N`): 2 uses `0b`, 8 uses `0o`, 16 uses `0x` lowercase prefixes; base 36 uses digits/letters. Non-integer/out-of-exact-range values are rejected for non-decimal formatting (exit 1).
- Operators: bitwise AND `&`, OR `|`, left/right shifts `<<`/`>>` (count 0..63), unary complement `~`, and logical NOT `!`. `^` remains exponentiation for compatibility. Bitwise XOR is available as `xor(a,b)` or alias `bxor(a,b)`. Precedence follows C: shifts bind looser than `+`/`-`, then `&`, then `|`; parentheses always work.
- Values are checked as integers in the exact double range (±2^53); fractional operands give a clear error. Signed negative values use two's-complement-style integer results (`~5` = -6, `-7 & 3` = 1).
- Reverse-polish mode: `bcpretty --rpn "3 4 +"` (also `--rpn=...`) consumes whitespace-separated operands/operators on a stack and builds the equivalent expression, supporting `+ - * / % ^ & | << >> ~ ! neg xor bxor`, all base literals and `--base`. Stack underflow, leftover operands, empty input and non-finite/divide-by-zero errors are diagnosed. `--eval`, `--rpn` and `--convert` are mutually exclusive.
- Verification: `tests/test_bcpretty_engine.py` passes **59 checks on native Windows and Linux ELF**: 25 existing/new expression results, six rejection cases, seven base outputs, eleven RPN results, four RPN errors and three CLI conflict/range checks. Existing exponentiation, functions, unary signs and division regression-tested; all 23 Linux apps still compile.


### Configurable decimal output precision (Round 263)

`--precision N` (or `--precision=N`) with `--eval` or `--rpn` selects significant digits for base-10 output, 1..17 (default 12, matching prior behavior). `%g`-style formatting keeps compact fixed/scientific choice, trims insignificant trailing zeros and preserves nan/inf handling. `--precision` is rejected with exit 2 for non-decimal `--base`, `--convert`, GUI invocations or values outside 1..17/non-numeric. Integer/radix output stays exact under `--base`. Existing default and all other options are unchanged.

Verification: expanded `tests/test_bcpretty_engine.py` now passes **78 checks on native Windows and Linux ELF** (now also covering GUI precision via offscreen renders; see Round 267). Native Windows and Linux bcpretty rebuilt; all 23 Linux apps compile.


### GUI Calculator precision (Round 267)

`--precision N` now also applies to GUI Calculator output for `--expr`, primary results, assignments/ans and history cards; Units output remains unaffected. GUI startup accepts precision 1..17 (default 12), still rejects it with `--convert`, and invalid bounds exit 2 before a window/render is created. Verification: expanded `tests/test_bcpretty_engine.py` to **78 checks on native Windows and Linux ELF**: default/custom CLI and RPN decimals, trimming/high precision/bounds/conflicts plus 900×600 offscreen GUI renders at precision 4 and 12 that are valid PNGs and visibly differ. Both builds rebuilt; all 23 Linux apps compile.
