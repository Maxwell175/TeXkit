# TeXkit

**An embeddable, reentrant XeTeX.** TeXkit packages the XeTeX typesetting engine as a C/C++ library you
can create, drive, and tear down cleanly — many instances, across threads, in one process — with
**host-controlled seams at every boundary** and **no default policy baked into the core**.

It is built for hosts that need more than a batch `xetex` binary:

- **Custom draw backend** — intercept the node list *inside the engine* at shipout and render glyphs and
  rules yourself, with full font/glyph richness (not the impoverished XDV stream).
- **Output-region → source-command mapping** — every shipped rectangle carries a semantic tag back to the
  source command that produced it, for live editors.
- **Total I/O control** — files, fonts, the terminal/log, and shell-escape are all seams. Back them with
  disk, in-memory editor buffers, a content-addressed cache, or an on-demand fetcher. Or leave them null
  and the engine runs inert — never a crash.
- **Custom command hooks** — register host primitives that stamp provenance or emit custom whatsits.

> **Status:** early. This repository currently ships the hand-written **Layer-3 public ABI**, the
> **Layer-4 `texkit-std`** opt-in defaults, an **inert-but-runnable core stub**, and the Phase-0
> reentrancy/teardown harnesses. The XeTeX engine itself is delivered later by a patched **web2c**
> pipeline that regenerates the per-instance context (see the roadmap). The ABI is frozen now so hosts
> can build against a stable surface before the engine lands. See [docs/ROADMAP.md](docs/ROADMAP.md).

---

## Why a library, not a fork of the binary

The source of truth stays the **web2c pipeline** (`xetex.web` + `.ch` → tangle → web2c → C). TeXkit never
hand-maintains generated C. The entire fork is exactly two things:

1. a **web2c codegen patch** that de-globalizes the engine — every former global becomes a field of a
   per-instance `xetex_context` reached through one thread-local pointer, *with no function-signature
   changes*; and
2. an ordered stack of **`.ch` change files** (`texkit-mem.ch`, `texkit-rec.ch`, `texkit-prim.ch`) for the
   node fields, shipout hooks, and custom primitives.

On every TeX Live bump we rebase the patch and re-tangle the `.ch` stack. This is what makes a reentrant
XeTeX *maintainable* — the Tectonic "hand-maintained generated C" model is explicitly rejected. See
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md).

---

## Layered design (one sentence each)

| Layer | Name | What it is |
|------|------|------------|
| 1 | `xetex_*` | The web2c-generated, per-instance engine (`struct xetex_context`, `xetex_tls_ctx`). Engine-generic so the de-globalization patch stays upstreamable. *(Stubbed in this repo until the pipeline lands.)* |
| 2 | `texkit-*.ch` | SyncTeX-style change files carrying the node fields, shipout hooks, and primitives. |
| 3 | `texkit_*` | The hand-written bridge and **public C ABI** the host touches, plus an optional `namespace texkit` C++ facade. |
| 4 | `texkit-std` | Opt-in default seam implementations (kpathsea, platform fonts, `system()`, stdio, XDV). All the heavyweight deps and all the *opinion* live here. |

The core links **no** external resolution library. `texkit-std` is where kpathsea and fontconfig live, and
you opt into it — or supply your own seams and skip it entirely.

---

## Build

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build --output-on-failure
```

Useful options:

| Option | Default | Meaning |
|--------|---------|---------|
| `TEXKIT_BUILD_STD` | `ON` | build the Layer-4 `texkit-std` defaults |
| `TEXKIT_BUILD_TESTS` | `ON` | build the harnesses + CTest suite |
| `TEXKIT_ASAN` / `TEXKIT_UBSAN` / `TEXKIT_TSAN` | `OFF` | sanitizer builds for the leak/teardown/concurrency harnesses |
| `TEXKIT_TLS_MODEL` | `initial-exec` | TLS model for the engine context pointer (`-ftls-model=`, see plan §1.6) |

The **core has no external dependencies** and builds with any C11 + C++17 compiler.

---

## Repository map

```
include/texkit/   Layer-3 public C ABI + C++ facade (texkit.hpp)
src/core/         Layer-3 bridge + Layer-1 xetex_context stub (the inert engine)
src/std/          Layer-4 texkit-std opt-in seam implementations
tests/            Phase-0 regression/leak/concurrency harnesses + ABI unit tests
examples/         Reference hosts (in-memory I/O provider, draw backend)
docs/             ARCHITECTURE · ROADMAP · SEAMS · ENGINE_INTEGRATION
```

## Documentation

- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — the four layers, the no-globals bridge, reentrancy model.
- [docs/SEAMS.md](docs/SEAMS.md) — the full boundary seam taxonomy and null-is-inert semantics.
- [docs/ROADMAP.md](docs/ROADMAP.md) — phase-by-phase plan and current status.
- [docs/ENGINE_INTEGRATION.md](docs/ENGINE_INTEGRATION.md) — how the web2c-generated engine replaces the stub.

## Licensing

XeTeX and the TeX/web2c sources carry their own permissive licenses; the TeXkit hand-written layers will
carry a compatible license. A `LICENSE` file will be added before the first tagged release.
