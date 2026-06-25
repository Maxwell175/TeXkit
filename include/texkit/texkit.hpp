#ifndef TEXKIT_HPP
#define TEXKIT_HPP
/* texkit.hpp - optional idiomatic C++17 facade over the Layer-3 C ABI.
 * Header-only; depends ONLY on the public C headers (never on the internal
 * engine definition). Two layers of sugar, both opt-in, both zero-policy:
 *
 *   LOW-LEVEL ADAPTERS (subclass style, original):
 *     - texkit::Engine     : RAII, move-only owner of a texkit_engine.
 *     - texkit::DrawBackend: abstract base adapted to texkit_draw_hooks.
 *     - texkit::LogSink    : abstract base adapted to texkit_log_sink.
 *     - texkit::Error      : exception carrying a texkit_status + message.
 *
 *   FLUENT / LAMBDA-FIRST LAYER (no subclassing required):
 *     - texkit::Engine::builder() -> texkit::Builder : chain .onPage/.onNode/
 *       .onLog/.command(...) lambdas, .io(...)/.memoryFiles(...), .build().
 *     - texkit::RunOptions   : fluent run config that owns its strings
 *       (no texkit_bytes / reinterpret_cast at the call site).
 *     - value-view payloads (Node/Glyph/Page/Diag/FontRef/Locus) + Sp scaled
 *       points, so callbacks see typed C++ values, not raw C structs.
 *     - Result<T>            : exception-free OR throw-on-demand error handling.
 *     - MemoryFiles/PosixFiles (in texkit_ext_std.hpp, auto-included when the
 *       Layer-4 texkit_std.h is present): RAII in-memory / disk providers.
 *
 * The C ABI remains fully usable on its own; this is sugar, not policy.
 *
 * LIFETIME MODEL (the crux). The engine COPIES seam tables at create but each
 * table's userdata must OUTLIVE the engine (texkit_engine.h), and a stateful
 * Layer-4 provider must be freed AFTER the engine (texkit_std.h). Both rules
 * point the same way: every host object the engine can call back into is
 * destroyed strictly AFTER texkit_destroy. A Builder-built Engine therefore
 * owns a heap-pinned detail::State holding ALL callback storage and any
 * providers; its destructor runs texkit_destroy FIRST. Because State lives
 * behind a unique_ptr, moving an Engine never relocates the callback storage,
 * so the userdata pointers the C side captured stay valid across a move. */
#include "texkit/texkit_engine.h"

#include <cmath>        // std::llround
#include <cstdint>
#include <cstring>      // std::memset, std::memcpy
#include <deque>        // command bundle: element addresses stable across push_back
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace texkit {

using Status = texkit_status;

inline bool ok(Status s) noexcept { return texkit_status_is_ok(s); }
inline const char *name(Status s) noexcept { return texkit_status_name(s); }

/* Exception thrown by the throwing helpers (create/run `*_or_throw`, Result
 * `.value()`). The non-throwing methods return Status / Result so a host can
 * stay exception-free. */
class Error : public std::runtime_error {
public:
    explicit Error(Status s, std::string what)
        : std::runtime_error(std::move(what)), status_(s) {}
    Status status() const noexcept { return status_; }
private:
    Status status_;
};

/* =====================================================================
 * LOW-LEVEL SUBCLASS ADAPTERS (original API - kept verbatim)
 * ===================================================================== */

/* ---- DrawBackend: override the page/node callbacks; install() yields a
 * texkit_draw_hooks whose userdata is `this`. Lifetime: the backend must
 * outlive the engine it is installed on (the engine copies the table, not the
 * object). ---- */
class DrawBackend {
public:
    virtual ~DrawBackend() = default;
    virtual texkit_draw_flow beginPage(const texkit_page_info &) { return TEXKIT_DRAW_CONTINUE; }
    virtual texkit_draw_flow emitNode(const texkit_draw_node &)  { return TEXKIT_DRAW_CONTINUE; }
    virtual texkit_draw_flow endPage(const texkit_page_info &)   { return TEXKIT_DRAW_CONTINUE; }
    virtual void declareFont(const texkit_font_ref &, const char * /*ps*/, std::size_t /*n*/) {}

    texkit_draw_hooks hooks() noexcept {
        texkit_draw_hooks h;
        std::memset(&h, 0, sizeof(h));
        h.struct_size    = sizeof(h);
        h.struct_version = TEXKIT_VERSION;
        h.userdata       = this;
        h.begin_page     = &DrawBackend::cBegin;
        h.emit_node      = &DrawBackend::cEmit;
        h.end_page       = &DrawBackend::cEnd;
        h.declare_font   = &DrawBackend::cDeclare;
        return h;
    }
private:
    /* TEXKIT_CALL on every trampoline so its calling convention matches the
     * fnptr field (TEXKIT_FNPTR injects TEXKIT_CALL) regardless of the host
     * compiler's default convention (e.g. MSVC /Gz /Gr /Gv). */
    static texkit_draw_flow TEXKIT_CALL cBegin(void *u, const texkit_page_info *p) {
        return static_cast<DrawBackend *>(u)->beginPage(*p);
    }
    static texkit_draw_flow TEXKIT_CALL cEmit(void *u, const texkit_draw_node *n) {
        return static_cast<DrawBackend *>(u)->emitNode(*n);
    }
    static texkit_draw_flow TEXKIT_CALL cEnd(void *u, const texkit_page_info *p) {
        return static_cast<DrawBackend *>(u)->endPage(*p);
    }
    static void TEXKIT_CALL cDeclare(void *u, const texkit_font_ref *f, const char *ps, std::size_t n) {
        static_cast<DrawBackend *>(u)->declareFont(*f, ps, n);
    }
};

/* ---- LogSink: override emit()/prompt(); sink() yields a texkit_log_sink. ---- */
class LogSink {
public:
    virtual ~LogSink() = default;
    virtual void emit(const texkit_diag &) {}
    virtual texkit_error_action prompt(const texkit_diag &) { return TEXKIT_ERR_ACTION_CONTINUE; }

    texkit_log_sink sink() noexcept {
        texkit_log_sink s;
        std::memset(&s, 0, sizeof(s));
        s.struct_size    = sizeof(s);
        s.struct_version = TEXKIT_VERSION;
        s.userdata       = this;
        s.emit           = &LogSink::cEmit;
        s.prompt         = &LogSink::cPrompt;
        return s;
    }
private:
    static void TEXKIT_CALL cEmit(void *u, const texkit_diag *e) {
        static_cast<LogSink *>(u)->emit(*e);
    }
    static texkit_error_action TEXKIT_CALL cPrompt(void *u, const texkit_diag *e) {
        return static_cast<LogSink *>(u)->prompt(*e);
    }
};

/* =====================================================================
 * ENUM MIRRORS (scoped, int32-backed to match the pinned C enums). Each
 * enumerator is written literally and static_assert'd against its C macro
 * below, so a future minor-version enumerator drift is caught at compile time.
 * Scoped enums already provide built-in relational/equality comparison, so
 * e.g. `sev >= Severity::Warning` works without operator overloads.
 * ===================================================================== */

enum class NodeKind    : std::int32_t { Other=0, HList=1, VList=2, Rule=3, Glyph=4, Text=5,
                                        Glue=6, Kern=7, Leaders=8, Special=9, Image=10 };
enum class Severity    : std::int32_t { Trace=0, Info=1, Warning=2, Error=3, Fatal=4 };
enum class Category    : std::int32_t { General=0, File=1, Font=2, Typeset=3, Macro=4,
                                        Ref=5, Page=6, Capacity=7, Stats=8 };
enum class Interaction : std::int32_t { Batch=0, Nonstop=1, Scroll=2, Errorstop=3 };
enum class DrawFlow    : std::int32_t { Continue=0, Abort=1 };
enum class ErrorAction : std::int32_t { Continue=0, Proceed=1, Quit=2 };
enum class Kind        : std::int32_t { Tex=0, Format=1, Tfm=2, Ofm=3, Encoding=4, FontFile=5,
                                        Vf=6, Map=7, Cmap=8, Bib=9, Bst=10, Cnf=11, ProgramData=12,
                                        Log=13, WriteStream=14, Terminal=15, Other=255 };
enum class ShellKind    : std::int32_t { Write18=0, PipeIn=1 };
enum class ShellVerdict : std::int32_t { Deny=0, Allow=1 };

static_assert(static_cast<std::int32_t>(NodeKind::Text)   == TEXKIT_NODE_TEXT,   "NodeKind drift");
static_assert(static_cast<std::int32_t>(NodeKind::Glyph)  == TEXKIT_NODE_GLYPH,  "NodeKind drift");
static_assert(static_cast<std::int32_t>(NodeKind::Image)  == TEXKIT_NODE_IMAGE,  "NodeKind drift");
static_assert(static_cast<std::int32_t>(Severity::Warning)== TEXKIT_SEV_WARNING, "Severity drift");
static_assert(static_cast<std::int32_t>(Severity::Fatal)  == TEXKIT_SEV_FATAL,   "Severity drift");
static_assert(static_cast<std::int32_t>(Category::Capacity)== TEXKIT_CAT_CAPACITY,"Category drift");
static_assert(static_cast<std::int32_t>(Interaction::Errorstop)== TEXKIT_INTERACTION_ERRORSTOP, "Interaction drift");
static_assert(static_cast<std::int32_t>(DrawFlow::Abort)  == TEXKIT_DRAW_ABORT,  "DrawFlow drift");
static_assert(static_cast<std::int32_t>(ErrorAction::Quit)== TEXKIT_ERR_ACTION_QUIT, "ErrorAction drift");
static_assert(static_cast<std::int32_t>(Kind::Terminal)   == TEXKIT_KIND_TERMINAL, "Kind drift");
static_assert(static_cast<std::int32_t>(Kind::Other)      == TEXKIT_KIND_OTHER,  "Kind drift");
static_assert(static_cast<std::int32_t>(ShellKind::PipeIn)== TEXKIT_SHELL_PIPE_IN, "ShellKind drift");
static_assert(static_cast<std::int32_t>(ShellVerdict::Allow)== TEXKIT_SHELL_ALLOW, "ShellVerdict drift");

/* =====================================================================
 * Sp - scaled-point value type. 1pt == 65536sp. The ONE narrowing site
 * (fromPt) is quarantined here so callback code never casts.
 * ===================================================================== */
class Sp {
public:
    constexpr Sp() noexcept = default;
    constexpr explicit Sp(texkit_sp raw) noexcept : raw_(raw) {}
    constexpr texkit_sp raw() const noexcept { return raw_; }
    constexpr double pt() const noexcept {
        return static_cast<double>(raw_) / static_cast<double>(TEXKIT_SP_PER_PT);
    }
    static Sp fromPt(double pt) noexcept {
        return Sp(static_cast<texkit_sp>(
            std::llround(pt * static_cast<double>(TEXKIT_SP_PER_PT))));
    }
    constexpr Sp operator+(Sp o) const noexcept { return Sp(static_cast<texkit_sp>(raw_ + o.raw_)); }
    constexpr Sp operator-(Sp o) const noexcept { return Sp(static_cast<texkit_sp>(raw_ - o.raw_)); }
    constexpr bool operator==(Sp o) const noexcept { return raw_ == o.raw_; }
    constexpr bool operator!=(Sp o) const noexcept { return raw_ != o.raw_; }
    constexpr bool operator< (Sp o) const noexcept { return raw_ <  o.raw_; }
private:
    texkit_sp raw_ = 0;
};

/* =====================================================================
 * VALUE-VIEW PAYLOADS. Each is a single non-owning pointer over a borrowed C
 * struct; valid ONLY for the duration of the callback (copy what you keep).
 * Every view exposes .raw() as an escape hatch back to the C struct.
 * ===================================================================== */

class Glyph {
public:
    explicit Glyph(const texkit_glyph &g) noexcept : g_(&g) {}
    std::uint32_t id()      const noexcept { return g_->glyph_id; }   /* font-internal index, NOT codepoint */
    Sp            xOffset() const noexcept { return Sp(g_->x_offset); }
    Sp            yOffset() const noexcept { return Sp(g_->y_offset); } /* down positive */
    Sp            advance() const noexcept { return Sp(g_->advance); }
    const texkit_glyph &raw() const noexcept { return *g_; }
private:
    const texkit_glyph *g_;
};

/* count+pointer glyph array -> range-for / indexable view. */
class GlyphRange {
public:
    GlyphRange(const texkit_glyph *p, std::uint32_t n) noexcept : p_(p), n_(n) {}
    class iterator {
    public:
        using value_type        = Glyph;
        using difference_type    = std::ptrdiff_t;
        using iterator_category = std::forward_iterator_tag;
        using reference          = Glyph;
        using pointer            = void;
        explicit iterator(const texkit_glyph *p) noexcept : p_(p) {}
        Glyph     operator*()  const noexcept { return Glyph(*p_); }
        iterator &operator++() noexcept { ++p_; return *this; }
        iterator  operator++(int) noexcept { iterator t = *this; ++p_; return t; }
        bool operator==(const iterator &o) const noexcept { return p_ == o.p_; }
        bool operator!=(const iterator &o) const noexcept { return p_ != o.p_; }
    private:
        const texkit_glyph *p_;
    };
    iterator    begin() const noexcept { return iterator(p_); }
    iterator    end()   const noexcept { return iterator(p_ + n_); }
    std::size_t size()  const noexcept { return static_cast<std::size_t>(n_); }
    bool        empty() const noexcept { return n_ == 0; }
    Glyph operator[](std::size_t i) const noexcept { return Glyph(p_[i]); }
private:
    const texkit_glyph *p_;
    std::uint32_t       n_;
};

class FontRef {
public:
    explicit FontRef(const texkit_font_ref &f) noexcept : f_(&f) {}
    std::int32_t id()     const noexcept { return f_->font_id; }   /* dense; usable as a host array index */
    Sp           atSize() const noexcept { return Sp(f_->at_size); }
    const texkit_font_ref &raw() const noexcept { return *f_; }
private:
    const texkit_font_ref *f_;
};

class Node {
public:
    explicit Node(const texkit_draw_node &n) noexcept : n_(&n) {}
    NodeKind kind()    const noexcept { return static_cast<NodeKind>(n_->kind); }
    bool     isText()  const noexcept { return n_->kind == TEXKIT_NODE_TEXT; }
    bool     isGlyph() const noexcept { return n_->kind == TEXKIT_NODE_GLYPH; }
    Sp x() const noexcept { return Sp(n_->x); }   Sp y() const noexcept { return Sp(n_->y); }
    Sp w() const noexcept { return Sp(n_->w); }   Sp h() const noexcept { return Sp(n_->h); }
    Sp d() const noexcept { return Sp(n_->d); }
    texkit_tag    tag()    const noexcept { return n_->tag; }       /* 0 == TEXKIT_TAG_NONE */
    std::uint32_t tagId()  const noexcept { return n_->tag_id; }
    bool          tagged() const noexcept { return n_->tag != TEXKIT_TAG_NONE; }
    FontRef       font()   const noexcept { return FontRef(n_->font); }   /* GLYPH/TEXT */
    GlyphRange    glyphs() const noexcept { return GlyphRange(n_->glyphs, n_->glyph_count); }
    /* SPECIAL/IMAGE: the \special text or image filename. There is NO ABI
     * field for a decoded Unicode string of a TEXT run, so this view does not
     * invent one - walk glyphs() for a TEXT/GLYPH run. */
    std::string_view text() const noexcept {
        return n_->text ? std::string_view(n_->text, static_cast<std::size_t>(n_->text_len))
                        : std::string_view{};
    }
    const texkit_draw_node &raw() const noexcept { return *n_; }
private:
    const texkit_draw_node *n_;
};

class Page {
public:
    explicit Page(const texkit_page_info &p) noexcept : p_(&p) {}
    std::uint32_t index()  const noexcept { return p_->page_index; }  /* 0-based shipout ordinal */
    std::int32_t  count0() const noexcept { return p_->tex_count0; }  /* TeX \count0 */
    Sp width()  const noexcept { return Sp(p_->page_width); }
    Sp height() const noexcept { return Sp(p_->page_height); }
    const texkit_page_info &raw() const noexcept { return *p_; }
private:
    const texkit_page_info *p_;
};

class Locus {
public:
    explicit Locus(const texkit_source_locus &l) noexcept : l_(&l) {}
    std::string_view name() const noexcept {
        return l_->name ? std::string_view(l_->name, l_->name_len) : std::string_view{};
    }
    std::int32_t line()   const noexcept { return l_->line; }    /* 0 == unknown */
    std::int32_t column() const noexcept { return l_->column; }
    const texkit_source_locus &raw() const noexcept { return *l_; }
private:
    const texkit_source_locus *l_;
};

/* tex_help paragraphs (NUL-terminated lines) -> string_view range. */
class HelpRange {
public:
    HelpRange(const char *const *p, std::size_t n) noexcept : p_(p), n_(n) {}
    class iterator {
    public:
        using value_type        = std::string_view;
        using difference_type    = std::ptrdiff_t;
        using iterator_category = std::forward_iterator_tag;
        using reference          = std::string_view;
        using pointer            = void;
        explicit iterator(const char *const *p) noexcept : p_(p) {}
        std::string_view operator*() const noexcept {
            return *p_ ? std::string_view(*p_) : std::string_view{};
        }
        iterator &operator++() noexcept { ++p_; return *this; }
        bool operator==(const iterator &o) const noexcept { return p_ == o.p_; }
        bool operator!=(const iterator &o) const noexcept { return p_ != o.p_; }
    private:
        const char *const *p_;
    };
    iterator    begin() const noexcept { return iterator(p_); }
    iterator    end()   const noexcept { return iterator(p_ + n_); }
    std::size_t size()  const noexcept { return n_; }
    bool        empty() const noexcept { return n_ == 0; }
private:
    const char *const *p_;
    std::size_t        n_;
};

class Diag {
public:
    explicit Diag(const texkit_diag &d) noexcept : d_(&d) {}
    Severity severity() const noexcept { return static_cast<Severity>(d_->severity); }
    Category category() const noexcept { return static_cast<Category>(d_->category); }
    /* length-counted UTF-8; NOT guaranteed NUL-terminated (use .size()). */
    std::string_view message() const noexcept {
        return d_->message ? std::string_view(d_->message, d_->message_len) : std::string_view{};
    }
    std::optional<Locus> locus() const noexcept {
        return d_->locus ? std::optional<Locus>(Locus(*d_->locus)) : std::nullopt;
    }
    HelpRange help() const noexcept { return HelpRange(d_->tex_help, d_->tex_help_count); }
    const texkit_diag &raw() const noexcept { return *d_; }
private:
    const texkit_diag *d_;
};

/* All views are exactly one pointer and trivially copyable. */
static_assert(sizeof(Node)    == sizeof(void *) && std::is_trivially_copyable<Node>::value,    "Node view");
static_assert(sizeof(Page)    == sizeof(void *) && std::is_trivially_copyable<Page>::value,    "Page view");
static_assert(sizeof(Diag)    == sizeof(void *) && std::is_trivially_copyable<Diag>::value,    "Diag view");
static_assert(sizeof(Glyph)   == sizeof(void *) && std::is_trivially_copyable<Glyph>::value,   "Glyph view");
static_assert(sizeof(FontRef) == sizeof(void *) && std::is_trivially_copyable<FontRef>::value, "FontRef view");
static_assert(sizeof(Locus)   == sizeof(void *) && std::is_trivially_copyable<Locus>::value,   "Locus view");

/* =====================================================================
 * ErrorInfo - an owning snapshot of a rich texkit_error, decoupled from the
 * two different C ownership rules (create's out-param must be freed;
 * last_error must NOT). The boundary snapshots eagerly, then applies the
 * correct disposal, so the host only ever sees this value type.
 * ===================================================================== */
class ErrorInfo {
public:
    ErrorInfo() = default;
    Status             status()         const noexcept { return status_; }
    texkit_seam        seam()           const noexcept { return seam_; }
    const std::string &message()        const noexcept { return message_; }
    std::int64_t       hostCode()       const noexcept { return host_code_; }
    std::uint32_t      hostCodeDomain() const noexcept { return host_code_domain_; }
    const std::string &resource()       const noexcept { return resource_; }
    std::uint32_t      texLine()        const noexcept { return tex_line_; }
    const char        *statusName()     const noexcept { return texkit_status_name(status_); }

    /* Deep-copy from a borrowed texkit_error (NULL -> fallback status only). */
    static ErrorInfo snapshot(const texkit_error *e, Status fallback) noexcept;
private:
    Status        status_           = TEXKIT_ERR_UNKNOWN;
    texkit_seam   seam_             = TEXKIT_SEAM_NONE;
    std::string   message_;
    std::int64_t  host_code_        = 0;
    std::uint32_t host_code_domain_ = 0;
    std::string   resource_;
    std::uint32_t tex_line_         = 0;
};

/* =====================================================================
 * Result<T> / Result<void> - dual-mode: query ok()/status()/error() to stay
 * exception-free, or call .value() to throw texkit::Error on demand.
 * ===================================================================== */
template <class T>
class [[nodiscard]] Result {
public:
    Result(T v) : value_(std::move(v)) {}
    Result(ErrorInfo e) : error_(std::move(e)) {}
    bool ok() const noexcept { return value_.has_value(); }
    explicit operator bool() const noexcept { return ok(); }
    Status status() const noexcept { return value_ ? TEXKIT_OK : error_.status(); }
    const ErrorInfo &error() const noexcept { return error_; }   /* precondition: !ok() */
    T       &value() &       { ensure(); return *value_; }
    T      &&value() &&      { ensure(); return std::move(*value_); }
    const T &value() const & { ensure(); return *value_; }
    template <class U> T value_or(U &&fb) const & {
        return value_ ? *value_ : static_cast<T>(std::forward<U>(fb));
    }
private:
    void ensure() const { if (!value_) throw Error(error_.status(), error_.message()); }
    std::optional<T> value_;
    ErrorInfo        error_;
};

template <>
class [[nodiscard]] Result<void> {
public:
    Result() = default;
    Result(ErrorInfo e) : ok_(false), error_(std::move(e)) {}
    bool ok() const noexcept { return ok_; }
    explicit operator bool() const noexcept { return ok_; }
    Status status() const noexcept { return ok_ ? TEXKIT_OK : error_.status(); }
    const ErrorInfo &error() const noexcept { return error_; }
    void value() const { if (!ok_) throw Error(error_.status(), error_.message()); }
private:
    bool      ok_ = true;
    ErrorInfo error_;
};

/* =====================================================================
 * CmdContext - the in-handler API a command lambda receives. Wraps the live
 * texkit_cmd_context; valid only for the duration of the handler call.
 * ===================================================================== */
class CmdContext {
public:
    explicit CmdContext(texkit_cmd_context *cc) noexcept : cc_(cc) {}
    Status setTag(texkit_tag tag, std::uint32_t tagId) noexcept {
        return texkit_cmd_set_tag(cc_, tag, tagId);
    }
    Status getTag(texkit_tag &tag, std::uint32_t &tagId) noexcept {
        return texkit_cmd_get_tag(cc_, &tag, &tagId);
    }
    Status emitMarker(texkit_tag tag, std::uint32_t tagId) noexcept {
        return texkit_cmd_emit_marker(cc_, tag, tagId);
    }
    /* Scan one integer following the primitive. The Result holds
     * TEXKIT_ERR_INVALID_STATE if no integer is present. */
    Result<std::int32_t> scanInt() noexcept {
        std::int32_t out = 0;
        Status s = texkit_cmd_scan_int(cc_, &out);
        if (!texkit_status_is_ok(s)) return ErrorInfo::snapshot(nullptr, s);
        return Result<std::int32_t>(out);
    }
    texkit_cmd_context *raw() const noexcept { return cc_; }
private:
    texkit_cmd_context *cc_;
};

/* =====================================================================
 * RunOptions - fluent run config that OWNS its strings, so the borrowed
 * texkit_bytes the C ABI wants are materialized over this object on demand
 * (call-lifetime). No reinterpret_cast / .len bookkeeping at the call site.
 * ===================================================================== */
class RunOptions {
public:
    RunOptions &format(std::string s)    { format_ = std::move(s); return *this; }  /* "" => virgin/initex */
    RunOptions &input(std::string s)     { input_  = std::move(s); return *this; }
    RunOptions &jobName(std::string s)   { job_    = std::move(s); return *this; }
    RunOptions &firstLine(std::string s) { first_  = std::move(s); return *this; }
    RunOptions &interaction(Interaction i) noexcept { inter_ = i; return *this; }
    RunOptions &batch()     noexcept { inter_ = Interaction::Batch;     return *this; }
    RunOptions &nonstop()   noexcept { inter_ = Interaction::Nonstop;   return *this; }
    RunOptions &scroll()    noexcept { inter_ = Interaction::Scroll;    return *this; }
    RunOptions &errorstop() noexcept { inter_ = Interaction::Errorstop; return *this; }
    /* Materialize a texkit_run_options whose byte views borrow THIS object's
     * strings (valid as long as this RunOptions is alive). */
    texkit_run_options c_options() const noexcept;   /* body below (needs detail::as_bytes) */
private:
    std::string format_, input_, job_, first_;
    Interaction inter_ = Interaction::Nonstop;
};

/* =====================================================================
 * INTERNALS - callback bundle, trampolines, the heap-pinned State, the
 * provider interface. Not part of the host-facing surface.
 * ===================================================================== */
namespace detail {

/* Type-erased owned Layer-4 provider held by a Builder-built Engine. A
 * NON-virtual record (a heap object + a plain function-pointer deleter + a
 * kind tag) so the CORE header never gains a vtable that would force the
 * concrete MemoryFiles/PosixFiles machinery (and their texkit_std_* symbols)
 * to be emitted in core-only consumers. The deleter and the concrete types
 * live in texkit_ext_std.hpp; this header only stores and calls them. */
enum class ProviderKind : int { None = 0, Memory = 1, Posix = 2 };
struct OwnedProvider {
    void *obj = nullptr;
    void (*destroy)(void *) = nullptr;   /* deletes obj; set in texkit_ext_std.hpp */
    ProviderKind kind = ProviderKind::None;
};

/* Every std::function target + owned strings for one Builder-built engine. */
struct Hooks {
    std::function<DrawFlow(const Page &)>                     onPage;
    std::function<DrawFlow(const Page &)>                     onEndPage;
    std::function<DrawFlow(const Node &)>                     onNode;
    std::function<void(const FontRef &, std::string_view)>    onFont;
    std::function<void(const Diag &)>                         onLog;
    std::function<ErrorAction(const Diag &)>                  onPrompt;
    std::function<ShellVerdict(ShellKind, std::string_view)>  shellAuth;
    std::function<int(ShellKind, std::string_view)>           shellExec;

    struct Cmd { std::string name; std::function<Status(CmdContext &)> fn; };
    std::deque<Cmd>                 commands;  /* deque: &commands[i] is address-stable */
    std::vector<texkit_command_def> cmdDefs;   /* built at create, copied by the engine */

    std::string engineName;
    std::string defaultJob;
    std::string defaultFormat;
};

inline Hooks *self(void *u) noexcept { return static_cast<Hooks *>(u); }

/* Adapt a host callable f(const Arg&) whose return is EITHER void OR DrawFlow
 * into a std::function<DrawFlow(const Arg&)>: a void return means "Continue".
 * This is why each draw callback is a single (template) overload - two
 * std::function overloads (void vs DrawFlow) are mutually ambiguous for any
 * DrawFlow-returning lambda, which is convertible to both. */
template <class Arg, class F>
std::function<DrawFlow(const Arg &)> adapt_flow(F &&f) {
    using R = std::invoke_result_t<std::decay_t<F> &, const Arg &>;
    if constexpr (std::is_void<R>::value)
        return [g = std::forward<F>(f)](const Arg &a) mutable { g(a); return DrawFlow::Continue; };
    else
        return [g = std::forward<F>(f)](const Arg &a) mutable -> DrawFlow {
            return static_cast<DrawFlow>(g(a));
        };
}

/* Same idea for a command handler f(CmdContext&) returning void OR Status:
 * a void return means TEXKIT_OK. */
template <class F>
std::function<Status(CmdContext &)> adapt_status(F &&f) {
    using R = std::invoke_result_t<std::decay_t<F> &, CmdContext &>;
    if constexpr (std::is_void<R>::value)
        return [g = std::forward<F>(f)](CmdContext &c) mutable { g(c); return TEXKIT_OK; };
    else
        return [g = std::forward<F>(f)](CmdContext &c) mutable -> Status {
            return static_cast<Status>(g(c));
        };
}

/* Constrain the builder/engine callback templates to genuinely-invocable
 * callables, so a wrong-signature argument is a clean "no overload" error and
 * the templates never hijack the raw (texkit_command_def) registerCommand. */
template <class F, class Arg>
using if_invocable = std::enable_if_t<std::is_invocable<std::decay_t<F> &, const Arg &>::value, int>;
template <class F>
using if_cmd = std::enable_if_t<std::is_invocable<std::decay_t<F> &, CmdContext &>::value, int>;

/* ---- draw seam #6 ---- */
inline texkit_draw_flow TEXKIT_CALL tk_begin(void *u, const texkit_page_info *p) noexcept {
    auto &f = self(u)->onPage;
    if (!f) return TEXKIT_DRAW_CONTINUE;
    try { return static_cast<texkit_draw_flow>(f(Page(*p))); } catch (...) { return TEXKIT_DRAW_ABORT; }
}
inline texkit_draw_flow TEXKIT_CALL tk_emit(void *u, const texkit_draw_node *n) noexcept {
    auto &f = self(u)->onNode;
    if (!f) return TEXKIT_DRAW_CONTINUE;
    try { return static_cast<texkit_draw_flow>(f(Node(*n))); } catch (...) { return TEXKIT_DRAW_ABORT; }
}
inline texkit_draw_flow TEXKIT_CALL tk_end(void *u, const texkit_page_info *p) noexcept {
    auto &f = self(u)->onEndPage;
    if (!f) return TEXKIT_DRAW_CONTINUE;
    try { return static_cast<texkit_draw_flow>(f(Page(*p))); } catch (...) { return TEXKIT_DRAW_ABORT; }
}
inline void TEXKIT_CALL tk_declfont(void *u, const texkit_font_ref *fr,
                                    const char *ps, std::size_t n) noexcept {
    auto &f = self(u)->onFont;
    if (!f) return;
    try { f(FontRef(*fr), ps ? std::string_view(ps, n) : std::string_view{}); } catch (...) {}
}

/* ---- log seam #3 ---- */
inline void TEXKIT_CALL tk_log(void *u, const texkit_diag *e) noexcept {
    auto &f = self(u)->onLog;
    if (!f) return;
    try { f(Diag(*e)); } catch (...) {}                 /* emit returns void; never fails the run */
}
inline texkit_error_action TEXKIT_CALL tk_prompt(void *u, const texkit_diag *e) noexcept {
    auto &f = self(u)->onPrompt;
    if (!f) return TEXKIT_ERR_ACTION_CONTINUE;
    try { return static_cast<texkit_error_action>(f(Diag(*e))); }
    catch (...) { return TEXKIT_ERR_ACTION_QUIT; }
}

/* ---- shell seam #4 ---- */
inline texkit_shell_verdict TEXKIT_CALL tk_shell_auth(void *u, texkit_shell_kind k,
                                                      const char *cmd, std::size_t len) noexcept {
    auto &f = self(u)->shellAuth;
    if (!f) return TEXKIT_SHELL_DENY;
    try { return static_cast<texkit_shell_verdict>(
                 f(static_cast<ShellKind>(k), std::string_view(cmd, len))); }
    catch (...) { return TEXKIT_SHELL_DENY; }
}
inline texkit_status TEXKIT_CALL tk_shell_exec(void *u, texkit_shell_kind k,
                                               const char *cmd, std::size_t len,
                                               texkit_shell_result *out,
                                               texkit_input_handle **pipe_out,
                                               const texkit_input_vtable **pipe_vtable) noexcept {
    auto &f = self(u)->shellExec;
    if (out) { out->ran = 0; out->exit_code = 0; }
    if (pipe_out)    *pipe_out    = nullptr;            /* lambda form is WRITE18-only; no pipe support */
    if (pipe_vtable) *pipe_vtable = nullptr;
    if (!f) return TEXKIT_OK;                           /* authorized-but-no-runner => dry-run */
    try {
        int code = f(static_cast<ShellKind>(k), std::string_view(cmd, len));
        if (out) { out->ran = 1; out->exit_code = code; }
        return TEXKIT_OK;
    } catch (...) { return TEXKIT_ERR_SHELL; }
}

/* ---- command seam #7 (per-command userdata = &Hooks::Cmd, stable in deque) ---- */
inline texkit_status TEXKIT_CALL tk_cmd(void *u, texkit_command_id /*id*/,
                                        texkit_cmd_context *cc) noexcept {
    auto *c = static_cast<Hooks::Cmd *>(u);
    if (!c->fn) return TEXKIT_OK;
    CmdContext ctx(cc);
    try { return c->fn(ctx); } catch (...) { return TEXKIT_ERR_HOST; }
}

/* The single quarantined char* -> const unsigned char* cast for texkit_bytes. */
inline texkit_bytes as_bytes(const std::string &s) noexcept {
    return texkit_bytes{ reinterpret_cast<const unsigned char *>(s.data()), s.size() };
}

/* Heap-pinned control block. Move of an Engine is a pointer swap of this, so
 * userdata pointers the C side captured never relocate. Its destructor runs
 * texkit_destroy FIRST, then hooks, then providers - satisfying both the
 * "userdata must outlive the engine" and "free provider after engine" rules. */
struct State {
    texkit_engine *e = nullptr;
    Hooks          hooks;
    std::vector<OwnedProvider> providers;
    State() = default;
    State(const State &) = delete;
    State &operator=(const State &) = delete;
    /* Engine FIRST (texkit_destroy(NULL) is a documented no-op), THEN the
     * providers - so a provider's seam-table userdata outlives the engine and
     * the provider is freed after texkit_destroy, satisfying both C rules. */
    ~State() {
        texkit_destroy(e);
        for (auto it = providers.rbegin(); it != providers.rend(); ++it)
            if (it->obj && it->destroy) it->destroy(it->obj);
    }
};

} // namespace detail

inline texkit_run_options RunOptions::c_options() const noexcept {
    texkit_run_options o;
    std::memset(&o, 0, sizeof(o));
    o.struct_size    = sizeof(o);
    o.struct_version = TEXKIT_VERSION;
    if (!format_.empty()) o.format_name = detail::as_bytes(format_);
    if (!input_.empty())  o.input_name  = detail::as_bytes(input_);
    if (!job_.empty())    o.job_name    = detail::as_bytes(job_);
    if (!first_.empty())  o.first_line  = detail::as_bytes(first_);
    o.interaction = static_cast<texkit_interaction>(inter_);
    return o;
}

inline ErrorInfo ErrorInfo::snapshot(const texkit_error *e, Status fallback) noexcept {
    ErrorInfo info;
    if (!e) { info.status_ = fallback; return info; }
    info.status_           = e->status;
    info.seam_             = e->seam;
    if (e->message) info.message_ = e->message;          /* NUL-terminated per texkit_status.h */
    info.host_code_        = e->host_code;
    info.host_code_domain_ = e->host_code_domain;
    if (e->resource.data && e->resource.len)
        info.resource_.assign(reinterpret_cast<const char *>(e->resource.data), e->resource.len);
    info.tex_line_         = e->tex_line;
    return info;
}

/* Forward declarations: Builder/Engine are mutually referential, and the
 * Layer-4 providers are completed in texkit_ext_std.hpp. */
class Engine;
class MemoryFiles;
class PosixFiles;

/* =====================================================================
 * Builder - fluent, lambda-first engine construction. Accumulates callbacks
 * directly into a heap State; build() wires the C seam tables (only setting a
 * fnptr when a lambda is present, so unused seams stay inert) and transfers
 * the State into the returned Engine.
 * ===================================================================== */
class Builder {
public:
    Builder() : state_(std::make_unique<detail::State>()) {}

    /* ---- draw seam #6. Single template overload per callback: the lambda may
     * return void (=> Continue) OR DrawFlow (=> abort control). ---- */
    template <class F, detail::if_invocable<F, Node> = 0>
    Builder &onNode(F &&f) {
        state_->hooks.onNode = detail::adapt_flow<Node>(std::forward<F>(f)); return *this;
    }
    template <class F, detail::if_invocable<F, Page> = 0>
    Builder &onPage(F &&f) {
        state_->hooks.onPage = detail::adapt_flow<Page>(std::forward<F>(f)); return *this;
    }
    template <class F, detail::if_invocable<F, Page> = 0>
    Builder &onEndPage(F &&f) {
        state_->hooks.onEndPage = detail::adapt_flow<Page>(std::forward<F>(f)); return *this;
    }
    Builder &onFont(std::function<void(const FontRef &, std::string_view)> f) {
        state_->hooks.onFont = std::move(f); return *this;
    }
    /* ---- log seam #3 ---- */
    Builder &onLog(std::function<void(const Diag &)> f) {
        state_->hooks.onLog = std::move(f); return *this;
    }
    Builder &onPrompt(std::function<ErrorAction(const Diag &)> f) {
        state_->hooks.onPrompt = std::move(f); return *this;
    }
    /* ---- command seam #7 (wired via config.commands at create, before run).
     * The handler may return void (=> TEXKIT_OK) or Status. ---- */
    template <class F, detail::if_cmd<F> = 0>
    Builder &command(std::string cmdName, F &&f) {
        state_->hooks.commands.push_back({ std::move(cmdName), detail::adapt_status(std::forward<F>(f)) });
        return *this;
    }
    /* ---- shell seam #4 (custom lambdas; execute optional => dry-run) ---- */
    Builder &onShell(std::function<ShellVerdict(ShellKind, std::string_view)> authorize,
                     std::function<int(ShellKind, std::string_view)> execute = nullptr) {
        state_->hooks.shellAuth = std::move(authorize);
        state_->hooks.shellExec = std::move(execute);
        return *this;
    }
    /* ---- raw seam tables (escape hatches for host-implemented seams; the
     * engine COPIES the table at create, but the table's userdata must outlive
     * the engine - the host owns that object). io #1/#2, font #5, shell #4,
     * log #3. A raw log/shell is overridden by an onLog/onPrompt/onShell lambda
     * if also set. ---- */
    Builder &io(const texkit_io_provider &provider) { ioRaw_ = provider; haveIo_ = true; return *this; }
    Builder &font(const texkit_font_hooks &f)  { fontStd_  = f; haveFontStd_  = true; return *this; }
    Builder &shell(const texkit_shell_hooks &s){ shellStd_ = s; haveShellStd_ = true; return *this; }
    Builder &log(const texkit_log_sink &l)     { logStd_   = l; haveLogStd_   = true; return *this; }

    /* ---- scalars / config ---- */
    Builder &engineName(std::string s)  { state_->hooks.engineName = std::move(s); return *this; }
    Builder &jobName(std::string s)     { state_->hooks.defaultJob = std::move(s); return *this; }
    Builder &format(std::string s)      { state_->hooks.defaultFormat = std::move(s); return *this; }
    Builder &limits(const texkit_limits &l) { limits_ = l; return *this; }
    Builder &mainMemory(std::size_t words)  { limits_.main_memory = words; return *this; }
    Builder &userdata(void *p)              { userdata_ = p; return *this; }
    Builder &allocator(const texkit_allocator &a) { alloc_ = a; haveAlloc_ = true; return *this; }

    /* ---- Layer-4 conveniences (DEFINED in texkit_ext_std.hpp) ---- */
    Builder &memoryFiles(MemoryFiles &files);   /* borrow: files must outlive the engine */
    Builder &posixFiles(PosixFiles &files);     /* borrow */
    Builder &ownFiles(MemoryFiles &&files);     /* MOVE the provider into the engine (footgun-free) */
    Builder &stdShell();                        /* texkit_std_shell_system() */
    Builder &stdLog();                          /* texkit_std_log_stdio()    */
    Builder &stdFontNull();                     /* texkit_std_font_null()    */

    /* ---- terminal ---- */
    Result<Engine> build() noexcept;
    Engine         buildOrThrow();

private:
    friend class Engine;
    std::unique_ptr<detail::State> state_;
    texkit_limits      limits_   {};
    texkit_io_provider ioRaw_    {};  bool haveIo_       = false;
    texkit_allocator   alloc_    {};  bool haveAlloc_    = false;
    texkit_shell_hooks shellStd_ {};  bool haveShellStd_ = false;
    texkit_log_sink    logStd_   {};  bool haveLogStd_   = false;
    texkit_font_hooks  fontStd_  {};  bool haveFontStd_  = false;
    void *userdata_ = nullptr;
};

/* =====================================================================
 * Engine - move-only RAII owner. Two construction paths:
 *   - adopt a raw texkit_engine* (create/createOrThrow): state_ == nullptr.
 *   - build via Builder: owns a heap State (callbacks + providers).
 * The existing low-level API (get/run(raw)/runOrThrow(raw)/reset/release/...)
 * is preserved verbatim; the fluent run(RunOptions)/registerCommand(lambda)
 * are additive.
 * ===================================================================== */
class Engine {
public:
    Engine() noexcept = default;
    explicit Engine(texkit_engine *e) noexcept : raw_(e) {}     /* adopt raw (state_ == nullptr) */

    Engine(const Engine &) = delete;
    Engine &operator=(const Engine &) = delete;

    Engine(Engine &&o) noexcept
        : state_(std::move(o.state_)), raw_(o.raw_), fatal_(o.fatal_) {
        o.raw_ = nullptr; o.fatal_ = false;
    }
    Engine &operator=(Engine &&o) noexcept {
        if (this != &o) {
            reset();
            state_ = std::move(o.state_); raw_ = o.raw_; fatal_ = o.fatal_;
            o.raw_ = nullptr; o.fatal_ = false;
        }
        return *this;
    }
    ~Engine() { reset(); }

    /* Non-throwing create: returns an empty Engine on failure; out_err receives
     * the library-owned error (caller frees via texkit_error_free). */
    static Engine create(const texkit_config &cfg, const texkit_error **out_err = nullptr) noexcept {
        return Engine(texkit_create(&cfg, out_err));
    }
    /* Throwing create: raises texkit::Error on failure. */
    static Engine createOrThrow(const texkit_config &cfg) {
        const texkit_error *err = nullptr;
        texkit_engine *e = texkit_create(&cfg, &err);
        if (!e) {
            Status s = err ? err->status : TEXKIT_ERR_UNKNOWN;
            std::string msg = err && err->message ? err->message : "texkit_create failed";
            texkit_error_free(err);
            throw Error(s, std::move(msg));
        }
        return Engine(e);
    }
    /* Fluent, lambda-first construction. */
    static Builder builder() { return Builder{}; }

    explicit operator bool() const noexcept { return raw_ != nullptr; }
    texkit_engine *get() const noexcept { return raw_; }
    bool isFatal() const noexcept { return fatal_; }

    /* ---- existing raw run API ---- */
    Status run(const texkit_run_options &opts) noexcept { return texkit_run(raw_, &opts); }
    void runOrThrow(const texkit_run_options &opts) {
        Status s = texkit_run(raw_, &opts);
        if (!ok(s)) {
            const texkit_error *err = texkit_engine_last_error(raw_);
            throw Error(s, err && err->message ? err->message : name(s));
        }
    }

    /* ---- fluent run API ---- */
    Result<void> run(const RunOptions &o) noexcept {
        if (fatal_) return ErrorInfo::snapshot(nullptr, TEXKIT_ERR_INVALID_STATE);  /* destroy-only after fatal */
        texkit_run_options c = o.c_options();
        Status s = texkit_run(raw_, &c);
        if (s == TEXKIT_ERR_TEX_FATAL) fatal_ = true;
        if (texkit_status_is_ok(s)) return Result<void>{};
        return ErrorInfo::snapshot(texkit_engine_last_error(raw_), s);  /* borrowed; never freed */
    }
    void runOrThrow(const RunOptions &o) { run(o).value(); }

    void interrupt() noexcept { texkit_interrupt(raw_); }
    const texkit_error *lastError() const noexcept { return texkit_engine_last_error(raw_); }
    void *userdata() const noexcept { return texkit_engine_userdata(raw_); }

    Status registerCommand(const texkit_command_def &def,
                           texkit_command_id *out_id = nullptr) noexcept {
        return texkit_register_command(raw_, &def, out_id);
    }
    /* Dynamic, lambda-based registration (after create, before the first run).
     * The handler may return void (=> TEXKIT_OK) or Status. SFINAE keeps this
     * distinct from the raw registerCommand(def, id) overload. */
    template <class F, detail::if_cmd<F> = 0>
    Result<void> registerCommand(std::string cmdName, F &&f) noexcept {
        if (!state_) return ErrorInfo::snapshot(nullptr, TEXKIT_ERR_INVALID_STATE);
        state_->hooks.commands.push_back({ std::move(cmdName), detail::adapt_status(std::forward<F>(f)) });
        detail::Hooks::Cmd &slot = state_->hooks.commands.back();
        texkit_command_def def;
        std::memset(&def, 0, sizeof(def));
        def.name     = slot.name.data();
        def.name_len = slot.name.size();
        def.fn       = &detail::tk_cmd;
        def.userdata = &slot;
        Status s = texkit_register_command(raw_, &def, nullptr);
        if (texkit_status_is_ok(s)) return Result<void>{};
        return ErrorInfo::snapshot(texkit_engine_last_error(raw_), s);
    }

    void reset() noexcept {
        if (state_) { state_.reset(); raw_ = nullptr; }        /* ~State destroys engine FIRST */
        else if (raw_) { texkit_destroy(raw_); raw_ = nullptr; } /* adopted/legacy raw path */
        fatal_ = false;
    }
    /* Detach the raw handle. NOTE: for a Builder-built engine the callback
     * bundle is dropped here, so the engine's captured userdata now dangles -
     * the caller takes raw ownership and must not run it with those seams. */
    texkit_engine *release() noexcept {
        texkit_engine *t = raw_;
        raw_ = nullptr; state_.reset(); fatal_ = false;
        return t;
    }

    /* Typed access to an owned MemoryFiles (ownFiles), else nullptr. Defined
     * in texkit_ext_std.hpp. */
    MemoryFiles *memory() noexcept;

private:
    friend class Builder;
    explicit Engine(std::unique_ptr<detail::State> st) noexcept
        : state_(std::move(st)) { raw_ = state_->e; }

    std::unique_ptr<detail::State> state_;
    texkit_engine *raw_   = nullptr;
    bool           fatal_ = false;
};

inline Result<Engine> Builder::build() noexcept {
    detail::State &H = *state_;
    auto stamp = [](auto &s) {
        std::memset(&s, 0, sizeof(s));
        s.struct_size = sizeof(s);
        s.struct_version = TEXKIT_VERSION;
    };

    texkit_draw_hooks draw; stamp(draw); draw.userdata = &H.hooks;
    bool wantDraw = false;
    if (H.hooks.onPage)    { draw.begin_page   = &detail::tk_begin;    wantDraw = true; }
    if (H.hooks.onNode)    { draw.emit_node    = &detail::tk_emit;     wantDraw = true; }
    if (H.hooks.onEndPage) { draw.end_page     = &detail::tk_end;      wantDraw = true; }
    if (H.hooks.onFont)    { draw.declare_font = &detail::tk_declfont; wantDraw = true; }

    texkit_log_sink log; stamp(log); log.userdata = &H.hooks;
    bool wantLog = false;
    if (H.hooks.onLog)    { log.emit   = &detail::tk_log;    wantLog = true; }
    if (H.hooks.onPrompt) { log.prompt = &detail::tk_prompt; wantLog = true; }

    texkit_shell_hooks shell; stamp(shell); shell.userdata = &H.hooks;
    bool wantShell = false;
    if (H.hooks.shellAuth) {
        shell.authorize = &detail::tk_shell_auth;
        shell.execute   = &detail::tk_shell_exec;
        wantShell = true;
    }

    H.hooks.cmdDefs.clear();
    for (detail::Hooks::Cmd &c : H.hooks.commands) {
        texkit_command_def d;
        std::memset(&d, 0, sizeof(d));
        d.name     = c.name.data();
        d.name_len = c.name.size();
        d.fn       = &detail::tk_cmd;
        d.userdata = &c;                          /* &c stable across the deque */
        H.hooks.cmdDefs.push_back(d);
    }
    texkit_command_registry reg; stamp(reg);
    reg.commands      = H.hooks.cmdDefs.data();
    reg.command_count = H.hooks.cmdDefs.size();

    texkit_config cfg; stamp(cfg);
    cfg.limits = limits_;
    if (wantDraw)                    cfg.draw      = &draw;
    if (wantLog)                     cfg.log       = &log;
    else if (haveLogStd_)            cfg.log       = &logStd_;
    if (wantShell)                   cfg.shell     = &shell;
    else if (haveShellStd_)          cfg.shell     = &shellStd_;
    if (haveFontStd_)                cfg.font      = &fontStd_;
    if (!H.hooks.cmdDefs.empty())    cfg.commands  = &reg;
    if (haveIo_)                     cfg.io        = &ioRaw_;   /* set by io()/memoryFiles()/ownFiles() */
    if (haveAlloc_)                  cfg.allocator = &alloc_;
    if (!H.hooks.engineName.empty()) {
        cfg.engine_name     = H.hooks.engineName.c_str();
        cfg.engine_name_len = H.hooks.engineName.size();
    }
    cfg.userdata = userdata_;

    const texkit_error *err = nullptr;
    texkit_engine *e = texkit_create(&cfg, &err);   /* engine COPIES the seam tables here */
    if (!e) {
        ErrorInfo info = ErrorInfo::snapshot(err, TEXKIT_ERR_UNKNOWN);
        texkit_error_free(err);                     /* create's out-param: caller MUST free */
        return info;
    }
    H.e = e;
    return Engine(std::move(state_));               /* bundle moves into the engine; userdata stays valid */
}

inline Engine Builder::buildOrThrow() {
    Result<Engine> r = build();
    if (!r) throw Error(r.error().status(), r.error().message());
    return std::move(r).value();
}

} // namespace texkit

/* Auto-include the Layer-4 RAII providers (MemoryFiles/PosixFiles) when the
 * Layer-4 public header is available. A host that never links texkit-std still
 * gets the full lambda/view/builder facade with zero Layer-4 references. */
#if defined(TEXKIT_WITH_STD)
#  include "texkit/texkit_ext_std.hpp"
#elif defined(__has_include)
#  if __has_include("texkit/texkit_std.h")
#    include "texkit/texkit_ext_std.hpp"
#  endif
#endif

#endif /* TEXKIT_HPP */
