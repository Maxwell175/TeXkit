# Draw-seam fidelity verification

Does the TeXkit draw seam faithfully reproduce what the real XeTeX engine ships?
This harness answers it at the level of **individual glyph ids and absolute
positions**, not by eyeballing a render.

## The idea

The draw seam (`tkrec_*` hooks → `texkit_bridge_*`) is driven from the engine's
`ship_out`/`hlist_out`/`vlist_out`. The engine's *own* `.xdv` is written from the
**same** traversal. So the two must carry the **identical** glyph/rule stream —
same glyph indices, same `(h, v)` in sp — modulo at most a single constant page
frame offset. Any per-glyph divergence is a real fidelity defect (a missing or
mis-positioned emission hook), not a rounding artifact.

```
doc.tex ─▶ TeXkit engine (one run)
              ├─▶ shipout hooks ─▶ draw seam ─▶ TKDUMP dump   (stream A)
              └─▶ -no-pdf       ─▶ doc.xdv                     (stream B)
                         xdv_parse.py ─▶ stream B as events
                         xdv_compare.py  A vs B  ─▶ match report
```

## Pieces

| file | role |
|---|---|
| `render_real.cpp` | `TKDUMP=<path>` dumps the seam event stream (glyphs+rules, raw sp, emission order) |
| `xdv_parse.py` | full DVI/XDV opcode parser → same event stream; reconstructs absolute glyph positions |
| `xdv_compare.py` | aligns the two streams, detects a constant frame offset, reports id/pos/rule match + first divergences |
| `fidelity_probe.sh <doc.tex>` | run ONE doc in an isolated workdir (`KEEP=1` keeps it); prints a machine-readable `SUMMARY` line |
| `fidelity_check.sh [docs…]` | batch driver (defaults to the 3 `samples/*.tex`) |

`xdv_parse.py` implements TeX's exact `store_scaled` width scaling and reads the
`.tfm` files, so it tracks `set_char` advances precisely — the harness verifies
**both** the native OpenType path (`set_glyphs`/`set_text_and_glyphs`) and the
classic Computer Modern (TFM `set_char`) path. Color/graphics route through `xxx`
specials, which the parser skips and the seam does not emit (by design).

## Running

```sh
sh patches/spikes/abi/build.sh              # hooked engine + core
sh patches/spikes/abi/render_real_build.sh  # render_real + Qt
sh patches/spikes/abi/fidelity_check.sh     # the 3 sample papers
# one document, keep the streams for inspection:
KEEP=1 sh patches/spikes/abi/fidelity_probe.sh myfile.tex
```

## Result

The 3 sample papers and a **22-category adversarial corpus** (math accents,
extensible delimiters, radicals, over/underbraces, matrices, fractions, big
operators, tables, boxes, negations, ligatures/kerning, unicode scripts,
spacing/struts, picture-mode line art, multiscripts, color, graphics transforms,
multipage, verbatim, lists, raw `\hbox`/`\vbox`, math alphabets) all verify
**EXACT MATCH**:

- **~11,600 glyphs** and **~3,400 rules** checked, glyph-id + absolute position
- **zero divergences**, **zero frame offset** (`dx=dy=0`) on every document
- both native OpenType (incl. ligature/kerning shaping) and TFM Computer Modern

The corpus was authored and diagnosed by a multi-agent workflow. The check is
strict enough to have caught a real gap during bring-up (a TFM-metric gap in the
parser itself), and would flag any future regression in the engine hooks down to
a single sp.

## Exotic modules (unusual shipout paths)

A second batch deliberately drove paths the common corpus never hit. All that the
engine actually shipped verified **EXACT MATCH**:

| module | what it stresses | result |
|---|---|---|
| RTL Arabic (polyglossia) | in-engine RTL `reverse`/edge-node path; cursive shaping + harakat marks | 485 native glyphs, exact |
| RTL Hebrew (polyglossia) | RTL + niqqud mark-to-base GPOS y-offsets | 306 native glyphs, exact |
| Devanagari | shaper glyph **reordering** (reph/matras/conjuncts) | 382 native glyphs, exact |
| microtype protrusion | glyphs shifted **into the margin** (pure position fidelity) | 1762 glyphs, exact |
| `\leaders`/`\cleaders` | box/rule **replicated** across a width | 1002 glyphs + 5 rules, exact |
| chemfig, tikz nodes | bonds/arrows via `\special` + label glyphs | exact (glyph stream aligned) |
| breqn, empheq, mathtools | auto-broken / boxed multiline math | exact |
| pifont (Zapf Dingbats) | unusual TFM symbol font (`pzd`) | exact |

Confirmed empirically here: **XeTeX resolves RTL inside the engine** (reverses the
node list; no `reflect` opcodes reach the XDV), so the parser needs nothing extra
— the RTL docs parse and match with zero special handling. Mark positioning
(Arabic harakat, Hebrew niqqud) and complex-script reordering match to the sp.

### Known boundaries (not seam defects)

- **Color/bitmap fonts (CBDT/COLR, e.g. Noto Color Emoji).** This XeTeX build will
  not load them (`font ... not loadable`), so no emoji glyphs ship at all — the
  fidelity check is moot, not failing. An upstream XeTeX / font-format limitation.
- **`render_real`'s minimal kpathsea** does not resolve Latin Modern OTF; a doc must
  `\setmainfont` an fontconfig-resolvable family (the samples and corpus all do).
  Docs relying on the default LM body font silently drop that text in this harness.
- **Color and graphics** (xcolor, `\includegraphics`, `\rotatebox`) route through
  `xxx`/`pic` specials the seam does not emit by design — SEAM_SCOPE, not a gap;
  the underlying glyph/rule stream still matches exactly.
