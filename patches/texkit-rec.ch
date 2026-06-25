% texkit-rec.ch -- Layer-2 shipout hooks: drive the TeXkit draw seam from the
% engine's ship_out / hlist_out (Phase 4, "texkit-rec").  These hooks call the
% C shim (src/core/texkit_rec_shim.c -> texkit_bridge_* -> the host draw seam),
% so a typeset page emits begin_page / declare_font / emit_node / end_page.
%
% STATUS.  The hook SEMANTICS are verified end-to-end: with these calls inserted
% into the generated engine, patches/spikes/abi/test_realdraw renders a real
% cmr10 document as 30 glyph nodes spelling "Hello, real XeTeX with cmr10
% fonts!", with real coordinates and the real font name, and the .xdv byte
% stream is unchanged (the hooks only ADD calls).  This WEB change file is the
% canonical/upstream form; until it is run through the web2c regen (tie ->
% tangle -> web2c), the spike applies the equivalent generated-C patch
% (patches/spikes/abi/texkit-rec-xetex0.patch), which is what the proof above
% builds.  To bake this in:
%   1. add texkit-rec.ch to xetex_ch_srcs AFTER xetex.ch + $(xetex_post_ch_synctex),
%      BEFORE char-warning-xetex.ch (Makefile.in xetex_ch_srcs);
%   2. cd build-tl/texk/web2c && make xetex-final.ch && make xetex.p &&
%      rm -f xetex0.c xetexd.h xetexcoerce.h xetex-web2c && make xetex-web2c;
%   3. grep tkrec_emit_glyph xetex0.c  (hooks landed) && grep s_tk_text xetexd.h
%      (de-globalization intact); rebuild + re-run test_realdraw.
%
% The C shim prototypes are provided to the generated engine as extern C decls
% (the bring-up patch injects them after #include "xetexd.h"; for the regen
% build they may equivalently live in a TeXkit header pulled by cpascal.h).
%
%   int  tkrec_begin_page (int page_index, int count0, int wsp, int hsp);
%   int  tkrec_end_page   (int page_index, int count0, int wsp, int hsp);
%   int  tkrec_emit_glyph (int font_id, int at_size, unsigned glyph_id,
%                          int x, int y, int w, int h, int d);
%   void tkrec_declare_font(int font_id);

@ Hook 1+2: begin/end page in |ship_out|.  |begin_page| fires once the page
dimensions (|cur_page_width|/|cur_page_height|) are computed, with |total_pages|
still the 0-based ordinal and |count(0)| the conventional page number;
|end_page| fires after the |eop| is written, before |total_pages| is bumped.

@x ship_out: page dispatch (xetex.web, after `cur_v:=height(p)+v_offset`)
cur_v:=height(p)+v_offset;
temp_ptr:=p;
if type(p)=vlist_node then vlist_out@+else hlist_out;
@y
cur_v:=height(p)+v_offset;
do_nothing; { TeXkit: begin-page hook }
tkrec_begin_page(total_pages, count(0), cur_page_width, cur_page_height);
temp_ptr:=p;
if type(p)=vlist_node then vlist_out@+else hlist_out;
@z

@x ship_out: end of page (the `incr(total_pages)` after `dvi_out(eop)`)
dvi_out(eop); incr(total_pages); cur_s:=-1;
@y
dvi_out(eop);
tkrec_end_page(total_pages, count(0), cur_page_width, cur_page_height);
incr(total_pages); cur_s:=-1;
@z

@ Hook 3+4: declare font on first DVI use, and emit a glyph node for each char,
in |hlist_out|'s character loop.  The glyph origin is |cur_h|/|cur_v| BEFORE the
advance is added; the advance/width is the standard char metric.

@x hlist_out: char loop -- declare font + emit glyph
if not font_used[f] then
  begin dvi_font_def(f); font_used[f]:=true;
  end;
@y
if not font_used[f] then
  begin dvi_font_def(f); font_used[f]:=true;
  tkrec_declare_font(f); { TeXkit: declare on first use }
  end;
@z

@x hlist_out: char loop -- emit glyph node before advancing cur_h
cur_h:=cur_h+char_width(f)(char_info(f)(c));
@y
tkrec_emit_glyph(f, font_size[f], c, cur_h, cur_v,
  char_width(f)(char_info(f)(c)), 0, 0); { TeXkit: emit glyph node }
cur_h:=cur_h+char_width(f)(char_info(f)(c));
@z
