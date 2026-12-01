# webglance — contributor and agent notes

webglance is a Windows-first browser engine built on Lexbor, litehtml, QuickJS, WAMR, and SDL3. The public surface is the C ABI in `include/webglance.h`; the desktop shell and renderer live under `src/`.

## Source tree

| Directory | Responsibility |
| --- | --- |
| `src/app/` | Entry point, desktop shell, crash handler, log sink |
| `src/browser/` | litehtml page bridge, Lexbor bridge, text encoding, embedded assets |
| `src/js/` | QuickJS DOM bindings, WebIDL layer, Web APIs |
| `src/graphics/` | Software rasterizer, canvas/SVG host, font cache, software paint |
| `src/webgl/` | GLSL evaluator, WebGL host, WebAssembly runtime |
| `src/net/` | WinHTTP/WebSocket transports, cookie jar, SRI |
| `src/platform/` | Native window, storage, image decoding, audio device |
| `src/ui/` | Tray icon and tray menu |
| `src/embed/` | Public host C ABI |
| `src/jit/` | Selector, regex, and JS JIT backends |

Headers stay beside their implementation. CMake puts every group on the include path, so `#include "page.h"` continues to work without path churn.

## Build

Windows, MinGW 14.x, CMake, and Ninja:

```powershell
.\build.ps1
```

Equivalent manual build:

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release `
  -DWEBGLANCE_WAMR_SIMD=ON -DWEBGLANCE_WAMR_GC=ON
cmake --build build
```

CI uses MSYS2 `mingw-w64-x86_64-gcc`, CMake, and Ninja on `windows-latest`.

## Checks

```powershell
python tools\comment_style\check_bilingual_comments.py --strict
```

Every owned source file must pass. Vendored code (`deps/`, `tests/vendor/`) and generated files such as `src/js/idl_layer_generated.h` are excluded from the comment rules.

## Conventions

- Comments are bilingual: English prose first, Chinese prose second, no `EN:` / `ZH:` labels.
- Implementation comments use `//`; public API documentation uses Doxygen and keeps `@brief`.
- Comment-only changes stay separate from behavioral changes.
- Do not edit vendored or generated files by hand.
- Keep the public C ABI stable; host embedding code only includes `include/webglance.h`.
- Commit messages are English first and Chinese second.
- Prefer small, reviewable PRs; run the checker and a Release build before opening one.

## GitHub workflow

`.github/workflows/ci.yml` runs the comment checker on Ubuntu and a Release build on Windows/MSYS2. GitHub agents should read this file before changing the tree, and update the source map above if they add a module group.
