// bundle_provider.h - a Tectonic-style resource provider for the TeXkit input
// seam. Resolves logical resource names (formats, .tex inputs, .cls/.sty, font
// files...) from a "bundle" that is either a local directory or an http(s)://
// base URL, caching network downloads on disk so each resource is fetched once.
//
// This is the host-side machinery a self-contained TeX viewer needs: the engine
// asks for a name through input_open, and the bundle materializes the bytes
// on demand. It plugs into the C++ facade via Builder::io(provider.provider()).
#pragma once
#include "texkit/texkit_io.h"
#include "resource_event.h"

#include <atomic>
#include <mutex>
#include <set>
#include <string>

namespace texhost {

class BundleProvider {
public:
    // location : a local directory path OR an "http://" / "https://" base URL.
    // cacheDir : where network downloads are cached (created if needed).
    // onEvent  : optional telemetry sink (called from the engine's thread).
    BundleProvider(std::string location, std::string cacheDir, EventFn onEvent = {});
    ~BundleProvider();
    BundleProvider(const BundleProvider &) = delete;
    BundleProvider &operator=(const BundleProvider &) = delete;

    // The input seam table (userdata = this). Output is declined (input bundle).
    texkit_io_provider provider() noexcept;

    // Inject a host-supplied resource (e.g. the primary document) that takes
    // precedence over the bundle. Bytes are written into the cache dir and
    // served like any other resource (so the engine sees one uniform seam).
    void addInput(const std::string &name, const std::string &bytes);

    // Resolve `name` to a readable local file path (downloading/caching as
    // needed). Returns "" if the bundle does not contain it. Also used directly
    // (e.g. as a font fallback source).
    std::string fetch(const std::string &name);

    bool        isNetwork() const noexcept { return isHttp_; }
    const std::string &location() const noexcept { return location_; }
    const std::string &cacheDir() const noexcept { return cacheDir_; }
    int downloads() const noexcept { return downloads_.load(); }
    int cacheHits() const noexcept { return cacheHits_.load(); }
    int localHits() const noexcept { return localHits_.load(); }
    int misses()    const noexcept { return misses_.load(); }

private:
    static texkit_status TEXKIT_CALL c_input_open(void *ud, const char *name, std::size_t len,
                                                  texkit_kind kind, int is_gz, int must_exist,
                                                  texkit_open_result *out);
    static texkit_status TEXKIT_CALL c_output_open(void *ud, const char *name, std::size_t len,
                                                   texkit_kind kind, int is_primary,
                                                   texkit_output_open_result *out);

    void        emit(const ResourceEvent &e);
    std::string cachePathFor(const std::string &name) const;
    bool        httpGet(const std::string &url, const std::string &destPath, long &httpCode);

    std::string           location_;
    std::string           cacheDir_;
    bool                  isHttp_;
    EventFn               onEvent_;
    std::mutex            mtx_;        // serialize cache writes + overlay
    std::set<std::string> overlay_;    // host-injected resources (served first)
    std::atomic<int>      downloads_{0}, cacheHits_{0}, localHits_{0}, misses_{0};
};

} // namespace texhost
