#!/usr/bin/env python3
"""Regression & end-to-end test suite for Segmenta."""

import os
import shutil
import subprocess
import sys
import tempfile

BIN = os.path.abspath(sys.argv[1] if len(sys.argv) > 1 else "./segmenta")
FAILED = 0
PASSED = 0


def run(cwd, *args):
    p = subprocess.run([BIN, *args], cwd=cwd, capture_output=True, text=True)
    return p.returncode, p.stdout, p.stderr


def check(name, cond, detail=""):
    global FAILED, PASSED
    if cond:
        PASSED += 1
        print(f"  [PASS] {name}")
    else:
        FAILED += 1
        print(f"  [FAIL] {name}" + (f": {detail}" if detail else ""))


def test_large_body_summarizers(base):
    print("1. Large body summarizers (C, Rust, Seacount)")
    d = os.path.join(base, "t1_summarizers")
    os.makedirs(d)
    items = ",".join(f"E{i}" for i in range(120))
    fields = ";".join(f"int a{i}" for i in range(120)) + ";"
    with open(os.path.join(d, "big.c"), "w") as f:
        f.write(f"enum BigE {{{items}}};\nstruct BigS {{{fields}}};\n")
    with open(os.path.join(d, "big.rs"), "w") as f:
        f.write(f"pub enum BigRs {{{items}}}\n")
    with open(os.path.join(d, "big.scnt"), "w") as f:
        f.write(f"@enum BigSc {{{items}}}\n")

    rc, out, err = run(d, "annotate")
    check("annotate succeeds with 120 compact items", rc == 0, err)
    for fname, sentinel in [("big.c", "E119"), ("big.c", "int a119"),
                            ("big.rs", "E119"), ("big.scnt", "E119")]:
        _, card, _ = run(d, "describe", fname)
        check(f"{fname} contains {sentinel}", sentinel in card, card[-120:])


def test_c_parser(base):
    print("2. C parser fixes")
    d = os.path.join(base, "t2_c")
    os.makedirs(d)
    with open(os.path.join(d, "real.h"), "w") as f:
        f.write("int helper(void);\n")
    with open(os.path.join(d, "test.c"), "w") as f:
        f.write(
            '/*\n#include "commented_out.h"\n*/\n'
            '#include "real.h"\n'
            '#define MULTI(x) \\\r\nint leaked_from_crlf_macro(int y);\r\n'
            'static struct Hidden { int x; } g_hidden;\n'
            'void attr_func(int x) __attribute__((noreturn));\n'
            'int c23_attr(int x) [[nodiscard]];\n'
            'void (*fp_var)(int x);\n'
            'extern "C" {\nvoid inside_extern_c(void);\n}\n'
            'static void fwd_and_def(int);\n'
            'static void fwd_and_def(int a) { (void)a; }\n'
        )
    rc, _, err = run(d, "annotate")
    check("C annotate succeeds", rc == 0, err)
    _, card, _ = run(d, "describe", "test.c")
    check("ignores #include in block comment", '"commented_out.h"' not in card, card)
    check("keeps real #include", '"real.h"' in card, card)
    check("strips CRLF macro continuation", "leaked_from_crlf_macro" not in card, card)
    check("captures static struct Hidden", "- struct Hidden" in card, card)
    check("captures __attribute__ function", "- attr_func" in card, card)
    check("captures C23 [[nodiscard]] function", "- c23_attr" in card, card)
    check("skips function pointer variable", "fp_var" not in card, card)
    check("captures function inside extern \"C\"", "- inside_extern_c" in card, card)
    check("deduplicates fwd decl + definition", card.count("- fwd_and_def\n") == 1, card)
    check("prefers definition parameter names", "params: int a" in card, card)


def test_rust_parser_and_deps(base):
    print("3. Rust parser & dependency fixes")
    d = os.path.join(base, "t3_rust")
    os.makedirs(os.path.join(d, "src", "sub"))
    os.makedirs(os.path.join(d, "src", "target"))
    with open(os.path.join(d, "src", "utils.rs"), "w") as f:
        f.write("pub fn util_fn() {}\n")
    with open(os.path.join(d, "src", "target", "arm.rs"), "w") as f:
        f.write("pub fn arm_init() {}\n")
    with open(os.path.join(d, "src", "sub", "child.rs"), "w") as f:
        f.write(
            'use crate::utils::util_fn;\n'
            'use crate::{target};\n'
            '#[doc = "the path[0] is {not a path attr}"]\n'
            'const CFG: Config = Config { a: 1 };\n'
            '\n'
            'pub fn swallowed_after_const() -> i32 { 42 }\n'
            'pub fn with_fn_generic<F: Fn(i32) -> i32>(f: F) -> i32 { f(1) }\n'
            'pub fn returns_where_word() -> Somewhere { todo!() }\n'
            'pub\nfn multiline_vis() -> i32 { 1 }\n'
            'pub struct WithFnBound<F: Fn(u32)> { pub f: F, pub cb: Result<fn() -> (), Err> }\n'
            'pub fn after_struct_with_fn_bound() -> i32 { 7 }\n'
            'pub fn escaped_quote() {\n'
            '    let q = \'\\\'\';\n'
            '    let s = "fn fake_inside_string() {}";\n'
            '}\n'
            'impl Display\nfor my_mod::MyType {\n    fn fmt(&self) {}\n}\n'
            'impl Foo for &mut my_mod::Bar<T> {\n    fn baz(&self) {}\n}\n'
        )
    rc, _, err = run(d, "annotate")
    check("Rust annotate succeeds", rc == 0, err)
    _, card, _ = run(d, "describe", "child.rs")
    check("fn after const struct literal parsed", "- swallowed_after_const" in card, card)
    check("generic Fn(i32) -> i32 fn parsed", "- with_fn_generic" in card, card)
    check("return type 'Somewhere' not truncated", "returns: Somewhere" in card, card)
    check("no double space in pub fn sig", "sig: pub fn swallowed_after_const" in card, card)
    check("multiline pub\\nfn sig is single-line", "sig: pub fn multiline_vis() -> i32\n" in card, card)
    check("struct WithFnBound fields preserved", "pub f: F, pub cb: Result<fn() -> (), Err>" in card, card)
    check("fn after WithFnBound parsed", "- after_struct_with_fn_bound" in card, card)
    check("escaped quote does not leak string", "fake_inside_string" not in card, card)
    check("multiline impl Display\\nfor MyType owner", "- MyType::fmt" in card, card)
    check("impl Foo for &mut my_mod::Bar<T> owner", "- Bar::baz" in card, card)

    _, util_card, _ = run(d, "describe", "utils.rs")
    check("crate::utils resolves from src/sub/child.rs", "- src/sub/child.rs" in util_card, util_card)
    _, arm_card, _ = run(d, "describe", "arm.rs")
    check("nested src/target/arm.rs is NOT skipped", "- arm_init" in arm_card, arm_card)


def test_seacount_parser(base):
    print("4. Seacount parser fixes")
    d = os.path.join(base, "t4_sc")
    os.makedirs(d)
    with open(os.path.join(d, "app.scnt"), "w") as f:
        f.write(
            '@define:ObjectRoot App {\n'
            '    const msg = "@start fake_in_string()";\n'
            '    const reg = "int::register(0x1) FAKE_REG;";\n'
            '    @start real_fn() {\n'
            '        const p = "C:\\\\";\n'
            '        const q = "still_real";\n'
            '    }\n'
            '    @start after_escaped_backslash() {\n'
            '    }\n'
            '}\n'
        )
    rc, _, err = run(d, "annotate")
    check("Seacount annotate succeeds", rc == 0, err)
    _, card, _ = run(d, "describe", "app.scnt")
    check("ignores @start inside string", "fake_in_string" not in card, card)
    check("ignores ::register inside string", "FAKE_REG" not in card, card)
    check("parses real_fn", "- App::real_fn" in card, card)
    check("parses fn after escaped backslash string", "- App::after_escaped_backslash" in card, card)


def test_single_file_annotate_and_notes(base):
    print("5. Single-file annotate & note merging")
    d = os.path.join(base, "t5_single")
    os.makedirs(d)
    open(os.path.join(d, "a.c"), "w").write("void fa(void) {}\n")
    open(os.path.join(d, "b.c"), "w").write("void fb(void) {}\n")
    run(d, "initialise")
    rc, out, _ = run(d, "annotate", "a.c")
    cards = sorted(os.listdir(os.path.join(d, "segmenta_contents")))
    check("single-file annotate only creates target card",
          rc == 0 and cards == ["a.c.sgm", "directory.sgm"], f"cards={cards} out={out}")

    # Note merging: deleting free fn foo() must NOT clobber Bar::foo
    d2 = os.path.join(base, "t5_merge")
    os.makedirs(d2)
    open(os.path.join(d2, "m.rs"), "w").write(
        "struct Bar;\nimpl Bar { fn foo(&self) {} }\nfn foo() {}\n"
    )
    run(d2, "annotate")
    run(d2, "describe", "--write", "m.rs", "Bar::foo", "BAR METHOD DESC")
    card_p = os.path.join(d2, "segmenta_contents", "m.rs.sgm")
    txt = open(card_p).read().replace(
        "- foo\n  sig: fn foo() -> ()\n  params: (none)\n  returns: ()\n  desc: ",
        "- foo\n  sig: fn foo() -> ()\n  params: (none)\n  returns: ()\n  desc: FREE FN DESC",
    )
    open(card_p, "w").write(txt)
    open(os.path.join(d2, "m.rs"), "w").write("struct Bar;\nimpl Bar { fn foo(&self) {} }\n")
    run(d2, "annotate")
    _, card, _ = run(d2, "describe", "m.rs")
    check("Bar::foo keeps its own desc", "desc: BAR METHOD DESC" in card, card)
    check("deleted free fn foo becomes orphan", "- foo: FREE FN DESC" in card, card)


def test_git_safety_and_monorepo(base):
    print("6. Git safety (quotes, injection, monorepo subdir)")
    pwn_marker = os.path.join(base, "PWNED")
    d_inj = os.path.join(base, f"bob's';touch {pwn_marker};'")
    os.makedirs(d_inj)
    open(os.path.join(d_inj, "a.c"), "w").write("void fa(void) {}\n")
    subprocess.run(["git", "init", "-q"], cwd=d_inj, check=True)
    run(d_inj, "initialise")
    rc, out, err = run(d_inj, "status")
    check("no shell error on single-quote path", rc == 0 and err == "", err)
    check("no command injection", not os.path.exists(pwn_marker))

    # Monorepo subdir git dirty detection
    mono = os.path.join(base, "monorepo")
    sub = os.path.join(mono, "packages", "pkg_a")
    os.makedirs(os.path.join(sub, "src"))
    subprocess.run(["git", "init", "-q"], cwd=mono, check=True)
    subprocess.run(["git", "config", "user.email", "t@t.local"], cwd=mono, check=True)
    subprocess.run(["git", "config", "user.name", "Test"], cwd=mono, check=True)
    src_f = os.path.join(sub, "src", "main.c")
    open(src_f, "w").write("int main(void) { return 0; }\n")
    subprocess.run(["git", "add", "."], cwd=mono, check=True)
    subprocess.run(["git", "commit", "-q", "-m", "init"], cwd=mono, check=True)
    run(sub, "annotate")
    open(src_f, "w").write("int main(void) { return 1; }\n")
    rc, out, _ = run(sub, "status")
    check("monorepo subdir detects git modified", "(git modified)" in out, out)


def test_cli_validation(base):
    print("7. CLI flag & argument validation")
    d = os.path.join(base, "t7_cli")
    os.makedirs(d)
    open(os.path.join(d, "a.c"), "w").write("void a(void) {}\n")
    run(d, "annotate")
    rc1, _, _ = run(d, "annotate", "--unknown-flag")
    rc2, _, _ = run(d, "annotate", "a.c", "extra.c")
    rc3, _, _ = run(d, "describe", "a.c", "extra.c")
    rc4, _, _ = run(d, "find", "a", "extra")
    check("rejects unknown annotate flag", rc1 != 0)
    check("rejects extra annotate arg", rc2 != 0)
    check("rejects extra describe arg", rc3 != 0)
    check("rejects extra find arg", rc4 != 0)


def test_c_preproc_quotes_and_attrs(base):
    print("8. C preprocessor strings, #if 0 apostrophes, C23 digit seps & attributes")
    d = os.path.join(base, "t8_c_more")
    os.makedirs(d)
    open(os.path.join(d, "edge.c"), "w").write(
        '#define BLOCK_OPEN "/*"\n'
        '#define LINE_NOTE 1 // mentions /* comment token\n'
        '#if 0\n'
        "Don't parse legacy prose\n"
        '#endif\n'
        'int c23_sep = 1\'000\'000 + 0xFF\'FF;\n'
        'struct __attribute__((packed)) PackedA { int a; };\n'
        'typedef struct { int b; } __attribute__((packed)) PackedB;\n'
        'struct alignas(16) AlignedC { int c; };\n'
        '__attribute__((always_inline)) static inline int fast_fn(int x) { return x; }\n'
    )
    rc, _, err = run(d, "annotate")
    check("C edge annotate succeeds", rc == 0, err)
    _, card, _ = run(d, "describe", "edge.c")
    check("captures struct PackedA", "- struct PackedA\n" in card, card)
    check("captures typedef PackedB (not __attribute__)",
          "- struct PackedB\n" in card and "struct __attribute__" not in card, card)
    check("captures struct AlignedC (not fn alignas)",
          "- struct AlignedC\n" in card and "- alignas\n" not in card, card)
    check("captures leading-attribute fast_fn",
          "- fast_fn\n  sig: static inline int fast_fn(int x)\n" in card, card)


def test_rust_arrays_extern_and_deps(base):
    print("9. Rust [T; N] arrays, extern blocks, super/self deps & trait note merging")
    d = os.path.join(base, "t9_rust_more")
    os.makedirs(os.path.join(d, "src", "sub", "deep"))
    open(os.path.join(d, "src", "utils.rs"), "w").write("pub fn root_util() {}\n")
    open(os.path.join(d, "src", "sub", "utils.rs"), "w").write("pub fn sub_util() {}\n")
    open(os.path.join(d, "src", "sub", "deep", "leaf.rs"), "w").write("pub fn leaf_fn() {}\n")
    open(os.path.join(d, "src", "sub", "child.rs"), "w").write(
        'use super::utils::sub_util;\n'
        'use self::child_sub;\n'
        'pub struct Digest([u8; 32]);\n'
        'const CMP_OK: bool = 1 < 2;\n'
        'macro_rules! gen_dummy ( () => { fn hidden_in_macro() {} }; );\n'
        'extern "C" {\n'
        '    pub fn c_ffi_open(path: *const i8) -> i32;\n'
        '}\n'
        'pub fn compute_hash(data: &[u8]) -> [u8; 32] {\n'
        '    fn inner_local() {}\n'
        '    [0; 32]\n'
        '}\n'
        'impl From<[u8; 32]> for Digest {\n'
        '    fn from(b: [u8; 32]) -> Self { Digest(b) }\n'
        '}\n'
        'impl From<&[u8]> for Digest {\n'
        '    fn from(s: &[u8]) -> Self { todo!() }\n'
        '}\n'
    )
    os.makedirs(os.path.join(d, "src", "sub", "child"))
    open(os.path.join(d, "src", "sub", "child", "child_sub.rs"), "w").write(
        "use super::super::super::utils::root_util;\npub fn cs() {}\n"
    )

    rc, _, err = run(d, "annotate")
    check("Rust more annotate succeeds", rc == 0, err)
    _, card, _ = run(d, "describe", "child.rs")
    check("preserves [u8; 32] return type",
          "sig: pub fn compute_hash(data: &[u8]) -> [u8; 32]\n" in card and "returns: [u8; 32]\n" in card, card)
    check("does not leak inner fn or macro fn",
          "inner_local" not in card and "hidden_in_macro" not in card, card)
    check("captures extern \"C\" fn", "- c_ffi_open\n" in card, card)
    check("captures impl From<[u8; 32]> for Digest", "params: b: [u8; 32]" in card, card)

    _, root_u, _ = run(d, "describe", "src/utils.rs")
    _, sub_u, _ = run(d, "describe", "src/sub/utils.rs")
    _, csub, _ = run(d, "describe", "child_sub.rs")
    check("super::utils links src/sub/utils.rs", "- src/sub/child.rs" in sub_u, sub_u)
    check("super::utils does NOT falsely link src/utils.rs",
          "- src/sub/child.rs" not in root_u, root_u)
    check("super::super::super::utils links src/utils.rs",
          "- src/sub/child/child_sub.rs" in root_u, root_u)
    check("self::child_sub links child/child_sub.rs",
          "- src/sub/child.rs" in csub, csub)

    # Signature-aware note preservation across multiple From<T> impls + no-space desc:
    card_p = os.path.join(d, "segmenta_contents", "src", "sub", "child.rs.sgm")
    txt = open(card_p).read()
    txt = txt.replace(
        "  params: b: [u8; 32]\n  returns: Self\n  desc: ",
        "  params: b: [u8; 32]\n  returns: Self\n  desc:FROM_ARRAY_NOTE",
    ).replace(
        "  params: s: &[u8]\n  returns: Self\n  desc: ",
        "  params: s: &[u8]\n  returns: Self\n  desc: FROM_SLICE_NOTE",
    )
    open(card_p, "w").write(txt)
    # Prepend a new From<u64> impl and swap order of the existing two
    open(os.path.join(d, "src", "sub", "child.rs"), "w").write(
        'pub struct Digest([u8; 32]);\n'
        'impl From<u64> for Digest { fn from(v: u64) -> Self { todo!() } }\n'
        'impl From<&[u8]> for Digest { fn from(s: &[u8]) -> Self { todo!() } }\n'
        'impl From<[u8; 32]> for Digest { fn from(b: [u8; 32]) -> Self { Digest(b) } }\n'
    )
    run(d, "annotate")
    _, card2, _ = run(d, "describe", "child.rs")
    check("From<&[u8]> keeps its own note after reorder",
          "params: s: &[u8]\n  returns: Self\n  desc: FROM_SLICE_NOTE" in card2, card2)
    check("From<[u8; 32]> keeps no-space note after reorder",
          "params: b: [u8; 32]\n  returns: Self\n  desc: FROM_ARRAY_NOTE" in card2, card2)


def test_cli_lifecycle_and_paths(base):
    print("10. CLI lifecycle, subdir paths, single-file Used By & stale card cleanup")
    # Invalid target in uninitialised dir must not create segmenta_contents/
    d_bad = os.path.join(base, "t10_uninit")
    os.makedirs(d_bad)
    rc, _, _ = run(d_bad, "annotate", "missing.c")
    check("failed annotate in uninit dir leaves no segmenta_contents",
          rc != 0 and not os.path.exists(os.path.join(d_bad, "segmenta_contents")))

    d = os.path.join(base, "t10_proj")
    os.makedirs(os.path.join(d, "src", "foo"))
    os.makedirs(os.path.join(d, "src", "bar"))
    open(os.path.join(d, "src", "hdr.h"), "w").write("int api(void);\n")
    open(os.path.join(d, "src", "foo", "mod.rs"), "w").write("pub fn foo_m() {}\n")
    open(os.path.join(d, "src", "bar", "mod.rs"), "w").write("pub fn bar_m() {}\n")
    open(os.path.join(d, "src", "use_hdr.c"), "w").write('#include "hdr.h"\nint main(void) { return api(); }\n')

    run(d, "initialise")
    rc_find, _, err_find = run(d, "find", "api")
    check("find before annotate warns clearly",
          rc_find != 0 and "segmenta annotate" in err_find, err_find)

    # Single-file annotate right after initialise computes accurate Used By
    rc_sf, _, _ = run(d, "annotate", "hdr.h")
    _, hdr_card, _ = run(d, "describe", "hdr.h")
    check("single-file annotate populates Used By from unannotated siblings",
          rc_sf == 0 and "- src/use_hdr.c" in hdr_card, hdr_card)
    check("single-file annotate still did not write use_hdr.c.sgm",
          not os.path.exists(os.path.join(d, "segmenta_contents", "src", "use_hdr.c.sgm")))

    # Full annotate via literal 'project' keyword
    rc_proj, _, err_proj = run(d, "annotate", "project")
    check("annotate 'project' keyword succeeds", rc_proj == 0, err_proj)

    # Subdirectory ../ path and local ambiguous basename disambiguation
    foo_dir = os.path.join(d, "src", "foo")
    rc_rel, out_rel, err_rel = run(foo_dir, "describe", "../hdr.h")
    rc_loc, out_loc, err_loc = run(foo_dir, "describe", "./mod.rs")
    check("subdir '../hdr.h' resolves", rc_rel == 0 and "file: src/hdr.h" in out_rel, err_rel)
    check("subdir './mod.rs' disambiguates local file",
          rc_loc == 0 and "file: src/foo/mod.rs" in out_loc, err_loc)

    # Deleting a source file reports [orphaned] in status and cleans up on annotate
    os.remove(os.path.join(d, "src", "bar", "mod.rs"))
    _, st_out, _ = run(d, "status")
    check("status reports orphaned card for deleted source",
          "[orphaned] src/bar/mod.rs" in st_out, st_out)
    run(d, "annotate")
    check("annotate prunes stale card and empty dir",
          not os.path.exists(os.path.join(d, "segmenta_contents", "src", "bar")))


def main():
    base = tempfile.mkdtemp(prefix="segmenta_tests_")
    try:
        test_large_body_summarizers(base)
        test_c_parser(base)
        test_rust_parser_and_deps(base)
        test_seacount_parser(base)
        test_single_file_annotate_and_notes(base)
        test_git_safety_and_monorepo(base)
        test_cli_validation(base)
        test_c_preproc_quotes_and_attrs(base)
        test_rust_arrays_extern_and_deps(base)
        test_cli_lifecycle_and_paths(base)
    finally:
        shutil.rmtree(base)

    print(f"\nSummary: {PASSED} passed, {FAILED} failed.")
    sys.exit(0 if FAILED == 0 else 1)


if __name__ == "__main__":
    main()
