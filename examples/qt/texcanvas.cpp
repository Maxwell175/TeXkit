// texcanvas.cpp - see texcanvas.h.
#include "texcanvas.h"

#include <QGlyphRun>
#include <QKeyEvent>
#include <QList>
#include <QPainter>
#include <QPaintEvent>
#include <QWheelEvent>

#include <cmath>

namespace {
constexpr double kMargin = 26.0;   // device-px gap around the page sheet

// Map a texkit node kind to a short label for the box-model view.
const char *kindLabel(texkit::NodeKind k) {
    switch (k) {
        case texkit::NodeKind::HList:   return "hbox";
        case texkit::NodeKind::VList:   return "vbox";
        case texkit::NodeKind::Rule:    return "rule";
        case texkit::NodeKind::Glyph:   return "glyph";
        case texkit::NodeKind::Text:    return "text";
        case texkit::NodeKind::Glue:    return "glue";
        case texkit::NodeKind::Kern:    return "kern";
        case texkit::NodeKind::Leaders: return "leaders";
        case texkit::NodeKind::Special: return "special";
        case texkit::NodeKind::Image:   return "image";
        default:                        return "node";
    }
}
} // namespace

TeXCanvas::TeXCanvas(QWidget *parent) : QWidget(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setMinimumSize(320, 240);
    QPalette pal = palette();
    pal.setColor(QPalette::Window, QColor(54, 56, 60));
    setAutoFillBackground(true);
    setPalette(pal);
}

void TeXCanvas::setScene(const texqt::Scene *s) {
    scene_ = s;
    page_  = 0;
    applySize();
    update();
}

void TeXCanvas::mapFont(std::int32_t fontId, const QRawFont &font, bool charCoded) {
    fonts_.insert(fontId, font);
    charCoded_.insert(fontId, charCoded);
    update();
}

void TeXCanvas::clearFonts() {
    fonts_.clear();
    charCoded_.clear();
    update();
}

void TeXCanvas::setPage(int i) {
    if (!scene_ || scene_->pages.empty()) return;
    const int n = static_cast<int>(scene_->pages.size());
    const int clamped = std::max(0, std::min(i, n - 1));
    if (clamped == page_) return;
    page_ = clamped;
    applySize();
    update();
    Q_EMIT viewChanged();
}

void TeXCanvas::setZoom(double pxPerPt) {
    zoom_ = std::max(0.2, std::min(pxPerPt, 8.0));
    applySize();
    update();
    Q_EMIT viewChanged();
}

void TeXCanvas::setShowBoxes(bool on) {
    if (showBoxes_ == on) return;
    showBoxes_ = on;
    update();
    Q_EMIT viewChanged();
}

void TeXCanvas::fitToWidth(int viewportPx) {
    if (!scene_ || page_ >= static_cast<int>(scene_->pages.size())) return;
    const texqt::ScenePage &pg = scene_->pages[static_cast<std::size_t>(page_)];
    if (pg.widthPt <= 0) return;
    const double avail = std::max(80.0, static_cast<double>(viewportPx) - 2 * 26.0 - 4);
    setZoom(avail / pg.widthPt);
}

void TeXCanvas::applySize() {
    if (!scene_ || page_ >= static_cast<int>(scene_->pages.size())) return;
    const texqt::ScenePage &pg = scene_->pages[static_cast<std::size_t>(page_)];
    const int w = static_cast<int>(std::ceil(pg.widthPt  * zoom_ + 2 * kMargin));
    const int h = static_cast<int>(std::ceil(pg.heightPt * zoom_ + 2 * kMargin));
    setMinimumSize(w, h);   // lets a wrapping QScrollArea show scrollbars
    resize(w, h);
    updateGeometry();
}

QSize TeXCanvas::sizeHint() const {
    if (scene_ && page_ < static_cast<int>(scene_->pages.size())) {
        const texqt::ScenePage &pg = scene_->pages[static_cast<std::size_t>(page_)];
        return QSize(static_cast<int>(pg.widthPt  * zoom_ + 2 * kMargin),
                     static_cast<int>(pg.heightPt * zoom_ + 2 * kMargin));
    }
    return QSize(800, 1000);
}

QColor TeXCanvas::tagColor(std::uint32_t tag) {
    // Stable hue from the tag value; a translucent wash behind tagged regions.
    const int hue = static_cast<int>((tag * 2654435761u) % 360u);
    return QColor::fromHsv(hue, 160, 230, 70);
}

QImage TeXCanvas::renderPage(int pageIndex, double pxPerPt) const {
    if (!scene_ || pageIndex < 0 || pageIndex >= static_cast<int>(scene_->pages.size()))
        return QImage();
    const texqt::ScenePage &pg = scene_->pages[static_cast<std::size_t>(pageIndex)];
    const int w = static_cast<int>(std::ceil(pg.widthPt  * pxPerPt + 2 * kMargin));
    const int h = static_cast<int>(std::ceil(pg.heightPt * pxPerPt + 2 * kMargin));
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(QColor(54, 56, 60));
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    paintPage(p, pageIndex, pxPerPt, /*hud=*/true);
    return img;
}

void TeXCanvas::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    if (!scene_ || scene_->pages.empty()) {
        p.setPen(Qt::white);
        p.drawText(rect(), Qt::AlignCenter, "no pages captured from the engine");
        return;
    }
    paintPage(p, page_, zoom_, /*hud=*/true);
}

void TeXCanvas::paintPage(QPainter &p, int pageIndex, double s, bool hud) const {
    const texqt::ScenePage &pg = scene_->pages[static_cast<std::size_t>(pageIndex)];
    const QPointF origin(kMargin, kMargin);
    const double wpx = pg.widthPt * s, hpx = pg.heightPt * s;

    // ---- page sheet (device px): drop shadow + white paper ----
    p.save();
    p.translate(origin);
    p.fillRect(QRectF(5, 5, wpx, hpx), QColor(0, 0, 0, 60));
    p.fillRect(QRectF(0, 0, wpx, hpx), Qt::white);

    // ---- node geometry (points): scale so we can draw in the engine's units ----
    p.scale(s, s);
    for (const texqt::SceneNode &n : pg.nodes)
        paintNodeGeometry(p, n);

    QPen border(QColor(120, 122, 128));
    border.setCosmetic(true);
    p.setPen(border);
    p.setBrush(Qt::NoBrush);
    p.drawRect(QRectF(0, 0, pg.widthPt, pg.heightPt));
    p.restore();

    // ---- labels (device px): glyph ids, tags, font legend ----
    for (const texqt::SceneNode &n : pg.nodes)
        paintNodeLabels(p, n, origin, s);

    // font legend along the bottom margin
    {
        QFont lf("monospace");
        lf.setPixelSize(11);
        p.setFont(lf);
        p.setPen(QColor(210, 212, 216));
        double ly = origin.y() + hpx + 16;
        for (const auto &kv : scene_->fontNames) {
            const bool real = fonts_.contains(kv.first);
            p.setPen(real ? QColor(150, 220, 150) : QColor(200, 200, 205));
            p.drawText(QPointF(origin.x(), ly),
                       QString("font #%1 = %2%3")
                           .arg(kv.first)
                           .arg(QString::fromStdString(kv.second))
                           .arg(real ? "  [QGlyphRun]" : "  [box model]"));
            ly += 15;
        }
    }

    // ---- HUD ----
    if (hud) {
        const QString line1 = QString("page %1 / %2   (\\count0 = %3)")
                                  .arg(pageIndex + 1).arg(scene_->pages.size()).arg(pg.count0);
        const QString line2 = QString("%1 x %2 pt    %3 node(s)    zoom %4x")
                                  .arg(pg.widthPt, 0, 'f', 1).arg(pg.heightPt, 0, 'f', 1)
                                  .arg(pg.nodes.size()).arg(s, 0, 'f', 2);
        const QString line3 = QString("%1 diag, %2 warning(s)   -  keys: PgUp/PgDn  +/-  b=boxes")
                                  .arg(scene_->diagCount).arg(scene_->warningCount);
        QFont hf("sans-serif");
        hf.setPixelSize(12);
        p.setFont(hf);
        QRectF panel(8, 8, 360, 58);
        p.fillRect(panel, QColor(0, 0, 0, 120));
        p.setPen(QColor(240, 240, 245));
        p.drawText(panel.adjusted(8, 4, -8, -4), Qt::AlignLeft | Qt::AlignTop,
                   line1 + "\n" + line2 + "\n" + line3);
    }
}

void TeXCanvas::paintNodeGeometry(QPainter &p, const texqt::SceneNode &n) const {
    const QRectF box(n.xPt, n.yPt - n.hPt, n.wPt, n.hPt + n.dPt);

    // Provenance wash behind tagged regions -- an inspection overlay, shown with
    // the box model (press 'b'). (With the real engine the node tag also carries
    // the native/char-coding sentinel, so washing it unconditionally would tint
    // every glyph; keep the default view clean.)
    if (showBoxes_ && n.tag != 0)
        p.fillRect(box, tagColor(n.tag));

    auto cosmetic = [](QColor c, double w = 1.0) {
        QPen pen(c);
        pen.setCosmetic(true);
        pen.setWidthF(w);
        return pen;
    };

    switch (n.kind) {
        case texkit::NodeKind::Rule:
            p.fillRect(box, QColor(20, 20, 24));
            return;

        case texkit::NodeKind::Glyph:
        case texkit::NodeKind::Text: {
            const auto it = fonts_.constFind(n.fontId);
            if (it != fonts_.cend() && !n.glyphs.empty()) {
                // Real rendering: the engine's glyph indices through QGlyphRun.
                QRawFont rf = it.value();
                rf.setPixelSize(n.fontSizePt > 0 ? n.fontSizePt : 10.0);
                const bool cc = charCoded_.value(n.fontId, false);
                QList<quint32> idx;
                QList<QPointF> pos;
                idx.reserve(static_cast<qsizetype>(n.glyphs.size()));
                pos.reserve(static_cast<qsizetype>(n.glyphs.size()));
                for (const texqt::SceneGlyph &g : n.glyphs) {
                    quint32 gi = g.id;
                    if (cc) {   // TFM char code -> face glyph index via the cmap
                        const QList<quint32> m =
                            rf.glyphIndexesForString(QString(QChar(static_cast<char16_t>(g.id))));
                        gi = m.isEmpty() ? 0u : m.first();
                    }
                    idx.append(gi);
                    pos.append(QPointF(n.xPt + g.xOffPt, n.yPt + g.yOffPt));
                }
                QGlyphRun run;
                run.setRawFont(rf);
                run.setGlyphIndexes(idx);
                run.setPositions(pos);
                p.setPen(Qt::black);
                p.drawGlyphRun(QPointF(0, 0), run);
                return;
            }
            // Box-model fallback: run box + baseline + per-glyph advance cells.
            if (showBoxes_) {
                p.setBrush(Qt::NoBrush);
                p.setPen(cosmetic(QColor(150, 160, 175)));
                p.drawRect(box);
            }
            for (const texqt::SceneGlyph &g : n.glyphs) {
                const QRectF cell(n.xPt + g.xOffPt, n.yPt - n.hPt, g.advancePt, n.hPt + n.dPt);
                p.fillRect(cell, QColor(70, 110, 180, 70));
                p.setBrush(Qt::NoBrush);
                p.setPen(cosmetic(QColor(70, 110, 180)));
                p.drawRect(cell);
            }
            // baseline
            p.setPen(cosmetic(QColor(200, 70, 70), 1.0));
            p.drawLine(QPointF(n.xPt, n.yPt), QPointF(n.xPt + n.wPt, n.yPt));
            return;
        }

        case texkit::NodeKind::HList:
        case texkit::NodeKind::VList:
            if (showBoxes_) {
                QPen pen = cosmetic(QColor(120, 170, 120));
                pen.setStyle(Qt::DashLine);
                p.setPen(pen);
                p.setBrush(Qt::NoBrush);
                p.drawRect(box);
            }
            return;

        case texkit::NodeKind::Special:
        case texkit::NodeKind::Image: {
            p.setPen(cosmetic(QColor(190, 140, 60)));
            p.setBrush(QColor(190, 140, 60, 40));
            p.drawRect(box);
            return;
        }

        default:
            if (showBoxes_) {
                p.setPen(cosmetic(QColor(140, 140, 150)));
                p.setBrush(Qt::NoBrush);
                p.drawRect(box);
            }
            return;
    }
}

void TeXCanvas::paintNodeLabels(QPainter &p, const texqt::SceneNode &n,
                                QPointF origin, double s) const {
    auto toPx = [&](double xpt, double ypt) {
        return origin + QPointF(xpt * s, ypt * s);
    };
    const bool real = fonts_.contains(n.fontId);

    QFont mono("monospace");
    mono.setPixelSize(9);
    p.setFont(mono);

    // glyph-id annotations only in box-model mode (real glyphs speak for themselves)
    if (!real && (n.kind == texkit::NodeKind::Text || n.kind == texkit::NodeKind::Glyph)) {
        p.setPen(QColor(30, 60, 120));
        for (const texqt::SceneGlyph &g : n.glyphs) {
            const QPointF c = toPx(n.xPt + g.xOffPt + g.advancePt / 2.0, n.yPt - n.hPt / 2.0);
            p.drawText(QRectF(c.x() - 14, c.y() - 7, 28, 14), Qt::AlignCenter, QString::number(g.id));
        }
    }

    // node-kind tag in the corner of its box
    if (showBoxes_ && n.kind != texkit::NodeKind::Rule) {
        p.setPen(QColor(90, 90, 100));
        p.drawText(toPx(n.xPt, n.yPt - n.hPt) + QPointF(2, -2), kindLabel(n.kind));
    }

    // provenance tag label -- inspection overlay, shown with the box model (the
    // real engine puts the native/char sentinel in n.tag, so this is on for every
    // node; keep it off the clean default view).
    if (showBoxes_ && n.tag != 0) {
        p.setPen(tagColor(n.tag).darker(160));
        p.drawText(toPx(n.xPt + n.wPt, n.yPt + n.dPt) + QPointF(3, 10),
                   QString("tag %1:%2").arg(n.tag).arg(n.tagId));
    }

    if (!n.special.empty()) {
        p.setPen(QColor(150, 110, 40));
        p.drawText(toPx(n.xPt, n.yPt) + QPointF(3, -3), QString::fromStdString(n.special));
    }
}

void TeXCanvas::keyPressEvent(QKeyEvent *e) {
    switch (e->key()) {
        case Qt::Key_PageDown: case Qt::Key_Right: case Qt::Key_Space:
            setPage(page_ + 1); break;
        case Qt::Key_PageUp: case Qt::Key_Left: case Qt::Key_Backspace:
            setPage(page_ - 1); break;
        case Qt::Key_Home: setPage(0); break;
        case Qt::Key_End:  setPage(pageCount() - 1); break;
        case Qt::Key_Plus: case Qt::Key_Equal:  setZoom(zoom_ * 1.15); break;
        case Qt::Key_Minus: case Qt::Key_Underscore: setZoom(zoom_ / 1.15); break;
        case Qt::Key_B: setShowBoxes(!showBoxes_); break;
        default: QWidget::keyPressEvent(e); return;
    }
    e->accept();
}

void TeXCanvas::wheelEvent(QWheelEvent *e) {
    if (e->modifiers() & Qt::ControlModifier) {
        const double f = e->angleDelta().y() > 0 ? 1.12 : 1.0 / 1.12;
        setZoom(zoom_ * f);
        e->accept();
    } else {
        e->ignore();   // let a wrapping QScrollArea scroll
    }
}
