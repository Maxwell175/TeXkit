# Public-ABI → real-engine spike

Proves the headline claim of the whole project: the **public TeXkit C ABI**
(`texkit_create` / `texkit_run` / `texkit_destroy` from `include/texkit/*.h`)
drives the **real de-globalized XeTeX engine** — per-instance, reentrant, and
concurrent — via the Layer-1 "stub → real engine" swap the plan promised.

## The swap: one compile flag, zero public/bridge changes

The Layer-3 core (`src/core/`) now supports two Layer-1 backends behind
`TEXKIT_ENGINE_REAL`:

| | default (stub) | `-DTEXKIT_ENGINE_REAL` |
|---|---|---|
| `xetex_context` | `xetex_context_stub.h` (inert) | generated `xetexd.h` (real) |
| `texkit_create` | `xetex_context_init` allocates stub arrays | engine self-allocates in `mainbody` |
| `run_job` | seam exerciser (no typesetting) | builds argv → `maininit`+`mainbody` |
| `texkit_run` | `run_job` returns a status | engine exits via `uexit`→`longjmp` (Phase 2.4); `history` ≥ 3 ⇒ fatal |

**Nothing in `include/texkit/` changed and `texkit_bridge.c` is untouched** — exactly
the physical split `texkit_internal.h` was designed for. The stub build still
passes 7/7 CTest tests; only the flagged lines differ.

## Result

```
$ TEXMFCNF=… ./test_real_abi          # sequential: 2 engines
[abi] texkit_run(abi_inst1) -> status 0     # abi_inst1.log: INSTANCE=1-count0=111
[abi] texkit_run(abi_inst2) -> status 0     # abi_inst2.log: INSTANCE=2-count0=222
$ TEXMFCNF=… ./test_real_abi 8        # concurrent: 8 engines, one per thread
[abi] 8/8 concurrent engines returned TEXKIT_OK   # 8/8 logs correct & isolated
```

Each `texkit_run` compiles a real `.tex` to a real `.log` on disk. Distinct
engines run lock-free (the per-engine `run_lock` is the only sync); `maininit`
is serialized inside `run_job` because libc getopt (`optind`) is process-global.

## Build

`build.sh` (run from the web2c build dir) reuses the reentrancy spike's engine
objects (TLS-aware kpathsea + renamed `main` + library `uexit`), compiles the
six core sources with `-DTEXKIT_ENGINE_REAL`, and links the public-ABI test.
Because the real `xetex_context` pulls the full engine header chain, the core
TUs compile with the engine's include set (freetype/harfbuzz/icu/…).

## INPUT now flows through the host io seam (`test_mem_io`) — portably

XeTeX's `u_open_in` (`xetexdir/XeTeX_ext.c`) was given a weak hook
`tk_host_slurp_input()`; the TeXkit core's strong version
(`src/core/texkit_engine_io.c`, real backend only) offers the name to the host
`io` provider via `texkit_bridge_input_open` and, if served, reads **all** the
bytes into one buffer. The `UFILE` gained a `tk_buf`/`tk_len`/`tk_pos` cursor,
and the read primitives (`UGETC`/`UUNGETC`/`UREWIND`) dispatch on it.

This is deliberately **portable** — no `fopencookie` (glibc-only) or `funopen`
(BSD-only); neither exists on Windows, so a custom-backed `FILE*` is impossible
there. Slurping into a plain in-memory cursor reads identically on every libc.

```
$ ./test_mem_io          # an in-memory provider serves "memdoc"; no file on disk
[mem-io] served 'memdoc' from memory (85 bytes)
[mem-io] texkit_run -> status 0      # memjob.log: {MEMORY-DOC-count0=777 ...}
```

The host thus feeds a document from memory with **zero filesystem access** for
the source (Phase-2.5 contract, against the real engine through the public ABI).
A name the host declines (`found==0`) falls straight through to kpathsea, and a
build with no `io` provider behaves exactly as before — the weak default returns
NULL. The batch engine is unaffected (transparency gate still byte-exact).

## OUTPUT now flows through the host output seam too (`test_mem_io`)

Symmetric to input, and equally portable. XeTeX's `open_dvi_output` offers the
primary `.xdv` to the host `output` provider (`texkit_bridge_output_open`); if
accepted, the per-instance `s_tk_out` cookie is set, `writedvi` (redefined in
`xetex.h`) appends the engine's DVI bytes to a growable in-memory buffer instead
of `fwrite`ing them, and `dviclose` flushes the whole buffer to the host vtable.
The real engine runs with `-no-pdf` so it emits XDV (host-captured) rather than
piping to xdvipdfmx.

```
[mem-io] served 'memdoc' from memory (101 bytes)        # INPUT seam
[mem-io] capturing output 'memjob.xdv' (primary=1) ...  # OUTPUT seam
[mem-io] captured 152 .xdv bytes in memory (first 4: f7 07 01 83)
```

`0xf7` (247) is the DVI/XDV `pre` command — a valid stream, captured with **zero
filesystem**: neither `memdoc.tex` nor `memjob.xdv` ever touches disk. A host can
now feed a document and capture the typeset result entirely in memory, through
the public ABI, with the real engine.

## Precompiled formats load through the ABI too (`test_fmt`)

`run_job` honors `opts.format_name`: set => `-fmt=NAME` (load that `.fmt`); unset
=> `-ini` (virgin engine, e.g. to `\dump`). `test_fmt` builds a format in one
engine instance (`-ini` on `bug73.tex`, which `\input`s `basic.tex` and `\dump`s
`tkfmt.fmt`) and loads it in a *second* instance:

```
[fmt] texkit_run(fmt=(none/-ini), job=tkfmt) -> status 0   # wrote tkfmt.fmt (4.2 MB)
[fmt] texkit_run(fmt=tkfmt,       job=usejob) -> status 0
# usejob.log:  TKFMT-LOADED fmtname=[basic]
```

`\fmtname` expands to `basic` — a macro **defined only in the dumped format** —
so the format's full state (macros + catcodes) was undumped into the fresh
per-instance engine. That is Phase-2.2 dump/undump consistency, across two
separate `texkit_create`/`run`/`destroy` instances, through the public ABI. A
host can now precompile a format once and run real documents against it.

## Per-instance teardown bounds memory (`test_teardown`)

`texkit_destroy` frees the ~62 `xmallocarray`'d per-context arrays
(`tk_engine_free_arrays` in `XeTeX_ext.c` — the malloc bases `s_yzmem`/`s_zeqtb`/
`s_yhash`/… , never the computed offset aliases). 200 create/run/destroy cycles
in one process:

```
[td] RSS after run 1: 8616 KiB ; after run 200: 14100 KiB ; growth: 5484 KiB
[td] verdict: BOUNDED (teardown works)
```

~10 KiB/run (and decreasing) instead of the ~4 MB/run the array image would
otherwise leak — a ~400× reduction, so a server typesetting many jobs stays
flat. (`test_teardown` loads only `cmr10`, a classic TFM font with no layout
engine, so it does not exercise the native-font residual — see below.)

## Native-font teardown + reentrancy (`test_fonttd`)

`test_teardown` uses a TFM font; the per-font **HarfBuzz/FreeType/Graphite**
residual only appears with a real **OpenType** font. `test_fonttd` loads one by
path (`\font\x="[…/C059-Roman.otf]"`) every cycle, which built a
`XeTeXLayoutEngine` (FT_Face + hb_font/face + shaper) that previously leaked
~960 KiB/run. This path had never been run reentrantly, so it hid three
pre-existing bugs (all fixed): a non-context `static xdvBufSize` desynced from
its per-context buffer (NULL write on run 2); the **process-singleton** font
manager double-closing its ICU converters each run (crash); and the layout-engine
leak itself. `tk_engine_free_arrays` now releases each loaded native font
(`releasefontengine` → `deleteLayoutEngine`, completed to free the engine record
+ features + ShaperList), bounded by a high-water mark captured in `makefontdef`
(the DVI postamble decrements `font_ptr` to 0, and the font arrays are
uninitialised past the loaded fonts, so neither is a safe bound).

```
[fonttd] RSS run1=19072  mid=27752  end=29296 KiB ; first-half=8680 tail=1544 KiB (30.9 KiB/run tail)
[fonttd] verdict: BOUNDED (font teardown works; leak plateaus)
```

~960 → ~30 KiB/run steady-state (the tail plateaus — the remainder is the legit
process-level font-manager/FreeType/glyph-bbox caches), no crash to 150+ cycles,
and the standalone-xetex transparency gate stays byte-identical (the release runs
only in `texkit_destroy`, never in a normal run). The release is concurrency-safe:
it frees only this context's uniquely-owned engines, never the shared singleton.

## Concurrency is now TSan-clean

`mainbody` overlaps fully across instances; running the reentrancy spike under
ThreadSanitizer (`reent_spike par 8`, `-fsanitize=thread`) is now **0 data races**.
TSan surfaced real pre-existing races on hand-C *lib* globals that escaped
de-globalization (`texinputtype`, `fullnameoffile`, `tfmtemp`; the shared static
`struct tm` in `get_date_and_time`) — all fixed (`__thread` / `localtime_r`),
output-neutral. The brief `maininit` serialization is kept deliberately: `parnolock`
mode shows dropping it races on glibc `optind` + setup globals, for a
microsecond-scale gain while the bulk is already lock-free.

## Real-world capstone: real font + real text + captured XDV (`test_realdoc`)

The whole stack, end to end, through the public ABI: instance 1 builds a format
that loads a real font (`\font\rm=cmr10` + `\dump` => `mini.fmt`); instance 2
loads it and typesets an actual sentence, shipping a page; the host output seam
captures the result in memory.

```
[real] run(fmt=-ini, job=mini) -> 0           # built mini.fmt (cmr10 TFM loaded)
[real] capturing 'rdoc.xdv' (primary=1)
[real] run(fmt=mini, job=rdoc) -> 0
[real] captured 252 .xdv bytes (first byte 247 = DVI pre)   # rdoc.xdv NOT on disk
```

So the de-globalized engine handles real fonts, real text, and real formats, and
the host captures the typeset XDV (glyph geometry) entirely in memory — the
actual embedding use case. (Needs a real texmf in the environment for `cmr10.tfm`;
the runner sets `TEXMFROOT`/`TEXMFVAR`/`TEXFORMATS`.)

## Text output too: `.log` + `\write` + terminal, via a web2c codegen change (`test_logwrite`)

The remaining output channels — the `.log` transcript, `\write` streams, and the
terminal — are now host-redirectable too, and **portably** (no `fopencookie`).
The trick is to change *how web2c emits things* rather than fighting the
generated `putc(c, FILE*)` after the fact. In TeX these three channels are the
*only* targets of Pascal `write`/`writeln`, and every one of those is translated
by the `fixwrites` tool — so `fixwrites` output is, by construction, exactly the
redirectable set and nothing binary. We made `fixwrites` emit `tkputc` /
`tkFputs` / `tkfprintf` funnel macros instead of bare `putc`/`Fputs`/`fprintf`;
`cpascal.h` gives them byte-identical defaults (so every other web2c engine is
untouched), and the XeTeX build (`texmfmp.h`, gated on `XeTeX`) routes them — plus
the handful of raw `fputs` literals in `xetex.ch` — to `tk_text_*` funnels.

Dispatch is on `FILE*` identity. The open/close seam in `open_out_or_pipe` /
`close_file_or_pipe` (`lib/texmfmp.c`) offers each `.log`/`\write` file to the
host; on acceptance the engine's slot (`s_logfile` / `s_writefile[k]`) holds a
capture-cookie *sentinel* — never a real `FILE*` — and **no disk file is
created**. The audit proved this is safe: nothing in the engine ever
`fflush`/`fseek`/`fileno`s those slots (only the write funnel + `aopenout`/
`aclose`, all owned by the seam). The terminal stays a real `stdout` (15
`fflush(stdout)` sites depend on it) and is funneled write-only. Every other
`FILE*` (stderr, a declined channel, an unhooked stream) falls straight through
to libc. State is per-context (`s_tk_text` registry on `xetex_tls_ctx`), so
channels are thread-isolated; gated on `s_host`, so a non-hosted engine is inert.

```
[logwrite] capturing TERMINAL channel: '<terminal>' (primary=0)
[logwrite] capturing LOG channel: 'tklog.log' (primary=0)
[logwrite] capturing WRITE channel: 'tkstream.txt' (primary=0)
[logwrite] LOG: 276 bytes (closes=1), WRITE: 30 bytes (closes=1), TERM: 226 bytes (closes=1)
[logwrite] \write[3] captured: "HELLO-WRITE-STREAM-count0=777\n"
[logwrite] verdict: PASS (log + \write + terminal captured in memory, zero filesystem)
```

A host now captures the `.log`, each `\write` stream, and the console entirely in
memory, in three separate buffers, through the public ABI — with the `.tex`
source, the `.xdv`, the `.log`, and the `\write` target all off disk.

**Transparency gate holds byte-for-byte.** Because the change is a pure token
rename backed by identity macros, the de-globalized standalone `xetex` (no host)
produces output bit-identical to stock. Verified directly: a `-ini -no-pdf` run
of a torture doc through stock vs. the regenerated `xetex` gives an **identical
`.log`, identical terminal, byte-identical `.xdv`, and byte-identical `\write`
stream**. The 7/7 stub CTest suite is likewise unaffected.

## Regenerating after a codegen change

A `fixwrites.c` / `splitup.c` / engine-header edit only reaches the spikes after
the generated engine C is rebuilt. Run `patches/spikes/regen-web2c.sh` first
(rebuilds `fixwrites`+`splitup`, regenerates `xetex0.c`/`xetexini.c`/`xetexd.h`,
and splices the recompiled `XeTeX_ext.o` — with the weak `tk_text_*` defaults —
into `libxetex.a`), then `patches/spikes/abi/build.sh`.

## What's still a shortcut

The `maininit` setup stays serialized **by design**: TSan (`parnolock` mode)
shows the brief setup races on glibc `optind` (getopt) + `translate_filename` /
`start_time_set` / … — dropping it needs a getopt-bypass reimplementation of
`parse_options` for a microsecond-scale gain, while `mainbody` (the bulk) is
already race-free and lock-free. `\write18`/pipe targets deliberately keep their
`popen` path (the pipe branch runs before the text seam). The native-font
teardown leaves a small, plateauing process-level cache (font-manager singleton /
FreeType / glyph-bbox) — a bounded cache, not a per-run leak.
