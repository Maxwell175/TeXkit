/* tkrec_noop.c - no-op draw-seam hooks for harnesses that link the hooked
 * engine (xetex0.c references tkrec_*) but do NOT use the draw seam (the
 * reentrancy spike). The real implementations live in src/core/texkit_rec_shim.c
 * and are linked instead by the ABI/draw tests. Keeping these as weak-equivalent
 * no-ops lets the bare engine link without pulling in the bridge/core. */
int  tkrec_begin_page(int a, int b, int c, int d);
int  tkrec_end_page  (int a, int b, int c, int d);
int  tkrec_emit_glyph(int a, int b, unsigned c, int d, int e, int f, int g, int h);
void tkrec_declare_font(int a);
void tkrec_emit_native(int a, int b, int c);
void tkrec_emit_rule(int a, int b, int c, int d);

int  tkrec_begin_page(int a, int b, int c, int d) {
    (void)a; (void)b; (void)c; (void)d; return 0;
}
int  tkrec_end_page(int a, int b, int c, int d) {
    (void)a; (void)b; (void)c; (void)d; return 0;
}
int  tkrec_emit_glyph(int a, int b, unsigned c, int d, int e, int f, int g, int h) {
    (void)a; (void)b; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h; return 0;
}
void tkrec_declare_font(int a) { (void)a; }
void tkrec_emit_native(int a, int b, int c) { (void)a; (void)b; (void)c; }
void tkrec_emit_rule(int a, int b, int c, int d) { (void)a; (void)b; (void)c; (void)d; }
