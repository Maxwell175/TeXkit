# example_qt_canvas — a self-contained TeXkit viewer

A Qt document viewer that **overrides the engine's rendering** (the draw seam →
`QPainter`), **auto-downloads** inputs/packages/fonts on demand from a bundle
(Tectonic-style, cached on disk), and **resolves real fonts** through
fontconfig — rendering the engine's glyph indices with `QPainter::drawGlyphRun`.

![viewer](../../docs/img/texkit-viewer.png)

## What it wires together

```
                         ┌──────────────── texkit::Engine (facade) ────────────────┐
  file / sample ──▶ overlay │                                                         │
                         │  io seam  ◀── BundleProvider  (local dir | http url + cache)
   fontconfig ──────────────│  font seam ◀ FontResolver   (family → real font file)   │
                         │  draw seam ──▶ Scene  (pages/nodes/glyph runs, in points)   │
                         │  log seam ──▶ diagnostics                                   │
                         └─────────────────────────┬───────────────────────────────────┘
   QtConcurrent worker thread  ───────────────────┘   (downloads never block the UI)
                                     │ shared_ptr<Scene>  (+ live resource/diag events → console)
                                     ▼
                       ViewerWindow → TeXCanvas (QPainter)
                          ├─ QGlyphRun(indices, positions)   ← fonts resolved via fontconfig
                          └─ TeX box model (boxes, baselines, advance cells, rules)
```

- **Auto-download bundle** (`texkit-host`): when the engine asks the input seam
  for a name (format, `.tex`, `.cls`/`.sty`, font file…), `BundleProvider`
  serves it from a local directory or fetches it once over http(s) into a cache.
  The primary document is injected as an in-memory overlay that wins over the
  bundle. Watch the console: `fetch plain.fmt … http://…`, `cache …`, `local …`.
- **Real fonts** (`texkit-host`): `FontResolver` answers the font seam from
  fontconfig/FreeType (real font bytes + PostScript name), and the same resolver
  feeds the canvas the identical face so glyphs render through `QGlyphRun`.
- **Async + responsive**: typesetting runs on a `QtConcurrent` worker; resource
  and diagnostic events stream live into the console; the status bar tracks
  page/zoom and download/cache/font counts.

## Build & run

Built by the top-level CMake when **Qt6 Widgets** and **`texkit-host`**
(libcurl + fontconfig + freetype) are present:

```sh
cmake -S . -B build && cmake --build build --target example_qt_canvas

# open a document; sibling files resolve from its directory by default
./build/examples/qt/example_qt_canvas paper.tex

# pull inputs/packages from a real (or mock) bundle over http, cached locally
./build/examples/qt/example_qt_canvas paper.tex \
    --bundle https://example.org/texbundle --cache ~/.cache/texkit --format xelatex.fmt

# headless: render page 1 to PNG (fonts resolved via fontconfig)
QT_QPA_PLATFORM=offscreen ./build/examples/qt/example_qt_canvas paper.tex --render page1.png
# headless: full-window screenshot
QT_QPA_PLATFORM=offscreen ./build/examples/qt/example_qt_canvas paper.tex --screenshot ui.png
```

Options: `--bundle <dir|url>`, `--cache <dir>`, `--format <name.fmt>`,
`--render <png>`, `--screenshot <png>`, `--font <file>`, `--zoom N`, `--no-fonts`.
Toolbar: Open · Reload · Prev/Next · Zoom ∓ · Fit width · Actual · Boxes · Fonts.

## The engine

`example_qt_canvas` links `texkit-core`, which IS the real de-globalized,
shipout-hooked XeTeX engine, so it typesets real documents. The engine is built
from the `third_party/texlive-source` submodule on demand by CMake
(`scripts/build-engine.sh`; ~10 min on a clean checkout, needs the system -dev
libraries harfbuzz/icu/freetype2/graphite2/libpng/zlib), then `applyFonts` uses
the engine's exact font files + native-glyph rendering.

```sh
cmake -S . -B build && cmake --build build --target example_qt_canvas

# Just open a document. The format defaults to `xelatex`; a .fmt must be built by
# the SAME engine that loads it, so the viewer builds one on first use and caches
# it (under the user cache dir). No --format needed; pass `--format none` for a
# virgin -ini run.
./build/examples/qt/example_qt_canvas samples/euler.tex
QT_QPA_PLATFORM=offscreen ./build/examples/qt/example_qt_canvas \
    --screenshot ui.png samples/euler.tex
```

(The seam plumbing is engine-independent:
the input seam genuinely drives `BundleProvider` — you can watch a real network
download — the font seam drives `FontResolver`, the canvas renders the engine's
glyph indices through `QGlyphRun`.)

## Files

| file | role |
|---|---|
| `main.cpp`          | CLI, window / headless-render / screenshot entry points |
| `viewer_window.*`   | `ViewerWindow` — toolbar, console, status bar, async typeset |
| `texcanvas.*`       | `TeXCanvas : QWidget` — paints a `Scene` (QGlyphRun + box model) |
| `texscene.hpp`      | Qt-free `Scene` model + `collectInto()` wiring the draw/log seams |
| `engine_run.h`      | wires bundle+font+draw onto an engine and runs it (Qt-free) |

The host providers live in `../host` (`texkit-host`): `bundle_provider.*`,
`font_resolver.*`, `file_source.h`.

> Built with `QT_NO_KEYWORDS` (Qt's `emit` macro collides with
> `texkit_log_sink::emit`); the code uses `Q_OBJECT`/`Q_SIGNALS`/`Q_EMIT`.
