// texscene.hpp - a Qt-free retained scene captured from the TeXkit draw seam.
//
// The engine's draw callbacks are call-lifetime (pointers valid only during the
// callback), and Qt painting must happen later in paintEvent - so we COPY every
// shipout event into this plain model during the run, then hand it to the
// canvas to paint. Coordinates are normalized to POINTS here (the seam speaks
// scaled points); the model has no Qt dependency so it stays reusable/testable.
#pragma once
#include "texkit/texkit.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace texqt {

struct SceneGlyph {
    std::uint32_t id;          // font-internal glyph index (NOT a codepoint)
    double xOffPt, yOffPt;     // offset from the run origin, points (y down)
    double advancePt;          // horizontal advance, points
};

struct SceneNode {
    texkit::NodeKind kind = texkit::NodeKind::Other;
    double xPt = 0, yPt = 0;   // absolute device position of the run origin/baseline
    double wPt = 0, hPt = 0, dPt = 0; // width / height-above-baseline / depth-below
    std::uint32_t tag = 0, tagId = 0; // semantic provenance (region -> source command)
    std::int32_t  fontId = -1;
    double        fontSizePt = 0;
    std::vector<SceneGlyph> glyphs;   // GLYPH/TEXT runs
    std::string   special;            // SPECIAL/IMAGE payload text
};

struct ScenePage {
    double widthPt = 0, heightPt = 0;
    std::int32_t count0 = 0;          // TeX \count0 (conventional page number)
    std::vector<SceneNode> nodes;
};

struct Scene {
    std::vector<ScenePage> pages;
    std::map<std::int32_t, std::string> fontNames;  // fontId -> PostScript name
    int diagCount = 0, warningCount = 0;
};

// Optional per-diagnostic sink (severity, message, source line). Called on the
// engine's thread for every log event in addition to the Scene's counters.
using DiagSink = std::function<void(texkit::Severity, std::string_view, int)>;

// Wire a Scene's population onto a texkit::Builder via the draw/log lambdas.
// Call BEFORE build(); the Scene reference must outlive the engine run.
inline void collectInto(texkit::Builder &b, Scene &scene, DiagSink onDiag = {}) {
    b.onPage([&scene](const texkit::Page &p) {
         ScenePage pg;
         pg.widthPt  = p.width().pt();
         pg.heightPt = p.height().pt();
         pg.count0   = p.count0();
         scene.pages.push_back(std::move(pg));
     })
     .onFont([&scene](const texkit::FontRef &f, std::string_view ps) {
         scene.fontNames[f.id()] = std::string(ps);
     })
     .onNode([&scene](const texkit::Node &n) {
         if (scene.pages.empty()) return;            // defensive: nodes belong to a page
         SceneNode sn;
         sn.kind       = n.kind();
         sn.xPt        = n.x().pt();  sn.yPt = n.y().pt();
         sn.wPt        = n.w().pt();  sn.hPt = n.h().pt();  sn.dPt = n.d().pt();
         sn.tag        = n.tag();     sn.tagId = n.tagId();
         sn.fontId     = n.font().id();
         sn.fontSizePt = n.font().atSize().pt();
         for (texkit::Glyph g : n.glyphs())
             sn.glyphs.push_back({ g.id(), g.xOffset().pt(), g.yOffset().pt(), g.advance().pt() });
         if (n.kind() == texkit::NodeKind::Special || n.kind() == texkit::NodeKind::Image)
             sn.special = std::string(n.text());
         scene.pages.back().nodes.push_back(std::move(sn));
     })
     .onLog([&scene, onDiag](const texkit::Diag &d) {
         ++scene.diagCount;
         if (d.severity() >= texkit::Severity::Warning) ++scene.warningCount;
         if (onDiag) {
             const auto loc = d.locus();
             onDiag(d.severity(), d.message(), loc ? loc->line() : 0);
         }
     });
}

} // namespace texqt
