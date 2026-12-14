/*
 * GS RENDERER BRIDGE -- PostScript/EPS to PDF via embedded Ghostscript
 * Extracts a verified gs_bridge.dll + gsdll64.dll bundle to per-user cache.
 * Converts PS/EPS -> temp PDF, then hands off to PdfRenderer.
 *
 * AUTHOR: Star Seeker
 */

#ifndef GS_RENDERER_BRIDGE_H
#define GS_RENDERER_BRIDGE_H

#include <QString>
#include <QStringList>

class GsRendererBridge {
public:
    GsRendererBridge();
    ~GsRendererBridge();

    // Convert PS/EPS file to a temp PDF. Returns path to temp PDF, or empty on failure.
    QString convertToTempPdf(const QString& psPath);
    void clearTemporaryFiles();

private:
    bool ensureDlls();
    void resetDll();

    void* m_dll = nullptr;  // gs_bridge.dll HMODULE
    void* m_runtimeDll = nullptr;  // gsdll64.dll, securely loaded with its CRT
    int (*m_pfnPsToPdf)(const char*, const char*) = nullptr;

    bool m_dllLoaded = false;
    QString m_bridgePath;
    QString m_gsdllPath;
    QStringList m_tempPdfPaths;
};

#endif
