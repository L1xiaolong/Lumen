# Third-party notices

## Application UI icons

The SVG files in `assets/icons/ui/` and `assets/icons/ui-dark/` are
project-authored geometric artwork, redrawn on a 20 × 20 grid. They are
covered by the project's [MIT license](LICENSE). The application does not embed Lucide/Feather UI assets.

## Other runtime dependencies

macOS packages with in-app updates include [Sparkle](https://sparkle-project.org/).
Its upstream license is distributed as `licenses/sparkle-LICENSE` in the app resources.

Qt, Exiv2, LibRaw, libjpeg-turbo, [libjxl](https://github.com/libjxl/libjxl),
[OpenEXR](https://github.com/AcademySoftwareFoundation/openexr), and any enabled LittleCMS
or transitive runtime dependencies retain their respective licenses. This document is not a complete
runtime license inventory. Packaged builds additionally contain
`RUNTIME_DEPENDENCIES.json`, `RUNTIME_DEPENDENCIES.md`, and the collected
evidence under `licenses/runtime/`. This records the actual deployed files
and available notices, not a complete compatibility or source-delivery approval.
Distributors must supply the notices and source
materials required by the actual libraries included in their packages.

Exiv2 is GPL-2.0-or-later; bundling it requires a compatible distribution
of the combined application, independently of the project's own license.

## Diagnostic archives and crash capture

- miniz 3.0.2 is statically linked for ZIP export. Source: https://github.com/richgel999/miniz/tree/3.0.2 . Full upstream license: `third_party/miniz/LICENSE`, distributed as `licenses/miniz-LICENSE`.
- `third_party/deflate_stream` is a private streaming deflate decoder derived from libdeflate v1.25 (MIT License, Copyright 2016 Eric Biggers / Copyright 2024 Google LLC). Source: https://github.com/ebiggers/libdeflate/releases/tag/v1.25 . Lumen replaces the public entry points with `stream.h` and adds sliding input/output windows in `decompress_template.h` (see `third_party/deflate_stream/README.md`). Full upstream license: `third_party/deflate_stream/COPYING`, distributed as `licenses/libdeflate-LICENSE`.
- macOS embeds Crashpad revision `4b8fc2b536e04407032cb6eba687cfe68cb5966a` and its pinned mini_chromium dependency. Source: https://chromium.googlesource.com/crashpad/crashpad/ . These components are built by `scripts/build_crashpad_macos.sh`; their upstream licenses are copied into the application resource licenses directory at packaging time. Crash reporting is local only; network uploads are disabled.
- `mvpview_crash_handler.exe` is this project's Windows helper using the Windows DbgHelp API.
