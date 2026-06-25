# texkit-host — reusable host-side providers

Heavyweight host implementations of TeXkit boundary seams, kept OUT of the
dependency-light core/std libraries. Used by the Qt viewer (`../qt`) but Qt-free
and reusable on their own. Built only when libcurl, fontconfig and freetype are
all present (the directory self-skips otherwise).

| component | seam | what it does |
|---|---|---|
| `BundleProvider` | input (#1/#2) | Tectonic-style resource resolution: serve a logical name from a **local directory** or fetch it once over **http(s)** into a disk **cache**. Host-injected overlay files (the primary document) win over the bundle. |
| `FontResolver`   | font (#5)     | resolve a font request (family/style) via **fontconfig** to a real font FILE, hand the engine the bytes + the **PostScript name** (via FreeType). `lookup()` answers the same query for the renderer so it loads the identical face. |
| `file_source.h`  | —             | a `texkit_input_handle` over a stdio `FILE*` (read/seek/size/close), shared by both providers. |

Telemetry: both providers emit `ResourceEvent`s (`resource_event.h`) — cache
hit / download / local hit / miss / error / font resolved — so a host can show
live activity.

## Verify

`host_selftest` (a CTest case) exercises the local bundle through the input
seam, the font resolver through the font seam (real bytes + sfnt magic +
PostScript name, plus strict-mode rejection of a fontconfig substitution), and —
with `--http <baseurl>` — a real network download + on-disk cache round-trip:

```sh
cmake --build build --target host_selftest
./build/examples/host/host_selftest                       # offline: local bundle + fonts
./build/examples/host/host_selftest --http http://127.0.0.1:8000   # + download/cache
```
