// texcanvas.h - a QWidget that paints a captured TeXkit Scene with QPainter.
//
// The headline of the TeXkit draw seam is that it hands the host glyph INDICES
// with positions and advances - exactly what Qt's QGlyphRun draws. So when a
// real font is registered for a font id (mapFont), this canvas renders the
// engine's glyphs through QPainter::drawGlyphRun; otherwise it falls back to a
// TeX box-model visualization (run boxes, baselines, per-glyph advance cells,
// rules).
#pragma once
#include <QHash>
#include <QImage>
#include <QRawFont>
#include <QWidget>

#include "texscene.hpp"

class TeXCanvas : public QWidget {
    Q_OBJECT
public:
    explicit TeXCanvas(QWidget *parent = nullptr);

    // The scene is borrowed (not owned); it must outlive the canvas.
    void setScene(const texqt::Scene *s);

    // Register a real font for a font id so its glyphs render via QGlyphRun.
    // charCoded=true means the draw seam's glyph ids are CHARACTER CODES (TFM
    // 8-bit fonts) rather than font glyph indices, so they are mapped through
    // the face's cmap before drawing; native (OpenType) runs pass real indices.
    void mapFont(std::int32_t fontId, const QRawFont &font, bool charCoded = false);
    void clearFonts();
    bool hasFont(std::int32_t fontId) const { return fonts_.contains(fontId); }

    // Render one page to an image at the given zoom (px per point) - used for
    // offscreen/headless export. Does not require the widget to be shown.
    QImage renderPage(int pageIndex, double pxPerPt) const;

    int    pageCount() const { return scene_ ? static_cast<int>(scene_->pages.size()) : 0; }
    int    page() const { return page_; }
    double zoom() const { return zoom_; }
    bool   showBoxes() const { return showBoxes_; }
    void   setPage(int i);
    void   setZoom(double pxPerPt);
    void   setShowBoxes(bool on);
    void   fitToWidth(int viewportPx);   // zoom so the page width fills the viewport

Q_SIGNALS:
    void viewChanged();   // page, zoom, or box mode changed

protected:
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    QSize sizeHint() const override;

private:
    void   applySize();
    void   paintPage(QPainter &p, int pageIndex, double pxPerPt, bool hud) const;
    void   paintNodeGeometry(QPainter &p, const texqt::SceneNode &n) const;     // in points
    void   paintNodeLabels(QPainter &p, const texqt::SceneNode &n,
                           QPointF origin, double s) const;                     // in device px
    static QColor tagColor(std::uint32_t tag);

    const texqt::Scene       *scene_ = nullptr;
    QHash<std::int32_t, QRawFont> fonts_;
    QHash<std::int32_t, bool>     charCoded_;   // font id -> glyph ids are char codes
    int    page_  = 0;
    double zoom_  = 1.35;     // px per point
    bool   showBoxes_ = false; // list/run debug boxes (toggle with 'b')
};
