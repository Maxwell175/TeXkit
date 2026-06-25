#!/usr/bin/env python3
"""xdv_parse.py -- parse a XeTeX .xdv file into the SAME event stream that
render_real's TKDUMP emits, so the two can be diffed glyph-for-glyph.

The .xdv is the engine's OWN shipout record; the draw seam is captured from the
SAME ship_out. If the TeXkit hooks are faithful, every glyph id and absolute
(h, v) position must match the parsed XDV exactly (modulo a constant page-frame
offset, which xdv_compare detects and reports).

Event lines (raw sp; positions ABSOLUTE in the DVI frame):
  P <page_index> <count0> <w_sp> <h_sp>
  F <font_id> <at_size_sp> <name>          (native font def; TFM defs too)
  G <font_id> <glyph_id> <abs_x_sp> <abs_y_sp> <N|C>
  R <x_sp> <y_sp_topleft> <w_sp> <h_sp>
  E <page_index>

Opcodes (DVI + XeTeX XDV, per xetex.web 13889+):
  define_native_font 252 : k[4] s[4] flags[2] l[1] n[l] i[4]
                           (+rgba[4] if COLORED, +extend[4] EXTEND,
                            +slant[4] SLANT, +embolden[4] EMBOLDEN)
  set_glyphs 253         : w[4] k[2] (x[4] y[4]) * k  g[2] * k
  set_text_and_glyphs 254: l[2] t[2*l] then the set_glyphs body
"""
import sys, os, struct, subprocess

# --- TFM metrics: reconstruct set_char advances exactly ----------------------
# A classic (TFM) font emits set_char ops with NO inline width; the DVI reader
# advances h by the TFM char width. To track h we must read the .tfm and apply
# TeX's EXACT width scaling (tex.web "Replace z by z' and compute alpha,beta").
_tfm_cache = {}


def _find_tfm(name):
    try:
        p = subprocess.run(["kpsewhich", name + ".tfm"], capture_output=True,
                           text=True, timeout=10).stdout.strip()
        return p or None
    except Exception:
        return None


def _scale(fixword_bytes, z):
    """TeX's store_scaled: char width in sp from a 4-byte fix_word and size z."""
    a, b, c, d = fixword_bytes
    alpha = 16
    while z >= 0o40000000:          # 2^23
        z //= 2
        alpha += alpha
    beta = 256 // alpha
    alpha = alpha * z
    sw = (((((d * z) // 0o400) + (c * z)) // 0o400) + (b * z)) // beta
    if a == 0:
        return sw
    if a == 255:
        return sw - alpha
    return sw                        # malformed; best effort


def load_tfm(name, z):
    """Return dict char_code -> width_in_sp for font `name` at scaled size z."""
    key = (name, z)
    if key in _tfm_cache:
        return _tfm_cache[key]
    path = _find_tfm(name)
    widths = {}
    if path and os.path.exists(path):
        with open(path, "rb") as f:
            raw = f.read()
        rd = lambda i: int.from_bytes(raw[i:i + 2], "big")
        lf, lh = rd(0), rd(2)
        bc, ec = rd(4), rd(6)
        nw = rd(8)
        ci_start = (6 + lh) * 4
        w_start = (6 + lh + (ec - bc + 1)) * 4
        wtab = [raw[w_start + 4 * i: w_start + 4 * i + 4] for i in range(nw)]
        for c in range(bc, ec + 1):
            ci = ci_start + 4 * (c - bc)
            wi = raw[ci]                  # width index (byte 0 of char_info)
            widths[c] = _scale(wtab[wi], z) if wi else 0
    _tfm_cache[key] = widths
    return widths


# XDV native-font flag bits (xetex.web make_font_def / XeTeX_ext.c)
XDV_FLAG_VERTICAL = 0x0100
XDV_FLAG_COLORED  = 0x0200
XDV_FLAG_EXTEND   = 0x1000
XDV_FLAG_SLANT    = 0x2000
XDV_FLAG_EMBOLDEN = 0x4000


class Reader:
    def __init__(self, data):
        self.d = data
        self.p = 0

    def eof(self):
        return self.p >= len(self.d)

    def u1(self):
        v = self.d[self.p]; self.p += 1; return v

    def _n(self, n, signed):
        v = int.from_bytes(self.d[self.p:self.p + n], "big", signed=signed)
        self.p += n
        return v

    def u(self, n):  return self._n(n, False)
    def s(self, n):  return self._n(n, True)

    def bytes(self, n):
        b = self.d[self.p:self.p + n]; self.p += n; return b


def parse(data, out):
    r = Reader(data)
    # --- preamble ---
    if r.u1() != 247:
        raise SystemExit("not a DVI/XDV file (no pre)")
    r.u1()            # id byte (XDV=7, DVI=2)
    r.u(4); r.u(4); r.u(4)   # num, den, mag
    k = r.u1()
    r.bytes(k)        # comment

    h = v = 0
    w = x = y = z = 0          # DVI running registers
    stack = []
    cur_font = -1
    fonts = {}                 # font_num -> ('N'|'C')
    page_index = -1
    count0 = 0
    pw = ph = 0
    in_post = False
    tfm_meta = {}                  # font_num -> (name, scaled_size_sp) for TFM fonts
    tfm_unresolved = [0]           # set_char ops whose .tfm we could not read

    def char_width(c):
        m = tfm_meta.get(cur_font)
        if not m:
            tfm_unresolved[0] += 1
            return 0
        w = load_tfm(m[0], m[1]).get(c)
        if w is None:
            tfm_unresolved[0] += 1
            return 0
        return w

    while not r.eof():
        op = r.u1()
        if op <= 127:                      # set_char_0..127
            out.append("G %d %d %d %d C" % (cur_font, op, h, v)); h += char_width(op)
        elif op == 128: c = r.u(1); out.append("G %d %d %d %d C" % (cur_font, c, h, v)); h += char_width(c)
        elif op == 129: c = r.u(2); out.append("G %d %d %d %d C" % (cur_font, c, h, v)); h += char_width(c)
        elif op == 130: c = r.u(3); out.append("G %d %d %d %d C" % (cur_font, c, h, v)); h += char_width(c)
        elif op == 131: c = r.u(4); out.append("G %d %d %d %d C" % (cur_font, c, h, v)); h += char_width(c)
        elif op == 132:                    # set_rule a[4] b[4] (h up, w right) + advance
            a = r.s(4); b = r.s(4)
            out.append("R %d %d %d %d" % (h, v - a, b, a)); h += b
        elif op in (133, 134, 135, 136):   # put1..4 (typeset char, NO advance)
            c = r.u(op - 132); out.append("G %d %d %d %d C" % (cur_font, c, h, v))
        elif op == 137:                    # put_rule a[4] b[4], no advance
            a = r.s(4); b = r.s(4)
            out.append("R %d %d %d %d" % (h, v - a, b, a))
        elif op == 138:                    # nop
            pass
        elif op == 139:                    # bop c0..c9[4] p[4]
            counts = [r.s(4) for _ in range(10)]; r.s(4)
            page_index += 1; count0 = counts[0]
            h = v = w = x = y = z = 0; stack = []
            out.append("P %d %d %d %d" % (page_index, count0, pw, ph))
        elif op == 140:                    # eop
            out.append("E %d" % page_index)
        elif op == 141:                    # push
            stack.append((h, v, w, x, y, z))
        elif op == 142:                    # pop
            h, v, w, x, y, z = stack.pop()
        elif 143 <= op <= 146:             # right1..4
            h += r.s(op - 142)
        elif op == 147: h += w             # w0
        elif 148 <= op <= 151: w = r.s(op - 147); h += w   # w1..4
        elif op == 152: h += x             # x0
        elif 153 <= op <= 156: x = r.s(op - 152); h += x   # x1..4
        elif 157 <= op <= 160:             # down1..4
            v += r.s(op - 156)
        elif op == 161: v += y             # y0
        elif 162 <= op <= 165: y = r.s(op - 161); v += y   # y1..4
        elif op == 166: v += z             # z0
        elif 167 <= op <= 170: z = r.s(op - 166); v += z   # z1..4
        elif 171 <= op <= 234:             # fnt_num_0..63
            cur_font = op - 171
        elif 235 <= op <= 238:             # fnt1..4
            cur_font = r.u(op - 234)
        elif 239 <= op <= 242:             # xxx1..4 (special)
            klen = r.u(op - 238); r.bytes(klen)
        elif 243 <= op <= 246:             # fnt_def1..4 (TFM): k c[4] s[4] d[4] a l n[a+l]
            fnum = r.u(op - 242)
            r.u(4)            # checksum
            ssize = r.u(4)    # scaled size (sp) -> z for width scaling
            r.u(4)            # design size
            a = r.u1(); l = r.u1()
            name = r.bytes(a + l)
            nm = name.decode('latin1')
            fonts[fnum] = 'C'
            tfm_meta[fnum] = (nm, ssize)
            out.append("F %d %d %s" % (fnum, ssize, nm))
        elif op == 247:                    # pre (shouldn't recur)
            r.u1(); r.u(4); r.u(4); r.u(4); k = r.u1(); r.bytes(k)
        elif op == 248:                    # post -> stop (postamble has no glyphs)
            in_post = True
            break
        elif op == 249:                    # post_post
            break
        elif op == 252:                    # define_native_font
            fnum = r.u(4)
            size = r.u(4)                  # scaled size in sp
            flags = r.u(2)
            l = r.u1()
            name = r.bytes(l)
            r.u(4)                          # face index
            if flags & XDV_FLAG_COLORED:   r.u(4)
            if flags & XDV_FLAG_EXTEND:    r.u(4)
            if flags & XDV_FLAG_SLANT:     r.u(4)
            if flags & XDV_FLAG_EMBOLDEN:  r.u(4)
            fonts[fnum] = 'N'
            out.append("F %d %d %s" % (fnum, size, name.decode('utf-8', 'replace')))
        elif op == 253:                    # set_glyphs w[4] k[2] xy[8k] g[2k]
            width = r.s(4)
            kk = r.u(2)
            xs = []; ys = []
            for _ in range(kk):
                xs.append(r.s(4)); ys.append(r.s(4))
            for i in range(kk):
                g = r.u(2)
                out.append("G %d %d %d %d N" % (cur_font, g, h + xs[i], v + ys[i]))
            # The engine does `cur_h += width(p); dvi_h := cur_h` with NO byte
            # emitted, so the next `right` delta is measured from h+width. Advance
            # h to stay in sync (width is 0 for vlist-assembled glyphs).
            h += width
        elif op == 254:                    # set_text_and_glyphs l[2] t[2l] then set_glyphs body
            l = r.u(2)
            r.bytes(2 * l)                  # UTF16 text (ignored; glyphs are authoritative)
            width = r.s(4)
            kk = r.u(2)
            xs = []; ys = []
            for _ in range(kk):
                xs.append(r.s(4)); ys.append(r.s(4))
            for i in range(kk):
                g = r.u(2)
                out.append("G %d %d %d %d N" % (cur_font, g, h + xs[i], v + ys[i]))
            h += width
        else:
            raise SystemExit("unhandled opcode %d at byte %d" % (op, r.p - 1))
    if tfm_unresolved[0]:
        sys.stderr.write("xdv_parse: WARNING %d set_char op(s) with unresolved TFM "
                         "width; h may desync after them\n" % tfm_unresolved[0])
    return out


def main():
    if len(sys.argv) < 2:
        sys.exit("usage: xdv_parse.py file.xdv [out.txt]")
    with open(sys.argv[1], "rb") as f:
        data = f.read()
    out = []
    parse(data, out)
    text = "\n".join(out) + "\n"
    if len(sys.argv) > 2:
        with open(sys.argv[2], "w") as f:
            f.write(text)
    else:
        sys.stdout.write(text)


if __name__ == "__main__":
    main()
