# XeTeX Embeddable Library — Combined Implementation Plan

**Goal:** Package XeTeX as a reentrant, cleanly-teardown-able C++-embeddable library that exposes (a) custom command hooks, (b) in-engine node-list interception for a custom draw backend, (c) output-region → source-command mapping for an editor, and (d) host-controlled seams at every I/O and resource boundary (files, fonts, shell-escape, logging) with no default policy baked into the core.

**Locked architectural decisions:**
- **Source of truth = the web2c pipeline.** `tex.web`/`xetex.web` + `.ch` → tangle → web2c → C → compile. We never hand-maintain generated C (the Tectonic model is explicitly rejected for maintainability).
- **De-globalization = modify web2c to emit a TLS-pointer context struct.** This is doc-2 Approach C (TLS macro funnel) *implemented inside the translator* (doc-2 Approach A's delivery mechanism) so it regenerates automatically and benefits every web2c engine.
- **All modifications isolated for upstream merge:** a web2c patch (the codegen change) + ordered `.ch` files (node fields, shipout hooks, primitives). On each TeX Live bump: rebase the web2c patch, re-tangle the `.ch` files (conflicts surface as loud, localized tangle failures).

**Governing principle (no new globals).** Every piece of state added in Phases 3–5 is a field of per-instance state — engine state in the Layer-1 `xetex_context`, host-facing state on the Layer-3 `texkit_engine` (see Naming convention) — never a new global.

**Governing principle (core = mechanism, not policy).** TeXkit's core exposes *seams* for everything at the engine's boundary — every point where it resolves a resource, reads or writes bytes, emits diagnostics, escapes to the shell, discovers a font, or renders output. The core ships **no default behavior** for any seam and links **no external resolution library** (no kpathsea, no fontconfig) — those are *implementations*, not core. Convenience defaults live in a separate, opt-in layer (Layer 4 below). An unfilled seam is **inert, not fatal**: the boundary does nothing — a lookup fails cleanly, `\write18` is denied, shipout renders nothing — never a crash. This makes the bare core runnable-but-inert with zero host wiring and lets any host build any policy on top. The line is sharp: *typesetting algorithms are core (and necessarily opinionated — that is what XeTeX is); everything at the boundary is a seam.*

**Naming convention (four layers).** The name lives differently at each layer, and keeping them distinct is what preserves the upstream-merge story:

- **Layer 1 — web2c-generated engine (`xetex_*`, engine-generic).** The de-globalization patch is generic and upstreamable, so the emitted context is named after the program, not the product: struct `xetex_context`, thread-local pointer `xetex_tls_ctx`, former-global fields prefixed `s_` (`s_curcmd`, `s_zmem`, …). Naming this layer `texkit_*` would leak the product into a patch we may want to upstream — keep it engine-generic. The context also carries one generic escape-hatch field, `s_host` (a `void *` added as a WEB global via `.ch` so web2c emits it into the struct), set at create time to point back at the owning Layer-3 engine; this is the only bridge from engine to host.
- **Layer 2 — `.ch` change files (`texkit-*.ch`, product-named, SyncTeX-style).** Mirror SyncTeX's `synctex-mem.ch` / `synctex-rec.ch` convention so the instrumentation reads as the same *kind* of change and stays grouped: `texkit-mem.ch` (node-field enlargement, Phase 3), `texkit-rec.ch` (shipout hook call sites, Phase 4), `texkit-prim.ch` (custom primitives, Phase 5). The structural echo of SyncTeX is deliberate — it signals intent to anyone reading the fork.
- **Layer 3 — hand-written bridge + public C ABI (`texkit_*`).** What the C++ host actually touches. Public opaque handle `texkit_engine` (one per instance), created by `texkit_create(const texkit_config*)` and destroyed by `texkit_destroy(texkit_engine*)`. Internally `texkit_engine` owns the Layer-1 `xetex_context` plus host-facing state: the draw-backend function-pointer struct `texkit_draw_hooks`, the command registry, and the I/O provider. Status/errors surface as `texkit_status` / `TEXKIT_OK` / `TEXKIT_ERR_*`. An optional idiomatic C++ facade lives in `namespace texkit` (`texkit::Engine`, `texkit::DrawBackend`). The host never sees `xetex_context` — it holds a `texkit_engine`, and the engine internals stay behind the ABI, which is exactly what lets Layer 1 keep regenerating from web2c without breaking the public surface.
- **Layer 4 — optional defaults (`texkit-std`, a separate target the host opts into).** The conventional seam implementations, quarantined in their own library: a kpathsea-backed file resolver, a platform font resolver (fontconfig / Core Text / DirectWrite), a `system()` shell-escape, stdio log sinks, and an XDV writer / xdvipdfmx bridge. All the heavyweight external dependencies and all the *opinion* live here, so the core stays dependency-light and policy-free. This is also where kpathsea's global state is quarantined (see Phase 2.3) — the core itself links no resolution library.

---

## Phase 0 — Baseline & regression oracle (prerequisite)

Nothing below is trustworthy without a bit-exact regression test, because de-globalization can silently corrupt engine behavior.

- **Reproducible build** of stock XeTeX from `.web`+`.ch` through the full `convert` pipeline (tangle → web2c → `splitup` → compile). Pin the TeX Live source revision you're forking from.
- **`triptrap` as the oracle.** Wire up the TeX `trip` test and XeTeX's torture tests as a pass/fail gate. Every subsequent phase must keep `triptrap` bit-for-bit identical (or produce a documented, understood diff). This is the single most important safety net in the entire plan.
- **Leak/teardown harness:** ASan + Valgrind build, plus a driver that runs N compilations sequentially in one process and a driver that runs M compilations concurrently across threads. These start as "expected to fail/serialize" and become the Phase 1–2 acceptance tests.
- **Performance baseline:** wall-clock + instruction count on a representative document, to measure the TLS-access regression in Phase 1.

**Exit criterion:** stock XeTeX builds, `triptrap` passes, harnesses run.

---

## Phase 1 — web2c TLS context emission (the spine)

This is the core engineering effort. We change *how web2c emits globals* so the entire engine becomes per-instance, accessed through one thread-local pointer, with zero changes to function signatures.

### 1.1 Spike: locate and characterize the EXTERN funnel
- Find the exact semantic action in `web2c.y` (and supporting C in `web2c.h`/the emission routines) that writes `EXTERN <type> <name>;` into the generated header (`xetexd.h`).
- **Verify the funnel is total:** confirm that *every* generated mutable global flows through this single emission point (the doc-2 finding). Enumerate any exceptions (web2c-internal temporaries, `<prog>coerce.h` contents, anything declared outside the EXTERN path). Exceptions must be handled explicitly.
- Characterize each global: scalar vs array, fixed-size vs runtime-malloc'd pointer, and whether it participates in the `z`-offset trick (`zmem`/`zeqtb`).

### 1.2 Collect globals into a context struct
- Add a collection pass in web2c that accumulates `(name, type, array info)` for every global as it's translated.
- At end of header generation, emit `typedef struct xetex_context { ... } xetex_context;` with one field per global.
- **Use a distinct internal field name** (e.g. prefix `s_`) to sidestep the CPP self-reference subtlety — `m68k`/Musashi precedent uses `state->s_name` for `#define name`. This avoids relying on the "macro not expanded within its own replacement" rule and is far less error-prone.

### 1.3 Emit access macros over the TLS pointer
- For each global, emit `#define <name> (xetex_tls_ctx->s_<name>)`.
- Define the pointer once: `_Thread_local xetex_context *xetex_tls_ctx;` (in the lifecycle TU, §2).
- **Offset arrays compose for free via CPP rescan:** the existing `#define mem (zmem - memmin)` now expands through `#define zmem (xetex_tls_ctx->s_zmem)` to `((xetex_tls_ctx->s_zmem) - memmin)`. Verify this composition explicitly for `mem`/`eqtb` and every accessor macro (`link`, `info`, the `eqtb` accessors). This is the load-bearing detail — test it in isolation first.

### 1.4 Repurpose the instantiation TU
- The old `#define EXTERN` (empty) + include trick that defined per-global storage in `texextra.c` is **removed**. Storage is now the struct; the only thing instantiated globally is the TLS pointer.
- Runtime-malloc'd arrays (most big arrays in modern web2c) become struct pointer fields, allocated in the Phase-2 constructor. Any remaining fixed-size arrays become fixed-size struct array fields (the struct is heap-allocated, so size is not a stack concern).

### 1.5 Validate single-instance equivalence
- **`triptrap` must pass bit-for-bit.** A single engine run through the TLS context must be byte-identical to stock. This proves the de-globalization is semantically transparent.
- Measure the performance delta vs the Phase-0 baseline (see §1.6).

### 1.6 TLS model & the hot-path cost
- TLS access cost depends on linkage: `local-exec`/`initial-exec` TLS (engine in the executable or a directly-linked library) is typically a single `%fs`-relative load — cheap. `global-dynamic` TLS (engine in a `dlopen`'d shared object) routes through `__tls_get_addr` — notably slower. **Choose the TLS model deliberately** based on how the C++ host links the library, and pin it with `-ftls-model=`.
- **Pure-macro first.** Ship the simple version (every access re-reads TLS) and measure. Only if the regression is unacceptable, add the *cached-pointer optimization*: have web2c inject `xetex_context *const _ctx = xetex_tls_ctx;` at the top of each generated function body and emit accessors as `_ctx->s_name`. Because web2c generates the bodies, this stays automatic. Defer this until measurement justifies it — it also reintroduces the setjmp/volatile concern (§Cross-cutting), which the pure-macro form avoids entirely.

**Exit criteria:** `triptrap` bit-exact; concurrent-threads harness runs two engines simultaneously *with no global mutex*; performance regression measured and acceptable (or optimization path scoped).

---

## Phase 2 — Lifecycle API & cleanup

Now that state is one struct, cleanup and reentrancy become natural. This phase delivers the actual "no leaks, clean teardown, true per-thread reentrancy" goal, modeled directly on mplib's `mp_initialize`/`mp_finish`.

### 2.1 Constructor / destructor
- **Public (Layer 3):** `texkit_engine *texkit_create(const texkit_config *cfg)` allocates the engine, which internally allocates its `xetex_context` and all owned arrays (sized from config / `texmf.cnf`: `main_memory`, `pool_size`, etc.), wires the context's `s_host` back-pointer to the engine, and initializes engine state. `void texkit_destroy(texkit_engine *e)` tears it all down — frees arrays, closes owned file handles, frees the context and the engine.
- **Internal (Layer 1):** an `xetex_context` constructor/destructor pair does the actual array allocation/free; the `texkit_*` calls wrap them and add the host-facing state. This keeps the engine-generic layer free of product naming.
- **Run protocol:** set the thread-local to the engine's context for the duration of a run — `xetex_tls_ctx = &e->ctx; /* run */ xetex_tls_ctx = NULL;`. Swapping the pointer is how you get clean sequential re-runs and per-thread instances.

### 2.2 Format dump/undump consistency
- `do_dump`/`do_undump` take `&array` + size, so they keep working when arrays live in the struct. Ensure: (a) undump allocates into the context's arrays *before* reading, (b) array sizes are dumped/undumped (mplib had to start storing the memory-array size in the dump), (c) the format-file layout / `FORMAT_SERIAL` assumptions stay stable so existing `.fmt` files remain loadable.

### 2.3 The hand-written C/C++ static-local audit (known hard part)
web2c only de-globalizes *generated* code. The hand-written XeTeX C/C++ has its own mutable statics that the funnel does **not** touch — but the seams-only principle (§2.5) splits this cleanly by what stays in core:
- **Stays in core → must be de-globalized:** typesetting/shaping state, e.g. `XeTeX_ext.c`'s `static UBreakIterator *brkIter` (Unicode line-breaking) and ICU/HarfBuzz/Graphite shaping engines operating on provided font bytes. Shaping is core, so its statics move into the context like any other engine state.
- **Leaves core → not a core concern:** *resolution/discovery* state — the font-manager singletons and **all of kpathsea's global state**. Under seams-only the core links no resolution library; kpathsea and the platform font resolver are Layer-4 (`texkit-std`) implementations of the input and font-discovery seams, and their globals are quarantined there. A Layer-4 user who needs concurrency either threads kpathsea's per-instance handle (the `kpathsea` struct) inside that resolver or supplies a different one — but the **core's reentrancy no longer depends on kpathsea at all.** This is the payoff of seams-only: the thorniest reentrancy obstacle is routed around by construction rather than solved.
- **Action:** enumerate every `static`/file-scope mutable in the hand-written sources that **stays in core** and move it into the context (or justify it as immutable-after-init). The resolution/discovery statics are explicitly out of scope for core — they ride along to Layer 4.

### 2.4 setjmp/longjmp
- Move the `jmp_buf` used by `jump_out`/fatal-error recovery into the context. The TLS pointer is stable across a run, so `longjmp` within a run is safe with the pure-macro form. (If/when the §1.6 cached-pointer optimization lands, any local caching `ctx` across a setjmp boundary must be `volatile` or re-fetched.)

**Exit criteria:** sequential-re-run harness is ASan/Valgrind-clean across N runs; concurrent harness runs M engines across threads to completion; hand-written static-local audit complete and closed.

---

## Phase 2.5 — Boundary seams (the I/O & resource-interception subsystem)

The core's defining property: a *seam* at every boundary, no implementation supplied for any of them. This phase defines the seam set and its semantics. The draw and command seams are deferred to Phases 4–5 (they need the node/primitive machinery) but belong to the same taxonomy.

**Semantics shared by all seams:**
- Each seam is a function-pointer table on `texkit_engine` (Layer 3), set at `texkit_create` or left null. The Layer-2 / lib call sites reach it via `s_host`.
- **Null seam = inert boundary, never a crash.** Unset input resolver → every lookup reports "not found"; unset output sink → writes are discarded; unset shell-escape → `\write18` denied; unset draw backend → shipout renders nothing. The core runs to completion regardless. This is what makes the bare core a clean test substrate and guarantees flexibility-first.
- **Capability-complete, assumption-free.** The resolution seam abstracts "logical name + kind → byte handle" (Tectonic's `IoProvider` model). It assumes *no* filesystem, path syntax, or network — so a host can back it with disk, in-memory editor buffers, a content-addressed cache, or an on-demand fetcher, all behind one interface.

**The seam set (full boundary inventory):**
- **Input resolution + open** — the "modules": `.tex`/`.sty`/`.cls`, the `.fmt` format file, `.tfm` metrics, encodings, font *files*. Today routed through kpathsea (`kpse_find_file`) + the lib's `a_open_in`/`b_open_in`/`w_open_in` family; the seam replaces that path. `\openin`-style lookups must distinguish "absent, fine" from "absent, error."
- **Output open + write** — `.xdv`, `.log`, `.aux`, every `\openout`/`\write` stream.
- **Terminal + log stream** — the `print`/`wterm`/`wlog` layer; gives the host structured diagnostics instead of a scraped log file.
- **Shell-escape** — `\write18` and `\input "|cmd"`, bottoming out in `system()`. The key sandboxing lever; null = denied.
- **System-font discovery — the second, separate resolution path.** XeTeX finds system fonts *by name* through its own font manager (`XeTeXFontMgr`, backends fontconfig / Core Text / DirectWrite) in `XeTeX_ext.c`, **not** through kpathsea. So resource interception is *two* seams — files and fonts. (Split: font *discovery* is a seam; font *shaping* — HarfBuzz/Graphite on provided bytes — stays in core, §2.3.)
- **Draw / output rendering** — the shipout backend. Detailed in Phase 4; null = no rendered output.
- **Command dispatch** — host-registered primitives. Detailed in Phase 5; null = the primitive is undefined.

**Mechanism note (why this is lighter than Phase 4):** file I/O, shell-escape, logging, and font discovery already live in *hand-written C* (the web2c lib, kpathsea, `XeTeX_ext.c`), not in the WEB source. You intercept them by **replacing/wrapping those C functions** and routing through the engine's seam tables — not via `.ch`. Tectonic did exactly this by swapping the I/O library out wholesale, which is the proof the seam can be cut here cleanly.

**Exit criteria:** the bare core (all seams null) builds, links no external resolution library, and runs a trivial job to completion producing nothing; a host-provided in-memory input resolver can satisfy the format load plus a source document with zero filesystem access.

---

## Phases 3–5 — Building the hooks on the clean foundation (roadmap)

These are the doc-1 deliverables. They're sketched here (to be detailed when we reach them, per the "start with TLS" framing); the key point is *how each one obeys the context discipline established above*.

### Phase 3 — Semantic node fields (doc-1 §3, the SyncTeX pattern)
- `texkit-mem.ch` enlarges node records (`*_node_size += field_size`) and adds `MY_TAG(p)` / `MY_ID(p)` accessors at offset `node_size − field_size` — structurally mirroring `synctexdir`'s `synctex-mem.ch*` so the changes merge like SyncTeX's do.
- **"Current semantic tag in force" is a context field** (the analogue of SyncTeX's current input-file tag), set by custom commands, read at every node-creation site.
- Provenance lives in the node's own `mem` record, so it travels through line-breaking and page-building into the shipped box — exactly as SyncTeX's tag/line do. (Note: node fields live in `mem`, not in globals, so this is orthogonal to the TLS work — but the *stamping source* is a context field.)

### Phase 4 — Shipout interception & C++ draw backend (doc-1 §2, §5)
- `texkit-rec.ch` adds hook call sites inside `hlist_out`/`vlist_out` at the per-node serialization points — **the same seam SyncTeX uses** — passing `(node_type, cur_h, cur_v, w/h/d, font/glyph data, MY_TAG(p))`. Positions are absolute because `cur_h`/`cur_v` are live there.
- **The C++ callback boundary is `texkit_draw_hooks` (Layer 3):** a C-ABI struct of function pointers, modeled on Tectonic's `ttbc_*` / `DriverHooks`, owned by the `texkit_engine` and set at `texkit_create`. The Layer-2 hook site doesn't know about TeXkit — it calls a bridge function (e.g. `texkit_emit_node(...)`) which recovers the owning engine via the context's generic `s_host` back-pointer and dispatches to its `texkit_draw_hooks`. No new globals, and Layer 1 stays product-agnostic. As a seam (§2.5) it is nullable: with no draw backend set, shipout still runs but renders nothing.
- Keep XDV emission behind a flag so you can validate your backend's geometry against `xdvipdfmx` output during bring-up.
- This is where the in-engine font/glyph richness pays off (vs intercepting the impoverished XDV stream) and where region→command mapping falls out, because the semantic tag rides alongside the rendered rectangle.

### Phase 5 — Custom primitives (doc-1 §4)
- `texkit-prim.ch` adds `primitive("...", cmd, chr)` registrations + `main_control` dispatch — the same recipe XeTeX uses for its own `\XeTeX...` primitives.
- Each custom primitive either stamps the current-tag context field or appends a custom whatsit carrying an ID. Prefer the macro-only path (LaTeX `\newcommand`) for anything expressible without engine changes.
- The C++ host registers command identities through the Layer-3 API; the registry lives on `texkit_engine` (e.g. a tag→identity table), reached from the engine via `s_host` when a custom primitive fires. As a seam (§2.5) the registry is nullable: an unregistered identity means the primitive is simply undefined.

---

## Cross-cutting concerns (apply to every phase)

- **`triptrap` is the constant oracle.** Re-run after every change; a diff is a stop-and-investigate event.
- **Upstream merge discipline.** The fork is exactly two things: the web2c codegen patch and the ordered `texkit-*.ch` files. On each TeX Live bump: rebase the web2c patch (small, localized to the emission routines), then re-tangle the `texkit-*.ch` stack. Tangle failures pinpoint the conflicting regions. *Module-number/identifier drift (doc-1 caveat): cite procedure names, not module numbers, in the `.ch` context lines, and re-verify exact `*_node_size` and SyncTeX-adjacent identifiers against the actual checkout.*
- **The EXTERN-funnel totality assumption (§1.1) is load-bearing.** If web2c emits any mutable global outside the funnel, it silently stays global and breaks reentrancy. The Phase-1 spike must prove totality or enumerate and handle every exception.
- **web2c benefits all engines.** The codegen change de-globalizes pdfTeX, Metafont, BibTeX, etc. too. Decide whether you maintain the patch as XeTeX-only or upstream-able; the latter is more work but better long-term.
- **Hand-written C/C++ is the reentrancy long pole** (§2.3), not the generated engine — but seams-only narrows it sharply: only the *shaping* statics (ICU/HarfBuzz/Graphite, the line-break iterator) must be de-globalized in core. The font-manager and kpathsea statics leave core for Layer 4 (`texkit-std`), so budget the core audit for shaping state and treat resolution-library globals as a Layer-4 concern.

---

## Immediate next actions

1. **Phase 0:** stand up the reproducible build + `triptrap` gate + leak/concurrency harnesses + perf baseline.
2. **Phase 1.1 spike (highest-information):** locate the `EXTERN` emission in `web2c.y` and *prove the funnel is total* by enumerating every generated global and confirming each passes through it. This single spike de-risks the entire de-globalization strategy — if the funnel isn't total, we learn it before writing the struct-emission code.
3. **Phase 1.3 micro-spike in parallel:** hand-write the `zmem`/`mem` offset-macro composition for one array and confirm CPP expands it correctly and `triptrap` stays clean for that one array — validating the load-bearing macro trick before scaling it to all globals.
4. **Parallelizable now:** draft the seam vtable shapes (§2.5) — they are Layer-3 interface definitions that don't depend on the TLS spike, so they can be specified while Phase 0/1 work proceeds, and they pin down the `texkit_engine` ABI early.
