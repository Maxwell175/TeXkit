// file_source.h - a texkit_input_handle backed by a stdio FILE*, shared by the
// bundle provider (cached resources) and the font resolver (font files).
//
// Implements the texkit_input_vtable contract: read/seek/size/close, with
// EXACTLY one close per successful open. The handle also carries an owned
// PostScript-name string for the font seam (borrowed by texkit_font_face;
// kept alive until close so the engine can copy it).
#pragma once
#include "texkit/texkit_io.h"

#include <cstdio>
#include <string>

namespace texhost {

struct FileSource {
    std::FILE  *fp   = nullptr;
    texkit_off  size = -1;
    std::string psName;   // optional: PostScript name for the font seam
};

namespace detail {

inline texkit_status TEXKIT_CALL fs_read(texkit_input_handle *h, unsigned char *dst,
                                         std::size_t len, std::size_t *out_read) {
    FileSource *fs = reinterpret_cast<FileSource *>(h);
    std::size_t n = std::fread(dst, 1, len, fs->fp);
    *out_read = n;
    if (n == 0) {
        if (std::feof(fs->fp))   return TEXKIT_END_OF_INPUT;
        if (std::ferror(fs->fp)) return TEXKIT_ERR_IO;
    }
    return TEXKIT_OK;
}

inline texkit_status TEXKIT_CALL fs_seek(texkit_input_handle *h, texkit_off offset,
                                         texkit_seek whence, texkit_off *out_pos) {
    FileSource *fs = reinterpret_cast<FileSource *>(h);
    int w = whence == TEXKIT_SEEK_SET ? SEEK_SET
          : whence == TEXKIT_SEEK_CUR ? SEEK_CUR : SEEK_END;
    if (std::fseek(fs->fp, static_cast<long>(offset), w) != 0) return TEXKIT_ERR_IO;
    long p = std::ftell(fs->fp);
    if (p < 0) return TEXKIT_ERR_IO;
    *out_pos = static_cast<texkit_off>(p);
    return TEXKIT_OK;
}

inline texkit_off TEXKIT_CALL fs_size(texkit_input_handle *h) {
    return reinterpret_cast<FileSource *>(h)->size;
}

inline texkit_status TEXKIT_CALL fs_close(texkit_input_handle *h) {
    FileSource *fs = reinterpret_cast<FileSource *>(h);
    if (fs->fp) std::fclose(fs->fp);
    delete fs;
    return TEXKIT_OK;
}

} // namespace detail

// The shared read vtable (one static instance).
inline const texkit_input_vtable *file_source_vtable() {
    static const texkit_input_vtable v = {
        &detail::fs_read, &detail::fs_seek, &detail::fs_size, &detail::fs_close
    };
    return &v;
}

// Open `path` for reading; returns a FileSource* (as texkit_input_handle*) or
// nullptr. On success *outSize gets the byte length (or -1 if unknown).
inline texkit_input_handle *file_source_open(const std::string &path, texkit_off *outSize) {
    std::FILE *fp = std::fopen(path.c_str(), "rb");
    if (!fp) return nullptr;
    texkit_off sz = -1;
    if (std::fseek(fp, 0, SEEK_END) == 0) {
        long e = std::ftell(fp);
        if (e >= 0) sz = static_cast<texkit_off>(e);
        std::fseek(fp, 0, SEEK_SET);
    }
    FileSource *fs = new FileSource{ fp, sz, std::string() };
    if (outSize) *outSize = sz;
    return reinterpret_cast<texkit_input_handle *>(fs);
}

} // namespace texhost
