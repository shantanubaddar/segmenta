# Contributing to Segmenta

Contributions are very welcome! Whether you want to add support for a **new language** or **improve support for existing languages** (C, Rust, and Seacount), feel free to open an issue or pull request.

## Ways to Contribute

- **Add a new language** — Go, Python, Zig, C++, TypeScript, Odin, or whatever you use day to day.
- **Improve existing language support** — handle tricky syntax edge cases, improve reverse-dependency resolution (`Used By`), or refine extracted signatures and types.
- **Fix bugs or polish the CLI** — better diagnostics, card I/O edge cases, or test coverage.

Segmenta aims to stay **lightweight and zero-dependency** (plain C11 + POSIX), so parsers should remain self-contained lexical scanners rather than pulling in external parser libraries.

## Adding Support for a New Language

Adding a language only touches a few places:

1. **`src/segmenta.h`** — add a `LANG_<NAME>` variant to the `Lang` enum and declare `parse_<lang>_source(const char *src, SgmCard *card)`.
2. **`src/util.c`** — map the language name and file extensions in `lang_to_str`, `lang_from_path`, and `lang_from_str`.
3. **`src/parse_<lang>.c`** — implement `parse_<lang>_source` to populate `card->imports`, `card_add_type(...)`, and `card_add_func(...)` (use `StrBuf` for dynamic string building), and wire it into `parse_source_for_card` in `src/parse_seacount.c`.
4. **`src/deps.c`** — add a `resolve_<lang>_import` handler in `compute_reverse_deps` so `Used By` works across files.
5. **`Makefile`** — add `src/parse_<lang>.c` to `SRCS`.
6. **`tests/run_tests.py`** — add regression tests covering imports, types, functions, and edge cases.

## Building & Testing

Make sure your changes build cleanly with zero warnings and pass the test suite:

```sh
make clean && make
make test
```

Before opening a PR, it's also a good idea to verify with AddressSanitizer and UBSan:

```sh
cc -std=c11 -g -O1 -Wall -Wextra -Wpedantic -Werror -D_POSIX_C_SOURCE=200809L \
   -fsanitize=address,undefined src/*.c -o /tmp/segmenta_asan
python3 tests/run_tests.py /tmp/segmenta_asan
rm -f /tmp/segmenta_asan
```

## License

By contributing, you agree that your contributions will be licensed under the **GNU General Public License v3.0** (see [LICENSE](LICENSE)).
