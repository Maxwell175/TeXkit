#!/usr/bin/env python3
"""xdv_compare.py -- rigorously diff the TeXkit draw-seam event stream against
the engine's OWN .xdv, parsed by the same convention. Both come from the SAME
ship_out, so the glyph/rule stream must match exactly modulo a constant page
frame offset (which we detect and report).

  xdv_compare.py seam.txt parsed_xdv.txt

Reports, per document:
  - page count, glyph count, rule count (seam vs xdv)
  - detected constant frame offset (dx, dy) in sp  [pt]
  - glyph-id match rate (by ordered position)
  - position match rate after removing the constant offset (exact, sp)
  - first N divergences (structural, id, or position) with context
Exit code 0 iff streams are equivalent (counts equal, all ids match, all
positions match after a single constant offset).
"""
import sys, collections


def load(path):
    """Return ordered list of drawable tokens (G/R) plus page/font metadata."""
    glyphs = []   # ('G', font, gid, x, y, kind)  kind in {'N','C'}
    rules  = []   # ('R', x, y, w, h)
    stream = []   # ordered G/R tokens for structural alignment
    pages  = []   # (index, count0, w, h)
    fonts  = {}   # id -> name
    with open(path) as f:
        for line in f:
            t = line.split()
            if not t:
                continue
            if t[0] == 'G':
                font, gid, x, y, kind = int(t[1]), int(t[2]), int(t[3]), int(t[4]), t[5]
                tok = ('G', font, gid, x, y, kind)
                glyphs.append(tok); stream.append(tok)
            elif t[0] == 'R':
                x, y, w, h = int(t[1]), int(t[2]), int(t[3]), int(t[4])
                tok = ('R', x, y, w, h)
                rules.append(tok); stream.append(tok)
            elif t[0] == 'P':
                pages.append((int(t[1]), int(t[2]), int(t[3]), int(t[4])))
            elif t[0] == 'F':
                fonts[int(t[1])] = " ".join(t[3:]) if len(t) > 3 else ""
    return dict(glyphs=glyphs, rules=rules, stream=stream, pages=pages, fonts=fonts)


def pt(sp):
    return sp / 65536.0


def detect_offset(seam_g, xdv_g):
    """Mode of (dx, dy) over index-aligned glyph pairs with matching id."""
    deltas = collections.Counter()
    n = min(len(seam_g), len(xdv_g))
    for i in range(n):
        s, x = seam_g[i], xdv_g[i]
        if s[2] == x[2]:                          # same glyph id
            deltas[(x[3] - s[3], x[4] - s[4])] += 1
    if not deltas:
        return (0, 0), 0
    (off, cnt) = deltas.most_common(1)[0]
    return off, cnt


def main():
    if len(sys.argv) != 3:
        sys.exit("usage: xdv_compare.py seam.txt parsed_xdv.txt")
    seam = load(sys.argv[1])
    xdv  = load(sys.argv[2])

    print("=" * 70)
    print("  pages :  seam %-4d   xdv %-4d" % (len(seam['pages']), len(xdv['pages'])))
    print("  glyphs:  seam %-5d  xdv %-5d" % (len(seam['glyphs']), len(xdv['glyphs'])))
    print("  rules :  seam %-5d  xdv %-5d" % (len(seam['rules']), len(xdv['rules'])))

    off, offcnt = detect_offset(seam['glyphs'], xdv['glyphs'])
    print("  frame offset (xdv - seam): dx=%d dy=%d sp  (%.3f, %.3f pt)  [%d/%d glyphs agree]"
          % (off[0], off[1], pt(off[0]), pt(off[1]), offcnt, min(len(seam['glyphs']), len(xdv['glyphs']))))

    # Structural alignment over the combined ordered stream (G and R interleaved).
    ss, xs = seam['stream'], xdv['stream']
    n = min(len(ss), len(xs))
    dx, dy = off
    id_ok = id_bad = pos_ok = pos_bad = struct_bad = 0
    rule_ok = rule_bad = 0
    divergences = []
    MAXDIV = 25

    for i in range(n):
        a, b = ss[i], xs[i]
        if a[0] != b[0]:
            struct_bad += 1
            if len(divergences) < MAXDIV:
                divergences.append("  [%d] STRUCT  seam=%s  xdv=%s" % (i, a[0], b[0]))
            continue
        if a[0] == 'G':
            if a[2] == b[2]:
                id_ok += 1
            else:
                id_bad += 1
                if len(divergences) < MAXDIV:
                    divergences.append("  [%d] GID     seam g=%d (%s f%d)  xdv g=%d (%s f%d)"
                                       % (i, a[2], a[5], a[1], b[2], b[5], b[1]))
            # position after offset
            ex, ey = b[3] - (a[3] + dx), b[4] - (a[4] + dy)
            if ex == 0 and ey == 0:
                pos_ok += 1
            else:
                pos_bad += 1
                if len(divergences) < MAXDIV:
                    divergences.append("  [%d] POS gid=%d  residual dx=%d dy=%d sp (%.3f,%.3f pt)"
                                       % (i, a[2], ex, ey, pt(ex), pt(ey)))
        else:  # rule
            ex, ey = b[1] - (a[1] + dx), b[2] - (a[2] + dy)
            ew, eh = b[3] - a[3], b[4] - a[4]
            if ex == 0 and ey == 0 and ew == 0 and eh == 0:
                rule_ok += 1
            else:
                rule_bad += 1
                if len(divergences) < MAXDIV:
                    divergences.append("  [%d] RULE residual dx=%d dy=%d dw=%d dh=%d sp"
                                       % (i, ex, ey, ew, eh))

    gtot = id_ok + id_bad
    print("-" * 70)
    print("  aligned tokens: %d (of seam %d / xdv %d)" % (n, len(ss), len(xs)))
    if gtot:
        print("  glyph id  match: %d/%d  (%.2f%%)" % (id_ok, gtot, 100.0 * id_ok / gtot))
        print("  glyph pos match: %d/%d  (%.2f%%)  [exact after constant offset]"
              % (pos_ok, pos_ok + pos_bad, 100.0 * pos_ok / (pos_ok + pos_bad)))
    if rule_ok + rule_bad:
        print("  rule      match: %d/%d  (%.2f%%)" % (rule_ok, rule_ok + rule_bad,
              100.0 * rule_ok / (rule_ok + rule_bad)))
    if struct_bad:
        print("  STRUCTURAL mismatches: %d" % struct_bad)
    if len(ss) != len(xs):
        print("  !! stream length differs by %d tokens (missing/extra emissions)" % (len(xs) - len(ss)))

    if divergences:
        print("-" * 70)
        print("  first %d divergence(s):" % len(divergences))
        for d in divergences:
            print(d)

    clean = (len(seam['glyphs']) == len(xdv['glyphs']) and
             len(seam['rules']) == len(xdv['rules']) and
             len(ss) == len(xs) and
             struct_bad == 0 and id_bad == 0 and pos_bad == 0 and rule_bad == 0)
    print("=" * 70)
    print("  RESULT: %s" % ("EXACT MATCH ✓" if clean else "DIVERGENCES FOUND ✗"))
    # Machine-readable trailer for harness/agent consumption.
    print("SUMMARY exact=%d pages_seam=%d pages_xdv=%d glyphs_seam=%d glyphs_xdv=%d "
          "rules_seam=%d rules_xdv=%d offdx=%d offdy=%d idbad=%d posbad=%d rulebad=%d "
          "structbad=%d lendiff=%d" % (
              1 if clean else 0, len(seam['pages']), len(xdv['pages']),
              len(seam['glyphs']), len(xdv['glyphs']), len(seam['rules']), len(xdv['rules']),
              off[0], off[1], id_bad, pos_bad, rule_bad, struct_bad, len(xs) - len(ss)))
    return 0 if clean else 1


if __name__ == "__main__":
    sys.exit(main())
