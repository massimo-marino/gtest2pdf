# gtest2pdf

`gtest2pdf` is a small C++26 command-line tool that reads the console output of a
[GoogleTest](https://github.com/google/googletest) run and writes a **PDF 1.4** report with one
table row per test: its name, its result (`OK` in green, `Failed` in red, `Skipped` in blue) and the
time it took. It has no runtime dependencies beyond the C++ standard library, and it targets
**Linux, Ubuntu 24.04 or later** only.

```
           Test Name                  Test Result     Test Time
---------------------------------  -------------  ----------
MathTest.Addition                       OK              1 ms
MathTest.Modulo                       Failed           27 ms
Modes/ReaderTest.Kernel.../Pipe       Skipped           0 ms
...
**Total tests: 85 (75 OK, 10 Failed, 0 Skipped) | Total test suite time: 1945 ms (1.945 s)**
Googletest Report Generated on: 2026-12-13 11:45:17 CET
Comment: Nightly build #42
```

## Contents

1. [How it works](#how-it-works)
2. [Building, installing, uninstalling](#building-installing-uninstalling)
3. [Usage](#usage)
4. [Examples](#examples)
5. [Exit codes](#exit-codes)
6. [Project layout](#project-layout)
7. [Limitations](#limitations)

## How it works

The program is a three-stage pipeline: **parse → lay out → serialize**.

### 1. Parsing the log (`src/gtest_parser.*`)

The log is scanned line by line with a small state machine. No regular expressions are used (the
libstdc++ regex engine recurses on line length, and test output can contain very long lines).

* ANSI color escapes (logs produced with `--gtest_color=yes`) and `\r` are removed first.
* `[ RUN      ] Suite.Test` marks a test as *running*.
* `[       OK ] Name (N ms)`, `[  FAILED  ] Name (N ms)` and `[  SKIPPED ] Name (N ms)` finish the
  running test with the result `OK`, `Failed` or `Skipped` and the time `N ms`.
* Only lines that carry a trailing `(N ms)` count as results. This is what keeps the summary lists
  at the end of a run (`[  FAILED  ] Name`, `[  SKIPPED ] Name`, no timing) from being counted a
  second time.
* Value-parameterised failures, `[  FAILED  ] Foo/1, where GetParam() = 3 (2 ms)`, are recognised and
  reported under the name `Foo/1`.
* A test that started but never reported a result (crash, timeout, truncated log) is listed as
  `Failed` with the time `N/A`.
* Test output may contain anything, including text glued in front of a marker (a test that prints
  without a final newline).
* The suite's total time is taken from `[==========] N tests from M test suites ran. (T ms total)`.
  With `--gtest_repeat` the totals of all iterations are added. If the log has no such line
  (truncated log), the sum of the individual test times is used instead and the report says so.

### 2. Laying out the report (`src/report.*`)

* A4 pages, portrait or landscape (`--orientation`), 40 pt margins, Helvetica 10 pt.
* The table has three columns: `Test Name` (flexible width), `Test Result` and `Test Time`.
* The first row is the **header**; it is drawn again at the top of **every page** of a multi-page
  document. Its text (bold) is centered both horizontally and vertically in each cell.
* Each row holds the name, the result and the time, in that order. The result is drawn in green
  (`OK`), red (`Failed`) or blue (`Skipped`).
* Long test names are wrapped inside their cell (preferably after `.`, `/`, `_`, `:` or a space, or
  hard-wrapped as a last resort). A row is never split across pages.
* **All entries are vertically centered** in their cell: the text block of each cell is centered
  using the font's cap-height/descender, so single-line cells (result, time) stay aligned with
  multi-line names.
* After the table come three lines, in this order:
  1. `Total tests: <N> (<n> OK, <n> Failed, <n> Skipped) | Total test suite time: <T> ms (<S> s)`,
     printed in **bold**;
     the counts are those of the table rows, the time is the suite time reported by the log (the sum
     of the test times if the log has no `ran. (N ms total)` line), and `<S>` is the same time in
     seconds with three decimals;
  2. `Googletest Report Generated on: <local date and time>`;
  3. only if a comment was given, `Comment: <comment>` as the very last line.

  If they do not fit under the table they continue on a new page. Long lines are wrapped.
* Every page carries a `Page i of N` footer.

### 3. Writing the PDF (`src/pdf.*`)

The PDF is produced by a ~250-line writer with no third-party library. The file is a plain PDF
**1.4** document (`%PDF-1.4` header): catalog, page tree, a document info dictionary, and per page
one page object plus one uncompressed content stream, followed by a cross-reference table and
trailer. Text uses the standard-14 fonts Helvetica and Helvetica-Bold with `WinAnsiEncoding`, so
nothing has to be embedded; the width of every glyph is built in so that wrapping and alignment are
exact. UTF-8 input names are converted to WinAnsi (Windows-1252); characters outside that set are
shown as `?`.

The tool version is a `constexpr` in `src/main.cpp` (`kVersion`).

## Building, installing, uninstalling

**Requirements:** Linux (Ubuntu 24.04 or later), GNU make, and a **C++26-capable compiler**:
GCC 14 or newer (`-std=c++26`). Ubuntu 24.04's default `g++` is GCC 13, which predates C++26, so
install GCC 14 once:

```sh
sudo apt install build-essential g++-14
```

The Makefile picks `g++-15`, then `g++-14`, then `g++` automatically, and stops with an explanatory
message if the compiler found cannot do C++26. Use `make CXX=...` to choose another one.

All build products (objects and the binary) go to `build/`.

| Command | What it does |
|---|---|
| `make` / `make all` | Builds `build/gtest2pdf`. |
| `make strip` | Builds if necessary, then strips the symbols from `build/gtest2pdf` (smaller binary). |
| `make clean` | Deletes the `build/` directory. |
| `make install` | Installs the binary as `/usr/local/bin/gtest2pdf` (Ubuntu's default place for locally built programs). Use `sudo make install`. |
| `make uninstall` | Removes the installed binary. Use `sudo make uninstall`. |
| `make check` | Smoke test: converts every log in `samples/` in both orientations into `build/check/` and checks that the result is a PDF 1.4 file. |
| `make help` | Prints the targets and variables. |

Variables you can override on the command line:

| Variable | Default | Meaning |
|---|---|---|
| `PREFIX` | `/usr/local` | Installation prefix. |
| `BINDIR` | `$(PREFIX)/bin` | Directory the binary is installed in. |
| `DESTDIR` | *(empty)* | Staging root for packaging, e.g. `make install DESTDIR=/tmp/pkg`. |
| `BUILD_DIR` | `build` | Output directory. |
| `CXX` | newest `g++` found | C++ compiler. |
| `CXXFLAGS` | `-O2` + warnings | Compiler flags. |

Typical sessions:

```sh
make                       # build
make strip                 # optional: shrink the binary
sudo make install          # -> /usr/local/bin/gtest2pdf
sudo make uninstall

make install PREFIX=$HOME/.local     # per-user install, no root needed -> ~/.local/bin/gtest2pdf
```

## Usage

```
gtest2pdf [--help] [--version] <input_log_file> [output_pdf_file]
          [--orientation = {portrait | landscape}] [comment]
```

| Argument | Required | Description |
|---|---|---|
| `input_log_file` | yes | Text file with the console output of a GoogleTest run. |
| `output_pdf_file` | no | PDF to create. If omitted, it is the input path with its extension replaced by `.pdf` (`run.log` → `run.pdf`, `run.v2.txt` → `run.v2.pdf`), or with `.pdf` appended if there is no extension (`run` → `run.pdf`). The file is created next to the input file. |
| `--orientation` | no | `portrait` (default) or `landscape`. Accepted spellings: `--orientation=landscape`, `--orientation landscape` and `--orientation = landscape`. |
| `comment` | no | Free text printed as the last line of the report, prefixed with `Comment: `. It is the one extra argument that does **not** look like a `.pdf` path. It must be one quoted string (`"..."` or `'...'`). |
| `--help` | no | Prints the help text and exits. |
| `--version` | no | Prints the version and exits. |

Details worth knowing:

* With a single extra argument, `foo.pdf` (any case) is taken as the output file, anything else as
  the comment. With two extra arguments they are the output file and the comment, in that order.
* The comment must be quoted so that the shell passes it as one argument; an unquoted multi-word
  comment is rejected ("too many arguments"). If the quotes reach the program (because it was
  started without a shell), one matching pair is removed.
* A comment starting with `-` needs `--` in front of it: `gtest2pdf run.log -- "-3 flaky tests"`.
* The program refuses to overwrite its own input file and fails if no GoogleTest results are found.

## Examples

```sh
# Simplest form: writes gtest.pdf next to gtest.log
gtest2pdf gtest.log

# Explicit output file
gtest2pdf gtest.log results/report.pdf

# Landscape pages (all three spellings are equivalent)
gtest2pdf gtest.log report.pdf --orientation landscape
gtest2pdf gtest.log report.pdf --orientation=landscape
gtest2pdf gtest.log report.pdf --orientation = landscape

# A comment, with the output name derived from the input (-> gtest.pdf)
gtest2pdf gtest.log "Release build, commit 3f2a9c1"

# Everything together
gtest2pdf gtest.log report.pdf --orientation landscape 'Nightly build #42'

# In a CI job: run the tests, then render the log (even when tests failed)
./my_tests 2>&1 | tee tests.log; gtest2pdf tests.log tests.pdf "$(git rev-parse --short HEAD)"

# Help and version
gtest2pdf --help
gtest2pdf --version        # gtest2pdf 2.0.0
```

## Exit codes

| Code | Meaning |
|---|---|
| 0 | Report written (or `--help` / `--version` printed). |
| 1 | Runtime error: input missing or unreadable, no GoogleTest results in it, output not writable, output would overwrite the input. |
| 2 | Command-line usage error. |

The exit code does **not** reflect whether the tests passed; failed tests are simply reported in red.

## Project layout

```
Makefile              build, strip, clean, install, uninstall, check, help
README.md             this file
src/main.cpp          command line handling, version, file I/O
src/gtest_parser.*    log scanner
src/report.*          table layout and pagination
src/pdf.*             PDF 1.4 writer and Helvetica metrics
samples/*.log         sample GoogleTest console logs (used by `make check`)
build/                created by make: objects and the gtest2pdf binary
```

## Limitations

* Fonts are the PDF standard Helvetica pair, not embedded; the character set is WinAnsi
  (Western European). Other characters in test names print as `?`.
* Disabled tests (`DISABLED_`) are not run and are not named in a GoogleTest log, so they do not
  appear in the table.
* Only the plain console format is understood (not XML/JSON output).
* Only Linux is supported (the code uses POSIX `localtime_r`).
