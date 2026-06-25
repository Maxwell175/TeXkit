#!/bin/sh
# fidelity_check.sh -- verify the TeXkit draw seam reproduces the engine's OWN
# .xdv glyph/rule stream exactly, for each given .tex (defaults: the 3 samples).
#
#   sh fidelity_check.sh [doc1.tex doc2.tex ...]
#
# For each doc: render through the hooked engine (TKDUMP captures the draw seam,
# -no-pdf writes the engine's .xdv), parse the .xdv, and diff. Exits non-zero if
# any document diverges.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
RENDER="$HERE/render_real"
WORK=/tmp/tkfidelity
INI=$(kpsewhich xelatex.ini)
mkdir -p "$WORK"

if [ "$#" -eq 0 ]; then
  set -- "$ROOT/samples/euler.tex" "$ROOT/samples/maxwell.tex" "$ROOT/samples/analysis.tex"
fi

rc=0
for doc in "$@"; do
  base=$(basename "$doc" .tex)
  cp "$doc" "$WORK/$base.tex"
  ( cd "$WORK" && rm -f doc.xdv "$base.seam"
    QT_QPA_PLATFORM=offscreen TKDUMP="$WORK/$base.seam" \
      "$RENDER" "$base.png" "$base.tex" xelatex "$INI" >"$base.render.log" 2>&1
    python3 "$HERE/xdv_parse.py" doc.xdv "$base.xdvtxt" )
  echo "### $base"
  if python3 "$HERE/xdv_compare.py" "$WORK/$base.seam" "$WORK/$base.xdvtxt"; then :; else rc=1; fi
  echo
done
exit $rc
