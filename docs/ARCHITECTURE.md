# TeXkit Architecture

TeXkit packages XeTeX as a **reentrant, cleanly teardown-able, C++-embeddable** library.
It exposes host-controlled *seams* at every I/O and resource boundary, in-engine node-list
interception for a custom draw backend, and output-region → source-command mapping for an editor —
with **no default policy baked into the core**.

This document describes the layered structure and the invariants every layer must preserve. The
phase-by-phase delivery plan lives in [ROADMAP.md](./ROADMAP.md); the boundary contract lives in
[SEAMS.md](./SEAMS.md); how the generated engine replaces the stub lives in
[ENGINE_INTEGRATION.md](./ENGINE_INTEGRATION.md).

---

## Governing principles

### 1. Source of truth is the web2c pipeline
`tex.web` / `xetex.web` + `.ch` → `tangle` → `web2c` → C → compile. TeXkit **never** hand-maintains
generated C. Our entire fork is exactly two things:

1. a **web2c codegen patch** (the de-globalization change — emit a TLS-pointer context struct), and
2. an ordered stack of **`.ch` change files** (`texkit-mem.ch`, `texkit-rec.ch`, `texkit-prim.ch`).

On every TeX Live bump we rebase the patch and re-tangle the `.ch` stack; conflicts surface as loud,
localized tangle failures. (The Tectonic model — hand-maintained generated C — is explicitly rejected
for maintainability.)

### 2. De-globalization happens *inside the translator*
We modify how web2c **emits globals** so the whole engine becomes per-instance, reached through one
thread-local pointer, with **zero changes to function signatures**. Every former global becomes a field
of a context struct; access goes through a `#define` over the TLS pointer. Because web2c generates the
bodies, this regenerates automatically and benefits every web2c engine.

### 3. No new globals
Every piece of state TeXkit adds is a field of *per-instance* state — engine state in the Layer-1
`xetex_context`, host-facing state on the Layer-3 `texkit_engine`. Never a new global.

### 4. Core = mechanism, not policy
The core exposes a **seam** at every boundary — every point where it resolves a resource, reads or writes
bytes, emits diagnostics, escapes to the shell, discovers a font, or renders output. The core ships **no
default behavior** for any seam and links **no external resolution library** (no kpathsea, no fontconfig).
Those are *implementations*, and live in the opt-in Layer 4 (`texkit-std`).

An **unfilled seam is inert, not fatal**: the boundary does nothing — a lookup fails cleanly, `\write18`
is denied, shipout renders nothing — never a crash. This makes the bare core runnable-but-inert with zero
host wiring and lets any host build any policy on top.

The line is sharp: **typesetting/shaping algorithms are core** (and necessarily opinionated — that is what
XeTeX *is*); **everything at the boundary is a seam.**

---

## The four layers

The name lives differently at each layer; keeping them distinct is what preserves the upstream-merge story.

### Layer 1 — web2c-generated engine (`xetex_*`, engine-generic)
The de-globalization patch is generic and upstreamable, so the emitted context is named after the *program*,
not the product:

- `struct xetex_context` — one field per former global, prefixed `s_` (`s_curcmd`, `s_zmem`, …). The `s_`
  prefix sidesteps the CPP self-reference subtlety (`#define name (xetex_tls_ctx->s_name)`).
- `_Thread_local xetex_context *xetex_tls_ctx;` — the single thread-local pointer.
- `s_host` — one **generic escape-hatch field** (`void *`, added as a WEB global via `.ch` so web2c emits it
  into the struct), set at create time to point back at the owning Layer-3 engine. **This is the only bridge
  from engine to host.**

Naming this layer `texkit_*` would leak the product into a patch we may want to upstream — it stays
engine-generic. **The public ABI never exposes `xetex_context`.**

In this repository, *before* the web2c work lands, Layer 1 is a hand-written **stub** (`src/core/xetex_context_stub.*`)
shaped exactly like the generated struct will be, so the rest of the system can be built and tested against
the real ABI. See [ENGINE_INTEGRATION.md](./ENGINE_INTEGRATION.md).

### Layer 2 — `.ch` change files (`texkit-*.ch`, product-named, SyncTeX-style)
Mirror SyncTeX's `synctex-mem.ch` / `synctex-rec.ch` convention so the instrumentation reads as the same
*kind* of change and stays grouped:

- `texkit-mem.ch` — node-field enlargement (Phase 3, semantic node fields).
- `texkit-rec.ch` — shipout hook call sites (Phase 4, draw interception).
- `texkit-prim.ch` — custom primitives (Phase 5).

The structural echo of SyncTeX is deliberate — it signals intent to anyone reading the fork.

### Layer 3 — hand-written bridge + public C ABI (`texkit_*`)
What the C++ host actually touches.

- Public opaque handle **`texkit_engine`** (one per instance), created by
  `texkit_create(const texkit_config *)` and destroyed by `texkit_destroy(texkit_engine *)`.
- Internally `texkit_engine` owns the Layer-1 `xetex_context` **plus** host-facing state: the draw-backend
  function-pointer struct `texkit_draw_hooks`, the command registry, and the I/O provider.
- Status/errors surface as `texkit_status` / `TEXKIT_OK` / `TEXKIT_ERR_*`.
- An optional idiomatic C++ facade lives in `namespace texkit` (`texkit::Engine`, `texkit::DrawBackend`).

The host never sees `xetex_context` — it holds a `texkit_engine`, and the engine internals stay behind the
ABI. That is exactly what lets Layer 1 keep regenerating from web2c without breaking the public surface.

### Layer 4 — optional defaults (`texkit-std`, a separate opt-in target)
The conventional seam implementations, quarantined in their own library: a kpathsea-backed file resolver,
a platform font resolver (fontconfig / Core Text / DirectWrite), a `system()` shell-escape, stdio log sinks,
and an XDV writer / xdvipdfmx bridge. **All heavyweight external dependencies and all *opinion* live here**,
so the core stays dependency-light and policy-free. This is also where kpathsea's global state is quarantined.

---

## The bridge: engine → host with no globals

```
        Layer 1 (generated)              Layer 3 (hand-written)
   ┌───────────────────────────┐    ┌──────────────────────────────┐
   │ xetex_context             │    │ texkit_engine                │
   │   s_curcmd, s_zmem, ...   │    │   xetex_context ctx;  ◄───────┼─ owns
   │   s_host  ────────────────┼───►│   texkit_io_provider  io;    │
   └───────────────────────────┘    │   texkit_draw_hooks   draw;  │
              ▲                      │   texkit_command_reg  cmds;  │
              │ xetex_tls_ctx        │   texkit_log_sink     log;   │
   (thread_local, swapped per run)   └──────────────────────────────┘
```

A `.ch` / lib call site that needs the host calls a **bridge function** (e.g. `texkit_emit_node(...)`).
The bridge recovers the owning engine via `xetex_tls_ctx->s_host`, then dispatches to that engine's seam
table. The Layer-2 hook site never names TeXkit; Layer 1 stays product-agnostic; **no new globals are
introduced.**

---

## Reentrancy & lifecycle in one picture

```
texkit_create(cfg)
   └─ alloc texkit_engine
        └─ alloc xetex_context + owned arrays (sized from cfg)
        └─ ctx.s_host = engine            // wire the bridge

run protocol (per run, per thread):
   xetex_tls_ctx = &engine->ctx;          // install this instance
   ... run ...                            // all `#define`d globals resolve through it
   xetex_tls_ctx = NULL;                  // uninstall

texkit_destroy(engine)
   └─ free arrays, close owned handles, free ctx, free engine
```

Swapping the thread-local is how we get clean sequential re-runs *and* per-thread instances with **no global
mutex**. Two engines run on two threads simultaneously, each seeing only its own context.

---

## What stays in core vs. what leaves for Layer 4 (the reentrancy long pole)

web2c only de-globalizes *generated* code. The hand-written C/C++ has its own mutable statics. The
seams-only principle splits them by **what stays in core**:

- **Stays in core → must be de-globalized:** typesetting/shaping state — e.g. `XeTeX_ext.c`'s line-break
  `UBreakIterator` and the ICU/HarfBuzz/Graphite shaping engines operating on *provided* font bytes. Shaping
  is core, so its statics move into the context like any other engine state.
- **Leaves core → not a core concern:** *resolution/discovery* state — the font-manager singletons and **all
  of kpathsea's global state**. Under seams-only the core links no resolution library; these are Layer-4
  implementations of the input and font-discovery seams, and their globals are quarantined there. **The
  core's reentrancy no longer depends on kpathsea at all** — the thorniest obstacle is routed around by
  construction.

---

## Repository map

```
include/texkit/      Layer-3 public C ABI (texkit_*) + the C++ facade (texkit.hpp)
src/core/            Layer-3 bridge + Layer-1 xetex_context stub (the inert engine)
src/std/             Layer-4 texkit-std: opt-in seam implementations
tests/               Phase-0 regression/leak/concurrency harnesses + ABI unit tests
examples/            Reference hosts (in-memory I/O provider, draw backend)
docs/                ARCHITECTURE / ROADMAP / SEAMS / ENGINE_INTEGRATION
cmake/               Build helpers (sanitizer toggles, TLS-model selection)
```
