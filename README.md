<p align="center">
  <a href="README.md"><img src="https://img.shields.io/badge/English-current-2563eb?style=for-the-badge" alt="English"></a>
  <a href="README_CN.md"><img src="https://img.shields.io/badge/%E4%B8%AD%E6%96%87-switch-9e9e9e?style=for-the-badge" alt="简体中文"></a>
</p>

# webglance

**A lightweight, embeddable web runtime for Windows.**

webglance is a native HTML/CSS/JS engine for applications that need more than a text renderer, but do not need a Chromium-sized dependency. It is built for admin consoles, internal tools, dashboards, Vue/React-style SPAs, and content-heavy pages that must ship as a small, self-contained desktop application.

It is **not** a Chromium clone and does not try to reproduce every browser API. The goal is a practical modern-web subset with a predictable footprint, a C ABI for host integration, and a test suite that makes compatibility measurable.

<p>
  <img src="https://img.shields.io/badge/platform-Windows%2010%2F11-0078D4?style=flat-square" alt="Platform Windows 10/11">
  <img src="https://img.shields.io/badge/build-CMake%20%2B%20MinGW-6f42c1?style=flat-square" alt="CMake + MinGW">
  <img src="https://img.shields.io/badge/status-pre--1.0-f0a020?style=flat-square" alt="Pre-1.0">
</p>

## Why webglance

- **No WebView2 or Chromium runtime.** The engine is compiled into the application.
- **Real layout and JavaScript.** Lexbor parses HTML, litehtml performs CSS layout, and QuickJS runs page scripts.
- **CPU-first graphics.** glanceasy provides software rasterization and a GLES 2/3-based WebGL path; no GPU driver is required for the core experience.
- **Desktop features are included.** Multi-tab browsing, tray integration, DevTools via Eruda, offscreen PNG capture, iframes, and a Win32 embedding host.
- **Small and inspectable.** The current Windows Release build is a single executable of roughly 21 MB, with pinned source dependencies instead of a bundled browser.

## Highlights

- **HTML / CSS** — Lexbor HTML parsing and DOM, litehtml CSS layout, CSS variables, flexbox, grid, tables, transforms, filters, `@font-face` (TTF/OTF/WOFF/WOFF2), and SVG basics.
- **JavaScript** — QuickJS with ES2020, ES modules, dynamic `import()`, DOM bindings, timers, promises, and a growing Web API surface.
- **Graphics** — Canvas 2D, WebGL 1 subset, WebGL2 Lite, and software GLES rendering through glanceasy. WebGL2 covers common VAO, instancing, MRT, depth renderbuffer, 3D texture, and `getBufferSubData` paths, but is not a conformance-complete implementation.
- **Networking** — HTTP/HTTPS, redirects, response charset handling, gzip/deflate/Brotli, a shared persistent cookie jar with SameSite and PSL checks, HTTP caching with ETag/Last-Modified, CORS preflight, SRI, and WebSocket (`ws`/`wss`, text/binary, permessage-deflate).
- **Storage and workers** — `localStorage`, `sessionStorage`, an IndexedDB subset backed by SQLite, a WebAudio oscillator/gain subset, and Worker support for classic, module, Blob, and HTTP scripts.
- **Desktop shell** — tabs, tray icon, native Clay panels, page zoom, drag-and-drop, crash reports, rotating logs, and offscreen rendering to PNG.
- **Embedding** — C ABI in `include/webglance.h`; a child HWND render target, synchronous/asynchronous navigation, progress and cancellation, JS evaluation, resize, and event callbacks.

## Architecture

```text
Host application / webglance desktop shell
                │
                ▼
        webglance runtime
        ├─ Lexbor       HTML parsing + DOM
        ├─ litehtml     CSS layout
        ├─ glanceasy    CPU rasterizer + GLES 2/3 / WebGL backend
        ├─ QuickJS      JavaScript + Web API bindings
        ├─ WinHTTP      HTTP(S), redirects, cache, cookies
        ├─ SDL3         window, input, event loop
        └─ Clay         native shell layout
```

The main build target is `webglance_glanceasy`. The older `webglance` target remains in the tree for comparison and fallback work; new features are developed against the glanceasy target.

The runtime is currently single-process and mostly single-threaded: page layout, painting, and JavaScript execution share the UI thread. Long-running page scripts can block the host, so process isolation is intentionally left for a later stage.

## Compatibility snapshot

| Area | Current state |
| --- | --- |
| HTML / DOM / CSS | Modern admin-page subset: forms, tables, flexbox, grid, variables, transforms, filters, font-face, SVG basics |
| JavaScript | ES2020, ESM, dynamic import, DOM events, fetch/XHR, timers, promises |
| WebGL | WebGL 1 subset and WebGL2 Lite through a software GLES backend |
| Network | HTTP(S), redirects, charset decoding, compression, cookie jar, cache, CORS, SRI, WebSocket |
| Storage | localStorage, sessionStorage, IndexedDB subset, cookie persistence |
| Media / workers | Canvas 2D, WebAudio subset, Worker subset, WebAssembly SIMD/GC |
| Desktop | Tabs, tray, Eruda DevTools, iframe, PNG capture, C ABI embedding |

This is a product compatibility contract, not a claim of Chromium parity. The detailed capability ledger is in [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md).

## WPT conformance

The project tracks a frozen WPT v1.1 **core DOM subset**: 143 test files across `dom/nodes`, `dom/events`, and `html/dom`.

| Metric | Result |
| --- | --- |
| Test files | 143 |
| Assertions | 70,763 |
| PASS | **68,636 (96.99%)** |
| Per-file mean pass rate (M) | **90.59%** |
| Fully passing files | **127 / 143** |
| No result / timeout / crash | 3 / 0 / 0 |

The same binary was run twice and produced zero per-file differences. This is a targeted core-DOM sample, **not** a full WPT run and not a claim that the engine "passes WPT". Methodology and evidence are in [docs/WPT_ACCEPTANCE.md](docs/WPT_ACCEPTANCE.md) and [docs/CONFORMANCE_SUITES.md](docs/CONFORMANCE_SUITES.md).

## Quick start

### Requirements

- Windows 10/11 x64
- Git
- CMake 3.20 or newer
- Ninja
- MinGW-w64 GCC (tested with GCC 14.2)
- Python 3 only for local HTTP fixtures and the WPT proxy

### Clone

```powershell
git clone --recurse-submodules https://github.com/LyuRongjian/webglance.git
Set-Location webglance
```

If the repository was cloned without submodules:

```powershell
git submodule update --init --recursive
```

### Build

The convenience script uses `WEBGLANCE_MINGW_BIN`, a bundled Code::Blocks MinGW directory, or the local development fallback:

```powershell
$env:WEBGLANCE_MINGW_BIN = "C:\path\to\mingw64\bin"
.\build.ps1
```

Manual build:

```powershell
$env:PATH = "$env:WEBGLANCE_MINGW_BIN;$env:PATH"

cmake -S . -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_C_COMPILER="$env:WEBGLANCE_MINGW_BIN\gcc.exe" `
  -DCMAKE_CXX_COMPILER="$env:WEBGLANCE_MINGW_BIN\g++.exe" `
  -DCMAKE_C_FLAGS_RELEASE="-O2 -DNDEBUG" `
  -DCMAKE_CXX_FLAGS_RELEASE="-O2 -DNDEBUG"

cmake --build build --target webglance_glanceasy -j 8
```

Use a Release build. A build without `NDEBUG` can trip QuickJS runtime assertions during shutdown and produce misleading test failures.

The primary executable is `build\webglance_glanceasy.exe`.

### Run

```powershell
.\build\webglance_glanceasy.exe --html .\index.html
.\build\webglance_glanceasy.exe --html https://example.com --width 1200 --height 800
.\build\webglance_glanceasy.exe --html .\index.html --dump frame.png --width 1200 --height 800
```

`--dump` renders a deterministic offscreen frame to PNG, which is useful for headless smoke tests and visual diffing.

### Self-tests

Run from the `build` directory because several fixtures use paths relative to it:

```powershell
Set-Location .\build
.\webglance_glanceasy.exe --selftest-js --width 400 --height 300
.\webglance_glanceasy.exe --selftest-ui --width 900 --height 700
.\webglance_glanceasy.exe --selftest-tray
.\webglance_glanceasy.exe --selftest-tabs
```

## Embedding

The embedding surface is a C ABI declared in [`include/webglance.h`](include/webglance.h). It creates a child HWND render target inside an existing Win32 window and exposes navigation, loading, evaluation, resize, and event callbacks.

A minimal host sample lives in [`samples/embed_host/main.cpp`](samples/embed_host/main.cpp):

```powershell
.\build\webglance_embed_host.exe index.html
.\build\webglance_embed_host.exe --selftest index.html
.\build\webglance_embed_host.exe --capture index.html embed.bmp
```

The host owns its message loop; webglance owns the child window and a 16 ms timer for page ticking. All API calls must happen on the host UI thread.

## Repository layout

| Path | Contents |
| --- | --- |
| `src/app/` | Entry point, desktop shell, crash handler, log sink |
| `src/browser/` | litehtml page bridge, Lexbor bridge, text encoding, embedded assets |
| `src/js/` | QuickJS DOM bindings, WebIDL layer, browser Web APIs |
| `src/graphics/` | Software rasterizer, canvas/SVG host, font cache, software paint |
| `src/webgl/` | GLSL evaluator, WebGL host, WebAssembly runtime |
| `src/net/` | WinHTTP and WebSocket transports, cookie jar, SRI |
| `src/platform/` | Native window, storage, image decoding, audio device |
| `src/ui/` | Tray icon and tray menu |
| `src/embed/` | Public host C ABI |
| `src/jit/` | Selector, regex, and JS JIT backends |
| `include/` | Public C ABI (`webglance.h`) and GLES headers |
| `deps/` | Pinned git submodules and vendored third-party libraries |
| `tools/` | Build helpers, benchmarks, ARM cross-build scripts, WPT conformance runner |
| `tests/` | Smoke pages, feature probes, HTTP fixtures, visual and WebGL samples |
| `docs/` | Compatibility, WPT, backend, and design notes |
| `samples/` | Embedding host example |
| `build/` | Generated build tree (ignored by Git) |

## Dependencies

Seventeen external source dependencies are git submodules, pinned by commit:

- `deps/glanceasy` — CPU GLES renderer and WebGL backend
- `deps/litehtml` — CSS layout engine
- `deps/lexbor` — HTML parser and DOM
- `deps/quickjs` — JavaScript engine
- `deps/SDL3` — window, input, and platform layer
- `deps/clay` — native shell layout
- `deps/wamr` — WebAssembly runtime
- `deps/simde` — SIMD headers used by WAMR's fast interpreter
- `deps/olive.c` — lightweight 2D raster helpers used by legacy paths
- `deps/mbedtls` — TLS backend for IXWebSocket
- `deps/zlib` — HTTP gzip and WebSocket compression
- `deps/libdeflate` — fast HTTP deflate decompression
- `deps/ixwebsocket` — WebSocket transport
- `deps/libpsl` — Public Suffix List checks for cookies
- `deps/libiconv` — character-set decoding
- `deps/bearssl` — SHA-2 subset used by non-Windows SRI
- `deps/woff2` — curated WOFF2/Brotli decoder snapshot

`litehtml` and `quickjs` point to project forks because they carry small local patches. `mbedtls`, `libpsl`, `libiconv`, `bearssl`, and `woff2` point to pinned Webglance source mirrors because they need build-time configuration, generated data, or a decoder-only tree. The remaining seven components are deliberately file-vendored: `stb`, `canvas_ity`, `miniaudio`, `nanosvg`, `portablegl`, `sqlite3`, and `sljit`. All pins and provenance are recorded in [`deps/VERSIONS.md`](deps/VERSIONS.md).

## Documentation

- [ARCHITECTURE.md](ARCHITECTURE.md) — runtime model and embedding boundaries
- [docs/COMPATIBILITY.md](docs/COMPATIBILITY.md) — A/B/C compatibility layers
- [docs/GLANCEASY_BACKEND.md](docs/GLANCEASY_BACKEND.md) — WebGL backend and resolution budget
- [docs/WPT_ACCEPTANCE.md](docs/WPT_ACCEPTANCE.md) — frozen WPT scope and scoring rules
- [docs/CONFORMANCE_SUITES.md](docs/CONFORMANCE_SUITES.md) — latest conformance and performance results
- [ROADMAP.md](ROADMAP.md) — planned work
- [RULES.md](RULES.md) — engineering constraints and historical decisions

Most long-form engineering notes are currently written in Chinese; the README is maintained in English and Chinese.

## Scope and limitations

- **Windows-first.** Windows 10/11 x64 is the supported desktop target. Other platforms and historical ARM experiments are not part of the current support contract.
- **Not a Chromium replacement.** No WebGPU, WebRTC, Service Worker, DRM, full GLSL, or complete DevTools protocol.
- **Subset APIs are explicit.** IndexedDB, WebAudio, Workers, and WebGL2 are practical subsets with documented gaps, not complete implementations.
- **Software rendering has a cost.** Complex pages and heavy WebGL scenes can be slower than GPU-backed browsers.
- **Single UI thread.** A long-running script can block the shell; process isolation is future work.
- **Pre-1.0.** Public APIs, compatibility targets, and build layout may still change.

## Status

webglance is an active prototype. The engine, desktop shell, embedding host, dependency pinning, and conformance harness are in place; the next work is broader real-world page coverage, remaining compatibility gaps, and host API hardening.

## License

webglance's own source license has not been declared yet. Add a `LICENSE` file before redistributing the project. Third-party components remain under their respective licenses; see [deps/VERSIONS.md](deps/VERSIONS.md).
