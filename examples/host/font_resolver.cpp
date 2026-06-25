// font_resolver.cpp - see font_resolver.h.
#include "font_resolver.h"
#include "file_source.h"

#include <fontconfig/fontconfig.h>
#include <ft2build.h>
#include FT_FREETYPE_H

#include <cctype>
#include <cstring>
#include <mutex>

namespace texhost {
namespace {

std::string toLower(std::string s) {
    for (char &c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// FreeType is not thread-safe across one FT_Library; serialize face opens.
std::mutex      g_ft_mtx;
FT_Library      g_ft = nullptr;
std::once_flag  g_ft_once;

std::string postscriptName(const std::string &path, int index) {
    std::lock_guard<std::mutex> lk(g_ft_mtx);
    std::call_once(g_ft_once, [] { FT_Init_FreeType(&g_ft); });
    if (!g_ft) return std::string();
    FT_Face face = nullptr;
    if (FT_New_Face(g_ft, path.c_str(), index, &face) != 0 || !face) return std::string();
    const char *ps = FT_Get_Postscript_Name(face);
    std::string out = ps ? ps : "";
    FT_Done_Face(face);
    return out;
}

} // namespace

FontResolver::FontResolver(EventFn onEvent) : onEvent_(std::move(onEvent)) {
    FcInit();   // idempotent; builds/loads the fontconfig cache
}
FontResolver::~FontResolver() = default;

void FontResolver::emit(const ResourceEvent &e) { if (onEvent_) onEvent_(e); }

std::optional<ResolvedFont> FontResolver::lookup(const std::string &family,
                                                 const std::string &style, bool strict) const {
    FcPattern *pat = FcPatternCreate();
    if (!pat) return std::nullopt;
    FcPatternAddString(pat, FC_FAMILY, reinterpret_cast<const FcChar8 *>(family.c_str()));
    if (!style.empty())
        FcPatternAddString(pat, FC_STYLE, reinterpret_cast<const FcChar8 *>(style.c_str()));
    FcConfigSubstitute(nullptr, pat, FcMatchPattern);
    FcDefaultSubstitute(pat);

    FcResult res = FcResultNoMatch;
    FcPattern *m = FcFontMatch(nullptr, pat, &res);
    FcPatternDestroy(pat);
    if (!m) return std::nullopt;

    FcChar8 *file = nullptr;
    FcChar8 *fam  = nullptr;
    int index = 0;
    FcPatternGetString(m, FC_FILE, 0, &file);
    FcPatternGetString(m, FC_FAMILY, 0, &fam);
    FcPatternGetInteger(m, FC_INDEX, 0, &index);

    ResolvedFont rf;
    if (file)  rf.path   = reinterpret_cast<const char *>(file);
    if (fam)   rf.family = reinterpret_cast<const char *>(fam);
    rf.index = index;
    FcPatternDestroy(m);

    if (rf.path.empty()) return std::nullopt;

    // Strict mode: reject fontconfig's substitution when the matched family does
    // not actually contain the requested name (so the engine sees NOT_FOUND).
    if (strict) {
        const std::string want = toLower(family), got = toLower(rf.family);
        if (got.find(want) == std::string::npos && want.find(got) == std::string::npos)
            return std::nullopt;
    }

    rf.psName = postscriptName(rf.path, rf.index);
    return rf;
}

texkit_font_status TEXKIT_CALL FontResolver::c_resolve(void *ud, const texkit_font_request *req,
                                                       texkit_font_face *face) {
    FontResolver *self = static_cast<FontResolver *>(ud);

    // A bracketed [filename] request conventionally routes through the file I/O
    // seam, not font discovery: decline so the bundle handles it.
    if (req->is_filename) { self->missed_.fetch_add(1); return TEXKIT_FONT_NOT_FOUND; }

    const std::string family(req->name ? req->name : "", req->name_len);
    const std::string style(req->variant ? req->variant : "", req->variant_len);

    auto rf = self->lookup(family, style, /*strict=*/true);
    if (!rf) {
        self->emit({ ResourceEvent::Type::FontMiss, family, TEXKIT_KIND_FONT_FILE, 0, style });
        self->missed_.fetch_add(1);
        return TEXKIT_FONT_NOT_FOUND;
    }

    texkit_off sz = -1;
    texkit_input_handle *h = file_source_open(rf->path, &sz);
    if (!h) {
        self->emit({ ResourceEvent::Type::Error, family, TEXKIT_KIND_FONT_FILE, 0, rf->path });
        return TEXKIT_FONT_ERROR;   // found but unreadable
    }
    // Stash the PostScript name on the handle so it stays alive (engine copies it).
    FileSource *fs = reinterpret_cast<FileSource *>(h);
    fs->psName = rf->psName;

    std::memset(face, 0, sizeof(*face));
    face->bytes               = h;
    face->bytes_vtable        = file_source_vtable();
    face->face_index          = static_cast<uint32_t>(rf->index < 0 ? 0 : rf->index);
    face->postscript_name     = fs->psName.c_str();
    face->postscript_name_len = fs->psName.size();

    self->emit({ ResourceEvent::Type::FontResolved, family, TEXKIT_KIND_FONT_FILE,
                 static_cast<std::size_t>(sz < 0 ? 0 : sz), rf->path + "  [" + rf->psName + "]" });
    self->resolved_.fetch_add(1);
    return TEXKIT_FONT_RESOLVED;
}

void TEXKIT_CALL FontResolver::c_release(void * /*ud*/, texkit_font_face * /*face*/) {
    // Nothing host-side to release; the engine closes face->bytes via the vtable
    // (which deletes the FileSource, including its PostScript-name string).
}

texkit_font_hooks FontResolver::hooks() noexcept {
    texkit_font_hooks h;
    std::memset(&h, 0, sizeof(h));
    h.struct_size    = sizeof(h);
    h.struct_version = TEXKIT_VERSION;
    h.userdata       = this;
    h.resolve        = &FontResolver::c_resolve;
    h.release_face   = &FontResolver::c_release;
    return h;
}

} // namespace texhost
