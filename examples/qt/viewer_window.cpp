// viewer_window.cpp - see viewer_window.h.
#include "viewer_window.h"
#include "texcanvas.h"

#include <QAction>
#include <QApplication>
#include <QCloseEvent>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QLabel>
#include <QMenuBar>
#include <QPlainTextEdit>
#include <QRawFont>
#include <QScrollArea>
#include <QStatusBar>
#include <QToolBar>
#include <QtConcurrentRun>

#include <fstream>
#include <sstream>
#include <utility>

namespace {

std::pair<QString, QColor> formatEvent(const texhost::ResourceEvent &e) {
    using T = texhost::ResourceEvent::Type;
    QColor c(170, 170, 175);
    switch (e.type) {
        case T::Download:     c = QColor( 95, 195, 225); break;
        case T::CacheHit:     c = QColor(150, 150, 155); break;
        case T::LocalHit:     c = QColor(150, 165, 150); break;
        case T::Miss:         c = QColor(205, 185,  95); break;
        case T::Error:        c = QColor(225, 105, 105); break;
        case T::FontResolved: c = QColor(130, 205, 130); break;
        case T::FontMiss:     c = QColor(210, 155,  85); break;
    }
    QString line = QStringLiteral("  %1  %2")
                       .arg(QString::fromUtf8(texhost::eventLabel(e.type)), -6)
                       .arg(QString::fromStdString(e.name));
    if (e.bytes) line += QStringLiteral("  (%1 B)").arg(e.bytes);
    if (!e.detail.empty() && (e.type == T::Download || e.type == T::FontResolved))
        line += QStringLiteral("  %1").arg(QString::fromStdString(e.detail));
    return { line, c };
}

std::pair<QString, QColor> formatDiag(texkit::Severity s, std::string_view msg, int srcLine) {
    QColor c(200, 200, 205);
    const char *tag = "info";
    switch (s) {
        case texkit::Severity::Trace:   c = QColor(140, 140, 150); tag = "trace"; break;
        case texkit::Severity::Info:    c = QColor(200, 200, 205); tag = "info";  break;
        case texkit::Severity::Warning: c = QColor(220, 170,  90); tag = "warn";  break;
        case texkit::Severity::Error:   c = QColor(230, 110, 110); tag = "error"; break;
        case texkit::Severity::Fatal:   c = QColor(240,  90,  90); tag = "fatal"; break;
    }
    QString line = QStringLiteral("  [%1] %2").arg(QString::fromUtf8(tag),
                                                   QString::fromUtf8(msg.data(), static_cast<int>(msg.size())));
    if (srcLine > 0) line += QStringLiteral("  (l.%1)").arg(srcLine);
    return { line, c };
}

const char *kSample =
    "\\TeXkit viewer demo.\n\n"
    "Open a .tex file (toolbar) to typeset it. Inputs and packages the document\n"
    "requests are fetched on demand from the configured bundle and cached, and\n"
    "fonts are resolved through fontconfig - watch the console.\n"
    "\\bye\n";

} // namespace

ViewerWindow::ViewerWindow(texqt::RunConfig cfg, QWidget *parent)
    : QMainWindow(parent), cfg_(std::move(cfg)) {
    buildUi();
    connect(&watcher_, &QFutureWatcher<std::shared_ptr<Outcome>>::finished,
            this, &ViewerWindow::onTypesetFinished);
}

void ViewerWindow::buildUi() {
    canvas_ = new TeXCanvas;
    scroll_ = new QScrollArea;
    scroll_->setWidget(canvas_);
    scroll_->setAlignment(Qt::AlignCenter);
    scroll_->setBackgroundRole(QPalette::Dark);
    setCentralWidget(scroll_);

    // ---- console dock ----
    console_ = new QPlainTextEdit;
    console_->setReadOnly(true);
    console_->setMaximumBlockCount(5000);
    QFont mono("monospace");
    mono.setPixelSize(11);
    console_->setFont(mono);
    console_->setStyleSheet("QPlainTextEdit{background:#1f2024;color:#d0d0d5;}");
    auto *dock = new QDockWidget("Resources & diagnostics", this);
    dock->setWidget(console_);
    dock->setAllowedAreas(Qt::BottomDockWidgetArea | Qt::RightDockWidgetArea);
    addDockWidget(Qt::BottomDockWidgetArea, dock);

    // ---- actions ----
    auto mk = [this](const QString &text, const QKeySequence &key) {
        auto *a = new QAction(text, this);
        if (!key.isEmpty()) a->setShortcut(key);
        return a;
    };
    openAct_    = mk("&Open…",   QKeySequence::Open);
    reloadAct_  = mk("&Reload",  QKeySequence::Refresh);
    prevAct_    = mk("Prev",     QKeySequence(Qt::Key_PageUp));
    nextAct_    = mk("Next",     QKeySequence(Qt::Key_PageDown));
    zoomInAct_  = mk("Zoom +",   QKeySequence::ZoomIn);
    zoomOutAct_ = mk("Zoom −",   QKeySequence::ZoomOut);
    fitAct_     = mk("Fit width", QKeySequence(Qt::CTRL | Qt::Key_0));
    actualAct_  = mk("Actual",   QKeySequence(Qt::CTRL | Qt::Key_1));
    boxesAct_   = mk("Boxes",    QKeySequence(Qt::Key_B));
    boxesAct_->setCheckable(true);
    boxesAct_->setChecked(canvas_->showBoxes());
    fontsAct_   = mk("Fonts",    QKeySequence());
    fontsAct_->setCheckable(true);
    fontsAct_->setChecked(useFonts_);

    connect(openAct_,    &QAction::triggered, this, &ViewerWindow::openDialog);
    connect(reloadAct_,  &QAction::triggered, this, &ViewerWindow::reload);
    connect(prevAct_,    &QAction::triggered, this, [this] { canvas_->setPage(canvas_->page() - 1); });
    connect(nextAct_,    &QAction::triggered, this, [this] { canvas_->setPage(canvas_->page() + 1); });
    connect(zoomInAct_,  &QAction::triggered, this, [this] { canvas_->setZoom(canvas_->zoom() * 1.15); });
    connect(zoomOutAct_, &QAction::triggered, this, [this] { canvas_->setZoom(canvas_->zoom() / 1.15); });
    connect(fitAct_,     &QAction::triggered, this, [this] { canvas_->fitToWidth(scroll_->viewport()->width()); });
    connect(actualAct_,  &QAction::triggered, this, [this] { canvas_->setZoom(96.0 / 72.0); });
    connect(boxesAct_,   &QAction::toggled,   this, [this](bool on) { canvas_->setShowBoxes(on); });
    connect(fontsAct_,   &QAction::toggled,   this, [this](bool on) { useFonts_ = on; applyFonts(); });

    auto *tb = addToolBar("Main");
    tb->setMovable(false);
    tb->addAction(openAct_);
    tb->addAction(reloadAct_);
    tb->addSeparator();
    tb->addAction(prevAct_);
    tb->addAction(nextAct_);
    tb->addSeparator();
    tb->addAction(zoomOutAct_);
    tb->addAction(zoomInAct_);
    tb->addAction(fitAct_);
    tb->addAction(actualAct_);
    tb->addSeparator();
    tb->addAction(boxesAct_);
    tb->addAction(fontsAct_);

    auto *file = menuBar()->addMenu("&File");
    file->addAction(openAct_);
    file->addAction(reloadAct_);
    file->addSeparator();
    auto *quitAct = file->addAction("Quit");
    quitAct->setShortcut(QKeySequence::Quit);
    connect(quitAct, &QAction::triggered, qApp, &QApplication::quit);
    auto *view = menuBar()->addMenu("&View");
    for (QAction *a : { prevAct_, nextAct_, zoomInAct_, zoomOutAct_, fitAct_, actualAct_, boxesAct_, fontsAct_ })
        view->addAction(a);

    // ---- status bar ----
    pageLbl_ = new QLabel("—");
    zoomLbl_ = new QLabel("—");
    resLbl_  = new QLabel("—");
    statusBar()->addWidget(pageLbl_);
    statusBar()->addWidget(zoomLbl_);
    statusBar()->addPermanentWidget(resLbl_);

    connect(canvas_, &TeXCanvas::viewChanged, this, &ViewerWindow::updateStatus);

    setWindowTitle("TeXkit viewer");
    resize(1000, 1200);
}

void ViewerWindow::openDialog() {
    const QString path = QFileDialog::getOpenFileName(this, "Open a TeX document", QString(),
                                                      "TeX documents (*.tex *.ltx *.latex);;All files (*)");
    if (!path.isEmpty()) openPath(path);
}

void ViewerWindow::openPath(const QString &path) {
    std::ifstream f(path.toStdString(), std::ios::binary);
    if (!f) {
        appendConsole(QStringLiteral("cannot open %1").arg(path), QColor(230, 110, 110));
        return;
    }
    std::ostringstream ss;
    ss << f.rdbuf();
    typeset(QString::fromStdString(ss.str()), QFileInfo(path).fileName());
}

void ViewerWindow::reload() {
    if (lastSource_.isEmpty()) typeset(QString::fromUtf8(kSample), "sample");
    else typeset(lastSource_, lastName_);
}

void ViewerWindow::typeset(const QString &source, const QString &name) {
    if (watcher_.isRunning()) return;   // one run at a time
    lastSource_ = source;
    lastName_   = name;
    setBusy(true);
    appendConsole(QStringLiteral("── typesetting '%1' ──").arg(name), QColor(120, 160, 220));

    const texqt::RunConfig cfg = cfg_;
    ViewerWindow *self = this;
    QFuture<std::shared_ptr<Outcome>> fut = QtConcurrent::run([self, source, name, cfg] {
        auto out = std::make_shared<Outcome>();
        out->name = name;
        texhost::EventFn onRes = [self](const texhost::ResourceEvent &e) {
            auto fc = formatEvent(e);
            self->postConsole(fc.first, fc.second);
        };
        texqt::DiagSink onDiag = [self](texkit::Severity s, std::string_view m, int line) {
            auto fc = formatDiag(s, m, line);
            self->postConsole(fc.first, fc.second);
        };
        out->scene = texqt::runTypeset(source.toStdString(), "__main__.tex", cfg, onRes, onDiag, out->stats);
        return out;
    });
    watcher_.setFuture(fut);
}

void ViewerWindow::onTypesetFinished() {
    std::shared_ptr<Outcome> out = watcher_.result();
    setBusy(false);
    scene_  = out->scene;
    stats_  = out->stats;

    canvas_->setScene(scene_.get());
    applyFonts();
    canvas_->fitToWidth(scroll_->viewport()->width());
    updateStatus();

    appendConsole(QStringLiteral("typeset '%1': %2 page(s), %3 font(s); "
                                 "%4 download, %5 cache, %6 local, %7 miss; %8 font(s) resolved")
                      .arg(out->name)
                      .arg(scene_->pages.size()).arg(scene_->fontNames.size())
                      .arg(stats_.downloads).arg(stats_.cacheHits).arg(stats_.localHits)
                      .arg(stats_.misses).arg(stats_.fontResolved),
                  QColor(150, 200, 150));
    if (!stats_.ok)
        appendConsole(QStringLiteral("run failed: %1").arg(QString::fromStdString(stats_.error)),
                      QColor(230, 110, 110));
    setWindowTitle(QStringLiteral("TeXkit viewer — %1").arg(out->name));
    Q_EMIT typesetFinished();
}

void ViewerWindow::applyFonts() {
    canvas_->clearFonts();
    if (useFonts_ && scene_) {
        for (const auto &kv : scene_->fontNames) {
            const std::string &decl = kv.second;
            std::string path;
            bool charCoded;
#ifdef TEXKIT_VIEWER_REAL
            // The real engine declares each font by the EXACT thing the host
            // needs (see tkrec_declare_font): NATIVE (OpenType) fonts arrive as
            // an absolute file path -> load that very file and render the
            // engine's glyph INDICES directly (charCoded=false). Classic TFM
            // fonts (cmr10 ...) arrive as a pool NAME -> glyph ids are CHARACTER
            // CODES, so substitute a real serif and map via the cmap
            // (charCoded=true). This mirrors render_real's facePath so the
            // viewer renders identically to the PNG path.
            const bool native = !decl.empty() && decl.front() == '/' &&
                                QFileInfo::exists(QString::fromStdString(decl));
            if (native) {
                path = decl;
                charCoded = false;
            } else {
                auto rf = guiFonts_.lookup(decl, "", /*strict=*/false);
                if (rf && rf->path.find("Noto") == std::string::npos)
                    path = rf->path;
                else
                    path = "/usr/share/fonts/TTF/DejaVuSerif.ttf";
                charCoded = true;
            }
#else
            auto rf = guiFonts_.lookup(decl, "", /*strict=*/false);
            if (!rf) continue;
            path = rf->path;
            charCoded = false;
#endif
            if (!path.empty()) {
                QRawFont q(QString::fromStdString(path), 10.0);
                if (q.isValid()) canvas_->mapFont(kv.first, q, charCoded);
            }
        }
    }
    canvas_->update();
}

void ViewerWindow::updateStatus() {
    const int pc = canvas_->pageCount();
    pageLbl_->setText(pc ? QStringLiteral("  page %1 / %2  ").arg(canvas_->page() + 1).arg(pc)
                         : QStringLiteral("  no pages  "));
    zoomLbl_->setText(QStringLiteral("  zoom %1×  ").arg(canvas_->zoom(), 0, 'f', 2));

    QString bundle = QString::fromStdString(cfg_.bundle);
    if (bundle.size() > 42) bundle = "…" + bundle.right(40);
    resLbl_->setText(QStringLiteral("bundle: %1   ↓%2  cache %3  local %4   fonts %5  ")
                         .arg(bundle).arg(stats_.downloads).arg(stats_.cacheHits)
                         .arg(stats_.localHits).arg(stats_.fontResolved));
}

void ViewerWindow::appendConsole(const QString &text, const QColor &color) {
    console_->appendHtml(QStringLiteral("<span style='color:%1; white-space:pre'>%2</span>")
                             .arg(color.name(), text.toHtmlEscaped()));
}

void ViewerWindow::postConsole(const QString &text, const QColor &color) {
    QMetaObject::invokeMethod(this, [this, text, color] { appendConsole(text, color); },
                              Qt::QueuedConnection);
}

void ViewerWindow::closeEvent(QCloseEvent *e) {
    if (watcher_.isRunning())
        watcher_.waitForFinished();   // the worker captures `this`; don't outlive it
    e->accept();
}

void ViewerWindow::setBusy(bool busy) {
    openAct_->setEnabled(!busy);
    reloadAct_->setEnabled(!busy);
    if (busy) {
        resLbl_->setText("  working…  ");
        QApplication::setOverrideCursor(Qt::BusyCursor);
    } else {
        QApplication::restoreOverrideCursor();
    }
}
