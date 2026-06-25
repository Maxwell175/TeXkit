/* example_draw.cpp - a C++ embedding host using the facade: subclass
 * texkit::DrawBackend to receive shipout nodes (with their source-command
 * tags) and "render" them. Demonstrates the headline use case - a custom draw
 * backend with in-engine font/glyph richness and output-region -> source
 * mapping - in idiomatic C++. */
#include "texkit/texkit.hpp"
#include <cstdio>
#include <cstring>

namespace {
double pt(texkit_sp v) { return static_cast<double>(v) / TEXKIT_SP_PER_PT; }
}

class ConsoleRenderer : public texkit::DrawBackend {
public:
    texkit_draw_flow beginPage(const texkit_page_info &p) override {
        std::printf("[page %u]\n", p.page_index);
        return TEXKIT_DRAW_CONTINUE;
    }
    texkit_draw_flow emitNode(const texkit_draw_node &n) override {
        std::printf("  draw kind=%d (%.1f,%.1f)pt tag=%u:%u glyphs=%u\n",
                    static_cast<int>(n.kind), pt(n.x), pt(n.y),
                    n.tag, n.tag_id, n.glyph_count);
        ++nodes_;
        return TEXKIT_DRAW_CONTINUE;
    }
    void declareFont(const texkit_font_ref &f, const char *ps, std::size_t n) override {
        std::printf("  use font #%d @ %.1fpt = %.*s\n",
                    f.font_id, pt(f.at_size), static_cast<int>(n), ps);
    }
    int nodes() const { return nodes_; }
private:
    int nodes_ = 0;
};

int main() {
    ConsoleRenderer renderer;

    texkit_config cfg;
    TEXKIT_INIT_STRUCT(cfg);
    auto hooks = renderer.hooks();
    cfg.draw = &hooks;

    try {
        texkit::Engine engine = texkit::Engine::createOrThrow(cfg);
        texkit_run_options opt;
        TEXKIT_INIT_STRUCT(opt);
        opt.job_name.data = reinterpret_cast<const unsigned char *>("demo");
        opt.job_name.len  = 4;
        engine.runOrThrow(opt);
        std::printf("rendered %d node(s)\n", renderer.nodes());
    } catch (const texkit::Error &e) {
        std::fprintf(stderr, "TeXkit error [%s]: %s\n",
                     texkit::name(e.status()), e.what());
        return 1;
    }
    return 0;
}
