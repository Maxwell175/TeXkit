/* test_facade_fluent.cpp - the lambda-first C++ facade: Engine::builder() with
 * lambdas (no subclassing), value-view payloads (Node/Glyph/Page/FontRef/Diag +
 * Sp), RunOptions fluent runner, Result<T> dual-mode error handling, MemoryFiles
 * RAII round-trip, the heap-State move invariant, and exception containment.
 *
 * Black-box: drives only the public ABI. (A registered \command is not invoked
 * by typesetting - no command primitive is wired - so that path is covered
 * white-box in test_command_draw.c; here we verify the registration machinery
 * and the lambda bridge instead.) */
#include "texkit/texkit.hpp"
#include "test_util.h"

#include <cmath>
#include <string>

using namespace texkit;

/* A failing allocator to force a texkit_create failure (both alloc+free must be
 * present or the table is treated as absent; alloc returns NULL => init fails). */
static void *TEXKIT_CALL fail_alloc(void *, std::size_t)            { return nullptr; }
static void *TEXKIT_CALL fail_realloc(void *, void *, std::size_t)  { return nullptr; }
static void  TEXKIT_CALL fail_free(void *, void *)                  {}

/* Compile-time: every trampoline is assignable to its C fnptr field, i.e. the
 * TEXKIT_CALL convention matches (constraint #5). Structural check. */
static void abi_shape_check() {
    texkit_draw_hooks d; TEXKIT_INIT_STRUCT(d);
    d.begin_page = &detail::tk_begin; d.emit_node = &detail::tk_emit;
    d.end_page = &detail::tk_end;     d.declare_font = &detail::tk_declfont;
    texkit_log_sink l; TEXKIT_INIT_STRUCT(l);
    l.emit = &detail::tk_log; l.prompt = &detail::tk_prompt;
    texkit_shell_hooks s; TEXKIT_INIT_STRUCT(s);
    s.authorize = &detail::tk_shell_auth; s.execute = &detail::tk_shell_exec;
    (void)d; (void)l; (void)s;
}

int main() {
    abi_shape_check();

    /* ===== A. Lambda-first callbacks fire on a run; value views decode =====
     * A self-contained shipout job (a rule => one page, one RULE node) drives the
     * draw seam through the lambda bridge. Asserts that the page/endPage/node
     * callbacks fire and their value views are usable. The rule node is not text,
     * so the glyph/font paths are not asserted here. */
    {
        int pages = 0, endPages = 0, nodes = 0, logs = 0;
        double pageWidthPt = 0.0;

        MemoryFiles files;
        files.input("j.tex", "\\shipout\\hbox{\\vrule width5pt height5pt}\\end\n");

        Engine eng = Engine::builder()
            .ownFiles(std::move(files))
            .onPage([&](const Page &p) { ++pages; pageWidthPt = p.width().pt(); })
            .onEndPage([&](const Page &) { ++endPages; })
            .onNode([&](const Node &n) {
                ++nodes;
                (void)n.kind(); (void)n.x().pt();   /* value views are usable */
            })
            .onLog([&](const Diag &d) {
                ++logs; (void)d.severity(); (void)d.category(); (void)d.message();
            })
            .buildOrThrow();

        CHECK(static_cast<bool>(eng));

        Result<void> r = eng.run(RunOptions{}.input("j.tex").jobName("j").nonstop());
        CHECK(r.ok());
        CHECK(pages >= 1);
        CHECK(endPages >= 1);
        CHECK(nodes >= 1);                  /* the shipped rule node */
        CHECK(pageWidthPt > 0.0);           /* a real, positive page width */
        (void)logs;                         /* real engine emits no log here; not required */
    }

    /* ===== B. MemoryFiles RAII round-trip (engine OWNS the provider) =====
     * The engine ships one page; the captured .xdv must be real output: non-empty
     * and beginning with the XDV preamble opcode `pre` (0xF7 = 247). */
    {
        MemoryFiles files;
        files.input("doc.tex", "\\shipout\\hbox{\\vrule width5pt height5pt}\\end\n");

        Engine eng = Engine::builder()
            .ownFiles(std::move(files))
            .jobName("paper")
            .buildOrThrow();

        eng.run(RunOptions{}.input("doc.tex").jobName("paper").nonstop()).value();

        MemoryFiles *mem = eng.memory();
        CHECK(mem != nullptr);
        if (mem) {
            std::string_view xdv = mem->output("paper.xdv");
            CHECK(!xdv.empty());
            if (!xdv.empty())
                CHECK_EQ_INT(static_cast<unsigned char>(xdv[0]), 0xF7);  /* XDV `pre` */
        }
    }

    /* ===== C. Move invariant: callback userdata survives an Engine move ===== */
    {
        int nodes = 0;
        MemoryFiles files;
        files.input("j.tex", "\\shipout\\hbox{\\vrule width5pt height5pt}\\end\n");
        Engine a = Engine::builder()
            .ownFiles(std::move(files))
            .onNode([&](const Node &) { ++nodes; })
            .buildOrThrow();

        Engine b = std::move(a);
        CHECK(static_cast<bool>(b));
        CHECK(!static_cast<bool>(a));               // NOLINT(bugprone-use-after-move)

        /* Run the MOVED engine: if the heap State had relocated, the C side's
         * captured userdata would now dangle. ASan would catch a UAF here. The
         * shipout job emits a node so the moved-in callback must fire. */
        CHECK(b.run(RunOptions{}.input("j.tex").jobName("moved").nonstop()).ok());
        CHECK(nodes >= 1);
    }

    /* ===== D. Exception containment: a throwing lambda is contained, no escape =====
     * The shipout job emits a node and the onNode lambda throws on every node. The
     * noexcept trampoline (tk_emit) MUST catch the C++ exception and convert it to
     * a draw-flow value -- never letting it unwind through the C engine. We assert
     * the exception is contained (the run returns normally, no crash, the lambda
     * fired). NOTE: the real engine's draw hook sites currently DISCARD the draw
     * flow (the rule/glyph emit sites cast the shim return to void), so a host
     * draw-abort does not yet surface as TEXKIT_ABORTED -- that propagation is
     * unimplemented, so we do not assert the run status here. */
    {
        int seen = 0;
        MemoryFiles files;
        files.input("j.tex", "\\shipout\\hbox{\\vrule width5pt height5pt}\\end\n");
        Engine eng = Engine::builder()
            .ownFiles(std::move(files))
            .onNode([&](const Node &) -> DrawFlow { ++seen; throw std::runtime_error("boom"); })
            .buildOrThrow();

        Result<void> r = eng.run(RunOptions{}.input("j.tex").jobName("throws").nonstop());
        (void)r;                                    /* no exception escaped the run */
        CHECK(seen >= 1);                           /* the throwing lambda fired and was contained */
        CHECK(static_cast<bool>(eng));              /* engine survived the contained throw */
    }

    /* ===== E. Run-failure error ownership (borrowed last_error, never freed) =====
     * A bogus format name fails. On the REAL engine the failed format build is a
     * TeX fatal (not a clean TEXKIT_ERR_FORMAT) and the engine becomes fatal. */
    {
        MemoryFiles files;
        files.input("doc.tex", "\\end\n");
        Engine eng = Engine::builder()
            .ownFiles(std::move(files))
            .buildOrThrow();

        Result<void> r = eng.run(RunOptions{}.format("texkit-no-such.fmt").input("doc.tex").nonstop());
        CHECK(!r.ok());
        CHECK_EQ_INT(r.status(), TEXKIT_ERR_TEX_FATAL);
        CHECK(!r.error().message().empty());        /* snapshotted from the borrowed error */
        CHECK(eng.isFatal() == true);               /* a fatal makes the engine destroy-only */

        /* Result.value() throws texkit::Error in throw-on-demand mode. */
        bool threw = false;
        try { r.value(); } catch (const Error &e) { threw = true; CHECK_EQ_INT(e.status(), TEXKIT_ERR_TEX_FATAL); }
        CHECK(threw);
    }

    /* ===== F. Create-failure error ownership (out-param freed; no leak/double-free) ===== */
    {
        texkit_allocator a; TEXKIT_INIT_STRUCT(a);
        a.alloc = fail_alloc; a.realloc = fail_realloc; a.free = fail_free;

        Result<Engine> r = Engine::builder()
            .onNode([](const Node &) {})
            .allocator(a)
            .build();
        CHECK(!r.ok());
        CHECK(!r.error().message().empty());
        CHECK(texkit_status_is_error(r.status()));
    }

    /* ===== G. Dynamic command registration via lambda (post-create, pre-run) =====
     * Exercises the registration machinery + the lambda command bridge. The real
     * engine does not invoke the unreferenced \command during a plain run, so we
     * verify registration succeeds and a subsequent valid run completes OK. */
    {
        Engine eng = Engine::builder()
            .onNode([](const Node &) {})
            .buildOrThrow();

        Result<void> reg = eng.registerCommand("texkitanchor", [](CmdContext &cc) -> Status {
            return cc.setTag(4242u, 7u);
        });
        CHECK(reg.ok());                            /* deque keeps &Cmd stable; bridge accepts it */

        /* a plain command-via-builder path also builds cleanly and runs */
        MemoryFiles files;
        files.input("j.tex", "\\end\n");
        Engine eng2 = Engine::builder()
            .ownFiles(std::move(files))
            .command("texkithighlight", [](CmdContext &cc) {
                std::int32_t id = cc.scanInt().value_or(0);
                cc.setTag(42u, static_cast<std::uint32_t>(id));
            })
            .buildOrThrow();
        CHECK(static_cast<bool>(eng2));
        CHECK(eng2.run(RunOptions{}.input("j.tex").jobName("cmd").nonstop()).ok());
    }

    /* ===== H. Sequential re-runs on one engine (re-entry) =====
     * Each run ships a page so the onPage lambda fires; the job is rerunnable. */
    {
        int runs = 0;
        MemoryFiles files;
        files.input("j.tex", "\\shipout\\hbox{\\vrule width5pt height5pt}\\end\n");
        Engine eng = Engine::builder()
            .ownFiles(std::move(files))
            .onPage([&](const Page &) { ++runs; })
            .buildOrThrow();
        for (int i = 0; i < 3; ++i)
            CHECK(eng.run(RunOptions{}.input("j.tex").jobName("rerun").nonstop()).ok());
        CHECK(runs >= 3);
    }

    return TEST_REPORT("facade_fluent");
}
