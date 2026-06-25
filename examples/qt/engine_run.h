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

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <unistd.h>

namespace texqt {

// Resolve a TeX resource name to a path via `kpsewhich` (empty if not found).
inline std::string kpsewhich(const std::string &name) {
    std::FILE *p = popen(("kpsewhich " + name + " 2>/dev/null").c_str(), "r");
    if (!p) return {};
    std::string out;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, p)) > 0) out.append(buf, n);
    pclose(p);
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r')) out.pop_back();
    return out;
}

// Ensure a TeXkit-built <fmt>.fmt exists in cacheDir, building it from <fmt>.ini
// if absent. A .fmt must be built by the SAME engine that loads it, so a system
// .fmt cannot be reused; we build one once and cache it. Points TEXFORMATS at
// cacheDir so the subsequent typeset run finds it. Returns false if it could not
// be made available (the caller then surfaces a clear error instead of an empty
// page). format-time inputs (latex.ltx, hyphenation) resolve via kpathsea.
inline bool ensureFormat(const std::string &fmt, const std::string &cacheDir,
                         const DiagSink &onDiag) {
    namespace fs = std::filesystem;
    if (fmt.empty()) return true;
    std::error_code ec;
    fs::create_directories(cacheDir, ec);
    const fs::path fmtPath = fs::path(cacheDir) / (fmt + ".fmt");

    std::string tf = cacheDir;                       // search cacheDir for the .fmt first
    if (const char *cur = std::getenv("TEXFORMATS")) { tf += ":"; tf += cur; }
    setenv("TEXFORMATS", tf.c_str(), 1);

    if (fs::exists(fmtPath)) return true;

    const std::string ini = kpsewhich(fmt + ".ini");
    if (ini.empty()) {
        if (onDiag) { std::string m = fmt + ".ini not found - cannot build the format";
                      onDiag(texkit::Severity::Error, m, -1); }
        return false;
    }
    if (onDiag) { std::string m = "building " + fmt + ".fmt (one time)...";
                  onDiag(texkit::Severity::Info, m, -1); }

    // The dump lands in the cwd, so build from cacheDir. A bare engine (no seams)
    // does all I/O through kpathsea, exactly like the standalone format build.
    char prev[4096] = {0};
    bool built = false;
    if (getcwd(prev, sizeof prev) && chdir(cacheDir.c_str()) == 0) {
        try {
            texkit::Engine engine = texkit::Engine::builder().buildOrThrow();
            texkit::RunOptions ro;
            ro.input(ini).jobName(fmt).nonstop();    // no format() => -ini build
            engine.run(ro);
        } catch (const texkit::Error &) { /* fall through to the existence check */ }
        built = fs::exists(fmtPath);
        (void)chdir(prev);
    }
    if (!built && onDiag) { std::string m = "failed to build " + fmt + ".fmt";
                            onDiag(texkit::Severity::Error, m, -1); }
    return built;
}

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

    // A precompiled format is required to typeset a LaTeX/plain document; without
    // one the engine runs in -ini mode and ships an empty page. Build/cache it.
    if (!cfg.format.empty() && !ensureFormat(cfg.format, cfg.cacheDir, onDiag)) {
        stats.ok = false;
        stats.error = "format '" + cfg.format + "' unavailable (could not build it)";
        return scene;
    }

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
