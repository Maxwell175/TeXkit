#!/bin/sh
# view.sh [doc.tex] [extra real_viewer args...] -- launch the Qt viewer on a
# document and render actual typeset pages.
#
# Builds the hooked engine + viewer on first use and materializes a
# TeXkit-compatible xelatex.fmt (a .fmt must be built by the SAME engine that
# loads it), then opens the document. File -> Open inside the viewer works for
# other .tex files too.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
DOC=${1:-$ROOT/samples/euler.tex}
[ "$#" -gt 0 ] && shift              # remaining args forwarded to real_viewer
WORK=${TKVIEW_DIR:-/tmp/tkviewer}
mkdir -p "$WORK"

# Build the engine-backed viewer (+ render_real, which mints the format) once.
[ -x "$HERE/real_viewer" ] || sh "$HERE/real_viewer_build.sh"
[ -x "$HERE/render_real" ] || sh "$HERE/render_real_build.sh"

# Mint a TeXkit-built xelatex.fmt once (render_real's first pass leaves it in cwd).
if [ ! -f "$WORK/xelatex.fmt" ]; then
  echo "view.sh: building xelatex.fmt (one-time)…"
  ( cd "$WORK" && QT_QPA_PLATFORM=${QT_QPA_PLATFORM:-offscreen} \
      "$HERE/render_real" _warm.png "$ROOT/samples/euler.tex" xelatex "$(kpsewhich xelatex.ini)" \
      >/dev/null 2>&1 )
fi

cp "$DOC" "$WORK/$(basename "$DOC")"
cd "$WORK"
exec "$HERE/real_viewer" --format xelatex "$(basename "$DOC")" "$@"
