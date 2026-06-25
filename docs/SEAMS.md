# TeXkit Boundary Seams

The core's defining property: a **seam** at every boundary, with **no implementation supplied** for
any of them. Each seam is a function-pointer table (or a single callback) installed at `texkit_create`
and reached, from inside the engine, only through the per-instance `s_host` back-pointer.

**Null seam = inert boundary, never a crash.** This is encoded once, in the bridge
(`src/core/texkit_bridge.c`), so the engine and the `.ch` hook sites never null-check a callback.

| # | Seam | ABI type (`include/texkit/`) | Config field | NULL ⇒ inert behavior |
|---|------|------------------------------|--------------|-----------------------|
| 1 | Input resolution + open | `texkit_io_provider.input_open` (`texkit_io.h`) | `cfg.io` | every lookup misses (`found=0`) |
| 2 | Output open + write | `texkit_io_provider.output_open` (`texkit_io.h`) | `cfg.io` | writes discarded (`accepted=0`) |
| 3 | Terminal + log | `texkit_log_sink` (`texkit_diag.h`) | `cfg.log` | narration dropped; errors auto-continue |
| 4 | Shell-escape | `texkit_shell_hooks` (`texkit_shell.h`) | `cfg.shell` | `\write18` / pipe-in **denied** |
| 5 | System-font discovery | `texkit_font_hooks` (`texkit_font.h`) | `cfg.font` | by-name lookup `NOT_FOUND` |
| 6 | Draw / shipout | `texkit_draw_hooks` (`texkit_draw.h`) | `cfg.draw` | shipout renders nothing |
| 7 | Command dispatch | `texkit_command_registry` + `texkit_cmd_*` (`texkit_command.h`) | `cfg.commands` | primitive undefined |

Two cross-cutting tables round out the surface: the optional `texkit_allocator` (`texkit_engine.h`,
NULL ⇒ `malloc`/`free`) and the two-channel error model (`texkit_status` + the optional library-owned
`texkit_error`, `texkit_status.h`).

---

## Semantics shared by all seams

- **Installed by value, copied at create.** `texkit_create` copies each seam table into the engine
  (`texkit_internal.h`), so the `texkit_config` and the tables need not outlive the call — but each
  table's `userdata` must outlive the engine. A per-seam *have-flag* records that a (possibly partially
  filled) table was supplied, so "absent" and "present but this op is null" are distinguishable.
- **Reached only via `s_host`.** A `.ch` hook site calls a bridge function with the live
  `xetex_context *`; the bridge recovers the engine with `texkit_engine_of(ctx)` (= `ctx->s_host`) and
  dispatches. No globals; Layer 1 never names a Layer-3 type.
- **Capability-complete, assumption-free.** The resolution seam abstracts *logical name + `texkit_kind` →
  byte handle*. It assumes **no** filesystem, path syntax, or network. A host backs it with disk
  (`texkit-std`'s POSIX provider), in-memory editor buffers (`texkit-std`'s memory provider), a
  content-addressed cache, or an on-demand fetcher — all behind one interface.
- **One byte-reader path.** Files (seam 1), font bytes (seam 5), and shell pipe-in (seam 4) all deliver a
  `texkit_input_handle` + `texkit_input_vtable`. The engine owns the read side and calls
  `vtable->close` **exactly once** on every path — normal, error, teardown, or `longjmp`.
- **`absent, fine` vs `absent, error` stays out of the status channel.** Input presence is the
  `found`/`accepted` flag on the open result; the open function's *return status* is reserved for
  host-internal failure (out-of-memory, permission). This is what lets `\openin`'s benign probe and a
  required `\input`'s hard failure share one protocol.

---

## How each seam is cut (mechanism)

Seams 1–5 (files, output, log, shell, fonts) live in **hand-written C** today (the web2c lib,
`XeTeX_ext.c`, and — in stock XeTeX — kpathsea). They are intercepted by **replacing/wrapping those C
functions** and routing through the engine's seam tables, exactly as Tectonic swapped its I/O library
wholesale. No `.ch` is needed for them.

Seams 6 (draw) and 7 (command) need the node/primitive machinery and are cut with `.ch` files:
`texkit-rec.ch` adds the per-node hook call sites inside `hlist_out`/`vlist_out`; `texkit-prim.ch` adds
the `primitive(...)` registrations and `main_control` dispatch. Both still bottom out in the same bridge.

In this repository, the bridge and all seven seams are implemented and exercised against the **stub
engine**; the `.ch` hook sites attach to the real call sites when the web2c engine lands
(see [ENGINE_INTEGRATION.md](./ENGINE_INTEGRATION.md)).

---

## Region → source-command mapping (the editor payoff)

Two halves, both in the ABI:

1. **Stamping.** A custom primitive (seam 7) handler calls `texkit_cmd_set_tag(cc, tag, tag_id)` to set
   the *current semantic tag in force* — a context field. Every node created afterward inherits it (the
   plan's Phase-3 `texkit-mem.ch` mechanism; the stub keeps it on the context's `s_cur_tag`).
2. **Delivery.** That `(tag, tag_id)` rides the node through line-breaking and page-building and arrives
   on `texkit_draw_node.tag` / `.tag_id` at shipout (seam 6). The host maps a rendered rectangle back to
   the *specific command invocation* that produced it — not just a category.

The white-box test `tests/test_command_draw.c` exercises this whole path end-to-end against the stub.

---

## `texkit-std`: opt-in implementations (NOT part of the core)

`texkit-std` (Layer 4, `include/texkit/texkit_std.h`) ships conventional implementations a host can opt
into. They merely *fill* the seam interfaces the core defines:

| Component | Seam | Notes |
|-----------|------|-------|
| `texkit_std_log_stdio` | 3 | diagnostics → stdout/stderr by severity |
| `texkit_std_shell_system` | 4 | `system()`/`popen()` — **dangerous by design**, opt-in only |
| `texkit_std_font_null` | 5 | placeholder; where fontconfig/CoreText/DirectWrite plugs in |
| `texkit_std_mem_*` | 1, 2 | in-memory provider (zero filesystem) + output capture |
| `texkit_std_posix_*` | 1, 2 | rooted stdio disk resolver (intentionally **not** kpathsea) |

The core links none of these and none of their dependencies. A kpathsea-backed resolver and a platform
font resolver would be added to `texkit-std` behind their own `find_package` guards — never pulled into
`texkit-core`, which is where kpathsea's global state stays quarantined.
