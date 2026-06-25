# Vendored upstream source

TeXkit's fork is exactly a web2c codegen patch + an ordered `texkit-*.ch` stack applied on top of the
**unmodified** TeX Live source. That source is vendored here (and **git-ignored** — never committed; it is
fetched reproducibly) so the patch and the `.ch` files have something to apply to.

## What is vendored

`texlive-source/` — a **sparse, shallow, blob-filtered** partial clone of the TeX Live source, pinned to the
exact revision matching the installed engines:

| | |
|---|---|
| Repo | `https://github.com/TeX-Live/texlive-source.git` (the official SVN mirror) |
| Pinned commit | `f26cc5ed05a1f784d1e694fe5b9cfc3ce992c03d` |
| Tag | `texlive-2026.0` (SVN r78235) |
| Matches | installed `XeTeX 3.141592653-2.6-0.999998 (TeX Live 2026)`, `texlive-bin 2026.0` |
| Sparse path | `texk/web2c` only (the web2c translator + `tex.web` + `xetexdir/` + `synctexdir/`) |
| Size | ~116 MB |

Pinning to the *installed* revision is what lets `triptrap` and existing `.fmt` files stay bit-comparable.

## Reproduce / re-fetch

```sh
REV=f26cc5ed05a1f784d1e694fe5b9cfc3ce992c03d   # texlive-2026.0
git init third_party/texlive-source
git -C third_party/texlive-source remote add origin https://github.com/TeX-Live/texlive-source.git
git -C third_party/texlive-source sparse-checkout init --cone
git -C third_party/texlive-source sparse-checkout set texk/web2c
git -C third_party/texlive-source fetch --depth 1 --filter=blob:none origin $REV
git -C third_party/texlive-source checkout FETCH_HEAD
```

## Expand the checkout (when a full reproducible build is needed)

This is a `--filter=blob:none` partial clone, so widening the sparse set fetches only the new blobs on demand:

```sh
# add the pieces a full tangle -> web2c -> compile needs (kpathsea, libs, build glue):
git -C third_party/texlive-source sparse-checkout add texk/kpathsea libs m4
git -C third_party/texlive-source checkout
# (a full from-source XeTeX build also needs the top-level Build/ autoconf tree)
```

## Phase 1.1 spike result (already found) — the EXTERN funnel

The plan expected the `EXTERN <type> <name>;` emission to live in the web2c grammar (`web2c.y`). It does
**not**. The funnel is in **`texk/web2c/web2c/splitup.c`** (the post-translation splitter), at the single
site:

```c
/* splitup.c ~line 161-180: reading the generated prologue up to <prog>coerce.h */
if (buffer[0] == '#' || buffer[0] == '\n' || buffer[0] == '}'
    || buffer[0] == '/' || buffer[0] == ' '
    || strncmp (buffer, "typedef", 7) == 0)
  /* nothing */ ;
else
  fputs ("EXTERN ", out);     /* <-- THE funnel: every top-level global decl */
fputs (buffer, out);
```

**Totality:** every top-level mutable global in the generated header (`xetexd.h`) gets `EXTERN ` prepended
here; the only lines skipped are preprocessor directives, blank lines, closing braces, comments, indented
continuation lines, and `typedef`s — none of which are storage declarations. So the de-globalization patch
(emit a `xetex_context` struct field + `#define name (xetex_tls_ctx->s_name)` per global, instead of
`EXTERN`) targets **this one site in `splitup.c`**, with the per-file `#define EXTERN extern` emissions
(lines 186/192/232) and the storage TU `xetexdir/xetexextra.c` as the companion edits (plan §1.4).

Other confirmed targets in the vendored tree:
- `texk/web2c/web2c/` — the translator (`web2c-parser.y`, `web2c-lexer.l`, `web2c.h`, `coerce.h`, `splitup.c`).
- `texk/web2c/tex.web`, `texk/web2c/xetexdir/xetex.web` + `xetex.ch` (990 lines) — the WEB + change file.
- `texk/web2c/xetexdir/XeTeX_ext.c:479` — `static UBreakIterator* brkIter` (Phase 2.3 shaping static).
- `texk/web2c/synctexdir/synctex-mem.ch*`, `synctex-rec.ch*` — the SyncTeX `.ch` pattern `texkit-*.ch` mirrors.
