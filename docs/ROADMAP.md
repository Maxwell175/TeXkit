# TeXkit Roadmap & Phase Tracker

The build order is deliberate: **de-globalize first, build hooks on the clean foundation second.**
Nothing in Phases 3–5 is trustworthy until the engine is per-instance and `triptrap` stays bit-exact.

Legend: ✅ done · 🟡 in progress · ⬜ not started · ⛔ blocked on external resource

---

## Where this repository is *right now*

This environment has a full C/C++ toolchain (GCC 16, Clang 22, CMake 4.3, ASan). The **TeX Live source
is now vendored** (sparse `texk/web2c`, pinned to `texlive-2026.0` / r78235 to match the installed
engines) under `third_party/texlive-source/` — see [third_party/README.md](../third_party/README.md).
So the de-globalization spine (Phase 1) is now actionable here, on top of the **hand-written Layer-3 ABI
+ Layer-4 defaults + the inert core stub + the Phase-0 harnesses**, the "parallelizable now" slice the
plan calls out:

> Draft the seam vtable shapes (§2.5) — Layer-3 interface definitions that don't depend on the TLS
> spike, so they can be specified while Phase 0/1 work proceeds, and they pin down the `texkit_engine`
> ABI early.

The web2c codegen patch and the `.ch` files (Phases 1, 3–5) require vendoring the TeX Live source and
are tracked here but cannot be executed in this environment. The ABI is shaped so they drop in behind
it without disturbing the public surface — see [ENGINE_INTEGRATION.md](./ENGINE_INTEGRATION.md).

### Implemented & verified in this repository
- The full Layer-3 public C ABI (`include/texkit/*.h`) — all seven seams, two-channel errors, additive
  versioning, int32-pinned enums — compiles standalone under **C11 and C++17** with
  `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Werror`.
- The inert core stub engine + bridge + lifecycle (`src/core/`), the Layer-4 `texkit-std` defaults
  (`src/std/`), and the C++ facade (`texkit.hpp`).
- The **ergonomic lambda-first C++ layer** in `texkit.hpp` (+ `texkit_ext_std.hpp`): `Engine::builder()`
  configures every seam with a lambda (no subclassing), value-view payloads (`Node`/`Glyph`/`Page`/
  `Diag`/`FontRef` + `Sp` scaled points), a fluent `RunOptions`, `Result<T>` dual-mode error handling,
  capturing `\command` lambdas via `CmdContext`, and RAII `MemoryFiles`/`PosixFiles`. It is **purely
  additive** over the original subclass adapters (`DrawBackend`/`LogSink`/`Engine`), header-only, and the
  core layer carries **zero Layer-4 dependency** (a core-only host links only `texkit-core`). The crux —
  callback storage and providers live in a heap-pinned `State` destroyed engine-first — is proven under
  ASan (move-survival, destruction order, create/run error-ownership). See `examples/example_lambda.cpp`.
- **Host-side viewer stack** (`examples/host` + `examples/qt`), proving the seams end-to-end against real
  resources: `texkit-host` is a Tectonic-style **auto-downloading bundle provider** (input seam: resolve a
  logical name from a local dir or fetch once over http via libcurl into a disk cache; host-injected
  overlay for the primary doc) and a **fontconfig/FreeType font resolver** (font seam: real font bytes +
  PostScript name; same `lookup()` feeds the renderer). `example_qt_canvas` is a full **Qt viewer** that
  overrides rendering (draw seam → `QPainter`/`QGlyphRun` by glyph index), runs typesetting on a
  `QtConcurrent` worker, and streams live download/diagnostic activity to a console. Verified for real:
  the (stub) engine requests its format through the input seam and the host **downloads + caches it over
  HTTP**; fonts resolve through fontconfig and render via `QGlyphRun`. (`host_selftest` is the 9th CTest.)
  *Page content remains the stub's until the Phase-4 shipout call sites are wired; the host code is not
  stub-specific.*
- Builds clean under **GCC 16 and Clang 22**; 9 CTest tests pass; clean under **Clang ASan + UBSan**
  (leak detection across 200 sequential re-runs) and **TSan** (16-thread × 50-run concurrency, no races).
  *(Valgrind is unusable on this host's bleeding-edge glibc — it SIGILLs in `ld.so` for any binary,
  including `/bin/true`; LeakSanitizer covers the same ground.)*

---

## Phase 0 — Baseline & regression oracle  ⛔ (needs TeX Live source) / ✅ (harness scaffolding)
- ⛔ Reproducible build of stock XeTeX from `.web`+`.ch` through the full convert pipeline; pin the
  TeX Live source revision being forked.
- ⛔ **`triptrap` as the oracle** — TeX `trip` + XeTeX torture tests wired as a bit-exact pass/fail gate.
- ✅ Leak/teardown harness (ASan + UBSan), N-sequential-runs driver (`tests/test_inert.c`), and
  M-concurrent-threads driver (`tests/test_reentrancy.c`). Pass clean under ASan/UBSan/TSan against the
  inert stub; they become the Phase 1–2 acceptance tests once the engine lands.
- ⛔ Performance baseline (wall-clock + instruction count) to measure the TLS regression.

**Exit:** stock XeTeX builds, `triptrap` passes, harnesses run.

## Phase 1 — web2c TLS context emission (the spine)  ✅ (codegen + hand C carried across; deglob xetex builds, links & is byte-identical to stock)
- ✅ 1.1 Spike: **funnel located** — NOT in `web2c.y` but in `texk/web2c/web2c/splitup.c` (the single
  `fputs("EXTERN ", out)`, prefixing every top-level global decl in the generated prologue;
  preprocessor/blank/brace/comment/indented/`typedef` lines correctly skipped). Funnel is total for
  top-level globals. See `third_party/README.md`.
- ✅ 1.2/1.3 **De-globalization done in the translator (the correct, no-shortcuts approach).** The naive
  splitup-macro approach is unworkable for web2c (TeX reuses global names `c`/`f`/`k`/`l`/`delta`/… as
  params/locals, so a blanket `#define` breaks local declarations *and* collides with system headers).
  `patches/web2c-tls-context.patch` instead makes **web2c qualify only true GLOBAL references** (scope-aware
  via the symbol table) to `xetex_tls_ctx->s_<name>`, leaving locals/params plain. The patched translator
  builds (bison-regenerated) and regenerates a fully de-globalized engine: **12,036 global refs qualified,
  collision provably solved** (`zabvscd`'s param/local `c` stays plain while the global `c` qualifies in the
  same file); z-offset arrays, `_regmem`, the string pool (`makecpool`), and the external-lib `@define var`
  boundary all handled; **zero system-header collisions** (the `TKG()` accessor, not name macros). Hand C
  `XeTeX_ext.c`/`XeTeX_pic.c` carried across. See `patches/README.md`.
- ✅ 1.4 Storage TU: `xetexdir/xetexextra.c` now defines the thread-local pointer + points it at one
  zero-initialized context (single-instance bootstrap).
- ✅ 1.5 **Transparency gate bit-for-bit** — the de-globalized `xetex` **builds, links, and is
  byte-identical to stock** on the official XeTeX torture tests (`xetex-bug73`, `xetex-filedump`,
  `xetex-ctrlsym`, `xetex` version) — each `diff`s a full `-ini` dump + `-fmt` undump + run against the
  stock-generated reference `.log`; all PASS, deterministically. The **hand-written long pole (Phase 2.3)**
  is carried across: `lib/texmfmp.c` (getopt table → automatic + `TKG()`), `synctexdir/synctex*.{c,h}`
  (glue-macro globals wrapped), and the C++ font code + shared `lib/openclose.c` (engine globals reached
  via `tk_p_*()` accessor functions, weak-fallback to the classic global in the engine-agnostic `lib.a`).
  One non-mechanical codegen subtlety resolved: `xchr`/`xord` are char-coercion identity macros
  (`Xchr()`, via `fixwrites`), not state — qualifying them SIGSEGV'd; `tk_output_var` now skips them like
  `mem`/`eqtb`. See `patches/README.md`.
- ⛔ 1.6 Choose the TLS model (`-ftls-model=`) by link shape; pure-macro first, cached-pointer only if
  measurement demands.

**Exit:** transparency gate bit-exact ✅; two engines concurrently with no global mutex (Phase 2); perf
regression measured. *(The classic `trip`/`trap` torture tests proper are TeX/Metafont; the XeTeX-specific
torture suite above is the equivalent oracle for this engine.)*

## Phase 2 — Lifecycle API & cleanup  🟡 (ABI now drives the REAL engine; reentrancy + LOCK-FREE concurrency PROVEN)
- ✅ 2.1 `texkit_create` / `texkit_destroy` / `texkit_run` (+ in-place `xetex_context_init`/`_fini`),
  TLS-pointer swap, per-engine `run_lock`, cooperative `texkit_interrupt`. *Stub; ASan/TSan-clean.*
- ✅ **The PUBLIC ABI drives the REAL engine** (`patches/spikes/abi/`): `src/core/` gained a
  `TEXKIT_ENGINE_REAL` switch so the Layer-3 core compiles against the generated `xetex_context` and its
  `run_job` builds an argv → `maininit`+`mainbody`; `texkit_run` arms `s_jump_buf`/`s_library_mode` so the
  engine returns via `uexit`→`longjmp`. **`texkit_create`/`texkit_run`/`texkit_destroy` compile a real `.tex`
  to a real `.log`** — sequentially and **8 engines concurrently (one per thread), each isolated**. The swap
  changed **nothing in `include/texkit/` and no bridge code**; the stub build still passes 7/7 CTest. This is
  the "stub → real engine" Layer-1 replacement the plan promised, executed.
- ✅ **Reentrancy of the REAL de-globalized engine, proven** (`patches/spikes/reent/`): override `uexit`
  → `longjmp` turns the batch engine into a callable function; a fresh zeroed `xetex_context`
  (zero `s_readyalready`) gives a full re-init per run. The engine runs **to completion N times in one
  process** (sequential), each instance's output correct and isolated; and it runs correctly **from worker
  threads** (whole-run-serialized). The single-run transparency gate still passes byte-for-byte after the
  edits. This is the make-or-break property for the whole project.
- ✅ **Lock-free concurrency PROVEN** (`patches/spikes/reent/`, `par` mode): **16 concurrent threads ×
  10 trials = 160 overlapping engine runs, every one byte-correct & isolated, deterministically.** Got
  there by de-globalizing the shared *driver/discovery* layer: kpathsea's compat default instance
  (`kpse_def_inst`) made `__thread` (in the vendored kpathsea; the four engine objects that touch it are
  recompiled against the TLS-aware header to avoid the TLS/non-TLS symbol mismatch), and the per-invocation
  `texmfmp.c` driver globals (`c_job_name`, `user_progname`, …) + `topenin`'s `termin_file` made
  thread-local. Only `maininit` is serialized (getopt's `optind` is process-global, not MT-safe); the
  typesetting `mainbody` overlaps fully.
- ✅ **`mainbody` now fully TSan-CLEAN** (`reent_spike par 8` under `-fsanitize=thread`: 0 data races, "0
  unexpected exits"). TSan surfaced real pre-existing races on globals that escaped de-globalization because
  they are hand-C *lib* globals (not web2c globals): `texinputtype`, `fullnameoffile`, `tfmtemp`/`ocptemp`
  (`lib/openclose.c`) → made `__thread`; and the shared static `struct tm` from `localtime`/`gmtime` in
  `get_date_and_time` (`lib/texmfmp.c`) → switched to `localtime_r`/`gmtime_r`. All output-neutral (standalone
  xetex stays byte-identical). **The maininit lock is KEPT deliberately**: TSan `parnolock` mode shows dropping
  it races on glibc `optind` + `translate_filename`/`start_time_set`/… — removing it needs a getopt-bypass
  reimplementation + more de-globalizations for microsecond-scale gain, while the bulk (`mainbody`) is already
  race-free and lock-free. The lock is a proven-minimal setup serialization, not a discovery bottleneck.
- ✅ **Native-font reentrancy + per-font teardown** (`patches/spikes/abi/test_fonttd.c`). The native-font path
  (real OTF via `\font\x="[…otf]"`) was never run reentrantly before and hid three pre-existing bugs, now
  fixed: (a) `xdvBufSize` was a non-context `static` desynced from its per-context buffer → NULL write on run
  2; made it the context field `s_xdvbufsize`. (b) the **process-singleton** font manager's `terminate()`
  double-closed its ICU converters each run → crash; it now persists them (reclaimed at process exit). (c) the
  per-font `XeTeXLayoutEngine` (FT_Face+hb_font/face) leaked ~960 KiB/run; `tk_engine_free_arrays` now releases
  each loaded native font (`releasefontengine`) and `deleteLayoutEngine` was completed to free the engine
  record/features/ShaperList. Bound by a high-water mark `s_tk_fonthwm` (captured in `makefontdef` while
  `font_ptr` is valid — the DVI postamble decrements `font_ptr` to 0, and the font arrays are uninitialised
  past the loaded fonts). Result: **~960 → ~30 KiB/run tail, plateauing/BOUNDED**, no crash to 150+ cycles,
  transparency byte-identical, concurrency-safe (frees only per-context objects, never the shared singleton).
- 🟡 2.3 Hand-written static-local audit — **largely done.** Fixed: `XeTeX_ext.c:makeutf16name`'s
  `static name16len` (NULL deref on 2nd instance), `argc`/`argv` + the option-derived driver statics,
  `termin_file`, kpathsea instance. Remaining (off the minimal path, de-globalize when exercised
  concurrently): `ipcpage`'s `static begun`, `synctex_tag_counter`, the shaping scratch buffers, harfbuzz
  `ufuncs` (init-race only).
- ✅ 2.2 **Format dump/undump consistency** — demonstrated through the public ABI (`patches/spikes/abi/`,
  `test_fmt`): `run_job` honors `opts.format_name` (`-fmt=NAME` loads, none = `-ini`); one engine instance
  `\dump`s a 4.2 MB `tkfmt.fmt`, a *second* instance loads it and a format-defined macro (`\fmtname`→`basic`)
  resolves — so the de-globalized engine dumps and undumps a `.fmt` correctly across separate per-instance
  engines. (Sizes/arrays line up because the engine is byte-identical to stock — the transparency gate.)
  A host can precompile a format once and run real documents against it. **Real-world capstone**
  (`test_realdoc`): through the public ABI, build a format that loads a real font (`\font\rm=cmr10`),
  load it, typeset an actual sentence (glyphs, page shipped), and capture the 252-byte XDV in memory —
  real font + real text + real format + in-memory output, the genuine embedding use case.
- ✅ 2.4 **`jmp_buf` / fatal recovery moved into the context.** The real `xetex_context` now carries
  `s_host` (owning host, for seam dispatch) + `s_jump_buf`/`s_library_mode`/`s_exit_code` (emitted by the
  splitup codegen — they're referenced only by hand C, never WEB, so they live in the codegen, not as WEB
  globals). The engine's `uexit` (its sole exit, hit on normal completion AND `jump_out`) is overridden in
  `xetexextra.c`: in library mode it `longjmp`s through `ctx->s_jump_buf` carrying `s_exit_code`; a batch run
  leaves `s_library_mode` 0 and `exit()`s exactly as stock (transparency preserved). The spike now uses this
  in-context recovery (`setjmp(ctx->s_jump_buf)`), matching `texkit_run`'s shape exactly. Verified:
  per-instance fatal/error recovery + clean re-entry after an errored run.

- ✅ **Per-instance teardown** (`patches/spikes/abi/`, `test_teardown`): `texkit_destroy` now frees the ~62
  `xmallocarray`'d per-context arrays (`tk_engine_free_arrays` in `XeTeX_ext.c`, freeing the malloc BASES
  `s_yzmem`/`s_zeqtb`/`s_yhash`/… — never the computed offset aliases like `s_zmem`). 200 create/run/destroy
  cycles in one process grow RSS only ~5 MB (≈10 KiB/run, decreasing) vs. the ~4 MB/run (≈800 MB) it would
  leak otherwise — a **~400× reduction**, so a long-lived host (a server typesetting many jobs) is viable.
  The small residual is the secondary per-font HarfBuzz/Graphite/ICU/kpathsea allocations (a further audit;
  partly intentional caching).

**Exit:** sequential reruns memory-bounded ✅ (big arrays freed; per-font/ICU teardown is the residual audit);
**M engines across threads to completion lock-free ✅**; static-local audit largely closed. The production
path (route file I/O through the per-instance host seams) is now in place for input + primary output.

## Phase 2.5 — Boundary seams (I/O & resource interception)  ✅ (defined & exercised; INPUT seam wired to the REAL engine)
- ✅ All seven seams defined + the bridge encoding **null seam = inert boundary, never a crash**
  (`src/core/texkit_bridge.c`), reached via `s_host`. Layer-4 `texkit-std` implements file/font/shell/log
  by wrapping hand-written C (not `.ch`), as the plan prescribes.
- ✅ **INPUT seam wired to the real engine, portably** (`patches/spikes/abi/`, `test_mem_io`): XeTeX's
  `u_open_in` gained a weak `tk_host_slurp_input()` hook; the core's strong version
  (`src/core/texkit_engine_io.c`) opens via `texkit_bridge_input_open` and reads the bytes into a buffer,
  and the `UFILE` gained a `tk_buf`/`tk_len`/`tk_pos` cursor that the read primitives
  (`UGETC`/`UUNGETC`/`UREWIND`) dispatch on. **Deliberately no `fopencookie`/`funopen`** (glibc/BSD-only,
  absent on Windows) — slurping into a plain cursor reads identically on every libc. An in-memory provider
  feeds a document the engine typesets **with zero filesystem access**, through the public ABI; weak default
  => non-hosted builds and host-declined names fall through to kpathsea; batch transparency intact.
- ✅ **OUTPUT seam wired too, portably** (`test_mem_io` also captures the result): `open_dvi_output` offers
  the primary `.xdv` to the host `output` provider; `writedvi` (redefined in `xetex.h`) appends the engine's
  DVI bytes to a per-instance `s_tk_out` capture buffer, and `dviclose` flushes it to the host vtable (the
  engine runs `-no-pdf` to emit XDV, not pipe to xdvipdfmx). No `fopencookie`. A host now feeds a document
  AND captures the 152-byte XDV result **entirely in memory** (`0xf7` = the DVI `pre` cmd) — neither
  `memdoc.tex` nor `memjob.xdv` touches disk.
- ✅ **TEXT output seam — `.log` + `\write` + terminal — via a web2c codegen change** (`patches/spikes/abi/test_logwrite.c`).
  Instead of fighting the generated `putc(c, FILE*)`, we changed *how web2c emits it*: `fixwrites` (which
  translates Pascal `write`/`writeln` — in TeX, the *only* writers of the three text channels) now emits
  `tkputc`/`tkFputs`/`tkfprintf` funnel macros. `cpascal.h` gives byte-identical defaults (every other engine
  untouched); the XeTeX build (`texmfmp.h`) routes them — plus the raw `fputs` literals in `xetex.ch` — to
  `tk_text_*` funnels that dispatch on `FILE*` identity. The open/close seam in `open_out_or_pipe`/
  `close_file_or_pipe` registers each host-served `.log`/`\write` file as a capture-cookie **sentinel** in a
  per-context `s_tk_text` registry (`splitup.c`-injected); the slot never holds a real `FILE*` and **no disk
  file is created** (audit-proven safe: nothing `fflush`/`fseek`/`fileno`s those slots). Terminal stays real
  `stdout`, funneled write-only. `test_logwrite` captures all three channels in separate memory buffers
  through the public ABI, each closed once, **zero filesystem**. **Transparency gate byte-exact**: a `-ini
  -no-pdf` torture run through stock vs. regenerated `xetex` gives identical `.log`, terminal, `.xdv`, and
  `\write` bytes (pure token rename → identity macros). Reproduce via `patches/spikes/regen-web2c.sh`.

**Exit (met against the stub AND the real engine):** ✅ bare core (all seams null) builds, links no external
resolution library, runs a trivial job producing nothing (`tests/test_abi.c`, `test_inert.c`); ✅ an
in-memory input resolver satisfies a source doc with zero filesystem — against the stub
(`tests/test_memory_provider.c`) **and against the real engine** (`patches/spikes/abi/test_mem_io.c`).

## Phase 3 — Semantic node fields (`texkit-mem.ch`)  ⛔
- ⛔ Enlarge node records, add `MY_TAG(p)`/`MY_ID(p)` accessors; "current semantic tag in force" is a
  **context field**, stamped at node-creation sites; provenance rides in `mem` through line-break & page-build.

## Phase 4 — Shipout interception & C++ draw backend (`texkit-rec.ch`)  ✅ (ABI + bridge) / ⛔ (call sites)
- ✅ `texkit_draw_hooks` + the per-node `texkit_draw_node` (coords, glyph run, semantic tag) defined and
  dispatched through the bridge (`texkit_bridge_emit_node` recovers the engine via `s_host`); the C++
  `texkit::DrawBackend` facade, the lambda-first `Engine::builder().onNode([]{…})` layer with `Node`/
  `Glyph` value views, and all three example hosts exercise it. *Nullable → inert.*
- ✅ **(spike)** The actual shipout hook call sites are DONE and verified end-to-end against the REAL
  engine: `ship_out` (begin/end page) + `hlist_out` (char-node declare-font + emit-glyph) call the bridge
  via a C shim (`src/core/texkit_rec_shim.c`). `patches/spikes/abi/test_realdraw` typesets a real cmr10
  document and receives **30 glyph nodes spelling "Hello, real XeTeX with cmr10 fonts!"** through the draw
  seam — real coordinates, real font name from the string pool — with the `.xdv` byte stream UNCHANGED
  (hooks only add calls; `test_realdoc`/`test_real_abi`/`test_fonttd`/`test_logwrite` still pass). The
  hooks live as a verified generated-C patch (`texkit-rec-xetex0.patch`, self-healing in the spike build);
  the canonical WEB form is `xetexdir/texkit-rec.ch`, pending the web2c regen that bakes it in.
- ✅ **(spike)** Wired into the **interactive Qt viewer**: `patches/spikes/abi/real_viewer_build.sh` links
  the full `examples/qt` viewer against the real engine; the GUI typesets a real document and renders it,
  with the document served to the engine through the **TeXkit input seam** (the bundle overlay; console
  shows `local __main__.tex`) and format/fonts via kpathsea fallback. Headless-verifiable via
  `--screenshot` (docs/img/texkit-real-viewer.png). Also a standalone `render_real` → PNG.
- ✅ **(spike)** Native OpenType glyph runs + rules: `hlist_out`/`vlist_out` now also emit native_word
  shaped glyph runs (real font indices) and rules (set_rule/put_rule → fraction bars, radicals). With
  these, **real XeLaTeX math papers render end-to-end** (`samples/*.tex` → `docs/img/texkit-euler.png`,
  `texkit-maxwell.png`, `texkit-analysis.png`): fontspec + unicode-math → all native OpenType → draw seam
  → QPainter/QGlyphRun. Fractions, integrals, sums, √, sub/superscripts, bold vectors, ∇, matrices.
  `run_job` gained `-etex` (LaTeX requires it). Native vs TFM glyph encoding is signalled on the node tag.
- ✅ **(spike)** Font-resolution gap closed + fidelity verified: `declare_font` now hands the host the
  engine's EXACT font file (`getFontFilename`), and the native glyph-count read was corrected
  (`native_glyph_count` .b3, not `native_length` .b2) so **ligatures render correctly**. A side-by-side vs
  stock XeLaTeX→xdvipdfmx (`docs/img/texkit-fidelity.png`) shows text/fractions/sums/integrals/scripts
  matching the ground truth.
- ✅ **(spike)** Extensible delimiters + radical surd: hooking `vlist_out`'s OWN glyph output (separate
  from `hlist_out`) renders big parens/braces (matrices, binomials, `cases`) and the radical sign. All
  three sample papers now match stock XeLaTeX→xdvipdfmx essentially pixel-for-pixel in `texkit-fidelity.png`.
- ✅ **(spike) Bit-exact fidelity verification.** The draw seam and the engine's OWN `.xdv` come from the
  same `ship_out`, so they must be identical. `patches/spikes/abi/` adds a self-checking harness:
  `render_real` dumps the seam event stream (`TKDUMP=`), `xdv_parse.py` parses the full DVI/XDV opcode set
  (incl. `define_native_font`/252, `set_glyphs`/253, `set_text_and_glyphs`/254) and reconstructs absolute
  glyph positions — implementing **TeX's exact TFM `store_scaled`** width scaling (reads the `.tfm`s) so it
  verifies *both* the native OpenType path and the classic Computer Modern path; `xdv_compare.py` aligns the
  two streams (detects any constant frame offset) and reports glyph-id / position / rule match. Driver:
  `fidelity_check.sh` (samples) / `fidelity_probe.sh <doc.tex>` (isolated single doc). **Result: the 3
  sample papers + a 22-category adversarial corpus (math accents, extensible delimiters, radicals, matrices,
  big operators, tables, boxes, ligatures/kerning, picture-mode line art, color, graphics transforms,
  multipage, raw boxes, unicode scripts, math alphabets, …) all verify EXACT MATCH — ~11.6k glyphs and ~3.4k
  rules, zero divergences, zero frame offset.** The corpus was generated + diagnosed by a multi-agent
  workflow; every divergence it could surface was caught (the harness initially flagged a TFM-metric gap in
  its own parser, since fixed). This is the systematic, data-level proof that *"our render duplicates source."*
- ✅ **ENGINE-ONLY core, reproducible build, submodule deps.** The inert stub is GONE: `texkit-core` IS the
  real de-globalized engine (`cmake/TeXkitEngineReal.cmake` links the vendored engine via an INTERFACE
  target — `--start-group` for the circular static deps, `-no-pie`, C++17 + libm/libstdc++), and
  `example_qt_canvas` always renders real documents. The engine is built from the
  `third_party/texlive-source` **git submodule** (pristine upstream, patches applied at build time) by
  `scripts/build-engine.sh` (configure + `make -k` + vendored kpathsea), invoked by CMake on demand. Verified:
  9/9 CTests against the real engine, euler renders through the main-CMake viewer, and a from-scratch engine
  build reproduces `libxetex.a`. Fixed a real per-run leak (`texkit_run` now frees the memory image each run:
  200 reruns 21 GB → 154 MB). Repo's initial commit established (the engine source is a submodule, not vendored).
- ⛔ Remaining: box/list debug outlines, tag plumbing; run `texkit-rec.ch` (~6 hook sites) through the web2c
  regen to bake the hooks into the codegen (currently a self-healing generated-C patch, re-applied by the
  reent step).

## Phase 5 — Custom primitives (`texkit-prim.ch`)  ✅ (registry + in-handler API) / ⛔ (primitives)
- ✅ Command registry on `texkit_engine` + the in-handler API (`texkit_cmd_set_tag`/`get_tag`/
  `emit_marker`/`scan_int`) defined and dispatched via `texkit_bridge_command`; the
  command→tag→shipout provenance path is exercised in `tests/test_command_draw.c`. *Nullable → undefined.*
- ⛔ `primitive(...)` registrations + `main_control` dispatch (need the real engine).

---

## Cross-cutting (every phase)
- **`triptrap` is the constant oracle** — re-run after every change; a diff is a stop-and-investigate event.
- **Upstream-merge discipline** — the fork is exactly the web2c patch + the ordered `texkit-*.ch` stack;
  cite procedure names (not module numbers) in `.ch` context lines.
- **EXTERN-funnel totality is load-bearing** — if web2c emits any global outside the funnel it silently
  stays global and breaks reentrancy.
- **web2c benefits all engines** — the codegen change de-globalizes pdfTeX/Metafont/BibTeX too; decide
  XeTeX-only vs upstreamable.
