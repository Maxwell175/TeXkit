#ifndef TEXKIT_EXT_STD_HPP
#define TEXKIT_EXT_STD_HPP
/* texkit_ext_std.hpp - RAII C++ wrappers over the Layer-4 (texkit-std) opt-in
 * providers, plus the Builder conveniences that wire them. Auto-included by
 * texkit.hpp when "texkit/texkit_std.h" is available (a host that never links
 * texkit-std never sees this file). Depends on texkit.hpp + texkit_std.h only.
 *
 * Lifetime: a provider's seam-table userdata points into the provider object,
 * so the object must outlive the engine (texkit_std.h: "free AFTER the engine
 * using it is destroyed"). The footgun-free path is Builder::ownFiles(&&),
 * which MOVES the provider into the engine's State so it is freed strictly
 * after texkit_destroy. The borrow forms (memoryFiles/posixFiles) leave that
 * obligation to the caller. */
#include "texkit/texkit.hpp"
#include "texkit/texkit_std.h"

namespace texkit {

/* ---- In-memory file provider: resolve inputs from a registered set, capture
 * every output in RAM. Zero filesystem. NON-polymorphic by design (see
 * detail::OwnedProvider) so it is never emitted into core-only consumers. ---- */
class MemoryFiles {
public:
    MemoryFiles() : m_(texkit_std_mem_new()) {
        if (!m_) throw Error(TEXKIT_ERR_OUT_OF_MEMORY, "texkit_std_mem_new");
    }
    ~MemoryFiles() { if (m_) texkit_std_mem_free(m_); }   /* freed AFTER engine (L-std-free) */

    MemoryFiles(MemoryFiles &&o) noexcept : m_(o.m_) { o.m_ = nullptr; }
    MemoryFiles &operator=(MemoryFiles &&o) noexcept {
        if (this != &o) { if (m_) texkit_std_mem_free(m_); m_ = o.m_; o.m_ = nullptr; }
        return *this;
    }
    MemoryFiles(const MemoryFiles &) = delete;
    MemoryFiles &operator=(const MemoryFiles &) = delete;

    /* Register an input resource; `data` is COPIED. A later add with the same
     * (name,kind) replaces the earlier one. */
    MemoryFiles &input(std::string_view fileName, std::string_view data, Kind k = Kind::Tex) {
        texkit_std_mem_add_input(m_, std::string(fileName).c_str(), static_cast<texkit_kind>(k),
                                 data.data(), data.size());
        return *this;
    }
    /* Retrieve a captured output stream by name. The bytes are owned by this
     * object (valid until destruction, i.e. after the engine); empty if none. */
    std::string_view output(std::string_view fileName) const {
        std::size_t n = 0;
        const void *p = texkit_std_mem_output(m_, std::string(fileName).c_str(), &n);
        return p ? std::string_view(static_cast<const char *>(p), n) : std::string_view{};
    }

    texkit_io_provider table() const noexcept { return texkit_std_mem_provider(m_); }
    texkit_std_mem    *raw() const noexcept { return m_; }
private:
    texkit_std_mem *m_ = nullptr;
};

/* ---- POSIX/stdio disk file provider: resolves `root/name` directly (NOT
 * kpathsea; no texmf search-path logic). ---- */
class PosixFiles {
public:
    explicit PosixFiles(const std::string &root = std::string())
        : p_(texkit_std_posix_new(root.empty() ? nullptr : root.c_str())) {
        if (!p_) throw Error(TEXKIT_ERR_OUT_OF_MEMORY, "texkit_std_posix_new");
    }
    ~PosixFiles() { if (p_) texkit_std_posix_free(p_); }

    PosixFiles(PosixFiles &&o) noexcept : p_(o.p_) { o.p_ = nullptr; }
    PosixFiles &operator=(PosixFiles &&o) noexcept {
        if (this != &o) { if (p_) texkit_std_posix_free(p_); p_ = o.p_; o.p_ = nullptr; }
        return *this;
    }
    PosixFiles(const PosixFiles &) = delete;
    PosixFiles &operator=(const PosixFiles &) = delete;

    texkit_io_provider table() const noexcept { return texkit_std_posix_provider(p_); }
    texkit_std_posix  *raw() const noexcept { return p_; }
private:
    texkit_std_posix *p_ = nullptr;
};

/* ---- Builder conveniences (declared in texkit.hpp) ---- */

inline Builder &Builder::memoryFiles(MemoryFiles &files) {   /* borrow: caller keeps it alive */
    ioRaw_ = files.table(); haveIo_ = true; return *this;
}
inline Builder &Builder::posixFiles(PosixFiles &files) {     /* borrow */
    ioRaw_ = files.table(); haveIo_ = true; return *this;
}
inline Builder &Builder::ownFiles(MemoryFiles &&files) {     /* MOVE into the engine */
    std::unique_ptr<MemoryFiles> p(new MemoryFiles(std::move(files)));
    detail::OwnedProvider rec;                               /* freed AFTER engine (L-std-free) */
    rec.obj     = p.get();
    rec.destroy = [](void *q) { delete static_cast<MemoryFiles *>(q); };
    rec.kind    = detail::ProviderKind::Memory;
    state_->providers.push_back(rec);                        /* if this throws, p frees obj */
    ioRaw_  = p->table();                                    /* table userdata points at the std_mem */
    haveIo_ = true;
    p.release();                                             /* success: ownership now in providers */
    return *this;
}
inline Builder &Builder::stdShell() {
    shellStd_ = texkit_std_shell_system(); haveShellStd_ = true; return *this;
}
inline Builder &Builder::stdLog() {
    logStd_ = texkit_std_log_stdio(); haveLogStd_ = true; return *this;
}
inline Builder &Builder::stdFontNull() {
    fontStd_ = texkit_std_font_null(); haveFontStd_ = true; return *this;
}

inline MemoryFiles *Engine::memory() noexcept {
    if (!state_) return nullptr;
    for (detail::OwnedProvider &p : state_->providers)
        if (p.kind == detail::ProviderKind::Memory) return static_cast<MemoryFiles *>(p.obj);
    return nullptr;
}

} // namespace texkit
#endif /* TEXKIT_EXT_STD_HPP */
