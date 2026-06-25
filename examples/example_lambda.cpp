/* example_lambda.cpp - the lambda-first C++ facade in one screen. No
 * subclassing, no texkit_config / TEXKIT_INIT_STRUCT, no texkit_bytes, no
 * reinterpret_cast: configure the engine by chaining lambdas on a Builder,
 * supply the document from memory, run with a fluent RunOptions, and read the
 * captured output back - all RAII, with typed value-view payloads (Node/Glyph/
 * Page/Sp) and Result<T> error handling.
 *
 * Compare examples/example_draw.cpp (the subclass-style adapter) and
 * examples/example_inmemory.c (the raw C ABI) to see what the sugar removes. */
#include "texkit/texkit.hpp"   // auto-pulls texkit_ext_std.hpp (MemoryFiles) when Layer-4 is present

#include <cstdio>

using namespace texkit;

int main() {
    // Everything from memory: register the source, capture outputs in RAM.
    MemoryFiles files;
    files.input("doc.tex", "Hello, \\TeXkit! This is the lambda-first facade.\n");

    int nodeCount = 0;

    // Build an engine by chaining callbacks - no subclassing, no C structs.
    Result<Engine> built = Engine::builder()
        .ownFiles(std::move(files))                         // engine OWNS the provider (lifetime-safe)
        .onPage([](const Page &p) {
            std::printf("[page %u] %.0f x %.0f pt\n",
                        p.index(), p.width().pt(), p.height().pt());
        })
        .onNode([&](const Node &n) {
            ++nodeCount;
            std::printf("  node kind=%d at (%.0f,%.0f)pt",
                        static_cast<int>(n.kind()), n.x().pt(), n.y().pt());
            if (n.isText()) {
                std::printf("  glyphs:");
                for (Glyph g : n.glyphs())
                    std::printf(" #%u(+%.1fpt)", g.id(), g.advance().pt());
            }
            std::printf("\n");
        })
        .onFont([](const FontRef &f, std::string_view ps) {
            std::printf("  font #%d @ %.0fpt = %.*s\n",
                        f.id(), f.atSize().pt(), static_cast<int>(ps.size()), ps.data());
        })
        .onLog([](const Diag &d) {
            if (d.severity() >= Severity::Warning)
                std::fprintf(stderr, "  [warn] %.*s\n",
                             static_cast<int>(d.message().size()), d.message().data());
        })
        .jobName("demo")
        .build();

    if (!built) {
        std::fprintf(stderr, "create failed [%s]: %s\n",
                     name(built.error().status()), built.error().message().c_str());
        return 1;
    }
    Engine engine = std::move(built).value();

    // Fluent run: no texkit_run_options / texkit_bytes bookkeeping.
    Result<void> ran = engine.run(RunOptions{}.input("doc.tex").jobName("demo").nonstop());
    if (!ran) {
        std::fprintf(stderr, "run failed [%s]: %s\n",
                     name(ran.error().status()), ran.error().message().c_str());
        return 1;
    }

    // The primary output was captured in memory with zero filesystem access.
    std::string_view xdv = engine.memory()->output("demo.xdv");
    std::printf("rendered %d node(s); captured demo.xdv = %zu bytes\n",
                nodeCount, xdv.size());
    return 0;
}
