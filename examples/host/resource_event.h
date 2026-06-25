// resource_event.h - telemetry events the host providers emit so the viewer can
// show live resource activity (downloads, cache hits, font resolutions).
#pragma once
#include "texkit/texkit_abi.h"

#include <cstddef>
#include <functional>
#include <string>

namespace texhost {

struct ResourceEvent {
    enum class Type {
        CacheHit,       // served from the local cache
        Download,       // fetched over the network into the cache
        LocalHit,       // served from a local-directory bundle
        Miss,           // not found in the bundle (benign)
        Error,          // host-internal failure (network/disk)
        FontResolved,   // font seam matched a request to a real face
        FontMiss        // font seam found no match (undefined-font path)
    };
    Type         type;
    std::string  name;                        // logical resource / font request
    texkit_kind  kind  = TEXKIT_KIND_OTHER;
    std::size_t  bytes = 0;
    std::string  detail;                      // url / path / message
};

using EventFn = std::function<void(const ResourceEvent &)>;

inline const char *eventLabel(ResourceEvent::Type t) {
    switch (t) {
        case ResourceEvent::Type::CacheHit:     return "cache";
        case ResourceEvent::Type::Download:     return "fetch";
        case ResourceEvent::Type::LocalHit:     return "local";
        case ResourceEvent::Type::Miss:         return "miss";
        case ResourceEvent::Type::Error:        return "error";
        case ResourceEvent::Type::FontResolved: return "font";
        case ResourceEvent::Type::FontMiss:     return "font?";
    }
    return "?";
}

} // namespace texhost
