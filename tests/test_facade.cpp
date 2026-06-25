/* test_facade.cpp - the idiomatic C++17 facade: RAII Engine (move-only),
 * DrawBackend + LogSink adapters, createOrThrow error path. */
#include "texkit/texkit.hpp"
#include "test_util.h"
#include <cstring>
#include <utility>

struct CountingDraw : texkit::DrawBackend {
    int pages = 0, nodes = 0;
    texkit_draw_flow beginPage(const texkit_page_info &) override { ++pages; return TEXKIT_DRAW_CONTINUE; }
    texkit_draw_flow emitNode(const texkit_draw_node &n) override {
        if (n.kind == TEXKIT_NODE_TEXT) lastTag = n.tag;
        ++nodes; return TEXKIT_DRAW_CONTINUE;
    }
    texkit_tag lastTag = TEXKIT_TAG_NONE;
};

struct CountingLog : texkit::LogSink {
    int events = 0;
    void emit(const texkit_diag &) override { ++events; }
};

int main() {
    CountingDraw draw;
    CountingLog  log;

    /* Serve a real shipout job (a rule node => at least one page + node) from
     * memory via the C std mem provider; the facade just borrows the raw table. */
    texkit_std_mem *mem;
    texkit_io_provider io = texkit_test_io(&mem, TEXKIT_TEST_JOB_PAGE);

    texkit_config cfg;
    TEXKIT_INIT_STRUCT(cfg);
    auto dh = draw.hooks();
    auto lh = log.sink();
    cfg.draw = &dh;
    cfg.log  = &lh;
    cfg.io   = &io;

    texkit::Engine eng = texkit::Engine::createOrThrow(cfg);
    CHECK(static_cast<bool>(eng));

    texkit_run_options opt;
    texkit_test_opts(&opt);
    eng.runOrThrow(opt);

    CHECK(draw.pages >= 1);
    CHECK(draw.nodes >= 1);

    /* move semantics: moved-from engine is empty, target owns the instance */
    texkit::Engine moved = std::move(eng);
    CHECK(static_cast<bool>(moved));
    CHECK(!static_cast<bool>(eng));            // NOLINT(bugprone-use-after-move)
    CHECK(texkit::ok(moved.run(opt)));

    /* explicit reset tears down cleanly; double reset is a no-op */
    moved.reset();
    CHECK(!static_cast<bool>(moved));
    moved.reset();

    texkit_std_mem_free(mem);
    return TEST_REPORT("facade");
}
