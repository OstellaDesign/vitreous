/*
 * GS RENDERER BRIDGE -- Implementation
 * Extracts and verifies gs_bridge.dll + gsdll64.dll as one content-addressed
 * bundle, then loads with DLL-local dependency resolution.
 */

#include "gs_renderer_bridge.h"
#include "embedded_bridge_loader.h"
#include "gs_temp_lifecycle.h"

#include <QFile>
#include <QFileInfo>
#include <QTemporaryFile>
#include <QDebug>
#include <windows.h>

#include <utility>

#define IDR_GS_BRIDGE 202
#define IDR_GSDLL64   203

GsRendererBridge::GsRendererBridge()
{
    const VitreousGsTemp::ScavengeResult scavenged =
        VitreousGsTemp::scavengeOrphans();
    if (scavenged.failures > 0) {
        qWarning("Vitreous could not reclaim %d orphaned PS temporary file(s)",
                 scavenged.failures);
    }
}

GsRendererBridge::~GsRendererBridge()
{
    clearTemporaryFiles();
    resetDll();
}

void GsRendererBridge::resetDll()
{
    m_pfnPsToPdf = nullptr;
    m_dllLoaded = false;
    if (m_dll) FreeLibrary(static_cast<HMODULE>(m_dll));
    m_dll = nullptr;
    if (m_runtimeDll) FreeLibrary(static_cast<HMODULE>(m_runtimeDll));
    m_runtimeDll = nullptr;
    m_bridgePath.clear();
    m_gsdllPath.clear();
}

bool GsRendererBridge::ensureDlls()
{
    if (m_dllLoaded && m_dll && m_runtimeDll && m_pfnPsToPdf) return true;
    resetDll();

    const VitreousBridge::ExtractedBundle bundle =
        VitreousBridge::extractBundle({
            {IDR_GS_BRIDGE, "gs_bridge.dll"},
            {IDR_GSDLL64, "gsdll64.dll"},
        });
    if (!bundle) {
        qWarning().noquote() << "Vitreous Ghostscript bridge extraction failed:"
                             << bundle.error;
        return false;
    }
    m_bridgePath = bundle.path("gs_bridge.dll");
    m_gsdllPath = bundle.path("gsdll64.dll");

    QString loadError;
    // The embedded wrapper later uses plain LoadLibraryA for gsdll64.dll.
    // Resolve the implementation and its app-local CRT securely first: the
    // wrapper's later load then reuses this already-loaded exact module.
    m_runtimeDll = VitreousBridge::loadLibrarySecure(m_gsdllPath, &loadError);
    if (!m_runtimeDll) {
        qWarning().noquote() << "Vitreous Ghostscript runtime load failed:"
                             << loadError;
        resetDll();
        return false;
    }
    m_dll = VitreousBridge::loadLibrarySecure(m_bridgePath, &loadError);
    if (!m_dll) {
        qWarning().noquote() << "Vitreous Ghostscript bridge load failed:"
                             << loadError;
        resetDll();
        return false;
    }

    m_pfnPsToPdf = (int(*)(const char*, const char*))
        GetProcAddress((HMODULE)m_dll, "gs_ps_to_pdf");

    m_dllLoaded = (m_pfnPsToPdf != nullptr);
    if (!m_dllLoaded) {
        qWarning("Vitreous Ghostscript bridge is missing gs_ps_to_pdf");
        resetDll();
    }
    return m_dllLoaded;
}

void GsRendererBridge::clearTemporaryFiles()
{
    QStringList retained;
    for (const QString& path : std::as_const(m_tempPdfPaths)) {
        if (QFile::exists(path) && !QFile::remove(path)) retained.append(path);
    }
    m_tempPdfPaths = retained;
}

QString GsRendererBridge::convertToTempPdf(const QString& psPath)
{
    if (!ensureDlls()) return {};
    if (!QFileInfo::exists(psPath)) return {};

    // The caller closes the previous PdfRenderer handle before conversion;
    // retry cleanup here as well so standalone bridge use cannot accumulate.
    clearTemporaryFiles();

    const QString outputTemplate = VitreousGsTemp::processOwnedTemplate();
    if (outputTemplate.isEmpty()) return {};
    QTemporaryFile output(outputTemplate);
    output.setAutoRemove(false);
    if (!output.open()) return {};
    const QString tempPdf = output.fileName();
    output.close();

    const QByteArray inputUtf8 = psPath.toUtf8();
    const QByteArray outputUtf8 = tempPdf.toUtf8();
    const int rc = m_pfnPsToPdf(inputUtf8.constData(), outputUtf8.constData());
    if (rc != 0) {
        QFile::remove(tempPdf);
        return {};
    }

    if (QFile::exists(tempPdf) && QFileInfo(tempPdf).size() > 0) {
        m_tempPdfPaths.append(tempPdf);
        return tempPdf;
    }

    QFile::remove(tempPdf);
    return {};
}
