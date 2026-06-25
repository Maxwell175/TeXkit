// viewer_window.h - the TeXkit viewer main window: a toolbar + scrollable
// TeXCanvas + a resource/diagnostics console + a status bar. Typesetting runs
// asynchronously on a worker thread (QtConcurrent) so downloads never block the
// UI; live resource and log events stream into the console.
#pragma once
#include <QFutureWatcher>
#include <QMainWindow>
#include <memory>

#include "engine_run.h"
#include "font_resolver.h"
#include "texscene.hpp"

class QAction;
class QLabel;
class QPlainTextEdit;
class QScrollArea;
class TeXCanvas;

class ViewerWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit ViewerWindow(texqt::RunConfig cfg, QWidget *parent = nullptr);

    // Typeset `source` (display name `name`) asynchronously and show it.
    void typeset(const QString &source, const QString &name);
    void openPath(const QString &path);
    void reload();   // re-typeset the current document (or the built-in sample)

Q_SIGNALS:
    void typesetFinished();   // after each async typeset completes and renders

protected:
    void closeEvent(QCloseEvent *e) override;   // wait out any in-flight run

private:
    struct Outcome {
        std::shared_ptr<texqt::Scene> scene;
        texqt::RunStats               stats;
        QString                       name;
    };

    void buildUi();
    void openDialog();
    void onTypesetFinished();
    void applyFonts();
    void updateStatus();
    void appendConsole(const QString &text, const QColor &color);
    void postConsole(const QString &text, const QColor &color);   // thread-safe (queued)
    void setBusy(bool busy);

    texqt::RunConfig  cfg_;
    QString           lastSource_, lastName_;
    bool              useFonts_ = true;

    TeXCanvas        *canvas_   = nullptr;
    QScrollArea      *scroll_   = nullptr;
    QPlainTextEdit   *console_  = nullptr;
    QLabel           *pageLbl_  = nullptr;
    QLabel           *zoomLbl_  = nullptr;
    QLabel           *resLbl_   = nullptr;

    QAction *openAct_ = nullptr, *reloadAct_ = nullptr;
    QAction *prevAct_ = nullptr, *nextAct_ = nullptr;
    QAction *zoomInAct_ = nullptr, *zoomOutAct_ = nullptr, *fitAct_ = nullptr, *actualAct_ = nullptr;
    QAction *boxesAct_ = nullptr, *fontsAct_ = nullptr;

    texhost::FontResolver         guiFonts_;   // GUI-thread resolver for rendering
    std::shared_ptr<texqt::Scene> scene_;
    texqt::RunStats               stats_;

    QFutureWatcher<std::shared_ptr<Outcome>> watcher_;
};
