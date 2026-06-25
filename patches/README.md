# web2c de-globalization patch (Phase 1)

The TeXkit fork is **one web2c codegen patch + the ordered `texkit-*.ch` stack** on top of the
unmodified, pinned TeX Live source (`third_party/`, `texlive-2026.0` / r78235). This directory holds the
codegen patch and the spikes that de-risk it.

## The approach: scope-aware de-globalization *in the translator*

The naive "post-process the EXTERN block into `#define name (ctx->s_name)` macros" approach (an early
splitup-only patch) **does not work for web2c**: TeX reuses short global names (`c`, `f`, `k`, `l`,
`delta`, `first`, `last`, …) as function parameters and locals, so a blanket text macro both breaks the
local *declaration* (`integer c` → `integer (ctx->s_c)`) and silently redirects local uses to the global.
It also collides with system-header identifiers (`buffer` in `<hb-buffer.h>`).

The correct fix is to de-globalize **inside web2c**, where the symbol table distinguishes a *global
reference* from a *local/parameter*. The patch makes web2c qualify only true global references:

| change | file | what it does |
|---|---|---|
| `is_global` / `tk_shadowed` fields | `web2c.h` | per-symbol scope + shadow tracking |
| mark scope at creation; shadow when a local reuses a global name | `main.c` `add_to_table` | the symbol-table knowledge the whole thing rests on |
| `tk_output_var()` qualifies a **global** variable reference to `xetex_tls_ctx->s_<name>`; locals/params emitted plain | `web2c-parser.y` (VARIABLE, CONTROL_VAR) | **the collision-free core** |
| `_regmem` register aliases init from the context (`*mem=xetex_tls_ctx->s_zmem`) | `web2c-parser.y` | the `mem`/`eqtb` z-offset register trick |
| offset arrays: qualify the base inside `#define xeqlevel (zzzaa-N)`, mark the alias non-global | `web2c-parser.y` `fixup_var_list` | the z-offset array trick |
| `@define var` (external lib vars like `versionstring`) marked non-global → never qualified | `web2c-parser.y` | keeps engine state separate from kpathsea/lib globals |
| string-pool init uses `TKG(strpool)[TKG(poolptr)++]` | `makecpool.c` | the separately-generated pool file |
| collect the global *declarations* into `struct xetex_context { s_<name>; }` + the thread-local pointer + the `TKG()` accessor; mark generated TUs | `splitup.c` (xetex only) | the per-instance context type |
| single-instance bootstrap (point `xetex_tls_ctx` at one zero-init context) | `xetexdir/xetexextra.c` | Phase-1.4 storage TU |
| `TKG(name)`-wrap the engine-global references in the xetex-specific hand C | `xetexdir/XeTeX_ext.c`, `XeTeX_pic.c` | hand-written code reaches the context |

`TKG(name)` is `#ifdef XeTeX → (xetex_tls_ctx->s_##name)` else `(name)` — collision-free (it can't clash
with a harfbuzz parameter or a local `int k`) and the identity for every non-de-globalized engine, so the
*shared* lib stays correct for tex/etex/pdftex/mf.

### Verified

- The patched **web2c translator builds** (bison-regenerated) and **regenerates a fully de-globalized
  `xetex0.c`**: **12,036** global references qualified to `xetex_tls_ctx->s_*`; the collision is provably
  solved — e.g. `zabvscd(integer a,…,integer c,…)` keeps its parameter and local `c` **plain** while the
  global `c` is qualified, in the same file.
- The struct, `_regmem` defines, z-offset arrays (`xeqlevel`→`s_zzzaa`), the string pool, and the external
  `@define var` boundary all regenerate correctly; **zero system-header collisions** (no name-preserving
  macros).
- The xetex-specific hand C (`XeTeX_ext.c`, `XeTeX_pic.c`) compiles after `TKG()`-wrapping (including the
  two shadow locals `buffer`/`first` correctly left plain).

### Apply

```sh
git -C third_party/texlive-source apply "$PWD/patches/web2c-tls-context.patch"
```

## The hand-written "long pole" (plan Phase 2.3) — DONE

A full link of the de-globalized `xetex` also needed the **shared driver / hand-written C+C++**
carried across. This is the laborious, semantic part the plan flags as a separate major effort:

1. **`lib/texmfmp.c`** — the static `getopt` `long_options[]` table (14 `&global` flags) was moved into
   `parse_options` as an automatic array, then the body `TKG()`-wrapped (compiler-guided, exact line/col).
   Also `#define DUMP_FILE/OUT_FILE/OUT_BUF` accessor macros (`texmfmp.h`) and the `dumpname`/`dump_name`
   "restore underscores" alias were reconciled to the real struct field `s_dumpname`.
2. **`synctexdir/synctex.c` + `synctex-xetex.h`** — SyncTeX's own glue (`#define mem zmem`,
   `SYNCTEX_VALUE = zeqtb[synctexoffset]`, `SYNCTEX_CURH = curh…`) was `TKG()`-wrapped at the macro
   definitions (the engine globals), leaving SyncTeX's own `synctex_ctxt` layer untouched.
3. **C++ font/shaping code (`XeTeX_web.h`) + shared `lib/openclose.c`** — these cannot see the generated
   `xetexd.h`, so the six engine globals they reach (`fontsize`/`fontarea`/`fontlayoutengine`/
   `loadedfontdesignsize`/`nameoffile`/`namelength`) are routed through **accessor functions**
   (`tk_p_*()` in `XeTeX_ext.c`, returning `&ctx->s_field`) behind `#define name (*tk_p_name())` macros.
   `openclose.c` is in the engine-agnostic `lib.a`, so its accessors are **weak** fallbacks to the classic
   global (`__attribute__((weak))`), which the de-globalized engine's strong `tk_p_*` overrides at link.

### The `Xchr()`/fixwrites gotcha (the one non-mechanical codegen subtlety)

`xchr`/`xord` are **not** real per-instance state in XeTeX (`xetex.h`: `#define Xchr(x) (x)` — identity).
Every access is rewritten by web2c's **`fixwrites`** pass into the char-coercion macro `Xchr(...)`, which it
recognizes by matching the *literal* name `xchr` at the start of a `write` argument. Qualifying `xchr` to
`xetex_tls_ctx->s_xchr` defeated that match → `fixwrites` emitted a `%ld` *numeric* deref of the never-
allocated dummy `xchr` pointer → `SIGSEGV` on the first `print`. Fix: `tk_output_var` now skips
`xchr`/`xord` exactly as it skips `mem`/`eqtb` (`tk_skip_var`), so they stay plain and `fixwrites` coerces
them to `Xchr()` as in stock.

### Phase-1.5 transparency gate — PASSING ✅

The de-globalized `xetex` builds, links, and is **byte-identical to stock** on the official XeTeX torture
tests: `xetex-bug73` (macro tracing), `xetex-filedump` (file dump/catcodes), `xetex-ctrlsym` (Unicode
catcodes / `\message` / control symbols), and `xetex` (version) all PASS (each `diff`s the run against the
stock-generated reference `.log` after a full `-ini` dump + `-fmt` undump + run). Output is deterministic
across runs. (`wcfname` is unrunnable here only because the test harness needs a built `kpsewhich`.)

## `spikes/`

- `offset_macro_spike.c` — Phase 1.3 proof that offset/accessor macros compose over a TLS-pointer base.
- `splitup_xform.c` — the original splitup struct-emission transform (superseded by the in-translator
  reference-qualification above, kept for reference).
