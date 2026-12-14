/*
 * FORMAT REGISTRY -- Implementation
 */

#include "format_registry.h"

namespace Formats {

static const QSet<QString> IMG_EXT = {
    // Qt6 built-in (no plugin)
    "png", "bmp", "pbm", "pgm", "ppm", "xbm", "xpm",
    // Plugin-backed
    "jpg", "jpeg",      // qjpeg
    "gif",              // qgif
    "ico", "cur",       // qico
    "svg", "svgz",      // qsvg
    "webp",             // qwebp
    "tiff", "tif",      // qtiff
    "tga",              // qtga
    "wbmp",             // qwbmp
    "icns",             // qicns (Apple icon)
    "jp2",              // qjp2 (JPEG 2000 via JasPer)
    // stb/single-header fallback
    "hdr",              // Radiance HDR (stb_image)
    "psd",              // Photoshop flattened composite (stb_image)
    "pcx",              // ZSoft Paintbrush (stb_image)
    "pic",              // Softimage PIC (stb_image)
    "qoi",              // Quite OK Image (qoi.h)
    "exr",              // OpenEXR (tinyexr)
    // Bridge DLL decoders
    "avif",             // AV1 Image (libavif + dav1d)
    "heif", "heic",     // HEIF/HEIC via Windows Imaging Component
    "jxl",              // JPEG XL (libjxl)
    // RAW camera formats (LibRaw)
    "cr2", "cr3", "nef", "nrw", "arw", "srf", "sr2",
    "dng", "raf", "orf", "rw2", "pef", "srw", "x3f",
    "raw", "3fr",
};

static const QSet<QString> TEXT_EXT = {
    "txt", "md", "rst", "log", "cfg", "ini", "conf", "yaml", "yml",
    "toml", "py", "c", "cpp", "h", "hpp", "java", "js", "ts",
    "json", "xml", "html", "htm", "css", "glsl", "hlsl", "vert", "frag",
    "bat", "sh", "ps1", "cmake", "makefile", "dockerfile",
    "rs", "go", "rb", "lua", "r", "m", "f", "f90",
    "mtl",  // OBJ material definitions -- text, not geometry
};

static const QSet<QString> DOC_EXT = {
    "pdf",              // MuPDF bridge
    "epub", "xps",      // MuPDF (fz_open_document)
    "cbz", "fb2",       // MuPDF (comic book zip, FictionBook)
    "ps", "eps",        // Ghostscript bridge
    "djvu", "djv",      // DjVu (djvulibre bridge)
    "docx", "xlsx", "pptx",  // MS Office (MuPDF office handler, fz_open_document)
};

static const QSet<QString> MODEL_EXT = {
    "obj", "stl",
};

Kind classify(const QString& extension) {
    QString ext = extension.toLower();
    if (ext.startsWith('.')) ext = ext.mid(1);
    if (IMG_EXT.contains(ext))   return Kind::IMAGE;
    if (TEXT_EXT.contains(ext))  return Kind::TEXT;
    if (DOC_EXT.contains(ext))   return Kind::DOCUMENT;
    if (MODEL_EXT.contains(ext)) return Kind::MODEL_3D;
    return Kind::UNKNOWN;
}

bool isSupported(const QString& extension) {
    return classify(extension) != Kind::UNKNOWN;
}

QStringList imageFilters() {
    return {"Images (*.png *.jpg *.jpeg *.bmp *.gif *.webp *.svg *.svgz "
            "*.tiff *.tif *.ico *.cur *.pbm *.pgm *.ppm *.xbm *.xpm *.tga *.wbmp *.icns "
            "*.jp2 *.hdr *.exr *.psd *.qoi *.pcx *.pic "
            "*.avif *.heif *.heic *.jxl *.cr2 *.cr3 *.nef *.arw *.dng *.raf *.orf *.rw2 *.pef *.raw)"};
}

QStringList allFilters() {
    return {
        "All Supported (*.png *.jpg *.jpeg *.bmp *.gif *.webp *.tiff *.tif *.tga *.ico "
        "*.hdr *.exr *.psd *.avif *.heif *.heic *.jxl *.jp2 *.qoi "
        "*.cr2 *.cr3 *.nef *.arw *.dng *.raf *.orf *.rw2 *.pef *.raw "
        "*.svg *.svgz *.pbm *.pgm *.ppm *.xbm *.xpm *.pcx *.wbmp *.icns *.cur *.pic "
        "*.pdf *.ps *.eps *.epub *.xps *.cbz *.fb2 *.djvu *.djv "
        "*.txt *.md *.rst *.log *.cfg *.ini *.conf *.yaml *.yml *.toml *.mtl "
        "*.py *.c *.cpp *.h *.hpp *.java *.js *.ts *.rs *.go *.rb *.lua "
        "*.json *.xml *.html *.css *.glsl *.hlsl *.bat *.sh *.cmake "
        "*.obj *.stl)",

        "Images -- Standard (*.png *.jpg *.jpeg *.bmp *.gif *.webp *.tiff *.tif *.tga *.ico)",

        "Images -- HDR + Pro (*.hdr *.exr *.psd *.avif *.heif *.heic *.jxl *.jp2 *.qoi)",

        "Images -- Camera RAW (*.cr2 *.cr3 *.nef *.arw *.dng *.raf *.orf *.rw2 *.pef *.raw)",

        "Images -- Legacy (*.svg *.svgz *.pbm *.pgm *.ppm *.xbm *.xpm *.pcx *.wbmp *.icns *.cur *.pic)",

        "Documents (*.pdf *.ps *.eps *.epub *.xps *.cbz *.fb2 *.djvu *.djv)",

        "Code (*.py *.c *.cpp *.h *.hpp *.java *.js *.ts *.rs *.go *.rb *.lua "
        "*.json *.xml *.html *.css *.glsl *.hlsl *.bat *.sh *.cmake)",

        "Text (*.txt *.md *.rst *.log *.cfg *.ini *.conf *.yaml *.yml *.toml *.mtl)",

        "3D Models (*.obj *.stl)",

        "All Files (*)",
    };
}

const QSet<QString>& imageExtensions() {
    return IMG_EXT;
}

const QSet<QString>& modelExtensions() {
    return MODEL_EXT;
}

}  // namespace Formats
