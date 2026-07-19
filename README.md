# gtest2pdf

A small C++20 command-line tool that reads the console output of a
[GoogleTest](https://github.com/google/googletest) run and turns it into a
one-page-or-more PDF-1.4 report: a title heading, a table of test name /
result / time, the total suite run time, a generation timestamp, and an
optional free-text comment.

---

## 1. What it does

Given a text file containing the stdout of a `gtest` binary run (or a file
you've saved it to, e.g. `./my_tests > gtest.log`), `gtest2pdf` produces a
PDF-1.4 containing:

1. **A title heading**: `GoogleTest Report`, printed at the top of the first
   page.
2. **A table**, one row per test, with these columns in this order:
   | Test Name | Test Result | Test Time |
   |---|---|---|
   - **Test Result** is normalized to either `OK` or `Failed`, and is
     rendered in **green** for `OK` and **red** for `Failed`.
3. **A summary line** below the table: `Total suite run time: <N ms>`.
4. **A timestamp line**: `Googletest Report Generated on: <DD-MMM-YYYY HH:MM:SS>` (the moment
   the PDF was generated, not when the tests ran).
5. **An optional comment**, printed as the last line, if one was supplied on
   the command line.

The table automatically paginates (repeating the header row) if there are
more tests than fit on one page, and long test names wrap onto multiple
lines within their cell rather than overflowing into the next column. Text
within each row — including multi-line wrapped names — is vertically
centered using font-metrics-based baseline calculations for Helvetica.

### How it works (implementation details)

The whole program lives in a single file, `main.cpp`, organized in four
parts:

1. **Parsing (`parseGtestOutput`)**
   GoogleTest prints one line per finished test in the form:
   ```
   [       OK ] Suite.TestName (3 ms)
   [  FAILED  ] Suite.TestName (1 ms)
   ```
   and a final summary line:
   ```
   [==========] 12 tests from 3 test suites ran. (57 ms total)
   ```
   Two regular expressions (`std::regex`) pick these out:
   - `resultLineRe` matches `OK`/`FAILED` lines **that include a `(N ms)`
     suffix**. This is deliberate: GoogleTest also re-prints failed test
     names in its end-of-run summary (`[  FAILED  ] Suite.TestName`,
     *without* a time), and that summary line must **not** be counted as a
     second result — only lines with timing info are real per-test results.
   - `totalLineRe` extracts the total suite time from the `[==========] ...
     ran. (N ms total)` line.
   The parser is line-oriented and tolerant: it ignores every line it
   doesn't recognize (test suite banners, `[ RUN ]` lines, stray output your
   tests may print to stdout, etc.), so you can safely feed it the full,
   unfiltered console output of a test run.

2. **PDF generation (`PdfWriter`)**
   Rather than link against a third-party PDF library, `gtest2pdf` writes a
   valid PDF-1.4 file **by hand**, using only the [14 standard PDF
   fonts](https://en.wikipedia.org/wiki/PostScript_fonts#Standard_fonts)
   (Helvetica / Helvetica-Bold), so it needs nothing beyond the C++
   standard library:
   - `drawText(x, y, size, font, text, r, g, b)` emits a `BT ... Tj ET` text
     block into the current page's content stream, optionally preceded by an
     `r g b rg` fill-color operator (used for the green/red result text).
   - `drawLine(x1, y1, x2, y2, width)` emits a `m ... l S` stroke for the
     table's grid lines.
   - `beginPage()` starts a new content stream; the caller is responsible
     for pagination logic (see below).
   - `save(path)` serializes every object (`Catalog`, `Pages`, two `Font`
     objects, and one `Page`/content-stream object pair per page) into a
     single PDF byte stream with a correct **cross-reference (`xref`)
     table** and `trailer`, and writes it to disk. Everything is
     uncompressed ASCII, which keeps the code simple and the output easy to
     inspect/debug in a text editor.

3. **Layout (`generatePdfReport` + the `layout` namespace)**
   Column x-positions, margins, row height and font sizes are constants in
   the `layout` namespace. The function first draws the `GoogleTest Report`
   title, then walks the list of parsed tests, emitting one table row per
   test:
   - Test names longer than ~48 characters are wrapped onto multiple lines
     (`wrapText`), and the row height grows accordingly.
   - Row text (name, result, time) is vertically centered within the row
     using `centerBaselineOffset`, which accounts for Helvetica's
     cap-height/descent metrics so labels don't look top- or
     bottom-heavy within their cell.
   - Before drawing a row, it checks whether the row still fits above the
     bottom margin; if not, it closes the table grid on the current page,
     starts a new page, and redraws the header row.
   - Table borders are drawn as a set of vertical lines (column boundaries)
     and horizontal lines (row boundaries), collected as the rows are laid
     out and flushed per page.
   - After the last row, it prints the total-time line, the generation
     timestamp (via `<chrono>`/`localtime_r`), and the optional comment,
     spilling onto a new page if there isn't room.

4. **CLI handling (`main`)**
   See [Usage](#3-usage) below for the accepted argument forms. In short:
   the input log file is required; an output PDF path and/or a trailing
   comment are optional and disambiguated automatically.
   
---

## 2. Building, installing, uninstalling

**Target platform:** Linux, Ubuntu 24.04 or later, `g++` with C++20 support.
No third-party libraries are required — only the C++ standard library and
`<filesystem>`.

### Prerequisites

```bash
sudo apt update
sudo apt install build-essential
```

(`build-essential` provides a recent `g++` and `make`.)

### Makefile targets

Run `make help` at any time to see this summary:

| Target | Description |
|---|---|
| `make` / `make all` | Same as `make build`. |
| `make build` | Compiles `main.cpp` into the `./gtest2pdf` binary. |
| `make clean` | Removes the compiled binary (`./gtest2pdf`). |
| `make install` | Installs the binary to `$(BINDIR)` (default `/usr/local/bin`, the standard location for locally-built binaries on Ubuntu). Requires `sudo` when installing to the default prefix. |
| `make uninstall` | Removes the binary from `$(BINDIR)`. Requires `sudo` when uninstalling from the default prefix. |
| `make help` | Prints the list of available targets and usage notes. |

Variables you can override:
- `PREFIX` (default `/usr/local`) — install prefix; the binary goes to
  `$(PREFIX)/bin`.
- `DESTDIR` — staging root prepended to `PREFIX`, useful for packaging or
  testing installs without touching the real system
  (e.g. `make install DESTDIR=/tmp/stage`).
- `CXXFLAGS` — compiler flags (default `-O2 -Wall -Wextra -Wpedantic`).

### Build

```bash
make
```
This produces a `gtest2pdf` executable in the current directory.

### Install (system-wide, default location `/usr/local/bin`)

```bash
sudo make install
```

Install to a custom prefix instead (no `sudo` needed if you own the
directory):

```bash
make install PREFIX=$HOME/.local
```

### Uninstall

```bash
sudo make uninstall
```
or, matching whatever `PREFIX` you installed with:
```bash
make uninstall PREFIX=$HOME/.local
```

### Clean build artifacts

```bash
make clean
```

---

## 3. Usage

```
gtest2pdf <gtest_output_file> [output_pdf_file] [comment]
gtest2pdf <gtest_output_file> [comment]
```

- `<gtest_output_file>` — **required**. Path to a text file containing the
  console output of a GoogleTest run.
- `[output_pdf_file]` — **optional**. Where to write the PDF. Recognized
  when the argument ends in `.pdf` (case-insensitive). If omitted, the
  output path is derived from the input file name (its extension is
  replaced with `.pdf`, or `.pdf` is appended if it has no extension).
- `[comment]` — **optional**. A free-text string printed as the last line
  of the report, after the "Googletest Report Generated on" line. If exactly one extra
  argument is given and it does **not** look like a `.pdf` path, it's
  treated as the comment.

Because there's no dedicated flag to separate the output path from the
comment, `gtest2pdf` disambiguates by position and by whether an argument
ends in `.pdf`:

| Arguments given | Interpreted as |
|---|---|
| `input.log` | input only → output auto-named `input.pdf`, no comment |
| `input.log foo.pdf` | input + output path (ends in `.pdf`) → no comment |
| `input.log "some comment"` | input + comment (doesn't end in `.pdf`) → output auto-named |
| `input.log out.pdf "some comment"` | input + output path + comment |

### First, produce a GoogleTest log file

```bash
./my_test_binary > gtest.log
# or, to also see it on screen while capturing it:
./my_test_binary | tee gtest.log
```

### Examples

**1. Simplest form — input only.** Output is auto-named `gtest.pdf`:
```bash
gtest2pdf gtest.log
# PDF report written to: gtest.pdf
```

**2. Input with a custom output path:**
```bash
gtest2pdf gtest.log reports/nightly_run.pdf
# PDF report written to: reports/nightly_run.pdf
```

**3. Input with just a comment** (auto-named output — since `gtest.log`'s
extension is replaced with `.pdf`, this writes `gtest.pdf`):
```bash
gtest2pdf gtest.log "Run on feature/new-parser branch"
# PDF report written to: gtest.pdf
```

**4. Input, explicit output path, and a comment:**
```bash
gtest2pdf gtest.log gtest.pdf "this is a comment for the google test run"
# PDF report written to: gtest.pdf
```

**5. Typical CI one-liner:**
```bash
./run_all_tests > /tmp/gtest.log 2>&1
gtest2pdf /tmp/gtest.log "$CI_PROJECT_NAME" build/reports/test_report.pdf
```
(order between the output path and the comment doesn't matter for
correctness of *which one is which* — `gtest2pdf` figures it out from the
`.pdf` suffix — but the documented order above, `<output> <comment>`, is the
one to use for clarity.)

### Exit status

- `0` on success (a PDF was written).
- `1` if the arguments are invalid, or the input file can't be opened.
- A warning (not an error) is printed to stderr, and an otherwise-valid PDF
  with an empty table is still produced, if no recognizable GoogleTest
  result lines are found in the input file.

### Sample output

Running `gtest2pdf` on a log containing a mix of passing and failing tests
produces a report like this:

```
GoogleTest Report

Test Name                             Test Result   Test Time
MathTest.Addition                     OK             0 ms
MathTest.Subtraction                  OK             1 ms
MathTest.DivisionByZero               Failed         2 ms
MathTest.Multiplication               OK             1 ms

Total suite run time: 4 ms
Googletest Report Generated on: 18-Jul-2026 17:44:47
color check
```

— with `OK` rendered in green and `Failed` rendered in red in the actual
PDF.
