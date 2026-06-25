// main.cpp - the TeXkit viewer entry point.
//
// A self-contained TeX document viewer that overrides the engine's rendering
// (draw seam -> QPainter), resolves inputs/packages on demand from a bundle
// (local dir OR http(s):// base url, cached like Tectonic), and resolves fonts
// through fontconfig. Typesetting runs off the UI thread; resource/diagnostic
// activity streams into a console.
//
// Usage:
//   example_qt_canvas [file.tex]
//        [--bundle <dir|http-url>] [--cache <dir>] [--format <name.fmt>]
//        [--render <out.png>] [--font <fontfile>] [--zoom N] [--no-fonts]
#include <QApplication>
#include <QFileInfo>
#include <QPixmap>
#include <QRawFont>
#include <QStandardPaths>
#include <QTimer>

#include "texkit/texkit.hpp"

#include "engine_run.h"
#include "font_resolver.h"
#include "texcanvas.h"
#include "viewer_window.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

namespace {
std::string slurp(const std::string &path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return std::string();
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);

    texqt::RunConfig cfg;
    cfg.bundle   = ".";   // default: resolve sibling files of the document
    cfg.cacheDir = (QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                    + "/texkit-bundle").toStdString();

    QString texPath, renderPath, fontPath, shotPath;
    double zoom = 1.4;
    bool   noFonts = false;
    bool   bundleSet = false;

    const QStringList args = QCoreApplication::arguments();
    for (int i = 1; i < args.size(); ++i) {
        const QString &a = args.at(i);
        if      (a == "--bundle" && i + 1 < args.size()) { cfg.bundle = args.at(++i).toStdString(); bundleSet = true; }
        else if (a == "--cache"  && i + 1 < args.size())   cfg.cacheDir = args.at(++i).toStdString();
        else if (a == "--format" && i + 1 < args.size())   cfg.format   = args.at(++i).toStdString();
        else if (a == "--render" && i + 1 < args.size())   renderPath   = args.at(++i);
        else if (a == "--screenshot" && i + 1 < args.size()) shotPath   = args.at(++i);
        else if (a == "--font"   && i + 1 < args.size())   fontPath     = args.at(++i);
        else if (a == "--zoom"   && i + 1 < args.size())   zoom         = args.at(++i).toDouble();
        else if (a == "--no-fonts")                        noFonts      = true;
        else if (!a.startsWith("--"))                      texPath      = a;
    }

    // A precompiled format is needed to typeset real documents; default to
    // xelatex (built on demand and cached). Pass --format none for a virgin
    // -ini run.
    if (cfg.format.empty())                          cfg.format = "xelatex";
    else if (cfg.format == "none" || cfg.format == "ini") cfg.format.clear();

    // Default the bundle to the document's own directory so its local \inputs
    // resolve, unless the user pointed at a real bundle.
    if (!texPath.isEmpty() && !bundleSet) {
        const QString dir = QFileInfo(texPath).absolutePath();
        if (!dir.isEmpty()) cfg.bundle = dir.toStdString();
    }

    std::string source = texPath.isEmpty() ? std::string() : slurp(texPath.toStdString());
    if (source.empty() && !texPath.isEmpty()) {
        std::fprintf(stderr, "cannot read %s\n", texPath.toStdString().c_str());
        return 1;
    }

    // ---- headless render mode ----
    if (!renderPath.isEmpty()) {
        if (source.empty()) source = "\\TeXkit headless render.\n\\bye\n";
        texqt::RunStats st;
        texhost::EventFn onRes = [](const texhost::ResourceEvent &e) {
            std::fprintf(stderr, "  [%-5s] %s (%zu B) %s\n", texhost::eventLabel(e.type),
                         e.name.c_str(), e.bytes, e.detail.c_str());
        };
        texqt::DiagSink onDiag = [](texkit::Severity, std::string_view, int) {};
        auto scene = texqt::runTypeset(source, "__main__.tex", cfg, onRes, onDiag, st);

        TeXCanvas canvas;
        canvas.setScene(scene.get());
        texhost::FontResolver fr;
        if (!noFonts) {
            if (!fontPath.isEmpty()) {
                QRawFont q(fontPath, 10.0);
                if (q.isValid())
                    for (const auto &kv : scene->fontNames) canvas.mapFont(kv.first, q);
            } else {
                for (const auto &kv : scene->fontNames) {
                    auto rf = fr.lookup(kv.second);
                    if (rf) {
                        QRawFont q(QString::fromStdString(rf->path), 10.0);
                        if (q.isValid()) canvas.mapFont(kv.first, q);
                    }
                }
            }
        }
        QImage img = canvas.renderPage(0, std::max(0.5, zoom));
        if (img.isNull() || !img.save(renderPath)) {
            std::fprintf(stderr, "render failed\n");
            return 1;
        }
        std::fprintf(stderr, "rendered -> %s (%dx%d);  %d download, %d cache, %d local, %d miss, %d font\n",
                     renderPath.toStdString().c_str(), img.width(), img.height(),
                     st.downloads, st.cacheHits, st.localHits, st.misses, st.fontResolved);
        return 0;
    }

    // ---- interactive viewer ----
    ViewerWindow win(cfg);
    win.resize(1040, 1180);
    win.show();
    if (!source.empty()) win.typeset(QString::fromStdString(source), QFileInfo(texPath).fileName());
    else                 win.reload();   // typesets the built-in sample

    // Offscreen full-window screenshot mode (for docs/CI): grab once the async
    // typeset actually finishes (it may include a one-time format build), then
    // quit. A long timeout is the fallback in case nothing typesets.
    if (!shotPath.isEmpty()) {
        QObject::connect(&win, &ViewerWindow::typesetFinished, &win, [&win, shotPath] {
            QTimer::singleShot(150, &win, [&win, shotPath] {   // let the paint flush
                win.grab().save(shotPath);
                QApplication::quit();
            });
        });
        QTimer::singleShot(60000, &win, [] { QApplication::quit(); });   // safety timeout
    }
    return app.exec();
}
