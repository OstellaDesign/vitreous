# VITREOUS

VITREOUS is a portable Windows viewer for mixed project folders. Open a photo, PDF, source file, and 3D model in the same tabbed workspace. Flip through image thumbnails, compare revisions side by side, search a PDF, or inspect the geometry of a model.

[Watch Vitreous in action](https://ostella.design/applications/vitreous/)

![Vitreous comparing two geometric prints in adjacent panes, with six mixed file tabs open](docs/vitreous-compare.png)

## Download

Download `vitreous.exe` from the [Windows x64 preview release](https://github.com/OstellaDesign/vitreous/releases/tag/v0.1.5). Save it to a folder you can write to and run it directly. VITREOUS creates a `data` folder beside the EXE for settings and its decoder cache.

## File formats

VITREOUS recognizes **103 file extensions** across images, camera RAW, documents, plain text and code, and 3D models. Here are some examples.

| What you can open | Examples |
| --- | --- |
| Images and artwork | PNG, JPEG, WebP, TIFF, AVIF, JPEG XL, SVG, PSD composite previews |
| Camera RAW | DNG, CR2, CR3, NEF, ARW |
| Documents | PDF, PostScript, XPS, DjVu |
| Text and code | TXT, Markdown, JSON, HTML, Python, C++ |
| 3D models | OBJ, STL |

Use **All Files** in the file picker if a recognized extension is hidden by the default filter.

## Using VITREOUS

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

VITREOUS uses the codecs installed in Windows to show HEIC and HEIF images and their filmstrip thumbnails. If Windows cannot decode a HEIC photo, Microsoft’s **HEIF Image Extensions** and **HEVC Video Extensions** may be needed. The HEVC extension may be a paid Store add-on. [Microsoft’s extension instructions](https://support.microsoft.com/en-us/windows/apps/photos/photos-app-video-editor-error-can-t-view-this-file-type)

## Build from source

See the [Windows build guide](build.md) for the Qt SDK, decoder inputs, and tests.

## Gradus identity

VITREOUS carries the Gradus identity **INTERPRES (The Interpreter)**. It makes images, documents, code, and 3D models readable in one workspace.

[Explore the Gradus identities](https://github.com/OstellaDesign#gradus-identities)

## About this project

I’m a graphic designer by trade. I build software for fun in my spare time, and this is a hobby project I vibe-coded with AI assistance. I’m learning as I go, so expect the occasional bug or rough edge. Give it a try on your own setup before relying on it for important work. Bug reports and constructive feedback are welcome, and I’ll get to them as time allows.

Made by OstellaDesign. The first-party code uses [AGPL-3.0-or-later](LICENSE). [Third-party notices](third_party/index.md)
