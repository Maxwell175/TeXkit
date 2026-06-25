// font_resolver.h - a fontconfig/FreeType-backed implementation of the TeXkit
// font seam. The engine asks for a font by name (e.g. \font="Latin Modern
// Roman:..."); this resolves it to a real font FILE, hands the engine the bytes,
// and reports the face's PostScript name. The same resolver also answers
// lookup() so the Qt viewer can load the IDENTICAL face (path + index) into a
// QRawFont and render the engine's glyph indices.
#pragma once
#include "texkit/texkit_font.h"
#include "resource_event.h"

#include <atomic>
#include <optional>
#include <string>

namespace texhost {

class BundleProvider;   // optional network fallback for missing fonts

struct ResolvedFont {
    std::string path;
    int         index  = 0;
    std::string psName;
    std::string family;     // the family fontconfig actually matched
};

class FontResolver {
public:
    explicit FontResolver(EventFn onEvent = {});
    ~FontResolver();
    FontResolver(const FontResolver &) = delete;
    FontResolver &operator=(const FontResolver &) = delete;

    // The font seam table (userdata = this).
    texkit_font_hooks hooks() noexcept;

    // Resolve a family (+ optional style/variant) to a concrete font file.
    // strict=true => only a real family match (for the engine seam: a non-match
    // is a NOT_FOUND so the engine can try a fallback). strict=false => accept
    // fontconfig's substitute (for viewer rendering, where SOMETHING beats
    // nothing).
    std::optional<ResolvedFont> lookup(const std::string &family,
                                       const std::string &style = {},
                                       bool strict = false) const;

    int resolved() const noexcept { return resolved_.load(); }
    int missed()   const noexcept { return missed_.load(); }

private:
    static texkit_font_status TEXKIT_CALL c_resolve(void *ud, const texkit_font_request *req,
                                                    texkit_font_face *face);
    static void TEXKIT_CALL c_release(void *ud, texkit_font_face *face);
    void emit(const ResourceEvent &e);

    EventFn          onEvent_;
    std::atomic<int> resolved_{0}, missed_{0};
};

} // namespace texhost
