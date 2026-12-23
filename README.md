<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="assets/segmenta-logo-darkmode.png" />
    <source media="(prefers-color-scheme: light)" srcset="assets/segmenta-logo.png" />
    <img src="assets/segmenta-logo.png" alt="Segmenta logo" width="420" />
  </picture>
</p>

# Segmenta

A lightweight, zero-dependency C CLI that generates human-readable `.sgm` index cards for **C**, **Rust**, and **Seacount** codebases.

Each source file gets a concise card under `segmenta_contents/` so you (or anyone jumping into a codebase) can see what a file imports, what uses it, what types and functions it defines, and any notes you've written about it—without opening the source file.

## Features

- **Zero dependencies** — pure C11 and POSIX, compiles in under a second.
- **Multi-language** — supports **C** (`.c`, `.h`), **Rust** (`.rs`), and **Seacount** (`.scnt`, `.rvrh`).
- **Reverse dependencies** — automatically computes a `Used By` list for every file in the project.
- **Incremental updates** — hashes file contents (FNV-1a) and checks `git status` so unchanged files aren't re-parsed.
- **Preserves your notes** — `desc:` fields you add (via CLI or by editing `.sgm` files directly) survive re-runs of `annotate`; notes for removed symbols are saved under `Orphaned Notes` instead of being lost.

## Installation

Requires a C11 compiler (`cc`/`gcc`/`clang`) and `make`:

```sh
git clone https://github.com/shantanubaddar/segmenta.git
cd segmenta
make
make install   # installs to ~/.local/bin/segmenta
```

Make sure `~/.local/bin` is on your `PATH`. You can also run the test suite with:

```sh
make test
```

## Commands

| Command | What it does |
| --- | --- |
| `segmenta initialise` | Creates `segmenta_contents/directory.sgm` listing all tracked source files. |
| `segmenta list` | Prints `directory.sgm`. |
| `segmenta annotate [<project>\|<file>] [--all]` | Generates or updates `.sgm` cards while preserving your notes. |
| `segmenta describe <file>` | Prints the `.sgm` card for `<file>` (also works as `segmenta <file> describe`). |
| `segmenta describe --write <file> "<desc>"` | Sets the file-level description on `<file>`'s card. |
| `segmenta describe --write <file> <sym> "<desc>"` | Sets the description for a function or type on `<file>`'s card. |
| `segmenta find <symbol>` | Searches all `.sgm` cards for matching types or functions. |
| `segmenta status` | Shows which cards are fresh, stale, or missing. |

## Example Output (Running Segmenta on Itself)

### 1. List tracked files (`segmenta list`)

```text
# segmenta
# Segmenta Project Directory

commands.c | src/commands.c | c
deps.c | src/deps.c | c
main.c | src/main.c | c
parse_c.c | src/parse_c.c | c
parse_rust.c | src/parse_rust.c | c
parse_seacount.c | src/parse_seacount.c | c
project.c | src/project.c | c
segmenta.h | src/segmenta.h | c
sgm_io.c | src/sgm_io.c | c
util.c | src/util.c | c
```

### 2. Inspect a file card (`segmenta describe main.c`)

```text
# Segmenta Card
file: src/main.c
lang: c
hash: 08f29c3fcfe4d35e
desc: 

## Imports
- "segmenta.h"
- <stdio.h>
- <string.h>

## Used By
(none)

## Types & Structs
(none)

## Functions
- print_usage
  sig: static void print_usage(void)
  params: void
  returns: static void
  desc: 
- main
  sig: int main(int argc, char **argv)
  params: int argc, char **argv
  returns: int
  desc: 
```

### 3. Reverse dependencies & preserved notes (`segmenta describe deps.c` / `segmenta.h`)

Running `segmenta describe --write deps.c "Resolves cross-file imports into reverse Used By lists"` adds a persistent note to `src/deps.c.sgm`, while `src/segmenta.h.sgm` automatically tracks every file that includes it:

```text
# Segmenta Card
file: src/segmenta.h
lang: c
hash: baceaedea8f3ebaa
desc: 

## Imports
- <stdbool.h>
- <stddef.h>
- <stdint.h>

## Used By
- src/commands.c
- src/deps.c
- src/main.c
- src/parse_c.c
- src/parse_rust.c
- src/parse_seacount.c
- src/project.c
- src/sgm_io.c
- src/util.c
```

### 4. Search symbols & check status

```sh
$ segmenta find parse_c_source
[src/parse_c.c] void parse_c_source(const char *src, SgmCard *card)
[src/segmenta.h] void parse_c_source(const char *src, SgmCard *card)

2 matches found.

$ segmenta status
Project 'segmenta': 10 fresh, 0 stale, 0 missing (10 total).
```

## Contributing

Contributions are welcome—whether it's adding support for a new language or improving C, Rust, or Seacount parsing. See [CONTRIBUTING.md](CONTRIBUTING.md) for a quick guide.

## License

Segmenta is licensed under the **GNU General Public License v3.0**. See [LICENSE](LICENSE) for details.

---

An ASCII version of the logo lives in [assets/logo.txt](assets/logo.txt).
