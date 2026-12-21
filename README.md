<a href="https://github.com/OstellaDesign/OstellaDesign/blob/main/gradus/interpres.md"><img src="https://raw.githubusercontent.com/OstellaDesign/OstellaDesign/main/assets/gradus/interpres.png" width="72" height="72" alt="INTERPRES · The Interpreter" align="right"></a>

# VITREOUS

Vitreous is a portable Windows viewer for mixed project folders. Open a photo, PDF, source file, and 3D model in the same tabbed workspace. Flip through image thumbnails, compare revisions side by side, search a PDF, or inspect the geometry of a model.

**[Download Vitreous for Windows x64](https://github.com/OstellaDesign/vitreous/releases/latest/download/vitreous.exe)** · [Release notes, source, and checksums](https://github.com/OstellaDesign/vitreous/releases/latest)

[Watch Vitreous in action](https://ostella.design/applications/vitreous/)

![Vitreous comparing two geometric prints in adjacent panes, with six mixed file tabs open](docs/vitreous-compare.png)

## Run on Windows

Save `vitreous.exe` in a writable folder and open it. Open an image or drop it onto the viewer. Vitreous keeps its settings and decoder cache in the `data` folder beside the app.

The executable is unsigned. To check your download, run `Get-FileHash .\vitreous.exe -Algorithm SHA256` in PowerShell from the download folder and compare the result with [SHA256SUMS.txt](https://github.com/OstellaDesign/vitreous/releases/latest/download/SHA256SUMS.txt).

## File formats

Vitreous recognizes **103 file extensions** across images, camera RAW, documents, plain text and code, and 3D models. Here are some examples.

| What you can open | Examples |
| --- | --- |
| Images and artwork | PNG, JPEG, WebP, TIFF, AVIF, JPEG XL, SVG, PSD composite previews |
| Camera RAW | DNG, CR2, CR3, NEF, ARW |
| Documents | PDF, PostScript, XPS, DjVu |
| Text and code | TXT, Markdown, JSON, HTML, Python, C++ |
| 3D models | OBJ, STL |

Use **All Files** in the file picker if a recognized extension is hidden by the default filter.

## Using Vitreous

![A shaded torus opened from an OBJ file in the same workspace](docs/vitreous-model.png)

- Open one or more files with **Ctrl+O**. Press **Ctrl+Tab** to switch tabs or **Tab** to show the filmstrip.
- Press **V** on one image, choose a second image, and press **V** again to compare them. Press **E** for metadata or **H** for the histogram.
- Press **Ctrl+F** to find text in a PDF, or **C** to switch between single-page and continuous viewing.
- Open an OBJ or STL model and drag to orbit. Press **W** for wireframe or **G** for the grid.

- Use **+** and **−** to zoom. **R** and **0** reset the view while keeping your place in a PDF.
- **Home** and **End** jump to the first and last pages or files. **Ctrl+G** goes to a PDF page by number.
- **1** through **5** rate the current file. **Ctrl+0** clears the rating. The viewer asks before saving a `.vitreous_ratings.json` file in the viewed folder.
- Close a tab with **Ctrl+W** or the fire symbol. The viewer remembers the HUD, filmstrip, text theme and scrolling mode.

Press **?** in the viewer for the full shortcut list.

### HEIC and HEIF on Windows

Vitreous uses the codecs installed in Windows to show HEIC and HEIF images and their filmstrip thumbnails. If Windows cannot decode a HEIC photo, Microsoft’s **HEIF Image Extensions** and **HEVC Video Extensions** may be needed. The HEVC extension may be a paid Store add-on. [Microsoft’s extension instructions](https://support.microsoft.com/en-us/windows/apps/photos/photos-app-video-editor-error-can-t-view-this-file-type)

## Build from source

See the [Windows build guide](build.md) for the Qt SDK, decoder inputs, and tests.

## Gradus identity

**[INTERPRES](https://github.com/OstellaDesign/OstellaDesign/blob/main/gradus/interpres.md) · The Interpreter.** Vitreous makes images, documents, source code, and 3D models readable in one workspace.

## About this project

I’m a graphic designer who builds software as a hobby with AI assistance. Try it on your own setup before relying on it for important work. Bug reports and constructive feedback are welcome.

Made by **OstellaDesign**. First-party code is available under [AGPL-3.0-or-later](LICENSE). [Third-party notices](third_party/index.md)
