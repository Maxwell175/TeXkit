# Sample LaTeX math papers

XeLaTeX math papers that exercise the TeXkit rendering pipeline end to end:

```
doc.tex ─▶ real XeTeX engine ─▶ ship_out/hlist_out/vlist_out hooks (texkit-rec)
            ─▶ draw seam (glyphs + native runs + rules) ─▶ QPainter/QGlyphRun
```

Each uses **fontspec + unicode-math** with installed faces (`DejaVu Serif`
body, `DejaVu Math TeX Gyre` math), so *everything* is native OpenType — the
draw seam carries the engine's real, shaped glyph **indices** (ligatures,
kerning, math layout), which the host renders directly. The engine hands the
host the **exact font file** it loaded (`getFontFilename`), so glyph indices
line up perfectly — including ligatures.

**Fidelity** — `docs/img/texkit-fidelity.png` puts the TeXkit render next to the
ground truth (stock XeLaTeX → xdvipdfmx PDF): text, fractions, sums, integrals,
sub/superscripts, the continued fraction, **extensible delimiters** (big
parens/braces on matrices, binomials and `cases`) and **radicals** all match.

| file | exercises |
|---|---|
| `euler.tex`    | superscripts, big operators (∑, ∫), √, a nested continued fraction, a 2×2 matrix |
| `maxwell.tex`  | bold vectors, ∇ (div/curl), ∂/∂t partials, aligned & numbered equations, ∮/∫ |
| `analysis.tex` | a theorem, binomial coefficients, limits, the `cases` environment, the FTC |

Rendered with the TeXkit pipeline: `docs/img/texkit-euler.png`,
`texkit-maxwell.png`, `texkit-analysis.png`.

## Rendering them

The renderer (`patches/spikes/abi/render_real`) links the real hooked engine +
Qt. It needs a **TeXkit-engine-built** format (a `.fmt` must be built by the
same engine that loads it):

```sh
# 1. build the spike (engine hooks + render_real)
sh patches/spikes/abi/build.sh
sh patches/spikes/abi/render_real_build.sh

# 2. render a paper: render_real builds xelatex.fmt (TeXkit) from xelatex.ini,
#    then typesets the doc and paints the draw-seam output to a PNG
cd /tmp && cp /mnt/Data2/TeXkit/samples/euler.tex .
QT_QPA_PLATFORM=offscreen render_real euler.png euler.tex xelatex "$(kpsewhich xelatex.ini)"
```

They also compile with stock `xelatex` to a normal PDF (given a built format),
so they are ordinary, valid documents — nothing TeXkit-specific in the source.
