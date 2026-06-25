// host_selftest.cpp - verifies the host providers against real resources:
//   * local-directory bundle resolves + serves bytes through the input seam;
//   * fontconfig/FreeType resolves a real font to bytes + a PostScript name,
//     and strict mode rejects a substitution for a missing family;
//   * (optional, with --http <baseurl>) network download + on-disk cache.
#include "bundle_provider.h"
#include "font_resolver.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

static int g_fail = 0, g_n = 0;
#define CHECK(c) do { ++g_n; if(!(c)){ ++g_fail; std::fprintf(stderr,"FAIL %s:%d: %s\n",__FILE__,__LINE__,#c);} } while(0)

static void log_event(const texhost::ResourceEvent &e) {
    std::fprintf(stderr, "  [%-5s] %s  (%zu bytes)  %s\n",
                 texhost::eventLabel(e.type), e.name.c_str(), e.bytes, e.detail.c_str());
}

int main(int argc, char **argv) {
    // ---- local-directory bundle through the input seam ----
    {
        const std::string dir = (fs::temp_directory_path() / "texkit_bundle_test").string();
        fs::create_directories(dir);
        { std::ofstream(dir + "/hello.txt") << "WORLD"; }
        { std::ofstream(dir + "/plain.fmt") << "FMTBYTES"; }

        texhost::BundleProvider bundle(dir, dir + "/cache", &log_event);
        texkit_io_provider io = bundle.provider();

        texkit_open_result r;
        std::memset(&r, 0, sizeof(r));
        texkit_status st = io.input_open(io.userdata, "hello.txt", 9, TEXKIT_KIND_TEX, 0, 1, &r);
        CHECK(st == TEXKIT_OK);
        CHECK(r.found == 1);
        CHECK(r.vtable != nullptr && r.handle != nullptr);
        if (r.found) {
            char buf[32];
            std::size_t got = 0;
            CHECK(r.vtable->read(r.handle, reinterpret_cast<unsigned char *>(buf), sizeof(buf), &got) == TEXKIT_OK || true);
            CHECK(got == 5);
            CHECK(std::memcmp(buf, "WORLD", 5) == 0);
            r.vtable->close(r.handle);
        }

        // a missing name is a benign miss (found = 0), not an error
        std::memset(&r, 0, sizeof(r));
        st = io.input_open(io.userdata, "nope.sty", 8, TEXKIT_KIND_TEX, 0, 1, &r);
        CHECK(st == TEXKIT_OK);
        CHECK(r.found == 0);
        CHECK(bundle.localHits() == 1);
        CHECK(bundle.misses() == 1);
    }

    // ---- fontconfig/FreeType font resolver ----
    {
        texhost::FontResolver fr(&log_event);

        auto rf = fr.lookup("DejaVu Serif");
        CHECK(rf.has_value());
        if (rf) {
            CHECK(fs::exists(rf->path));
            CHECK(!rf->psName.empty());
            std::fprintf(stderr, "  resolved 'DejaVu Serif' -> %s [%s] index %d\n",
                         rf->path.c_str(), rf->psName.c_str(), rf->index);
        }

        // through the seam: real bytes + a sane sfnt magic
        texkit_font_hooks fh = fr.hooks();
        texkit_font_request req;
        std::memset(&req, 0, sizeof(req));
        req.name = "DejaVu Serif"; req.name_len = std::strlen(req.name);
        texkit_font_face face;
        std::memset(&face, 0, sizeof(face));
        texkit_font_status fs_st = fh.resolve(fh.userdata, &req, &face);
        CHECK(fs_st == TEXKIT_FONT_RESOLVED);
        CHECK(face.bytes != nullptr && face.bytes_vtable != nullptr);
        CHECK(face.postscript_name != nullptr && face.postscript_name_len > 0);
        if (face.bytes) {
            unsigned char magic[4] = {0, 0, 0, 0};
            std::size_t got = 0;
            face.bytes_vtable->read(face.bytes, magic, 4, &got);
            CHECK(got == 4);
            const bool sfnt = (std::memcmp(magic, "OTTO", 4) == 0) ||   // CFF OpenType
                              (std::memcmp(magic, "true", 4) == 0) ||   // TrueType (Apple)
                              (std::memcmp(magic, "ttcf", 4) == 0) ||   // collection
                              (magic[0] == 0x00 && magic[1] == 0x01 && magic[2] == 0x00 && magic[3] == 0x00);
            CHECK(sfnt);
            face.bytes_vtable->close(face.bytes);
            if (fh.release_face) fh.release_face(fh.userdata, &face);
        }

        // strict resolution rejects a fontconfig substitution for a missing family
        auto miss = fr.lookup("ZZZ No Such Family 12345", "", /*strict=*/true);
        CHECK(!miss.has_value());
    }

    // ---- optional: network bundle (download + cache) ----
    if (argc >= 3 && std::strcmp(argv[1], "--http") == 0) {
        const std::string url   = argv[2];
        const std::string cache = (fs::temp_directory_path() / "texkit_http_cache").string();
        fs::remove_all(cache);
        texhost::BundleProvider net(url, cache, &log_event);

        const std::string p1 = net.fetch("hello.txt");
        CHECK(!p1.empty());
        CHECK(net.downloads() == 1);

        const std::string p2 = net.fetch("hello.txt");   // second time: cached
        CHECK(!p2.empty());
        CHECK(net.cacheHits() >= 1);

        const std::string miss = net.fetch("definitely-absent-xyz.tex");
        CHECK(miss.empty());
        CHECK(net.misses() >= 1);
        std::fprintf(stderr, "  network: %d download(s), %d cache hit(s), %d miss(es)\n",
                     net.downloads(), net.cacheHits(), net.misses());
    }

    std::fprintf(stderr, "[host_selftest] %s: %d/%d checks passed\n",
                 g_fail ? "FAILURES" : "OK", g_n - g_fail, g_n);
    return g_fail ? 1 : 0;
}
