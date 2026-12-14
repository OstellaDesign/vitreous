/*
 * GS_BRIDGE -- Ghostscript PostScript-to-PDF Converter
 * Wraps gsdll64.dll's C API. Compiled as a standalone DLL.
 * Converts PS/EPS files to PDF in memory (temp file).
 *
 * AUTHOR: Star Seeker
 */

#ifndef GS_BRIDGE_H
#define GS_BRIDGE_H

#ifdef GS_BRIDGE_EXPORTS
#define GS_API __declspec(dllexport)
#else
#define GS_API __declspec(dllimport)
#endif

#ifdef __cplusplus
extern "C" {
#endif

/*
 * gs_ps_to_pdf: Convert a PostScript/EPS file to PDF.
 *   ps_path:  input PS/EPS file path (UTF-8)
 *   pdf_path: output PDF file path (UTF-8)
 *   Returns 0 on success, non-zero on failure.
 *
 * The bridge loads gsdll64.dll from the same directory as gs_bridge.dll,
 * resolves the Ghostscript API, and runs the conversion.
 */
GS_API int gs_ps_to_pdf(const char* ps_path, const char* pdf_path);

#ifdef __cplusplus
}
#endif

#endif /* GS_BRIDGE_H */
