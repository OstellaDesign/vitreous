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

GitHub Actions runs the same source-input script registered as
`vitreous.source_inputs`. It checks decoder resource IDs and rejects missing
or invalid bridge files, header roots, and JasPer inputs. From the repository
root, run it with CMake 3.22 or newer.

```powershell
$source = (Resolve-Path -LiteralPath 'sources/FERRUM/COMPLETE/vitreous').Path
cmake "-DVITREOUS_SOURCE_DIR=$source" "-DTEST_DIRECTORY=$PWD/build/source_input_tests" `
  -P "$source/tests/vitreous_source_inputs_test.cmake"
```

The hosted job uses configuration fixtures. For the full viewer build and
desktop tests, use the `vitreous_quality_gate` procedure above with the eight
verified decoder and runtime DLLs and the compatible static Qt/JasPer SDK.

## Desktop fonts and testing

The executable includes Inter, Cinzel Bold and JetBrains Mono Regular. Their SIL Open Font License notices are in [the font directory](sources/FERRUM/CORE/resources/fonts). The Windows icon is embedded in the executable. Keep `ARMISTICE_QA_HOOKS=OFF` for distribution. Local developers can enable it for automated captures and interaction tests.
