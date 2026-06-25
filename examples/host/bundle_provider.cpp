// bundle_provider.cpp - see bundle_provider.h.
#include "bundle_provider.h"
#include "file_source.h"

#include <curl/curl.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>

namespace fs = std::filesystem;

namespace texhost {
namespace {

std::once_flag g_curl_once;
void ensureCurl() { std::call_once(g_curl_once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); }); }

bool startsWith(const std::string &s, const char *p) { return s.rfind(p, 0) == 0; }

// Minimal URL-escape: keep RFC3986 unreserved + '/' (path), percent-encode the rest.
std::string urlEscapePath(const std::string &s) {
    static const char *hex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (unsigned char c : s) {
        const bool safe = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                          (c >= '0' && c <= '9') || c == '-' || c == '_' ||
                          c == '.' || c == '~' || c == '/';
        if (safe) out.push_back(static_cast<char>(c));
        else { out.push_back('%'); out.push_back(hex[c >> 4]); out.push_back(hex[c & 0xF]); }
    }
    return out;
}

// Flatten a logical name (which may contain '/') into a single cache filename.
std::string flatten(const std::string &name) {
    std::string out = name;
    std::replace(out.begin(), out.end(), '/', '#');
    std::replace(out.begin(), out.end(), '\\', '#');
    return out;
}

} // namespace

BundleProvider::BundleProvider(std::string location, std::string cacheDir, EventFn onEvent)
    : location_(std::move(location)), cacheDir_(std::move(cacheDir)),
      isHttp_(startsWith(location_, "http://") || startsWith(location_, "https://")),
      onEvent_(std::move(onEvent)) {
    if (isHttp_) {
        ensureCurl();
        std::error_code ec;
        fs::create_directories(cacheDir_, ec);
    }
    // strip a trailing slash from the base so "<base>/<name>" is well-formed
    while (!location_.empty() && location_.back() == '/') location_.pop_back();
}

BundleProvider::~BundleProvider() = default;

void BundleProvider::emit(const ResourceEvent &e) { if (onEvent_) onEvent_(e); }

std::string BundleProvider::cachePathFor(const std::string &name) const {
    return (fs::path(cacheDir_) / flatten(name)).string();
}

bool BundleProvider::httpGet(const std::string &url, const std::string &destPath, long &httpCode) {
    const std::string tmp = destPath + ".part";
    std::FILE *f = std::fopen(tmp.c_str(), "wb");
    if (!f) return false;

    CURL *c = curl_easy_init();
    if (!c) { std::fclose(f); std::remove(tmp.c_str()); return false; }
    curl_easy_setopt(c, CURLOPT_URL, url.c_str());
    curl_easy_setopt(c, CURLOPT_WRITEDATA, f);          // default writer fwrite()s to this FILE*
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 60L);
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 15L);
    curl_easy_setopt(c, CURLOPT_USERAGENT, "texkit-viewer/0.1");
    curl_easy_setopt(c, CURLOPT_ACCEPT_ENCODING, "");   // allow gzip/deflate transparently

    CURLcode rc = curl_easy_perform(c);
    httpCode = 0;
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &httpCode);
    curl_easy_cleanup(c);
    std::fclose(f);

    if (rc != CURLE_OK) { std::remove(tmp.c_str()); return false; }
    if (httpCode >= 200 && httpCode < 300) {
        std::error_code ec;
        fs::rename(tmp, destPath, ec);                  // atomic publish into the cache
        if (ec) { std::remove(tmp.c_str()); return false; }
        return true;
    }
    std::remove(tmp.c_str());
    return false;   // 404 etc. -> a benign miss
}

void BundleProvider::addInput(const std::string &name, const std::string &bytes) {
    std::error_code ec;
    fs::create_directories(cacheDir_, ec);
    const std::string p = cachePathFor(name);
    { std::ofstream f(p, std::ios::binary); f.write(bytes.data(), static_cast<std::streamsize>(bytes.size())); }
    std::lock_guard<std::mutex> lock(mtx_);
    overlay_.insert(name);
}

std::string BundleProvider::fetch(const std::string &name) {
    if (name.empty()) return std::string();

    // Host-injected overlay (primary document, etc.) wins over the bundle.
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (overlay_.count(name)) {
            const std::string p = cachePathFor(name);
            std::error_code ec;
            emit({ ResourceEvent::Type::LocalHit, name, TEXKIT_KIND_TEX,
                   static_cast<std::size_t>(fs::file_size(p, ec)), p });
            localHits_.fetch_add(1);
            return p;
        }
    }

    if (!isHttp_) {
        // Local-directory bundle: serve in place (no copy).
        std::error_code ec;
        fs::path p = fs::path(location_) / name;
        if (fs::exists(p, ec) && fs::is_regular_file(p, ec)) {
            emit({ ResourceEvent::Type::LocalHit, name, TEXKIT_KIND_OTHER,
                   static_cast<std::size_t>(fs::file_size(p, ec)), p.string() });
            localHits_.fetch_add(1);
            return p.string();
        }
        emit({ ResourceEvent::Type::Miss, name, TEXKIT_KIND_OTHER, 0, p.string() });
        misses_.fetch_add(1);
        return std::string();
    }

    // Network bundle: cache-first, then download once.
    std::lock_guard<std::mutex> lock(mtx_);
    const std::string cached = cachePathFor(name);
    std::error_code ec;
    if (fs::exists(cached, ec)) {
        emit({ ResourceEvent::Type::CacheHit, name, TEXKIT_KIND_OTHER,
               static_cast<std::size_t>(fs::file_size(cached, ec)), cached });
        cacheHits_.fetch_add(1);
        return cached;
    }

    const std::string url = location_ + "/" + urlEscapePath(name);
    long code = 0;
    if (httpGet(url, cached, code)) {
        emit({ ResourceEvent::Type::Download, name, TEXKIT_KIND_OTHER,
               static_cast<std::size_t>(fs::file_size(cached, ec)), url });
        downloads_.fetch_add(1);
        return cached;
    }
    if (code == 404 || code == 410) {
        emit({ ResourceEvent::Type::Miss, name, TEXKIT_KIND_OTHER, 0, url });
        misses_.fetch_add(1);
    } else {
        emit({ ResourceEvent::Type::Error, name, TEXKIT_KIND_OTHER, 0,
               "http " + std::to_string(code) + " " + url });
    }
    return std::string();
}

texkit_status TEXKIT_CALL BundleProvider::c_input_open(void *ud, const char *name, std::size_t len,
                                                       texkit_kind kind, int /*is_gz*/,
                                                       int /*must_exist*/, texkit_open_result *out) {
    BundleProvider *self = static_cast<BundleProvider *>(ud);
    out->found = 0;
    const std::string logical(name, len);
    const std::string path = self->fetch(logical);
    if (path.empty()) return TEXKIT_OK;                 // benign miss (found stays 0)

    texkit_off sz = -1;
    texkit_input_handle *h = file_source_open(path, &sz);
    if (!h) return TEXKIT_ERR_IO;                        // host-internal failure

    out->found     = 1;
    out->handle    = h;
    out->vtable    = file_source_vtable();
    out->size_hint = sz;
    (void)kind;
    return TEXKIT_OK;
}

namespace {
/* The PRIMARY output (.xdv) is captured through the DRAW seam, so its bytes are
 * accepted-and-discarded: a declined primary output would send ship_out into a
 * prompt-for-filename loop.
 *
 * AUXILIARY outputs (.aux/.toc/.out/.log...) must instead ROUND-TRIP. LaTeX
 * writes \jobname.aux during the run and RE-READS it at \end{document}
 * (`\input\jobname.aux`, to settle labels / detect a needed rerun). If the aux
 * write is discarded, that re-read can't open the file, and in nonstop mode a
 * missing input is a FATAL ("job aborted, file error in nonstop mode") -- raised
 * AFTER the page has already shipped, so the document renders yet the run
 * reports failure. We therefore write aux files into the cache and register them
 * so the input seam serves them back within the same run. */
texkit_status TEXKIT_CALL discard_write(texkit_output_handle *, const unsigned char *, std::size_t) {
    return TEXKIT_OK;
}
texkit_status TEXKIT_CALL discard_close(texkit_output_handle *) { return TEXKIT_OK; }
const texkit_output_vtable DISCARD_VT = { discard_write, nullptr, discard_close };

// A real file-backed auxiliary output (its bytes round-trip via cache + overlay).
struct AuxOut { std::FILE *fp; };
texkit_status TEXKIT_CALL aux_write(texkit_output_handle *h, const unsigned char *src, std::size_t len) {
    AuxOut *a = reinterpret_cast<AuxOut *>(h);
    if (!a || !a->fp) return TEXKIT_ERR_IO;
    return (len == 0 || std::fwrite(src, 1, len, a->fp) == len) ? TEXKIT_OK : TEXKIT_ERR_IO;
}
texkit_status TEXKIT_CALL aux_flush(texkit_output_handle *h) {
    AuxOut *a = reinterpret_cast<AuxOut *>(h);
    if (a && a->fp) std::fflush(a->fp);
    return TEXKIT_OK;
}
texkit_status TEXKIT_CALL aux_close(texkit_output_handle *h) {
    AuxOut *a = reinterpret_cast<AuxOut *>(h);
    if (a) { if (a->fp) std::fclose(a->fp); delete a; }
    return TEXKIT_OK;
}
const texkit_output_vtable AUX_VT = { aux_write, aux_flush, aux_close };
} // namespace

texkit_status TEXKIT_CALL BundleProvider::c_output_open(void *ud, const char *name,
                                                        std::size_t len, texkit_kind /*kind*/,
                                                        int is_primary,
                                                        texkit_output_open_result *out) {
    BundleProvider *self = static_cast<BundleProvider *>(ud);
    // Primary output (.xdv): captured via the draw seam -> accept + discard.
    if (is_primary || !self) {
        out->accepted = 1;
        out->handle   = reinterpret_cast<texkit_output_handle *>(1);
        out->vtable   = &DISCARD_VT;
        return TEXKIT_OK;
    }
    // Auxiliary output: persist to the cache and register so input_open finds it.
    const std::string logical(name, len);
    std::error_code ec;
    fs::create_directories(self->cacheDir_, ec);
    const std::string path = self->cachePathFor(logical);
    std::FILE *fp = std::fopen(path.c_str(), "wb");
    if (!fp) {                              // fall back to discard rather than fail the open
        out->accepted = 1;
        out->handle   = reinterpret_cast<texkit_output_handle *>(1);
        out->vtable   = &DISCARD_VT;
        return TEXKIT_OK;
    }
    {
        std::lock_guard<std::mutex> lock(self->mtx_);
        self->overlay_.insert(logical);
    }
    out->accepted = 1;
    out->handle   = reinterpret_cast<texkit_output_handle *>(new AuxOut{ fp });
    out->vtable   = &AUX_VT;
    return TEXKIT_OK;
}

texkit_io_provider BundleProvider::provider() noexcept {
    texkit_io_provider p;
    std::memset(&p, 0, sizeof(p));
    p.struct_size    = sizeof(p);
    p.struct_version = TEXKIT_VERSION;
    p.userdata       = this;
    p.input_open     = &BundleProvider::c_input_open;
    p.output_open    = &BundleProvider::c_output_open;
    return p;
}

} // namespace texhost
