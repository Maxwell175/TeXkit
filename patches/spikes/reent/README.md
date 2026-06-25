# Phase-2 reentrancy / concurrency spike

Proves the property the whole TeXkit thesis rests on: once de-globalized, the
XeTeX engine carries **all** its mutable engine state in the per-instance
`xetex_context` (reached through the thread-local `xetex_tls_ctx`), so it can be
re-entered after a run and instantiated more than once with isolated state.
Stock XeTeX can do neither — it runs once, mutating file-scope globals, then
`exit()`s the process.

## How it works (no change to the generated engine)

- `xetexextra.c` is recompiled with `-Dmain=texkit_xetex_main`, so the driver
  owns the process `main`.
- The engine's `uexit` — its *only* process exit, reached on **both** normal
  completion (`mainbody` → lab9999) and `jump_out` — is overridden **inside the
  engine** (`xetexextra.c`, Phase 2.4): when `ctx->s_library_mode` is set it
  `longjmp`s through the per-instance `ctx->s_jump_buf` (carrying
  `s_exit_code`) instead of `exit()`ing. The driver arms that frame with
  `setjmp(ctx->s_jump_buf)` — exactly the shape of the Layer-3 `texkit_run`.
  A batch run leaves `s_library_mode` 0 and exits as stock (transparency intact).
- Before each run the driver points `xetex_tls_ctx` at a **fresh zeroed**
  `xetex_context`. A zero `s_readyalready` makes the engine perform its full
  init, so every run is independent of all prior runs. Fatal/errored runs
  recover the same way (uexit(1)→longjmp) and the next instance runs clean.

Build + run:
```sh
# from the web2c build dir, after `make xetex`
sh patches/spikes/reent/build.sh                 # or: build.sh "-fsanitize=thread"
TEXMFCNF=<src>/texk/kpathsea ./reent_spike seq 6      # sequential reruns
TEXMFCNF=<src>/texk/kpathsea ./reent_spike parlock 4  # threads, whole run serialized
TEXMFCNF=<src>/texk/kpathsea ./reent_spike par 4      # threads, mainbody concurrent
```

## Results

| mode | what it exercises | result |
|---|---|---|
| `seq N` | N reruns in one process, fresh context each | ✅ all complete; each instance's output is correct & isolated (alternating jobs keep `count0=111` vs `222` distinct) |
| `parlock N` | N threads, **whole run** serialized | ✅ every thread hosts a full engine instance to completion with correct isolated output |
| `par N` | N threads, `maininit` serialized, **`mainbody` concurrent** | ✅ **LOCK-FREE: 16 concurrent threads × 10 trials = 160 overlapping engine runs, every one produced correct isolated output, deterministically** |

`maininit` is still serialized because it runs getopt (process-global `optind`,
not MT-safe) and one-time setup; the actual typesetting (`mainbody`) overlaps
fully. The single-run **transparency gate still passes byte-for-byte** after all
the edits, so reentrancy + concurrency were bought without changing stock behavior.

## A real reentrancy bug this spike caught (Phase 2.3 static-local)

`XeTeX_ext.c:makeutf16name` cached its buffer size in a `static int name16len`,
but `nameoffile16` is per-instance: a fresh instance has it NULL while the
static still claimed "big enough", so the next instance wrote through a NULL
pointer → SIGSEGV on run #2. Fixed by sizing the buffer from the per-instance
`namelength` every call (filename conversion is not hot). This is the canonical
shape of a reentrancy-breaking static local.

Also made `argc`/`argv` (`lib/texmfmp.c` + `lib/lib.h`) `__thread`: they are
per-invocation *driver* state read during the run, so a multi-instance host
needs them per-thread.

## What made `par` lock-free (the driver/discovery de-globalization)

The per-instance engine state was already isolated; the concurrent races were
all in the shared **driver/discovery layer**, fixed here:

- **kpathsea** — was one process-global instance (`kpse_def_inst`) with mutating
  caches. Made `kpse_def_inst` `__thread` and `kpse_def` the macro
  `(&kpse_def_inst)` (it is read-only), so each thread gets its own discovery
  state. This requires linking the **vendored** kpathsea (the system `.so` can't
  be changed) and recompiling the few engine objects that reference
  `kpse_def`/`kpse_def_inst` (via macros like `kpse_program_name`) against the
  TLS-aware `<kpathsea/types.h>` — otherwise `ld` rejects the TLS/non-TLS symbol
  mismatch (`error adding symbols: bad value`). `build.sh` does exactly that for
  the four objects (`texmfmp.c`, `xetex0.c`, `xetexini.c`, `openclose.c`,
  `setupvar.c`).
- **per-invocation driver globals in `texmfmp.c`** — `argc`/`argv` and the
  option-derived statics (`c_job_name`, `user_progname`, `user_cnf_*`,
  `last_*`, `srcspecialsoption`) are set while parsing options and read during
  the run; a concurrently-starting instance overwrote them, corrupting e.g. the
  log filename (`Transcript written on ^^KD^^J.log`). Made per-thread (`TK_TL`).
- **`topenin`'s `static UFILE termin_file`** — made `__thread`.
- **getopt** (`optind`/`optarg`) — process-global, not MT-safe; left shared and
  covered by serializing `maininit` (the only getopt user).

Still off-path (de-globalize if exercised concurrently): `ipcpage`'s
`static begun`, `synctex_tag_counter`, the shaping scratch buffers, the harfbuzz
`ufuncs` (shared read-only shaping infra — init-race only). The eventual
production design routes file I/O through the per-instance host seams so
`mainbody` touches no shared global I/O state at all; the thread-local approach
here is the pragmatic equivalent that proves the engine genuinely runs N-up.

## TSan-verified: `mainbody` is race-free (`par` mode)

Built with `bash build.sh "-fsanitize=thread"` and run as `reent_spike par 8`,
ThreadSanitizer reports **0 data races** ("[reent] DONE; 0 unexpected exits").
Getting there fixed real pre-existing mainbody races on hand-C *lib* globals that
escaped de-globalization (they're not web2c globals): `texinputtype`,
`fullnameoffile`, `tfmtemp`/`ocptemp` (`lib/openclose.c`, made `__thread`), and
the shared static `struct tm` from `localtime`/`gmtime` in `get_date_and_time`
(`lib/texmfmp.c`, switched to `localtime_r`/`gmtime_r`). All output-neutral.

The `parnolock N` mode (lock_mode 0) runs with **no** maininit lock to show what
the lock guards: TSan then flags glibc `optind` (getopt), `translate_filename`,
`start_time_set`, etc. — so the maininit serialization is kept deliberately as a
proven-minimal setup lock; `mainbody` overlaps fully and lock-free.
