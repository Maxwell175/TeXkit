#!/bin/sh
# fidelity_probe.sh <doc.tex> -- run ONE document through the TeXkit draw-seam
# fidelity check in a private, isolated working directory (render_real writes a
# fixed `doc.xdv`, so concurrent probes must not share a cwd). Prints the full
# comparator output; the last line is a machine-readable SUMMARY (or
# "SUMMARY exact=0 compiled=0 ..." if the doc did not produce an .xdv).
#
# Safe to run many in parallel: each invocation gets its own mktemp dir and
# builds its own xelatex.fmt there.
HERE=$(cd "$(dirname "$0")" && pwd)
RENDER="$HERE/render_real"
DOC="$1"
[ -f "$DOC" ] || { echo "SUMMARY exact=0 compiled=0 reason=no-input"; exit 2; }

WORK=$(mktemp -d /tmp/tkprobe.XXXXXX) || { echo "SUMMARY exact=0 compiled=0 reason=no-tmp"; exit 2; }
INI=$(kpsewhich xelatex.ini)
cp "$DOC" "$WORK/doc.tex"

(
  cd "$WORK" || exit 2
  QT_QPA_PLATFORM=offscreen TKDUMP="$WORK/doc.seam" \
    "$RENDER" doc.png doc.tex xelatex "$INI" >render.log 2>&1
  if [ ! -s doc.xdv ] || [ ! -s doc.seam ]; then
    echo "----- render.log (tail) -----"
    tail -25 render.log
    echo "SUMMARY exact=0 compiled=0 reason=no-xdv-or-seam"
    exit 0
  fi
  python3 "$HERE/xdv_parse.py" doc.xdv doc.xdvtxt 2>parse.err
  if [ -s parse.err ]; then echo "----- xdv_parse stderr -----"; cat parse.err; fi
  python3 "$HERE/xdv_compare.py" doc.seam doc.xdvtxt
)
rc=$?
# KEEP=1 preserves the workdir (doc.seam / doc.xdvtxt / doc.xdv / render.log) for
# root-causing a divergence; otherwise clean up.
if [ "${KEEP:-0}" = "1" ]; then
  echo "WORKDIR $WORK"
else
  rm -rf "$WORK"
fi
exit $rc
