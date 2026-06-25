/* render_real.cpp -- typeset a REAL document with the hooked XeTeX engine and
 * PAINT the draw-seam glyph nodes to a PNG with Qt. Per-font aware:
 *   - NATIVE (OpenType) fonts -> glyph ids are real font glyph indices, drawn
 *     directly with QGlyphRun (the engine's shaping: ligatures, kerning, math);
 *   - TFM fonts (cmr10) -> glyph ids are CHAR CODES, mapped through the chosen
 *     face's cmap.
 * The host resolves each declared font by name via fontconfig, so a doc using
 * installed faces (DejaVu Serif / DejaVu Math) renders with the SAME face the
 * engine shaped -> the glyph indices line up exactly.
 *
 * QtGui only. Run offscreen:  QT_QPA_PLATFORM=offscreen ./render_real out.png
 */
#include <QGuiApplication>
#include <QFileInfo>
#include <QGlyphRun>
#include <QImage>
#include <QPainter>
#include <QRawFont>

#include "texkit/texkit_engine.h"
#include "texkit/texkit_abi.h"
#include "font_resolver.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

namespace {

// Node tag sentinels set by the engine shim (texkit_rec_shim.c): native glyph
// runs carry real font glyph indices, TFM runs carry char codes.
const quint32 TAG_NATIVE = 0x4f544631u;   // 'OTF1'

struct Glyph { quint32 id; double x, y, adv; };
struct Node  { int kind; double x, y, w, h, d; int fontId; double atSize; quint32 tag; std::vector<Glyph> glyphs; };
struct Page  { double w, h; int count0; std::vector<Node> nodes; };

std::vector<Page>          g_pages;
std::map<int, std::string> g_fontNames;

// Fidelity dump (env TKDUMP=<path>): emit the draw-seam event stream in raw sp,
// in exact emission (= shipout traversal) order, so it can be diffed against the
// engine's OWN .xdv parsed by the same convention. One line per event:
//   P <page_index> <tex_count0> <w_sp> <h_sp>
//   F <font_id> <at_size_sp> <name>
//   G <font_id> <glyph_id> <abs_x_sp> <abs_y_sp> <N|C>     (N=native index, C=char code)
//   R <x_sp> <y_sp_topleft> <w_sp> <h_sp>
//   E <page_index>                                          (end page)
// These come from the SAME ship_out as the .xdv, so glyph ids + absolute
// positions must match the parsed XDV exactly (modulo a constant page frame
// offset, which the comparator detects).
FILE *g_dump = nullptr;

double sp2pt(int sp) { return static_cast<double>(sp) / 65536.0; }

texkit_draw_flow TEXKIT_CALL on_begin(void *, const texkit_page_info *p) {
    Page pg; pg.w = sp2pt(p->page_width); pg.h = sp2pt(p->page_height); pg.count0 = p->tex_count0;
    g_pages.push_back(std::move(pg));
    if (g_dump) fprintf(g_dump, "P %u %d %d %d\n", p->page_index, p->tex_count0,
                        (int)p->page_width, (int)p->page_height);
    return TEXKIT_DRAW_CONTINUE;
}
texkit_draw_flow TEXKIT_CALL on_end(void *, const texkit_page_info *p) {
    if (g_dump) fprintf(g_dump, "E %u\n", p->page_index);
    return TEXKIT_DRAW_CONTINUE;
}
texkit_draw_flow TEXKIT_CALL on_node(void *, const texkit_draw_node *n) {
    if (g_pages.empty()) return TEXKIT_DRAW_CONTINUE;
    Node nd;
    nd.kind = static_cast<int>(n->kind);
    nd.x = sp2pt(n->x); nd.y = sp2pt(n->y); nd.w = sp2pt(n->w); nd.h = sp2pt(n->h); nd.d = sp2pt(n->d);
    nd.fontId = n->font.font_id; nd.atSize = sp2pt(n->font.at_size); nd.tag = n->tag;
    for (uint32_t i = 0; i < n->glyph_count; ++i)
        nd.glyphs.push_back({ n->glyphs[i].glyph_id, sp2pt(n->glyphs[i].x_offset),
                              sp2pt(n->glyphs[i].y_offset), sp2pt(n->glyphs[i].advance) });
    if (g_dump) {
        if (nd.kind == 3) {                              // RULE
            fprintf(g_dump, "R %d %d %d %d\n", (int)n->x, (int)n->y, (int)n->w, (int)n->h);
        } else {
            const char tg = (n->tag == TAG_NATIVE) ? 'N' : 'C';
            for (uint32_t i = 0; i < n->glyph_count; ++i)
                fprintf(g_dump, "G %d %u %d %d %c\n", n->font.font_id, n->glyphs[i].glyph_id,
                        (int)(n->x + n->glyphs[i].x_offset), (int)(n->y + n->glyphs[i].y_offset), tg);
        }
    }
    g_pages.back().nodes.push_back(std::move(nd));
    return TEXKIT_DRAW_CONTINUE;
}
void TEXKIT_CALL on_declfont(void *, const texkit_font_ref *f, const char *ps, size_t n) {
    if (!g_fontNames.count(f->font_id)) g_fontNames[f->font_id] = std::string(ps, n);
    if (g_dump) fprintf(g_dump, "F %d %d %.*s\n", f->font_id, (int)f->at_size, (int)n, ps);
}

texkit_bytes B(const char *s) { texkit_bytes b; b.data = (const unsigned char *)s; b.len = strlen(s); return b; }

int run(const char *fmt, const char *input, const char *job, int draw) {
    texkit_draw_hooks dh; memset(&dh, 0, sizeof dh);
    dh.struct_size = sizeof dh; dh.struct_version = TEXKIT_VERSION;
    dh.begin_page = on_begin; dh.emit_node = on_node; dh.end_page = on_end; dh.declare_font = on_declfont;
    texkit_config cfg; memset(&cfg, 0, sizeof cfg);
    cfg.struct_size = sizeof cfg; cfg.struct_version = TEXKIT_VERSION;
    if (draw) cfg.draw = &dh;
    texkit_engine *e = texkit_create(&cfg, NULL);
    if (!e) { fprintf(stderr, "create failed\n"); return -1; }
    texkit_run_options o; memset(&o, 0, sizeof o);
    o.struct_size = sizeof o; o.struct_version = TEXKIT_VERSION;
    if (fmt) o.format_name = B(fmt);
    o.input_name = B(input); o.job_name = B(job); o.interaction = TEXKIT_INTERACTION_NONSTOP;
    texkit_status st = texkit_run(e, &o);
    texkit_destroy(e);
    return (int)st;
}

QImage renderPage(const Page &pg, const std::map<int, QRawFont> &faces, double s) {
    const double margin = 28.0;
    QImage img(int(pg.w * s + 2 * margin), int(pg.h * s + 2 * margin), QImage::Format_ARGB32_Premultiplied);
    img.fill(QColor(70, 72, 78));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::TextAntialiasing);
    p.translate(margin, margin);
    p.fillRect(QRectF(5, 5, pg.w * s, pg.h * s), QColor(0, 0, 0, 70));
    p.fillRect(QRectF(0, 0, pg.w * s, pg.h * s), Qt::white);
    p.scale(s, s);
    for (const Node &nd : pg.nodes) {
        if (nd.kind == 3) {                            // TEXKIT_NODE_RULE: fraction bar, radical, hrule
            p.fillRect(QRectF(nd.x, nd.y, nd.w, nd.h), Qt::black);
            continue;
        }
        if (nd.glyphs.empty()) continue;
        auto it = faces.find(nd.fontId);
        if (it == faces.end()) continue;
        QRawFont rf = it->second;
        rf.setPixelSize(nd.atSize > 0 ? nd.atSize : 10.0);
        const bool cc = (nd.tag != TAG_NATIVE);   // native runs carry real glyph indices
        QList<quint32> idx; QList<QPointF> pos;
        for (const Glyph &g : nd.glyphs) {
            quint32 gi = g.id;
            if (cc) {
                const QList<quint32> m = rf.glyphIndexesForString(QString(QChar(static_cast<char16_t>(g.id))));
                gi = m.isEmpty() ? 0u : m.first();
            }
            idx.append(gi);
            pos.append(QPointF(nd.x + g.x, nd.y + g.y));
        }
        QGlyphRun run; run.setRawFont(rf); run.setGlyphIndexes(idx); run.setPositions(pos);
        p.setPen(Qt::black);
        p.drawGlyphRun(QPointF(0, 0), run);
    }
    return img;
}

} // namespace

int main(int argc, char **argv) {
    QGuiApplication app(argc, argv);
    const QString out = argc > 1 ? QString::fromUtf8(argv[1]) : QStringLiteral("/tmp/texkit_real_page.png");

    // Usage: render_real out.png [doc.tex [fmtName fmtSrc]]
    //   no doc  -> built-in native+TFM plain demo (builds mini.fmt)
    //   doc.tex -> render it; build format <fmtName> from <fmtSrc> first
    const char *docPath = argc > 2 ? argv[2] : nullptr;
    const char *fmtName = argc > 3 ? argv[3] : "mini";
    const char *fmtSrc  = argc > 4 ? argv[4] : "/tmp/realtest/mini.tex";
    if (!docPath) {
        FILE *f = fopen("/tmp/realtest/mini.tex", "w");
        fputs("\\input plain \\dump\n", f); fclose(f);
        f = fopen("/tmp/realtest/rdoc.tex", "w");
        fputs("\\nopagenumbers\n"
              "\\font\\dvs=\"DejaVu Serif\" at 13pt \\dvs\n"
              "Native OpenType rendering through XeTeX, drawn via the TeXkit draw seam.\\par\n"
              "The quick brown fox jumps over the lazy dog -- 0123456789.\\par\n"
              "\\rm The default Computer Modern (TFM, char-coded) path still renders too.\\par\n"
              "\\bye\n", f); fclose(f);
        docPath = "/tmp/realtest/rdoc.tex"; fmtName = "mini"; fmtSrc = "/tmp/realtest/mini.tex";
    }

    int a = run(NULL,   fmtSrc,  fmtName, 0);   // build the format (TeXkit-compatible)
    if (const char *dp = getenv("TKDUMP")) {    // fidelity: dump draw seam for the doc run
        g_dump = fopen(dp, "w");
        if (!g_dump) fprintf(stderr, "TKDUMP open failed: %s\n", dp);
    }
    int b = run(fmtName, docPath, "doc",  1);   // typeset + capture the draw seam
    if (g_dump) { fclose(g_dump); g_dump = nullptr; }
    fprintf(stderr, "run1=%d run2=%d pages=%zu fonts=%zu\n", a, b, g_pages.size(), g_fontNames.size());
    if (g_pages.empty()) return 1;

    // Resolve each declared font: a name that resolves to a matching family is a
    // real (native) face -> render glyph indices directly; otherwise it is a TFM
    // font -> substitute a serif and char-code-map.
    // XeTeX declares native fonts with a fontspec suffix ("Name/OT:script=...;").
    // Strip it, resolve via fontconfig, and fall back to the known sample faces
    // by substring so the host loads the SAME file the engine shaped with (so the
    // glyph indices line up exactly).
    texhost::FontResolver fr;
    std::map<int, QRawFont> faces;
    auto facePath = [&fr](const std::string &decl) -> std::string {
        // Native fonts now arrive as the engine's EXACT file path -> use it
        // directly so the glyph indices match (the font-resolution gap, closed).
        if (!decl.empty() && decl.front() == '/' &&
            QFileInfo::exists(QString::fromStdString(decl)))
            return decl;
        // TFM fonts arrive as a name (cmr10): substitute a serif (char-coded).
        auto has = [&decl](const char *s) { return decl.find(s) != std::string::npos; };
        auto rf = fr.lookup(decl, "", /*strict=*/false);
        if (rf && rf->path.find("Noto") == std::string::npos) return rf->path;
        if (has("Serif") || has("cm") || has("lm")) return "/usr/share/fonts/TTF/DejaVuSerif.ttf";
        return rf ? rf->path : std::string("/usr/share/fonts/TTF/DejaVuSerif.ttf");
    };
    for (const auto &kv : g_fontNames) {
        std::string path = facePath(kv.second);
        QRawFont q(QString::fromStdString(path), 10.0);
        if (q.isValid()) faces[kv.first] = q;
        fprintf(stderr, "  font #%d '%s' -> %s\n", kv.first, kv.second.c_str(), path.c_str());
    }

    QImage img = renderPage(g_pages.front(), faces, 2.0);
    if (!img.save(out)) { fprintf(stderr, "save failed\n"); return 1; }
    fprintf(stderr, "rendered -> %s (%dx%d)\n", out.toUtf8().constData(), img.width(), img.height());
    return 0;
}
