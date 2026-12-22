# Build VITREOUS on Windows

Use x64 Developer PowerShell for Visual Studio with MSVC, the Windows SDK, CMake 3.22 or newer, and Ninja. Use a compatible static Qt 6 SDK with Core, Gui, Widgets, Network, SVG, OpenGL, Print Support, and the image format plugins. The SDK and the VITREOUS build must use compatible MSVC runtimes. The [preview release](https://github.com/OstellaDesign/vitreous/releases/tag/v0.1.1) includes a source archive for the exact dependency versions and local build inputs.

The source tree includes the six decoder bridge wrappers and the image and model headers. To rebuild the published release, follow the README and Windows recipes in `vitreous-dependency-source.zip`. They document the settings for the exact embedded decoder builds. The [bridge CMake project](sources/FERRUM/COMPLETE/vitreous/bridges/CMakeLists.txt) also describes a local developer build profile. Put these eight verified x64 bridge and runtime files in one folder for `VITREOUS_BRIDGE_DIR`.

| Driver | Required files |
| --- | --- |
| PDF and related documents | `pdf_bridge.dll` |
| PostScript | `gs_bridge.dll`, `gsdll64.dll` |
| Camera RAW | `raw_bridge.dll` |
| AVIF | `avif_bridge.dll` |
| DjVu | `djvu_bridge.dll`, `djvulibre.dll` |
| JPEG XL | `jxl_bridge.dll` |

## Configure, build, and test

Set the paths for the selected SDK, the verified decoder DLLs, and the compatible JasPer headers and libraries used by Qt’s JPEG 2000 plugin. From the repository root, run the following in PowerShell.

```powershell
$qt = 'C:/path/to/static-qt-sdk'
$bridges = 'C:/path/to/verified-decoder-files'
$jasper = 'C:/path/to/jasper-prefix'
$stb = (Resolve-Path -LiteralPath 'third_party/stb').Path

cmake -S sources/FERRUM/COMPLETE/vitreous -B build/onefile -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  "-DCMAKE_PREFIX_PATH=$qt" `
  "-DVITREOUS_BRIDGE_DIR=$bridges" `
  "-DJASPER_INCLUDE_DIR=$jasper/include" `
  "-DJASPER_LIBRARIES=$jasper/lib/jasper.lib" `
  "-DARMISTICE_STB_INCLUDE_DIR=$stb" `
  -DVITREOUS_STATIC=ON `
  -DARMISTICE_PORTABLE_DEFAULT=ON `
  -DARMISTICE_CORE_RESOURCE_PROFILE=EXTERNAL `
  -DARMISTICE_CANONICAL_PATH_FALLBACK=OFF `
  -DARMISTICE_PUBLISH_ARTIFACTS=OFF `
  -DARMISTICE_PUBLIC_BUILD_PATHS=ON `
  -DBUILD_TESTING=ON
cmake --build build/onefile --target vitreous_quality_gate
```

The EXTERNAL profile uses the bundled UI resources. The static build embeds the decoder files in `vitreous.exe` and extracts them into its portable cache on use. Keep the executable in a writable folder for portable settings and cached files.

VITREOUS reads HEIC and HEIF through Windows Imaging Component. Reading a file depends on which Windows codecs are installed for the current user. [Microsoft’s HEIF codec documentation](https://learn.microsoft.com/en-us/windows/win32/wic/heif-codec)

Reproduce the dependency builds and retain the notices and corresponding source that match the exact decoder and Qt binaries before distributing a build. [Third-party notices](third_party/index.md)

## Windows CI checks

GitHub Actions builds the viewer with shared Qt 6.8.3 for MSVC x64 and runs
the full registered CTest suite, including the decoder source-input checks.
The tests use Qt's software OpenGL renderer. The job verifies the pinned
SHA-256 of the public release executable, then reads the eight decoder
resources from it as data. [VITREOUS v0.1.5](https://github.com/OstellaDesign/vitreous/releases/tag/v0.1.5)

To reproduce CI locally, install the shared SDK with Qt SVG, Qt Image Formats,
and the software OpenGL library. Download the pinned `vitreous.exe`, then use
Python 3.11 or newer to extract the DLLs into a fresh directory.

```powershell
python tools/stage_ci_bridges.py 'C:/path/to/v0.1.5/vitreous.exe' build/ci_bridges
$bridges = (Resolve-Path -LiteralPath 'build/ci_bridges').Path
```

Use the configure command above with `$qt` set to the shared SDK, `$bridges`
set to the extracted DLL directory, `build/ci` as the build directory, and
`-DVITREOUS_STATIC=OFF`. Omit the `JASPER_*` arguments. Build the app and the
test targets, then run CTest.

```powershell
cmake --build build/ci --target all vitreous_integrity_test `
  vitreous_instance_test vitreous_portable_instance_test vitreous_model_unicode_test
$env:Path = "$qt/bin;$env:Path"
$env:QT_OPENGL = 'software'
ctest --test-dir build/ci --output-on-failure --no-tests=error
```

## Desktop fonts and testing

The executable includes Inter, Cinzel Bold and JetBrains Mono Regular. Their SIL Open Font License notices are in [the font directory](sources/FERRUM/CORE/resources/fonts). The Windows icon is embedded in the executable. Keep `ARMISTICE_QA_HOOKS=OFF` for distribution. Local developers can enable it for automated captures and interaction tests.
