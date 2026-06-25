// engine_run.h - the Qt-free heart of the viewer: wire the bundle (input seam),
// the font resolver (font seam), and the draw seam (Scene capture) onto a
// texkit engine, inject the primary document, run it, and return the captured
// Scene plus resource/diagnostic statistics. Shared by the GUI (run on a worker
// thread) and the headless --render path.
#pragma once
#include "texkit/texkit.hpp"

#include "bundle_provider.h"
#include "font_resolver.h"
#include "texscene.hpp"

#include <memory>
#include <string>

namespace texqt {

struct RunConfig {
    std::string bundle;     // local dir OR http(s):// base url
    std::string cacheDir;   // where network downloads are cached
    std::string format;     // optional .fmt name ("" => virgin run)
    std::string jobName = "viewer";
};

struct RunStats {
    bool        ok = false;
    std::string error;
    int downloads = 0, cacheHits = 0, localHits = 0, misses = 0;
    int fontResolved = 0, fontMissed = 0;
};

// onResource / onDiag are invoked on the CALLING thread during the run (live
// telemetry). Returns the captured Scene (always non-null; check stats.ok).
inline std::shared_ptr<Scene>
runTypeset(const std::string &source, const std::string &mainName,
           const RunConfig &cfg, const texhost::EventFn &onResource,
           const DiagSink &onDiag, RunStats &stats) {
    auto scene = std::make_shared<Scene>();

    texhost::BundleProvider bundle(cfg.bundle, cfg.cacheDir, onResource);
    bundle.addInput(mainName, source);                  // primary doc, served first
    texhost::FontResolver fonts(onResource);

    try {
        texkit::Builder b = texkit::Engine::builder();
        b.io(bundle.provider())                         // seam #1/#2: bundle (auto-download + cache)
         .font(fonts.hooks());                          // seam #5: fontconfig/FreeType
        collectInto(b, *scene, onDiag);                 // seam #6 (+#3): draw capture + diagnostics

        texkit::Engine engine = b.buildOrThrow();

        texkit::RunOptions ro;
        ro.input(mainName).jobName(cfg.jobName).nonstop();
        if (!cfg.format.empty()) ro.format(cfg.format);

        texkit::Result<void> r = engine.run(ro);
        stats.ok = r.ok();
        if (!r)
            stats.error = std::string(texkit::name(r.error().status())) + ": " + r.error().message();
    } catch (const texkit::Error &e) {
        stats.ok = false;
        stats.error = e.what();
    }

    stats.downloads    = bundle.downloads();
    stats.cacheHits    = bundle.cacheHits();
    stats.localHits    = bundle.localHits();
    stats.misses       = bundle.misses();
    stats.fontResolved = fonts.resolved();
    stats.fontMissed   = fonts.missed();
    return scene;
}

} // namespace texqt
